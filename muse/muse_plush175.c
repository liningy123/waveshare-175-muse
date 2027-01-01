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

/*
 * Test 1.0 plush home (Waveshare 1.75): whole-character frame
 * animation on the face. frames.bin sits raw in the "files" partition
 * (0xD30000; flashing it replaces the LittleFS avatar cache there --
 * avatar_files.c refuses to format a non-blank partition, so nothing
 * else writes over it). The pack is mmap'd once and each JPEG is
 * decoded by the ROM TJpgDec straight into a 316x264 face_bg buffer
 * muse_ui borrows from us and places at (75,202) on the 466 panel;
 * the frame tick invalidates just that region. One buffer, no copy
 * (a second does not fit beside the session): 1.0.7 handshakes
 * instead -- the next decode waits, bounded, until LVGL has
 * rendered the handed-over frame (muse_ui_face_bg_presented), so
 * a call's mouth frames can no longer land mid-render and tear
 * the character, at no extra buffer cost to call audio/TTS.
 * 1.0.2: the buffer is one frame, not the whole panel (434,312 B);
 * the saving funds the session/call allocations, which 1.0.1 starved
 * into "Out of memory" / "no memory for calls". 1.0.3 shrinks the
 * frame to 316x264 (166,848 B, another 78,912 B back) and re-encodes
 * 4:2:0, so idle decode should fall from 1.0.2's measured
 * 92.8 ms to ~55-65 ms (call decode was 175-375 ms under load).
 *
 * Pacing (muse_plush175.h): idle 10 fps on the smile segments only
 * (1.0.5: 0..29 + 52..59, waving arm composited into those frames;
 * the mouth never opens while nobody speaks), local-TTS read-aloud
 * 7 fps and live call 3 fps on the mouth-open segment,
 * held while the playback level is inaudible. Decoding runs on
 * Core 0 at low priority (LVGL is Core 1 prio 5), pauses whenever
 * the picture is not actually up (dark, other tile, reply page,
 * settings overlay, card), and logs decode cost every 10 s so
 * smoothness is measured on hardware, not claimed.
 */
#include "muse_plush175.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "rom/tjpgd.h"
#include "sdkconfig.h"

#include "muse_state.h"
#include "muse_ui.h"
#include "muse_voice.h"
#if CONFIG_MUSE_LINGTTS175
#include "muse_lingtts175.h"
#endif

#if CONFIG_LV_USE_TJPGD
/* Same guard as mg_face_jpeg.c: LVGL's TJpgDec overrides the ROM's
 * with an incompatible JDEC layout; keep it off on this board. */
#error "CONFIG_LV_USE_TJPGD overrides the ROM jd_prepare/jd_decomp with an incompatible JDEC layout; keep it off on the Waveshare 1.75 (sdkconfig.muse-ning-local)"
#endif

static const char *TAG = "plush175";

#define PLUSH_POOL 3100   /* TJpgDec work area (mg_face_jpeg.c's) */

static const uint8_t *s_base;
static muse_plush_pack_t s_pack;
static uint16_t *s_buf;          /* 316x264 RGB565 (166,848 B), PSRAM, ours for good */
static void *s_pool;

typedef struct {
    const uint8_t *src;
    size_t len, pos;
} plush_jdev_t;

static UINT plush_in(JDEC *jd, BYTE *buf, UINT len)
{
    plush_jdev_t *d = jd->device;
    size_t left = d->len - d->pos;
    UINT n = len < left ? len : (UINT)left;
    if (buf && n) {
        memcpy(buf, d->src + d->pos, n);
    }
    d->pos += n;
    return n;
}

/* Changed-pixel bbox of the frame being decoded (1.0.6): LVGL
 * repaints only this instead of the whole 316x264 every frame --
 * idle micro-move touches a fraction of the fur, and the full
 * repaint + panel flush on Core 1 was half the perceived lag. */
static int s_diff_x1, s_diff_y1, s_diff_x2, s_diff_y2;

/* RGB888 blocks -> RGB565 in the face_bg buffer. Pixel pairs in
 * one 32-bit store (PSRAM is the slow path), diff tracked inline. */
static UINT plush_out(JDEC *jd, void *bitmap, JRECT *rect)
{
    (void)jd;
    int rw = rect->right - rect->left + 1;
    const uint8_t *rgb = bitmap;
    for (int y = rect->top; y <= rect->bottom; y++) {
        uint16_t *row = s_buf + (size_t)y * MUSE_PLUSH_FRAME_W + rect->left;
        const uint8_t *p = rgb + (size_t)(y - rect->top) * rw * 3;
        int x = 0;
        for (; x + 1 < rw; x += 2, p += 6) {
            uint32_t pair =
                (uint32_t)(uint16_t)(((p[0] & 0xF8) << 8) |
                                     ((p[1] & 0xFC) << 3) | (p[2] >> 3)) |
                ((uint32_t)(uint16_t)(((p[3] & 0xF8) << 8) |
                                       ((p[4] & 0xFC) << 3) | (p[5] >> 3))
                 << 16);
            uint32_t old;
            memcpy(&old, row + x, 4);
            if (old != pair) {
                memcpy(row + x, &pair, 4);
                int ax = rect->left + x;
                if (ax < s_diff_x1) s_diff_x1 = ax;
                if (ax + 1 > s_diff_x2) s_diff_x2 = ax + 1;
                if (y < s_diff_y1) s_diff_y1 = y;
                if (y > s_diff_y2) s_diff_y2 = y;
            }
        }
        if (x < rw) {
            uint16_t px = (uint16_t)(((p[0] & 0xF8) << 8) |
                                     ((p[1] & 0xFC) << 3) | (p[2] >> 3));
            if (row[x] != px) {
                row[x] = px;
                int ax = rect->left + x;
                if (ax < s_diff_x1) s_diff_x1 = ax;
                if (ax > s_diff_x2) s_diff_x2 = ax;
                if (y < s_diff_y1) s_diff_y1 = y;
                if (y > s_diff_y2) s_diff_y2 = y;
            }
        }
    }
    return 1;
}

static bool plush_decode(uint16_t frame)
{
    uint32_t len;
    const uint8_t *jpg = muse_plush_frame(s_base, &s_pack, frame, &len);
    plush_jdev_t d = { .src = jpg, .len = len };
    JDEC jd = {0};
    if (jd_prepare(&jd, plush_in, s_pool, PLUSH_POOL, &d) != JDR_OK ||
        jd.width != MUSE_PLUSH_FRAME_W || jd.height != MUSE_PLUSH_FRAME_H) {
        return false;
    }
    s_diff_x1 = MUSE_PLUSH_FRAME_W;
    s_diff_y1 = MUSE_PLUSH_FRAME_H;
    s_diff_x2 = -1;
    s_diff_y2 = -1;
    return jd_decomp(&jd, plush_out, 0) == JDR_OK;
}

/* What Muse is doing, as a pacing mode. In a call but not speaking
 * (listening/thinking) the smile loop runs at call pace (mouth
 * closed, 1.0.5): the caller gets the period from `pace` and the
 * segment from the return. */
static muse_plush_mode_t plush_mode(muse_plush_mode_t *pace)
{
    if (muse_voice_in_call()) {
        *pace = MUSE_PLUSH_CALL;
        return muse_voice_call_view() == MUSE_VOICE_VIEW_SPEAKING
                   ? MUSE_PLUSH_CALL
                   : MUSE_PLUSH_IDLE;
    }
#if CONFIG_MUSE_LINGTTS175
    if (muse_lingtts175_speaking()) {
        *pace = MUSE_PLUSH_TTS;
        return MUSE_PLUSH_TTS;
    }
#endif
    if (muse_state_mode(NULL) == MUSE_MODE_SPEAKING) {
        *pace = MUSE_PLUSH_TTS;
        return MUSE_PLUSH_TTS;
    }
    *pace = MUSE_PLUSH_IDLE;
    return MUSE_PLUSH_IDLE;
}

static void plush_task(void *arg)
{
    (void)arg;
    uint16_t frame = 0;
    int shown_frame = -1;   /* 1.0.11: frame already in the buffer */
    int64_t next_us = esp_timer_get_time();
    int64_t quiet_since_us = 0;
    int64_t stat_since_us = next_us;
    uint32_t stat_frames = 0;
    int64_t stat_decode_us = 0, stat_decode_max_us = 0;
    uint32_t stat_present_timeouts = 0;   /* 1.0.7 handshake */
    bool repaint_whole = false;   /* a timeout may have left stale patches */
    for (;;) {
        if (!muse_ui_face_bg_showing() || muse_ui_settings_open() ||
            muse_ui_card_shown()) {
            /* Covered or dark: no decode, no invalidate. Poll cheaply
             * and re-arm the schedule so resuming does not burst. */
            vTaskDelay(pdMS_TO_TICKS(400));   /* WB wb2 power: was 200 (5 wakes/s while dark) */
            next_us = esp_timer_get_time();
            quiet_since_us = 0;
            continue;
        }
        muse_plush_mode_t pace;
        muse_plush_mode_t mode = plush_mode(&pace);
        int level_milli = (int)(muse_state_level() * 1000.0f);
        int64_t now = esp_timer_get_time();
        if (mode != MUSE_PLUSH_IDLE && level_milli < MUSE_PLUSH_LEVEL_HOLD) {
            if (!quiet_since_us) {
                quiet_since_us = now;
            } else if (now - quiet_since_us > 1500000) {
                /* Some speaking paths never feed the level (live
                 * call): after 1.5 s of "silence" advance anyway so
                 * the mouth cannot freeze mid-segment. */
                level_milli = 1000;
            }
        } else {
            quiet_since_us = 0;
        }
        frame = muse_plush_next(frame, s_pack.frame_count, mode, level_milli);
        int64_t t0 = esp_timer_get_time();
        bool handed_over = false;
        /* 1.0.11 (ning: call character very laggy): a held mouth
         * frame (quiet call) used to re-decode the identical JPEG
         * every period, burning ~66 ms+ of Core 0 beside the call
         * audio for zero pixel change. Skip it; the buffer already
         * shows this frame. */
        if ((int)frame == shown_frame && !repaint_whole) {
            /* nothing to decode or hand over */
        } else if (plush_decode(frame)) {
            shown_frame = frame;
            if (repaint_whole) {
                muse_ui_face_bg_dirty();   /* whole frame: clear any stale patch */
                repaint_whole = false;
                handed_over = true;
            } else if (s_diff_x2 >= 0) {
                muse_ui_face_bg_dirty_rect(s_diff_x1, s_diff_y1,
                                           s_diff_x2, s_diff_y2);
                handed_over = true;
            }   /* identical frame: nothing handed over, nothing to wait for */
            int64_t dt = esp_timer_get_time() - t0;
            stat_frames++;
            stat_decode_us += dt;
            if (dt > stat_decode_max_us) {
                stat_decode_max_us = dt;
            }
        } else {
            ESP_LOGW(TAG, "frame %u decode failed", frame);
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        if (t0 - stat_since_us >= 10000000 && stat_frames) {
            ESP_LOGI(TAG,
                     "10s: %u frames, decode avg %lld us max %lld us, "
                     "mode %d pace %d fps, present-timeouts %u, free PSRAM %u",
                     (unsigned)stat_frames,
                     (long long)(stat_decode_us / stat_frames),
                     (long long)stat_decode_max_us, (int)mode,
                     muse_plush_fps(pace),
                     (unsigned)stat_present_timeouts,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            stat_since_us = t0;
            stat_frames = 0;
            stat_decode_us = 0;
            stat_decode_max_us = 0;
        }
        next_us += (int64_t)muse_plush_period_ms(pace) * 1000;
        now = esp_timer_get_time();
        if (next_us < now - 100000) {
            next_us = now;   /* fell behind (pause/stall): resync, no burst */
        }
        /* 1.0.2: yield unconditionally, every frame. 1.0.1 only
         * delayed when ahead of schedule; decode (~110 ms) overran
         * the 100 ms period, so it never delayed at all, IDLE0 on
         * this core never ran, and the task watchdog reset the
         * device every ~22 s. A floor of 2 ticks guarantees IDLE0
         * (and the watchdog feed) runs between every pair of
         * frames even when a frame overruns its period.
         * 1.0.7: the wait also covers the present handshake -- do
         * not decode into the borrowed buffer while LVGL may still
         * be rendering the last frame from it (the call tear).
         * Normally presented lands inside the pacing wait (frame
         * tick 40 ms + refresh); the cap only bites under extreme
         * contention, where the mouth slows instead of tearing,
         * and a timeout repaints the next frame whole so no stale
         * patch survives. Sleeping in 2 ms slices keeps IDLE0 and
         * the watchdog fed exactly as the single delay did. */
        int64_t wait_us = next_us - now;
        int64_t pace_deadline = now + (wait_us > 2000 ? wait_us : 2000);
        int64_t present_deadline = now + 300000;
        for (;;) {
            now = esp_timer_get_time();
            bool presented = !handed_over || muse_ui_face_bg_presented();
            if (now >= pace_deadline && presented) {
                break;
            }
            if (handed_over && !presented && now >= present_deadline) {
                stat_present_timeouts++;
                repaint_whole = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));   /* 1.0.11: fewer wakeups beside call audio */
        }
    }
}

/* Runs ONLY on plush_boot_task's internal stack (see
 * muse_plush175_start): esp_partition_mmap/munmap freeze the cache
 * and ESP-IDF asserts the calling task's stack is in internal DRAM
 * (s_task_stack_is_sane_when_cache_frozen) -- the muse_boot caller
 * runs on a PSRAM stack (CONFIG_MUSE_STACKS_IN_PSRAM), which is
 * exactly how test 1.0 crash-looped ~1.9 s after boot, before the
 * "plush home:" line. First-frame decode and the borrowed-buffer
 * hand-off ride along here so the whole bring-up is one task. */
static void plush_start_internal(void)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS, "files");
    if (!part) {
        ESP_LOGE(TAG, "files partition missing; plush unavailable (no pixel fallback)");
        return;
    }
    esp_partition_mmap_handle_t map;
    const void *ptr = NULL;
    if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA,
                           &ptr, &map) != ESP_OK || !ptr) {
        ESP_LOGE(TAG, "files partition unmappable; plush unavailable (no pixel fallback)");
        return;
    }
    muse_plush_pack_t pack;
    const char *why = muse_plush_pack_check(ptr, part->size, &pack);
    if (why) {
        ESP_LOGE(TAG, "%s; plush unavailable (no pixel fallback)", why);
        esp_partition_munmap(map);
        return;
    }
    if (pack.width != MUSE_PLUSH_FRAME_W || pack.height != MUSE_PLUSH_FRAME_H) {
        ESP_LOGE(TAG, "pack is %ux%u, want %dx%d; plush unavailable (no pixel fallback)",
                 pack.width, pack.height, MUSE_PLUSH_FRAME_W, MUSE_PLUSH_FRAME_H);
        esp_partition_munmap(map);
        return;
    }
    s_buf = heap_caps_calloc((size_t)MUSE_PLUSH_FRAME_W * MUSE_PLUSH_FRAME_H,
                             sizeof(uint16_t),
                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_pool = heap_caps_malloc(PLUSH_POOL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_buf || !s_pool) {
        ESP_LOGE(TAG, "no PSRAM for the face buffer; plush unavailable (no pixel fallback)");
        heap_caps_free(s_buf);
        heap_caps_free(s_pool);
        s_buf = NULL;
        s_pool = NULL;
        esp_partition_munmap(map);
        return;
    }
    s_base = ptr;
    s_pack = pack;
    if (!plush_decode(0)) {
        ESP_LOGE(TAG, "first frame decode failed; plush unavailable (no pixel fallback)");
        heap_caps_free(s_buf);
        heap_caps_free(s_pool);
        s_buf = NULL;
        s_pool = NULL;
        s_base = NULL;
        esp_partition_munmap(map);
        return;
    }
    muse_ui_face_bg_borrowed_set(s_buf);
    /* Internal stack, explicitly: this task reads mmap'd flash, and
     * a PSRAM stack panics when the cache freezes for a flash write
     * (the LingTTS worker's lesson). Plain xTaskCreatePinnedToCore
     * does not guarantee that with
     * CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y, so ask for the
     * caps. Core 0, below everything interactive. */
    if (xTaskCreatePinnedToCoreWithCaps(plush_task, "plush175", 4096, NULL, 2,
                                        NULL, 0,
                                        MALLOC_CAP_INTERNAL |
                                            MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "decoder task did not start; first frame stays");
        return;
    }
    ESP_LOGI(TAG, "plush home: %u frames %ux%u, pack %u bytes mmap'd, "
                  "idle %d fps / tts %d / call %d, free PSRAM %u",
             pack.frame_count, pack.width, pack.height,
             (unsigned)pack.total_size, MUSE_PLUSH_FPS_IDLE,
             MUSE_PLUSH_FPS_TTS, MUSE_PLUSH_FPS_CALL,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

typedef struct {
    SemaphoreHandle_t done;
} plush_boot_t;

static void plush_boot_task(void *arg)
{
    plush_boot_t *boot = arg;
    plush_start_internal();
    xSemaphoreGive(boot->done);
    vTaskDeleteWithCaps(NULL);
}

void muse_plush175_start(void)
{
    if (s_base) {
        return;   /* already up; a second mmap would leak the first */
    }
    /* The caller (muse_boot) runs on a PSRAM stack, so the mmap /
     * pack check / first frame must not run here: hand them to a
     * one-shot task with an internal stack and wait for it, keeping
     * the old synchronous contract (buffer claimed before Wi-Fi/BLE
     * fragment PSRAM). No fallback to running it inline -- that is
     * the test 1.0 crash. If the task cannot start, plush stays down
     * (no pixel fallback), same as a missing pack. */
    plush_boot_t boot = { .done = xSemaphoreCreateBinary() };
    if (!boot.done ||
        xTaskCreatePinnedToCoreWithCaps(plush_boot_task, "plush_boot", 6144,
                                        &boot, 5, NULL, 0,
                                        MALLOC_CAP_INTERNAL |
                                            MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "boot task did not start; plush unavailable (no pixel fallback)");
        if (boot.done) {
            vSemaphoreDelete(boot.done);
        }
        return;
    }
    xSemaphoreTake(boot.done, portMAX_DELAY);
    vSemaphoreDelete(boot.done);
}
