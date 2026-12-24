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

/* Bambu printer status page; see the header. Data: Home Assistant REST
 * /api/states/<entity> for the Bambu Lab integration's sensors. */

#include "muse_bambu175.h"

#if CONFIG_MUSE_BAMBU175

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "miniz.h"   /* ROM tinfl: streaming PNG inflate (v12) */
#include "nvs.h"
#include "sdmmc_cmd.h"

#include "muse_board.h"
#include "muse_state.h" /* v27: muse_state_asleep() = screen off */
#include "muse_ui.h"   /* v24: shared battery icon */
#include "muse_voice.h" /* v33: no HA polling during calls */

static const char *TAG = "bambu175";

#define NVS_NS "bambu175"
#define DEFAULT_HOST "192.168.1.100:8123"  /* placeholder: set your HA host in Settings / bambu.txt */
#define POLL_S 15
/* v13: when HA is unreachable the poll interval backs off 15 -> 30 ->
 * 60 s (cap; ning: 5 min would feel dead, 1 min is enough). Any
 * printer answering resets it to POLL_S. Overnight on v11 the board
 * knocked every 15 s for ~6.7 h and the failure counter hit 1600+. */
#define POLL_BACKOFF_MAX_S 60

typedef struct {
    const char *name;      /* shown on the page */
    const char *prefix;    /* HA entity prefix, e.g. sensor.<prefix>_print_status */
    char status[24];
    char task[128];   /* UTF-8: Chinese task names need the room */
    int progress;          /* percent, -1 unknown */
    float remain_h;
    int nozzle, bed;
    int layer, layers;     /* current_layer / total_layer_count, -1 unknown */
    bool ok;
    int fails;   /* consecutive failed polls; offline only at 3 (v5) */
    /* v9 model cover image (HA image.<prefix>_cover_image). Two PSRAM
     * buffers alternate so the UI never reads a buffer being replaced;
     * the poll task fills the inactive one and sets img_pending, the UI
     * timer applies it. Download/decode failure = colour block only. */
    char img_task[128];        /* task the current/attempted image is for */
    int img_retry;             /* polls until a failed fetch is retried;
                                  counted in poll rounds, so the v13
                                  backoff stretches it in wall time too */
    uint8_t *img_buf[2];
    uint8_t *thumb_buf[2];     /* v11 pre-decoded 82x82 ARGB8888 bitmap */
    lv_image_dsc_t img_dsc[2];
    int img_w[2], img_h[2];
    int img_cur;               /* buffer on screen, -1 none */
    volatile int img_pending;  /* buffer ready to show, -1 none */
    char img_ok_task[128];     /* v14: task the decoded cover belongs to */
    char img_diag[24];         /* last cover stage, internal/log only --
                                  v14: no longer shown on the page (ning:
                                  keep the cover block clean) */
} printer_t;

/* ning 2026-12-17: top half A1, bottom half P2S. */
static printer_t s_printers[] = {
    { .name = "A1",  .prefix = "a1_03919d4a2802267",
      .progress = -1, .remain_h = -1, .nozzle = -1, .bed = -1,
      .layer = -1, .layers = -1, .img_cur = -1, .img_pending = -1 },
    { .name = "P2S", .prefix = "p2s_22e8bj5a2100471",
      .progress = -1, .remain_h = -1, .nozzle = -1, .bed = -1,
      .layer = -1, .layers = -1, .img_cur = -1, .img_pending = -1 },
};
#define N_PRINTERS (sizeof(s_printers) / sizeof(s_printers[0]))

static volatile bool s_enabled = false;  /* v33: default off, NVS-backed */
static volatile bool s_page_visible;     /* v33: printer tile on screen */
static volatile bool s_poll_busy;        /* v34: poll round in flight (cover buffers in use) */
static volatile bool s_enabled_loaded;
static char s_host[64] = DEFAULT_HOST;
static char s_token[256];
static volatile bool s_have_data;
/* No ellipsis char: the CJK subset font has no U+2026, it showed
 * as a tofu box after the text on the real board (v14). */
static char s_note[128] = "正在连接 Home Assistant";
static char s_last_err[48] = "";   /* last HA request failure, shown on page */

/* ------------------------------------------------------------------ NVS */


/* v7: accept whatever the user wrote in bambu.txt / Settings -- with or
 * without scheme, trailing slash or path -- and keep only host:port, so
 * the request URL is always http://<host:port>/api/states/... A stray
 * "http://" prefix used to produce a wrong path and HA answered 404. */
static void normalize_host(char *host)
{
    while (*host == ' ' || *host == '\t') memmove(host, host + 1, strlen(host));
    size_t n = strlen(host);
    while (n && (host[n - 1] == ' ' || host[n - 1] == '\t')) host[--n] = 0;
    char *p = host;
    if (!strncmp(p, "http://", 7)) p += 7;
    else if (!strncmp(p, "https://", 8)) p += 8;
    if (p != host) memmove(host, p, strlen(p) + 1);
    char *slash = strchr(host, '/');
    if (slash) *slash = 0;
}

static void nvs_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof(s_host);
    if (nvs_get_str(h, "ha_host", s_host, &n) == ESP_OK)
        normalize_host(s_host);
    n = sizeof(s_token);
    if (nvs_get_str(h, "ha_token", s_token, &n) != ESP_OK) s_token[0] = 0;
    uint8_t en = 0;   /* v33 default off; new key, v32 value ignored */
    if (nvs_get_u8(h, "enabled33", &en) == ESP_OK) s_enabled = en != 0;
    s_enabled_loaded = true;
    nvs_close(h);
}

static void nvs_save(const char *key, const char *value)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, key, value);
    nvs_commit(h);
    nvs_close(h);
}

bool muse_bambu175_enabled(void)
{
    if (!s_enabled_loaded) {
        /* The UI asks before muse_bambu175_start() runs nvs_load(). */
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
            uint8_t en = 0;
            if (nvs_get_u8(h, "enabled33", &en) == ESP_OK) s_enabled = en != 0;
            nvs_close(h);
        }
        s_enabled_loaded = true;
    }
    return s_enabled;
}

void muse_bambu175_set_enabled(bool on)
{
    s_enabled = on;
    s_enabled_loaded = true;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "enabled33", on ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "printer page %s", on ? "on" : "off (no HA polling)");
}

void muse_bambu175_set_page_visible(bool visible)
{
    if (visible != s_page_visible) {
        s_page_visible = visible;
        ESP_LOGI(TAG, "printer page %s", visible ? "visible, polling"
                                                  : "hidden, HA idle");
    }
}

void muse_bambu175_host(char *out, unsigned size) { strlcpy(out, s_host, size); }
bool muse_bambu175_has_token(void) { return s_token[0] != 0; }

void muse_bambu175_set_host(const char *host)
{
    if (host && host[0]) {
        strlcpy(s_host, host, sizeof(s_host));
        normalize_host(s_host);
        if (s_host[0]) nvs_save("ha_host", s_host);
    }
}

void muse_bambu175_set_token(const char *token)
{
    if (token && token[0]) {
        strlcpy(s_token, token, sizeof(s_token));
        nvs_save("ha_token", s_token);
    }
}

/* Optional SD config: /sdcard/bambu.txt, line 1 host:port, line 2 token.
 * Lets the long token be pasted from a computer instead of typed.
 * v4 removed the SD music/photo module, so mount the card here just long
 * enough to read this one file (never formatting it), then unmount. */
static void sd_config(void)
{
    /* 1.11: host/token live in NVS (bambu175) once imported; the TF
     * card is only a first-time import path, so a stale card can no
     * longer overwrite the stored config on every boot. */
    if (s_token[0]) {
        ESP_LOGI(TAG, "config from NVS, SD import skipped");
        return;
    }
    FILE *f = fopen("/sdcard/bambu.txt", "r");
    sdmmc_card_t *card = NULL;
    if (!f) {
        const esp_vfs_fat_sdmmc_mount_config_t mount_config = {
            .format_if_mount_failed = false,
            .max_files = 2,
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
        if (esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot, &mount_config, &card) != ESP_OK) {
            return;   /* no card: token comes from Settings/NVS instead */
        }
        f = fopen("/sdcard/bambu.txt", "r");
        if (!f) {
            esp_vfs_fat_sdcard_unmount("/sdcard", card);
            return;
        }
    }
    char line[300];
    if (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) muse_bambu175_set_host(line);
    }
    if (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) muse_bambu175_set_token(line);
    }
    fclose(f);
    if (card) esp_vfs_fat_sdcard_unmount("/sdcard", card);
    ESP_LOGI(TAG, "config read from /sdcard/bambu.txt");
}

/* --------------------------------------------------------------- HA poll */

typedef struct { char *buf; size_t len, cap; bool overflow; } sink_t;

static esp_err_t on_http(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data_len > 0) {
        sink_t *s = evt->user_data;
        if (s->len + (size_t)evt->data_len < s->cap) {
            memcpy(s->buf + s->len, evt->data, (size_t)evt->data_len);
            s->len += (size_t)evt->data_len;
            s->buf[s->len] = 0;
        } else {
            s->overflow = true;
        }
    }
    return ESP_OK;
}

/* GET one entity's state string into out. False on any failure.
 * v5: 8 s timeout (was 4 s) -- the proxied Wi-Fi path is occasionally slow,
 * and a single slow reply used to flip the page to offline. */
static bool ha_state_once(const char *entity, char *out, size_t size)
{
    char url[160];
    snprintf(url, sizeof(url), "http://%s/api/states/%s", s_host, entity);
    static char body[2048];
    sink_t sink = { body, 0, sizeof(body), false };
    body[0] = 0;
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = on_http,
        .user_data = &sink,
        .timeout_ms = 8000,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        strlcpy(s_last_err, "连接失败", sizeof(s_last_err));
        return false;
    }
    char auth[280];
    snprintf(auth, sizeof(auth), "Bearer %s", s_token);
    esp_http_client_set_header(c, "Authorization", auth);
    esp_err_t err = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (err != ESP_OK) {
        /* ESP_ERR_HTTP_CONNECT / _TIMEOUT etc. -- keep it short for screen */
        snprintf(s_last_err, sizeof(s_last_err), "%s",
                 err == ESP_ERR_TIMEOUT ? "请求超时" : esp_err_to_name(err));
        return false;
    }
    if (status != 200) {
        snprintf(s_last_err, sizeof(s_last_err), "HTTP %d", status);
        return false;
    }
    const char *p = strstr(body, "\"state\":");
    if (!p) {
        strlcpy(s_last_err, "数据异常", sizeof(s_last_err));
        return false;
    }
    p = strchr(p + 8, '"');
    if (!p) return false;
    const char *end = strchr(++p, '"');
    if (!end || (size_t)(end - p) >= size) return false;
    memcpy(out, p, (size_t)(end - p));
    out[end - p] = 0;
    return true;
}

/* One automatic retry: transient failures are common on this network and
 * must not read as "disconnected" on screen. */
static bool ha_state(const char *entity, char *out, size_t size)
{
    if (ha_state_once(entity, out, size)) return true;
    vTaskDelay(pdMS_TO_TICKS(500));
    return ha_state_once(entity, out, size);
}


/* ------------------------------------------------------- cover image */
/* v9: model preview from the Bambu integration's cover image entity
 * (image.<prefix>_cover_image, entity_picture attribute). Fetched only
 * when the task name changes (retry every ~4 polls after a failure),
 * never on the 15 s cycle. Any failure leaves the status-colour block. */

#define COVER_MAX_BYTES (256 * 1024)
#define COVER_MAX_DIM 1024

static int s_cover_http;
static bool ha_get(const char *path, char *buf, size_t cap, size_t *out_len)
{
    char url[512];
    snprintf(url, sizeof(url), "http://%s%s", s_host, path);
    sink_t sink = { buf, 0, cap, false };
    buf[0] = 0;
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = on_http,
        .user_data = &sink,
        .timeout_ms = 10000,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    char auth[280];
    snprintf(auth, sizeof(auth), "Bearer %s", s_token);
    esp_http_client_set_header(c, "Authorization", auth);
    esp_err_t err = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    s_cover_http = err != ESP_OK ? -1 : status;
    if (err != ESP_OK || status != 200 || sink.overflow) {
        ESP_LOGW(TAG, "cover GET %s err=%s status=%d overflow=%d",
                 path, esp_err_to_name(err), status, sink.overflow);
        return false;
    }
    *out_len = sink.len;
    return true;
}

static bool cover_dims(const uint8_t *d, size_t n, int *w, int *h)
{
    static const uint8_t png_magic[] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    if (n > 24 && !memcmp(d, png_magic, sizeof(png_magic))) {
        *w = (d[16] << 24) | (d[17] << 16) | (d[18] << 8) | d[19];
        *h = (d[20] << 24) | (d[21] << 16) | (d[22] << 8) | d[23];
        return true;
    }
    if (n > 4 && d[0] == 0xFF && d[1] == 0xD8) {   /* JPEG: scan for SOF */
        size_t i = 2;
        while (i + 9 < n) {
            if (d[i] != 0xFF) { i++; continue; }
            uint8_t marker = d[i + 1];
            if (marker >= 0xC0 && marker <= 0xCF &&
                marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
                *h = (d[i + 5] << 8) | d[i + 6];
                *w = (d[i + 7] << 8) | d[i + 8];
                return true;
            }
            size_t seg = ((size_t)d[i + 2] << 8) | d[i + 3];
            if (seg < 2) return false;
            i += 2 + seg;
        }
    }
    return false;
}

/* v11: LVGL image cache is disabled (LV_CACHE_DEF_SIZE=0), so a raw
 * PNG source was re-decoded on EVERY redraw -- during a tileview swipe
 * that meant decoding both covers per frame, the page-change jank ning
 * reported. Decode once here (poll task) and downscale to an 82x82
 * ARGB8888 bitmap; redraws then only blit.
 *
 * v12: v11 decoded with lodepng_decode32(), which needs the whole
 * frame as one allocation -- 512x512x4 = 1 MB via lv_malloc in PSRAM.
 * On the real board that block is not reliably available (frame
 * buffers/LVGL/audio hold PSRAM), so the cover showed DECODE. Now the
 * common PNG shapes (8-bit grey/RGB/palette/grey+alpha/RGBA,
 * non-interlaced -- what HA's Bambu cover is) stream through the ROM
 * tinfl inflater row by row and sample straight into the thumbnail:
 * two row buffers plus tinfl's 32 KB dictionary, no megabyte block.
 * Anything else falls back to lodepng (and its buffer is released
 * with lv_free, matching lv_malloc -- v11 used plain free()).
 *
 * v14: the A1 cover (512x512 RGBA, one IDAT) still showed DECODE83
 * (lodepng alloc fail) because the stream path itself failed first:
 * each tinfl call was capped at 4096 output bytes (LZ back-references
 * crossing that cut read the wrong history in the wrapping dict, so
 * the Adler32 check failed), and a single-IDAT stream was fed without
 * TINFL_FLAG_HAS_MORE_INPUT (the ROM tinfl then reads zeros past the
 * input and never finishes -- see muse_ui_fb.c). Now each call gets
 * the dict's full remaining room, HAS_MORE_INPUT is always set, and
 * PARSE_ZLIB_HEADER only on the first feed. Large images no longer
 * fall back to lodepng's whole-frame allocation at all; the diag
 * small text reports the stream stage instead (STRM<code>). */
extern unsigned lodepng_decode32(unsigned char **out, unsigned *w,
                                 unsigned *h, const unsigned char *in,
                                 size_t insize);

#define THUMB_PX 82

static void thumb_dims(int w, int h, int *tw, int *th)
{
    *tw = THUMB_PX; *th = THUMB_PX;
    if (w > h) *th = THUMB_PX * h / w;
    else       *tw = THUMB_PX * w / h;
    if (*tw < 1) *tw = 1;
    if (*th < 1) *th = 1;
}

static bool thumb_alloc(printer_t *pr, int slot)
{
    if (!pr->thumb_buf[slot])
        pr->thumb_buf[slot] = heap_caps_malloc(THUMB_PX * THUMB_PX * 4,
                                               MALLOC_CAP_SPIRAM);
    return pr->thumb_buf[slot] != NULL;
}

static void thumb_finish(printer_t *pr, int slot, int tw, int th)
{
    lv_image_dsc_t *dsc = &pr->img_dsc[slot];
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_ARGB8888;
    dsc->header.w = tw;
    dsc->header.h = th;
    dsc->header.stride = tw * 4;
    dsc->data_size = (size_t)tw * th * 4;
    dsc->data = pr->thumb_buf[slot];
    pr->img_w[slot] = tw;
    pr->img_h[slot] = th;
}

/* One source pixel -> BGRA in the thumbnail (LVGL ARGB8888 order). */
static void put_px(uint8_t *o, const uint8_t *px, int color_type,
                   const uint8_t *plte, int plte_n, const uint8_t *trns,
                   int trns_n)
{
    uint8_t r = 0, g = 0, b = 0, a = 255;
    switch (color_type) {
    case 0: r = g = b = px[0]; break;
    case 2: r = px[0]; g = px[1]; b = px[2]; break;
    case 3:
        if (px[0] < plte_n) {
            r = plte[px[0] * 3]; g = plte[px[0] * 3 + 1];
            b = plte[px[0] * 3 + 2];
        }
        if (px[0] < trns_n) a = trns[px[0]];
        break;
    case 4: r = g = b = px[0]; a = px[1]; break;
    default: r = px[0]; g = px[1]; b = px[2]; a = px[3]; break;  /* 6 */
    }
    o[0] = b; o[1] = g; o[2] = r; o[3] = a;
}

static int paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : (pb <= pc ? b : c);
}

/* Streaming PNG -> thumbnail. Returns 0 on success; negative stage
 * codes shown on screen as STRM<code> (v14): -1 unsupported PNG shape,
 * -2 allocation, -3 chunk walk, -4 tinfl error, -5 stream ended short
 * (rows/thumbnail incomplete), -6 no progress. */
static int make_thumb_stream(printer_t *pr, int slot, const uint8_t *png,
                             size_t len, int src_w, int src_h)
{
    /* Walk chunks once: IHDR facts, PLTE/tRNS, total IDAT payload. */
    int bit_depth = 0, color_type = -1, interlace = 1;
    const uint8_t *plte = NULL, *trns = NULL;
    int plte_n = 0, trns_n = 0;
    size_t pos = 8, idat_total = 0;
    bool saw_idat = false;
    while (pos + 12 <= len) {
        uint32_t clen = ((uint32_t)png[pos] << 24) | (png[pos + 1] << 16) |
                        (png[pos + 2] << 8) | png[pos + 3];
        const uint8_t *type = png + pos + 4;
        const uint8_t *data = png + pos + 8;
        if (pos + 12 + clen > len) return -3;
        if (!memcmp(type, "IHDR", 4) && clen >= 13) {
            bit_depth = data[8]; color_type = data[9];
            interlace = data[12];
        } else if (!memcmp(type, "PLTE", 4)) {
            plte = data; plte_n = clen / 3;
        } else if (!memcmp(type, "tRNS", 4)) {
            trns = data; trns_n = clen;
        } else if (!memcmp(type, "IDAT", 4)) {
            saw_idat = true;
            idat_total += clen;
        } else if (!memcmp(type, "IEND", 4)) {
            break;
        }
        pos += 12 + clen;
    }
    int channels;
    switch (color_type) {
    case 0: case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 2: channels = 3; break;
    case 6: channels = 4; break;
    default: return -1;
    }
    if (!saw_idat || bit_depth != 8 || interlace != 0) return -1;
    if (color_type == 3 && !plte) return -1;

    int tw, th;
    thumb_dims(src_w, src_h, &tw, &th);
    if (!thumb_alloc(pr, slot)) return -2;
    uint8_t *dst = pr->thumb_buf[slot];

    size_t row_bytes = (size_t)src_w * channels;
    /* tinfl: decompressor (+ slack, ROM struct may be larger than the
     * header's -- same guard as muse_ui_fb.c) and its 32 KB wrapping
     * dictionary (+ spare for the ROM's stray 3-byte write). The IDAT
     * payloads are joined into one contiguous zlib stream first (v14):
     * PNG may split it across chunks arbitrarily, and tinfl must see
     * one stream with no chunk headers in between. */
    tinfl_decompressor *dec = heap_caps_malloc(sizeof(*dec) + 1024,
                                               MALLOC_CAP_SPIRAM);
    uint8_t *dict = heap_caps_malloc(TINFL_LZ_DICT_SIZE + 8,
                                     MALLOC_CAP_SPIRAM);
    uint8_t *row = heap_caps_malloc(row_bytes + 1, MALLOC_CAP_SPIRAM);
    uint8_t *prev = heap_caps_calloc(1, row_bytes, MALLOC_CAP_SPIRAM);
    uint8_t *zlib = heap_caps_malloc(idat_total ? idat_total : 1,
                                     MALLOC_CAP_SPIRAM);
    if (!dec || !dict || !row || !prev || !zlib) {
        free(dec); free(dict); free(row); free(prev); free(zlib);
        return -2;
    }
    size_t zlib_len = 0;
    pos = 8;
    while (pos + 12 <= len) {
        uint32_t clen = ((uint32_t)png[pos] << 24) | (png[pos + 1] << 16) |
                        (png[pos + 2] << 8) | png[pos + 3];
        if (pos + 12 + clen > len) break;
        if (!memcmp(png + pos + 4, "IDAT", 4)) {
            memcpy(zlib + zlib_len, png + pos + 8, clen);
            zlib_len += clen;
        } else if (!memcmp(png + pos + 4, "IEND", 4)) {
            break;
        }
        pos += 12 + clen;
    }
    tinfl_init(dec);

    int rc = -5;
    /* v15 hard bounds: this runs in the poll task, and v14's loop had
     * no iteration/output cap -- a tinfl that keeps returning
     * HAS_MORE_OUTPUT without DONE (input exhausted, HAS_MORE_INPUT
     * still set) would spin here forever, the poll round never
     * returns, and the page stays on the connecting note. Cap both
     * iterations and total output at what a valid PNG can produce. */
    size_t out_total = 0;
    const size_t out_cap = (size_t)src_h * (row_bytes + 1) + 65536;
    int iter = 0;
    size_t row_fill = 0;      /* bytes of the current scanline held */
    int src_y = 0, dst_y = 0; /* next source row / thumbnail row */
    size_t dict_pos = 0;      /* write position in the wrapping dict */
    size_t in_off = 0;
    bool first_feed = true, done = false;

    while (!done) {
        if (++iter > 20000 || out_total > out_cap) { rc = -6; goto out; }
        if ((iter & 63) == 0) vTaskDelay(1);  /* let WDT/other tasks in */
        size_t in_len = zlib_len - in_off;
        /* v14: the dict's full remaining room, never a 4096 cut (see
         * the section comment); HAS_MORE_INPUT always, so the ROM
         * tinfl stops at the input end instead of reading zeros past
         * it; the zlib header is parsed on the first feed only. */
        size_t out_len = TINFL_LZ_DICT_SIZE - dict_pos;
        mz_uint32 flags = TINFL_FLAG_HAS_MORE_INPUT;
        if (first_feed) flags |= TINFL_FLAG_PARSE_ZLIB_HEADER;
        first_feed = false;
        tinfl_status st = tinfl_decompress(
            dec, zlib + in_off, &in_len, dict, dict + dict_pos,
            &out_len, flags);
        in_off += in_len;
        out_total += out_len;
        /* Consume produced bytes into scanlines before the next call
         * may wrap over them in the dict. */
        size_t got = out_len, off = 0;
        while (off < got && src_y < src_h) {
            size_t need = row_bytes + 1 - row_fill;
            size_t take = got - off < need ? got - off : need;
            memcpy(row + row_fill, dict + dict_pos + off, take);
            row_fill += take;
            off += take;
            if (row_fill == row_bytes + 1) {
                /* Unfilter in place (row[0] = filter type). */
                uint8_t *cur = row + 1;
                int f = row[0];
                for (size_t i = 0; i < row_bytes; i++) {
                    int a = i >= (size_t)channels ? cur[i - channels] : 0;
                    int b = prev[i];
                    int c = i >= (size_t)channels ? prev[i - channels] : 0;
                    int v = cur[i];
                    switch (f) {
                    case 1: v += a; break;
                    case 2: v += b; break;
                    case 3: v += (a + b) / 2; break;
                    case 4: v += paeth(a, b, c); break;
                    default: break;   /* 0 none; bad type: as-is */
                    }
                    cur[i] = (uint8_t)v;
                }
                /* Sample every thumbnail row that maps here. */
                while (dst_y < th && dst_y * src_h / th == src_y) {
                    uint8_t *o = dst + (size_t)dst_y * tw * 4;
                    for (int x = 0; x < tw; x++)
                        put_px(o + (size_t)x * 4,
                               cur + (size_t)(x * src_w / tw) * channels,
                               color_type, plte, plte_n, trns, trns_n);
                    dst_y++;
                }
                memcpy(prev, cur, row_bytes);
                row_fill = 0;
                src_y++;
            }
        }
        dict_pos = (dict_pos + got) % TINFL_LZ_DICT_SIZE;
        if (st == TINFL_STATUS_DONE) { done = true; break; }
        if (st < TINFL_STATUS_DONE) {
            ESP_LOGW(TAG, "cover %s: tinfl status %d at %u/%u in, row %d/%d",
                     pr->name, (int)st, (unsigned)in_off,
                     (unsigned)zlib_len, src_y, src_h);
            rc = -4;
            goto out;
        }
        if (st == TINFL_STATUS_NEEDS_MORE_INPUT) break;  /* stream short */
        /* HAS_MORE_OUTPUT: drain with the input remainder (possibly
         * none -- a pending match copy still has bytes to give). */
        if (in_len == 0 && got == 0) { rc = -6; goto out; }
    }
    if (done && src_y >= src_h && dst_y >= th) rc = 0;
out:
    free(dec); free(dict); free(row); free(prev); free(zlib);
    if (rc == 0) thumb_finish(pr, slot, tw, th);
    return rc;
}

/* Returns 0 on success. On failure: a negative stream stage code
 * (shown as STRM<code>), or -- small images only -- a positive
 * lodepng error code (DECODE<code>; 999 when even the fallback could
 * not allocate), so a photo of the page identifies the stage.
 * v14: a large image never falls back to lodepng_decode32: its
 * whole-frame block (512x512x4 = 1 MB) is exactly what failed as
 * DECODE83 on the board. Only a frame of at most 256 KB may. */
#define LODEPNG_FALLBACK_MAX (256 * 1024)
static int make_thumb(printer_t *pr, int slot, const uint8_t *png,
                      size_t len, int src_w, int src_h)
{
    int rc = make_thumb_stream(pr, slot, png, len, src_w, src_h);
    if (rc == 0) return 0;
    if ((size_t)src_w * (size_t)src_h * 4 > LODEPNG_FALLBACK_MAX) {
        ESP_LOGW(TAG, "cover %s: stream decode rc=%d, no lodepng fallback "
                 "for %dx%d", pr->name, rc, src_w, src_h);
        return rc;
    }
    ESP_LOGW(TAG, "cover %s: stream decode rc=%d, lodepng fallback",
             pr->name, rc);
    unsigned char *rgba = NULL;
    unsigned w = 0, h = 0;
    unsigned err = lodepng_decode32(&rgba, &w, &h, png, len);
    if (err != 0 || !rgba) return err ? (int)err : 999;
    if ((int)w != src_w || (int)h != src_h) { lv_free(rgba); return 998; }
    int tw, th;
    thumb_dims((int)w, (int)h, &tw, &th);
    if (!thumb_alloc(pr, slot)) { lv_free(rgba); return 999; }
    uint8_t *dst = pr->thumb_buf[slot];
    for (int y = 0; y < th; y++) {
        const unsigned char *rowp = rgba + (size_t)(y * h / th) * w * 4;
        for (int x = 0; x < tw; x++) {
            const unsigned char *px = rowp + (size_t)(x * w / tw) * 4;
            uint8_t *o = dst + ((size_t)y * tw + x) * 4;
            o[0] = px[2]; o[1] = px[1]; o[2] = px[0]; o[3] = px[3];
        }
    }
    lv_free(rgba);
    thumb_finish(pr, slot, tw, th);
    return 0;
}

static void fetch_cover(printer_t *pr)
{
    if (!pr->task[0]) return;
    /* v15: only fetch while a print is actually going. On finish/idle
     * the page shows the printer icon by design, so downloading and
     * decoding a cover then is pure risk -- in v14 the A1 (finish,
     * cover present in HA) decode ran on the very first poll round,
     * before the connecting note could clear. */
    if (strcmp(pr->status, "running") && strcmp(pr->status, "prepare") &&
        strcmp(pr->status, "slicing") && strcmp(pr->status, "pause"))
        return;
    if (!strcmp(pr->task, pr->img_task)) {
        if (pr->img_retry > 0 && --pr->img_retry > 0) return;
        if (pr->img_cur >= 0 || pr->img_pending >= 0) return;
        /* previous attempt failed and the retry delay elapsed: retry */
    }
    strlcpy(pr->img_task, pr->task, sizeof(pr->img_task));
    pr->img_retry = 4;

    char path[256];
    snprintf(path, sizeof(path), "/api/states/image.%s_cover_image", pr->prefix);
    static char body[8192];
    size_t len = 0;
    if (!ha_get(path, body, sizeof(body), &len)) {
        snprintf(pr->img_diag, sizeof(pr->img_diag), "ENT %d", s_cover_http);
        return;
    }
    if (strstr(body, "\"state\": \"unavailable\"") ||
        strstr(body, "\"state\":\"unavailable\"")) {
        /* Normal, not a fault (v14): HA has no cover for this printer
         * (its camera/cover is unavailable, e.g. P2S idle with no
         * task image). Retry at low frequency only -- 20 poll rounds
         * is about 5 minutes at the 15 s poll -- instead of knocking
         * every minute. A task-name change retries at once. */
        strlcpy(pr->img_diag, "NOIMG", sizeof(pr->img_diag));
        pr->img_retry = 20;
        return;
    }
    const char *p = strstr(body, "\"entity_picture\":");
    if (!p) { strlcpy(pr->img_diag, "NOENT", sizeof(pr->img_diag)); return; }
    p = strchr(p + 17, '"');
    if (!p) { strlcpy(pr->img_diag, "PARSE", sizeof(pr->img_diag)); return; }
    const char *end = strchr(++p, '"');
    if (!end || (size_t)(end - p) >= sizeof(path)) {
        strlcpy(pr->img_diag, "PARSE2", sizeof(pr->img_diag));
        return;
    }
    memcpy(path, p, (size_t)(end - p));
    path[end - p] = 0;
    /* JSON may escape slashes */
    for (char *q = path; (q = strstr(q, "\\/")) != NULL; )
        memmove(q, q + 1, strlen(q));

    int slot = pr->img_cur == 0 ? 1 : 0;
    if (!pr->img_buf[slot]) {
        pr->img_buf[slot] = heap_caps_malloc(COVER_MAX_BYTES, MALLOC_CAP_SPIRAM);
        if (!pr->img_buf[slot]) {
            strlcpy(pr->img_diag, "NOMEM", sizeof(pr->img_diag));
            return;
        }
    }
    if (!ha_get(path, (char *)pr->img_buf[slot], COVER_MAX_BYTES, &len)) {
        snprintf(pr->img_diag, sizeof(pr->img_diag), "IMG %d", s_cover_http);
        /* v32: the 256 KB raw buffer is transient (see below); do not
         * keep it resident between cover fetches. Two printers x two
         * slots held up to 1 MB of PSRAM forever and starved the chat
         * session (v31 "Out of memory" at ~300 KB free). */
        heap_caps_free(pr->img_buf[slot]);
        pr->img_buf[slot] = NULL;
        return;
    }
    int w = 0, h = 0;
    if (!cover_dims(pr->img_buf[slot], len, &w, &h) ||
        w < 8 || h < 8 || w > COVER_MAX_DIM || h > COVER_MAX_DIM) {
        ESP_LOGW(TAG, "cover %s: bad image %dx%d %u bytes",
                 pr->name, w, h, (unsigned)len);
        snprintf(pr->img_diag, sizeof(pr->img_diag), "BAD %u", (unsigned)len);
        heap_caps_free(pr->img_buf[slot]);
        pr->img_buf[slot] = NULL;
        return;
    }
    static const uint8_t png_magic[] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    if (len > 8 && !memcmp(pr->img_buf[slot], png_magic, sizeof(png_magic))) {
        int derr = make_thumb(pr, slot, pr->img_buf[slot], len, w, h);
        /* v32: the thumbnail (thumb_buf, 27 KB) is the only thing the
         * UI draws; the 256 KB PNG source is dead after decoding. */
        heap_caps_free(pr->img_buf[slot]);
        pr->img_buf[slot] = NULL;
        if (derr != 0) {
            if (derr < 0)
                snprintf(pr->img_diag, sizeof(pr->img_diag), "STRM%d", derr);
            else
                snprintf(pr->img_diag, sizeof(pr->img_diag), "DECODE%d", derr);
            return;
        }
    } else {
        /* JPEG (not seen from HA so far): keep the raw source. */
        lv_image_dsc_t *dsc = &pr->img_dsc[slot];
        memset(dsc, 0, sizeof(*dsc));
        dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
        dsc->header.cf = LV_COLOR_FORMAT_RAW;
        dsc->header.w = w;
        dsc->header.h = h;
        dsc->data_size = len;
        dsc->data = pr->img_buf[slot];
        pr->img_w[slot] = w;
        pr->img_h[slot] = h;
    }
    pr->img_pending = slot;
    strlcpy(pr->img_ok_task, pr->task, sizeof(pr->img_ok_task));
    snprintf(pr->img_diag, sizeof(pr->img_diag), "OK %dx%d", w, h);
    ESP_LOGI(TAG, "cover %s: %dx%d %u bytes", pr->name, w, h, (unsigned)len);
}

/* Returns true when HA answered for this printer this round. */
static bool poll_printer(printer_t *pr)
{
    char entity[96], v[96];
    snprintf(entity, sizeof(entity), "sensor.%s_print_status", pr->prefix);
    if (!ha_state(entity, pr->status, sizeof(pr->status))) {
        /* Keep showing the last good data; only three failed polls in a
         * row count as offline. Counter capped: it is internal only
         * since v13 (the page shows disconnect duration instead). */
        if (pr->fails < 999) pr->fails++;
        if (pr->fails >= 3) pr->ok = false;
        return false;
    }
    pr->fails = 0;
    pr->ok = true;
    /* Sub-entities keep their last value on a failed read, same reason. */
    snprintf(entity, sizeof(entity), "sensor.%s_print_progress", pr->prefix);
    if (ha_state(entity, v, sizeof(v))) pr->progress = atoi(v);
    snprintf(entity, sizeof(entity), "sensor.%s_remaining_time", pr->prefix);
    if (ha_state(entity, v, sizeof(v))) pr->remain_h = strtof(v, NULL);
    snprintf(entity, sizeof(entity), "sensor.%s_nozzle_temperature", pr->prefix);
    if (ha_state(entity, v, sizeof(v))) pr->nozzle = atoi(v);
    snprintf(entity, sizeof(entity), "sensor.%s_bed_temperature", pr->prefix);
    if (ha_state(entity, v, sizeof(v))) pr->bed = atoi(v);
    /* Layer entities verified present for both printers in HA (2026-12-17);
     * a failed read keeps the old value, unknown/unavailable parses to 0
     * and is hidden by the UI. */
    snprintf(entity, sizeof(entity), "sensor.%s_current_layer", pr->prefix);
    if (ha_state(entity, v, sizeof(v))) pr->layer = atoi(v);
    snprintf(entity, sizeof(entity), "sensor.%s_total_layer_count", pr->prefix);
    if (ha_state(entity, v, sizeof(v))) pr->layers = atoi(v);
    snprintf(entity, sizeof(entity), "sensor.%s_task_name", pr->prefix);
    ha_state(entity, pr->task, sizeof(pr->task));
    /* v15: the cover fetch is NOT part of the poll round any more.
     * poll_task clears the connecting/offline note as soon as HA has
     * answered, then fetches covers; a slow or stuck cover download
     * or decode can no longer hold the page on "connecting". */
    return true;
}

static void poll_task(void *arg)
{
    (void)arg;
    int interval_s = POLL_S;
    TickType_t down_since = 0;   /* first all-failed round; 0 = up */
    while (true) {
        /* v33 lazy load (ning): HA traffic only while the printer
         * page is actually on screen. Switch off (default), Muse
         * page showing, screen dark (v27), or a live call all mean
         * no polling and no cover fetch -- the memory and radio stay
         * with Muse. Wait in 500 ms slices; becoming visible polls
         * at once, then the normal 15 s cadence resumes. */
        if (!s_enabled || !s_page_visible || muse_state_asleep() ||
            muse_voice_in_call()) {
            while (!s_enabled || !s_page_visible || muse_state_asleep() ||
                   muse_voice_in_call())
                vTaskDelay(pdMS_TO_TICKS(500));
            interval_s = POLL_S;
            down_since = 0;
        }
        s_poll_busy = true;
        if (!s_token[0]) {
            strlcpy(s_note, "未配置 HA 令牌：设置页填写，\n或把 bambu.txt 放 SD 卡根目录", sizeof(s_note));
            interval_s = POLL_S;
            down_since = 0;
        } else {
            bool any_ok = false;       /* page still shows last good data */
            bool any_answered = false; /* HA reachable this round */
            bool answered[N_PRINTERS];
            for (size_t i = 0; i < N_PRINTERS; i++) {
                answered[i] = poll_printer(&s_printers[i]);
                any_answered = answered[i] || any_answered;
                any_ok = any_ok || s_printers[i].ok;
            }
            /* Clear the connecting note the moment HA answers, before
             * any cover work (v15, see poll_printer). */
            if (any_answered) s_note[0] = 0;
            /* Covers only on a round where HA just answered, so a
             * disconnected board never tries to download images.
             * v27: and only while the screen is on -- if it went dark
             * mid-round, skip the download; the next lit round retries
             * (cover state is keyed to the task name, not consumed). */
            if (!muse_state_asleep() && s_enabled && s_page_visible &&
                !muse_voice_in_call())
                for (size_t i = 0; i < N_PRINTERS; i++)
                    if (answered[i]) fetch_cover(&s_printers[i]);
            s_have_data = any_ok;
            if (any_answered) {
                interval_s = POLL_S;
                down_since = 0;
                s_note[0] = 0;
            } else {
                TickType_t now = xTaskGetTickCount();
                if (!down_since) down_since = now;
                if (!any_ok) {
                    /* v13: show how long HA has been unreachable, not a
                     * failure count that grows into the thousands. */
                    long down_s = (long)((now - down_since) /
                                         pdMS_TO_TICKS(1000));
                    char dur[32];
                    if (down_s < 60)
                        snprintf(dur, sizeof(dur), "已断开不到 1 分钟");
                    else if (down_s < 3600)
                        snprintf(dur, sizeof(dur), "已断开约 %ld 分钟",
                                 down_s / 60);
                    else
                        snprintf(dur, sizeof(dur), "已断开约 %ld 小时 %ld 分",
                                 down_s / 3600, (down_s % 3600) / 60);
                    snprintf(s_note, sizeof(s_note),
                             "连不上 Home Assistant（%s，%s）",
                             s_last_err[0] ? s_last_err : "未知原因", dur);
                }
            }
        }
        s_poll_busy = false;
        vTaskDelay(pdMS_TO_TICKS(interval_s * 1000));
        /* Back off only after a fully failed round: 15 -> 30 -> 60 cap.
         * The delay above used the current interval, so the waits are
         * 15 s, then 30 s, then 60 s until HA answers again. */
        if (down_since && interval_s < POLL_BACKOFF_MAX_S)
            interval_s = interval_s * 2 > POLL_BACKOFF_MAX_S
                             ? POLL_BACKOFF_MAX_S : interval_s * 2;
    }
}

/* ------------------------------------------------------------------- UI */
/* v8: layout per Gemini design review after the v7 hardware photo showed
 * the name overlapping the big percent, tofu boxes for the temperature
 * dots, and everything crowded into the centre. Still one ring split in
 * half (top P2S, bottom A1) but: thin 6px arcs at the edge, a buffer
 * band around the centre divider, and each half gets five rows with
 * computed y offsets and full line heights so nothing overlaps --
 * name+status / percent (48px) / remaining+layer / temperatures / task.
 * Temperatures carry no symbols at all: nozzle orange on the left, bed
 * cyan on the right, colour alone tells them apart. Pure black ground,
 * only orange/cyan/white plus the status colour. Montserrat has no CJK,
 * so fonts that may show Chinese are copies with the SDK CJK font as
 * fallback (v5 pattern). */

#if CONFIG_MUSE_CJK_FONT_NOTO
LV_FONT_DECLARE(muse_font_cjk_noto_16)
#define CJK_FONT muse_font_cjk_noto_16
#elif CONFIG_MUSE_CJK_FONT
LV_FONT_DECLARE(muse_font_cjk_16)
#define CJK_FONT muse_font_cjk_16
#endif

static const lv_font_t *font_cjk(const lv_font_t *base)
{
#if CONFIG_MUSE_CJK_FONT
    static lv_font_t copies[4];
    static const lv_font_t *bases[4] = {
        &lv_font_montserrat_14, &lv_font_montserrat_16,
        &lv_font_montserrat_20, &lv_font_montserrat_28,
    };
    for (int i = 0; i < 4; i++) {
        if (base == bases[i]) {
            if (!copies[i].get_glyph_dsc) {
                copies[i] = *base;
                copies[i].fallback = &CJK_FONT;
            }
            return &copies[i];
        }
    }
#endif
    return base;
}

#define COL_BG      0x000000
#define COL_TRACK   0x23282E
#define COL_DIVIDER 0x444444
#define COL_TEXT    0xFFFFFF
#define COL_DIM     0x9E9E9E
#define COL_GREEN   0x00E676   /* A1 identity (ning final) */
#define COL_BLUE    0x2979FF   /* P2S identity (ning final) */
#define COL_ORANGE  0xFF9500   /* nozzle temperature (Gemini spec) */
#define COL_CYAN    0x5AC8FA   /* bed temperature (Gemini spec) */
#define COL_RED     0xFF3D00   /* failed */
#define COL_GRAY    0x8A939E
#define COL_TEAL    0x2ED3C6

typedef struct {
    const char *ha;
    const char *zh;
    uint32_t color;
} status_style_t;

/* v11 colour final (ning): colour identifies the printer, not the
 * state -- top A1 always emerald, bottom P2S always blue, printing or
 * finished alike. Only failed (orange-red), pause (orange) and
 * idle/offline (grey) override. 0 = use the printer's identity. */
static const status_style_t STATUS_STYLES[] = {
    { "running",  "打印中", 0 },
    { "prepare",  "准备中", 0 },
    { "slicing",  "切片中", 0 },
    { "pause",    "已暂停", COL_ORANGE },
    { "finish",   "已完成", 0 },
    { "idle",     "空闲",   COL_GRAY },
    { "offline",  "离线",   COL_GRAY },
    { "failed",   "失败",   COL_RED },
    { "init",     "初始化", 0 },
    { "unknown",  "未知",   COL_GRAY },
};

static uint32_t half_color(size_t i, const status_style_t *st)
{
    return st->color ? st->color : (i == 0 ? COL_GREEN : COL_BLUE);
}

static const status_style_t *status_style(const char *ha)
{
    for (size_t i = 0; i < sizeof(STATUS_STYLES) / sizeof(STATUS_STYLES[0]); i++)
        if (!strcmp(ha, STATUS_STYLES[i].ha)) return &STATUS_STYLES[i];
    return &STATUS_STYLES[sizeof(STATUS_STYLES) / sizeof(STATUS_STYLES[0]) - 1];
}

static bool is_active(const printer_t *pr)
{
    return pr->ok && (!strcmp(pr->status, "running") ||
                      !strcmp(pr->status, "prepare") ||
                      !strcmp(pr->status, "slicing") ||
                      !strcmp(pr->status, "pause"));
}

typedef struct {
    lv_obj_t *arc;       /* this printer's semicircle of the shared ring */
    lv_obj_t *name;
    lv_obj_t *status;    /* status word next to the name, status colour */
    lv_obj_t *percent;
    lv_obj_t *remain;    /* remaining time + layer */
    lv_obj_t *nozzle;    /* left, orange, no symbol */
    lv_obj_t *bed;       /* right, cyan, no symbol */
    lv_obj_t *task;
    lv_obj_t *thumb_box; /* middle-row cover block, status-colour ground */
    lv_obj_t *thumb_img; /* model preview over the block, hidden till loaded */
    lv_obj_t *thumb_icon; /* v14 printer line icon, shown when no cover */
    bool icon_shown;      /* cache: refresh touches visibility on change */
    uint32_t color_cache;
    char cache[256];
} half_ui_t;

static half_ui_t s_ui[N_PRINTERS];
static lv_obj_t *s_tile;
static lv_obj_t *s_batt_icon;   /* v24: battery at the top of the page */
static lv_obj_t *s_wifi_icon;   /* v28: coloured Wi-Fi left of it */
static lv_obj_t *s_note_box;
static lv_obj_t *s_note_label;
static char s_note_cache[sizeof(s_note)];

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font,
                            uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font_cjk(font), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_clickable(l, false);
    lv_obj_set_scrollable(l, false);   /* v12: keep swipe redraw cheap */
    return l;
}

/* v14 cover-block fallback (ning): with a model cover, show the
 * cover; with none (HA cover unavailable, fetch/decode failed) or
 * once the print has finished, show a clean line icon of the printer
 * itself -- A1 gantry frame, P2S enclosed box -- in its identity
 * colour. Drawn with LVGL lines/rects in the firmware, no photo, and
 * no diagnostic small text in the block any more. */
static void icon_line(lv_obj_t *parent, const lv_point_precise_t *pts,
                      uint32_t n, uint32_t color, int width)
{
    lv_obj_t *l = lv_line_create(parent);
    lv_line_set_points(l, pts, n);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_set_clickable(l, false);
    lv_obj_set_scrollable(l, false);
}

static void icon_rect(lv_obj_t *parent, int x, int y, int w, int h,
                      uint32_t color, int border, int radius, bool filled)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, w, h);
    lv_obj_set_pos(r, x, y);
    lv_obj_set_style_radius(r, radius, 0);
    if (filled) {
        lv_obj_set_style_bg_color(r, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(color), 0);
        lv_obj_set_style_border_width(r, border, 0);
    }
    lv_obj_set_clickable(r, false);
    lv_obj_set_scrollable(r, false);
}

static lv_obj_t *build_printer_icon(lv_obj_t *box, size_t i)
{
    uint32_t color = i == 0 ? COL_GREEN : COL_BLUE;
    lv_obj_t *icon = lv_obj_create(box);
    lv_obj_remove_style_all(icon);
    lv_obj_set_size(icon, 82, 82);
    lv_obj_center(icon);
    lv_obj_set_clickable(icon, false);
    lv_obj_set_scrollable(icon, false);
    if (i == 0) {
        /* A1: open gantry frame over a moving bed. */
        static const lv_point_precise_t frame[] = {
            { 20, 68 }, { 20, 18 }, { 62, 18 }, { 62, 68 },
        };
        static const lv_point_precise_t gantry[] = { { 20, 34 }, { 62, 34 } };
        static const lv_point_precise_t base[] = { { 13, 68 }, { 69, 68 } };
        static const lv_point_precise_t bed[] = { { 25, 62 }, { 57, 62 } };
        static const lv_point_precise_t nozzle[] = { { 41, 46 }, { 41, 51 } };
        icon_line(icon, frame, 4, color, 4);
        icon_line(icon, gantry, 2, color, 3);
        icon_line(icon, base, 2, color, 4);
        icon_line(icon, bed, 2, color, 3);
        icon_rect(icon, 35, 34, 12, 12, color, 0, 3, true);   /* toolhead */
        icon_line(icon, nozzle, 2, color, 3);
        icon_rect(icon, 34, 52, 14, 10, color, 2, 2, false);  /* the print */
    } else {
        /* P2S: enclosed box with a door window. */
        static const lv_point_precise_t bed[] = { { 27, 50 }, { 55, 50 } };
        static const lv_point_precise_t handle[] = { { 61, 36 }, { 61, 46 } };
        static const lv_point_precise_t feet[] = { { 18, 72 }, { 64, 72 } };
        icon_rect(icon, 15, 12, 52, 58, color, 4, 8, false);  /* cabinet */
        icon_rect(icon, 23, 22, 30, 36, color, 2, 5, false);  /* window */
        icon_line(icon, handle, 2, color, 3);
        icon_line(icon, bed, 2, color, 3);
        icon_rect(icon, 34, 40, 14, 10, color, 2, 2, false);  /* the print */
        icon_line(icon, feet, 2, color, 4);
    }
    return icon;
}

static void refresh_half(size_t i)
{
    half_ui_t *ui = &s_ui[i];
    printer_t *pr = &s_printers[i];
    const status_style_t *st = status_style(pr->ok ? pr->status : "offline");
    int pct = pr->ok && pr->progress > 0 ? pr->progress : 0;
    if (pct > 100) pct = 100;
    bool show_pct = pr->ok && (is_active(pr) || !strcmp(pr->status, "finish"));

    char remain[64] = "";
    if (pr->ok && pr->remain_h > 0) {
        int mins = (int)(pr->remain_h * 60 + 0.5f);
        if (mins >= 60)
            snprintf(remain, sizeof(remain), "剩余 %d时%02d分", mins / 60, mins % 60);
        else
            snprintf(remain, sizeof(remain), "剩余 %d分", mins);
    }
    if (pr->ok && pr->layers > 0) {
        char lay[40];
        snprintf(lay, sizeof(lay), "%sL:%d/%d", remain[0] ? "   " : "",
                 pr->layer > 0 ? pr->layer : 0, pr->layers);
        strlcat(remain, lay, sizeof(remain));
    }
    /* No symbols anywhere (v7's dots rendered as tofu boxes): the
     * temperature labels are plain text, colour + side identify them. */
    char nozzle[48], bed[48];
    if (pr->ok) {
        snprintf(nozzle, sizeof(nozzle), "喷嘴 %d°C", pr->nozzle);
        snprintf(bed, sizeof(bed), "热床 %d°C", pr->bed);
    } else {
        strlcpy(nozzle, "喷嘴 --°C", sizeof(nozzle));
        strlcpy(bed, "热床 --°C", sizeof(bed));
    }
    char temps[96];
    snprintf(temps, sizeof(temps), "%s|%s", nozzle, bed);

    /* Cover block ground: light tint (~13% opacity) of this half's
     * colour so the model preview itself stands out (ning). Set only
     * on change -- lv_obj_set_style_* invalidates unconditionally, and
     * doing it every 2 s refresh redrew both blocks for nothing. */
    uint32_t color = half_color(i, st);
    if (color != ui->color_cache) {
        ui->color_cache = color;
        lv_obj_set_style_bg_color(ui->thumb_box, lv_color_hex(color), 0);
    }
    if (pr->img_pending >= 0) {
        int slot = pr->img_pending;
        pr->img_pending = -1;
        pr->img_cur = slot;
        /* v10: CONTAIN align fits the image into the 82x82 object.
         * v9 used CENTER + manual scale + pivot(41,41): the pivot is in
         * image coordinates, so a large preview was scaled toward its
         * top-left corner and clipped away by the block -- colour only. */
        lv_image_set_inner_align(ui->thumb_img, LV_IMAGE_ALIGN_CONTAIN);
        lv_image_set_src(ui->thumb_img, &pr->img_dsc[slot]);
        lv_obj_set_size(ui->thumb_img, 82, 82);
        lv_obj_center(ui->thumb_img);
    }
    /* Cover or icon (v14): the model cover only while it is this
     * task's and the print has not finished; otherwise the printer
     * icon. No diagnostic text in the block (img_diag stays internal,
     * for the log). Visibility touched only on change. */
    bool show_icon = !(pr->img_cur >= 0 && pr->task[0] &&
                       !strcmp(pr->img_ok_task, pr->task) &&
                       strcmp(pr->status, "finish") != 0);
    if (show_icon != ui->icon_shown || pr->img_pending >= 0) {
        ui->icon_shown = show_icon;
        lv_obj_set_hidden(ui->thumb_icon, !show_icon);
        lv_obj_set_hidden(ui->thumb_img, show_icon);
    }

    char key[256];
    snprintf(key, sizeof(key), "%d|%s|%d|%d|%06x|%s|%s|%s", pr->ok,
             st->zh, pct, show_pct, (unsigned)color, remain, temps,
             pr->ok ? pr->task : "");
    if (!strcmp(key, ui->cache)) return;
    strlcpy(ui->cache, key, sizeof(ui->cache));

    lv_arc_set_value(ui->arc, show_pct ? pct : 0);
    lv_obj_set_style_arc_color(ui->arc, lv_color_hex(color),
                               LV_PART_INDICATOR);
    lv_label_set_text(ui->status, st->zh);
    lv_obj_set_style_text_color(ui->status, lv_color_hex(color), 0);
    if (show_pct) {
        lv_obj_set_style_text_font(ui->percent, &lv_font_montserrat_40, 0);
        lv_label_set_text_fmt(ui->percent, "%d%%", pct);
        lv_obj_set_style_text_color(ui->percent, lv_color_hex(COL_TEXT), 0);
    } else {
        /* Idle / offline / unknown: status word big instead of a
         * meaningless percent. 28px + CJK fallback (48 has none). */
        lv_obj_set_style_text_font(ui->percent,
                                   font_cjk(&lv_font_montserrat_28), 0);
        lv_label_set_text(ui->percent, st->zh);
        lv_obj_set_style_text_color(ui->percent, lv_color_hex(color), 0);
    }
    lv_label_set_text(ui->remain, remain);
    lv_label_set_text(ui->nozzle, nozzle);
    lv_label_set_text(ui->bed, bed);
    lv_label_set_text(ui->task, pr->ok ? pr->task : "");
}

static void refresh(lv_timer_t *t)
{
    (void)t;
    if (!s_note_label) return;
    /* Never touch the page mid-swipe: style/label changes invalidate
     * areas the scroll animation is already redrawing every frame.
     * v14: also skip while the tileview's snap animation is still
     * settling (scroll offset not yet on this tile), not only while
     * the finger is dragging. */
    /* v15: the note updates unconditionally -- v14's snap guard also
     * gated it, so any guard mismatch left the connecting note (and
     * its tofu ellipsis) on screen forever. The guard now only
     * holds the halves during a swipe, with a few px of tolerance
     * instead of exact equality. */
    muse_battery_icon_update(s_batt_icon);   /* v24, cached: no-op unless changed */
    muse_wifi_icon_update(s_wifi_icon);      /* v28, cached likewise */
    if (strcmp(s_note_cache, s_note)) {
        strlcpy(s_note_cache, s_note, sizeof(s_note_cache));
        lv_label_set_text(s_note_label, s_note);
        if (s_note[0])
            lv_obj_set_hidden(s_note_box, false);
        else
            lv_obj_set_hidden(s_note_box, true);
    }
    /* v33: off the printer page, cover buffers go back to the heap
     * (thumbnails 27 KB x2 slots x2 printers, JPEG raw up to 256 KB).
     * Done here on the LVGL task: image objects are hidden and
     * detached before freeing, so no redraw can read freed memory.
     * img_task cleared so the next visit refetches. */
    if (!s_page_visible) {
        /* v34: free only while the poll task is idle -- freeing cover
         * buffers mid-fetch/decode would corrupt the heap. The timer
         * retries on its next tick once the round ends. */
        for (size_t i = 0; !s_poll_busy && i < N_PRINTERS; i++) {
            printer_t *pr = &s_printers[i];
            if (pr->img_cur < 0 && pr->img_pending < 0 &&
                !pr->thumb_buf[0] && !pr->thumb_buf[1] &&
                !pr->img_buf[0] && !pr->img_buf[1])
                continue;
            lv_obj_set_hidden(s_ui[i].thumb_img, true);
            lv_image_set_src(s_ui[i].thumb_img, NULL);
            s_ui[i].icon_shown = false;   /* force visibility refresh */
            for (int k = 0; k < 2; k++) {
                heap_caps_free(pr->thumb_buf[k]);
                pr->thumb_buf[k] = NULL;
                heap_caps_free(pr->img_buf[k]);
                pr->img_buf[k] = NULL;
            }
            pr->img_cur = -1;
            pr->img_pending = -1;
            pr->img_task[0] = 0;
            pr->img_ok_task[0] = 0;
            pr->img_retry = 0;
            ESP_LOGI(TAG, "cover %s released (page hidden), free PSRAM %u",
                     pr->name,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        }
        return;   /* nothing to refresh while hidden */
    }
    if (s_tile) {
        lv_obj_t *tv = lv_obj_get_parent(s_tile);
        int dx = lv_obj_get_scroll_x(tv) - lv_obj_get_x(s_tile);
        if (lv_obj_is_scrolling(tv) || dx > 4 || dx < -4) return;
    }
    for (size_t i = 0; i < N_PRINTERS; i++) refresh_half(i);
}

void muse_bambu175_build(lv_obj_t *tile)
{
    s_tile = tile;
    lv_obj_set_style_bg_color(tile, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(tile, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(tile, false);
    int w = muse_board->width;   /* 466 */

    /* One ring, two semicircles: top = A1 (left -> top -> right),
     * bottom = P2S (right -> bottom -> left) -- ning swapped them
     * 2026-12-17. Rotation 270 puts local
     * angle 0 at the top, so the top half spans 270..90 (wrapping).
     * v29 row offsets from centre (magnitude, mirrored per half),
     * rebalanced so no row crowds the icon line or the next row:
     *   no icons (v30) | name+status 178 | percent 132 (40px) |
     *   remain 92 | temps 64 | task 28 (by the divider), mirrored
     * Middle row: cover blocks 82x82 at the left/right ends (centres
     * x -148 = top printer A1, +148 = bottom printer P2S), divider
     * 180px wide centred with a gap to each block, task names centred
     * above (A1) and below (P2S) the divider. */
    for (size_t i = 0; i < N_PRINTERS; i++) {
        half_ui_t *ui = &s_ui[i];
        int dir = i == 0 ? -1 : 1;   /* -1 top half, +1 bottom half */

        ui->arc = lv_arc_create(tile);
        lv_obj_set_size(ui->arc, w - 12, w - 12);
        lv_obj_center(ui->arc);
        lv_arc_set_rotation(ui->arc, 270);
        if (i == 0) lv_arc_set_bg_angles(ui->arc, 270, 90);
        else        lv_arc_set_bg_angles(ui->arc, 90, 270);
        lv_arc_set_range(ui->arc, 0, 100);
        lv_arc_set_value(ui->arc, 0);
        lv_obj_remove_style(ui->arc, NULL, LV_PART_KNOB);
        lv_obj_set_clickable(ui->arc, false);
        lv_obj_set_scrollable(ui->arc, false);
        lv_obj_set_style_arc_width(ui->arc, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_color(ui->arc, lv_color_hex(COL_TRACK),
                                   LV_PART_MAIN);
        lv_obj_set_style_arc_width(ui->arc, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(ui->arc, lv_color_hex(COL_GREEN),
                                   LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(ui->arc, true, LV_PART_INDICATOR);

        /* Name (Montserrat 20, white) with the status word (16px,
         * status colour) right beside it -- no pill background. */
        ui->name = make_label(tile, &lv_font_montserrat_20, COL_TEXT);
        /* v30: name and status share one 28px row box so A1/P2S and
         * 已完成 sit on the same line (20px vs 16px/CJK fonts have
         * different label heights; centre-aligning unequal boxes put
         * the words on different baselines). */
        lv_obj_set_size(ui->name, 84, 28);
        lv_obj_set_style_text_align(ui->name, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_text(ui->name, s_printers[i].name);
        lv_obj_align(ui->name, LV_ALIGN_CENTER, -50, dir * 178);

        ui->status = make_label(tile, &lv_font_montserrat_16, COL_GRAY);
        lv_obj_set_size(ui->status, 84, 28);
        lv_obj_set_style_pad_top(ui->status, 3, 0);  /* baseline with 20px name */
        lv_obj_set_style_text_align(ui->status, LV_TEXT_ALIGN_LEFT, 0);
        lv_label_set_text(ui->status, "离线");
        lv_obj_align(ui->status, LV_ALIGN_CENTER, 50, dir * 178);

        /* Percent at the half's visual centre, clear of the name row. */
        ui->percent = make_label(tile, &lv_font_montserrat_40, COL_TEXT);
        lv_label_set_text(ui->percent, "--%");
        lv_obj_align(ui->percent, LV_ALIGN_CENTER, 0, dir * 132);

        ui->remain = make_label(tile, &lv_font_montserrat_16, COL_DIM);
        lv_obj_set_width(ui->remain, w - 150);
        lv_obj_set_style_text_align(ui->remain, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(ui->remain, "");
        lv_obj_align(ui->remain, LV_ALIGN_CENTER, 0, dir * 92);

        /* Temperatures: nozzle orange left, bed cyan right, plain
         * text only -- no dots or symbols (they render as tofu). */
        ui->nozzle = make_label(tile, &lv_font_montserrat_20, COL_ORANGE);
        lv_obj_set_width(ui->nozzle, 140);
        lv_obj_set_style_text_align(ui->nozzle, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_text(ui->nozzle, "");
        lv_obj_align(ui->nozzle, LV_ALIGN_CENTER, -82, dir * 64);

        ui->bed = make_label(tile, &lv_font_montserrat_20, COL_CYAN);
        lv_obj_set_width(ui->bed, 140);
        lv_obj_set_style_text_align(ui->bed, LV_TEXT_ALIGN_LEFT, 0);
        lv_label_set_text(ui->bed, "");
        lv_obj_align(ui->bed, LV_ALIGN_CENTER, 82, dir * 64);

        /* Task name between the cover blocks: top printer above the
         * divider, bottom printer below it. One line, ellipsised. */
        ui->task = make_label(tile, &lv_font_montserrat_16, COL_DIM);
        lv_obj_set_width(ui->task, 190);
        lv_obj_set_style_text_align(ui->task, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(ui->task, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(ui->task, "");
        lv_obj_align(ui->task, LV_ALIGN_CENTER, 0, dir * 28);

        /* Cover block at the middle-row end: left for the top printer,
         * right for the bottom one. Ground = status colour (set in
         * refresh), model preview image laid over it when downloaded. */
        ui->thumb_box = lv_obj_create(tile);
        lv_obj_set_size(ui->thumb_box, 82, 82);
        lv_obj_align(ui->thumb_box, LV_ALIGN_CENTER, i == 0 ? -148 : 148, 0);
        lv_obj_set_style_radius(ui->thumb_box, 16, 0);
        lv_obj_set_style_bg_color(ui->thumb_box, lv_color_hex(COL_GRAY), 0);
        lv_obj_set_style_bg_opa(ui->thumb_box, 33, 0);   /* ~13% tint */
        lv_obj_set_style_border_width(ui->thumb_box, 0, 0);
        lv_obj_set_style_pad_all(ui->thumb_box, 0, 0);
        /* v12: no clip_corner -- it software-clips both 82x82 boxes on
         * every swipe frame. The thumbnail is opaque and square, so the
         * rounded ground only shows as tinted corners around it. */
        lv_obj_set_style_clip_corner(ui->thumb_box, false, 0);
        lv_obj_set_scrollable(ui->thumb_box, false);
        lv_obj_set_clickable(ui->thumb_box, false);

        ui->thumb_img = lv_image_create(ui->thumb_box);
        lv_obj_set_size(ui->thumb_img, 82, 82);
        lv_obj_center(ui->thumb_img);
        lv_image_set_inner_align(ui->thumb_img, LV_IMAGE_ALIGN_CONTAIN);
        lv_obj_set_clickable(ui->thumb_img, false);
        lv_obj_set_scrollable(ui->thumb_img, false);
        lv_obj_set_hidden(ui->thumb_img, true);

        ui->thumb_icon = build_printer_icon(ui->thumb_box, i);
        ui->icon_shown = true;   /* until a cover for the task lands */
    }

    /* Divider: 2px, #444, 180px wide -- long, but stopping short of
     * the cover blocks at both ends (ning's final proportions). */
    lv_obj_t *div = lv_obj_create(tile);
    lv_obj_set_size(div, 180, 2);
    lv_obj_center(div);
    lv_obj_set_style_bg_color(div, lv_color_hex(COL_DIVIDER), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(div, 0, 0);
    lv_obj_set_style_radius(div, 1, 0);
    lv_obj_set_style_pad_all(div, 0, 0);
    lv_obj_set_scrollable(div, false);
    lv_obj_set_clickable(div, false);

    /* Offline / unconfigured reason: big enough to read off a photo,
     * centred on the divider buffer band. Covers both task lines while
     * shown -- deliberate, the reason matters more then. */
    s_note_box = lv_obj_create(tile);
    lv_obj_set_size(s_note_box, 330, 56);
    lv_obj_center(s_note_box);
    lv_obj_set_style_radius(s_note_box, 24, 0);
    lv_obj_set_style_bg_color(s_note_box, lv_color_hex(0x1E1508), 0);
    lv_obj_set_style_bg_opa(s_note_box, LV_OPA_90, 0);
    lv_obj_set_style_border_color(s_note_box, lv_color_hex(COL_ORANGE), 0);
    lv_obj_set_style_border_width(s_note_box, 1, 0);
    lv_obj_set_style_pad_all(s_note_box, 6, 0);
    lv_obj_set_scrollable(s_note_box, false);
    lv_obj_set_clickable(s_note_box, false);
    s_note_label = make_label(s_note_box, &lv_font_montserrat_16, COL_ORANGE);
    lv_obj_set_width(s_note_label, 310);
    lv_label_set_long_mode(s_note_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(s_note_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_note_label, s_note);
    lv_obj_center(s_note_label);

    /* v30: no Wi-Fi/battery icons on the printer page (ning: they
     * crowded the top; the Muse page keeps them). s_batt_icon /
     * s_wifi_icon stay NULL; their update calls are NULL-safe. */

    lv_timer_create(refresh, 2000, NULL);
    refresh(NULL);
}

void muse_bambu175_start(void)
{
    nvs_load();
    sd_config();
    /* 12 KB stack (was 8): cover download+decode runs here too. */
    xTaskCreatePinnedToCoreWithCaps(poll_task, "bambu_poll", 12288, NULL, 3, NULL, 0,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);   /* 1.02: +12K internal */
}

#endif /* CONFIG_MUSE_BAMBU175 */
