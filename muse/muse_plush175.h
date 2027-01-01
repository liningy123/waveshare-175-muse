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
 * Test 1.0 plush home (Waveshare 1.75): the whole-character frame
 * animation that lives raw in the "files" partition (0xD30000, 1 MB)
 * as frames.bin, mmap'd by muse_plush175.c and decoded frame by frame
 * with the ROM TJpgDec into the lower part of the 466x466 face_bg
 * buffer. This header is the pack format and the pacing rules, pure
 * C so the host tests (tests/test_plush175.py) run the production
 * logic against a pack built by tools/pack_plush_frames.py.
 *
 * Pack layout (all little-endian):
 *   header 32 B: magic "MPLF", u16 version=1, u16 header_size=32,
 *     u16 frame_count, u16 width, u16 height, u16 reserved,
 *     u32 total_size, u32 index_offset (=32), u32 crc32, u32 reserved
 *     crc32 covers everything after the header (index + frames).
 *   index: frame_count * { u32 offset, u32 length } (offset from the
 *     pack start, 16 B aligned so every JPEG starts cache-aligned).
 *   frames: baseline JPEGs, each 16 B aligned, padding zeroed.
 *
 * The source clip is 120 frames; every other frame is packed (60).
 * 1.0.3: frames repacked 316x264 (was 384x320 -- ning: the character
 * was too big, off-position and very laggy; the preview's character
 * ink is 257x241 at y216-457, which 316x264 at (75,202) reproduces),
 * re-encoded 4:2:0 q75 (was 4:2:2) so decode drops well under the
 * 1.0.2 ~110 ms. 1.0.5 (ning): idle must only smile, never mouth --
 * it loops the smile segments (0..29 blink, then 52..59) at 10 fps,
 * skipping the mouth-open segment entirely; the idle frames carry a
 * composited right arm that rests low, raises, waves and settles
 * (tools/pack_plush_frames.py --wave). While Muse speaks (chat/TTS
 * read-aloud 7 fps, live call 3 fps) the mouth-open segment loops
 * instead, advancing only while the playback level is audible, so
 * pauses between words hold the mouth still.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define MUSE_PLUSH_MAGIC "MPLF"
#define MUSE_PLUSH_VERSION 1
#define MUSE_PLUSH_HEADER_SIZE 32
#define MUSE_PLUSH_FRAME_W 316
#define MUSE_PLUSH_FRAME_H 264
#define MUSE_PLUSH_FRAME_COUNT 60
/* In the 466x466 face_bg buffer: centred, flush with the bottom. */
#define MUSE_PLUSH_X ((466 - MUSE_PLUSH_FRAME_W) / 2)   /* 75 */
#define MUSE_PLUSH_Y (466 - MUSE_PLUSH_FRAME_H)         /* 202 */
/* Mouth-open segment in packed indices (source frames 61..103).
 * Everything outside it is the smile/idle material: 0..29 (smile +
 * blink) and 52..59 (smile), 38 frames, played in that order. */
#define MUSE_PLUSH_MOUTH_FIRST 30
#define MUSE_PLUSH_MOUTH_LAST 51
#define MUSE_PLUSH_IDLE_COUNT \
    (MUSE_PLUSH_FRAME_COUNT - (MUSE_PLUSH_MOUTH_LAST - MUSE_PLUSH_MOUTH_FIRST + 1))
/* 1.0.2: measured decode was ~110 ms/frame at 384x320 4:2:2, so
 * 10 fps (100 ms period) could never be met and the decoder never
 * yielded (IDLE0 starved -> task watchdog); it ran 7/5/4.
 * 1.0.3: 316x264 is 68% of the pixels and 4:2:0 halves the chroma
 * again. 1.0.2 hardware measured idle decode 92.8 ms (71 frames/
 * 10 s at 7 fps), so the smaller frames should decode ~55-65 ms
 * idle: back to 10 fps (100 ms period, ~35 ms slack), TTS 7.
 * In a call, though, 1.0.2 decode stretched to 175-375 ms under
 * audio/network contention (23-39 frames/10 s at 4 fps), so call
 * pace drops to 3 fps (333 ms period) instead of rising -- the
 * smaller frames plus the longer period should hold it. The
 * unconditional per-frame vTaskDelay stays whatever decode costs.
 * 1.0.6 (ning: still laggy idle and in dialogue; wave arm dropped,
 * back to the plain body micro-move): frames re-encoded q62 from
 * the pre-wave 1.0.4 pack (less entropy to decode), plush_out
 * writes pixel pairs and tracks the changed bbox so LVGL repaints
 * only what moved instead of the whole 316x264, and pace rises to
 * idle 12 / TTS 8 / call 5. Decode was 66.7 ms idle at q75; the
 * 83 ms idle period still leaves slack, and a call frame that
 * overruns its 200 ms period just resyncs (no burst, yield floor
 * unchanged). */
/* WB: decode (~78 ms) + render/flush (~20 ms) ~= 100 ms a frame, so 10 fps
 * is the even cadence the work supports; pacing to it removes the
 * drift/resync hiccups of the 12 fps target (84 frames / 10 s before). */
#define MUSE_PLUSH_FPS_IDLE 10
#define MUSE_PLUSH_FPS_TTS 8
#define MUSE_PLUSH_FPS_CALL 4   /* 1.0.9: 250 ms period holds under call contention; 5 fps overran and resynced unevenly (ning: still laggy) */
/* The frame buffer is exactly one frame (316x264 RGB565 =
 * 166,848 B), not the whole 466x466 panel (434,312 B): 1.0.2's
 * 384x320 buffer was 245,760 B, so 1.0.3 frees another 78,912 B
 * beside the chat session's ~393 KB scratch and the call buffers. */
#define MUSE_PLUSH_BUF_BYTES (MUSE_PLUSH_FRAME_W * MUSE_PLUSH_FRAME_H * 2)
/* Below this playback level (0..1000) a speaking frame holds. */
#define MUSE_PLUSH_LEVEL_HOLD 20

typedef enum {
    MUSE_PLUSH_IDLE = 0,   /* nobody speaking: smile loop, 10 fps */
    MUSE_PLUSH_TTS,        /* local TTS read-aloud: mouth segment, 7 fps */
    MUSE_PLUSH_CALL,       /* live call: mouth segment, 3 fps */
} muse_plush_mode_t;

#ifdef ESP_PLATFORM
/* mmap the pack, decode frame 0 into the borrowed face_bg buffer and
 * start the Core 0 decoder task. Any failure logs; there is no
 * pixel fallback (1.0.2). Call after muse_ui_start(). */
void muse_plush175_start(void);
#endif

static inline uint16_t muse_plush_u16(const uint8_t *p)
{
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline uint32_t muse_plush_u32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

/* CRC-32 (IEEE, reflected), table-free: the pack is ~635 KB and this
 * runs once at start, so the bitwise loop costs a few ms and no RAM. */
static inline uint32_t muse_plush_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

typedef struct {
    uint16_t frame_count;
    uint16_t width;
    uint16_t height;
    uint32_t total_size;
    uint32_t index_offset;
} muse_plush_pack_t;

/* Validate a mapped pack of `avail` bytes (the partition size). On
 * success fills `out` (when non-NULL) and returns NULL; otherwise a
 * short reason. Every index entry must land inside total_size, start
 * 16 B aligned, and look like a JPEG (SOI..EOI) -- a half-written or
 * foreign partition (e.g. the old LittleFS avatar cache) is refused
 * here and plush simply does not start (no pixel fallback). */
static inline const char *muse_plush_pack_check(const uint8_t *base, size_t avail,
                                                muse_plush_pack_t *out)
{
    if (!base || avail < MUSE_PLUSH_HEADER_SIZE) {
        return "pack too small";
    }
    if (memcmp(base, MUSE_PLUSH_MAGIC, 4) != 0) {
        return "pack magic missing (frames.bin not flashed?)";
    }
    if (muse_plush_u16(base + 4) != MUSE_PLUSH_VERSION ||
        muse_plush_u16(base + 6) != MUSE_PLUSH_HEADER_SIZE) {
        return "pack version/header mismatch";
    }
    uint16_t count = muse_plush_u16(base + 8);
    uint16_t w = muse_plush_u16(base + 10);
    uint16_t h = muse_plush_u16(base + 12);
    uint32_t total = muse_plush_u32(base + 16);
    uint32_t index = muse_plush_u32(base + 20);
    uint32_t crc = muse_plush_u32(base + 24);
    if (count == 0 || count > 240 || w == 0 || h == 0 || w > 466 || h > 466) {
        return "pack geometry implausible";
    }
    if (total <= MUSE_PLUSH_HEADER_SIZE || total > avail) {
        return "pack total size outside partition";
    }
    if (index != MUSE_PLUSH_HEADER_SIZE ||
        index + (uint32_t)count * 8u > total) {
        return "pack index outside total size";
    }
    if (muse_plush_crc32(base + MUSE_PLUSH_HEADER_SIZE,
                         total - MUSE_PLUSH_HEADER_SIZE) != crc) {
        return "pack crc mismatch";
    }
    for (uint16_t i = 0; i < count; i++) {
        const uint8_t *e = base + index + (uint32_t)i * 8u;
        uint32_t off = muse_plush_u32(e);
        uint32_t len = muse_plush_u32(e + 4);
        if (len < 4 || (off & 15u) != 0 || off < index + (uint32_t)count * 8u ||
            off > total || len > total - off) {
            return "pack frame entry outside total size";
        }
        const uint8_t *jpg = base + off;
        if (jpg[0] != 0xFF || jpg[1] != 0xD8 ||
            jpg[len - 2] != 0xFF || jpg[len - 1] != 0xD9) {
            return "pack frame is not a JPEG";
        }
    }
    if (out) {
        out->frame_count = count;
        out->width = w;
        out->height = h;
        out->total_size = total;
        out->index_offset = index;
    }
    return NULL;
}

/* Frame i's JPEG inside a checked pack. */
static inline const uint8_t *muse_plush_frame(const uint8_t *base,
                                              const muse_plush_pack_t *pack,
                                              uint16_t i, uint32_t *len)
{
    const uint8_t *e = base + pack->index_offset + (uint32_t)i * 8u;
    if (len) {
        *len = muse_plush_u32(e + 4);
    }
    return base + muse_plush_u32(e);
}

static inline int muse_plush_fps(muse_plush_mode_t mode)
{
    return mode == MUSE_PLUSH_CALL ? MUSE_PLUSH_FPS_CALL
         : mode == MUSE_PLUSH_TTS ? MUSE_PLUSH_FPS_TTS
                                  : MUSE_PLUSH_FPS_IDLE;
}

static inline uint32_t muse_plush_period_ms(muse_plush_mode_t mode)
{
    return (uint32_t)(1000 / muse_plush_fps(mode));
}

/* The frame after `cur`. Idle (1.0.5): only the smile segments,
 * 0..29 then 52..59 then back to 0 -- the mouth-open segment is
 * never shown while nobody speaks, and leaving speech lands on
 * frame 52 (mouth closed) instead of resuming mid-mouth. Speaking:
 * the mouth-open segment, entered at its first frame from anywhere
 * outside it, held while the level is inaudible (level_milli
 * 0..1000; a caller with no level passes 1000 and always advances).
 * A pack too short to hold both segments falls back to a plain
 * wrap, so a foreign/short pack cannot index past its end. */
static inline uint16_t muse_plush_next(uint16_t cur, uint16_t count,
                                       muse_plush_mode_t mode, int level_milli)
{
    if (count == 0) {
        return 0;
    }
    if (cur >= count) {
        cur = (uint16_t)(count - 1);
    }
    if (mode == MUSE_PLUSH_IDLE) {
        if (count <= MUSE_PLUSH_MOUTH_LAST + 1) {
            return (uint16_t)((cur + 1) % count);
        }
        /* WB (ning: idle "move move move hitch"): the old loop ran 0..29 then
         * jumped to 52..59 -- frames 30..51 (mouth open) were skipped, so the
         * pose jumped from the right-sway peak (29: cx 160.9, cy 145.2) to the
         * settle (52: 157.9, 147.4): ~4 px and mean frame diff 13.3 in one
         * frame (normal steps are 1..5) -- a visible hitch every 3.8 s.
         * Ping-pong over the closed-mouth sway 1..29 instead: 1..29 then
         * 28..1 then 1 again; every step is a normal motion step, no jump. */
        static bool s_idle_rev;
        const uint16_t top = MUSE_PLUSH_MOUTH_FIRST - 1;   /* 29 */
        if (cur > top) {
            /* leaving speech (mouth frames): land on the rest pose */
            s_idle_rev = false;
            return 0;
        }
        if (!s_idle_rev) {
            if (cur >= top) {
                s_idle_rev = true;
                return (uint16_t)(top - 1);    /* 29 -> 28 */
            }
            if (cur < 1) {
                return 1;
            }
            return (uint16_t)(cur + 1);        /* 1..28 -> 2..29 */
        }
        if (cur <= 1) {
            s_idle_rev = false;
            return 2;                          /* 1 -> 2 */
        }
        return (uint16_t)(cur - 1);            /* 2..29 -> 1..28 */
    }
    uint16_t first = MUSE_PLUSH_MOUTH_FIRST < count ? MUSE_PLUSH_MOUTH_FIRST : 0;
    uint16_t last = MUSE_PLUSH_MOUTH_LAST < count ? MUSE_PLUSH_MOUTH_LAST
                                                  : (uint16_t)(count - 1);
    if (cur < first || cur > last) {
        return first;
    }
    if (level_milli < MUSE_PLUSH_LEVEL_HOLD) {
        return cur;
    }
    return cur >= last ? first : (uint16_t)(cur + 1);
}
