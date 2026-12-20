/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/* SD music + photo frame for the Waveshare 1.75 base board; see the header.
 * Vendor mount recipe: waveshareteam/ESP32-S3-Touch-AMOLED-1.75
 * examples/esp-idf/03_esp-brookesia BSP bsp_sdcard_mount() (SDMMC 1-bit,
 * CMD 1 / CLK 2 / D0 3, no card detect). */

#include "muse_sd175.h"

#if CONFIG_MUSE_SD175

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "minimp3.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"

#include "muse_audio.h"
#include "muse_board.h"
#include "muse_settings.h"
#include "muse_state.h"

static const char *TAG = "sd175";

#define SD_MOUNT "/sdcard"
#define MAX_TRACKS 256
#define MAX_PHOTOS 256
#define NAME_MAX_LEN 128
#define FRAME_IDLE_S 45        /* idle before the photo frame takes over */
#define FRAME_HOLD_S 20        /* each photo */
#define FRAME_BRIGHTNESS 25    /* percent while framing (burn-in) */
#define NIGHT_START_H 23       /* frame off 23:00-07:00 local */
#define NIGHT_END_H 7

typedef struct {
    char (*names)[NAME_MAX_LEN];
    int count;
} list_t;

static list_t s_tracks, s_photos;
static bool s_mounted;
static char s_status[64] = "No card";
static sdmmc_card_t *s_card;

/* Playback state, shared between the UI and the player task. */
static volatile int s_play_idx = -1;    /* track playing or paused, -1 none */
static volatile bool s_playing;         /* decode loop running */
static volatile bool s_paused;          /* user pause */
static volatile int s_cmd;              /* 0 none, 1 stop, 2 next, 3 prev, 4 jump */
static volatile int s_jump_idx;
static volatile uint32_t s_played_s;    /* seconds into the track (approx) */
static volatile uint32_t s_total_s;     /* estimated from file size/bitrate */

/* ------------------------------------------------------------------ scan */

static bool has_ext(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    return n > e && !strcasecmp(name + n - e, ext);
}

static int cmp_names(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

static void scan_dir(const char *dir, const char *ext1, const char *ext2, list_t *out, int cap)
{
    out->count = 0;
    if (!out->names) {
        out->names = heap_caps_malloc((size_t)cap * NAME_MAX_LEN, MALLOC_CAP_SPIRAM);
        if (!out->names) return;
    }
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && out->count < cap) {
        if (e->d_name[0] == '.') continue;   /* .DS_Store, ._foo, dotfiles */
        if (!has_ext(e->d_name, ext1) && !(ext2 && has_ext(e->d_name, ext2))) continue;
        strlcpy(out->names[out->count], e->d_name, NAME_MAX_LEN);
        out->count++;
    }
    closedir(d);
    qsort(out->names, (size_t)out->count, NAME_MAX_LEN, cmp_names);
}

static void refresh_status(void)
{
    if (!s_mounted) {
        strlcpy(s_status, "No card", sizeof(s_status));
    } else {
        snprintf(s_status, sizeof(s_status), "%d songs, %d photos", s_tracks.count, s_photos.count);
    }
}

const char *muse_sd175_status(void)
{
    return s_status;
}

static bool mount_card(void)
{
    if (s_mounted) return true;
    const esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,   /* never format the user's card */
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };
    const sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = GPIO_NUM_2;
    slot.cmd = GPIO_NUM_1;
    slot.d0 = GPIO_NUM_3;
    slot.d1 = slot.d2 = slot.d3 = GPIO_NUM_NC;
    slot.d4 = slot.d5 = slot.d6 = slot.d7 = GPIO_NUM_NC;
    slot.cd = SDMMC_SLOT_NO_CD;
    slot.wp = SDMMC_SLOT_NO_WP;
    slot.width = 1;
    slot.flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT, &host, &slot, &mount_config, &s_card);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "no SD card (%s)", esp_err_to_name(err));
        return false;
    }
    s_mounted = true;
    scan_dir(SD_MOUNT "/music", ".mp3", NULL, &s_tracks, MAX_TRACKS);
    scan_dir(SD_MOUNT "/photos", ".jpg", ".jpeg", &s_photos, MAX_PHOTOS);
    refresh_status();
    ESP_LOGI(TAG, "mounted: %s", s_status);
    return true;
}

/* --------------------------------------------------------------- playback */

/* A voice turn or call owns the speaker: music waits (mutual exclusion). */
static bool voice_busy(void)
{
    muse_mode_t mode = muse_state_mode(NULL);
    return mode == MUSE_MODE_LISTENING || mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING;
}

/* Linear resample of one decoded frame (mono, in_rate) to 16 kHz, written
 * in 20 ms pieces so pause/stop/voice stay responsive. Returns false when
 * playback should stop (command, or the file ended mid-frame is fine). */
static bool write_resampled(const int16_t *mono, int frames, int in_rate,
                            uint32_t *phase, int16_t *prev)
{
    static int16_t out[MUSE_AUDIO_CHUNK];
    int filled = 0;
    uint32_t step = (uint32_t)(((uint64_t)in_rate << 16) / MUSE_AUDIO_RATE);
    uint32_t pos = *phase;
    while (true) {
        uint32_t idx = pos >> 16;
        if (idx >= (uint32_t)frames) break;
        int32_t a = idx == 0 ? *prev : mono[idx - 1];
        int32_t b = mono[idx];
        uint32_t frac = pos & 0xFFFF;
        out[filled++] = (int16_t)(a + ((b - a) * (int32_t)frac >> 16));
        pos += step;
        if (filled == MUSE_AUDIO_CHUNK) {
            while (s_paused || voice_busy()) {
                if (s_cmd) return false;
                vTaskDelay(pdMS_TO_TICKS(50));
            }
            if (s_cmd) return false;
            muse_audio_write(out, MUSE_AUDIO_CHUNK);
            filled = 0;
        }
    }
    *phase = pos - ((uint32_t)frames << 16);
    *prev = mono[frames - 1];
    if (filled) {
        while (s_paused || voice_busy()) {
            if (s_cmd) return false;
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        if (s_cmd) return false;
        muse_audio_write(out, (size_t)filled);
    }
    return true;
}

static void play_track(int idx)
{
    char path[NAME_MAX_LEN + 24];
    snprintf(path, sizeof(path), SD_MOUNT "/music/%s", s_tracks.names[idx]);
    FILE *f = fopen(path, "rb");
    if (!f) {
        ESP_LOGW(TAG, "cannot open %s", path);
        return;
    }
    struct stat st;
    uint32_t file_bytes = stat(path, &st) == 0 ? (uint32_t)st.st_size : 0;

    mp3dec_t *dec = heap_caps_malloc(sizeof(mp3dec_t), MALLOC_CAP_SPIRAM);
    uint8_t *in = heap_caps_malloc(16 * 1024, MALLOC_CAP_SPIRAM);
    int16_t *pcm = heap_caps_malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    int16_t *mono = heap_caps_malloc(1152 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!dec || !in || !pcm || !mono) {
        fclose(f);
        free(dec); free(in); free(pcm); free(mono);
        return;
    }
    mp3dec_init(dec);
    size_t in_len = 0;
    uint32_t phase = 0;
    int16_t prev = 0;
    uint32_t frames_out = 0;
    s_played_s = 0;
    s_total_s = 0;
    bool eof = false, stop = false;

    while (!stop) {
        if (in_len < 4096 && !eof) {
            size_t got = fread(in + in_len, 1, 16 * 1024 - in_len, f);
            in_len += got;
            if (got == 0) eof = true;
        }
        if (in_len == 0) break;
        mp3dec_frame_info_t info;
        int samples = mp3dec_decode_frame(dec, in, (int)in_len, pcm, &info);
        if (info.frame_bytes <= 0) {
            if (eof) break;
            memmove(in, in + 1, --in_len);   /* resync past junk/ID3 */
            continue;
        }
        memmove(in, in + info.frame_bytes, in_len - (size_t)info.frame_bytes);
        in_len -= (size_t)info.frame_bytes;
        if (samples <= 0 || info.hz <= 0) continue;
        if (!s_total_s && info.bitrate_kbps > 0 && file_bytes) {
            s_total_s = file_bytes * 8 / ((uint32_t)info.bitrate_kbps * 1000);
        }
        int frames = samples;   /* per channel */
        if (info.channels == 2) {
            for (int i = 0; i < frames; i++) {
                mono[i] = (int16_t)(((int32_t)pcm[2 * i] + pcm[2 * i + 1]) / 2);
            }
        } else {
            memcpy(mono, pcm, (size_t)frames * sizeof(int16_t));
        }
        if (!write_resampled(mono, frames, info.hz, &phase, &prev)) stop = true;
        frames_out += (uint32_t)frames;
        s_played_s = frames_out / (uint32_t)info.hz;
    }
    muse_audio_write_end();
    fclose(f);
    free(dec); free(in); free(pcm); free(mono);
}

static void player_task(void *arg)
{
    (void)arg;
    while (true) {
        if (s_play_idx < 0 || s_tracks.count == 0) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        s_playing = true;
        s_cmd = 0;
        play_track(s_play_idx);
        s_playing = false;
        int cmd = s_cmd;
        s_cmd = 0;
        if (cmd == 1) {                    /* stop */
            s_play_idx = -1;
            s_paused = false;
        } else if (cmd == 4) {             /* jump to a tapped track */
            s_play_idx = s_jump_idx;
        } else if (cmd == 3) {             /* prev */
            s_play_idx = (s_play_idx + s_tracks.count - 1) % s_tracks.count;
        } else {                           /* next, or the track ended */
            s_play_idx = (s_play_idx + 1) % s_tracks.count;
        }
    }
}

/* ------------------------------------------------------------------- UI */

static lv_obj_t *s_overlay;        /* music list overlay, NULL when closed */
static lv_obj_t *s_now_label;      /* now-playing line in the overlay */
static lv_obj_t *s_frame;          /* photo frame overlay */
static lv_obj_t *s_frame_img;
static uint8_t *s_jpeg;            /* current photo's bytes (PSRAM) */
static lv_image_dsc_t s_jpeg_dsc;
static int s_photo_idx;
static int s_saved_brightness = -1;

static void overlay_close(void)
{
    if (s_overlay) {
        lv_obj_delete(s_overlay);
        s_overlay = NULL;
        s_now_label = NULL;
    }
}

static void frame_close(void)
{
    if (!s_frame) return;
    lv_obj_delete(s_frame);
    s_frame = NULL;
    s_frame_img = NULL;
    free(s_jpeg);
    s_jpeg = NULL;
    if (s_saved_brightness >= 0 && muse_board->set_brightness) {
        muse_board->set_brightness(s_saved_brightness);
    }
    s_saved_brightness = -1;
    muse_state_poke();
}

/* JPEG dimensions from the first SOF marker; the TJpgDec decoder wants
 * them in the descriptor for variable sources. */
static bool jpeg_size(const uint8_t *d, size_t n, int *w, int *h)
{
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return false;
    size_t i = 2;
    while (i + 9 < n) {
        if (d[i] != 0xFF) return false;
        uint8_t marker = d[i + 1];
        if (marker == 0xD9 || marker == 0xDA) return false;
        size_t len = ((size_t)d[i + 2] << 8) | d[i + 3];
        if (len < 2 || i + 2 + len > n) return false;
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            *h = (d[i + 5] << 8) | d[i + 6];
            *w = (d[i + 7] << 8) | d[i + 8];
            return *w > 0 && *h > 0;
        }
        i += 2 + len;
    }
    return false;
}

/* Shows photo idx in the frame overlay. LVGL task (display lock held). */
static bool frame_show(int idx)
{
    char path[NAME_MAX_LEN + 24];
    snprintf(path, sizeof(path), SD_MOUNT "/photos/%s", s_photos.names[idx]);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 4 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    uint8_t *buf = heap_caps_malloc((size_t)size, MALLOC_CAP_SPIRAM);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(buf);
        return false;
    }
    fclose(f);
    int w, h;
    if (!jpeg_size(buf, (size_t)size, &w, &h)) {
        free(buf);
        return false;
    }
    free(s_jpeg);
    s_jpeg = buf;
    memset(&s_jpeg_dsc, 0, sizeof(s_jpeg_dsc));
    s_jpeg_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_jpeg_dsc.header.cf = LV_COLOR_FORMAT_RAW;
    s_jpeg_dsc.header.w = (uint32_t)w;
    s_jpeg_dsc.header.h = (uint32_t)h;
    s_jpeg_dsc.data_size = (uint32_t)size;
    s_jpeg_dsc.data = s_jpeg;
    lv_image_set_src(s_frame_img, &s_jpeg_dsc);
    int side = muse_board->width < muse_board->height ? muse_board->width : muse_board->height;
    int bigger = w > h ? w : h;
    lv_image_set_scale(s_frame_img, bigger > side ? (uint32_t)(256 * side / bigger) : 256);
    lv_obj_center(s_frame_img);
    return true;
}

static void on_frame_touch(lv_event_t *e)
{
    (void)e;
    frame_close();
}

/* Opens the frame overlay. LVGL task. */
static bool frame_open(void)
{
    if (s_frame || s_photos.count == 0) return false;
    s_frame = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_frame, muse_board->width, muse_board->height);
    lv_obj_set_pos(s_frame, 0, 0);
    lv_obj_set_style_bg_color(s_frame, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_frame, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_frame, 0, 0);
    lv_obj_set_style_pad_all(s_frame, 0, 0);
    lv_obj_set_scrollable(s_frame, false);
    lv_obj_add_event_cb(s_frame, on_frame_touch, LV_EVENT_CLICKED, NULL);
    s_frame_img = lv_image_create(s_frame);
    lv_obj_add_event_cb(s_frame_img, on_frame_touch, LV_EVENT_CLICKED, NULL);
    if (!frame_show(s_photo_idx % s_photos.count)) {
        frame_close();
        return false;
    }
    if (muse_board->set_brightness) {
        s_saved_brightness = muse_settings_brightness();
        muse_board->set_brightness(FRAME_BRIGHTNESS);
    }
    return true;
}

static void on_track(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx == s_play_idx && s_playing) {
        s_paused = !s_paused;
    } else {
        s_paused = false;
        if (s_playing) {
            s_jump_idx = idx;
            s_cmd = 4;
        } else {
            s_play_idx = idx;
        }
    }
}

static void on_prev(lv_event_t *e) { (void)e; if (s_playing) s_cmd = 3; }
static void on_next(lv_event_t *e) { (void)e; if (s_playing) s_cmd = 2; }
static void on_pause(lv_event_t *e)
{
    (void)e;
    if (s_playing) s_paused = !s_paused;
    else if (s_tracks.count) s_play_idx = 0;
}
static void on_close(lv_event_t *e) { (void)e; overlay_close(); }
static void on_frame_btn(lv_event_t *e)
{
    (void)e;
    overlay_close();
    frame_open();
}

static lv_obj_t *make_btn(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return btn;
}

void muse_sd175_open(void)
{
    if (s_overlay) return;
    if (!s_mounted) mount_card();
    int w = muse_board->width, h = muse_board->height;
    s_overlay = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_overlay, w, h);
    lv_obj_set_pos(s_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x101014), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_overlay, 0, 0);
    lv_obj_set_style_pad_all(s_overlay, 36, 0);
    lv_obj_set_flex_flow(s_overlay, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *title = lv_label_create(s_overlay);
    lv_label_set_text(title, s_mounted ? "SD Music" : "No SD card");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);

    s_now_label = lv_label_create(s_overlay);
    lv_label_set_text(s_now_label, s_status);
    lv_obj_set_style_text_color(s_now_label, lv_color_hex(0xAAAAAA), 0);
    lv_label_set_long_mode(s_now_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(s_now_label, w - 72);

    lv_obj_t *controls = lv_obj_create(s_overlay);
    lv_obj_set_size(controls, w - 72, 64);
    lv_obj_set_style_bg_opa(controls, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(controls, 0, 0);
    lv_obj_set_style_pad_all(controls, 0, 0);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    make_btn(controls, LV_SYMBOL_PREV, on_prev, NULL);
    make_btn(controls, LV_SYMBOL_PLAY " / " LV_SYMBOL_PAUSE, on_pause, NULL);
    make_btn(controls, LV_SYMBOL_NEXT, on_next, NULL);
    make_btn(controls, LV_SYMBOL_IMAGE, on_frame_btn, NULL);
    make_btn(controls, LV_SYMBOL_CLOSE, on_close, NULL);

    lv_obj_t *list = lv_obj_create(s_overlay);
    lv_obj_set_size(list, w - 72, h - 220);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < s_tracks.count; i++) {
        lv_obj_t *btn = lv_button_create(list);
        lv_obj_set_size(btn, w - 80, 52);
        lv_obj_add_event_cb(btn, on_track, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *label = lv_label_create(btn);
        lv_label_set_text_fmt(label, LV_SYMBOL_AUDIO " %s", s_tracks.names[i]);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(label, w - 110);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 8, 0);
    }
    if (s_mounted && s_tracks.count == 0) {
        lv_obj_t *empty = lv_label_create(list);
        lv_label_set_text(empty, "Put MP3s in /music");
        lv_obj_set_style_text_color(empty, lv_color_hex(0xAAAAAA), 0);
    }
    if (s_photos.count) {
        lv_obj_t *hint = lv_label_create(s_overlay);
        lv_label_set_text_fmt(hint, "%d photos in /photos (frame when idle)", s_photos.count);
        lv_obj_set_style_text_color(hint, lv_color_hex(0xAAAAAA), 0);
    }
}

/* ------------------------------------------------------------ frame task */

static bool night_now(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year < 124) return false;   /* clock not set yet */
    return tm.tm_hour >= NIGHT_START_H || tm.tm_hour < NIGHT_END_H;
}

static void frame_task(void *arg)
{
    (void)arg;
    int64_t shown_us = 0;
    int64_t poked_us = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        int64_t now = esp_timer_get_time();
        if (s_overlay && s_now_label && muse_board->display_lock(0)) {
            if (s_play_idx >= 0 && s_play_idx < s_tracks.count) {
                lv_label_set_text_fmt(s_now_label, "%s %s  %u:%02u / %u:%02u",
                                      s_paused ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY,
                                      s_tracks.names[s_play_idx],
                                      (unsigned)s_played_s / 60, (unsigned)s_played_s % 60,
                                      (unsigned)s_total_s / 60, (unsigned)s_total_s % 60);
            } else {
                lv_label_set_text(s_now_label, s_status);
            }
            muse_board->display_unlock();
        }
        /* Keep the panel/codecs awake while music plays or the frame shows. */
        if ((s_playing && !s_paused) || s_frame) {
            if (now - poked_us > 20 * 1000000LL) {
                muse_state_poke();
                poked_us = now;
            }
        }
        if (s_frame) {
            bool leave = voice_busy() || night_now() || muse_state_asleep();
            if (leave) {
                if (muse_board->display_lock(-1)) {
                    frame_close();
                    muse_board->display_unlock();
                }
                continue;
            }
            if (now - shown_us > (int64_t)FRAME_HOLD_S * 1000000) {
                shown_us = now;
                s_photo_idx = (s_photo_idx + 1) % s_photos.count;
                if (muse_board->display_lock(-1)) {
                    if (!frame_show(s_photo_idx)) {
                        /* Skip a bad file next round. */
                        ESP_LOGW(TAG, "photo %d failed", s_photo_idx);
                    }
                    muse_board->display_unlock();
                }
            }
            continue;
        }
        /* Open after idle, unless something else owns the screen. */
        if (s_photos.count == 0 || s_overlay || night_now() || muse_state_asleep()) continue;
        if (muse_state_mode(NULL) != MUSE_MODE_IDLE) continue;
        if (muse_state_idle_secs() < FRAME_IDLE_S) continue;
        if (muse_board->display_lock(-1)) {
            if (frame_open()) shown_us = now;
            muse_board->display_unlock();
        }
    }
}

void muse_sd175_start(void)
{
    mount_card();
    xTaskCreatePinnedToCore(player_task, "sd_player", 8192, NULL, 4, NULL, 1);
    xTaskCreatePinnedToCore(frame_task, "sd_frame", 6144, NULL, 3, NULL, 0);
}

#endif /* CONFIG_MUSE_SD175 */
