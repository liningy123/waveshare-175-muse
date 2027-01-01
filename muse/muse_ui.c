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

#include "muse_theme_lvgl.h"
#include "muse_ui.h"
#include "muse_home.h"
#include "muse_swipe.h"
#include "muse_mic_ring.h"
#include "muse_touch.h"
#include "muse_turn_dot.h"
#include "sdkconfig.h"
#if CONFIG_MUSE_GADGET_BLE_AUDIO
#include "mg_ble.h"
#include "muse_local_press.h"   /* the update prompt's Confirm */
#include "mg_voice.h"
#endif
#if CONFIG_MUSE_LATEST_REPLY
#include "muse_latest_reply.h"
#endif

#include <stdatomic.h>
#include "muse_options_ui.h"
#include "muse_options.h"
#include "muse_approval.h"   /* 1.43 approval card (允许/拒绝) */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>

#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "mbedtls/base64.h"
#include "src/image/lv_image_decoder_private.h"  /* custom decoder */
#include "src/misc/lv_area_private.h"            /* lv_area_intersect, for the ring */

#include "muse_ble.h"
#include "muse_audio.h"
#include "muse_board.h"
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
#include "muse_call.h"
#include "muse_subs.h"
#endif
#include "muse_icons.h"
#include "muse_input.h"
#include "muse_chat.h"
#include "muse_console.h"
#include "muse_lang.h"
#include "muse_link.h"
#include "muse_mem.h"
#include "muse_menu.h"
#if CONFIG_MUSE_MIRROR
#include "muse_mirror.h"
#endif
#include "muse_perf.h"
#define MUSE_PIXEL_OPTIONAL_CELLS
#include "muse_pixel.h"
#undef MUSE_PIXEL_OPTIONAL_CELLS
/* Optional: existing custom avatars only implement the strip-scaling API. */
#if defined(__APPLE__)
extern uint16_t muse_pixel_cell_rgb565(int x, int y) __attribute__((weak_import));
#else
extern uint16_t muse_pixel_cell_rgb565(int x, int y) __attribute__((weak));
#endif
#include "muse_passcode.h"
#include "muse_passcode_ui.h"
#if CONFIG_MUSE_AVATAR_SYNC
#include "muse_avatar.h"
#if CONFIG_MUSE_UI_THEME
#include "muse_avatar_theme.h"
#include "muse_theme_lvgl.h"
#endif
#if CONFIG_MUSE_PIXEL_AVATAR
#include "muse_pixel_avatar.h"
#endif
#if CONFIG_MUSE_AVATAR_ANIMATIONS
#include "muse_avatar_motion.h"
#endif
#elif CONFIG_MUSE_PIXEL_AVATAR
/* The avatar face's pixel pack, without avatar sync: drawn where Pixel Muse is. */
#include "muse_pixel_avatar.h"
#if CONFIG_MUSE_UI_THEME
#include "muse_theme_policy.h"
#endif
#endif
#include "muse_settings.h"
#include "muse_settings_ui.h"
#include "muse_bambu175.h"
#if CONFIG_MUSE_BAMBU175
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "muse_clock.h"
#include "muse_watch175_face.h"
#include "nvs.h"
#endif
#if CONFIG_MUSE_LINGTTS175
#include "muse_lingtts175.h"
#endif
#if CONFIG_MUSE_ROTATE175
#include "muse_rotate175.h"
#endif
#if CONFIG_MUSE_BAMBU175
#include "boards/muse_lcd_bands.h"   /* v61 present horizon for finger extrapolation (drag, rotate or not) */
#endif
#if CONFIG_MUSE_PLUSH175
#include "muse_plush175.h"   /* 1.0.3: frame geometry macros, no hardcoded 384x320 */
LV_FONT_DECLARE(muse_font_plush_time_74)
LV_FONT_DECLARE(muse_font_cjk_noto_16)
#define muse_font_plush_date_26 muse_font_cjk_noto_16 /* public build: Noto fallback, CJK font subset not redistributed */
#endif
#include "muse_vol_show.h"
#include "muse_ring_clip.h"
#include "muse_state.h"
#include "muse_text.h"
#include "muse_wifi.h"
#include "muse_voice.h"
#include "muse_notify_time.h"   /* 1.31: Always card, chirp cap */
#include "muse_tickle.h"   /* 1.30: rub / four taps -> laugh */
#include "muse_volume_swipe.h"
#if CONFIG_MUSE_VIDEO
#include "muse_video.h"
#endif
#if CONFIG_MUSE_BOARD_SENSECAP_WATCHER
#include "muse_review.h"
#endif
#if CONFIG_MUSE_APP_VIEW
#include "muse_app_view.h"
#endif
#if CONFIG_MUSE_WATCHER_CAMERA
#include "boards/watcher_camera.h"
#endif
#if CONFIG_MUSE_BOARD_WXM_WG1200
#include "esp_attr.h"
#endif

static const char *TAG = "muse_ui";

#define METER_SEGS 14
#define METER_SEG_PX 9
#define METER_GAP_PX 4
#define RING_RANGE 1000
#define CAPTION_W 256           /* 16 columns of unscii_16, the width reply captions wrap to */
#define CAPTION_LINE_SPACE 2
#define LATIN_BAND_MARGIN 26    /* a small screen's accented captions clear its button icons */
#define LONG_MUSE_TOP 44        /* long layout: Muse's top, under the state and name rows, while a reply shows */
#define LONG_HINTS_H 135        /* long layout: the bottom strip, for the key hints, speaker and page dots */
#define LONG_LINE_SPACE 4
#define ART_BLANK_ROWS 3        /* Muse's art never reaches the grid's bottom rows */
#define MINI_CELL_PX 2          /* Muse's grid cells over a reply that's read */
#define ANSWER_MS 300           /* Muse making room for a reply, and back */
#define SPEAKER_PX 64
#define SPEAKER_GROW_PX 8       /* how much the speaker button swells while held */
#define SPEAKER_HOLD_MS 400     /* LVGL's long press */
#define VOLUME_HINT_HOLD_MS 450
#define VOLUME_HINT_FADE_MS 250

#define COLOR_DIM 0x8b84a8
#define COLOR_CAPTION 0xd8d2ff
#define COLOR_RING_BG 0x140f22
#define COLOR_METER_OFF 0x1d1733
#define COLOR_ACCENT 0xa77dff
#define COLOR_DOT_OFF 0x464646   /* white on, #464646 off */
#define COLOR_DOT_ON 0xffffff
#define COLOR_LIT 0xf2efff
#define COLOR_APPROVAL 0x3fe0d0     /* Muse waits for the owner's OK: unlike busy's amber working accent */
#define COLOR_NO_CREDITS 0xff6e6e
#define SETTINGS_TICK_S 0.25f
#define MENU_IDLE_CLOSE_MS 30000   /* an idle menu closes after 30 s */
#define STUCK_PRESS_MS 60000       /* a touch held this long stops counting as activity */

/* Text on 128 px screens, as in the button menu (muse_menu.c). */
#if LV_FONT_MONTSERRAT_12
#define FONT_COMPACT (&lv_font_montserrat_12)
#else
#define FONT_COMPACT (&lv_font_montserrat_14)
#endif

/*
 * Two layouts: the full one (round 466 px or similar) with a progress ring,
 * level meter and settings tile, and a compact one for tiny screens (128 px)
 * where Muse fills the screen and text overlays it.
 */
static int s_w, s_h;
static bool s_small;
static bool s_tall;         /* compact, with room above and below Muse (StickS3) */
static bool s_long;         /* tall enough for a page of the reply under Muse */
static int s_canvas_px;     /* Muse's size on screen */
static int s_dy;            /* full layout: offset from a 466 px tall screen */
static lv_indev_t *s_indev;
static lv_obj_t *s_tv;
static bool s_swipe_enabled = true;
static bool s_touch_talk_down;
static volatile bool s_volume_swiping;   /* input task: suppress screen-hold PTT */
static uint32_t s_volume_swipe_ms;   /* last PRESSING tick: stuck-flag fallback */
static muse_volume_swipe_t s_volume_swipe;
static lv_obj_t *s_volume_hint;
static lv_obj_t *s_volume_percent, *s_volume_bar;
#if CONFIG_MUSE_VOICE_NOTE_TOGGLE
static bool s_note_listening;   /* a toggled note is recording: keep its face up */
#endif
/* True while the face tile is the visible tile. Updated in the LVGL task;
 * read from any task (single word, benign if briefly stale). */
static volatile bool s_face_active = true;
static lv_obj_t *s_face;
#if CONFIG_MUSE_BAMBU175
/* v14: Settings is not a tileview page on this board (the tileview
 * holds only the face and the printer page); it is a full-screen
 * overlay pulled down from the top edge, over whichever of the two
 * pages is showing, and pushed back up by its bottom handle. */
static bool s_settings_open;
static bool s_settings_closing;   /* 1.17: close slide running; whole-frame present held to the end */
/* Settings slide layer (pull/push drag + snap animation): while set,
 * the scene under/over the overlay is frozen like a phone shade --
 * avatar/chrome/settings ticks stop invalidating, partial flushes
 * are dropped without a redraw (muse_lcd_bands queue_band), each
 * y move invalidates the whole screen once so LVGL renders the
 * scene once per presented frame (not partial-then-whole), the
 * present gear locks to 2 and rotate fill drops to nearest.
 * Volatile: read from the LCD send task (present_plan/fill). */
static volatile bool s_settings_sliding;
static bool s_cells_valid;        /* avatar cell cache (defined state; see invalidate_muse) */
static volatile int64_t s_present_anim_until_us;   /* v61: a snap/slide animation owns the screen until then */
/* v17: phone-like paging is a custom drag (on_page_drag below), not
 * the tileview's native scroll: native scroll + snap + the dynamic
 * SCROLLABLE toggling never followed the finger (ning's IMG_7151
 * comparison with his phone home screen: drag to the middle, hold,
 * drag back, release to snap). The tileview stays non-scrollable
 * on this board and the drag moves its scroll offset 1:1. */
static bool s_drag_tracking;    /* a touch that may become a page drag */
static bool s_drag_claimed;     /* horizontal: locked to paging for this touch */
static lv_point_t s_drag_start;
static int s_drag_start_scroll;
static int s_drag_last_x;
static uint32_t s_drag_last_ms;
static float s_drag_vel;        /* finger velocity, px/ms, smoothed */
static void on_page_drag(lv_event_t *e);
static void drag_tick(void);   /* v18: drag move sampled on swipe_tick's timer */
/* v20: settings pull-down sampled like the page drag. The v14 top
 * strip object alone never reliably got the touch (narrow 54px strip
 * on a round screen, volume swipe claims vertical first), so ning
 * found settings still behaving like a left-right page.
 * v22: the pull itself follows the finger like the page drag --
 * drag down from the top and the overlay tracks 1:1, hold it
 * mid-way, drag back, release to snap open or closed by position
 * or fling velocity; push up from the bottom of Settings likewise. */
static bool s_setdrag_tracking;   /* a touch that may become a settings drag */
static bool s_setdrag_claimed;    /* vertical: locked to Settings for this touch */
static bool s_setdrag_opening;    /* true: pull down to open; false: push up to close */
static lv_point_t s_setdrag_start;
static int s_setdrag_base_y;      /* overlay y at the claim point */
static int s_setdrag_claim_y;     /* finger y at the claim point */
static int s_setdrag_last_y;
static uint32_t s_setdrag_last_ms;
static float s_setdrag_vel;       /* finger velocity, px/ms, smoothed */
static bool s_setdrag_touch_down; /* v23: tick-side touch transition (PRESSED may be missed) */
static void settings_drag_tick(void);
static void settings_drag_release(void);
static void finish_volume_swipe(void);
#endif

static void update_tileview_swipe(void)
{
    if (!s_tv) return;
    bool enabled = s_swipe_enabled && !s_touch_talk_down && !s_volume_swiping;
#if CONFIG_MUSE_BAMBU175
    enabled = false;   /* v17: custom drag paging owns the tileview offset */
#endif
#if CONFIG_MUSE_VOICE_NOTE_TOGGLE
    enabled = enabled && !s_note_listening;
#endif
    if (enabled != lv_obj_has_flag(s_tv, LV_OBJ_FLAG_SCROLLABLE)) {
        lv_obj_set_flag(s_tv, LV_OBJ_FLAG_SCROLLABLE, enabled);
    }
}

static void tile_changed_cb(lv_event_t *e)
{
    lv_obj_t *tv = lv_event_get_target(e);
    s_face_active = (lv_tileview_get_tile_active(tv) == s_face);
#if CONFIG_MUSE_LATEST_REPLY
    muse_latest_reply_set_visible(lv_tileview_get_tile_active(tv) == muse_latest_reply_tile());
#endif
}

/* From any task: the face tile is the currently visible tile. */
static bool face_shown(void)
{
#if CONFIG_MUSE_APP_VIEW
    if (muse_app_view_tick()) {
        return false;   /* an app covers it: a held touch is the app's, not push-to-talk */
    }
#endif
#if CONFIG_MUSE_BAMBU175
    if (s_settings_open) {
        return false;   /* Settings covers the face: a held touch is its, not push-to-talk */
    }
#endif
    return s_face_active;
}

bool muse_ui_face_active(void)
{
    /* The option picker covers it too: a held touch chooses, it doesn't talk. */
    return !muse_options_ui_open() && face_shown();
}

/* A phone's app may have the touch (muse_touch_set_shareable): the face, nothing over it. Never Settings, its
 * keyboard, the passcode or the menu. From LVGL's read. */
static bool touch_shareable(void)
{
    return muse_ui_face_active() && !muse_menu_is_open() && !muse_passcode_ui_covering()
           && !muse_passcode_ui_locked_face();
}

bool muse_ui_volume_swiping(void)
{
    return s_volume_swiping;
}
static lv_obj_t *s_settings;
static lv_obj_t *s_printer;   /* Bambu printer page, when built */
#if CONFIG_MUSE_BAMBU175
static lv_obj_t *s_settings_return;   /* tile under the Settings overlay */
#endif
static lv_obj_t *s_status;     /* the Status page, one swipe right of the home */
/* Page dots, at most: the latest reply (CONFIG_MUSE_LATEST_REPLY), Status
 * (the v1.0 home), the face or home, Settings; s_ndots of them are made. */
#define PAGE_DOTS 4
static lv_obj_t *s_dots[PAGE_DOTS];
static int s_ndots;
/* The v1.0 home: the reference layout on every full-layout touch
 * panel (muse_home.c). Compact and keys-only boards keep their faces. */
#if MUSE_HOME_UI
static bool s_home;
#else
static const bool s_home = false;   /* the v1.0 home: builds with BLE gadget audio (muse_home_ui.h) */
#endif
static muse_home_geom_t s_hg;
static lv_obj_t *s_wifi_icon;
static lv_obj_t *s_ble_icon;
static lv_obj_t *s_mute_icon;   /* the compact faces' top row says a muted speaker too */
static lv_obj_t *s_cover;
#if CONFIG_MUSE_REPLY_NOTIFY
static lv_obj_t *s_flash;   /* white veil that blinks when a reply arrives */
#endif
static bool s_mic_ring_ready;   /* muse_mic_ring.h: painted at flush (on_flush_start) */

/*
 * The mic ring, the fast way: its
 * per-row spans (muse_mic_ring_row, the same rows the pictures drawn straight
 * to the panel get) are painted into each area LVGL renders, just before it
 * goes to the panel (LV_EVENT_FLUSH_START), so it costs the ring's own pixels
 * and nothing else: no draw tasks, no layer, nothing redrawn under it. It is
 * over everything LVGL draws (the top layer's cover and pairing card too)
 * and takes no touches.
 */
static void ring_fill(uint8_t *row, int x, int w, int a, int b, bool swapped)
{
    if (a < x) a = x;
    if (b > x + w) b = x + w;
    uint16_t px = swapped ? (uint16_t)(MUSE_MIC_RING_RGB565 >> 8 | (MUSE_MIC_RING_RGB565 & 0xFF) << 8)
                          : MUSE_MIC_RING_RGB565;
    uint16_t *p = (uint16_t *)(void *)row + (a - x), *e = (uint16_t *)(void *)row + (b - x);
    while (p < e) *p++ = px;   /* exactly 0xE1C7 on the panel */
}


#if CONFIG_MUSE_PLUSH175
/*
 * 1.0.10 (ning): the call waveform -- white radial bars just inside
 * the red mic ring, centred on the bottom of the circle and
 * symmetric left/right. Louder = wider and taller: the bars climb
 * further up both sides of the circle as the level rises, the
 * centre bar is the newest sample and the sides are older ones, so
 * the wave travels outward/upward. Flush-painted like the ring and
 * the turn dot (no LVGL objects, no extra redraw of the character);
 * plush_wave_sync() rebuilds the row spans at ~6 Hz (1.0.11) while a call
 * runs and invalidates only the bottom arc band. Silence still
 * shows a short centred stub so the call reads as live.
 */
#define WAVE_BARS 15            /* centre + 14 each side */
#define WAVE_STEP_DEG 4.2f      /* bar pitch along the circle */
#define WAVE_R_OUT 217          /* just inside the ring's inner r223 */
#define WAVE_MAX_SPANS 1400
typedef struct { int16_t y, x0, x1; } wave_span_t;
static wave_span_t s_wave_spans[WAVE_MAX_SPANS];
static int s_wave_nspans;
static bool s_wave_on;
static float s_wave_hist[WAVE_BARS];   /* [0] newest (centre) */
static float s_wave_level;             /* smoothed, drives the width */
static int64_t s_wave_last_us;

static void wave_invalidate(void)
{
    /* 1.0.11 (ning: call character very laggy/tearing): the old
     * whole band {24,318,441,465} repainted the character's torso
     * every 80 ms on top of the mouth frames. Invalidate only
     * where bars can be: the two side arcs and the bottom strip. */
    lv_area_t left = {24, 318, 98, 432};
    lv_area_t right = {368, 318, s_w - 25, 432};
    lv_area_t bottom = {92, 392, s_w - 93, s_h - 1};
    lv_obj_invalidate_area(lv_layer_sys(), &left);
    lv_obj_invalidate_area(lv_layer_sys(), &right);
    lv_obj_invalidate_area(lv_layer_sys(), &bottom);
}

static void wave_build(void)
{
    s_wave_nspans = 0;
    if (!s_wave_on || s_w <= 0) return;
    float cx = s_w / 2.0f, cy = s_h / 2.0f;
    /* How far up the sides the wave reaches: quiet = a centred
     * stub, loud = most of the way up both sides. */
    float reach = 2.0f + s_wave_level * (WAVE_BARS - 3.0f);
    for (int i = -(WAVE_BARS - 1); i < WAVE_BARS; i++) {
        int ai = i < 0 ? -i : i;
        if (ai > reach + 1.0f) continue;
        float taper = 1.0f - 0.45f * (ai / (float)(WAVE_BARS - 1));
        float edge = ai <= reach ? 1.0f : reach + 1.0f - ai;   /* fade the tip bar in */
        float len = (7.0f + s_wave_hist[ai] * 27.0f) * taper * edge;
        if (len < 4.0f) len = 4.0f;
        /* Bar directions are fixed: trig once, not 29x per rebuild. */
        static float ux_tab[2 * WAVE_BARS - 1], uy_tab[2 * WAVE_BARS - 1];
        static bool trig_ready;
        if (!trig_ready) {
            for (int k = -(WAVE_BARS - 1); k < WAVE_BARS; k++) {
                float ang = (90.0f + k * WAVE_STEP_DEG) * 3.14159265f / 180.0f;
                ux_tab[k + WAVE_BARS - 1] = cosf(ang);
                uy_tab[k + WAVE_BARS - 1] = sinf(ang);
            }
            trig_ready = true;
        }
        float ux = ux_tab[i + WAVE_BARS - 1], uy = uy_tab[i + WAVE_BARS - 1];
        /* Row spans of this bar: stamp along its radial line. Only
         * the touched rows are cleared/scanned (was all 466). */
        static int16_t row_lo[466], row_hi[466];
        int y_min = 466, y_max = -1;
        {
            int ya = (int)(cy + uy * (WAVE_R_OUT - len)) - 4;
            int yb = (int)(cy + uy * WAVE_R_OUT) + 4;
            if (ya > yb) { int t = ya; ya = yb; yb = t; }
            if (ya < 0) ya = 0;
            if (yb >= s_h) yb = s_h - 1;
            if (yb >= 466) yb = 465;
            for (int y = ya; y <= yb; y++) row_lo[y] = row_hi[y] = -1;
        }
        for (float r = WAVE_R_OUT - len; r <= WAVE_R_OUT; r += 1.0f) {
            int px = (int)lroundf(cx + ux * r), py = (int)lroundf(cy + uy * r);
            for (int dy = -2; dy <= 2; dy++) {
                int y = py + dy;
                if (y < 0 || y >= s_h || y >= 466) continue;
                if (y < y_min) y_min = y;
                if (y > y_max) y_max = y;
                int hw = dy == -2 || dy == 2 ? 1 : 2;   /* rounded bar, ~5 px wide */
                if (row_lo[y] < 0 || px - hw < row_lo[y]) row_lo[y] = px - hw;
                if (px + hw + 1 > row_hi[y]) row_hi[y] = px + hw + 1;
            }
        }
        for (int y = y_min; y <= y_max && y < 466; y++) {
            if (y < 0 || row_lo[y] < 0 || s_wave_nspans >= WAVE_MAX_SPANS) continue;
            s_wave_spans[s_wave_nspans++] = (wave_span_t){ y, row_lo[y], row_hi[y] };
        }
    }
}

static void wave_paint(uint8_t *base, int stride, int ax, int ay, int aw, int ah, bool swapped)
{
    if (!s_wave_on) return;
    uint16_t px = swapped ? 0xFFFF : 0xFFFF;   /* white either byte order */
    for (int i = 0; i < s_wave_nspans; i++) {
        int y = s_wave_spans[i].y;
        if (y < ay || y >= ay + ah) continue;
        int a = s_wave_spans[i].x0, b = s_wave_spans[i].x1;
        if (a < ax) a = ax;
        if (b > ax + aw) b = ax + aw;
        if (b <= a) continue;
        uint16_t *row = (uint16_t *)(void *)(base + (size_t)(y - ay) * stride) + (a - ax);
        for (int x = a; x < b; x++) *row++ = px;
    }
}

static bool notify_card_active(void);   /* defined below */
/* LVGL task (mode_watch, 15 ms): sample the level at ~12 Hz while a
 * call runs, rebuild spans, invalidate the bottom arc band only.
 * On call end, one last invalidation clears the wave. */
static void plush_wave_sync(void)
{
    bool in_call = muse_voice_in_call();
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    in_call = in_call || muse_call_active();
#endif
    /* 1.0.13 (ning): the wave also runs on a long-press BOOT turn
     * (listening and the spoken reply), not only in a call -- it
     * never showed there before. */
    muse_mode_t mode = muse_state_mode(NULL);
    in_call = in_call || mode == MUSE_MODE_LISTENING ||
              (mode == MUSE_MODE_SPEAKING && muse_state_own_turn());
    /* 1.0.15 (ning): no wave while a push card is read aloud --
     * call and long-press keep it, the push circle stays clean. */
    if (notify_card_active()) in_call = false;
    int64_t now = esp_timer_get_time();
    if (!in_call) {
        if (s_wave_on) {
            s_wave_on = false;
            s_wave_nspans = 0;
            s_wave_level = 0;
            memset(s_wave_hist, 0, sizeof(s_wave_hist));
            wave_invalidate();
        }
        return;
    }
    if (s_wave_on && now - s_wave_last_us < 160000) return;   /* 1.0.11: 6 Hz, half the repaint load in a call */
    s_wave_last_us = now;
    /* 1.0.13 (ning: "he speaks and the wave does not move"): the
     * shared level is the speaker's while Muse talks and zero in
     * WORKING, and a 6 Hz sample of an instantaneous 20 ms chunk
     * misses speech peaks. Drive the wave from the peak-held mic
     * level, falling back to the speaker level for Muse's voice,
     * with a gain so ordinary speech climbs the sides. */
    float mic = muse_state_mic_level();
    float level = muse_state_level();
    if (mic > level) level = mic;
    level *= 1.6f;
    if (level < 0) level = 0;
    if (level > 1) level = 1;
    s_wave_level += (level - s_wave_level) * (level > s_wave_level ? 0.55f : 0.18f);
    memmove(&s_wave_hist[1], &s_wave_hist[0], sizeof(float) * (WAVE_BARS - 1));
    s_wave_hist[0] = level;
    s_wave_on = true;
    wave_build();
    wave_invalidate();
}
#endif

static void on_flush_start(lv_event_t *e)
{
    bool ring = muse_mic_ring_on();
    bool dot = muse_turn_dot_shown() != MUSE_TURN_DOT_OFF;   /* the turn dot: the same way, after the ring */
#if CONFIG_MUSE_PLUSH175
    if (!ring && !dot && !s_wave_on) {
#else
    if (!ring && !dot) {
#endif
        return;
    }
    lv_display_t *disp = lv_event_get_target(e);
    const lv_area_t *a = lv_event_get_param(e);
    lv_draw_buf_t *buf = lv_display_get_buf_active(disp);
    lv_color_format_t cf = lv_display_get_color_format(disp);
    if (!a || !buf || !buf->data || (cf != LV_COLOR_FORMAT_RGB565 && cf != LV_COLOR_FORMAT_RGB565_SWAPPED)) {
        return;
    }
    uint32_t stride = buf->header.stride;
    uint8_t *base = buf->data;
    int w = lv_area_get_width(a);
    if (lv_display_get_render_mode(disp) == LV_DISPLAY_RENDER_MODE_PARTIAL) {
        /* the buffer holds just this area */
    } else {
        base += (size_t)a->y1 * stride + (size_t)a->x1 * 2;   /* a frame-sized buffer */
    }
    if (dot) {
        muse_turn_dot_paint(base, (int)stride, a->x1, a->y1, w, a->y2 - a->y1 + 1, cf == LV_COLOR_FORMAT_RGB565_SWAPPED);
    }
#if CONFIG_MUSE_PLUSH175
    wave_paint(base, (int)stride, a->x1, a->y1, w, a->y2 - a->y1 + 1, cf == LV_COLOR_FORMAT_RGB565_SWAPPED);
#endif
    for (int y = a->y1; ring && y <= a->y2; y++) {
        int o0, o1, i0, i1;
        if (!muse_mic_ring_row(y, &o0, &o1, &i0, &i1)) {
            continue;
        }
        uint8_t *row = base + (size_t)(y - a->y1) * stride;
        if (i0 >= i1) {
            ring_fill(row, a->x1, w, o0, o1, cf == LV_COLOR_FORMAT_RGB565_SWAPPED);
        } else {
            ring_fill(row, a->x1, w, o0, i0, cf == LV_COLOR_FORMAT_RGB565_SWAPPED);
            ring_fill(row, a->x1, w, i1, o1, cf == LV_COLOR_FORMAT_RGB565_SWAPPED);
        }
    }
}

/* Redraws only the ring's own band when it turns on or off: slabs of rows,
 * each as wide as the ring reaches into them on either side. */
#define RING_SLABS 12

static void invalidate_ring(void)
{
    lv_obj_t *scr = lv_layer_sys();
    for (int k = 0; k < RING_SLABS; k++) {
        int y0 = s_h * k / RING_SLABS, y1 = s_h * (k + 1) / RING_SLABS - 1;
        int left = 0, right = s_w;   /* the inside to leave alone: the narrowest hole in the slab */
        bool any = false;
        for (int y = y0; y <= y1; y++) {
            int o0, o1, i0, i1;
            if (!muse_mic_ring_row(y, &o0, &o1, &i0, &i1)) continue;
            any = true;
            if (i0 >= i1) { left = s_w; right = 0; break; }   /* a solid row: the whole slab */
            if (i0 > left) left = i0;
            if (i1 < right) right = i1;
        }
        if (!any) continue;
        if (left >= right) {
            lv_area_t all = { 0, y0, s_w - 1, y1 };
            lv_obj_invalidate_area(scr, &all);
        } else {
            lv_area_t l = { 0, y0, left - 1, y1 }, r = { right, y0, s_w - 1, y1 };
            lv_obj_invalidate_area(scr, &l);
            lv_obj_invalidate_area(scr, &r);
        }
    }
}
/*
 * The turn's status dot (muse_turn_dot.h): shown during a turn's
 * thinking and responding wherever the avatar isn't on the screen showing
 * them itself. s_avatar_up: this frame drew the face with Muse on it (the
 * face tile still, nothing over it); s_avatar_std: the avatar's own thinking
 * and speaking accents are the standard ones (a custom avatar's may not be: the dot
 * then shows over it too).
 */
static bool s_avatar_up;
static bool s_avatar_std = true;

static void invalidate_dot(void)
{
    int x0, y0, x1, y1;
    muse_turn_dot_box(&x0, &y0, &x1, &y1);
    lv_area_t box = { x0, y0, x1 - 1, y1 - 1 };
    lv_obj_invalidate_area(lv_layer_sys(), &box);   /* its box only, not the screen */
}

/* LVGL's task, every mode watch and frame: what the dot shows now; its box
 * drawn again only when its look changes (at most 12.5 times a second). */
static void turn_dot_sync(void)
{
    if (!s_mic_ring_ready) {
        return;   /* nothing painted at flush yet */
    }
    muse_turn_dot_kind_t kind = muse_turn_dot_kind(muse_state_mode(NULL));
    if (s_avatar_up && s_avatar_std) {
        kind = MUSE_TURN_DOT_OFF;   /* Muse's own thinking and speaking show it */
    }
    /* No dot in a realtime voice call: its screens stay as the call has them. */
    bool in_call = muse_voice_in_call();
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    in_call = in_call || muse_call_active();
#endif
    muse_turn_dot_set_in_call(in_call);
    /* 1.40 (ning): the Control Centre overlay brings its title up to the top
     * centre, where the dot sits (y 32); lift the dot to y 14 while the
     * overlay is open/sliding/closing so it clears the title and still shows
     * whether a turn is thinking/responding. */
    static bool s_dot_raised;
    bool raise = s_settings_open || s_settings_sliding || s_settings_closing;
    if (raise != s_dot_raised) {
        s_dot_raised = raise;
        int x0, y0, x1, y1;
        muse_turn_dot_box(&x0, &y0, &x1, &y1);
        lv_area_t old = { x0, y0, x1 - 1, y1 - 1 };
        lv_obj_invalidate_area(lv_layer_sys(), &old);
        muse_turn_dot_set_cy(raise ? 14.0f : 32.0f);
        muse_turn_dot_box(&x0, &y0, &x1, &y1);
        lv_area_t now = { x0, y0, x1 - 1, y1 - 1 };
        lv_obj_invalidate_area(lv_layer_sys(), &now);
    }
    if (muse_turn_dot_update(kind, esp_timer_get_time())) {
        invalidate_dot();
    }
}

static lv_obj_t *s_pair;
/* "Updating N%"'s dim second line, on every board: the card's
 * one-line hint, sized to fit each update screen's card. */
#define MUSE_UPDATE_HINT_WRITING "Don't touch it until it's done"
static lv_obj_t *s_pair_code;
static lv_obj_t *s_pair_title;
static lv_obj_t *s_pair_hint;
#if CONFIG_MUSE_BOARD_WXM_WG1200 || CONFIG_MUSE_BAMBU175
static lv_obj_t *s_notify_card;
static lv_obj_t *s_notify_title;
static lv_obj_t *s_notify_msg;
static lv_obj_t *s_notify_msg_box;  /* 1.28 round-card scroll viewport */
static lv_obj_t *s_notify_footer;
#if CONFIG_MUSE_BAMBU175
/* WB V5 "Wear card": header (avatar, name, sub, time), chips row. */
static lv_obj_t *s_notify_head;
static lv_obj_t *s_notify_avatar;
static lv_obj_t *s_notify_name;
static lv_obj_t *s_notify_sub;
static lv_obj_t *s_notify_time;
static lv_obj_t *s_notify_chips;
static lv_obj_t *s_notify_btn_ok;
static lv_obj_t *s_notify_btn_later;
extern const lv_image_dsc_t muse_notify_avatar;
extern const lv_image_dsc_t muse_notify_avatar_small;   /* 1.0.19: 60x60 card avatar */
#endif
EXT_RAM_BSS_ATTR static char s_notify_title_buf[96];
EXT_RAM_BSS_ATTR static char s_notify_msg_buf[768];
static int64_t s_notify_expire_us;
static bool s_notify_pending_show;
static bool s_notify_pending_hide;
static bool s_notify_active;
#endif
/* 1.03: while the push card is up it is the one showing of the push
 * text -- the same text as a caption underneath (plus the spinning
 * ring) was the concurrent-redraw mosaic ning filmed. Caption labels
 * stay hidden and the ring does not spin under the card. */
static bool notify_card_active(void)
{
#if CONFIG_MUSE_BOARD_WXM_WG1200 || CONFIG_MUSE_BAMBU175
    return s_notify_active;
#else
    return false;
#endif
}
/* Setting a set-up gadget up again on a touch board: the code line becomes
 * the prompt's Confirm control (a tap elsewhere does nothing; the back gesture
 * or the phone dismisses the prompt). An update's confirm prompt takes the same
 * control. One card shows at a time, and the control acts only on the card
 * that shows it: the update's Confirm never confirms a re-setup waiting under
 * it, nor the reverse. */
typedef enum {
    PAIR_OK_NONE = 0,
    PAIR_OK_SETUP,    /* a re-setup's Confirm (on_pair_ok) */
    PAIR_OK_UPDATE,   /* the update's Confirm (on_pair_ok; on_any_press passes it only a real touch) */
} pair_ok_t;
static pair_ok_t s_pair_ok;

/* A touch that may confirm a prompt, a setup's, a re-setup's or the update's: a finger on the panel in a release
 * build, never a bench press (the console's press= or a Nordic UART line's), whatever link it came over; with no
 * person in the loop (test and automation images, muse_input.h MUSE_NO_PERSON) the bench's presses too. */
static bool touch_confirms(void)
{
#if MUSE_NO_PERSON
    return true;
#else
    return muse_touch_real();
#endif
}

static atomic_bool s_card_shown;   /* sync_card's last answer, for other tasks (muse_ui_card_shown) */

/* A card that asks for a press or a code is up: the pairing confirm, the update prompt, the re-setup prompt (all on
 * s_pair) or a passcode keypad. Nothing of a Live call's subtitles or its controls draws over one, so no caption
 * can lie over a Confirm (muse_subs_card, muse_call_card). LVGL's task: every frame, and as s_pair changes. */
static void sync_card(void)
{
    bool card = (s_pair && !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN)) || muse_passcode_ui_covering();
    atomic_store(&s_card_shown, card);
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    muse_subs_card(card);
    muse_call_card(card);
#else
    (void)card;
#endif
}

static atomic_bool s_ask_shown;   /* the update card asks and is on show (no video over it, the screen lit) */
/* This touch went down on Confirm (its PRESSED), as a real touch where one is needed; a PRESS_LOST clears it. And
 * the setup prompt's showing then (muse_link_prompt_seq): a touch down before it armed never confirms it. */
static bool s_ok_down;
static uint32_t s_ok_seq;

/* Confirm takes a tap, on either card: a press on the control and its release on it too (its hit area). A press
 * that slides off before it lifts, a swipe that starts on it, confirms nothing. */
static void on_pair_ok(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_ok_down = s_pair_ok != PAIR_OK_NONE && touch_confirms();
        if (s_pair_ok != PAIR_OK_NONE && !s_ok_down) {
            ESP_LOGW(TAG, "setup prompt: a real press is needed");
        }
#if CONFIG_MUSE_GADGET_BLE_AUDIO
        if (s_pair_ok == PAIR_OK_UPDATE && !atomic_load(&s_ask_shown)) {
            s_ok_down = false;   /* down while the update card wasn't on show: its tap isn't the update's */
        }
#endif
        s_ok_seq = muse_link_prompt_seq();
        return;
    }
    bool down = s_ok_down;
    s_ok_down = false;
    if (code != LV_EVENT_CLICKED || !down || !touch_confirms()) {
        return;   /* PRESS_LOST, or not a real touch's tap */
    }
    lv_point_t pt;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_indev_get_point(indev, &pt);
    if (!lv_obj_hit_test(s_pair_code, &pt)) {
        return;   /* let go off the control: no tap */
    }
#if CONFIG_MUSE_GADGET_BLE_AUDIO
    if (s_pair_ok == PAIR_OK_UPDATE) {
        if (muse_local_press_prompting() && atomic_load(&s_ask_shown)) {
            (void)muse_local_press_note("a tap on the update card's Confirm");
            muse_state_poke();
        }
        return;
    }
    if (muse_local_press_prompting()) {
        return;   /* the update holds the card (drawn at the next chrome tick): no re-setup confirms under it */
    }
#endif
    if (s_pair_ok == PAIR_OK_SETUP && s_ok_seq == muse_link_prompt_seq()) {
        (void)muse_link_confirm_key_press();   /* one tap on Confirm pairs, a first setup or a re-setup */
    }
}

static void set_pair_ok(pair_ok_t card)
{
    if (card == s_pair_ok) {
        return;
    }
    s_pair_ok = card;
    bool on = card != PAIR_OK_NONE;
    lv_obj_set_flag(s_pair_code, LV_OBJ_FLAG_CLICKABLE, on);
    /* A generous hit area: the control and its ring, and a margin of a tenth of the screen's shorter side. */
    lv_obj_set_ext_click_area(s_pair_code, on ? (s_w < s_h ? s_w : s_h) / 10 : 0);
    lv_obj_set_style_border_width(s_pair_code, on ? 2 : 0, 0);
    lv_obj_set_style_pad_hor(s_pair_code, on ? 14 : 0, 0);
    lv_obj_set_style_pad_ver(s_pair_code, on ? 4 : 0, 0);
}
static lv_obj_t *s_upd_bar;   /* the update's bar, made at the first update (none before) */
static lv_obj_t *s_canvas;
static lv_obj_t *s_mic_icon;
static lv_obj_t *s_ptt_hint, *s_spk_hint, *s_pwr_hint;
#if LV_USE_SNAPSHOT
static volatile bool s_bench_demo;
void muse_ui_bench_demo(bool enabled)
{
    s_bench_demo = enabled;   /* display-only: never changes BLE identity/setup */
}
#endif
static lv_obj_t *s_ring;
static lv_obj_t *s_bar;     /* compact layout's stand-in for the ring */
#if CONFIG_MUSE_SMALL_FULL_REPLY
#define FULL_REPLY_TOP 18   /* under the compact status line */
static const lv_font_t *s_full_font;   /* the reply's font, from the Text size setting */
static int s_full_size = -1;           /* the setting s_full_font was picked for */
static int s_full_reply_h;  /* the caption's height while it fills the screen */
static bool s_full_reply;
static bool s_caption_shown;
#endif
static lv_obj_t *s_state_lbl;
static lv_obj_t *s_name_lbl;    /* this gadget's own name, to tell it from the next one */
#if CONFIG_MUSE_PLUSH175
static lv_obj_t *s_plush_time_lbl;   /* test 1.0 home: big time + date over the character */
static lv_obj_t *s_plush_date_lbl;
static lv_obj_t *s_plush_status_row;    /* 1.0.7: yields to the mic ring / turn dot */
static lv_obj_t *s_plush_dot_spacer;    /* 1.0.7: opens between Wi-Fi and battery for the dot */
static bool s_state_busy;               /* 1.0.21: system working (not idle/Ready) -> pill takes the date row */
#endif
static lv_obj_t *s_power_lbl;
static lv_obj_t *s_battery_icon;   /* v24: drawn battery in the status row (NULL: text label) */
static lv_obj_t *s_caption_lbl;
static lv_obj_t *s_reply_lbl;   /* full layout: the reply's page while answering */
#if CONFIG_MUSE_BOARD_SENSECAP_WATCHER
static lv_obj_t *s_review_position;
#endif
static lv_obj_t *s_meter[METER_SEGS];
static lv_obj_t *s_speaker;
static lv_obj_t *s_speaker_icon;
static lv_obj_t *s_aux_icon;
#if CONFIG_MUSE_ROTATE175
/* v42: the status row (Wi-Fi/battery) as an object, so the rotation
 * sync can dodge it round the fixed physical-key icons; the speaker's
 * and page dots' home offsets (from the centre) for the same sync;
 * and the dizzy envelope fed to the avatar pose. */
static lv_obj_t *s_status_row;
static int s_speaker_base[2];
static bool s_speaker_base_set;
/* v43 (ning, IMG_7219/7220): speaker/power/Boot form a fixed triangle
 * (keys right, speaker left vertex), glyphs turning with the picture;
 * the speaker stays hidden until the character is tapped, then shows
 * for a few seconds. */
#define SPEAKER_HOME_X (-172)
#define SPEAKER_HOME_Y 0
static int64_t s_speaker_until_us;
static void speaker_reveal(void)
{
    s_speaker_until_us = esp_timer_get_time() + 4000000;
    if (s_speaker) lv_obj_remove_flag(s_speaker, LV_OBJ_FLAG_HIDDEN);
}
static bool speaker_revealed(void)
{
    return esp_timer_get_time() < s_speaker_until_us;
}
static int s_dot_base[PAGE_DOTS][2];
#endif
#if CONFIG_MUSE_BAMBU175
/* 1.29 sleepy / waking performances (avatar/muse_pixel.c draws them
 * from pose progress; this file only decides when they play).
 *
 * Sleepy is predicted, not scheduled: auto-sleep fires when the
 * idle time passes the sleep setting (muse_input check_sleep), so
 * the last 4 s before that are known here from muse_state_idle_secs.
 * Any interaction pokes the idle clock back to zero, which cancels
 * sleepy (and the pending snores) on the next frame -- the screen
 * timing itself is untouched. Manual sleep from a menu has no
 * 4 s warning and simply goes dark as before.
 *
 * Waking plays on the dark->lit transition in update_sleep, but
 * only for a user wake: push paths (notify card, attention image,
 * update card) stamp s_push_wake_until_us before waking, so a
 * night push lights the screen without the stretch. A dark spell
 * under 3 s (a quick off/on) also skips it. */
static int64_t s_dark_since_us;
static _Atomic int64_t s_push_wake_until_us;  /* stamped from push tasks */
static int64_t s_waking_start_us;
static float s_sleepy_prev_t = -1.0f;   /* last frame's sleepy seconds */

/* 1.30 tickle (muse_tickle.h recognizes, tickle_tick below samples and
 * arbitrates): a rub or four taps starts the laugh; activity (another
 * reversal or tap) keeps it looping; 1.2 s after the last activity the
 * laugh gives way to 1.6 s of panting, then idle. */
static muse_tickle_t s_tickle;
static bool s_tickle_touch_down;
static int64_t s_tickle_start_us;    /* laugh start, 0 = not laughing */
static int64_t s_tickle_last_us;     /* last tickle activity */
static int s_tickle_vol_origin;      /* volume/speaker at touch-down, for */
static bool s_tickle_speaker_origin; /* restoring a claimed volume swipe */

/* The sleepy snores (at 2.4 s and 3.2 s of the timeline): a short
 * low synthesized breath, well under the chirp's level, generated
 * sample by sample -- no audio asset. One throwaway task per snore
 * (deleted on exit, nothing resident), writing in 10 ms pieces so
 * an interaction cancels it almost at once. */
#define SNORE_AMP 1500.0f   /* chirp is 7000, wheel tick 3000: a murmur */
static atomic_bool s_snore_busy;
static atomic_bool s_snore_cancel;
static atomic_int s_snore_variant;
static void __attribute__((optimize("Os"))) snore_task(void *arg)
{
    (void)arg;
    int variant = atomic_load(&s_snore_variant);
    enum { MS = 520, N = MUSE_AUDIO_RATE * MS / 1000, CHUNK = MUSE_AUDIO_RATE / 100 };
    int16_t buf[CHUNK];   /* on the throwaway task's stack, no bss */
    float f0 = variant ? 74.0f : 84.0f;   /* second snore a touch deeper */
    float phase = 0.0f, lp = 0.0f;
    uint32_t rng = 0x2545f491u + (uint32_t)variant * 0x9e3779b9u;
    for (int base = 0; base < N && !atomic_load(&s_snore_cancel); base += CHUNK) {
        int n = N - base < CHUNK ? N - base : CHUNK;
        for (int i = 0; i < n; i++) {
            float x = (float)(base + i) / N;
            float f = f0 * (1.0f - 0.22f * x);          /* pitch sags as it ends */
            phase += 2.0f * 3.14159265f * f / MUSE_AUDIO_RATE;
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            float noise = (float)(int32_t)rng / 2147483648.0f;
            lp += (noise - lp) * 0.08f;                  /* breath, low-passed */
            float env = sinf(3.14159265f * x);
            env *= env;
            float s = sinf(phase) + 0.45f * sinf(2.0f * phase)
                    + 0.18f * sinf(3.0f * phase) + 1.6f * lp;
            buf[i] = (int16_t)(s * env * SNORE_AMP);
        }
        muse_audio_write(buf, n);
    }
    muse_audio_write_end();
    atomic_store(&s_snore_busy, false);
    vTaskDelete(NULL);
}
static void snore_start(int variant)
{
    if (!muse_board->audio_init || !muse_settings_speaker_on() ||
        muse_settings_volume() <= 0) {
        return;
    }
    if (atomic_exchange(&s_snore_busy, true)) return;   /* one at a time */
    atomic_store(&s_snore_variant, variant);
    atomic_store(&s_snore_cancel, false);
    if (xTaskCreate(snore_task, "snore", 3072, NULL, 2, NULL) != pdPASS) {
        atomic_store(&s_snore_busy, false);
    }
}

/* Pose progress for the 1.29 performances (0 = not playing).
 * Talking or listening takes the face back at once from all three.
 * Os/noinline: frame_tick_body is hot and XIP headroom is tight. */
static void __attribute__((noinline, optimize("Os")))
expr_pose_feed(muse_mode_t mode, float *out_dizzy, float *out_sleepy,
               float *out_waking, float *out_tickle, float *out_pant)
{
    /* 1.29 performances for the avatar renderer, each as progress
     * 0..1 through its timeline (0 = not playing). Talking or
    * listening takes the face back at once from all three. */
    float pose_dizzy = 0.0f, pose_sleepy = 0.0f, pose_waking = 0.0f;
    float pose_tickle = 0.0f, pose_pant = 0.0f;
#if CONFIG_MUSE_ROTATE175
    if (s_face_active && (mode == MUSE_MODE_IDLE || mode == MUSE_MODE_THINKING)) {
        pose_dizzy = muse_rotate175_dizzy_progress();
    }
#endif
#if CONFIG_MUSE_BAMBU175
    if (pose_dizzy <= 0.0f && s_face_active && mode == MUSE_MODE_IDLE &&
        !muse_voice_in_call()) {
        /* Tickle: laugh while the hand keeps it up (1.2 s of grace
         * after the last reversal/tap), then pant for 1.6 s. It holds
         * waking and sleepy off -- the hand is on the face. */
        if (s_tickle_start_us) {
            int64_t now_us = esp_timer_get_time();
            float since_last = (float)(now_us - s_tickle_last_us) / 1e6f;
            if (since_last < 1.2f) {
                float in = (float)(now_us - s_tickle_start_us) / 1e6f / 0.15f;
                pose_tickle = in < 1.0f ? (in > 0.01f ? in : 0.01f) : 1.0f;
            } else if (since_last < 2.8f) {
                float pt = (since_last - 1.2f) / 1.6f;
                pose_pant = pt < 0.15f ? pt / 0.15f
                          : pt > 0.75f ? (1.0f - pt) / 0.25f : 1.0f;
                if (pose_pant < 0.01f) pose_pant = 0.01f;
            } else {
                s_tickle_start_us = 0;
            }
        }
        /* Waking: 1.5 s from the dark->lit transition (update_sleep
         * already refused push wakes). A turn cancels it for good,
         * it does not resume after. */
        if (s_waking_start_us && pose_tickle <= 0.0f && pose_pant <= 0.0f) {
            float wt = (float)(esp_timer_get_time() - s_waking_start_us) / 1e6f;
            if (wt >= 0.0f && wt < 1.5f) {
                pose_waking = wt / 1.5f;
                if (pose_waking <= 0.0f) pose_waking = 0.001f;
            } else {
                s_waking_start_us = 0;
            }
        }
        /* Sleepy: the last 4 s before auto-sleep (see the state
         * block above). Holds that keep the panel lit past the
         * setting -- charged-hold, a push card up, local TTS --
         * also hold sleepy off, so it never yawns and then stays
         * lit; any poke resets the idle clock and cancels it. */
        int after_s = muse_settings_sleep_s();
        float sleepy_t = -1.0f;
        if (pose_waking <= 0.0f && pose_tickle <= 0.0f && pose_pant <= 0.0f && after_s > 8 && !muse_input_charged_hold() &&
            !muse_mic_ring_on() &&
            !s_notify_active && !s_notify_pending_show
#if CONFIG_MUSE_LINGTTS175
            && !muse_lingtts175_speaking()
#endif
#if CONFIG_MUSE_AVATAR_SYNC
            && !s_avatar_visible   /* a personal avatar covers Pixel Muse: no snore */
#endif
#if CONFIG_MUSE_PIXEL_AVATAR
            && !s_pixel_visible
#endif
        ) {
            float remain = (float)after_s - muse_state_idle_secs();
            if (remain > 0.0f && remain <= 4.0f) sleepy_t = 4.0f - remain;
        }
        if (sleepy_t >= 0.0f) {
            pose_sleepy = sleepy_t / 4.0f;
            if (pose_sleepy <= 0.0f) pose_sleepy = 0.001f;
            /* Snores at 2.4 s and 3.2 s, crossed since last frame. */
            if (s_sleepy_prev_t >= 0.0f) {
                if (s_sleepy_prev_t < 2.4f && sleepy_t >= 2.4f) snore_start(0);
                if (s_sleepy_prev_t < 3.2f && sleepy_t >= 3.2f) snore_start(1);
            }
        } else if (s_sleepy_prev_t >= 0.0f) {
            atomic_store(&s_snore_cancel, true);   /* interrupted: hush */
        }
        s_sleepy_prev_t = sleepy_t;
    } else {
        if (mode != MUSE_MODE_IDLE) s_waking_start_us = 0;
        s_tickle_start_us = 0;   /* a turn or a page change ends the laugh */
        if (s_sleepy_prev_t >= 0.0f) {
            atomic_store(&s_snore_cancel, true);
            s_sleepy_prev_t = -1.0f;
        }
    }
#endif
    *out_dizzy = pose_dizzy;
    *out_sleepy = pose_sleepy;
    *out_waking = pose_waking;
    *out_tickle = pose_tickle;
    *out_pant = pose_pant;
}
#endif
#if CONFIG_MUSE_BOARD_M5STACK_STOPWATCH_FAMILY && CONFIG_MUSE_REALTIME_VOICE
static lv_obj_t *s_talk_hint_lbl, *s_end_hint_lbl;
#define CALL_HINT_OUT 26   /* px outwards from the rim icon's x: the 320 px avatar's sparkles reach ~125 */
#endif
static lv_obj_t *s_image;   /* display.draw_url, over the face */
#if CONFIG_MUSE_WATCHER_CAMERA
static lv_obj_t *s_camera_hint;
#endif
static lv_image_dsc_t s_image_dsc;  /* its data is set once the image is shown */
/* The download writes the pixels without the display lock, so a big JPEG isn't
 * held up by each frame; this guards the buffer and what changed in it. */
static SemaphoreHandle_t s_image_mutex;
static uint16_t *s_image_buf;
/* muse_ui_image_hide_after()'s deadline: esp_timer milliseconds, wrapping
 * (compared as a signed difference), 0: none. */
static atomic_uint s_image_hide_ms;
static lv_area_t s_image_area;
static bool s_image_dirty;
#if CONFIG_MUSE_BAMBU175
/* ning's alert (v18): a display.draw_file/draw_url image is Muse asking for
 * attention (work done / approval needed). Wake (already done in
 * muse_ui_image_draw) and chirp up to 4 times, 4 s apart, until he taps the
 * image / talks / a call or menu takes the screen (all hide the image, which
 * clears s_alert_on). The image stays up and the screen is kept awake while
 * unconfirmed, capped at 10 min so an unattended board still sleeps.
 *
 * A push card (muse_ui_notify_show) chirps for as long as the card is
 * up instead (ning: sound and display for the same span, a tap stops
 * both): one chirp every 2.5 s until the card's expiry
 * (s_alert_chirp_until_us, which follows the expiry when TTS rolls it
 * forward in notify_sync), the tap / hide / expiry that clears
 * s_alert_on, or the same 10 min cap. 1.31's Always card is the
 * exception: it never expires, so its chirps are capped at 60 s
 * (muse_notify_time.h) and the card then stays up in silence until
 * tapped; the 10 min cap still bounds how long this task holds the
 * panel lit, after which auto-sleep may darken it with the card
 * still up underneath (wake shows it again). While the push is being read
 * aloud, a reply is speaking, ning is talking, or a call is on, the
 * chirp waits (alert_quiet) and resumes once quiet if the card is
 * still up -- it never talks over speech or a call. */
static atomic_bool s_alert_on;
static atomic_uint s_alert_gen;
/* esp_timer us the chirps run to; 0: the image alert's 4 chirps. */
static _Atomic int64_t s_alert_chirp_until_us;
static bool alert_quiet(void)
{
    if (muse_voice_in_call()) {
        return true;   /* a call: no chirping at all */
    }
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (muse_call_active()) {
        return true;
    }
#endif
#if CONFIG_MUSE_LINGTTS175
    if (muse_lingtts175_speaking()) {
        return true;   /* the push (or a reply) is being read aloud */
    }
#endif
    muse_mode_t m = muse_state_mode(NULL);
    return m == MUSE_MODE_SPEAKING || m == MUSE_MODE_LISTENING;
}
static TaskHandle_t s_alert_task;   /* WB wb2 power: woken by alert_start_until */
static void alert_task(void *arg)
{
    (void)arg;
    unsigned seen = 0;
    s_alert_task = xTaskGetCurrentTaskHandle();
    for (;;) {
        unsigned gen = atomic_load(&s_alert_gen);
        if (!atomic_load(&s_alert_on) || gen == seen) {
            /* WB wb2 power: sleep until an alert arrives (was 250 ms poll = 4 wakes/s). */
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
            continue;
        }
        seen = gen;
        int64_t start = esp_timer_get_time();
        int64_t next_chirp_us = start;   /* the first chirp at once */
        int chirps = 0;
        while (atomic_load(&s_alert_on) && atomic_load(&s_alert_gen) == gen &&
               esp_timer_get_time() - start < 600LL * 1000000LL) {
            muse_state_poke();   /* full brightness while alerting */
            int64_t until_us = atomic_load(&s_alert_chirp_until_us);
            int64_t now = esp_timer_get_time();
            bool want = until_us ? now < until_us : chirps < 4;
            if (want && now >= next_chirp_us && !alert_quiet()) {
                muse_audio_chirp(1);
                chirps++;
                next_chirp_us = esp_timer_get_time() +
                                (until_us ? 2500000LL : 4000000LL);
            }
            /* 200 ms: notice a tap, the card's expiry, and speech
             * ending (chirps resume) promptly. While quiet the due
             * chirp simply stays due, so it sounds as soon as the
             * reading / call ends and the card is still up. */
            vTaskDelay(pdMS_TO_TICKS(200));
        }
    }
}
static void alert_start_until(int64_t chirp_until_us)
{
    static atomic_bool started;
    atomic_store(&s_alert_chirp_until_us, chirp_until_us);
    atomic_fetch_add(&s_alert_gen, 1);
    atomic_store(&s_alert_on, true);
    if (!atomic_exchange(&started, true)) {
        xTaskCreate(alert_task, "img_alert", 4096, NULL, 3, NULL);
    } else if (s_alert_task) {
        xTaskNotifyGive(s_alert_task);
    }
}
static void alert_start(void)
{
    alert_start_until(0);   /* an attention image: 4 chirps, as before */
}
#endif
static bool s_ready;
/* The avatar face (muse_ui_face_bg_set): the picture under the home's
 * chrome in Pixel Muse's place. s_face_bg_buf is what LVGL draws (LVGL task
 * only); the next one waits in s_face_bg_next until the frame tick takes it. */
static lv_obj_t *s_face_bg;
/* PSRAM where the build allows it (the face holds no internal RAM, mg_face.c). */
#if defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) && CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY && __has_include("esp_attr.h")
#include "esp_attr.h"
#define FACE_BG_PSRAM EXT_RAM_BSS_ATTR
#else
#define FACE_BG_PSRAM
#endif
static lv_image_dsc_t s_face_bg_dsc FACE_BG_PSRAM;
static uint16_t *s_face_bg_buf;
/* The next picture: 0 nothing new, FACE_BG_NONE back to Pixel Muse, else
 * the pixels (muse_ui_face_bg_set, any task; taken by the frame tick). */
#define FACE_BG_NONE ((uintptr_t)1)
static atomic_uintptr_t s_face_bg_next;
static bool s_face_bg_reply;   /* a reply's page holds the face: Pixel Muse and plain black for it */
#if CONFIG_MUSE_PLUSH175
/* Test 1.0 plush: the borrowed buffer muse_plush175.c decodes into.
 * muse_ui never frees it (the owner outlives every hand-over), and
 * s_face_bg_dirty asks the frame tick to invalidate its lower region
 * after a fresh frame lands. */
static uint16_t *s_face_bg_borrowed;
static atomic_bool s_face_bg_dirty;
static _Atomic int64_t s_face_bg_dirty_rect;   /* packed x1|y1<<16|x2<<32|y2<<48, -1 = whole frame */
/* 1.0.7 (ning: the character tore in calls): one borrowed buffer,
 * decoded on Core 0 while LVGL renders it on Core 1. Idle frames
 * differ by a few pixels of fur, so a decode landing mid-render
 * was invisible; call mouth frames differ across the whole
 * character and decode is contended, so the next decode overwrote
 * the buffer under LVGL's render -- top half one frame, bottom
 * half the next -- and its changed-rect was diffed against a
 * frame the panel had never shown, leaving stale patches. The
 * handshake: every handed-over frame bumps s_face_bg_handed; the
 * frame tick invalidates it and remembers the generation and
 * rect; LV_EVENT_FLUSH_FINISH for a flush intersecting that rect
 * (LVGL has finished reading the buffer into its draw buffer;
 * the panel write after that reads the draw buffer, not ours)
 * marks it presented. The decoder waits for presented before
 * decoding into the buffer again (bounded, muse_plush175.c), so
 * no second 167 KB buffer is taken from the call/TTS memory. */
static atomic_uint s_face_bg_handed;
static atomic_uint s_face_bg_presented;
static uint32_t s_face_bg_awaiting;      /* LVGL task only */
static lv_area_t s_face_bg_awaiting_rect;
#endif

/* The avatar face is drawn now (LVGL task). */
static bool face_bg_up(void)
{
#if CONFIG_MUSE_PLUSH175
    /* 1.0.2: the plush character is the only theme -- it stays up
     * through voice replies and calls too, never yielding to the
     * pixel character or a black reply page. */
    return s_face_bg_buf != NULL;
#else
    return s_face_bg_buf && !s_face_bg_reply;
#endif
}

static void face_bg_visibility(void)
{
    if (!s_face_bg || !s_canvas) {
        return;
    }
    bool up = face_bg_up();
    lv_obj_set_flag(s_face_bg, LV_OBJ_FLAG_HIDDEN, !up);
#if CONFIG_MUSE_PLUSH175
    lv_obj_set_flag(s_canvas, LV_OBJ_FLAG_HIDDEN, true);   /* pixel theme deleted: never shown */
#else
    lv_obj_set_flag(s_canvas, LV_OBJ_FLAG_HIDDEN, up);   /* the avatar is the face: no Pixel Muse */
#endif
}

static float s_level;
static int s_shown_state = -1;
static const char *s_shown_name;
#if CONFIG_MUSE_GADGET_BLE_STANDALONE
static const char *s_idle_name = "Open Muse app";   /* idle's label: set by the BLE client's state */
#else
static const char *s_idle_name = "Ready";   /* idle's label: set by the Wi-Fi and Muse connection states */
#endif
static int s_shown_lit = -1;
static uint32_t s_shown_accent;
static uint32_t s_shown_status_accent;   /* the label and ring: WORKING recolours within THINKING */
static muse_presence_t s_presence;   /* Muse's own status (muse_state_presence) */
static char s_presence_text[MUSE_PRESENCE_TEXT_MAX];
static uint32_t s_presence_version, s_shown_presence_version;
static bool s_meter_visible = true;
static int s_ring_value = -1;
static uint32_t s_caption_version;
static float s_next_power_update;
static float s_next_settings_tick;
static bool s_dark;
static int s_brightness = -1;       /* last applied */
static int s_preview_brightness = -1;
static int s_shown_page = -1;
static int s_shown_speaker = -1;
static muse_mode_t s_last_mode = MUSE_MODE_COUNT;
static muse_mode_t s_last_epaper_pose = MUSE_MODE_COUNT;

#if CONFIG_MUSE_BAMBU175
/* Settings overlay (v14, see s_settings_open): slide down over the
 * current page, slide back up to it. The tileview never moves, so
 * closing returns to the page it was opened from. */
static void settings_slide_set(bool on)
{
    if (s_settings_sliding == on) return;
    s_settings_sliding = on;
    ESP_LOGI(TAG, "settings slide %s y=%d free PSRAM %u largest %u",
             on ? "begin" : "end", s_settings ? lv_obj_get_y(s_settings) : 0,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

static void settings_overlay_y(void *obj, int32_t y)
{
    if (y == lv_obj_get_y(obj)) return;
    lv_obj_set_y(obj, y);
    /* One whole-screen invalid area: LVGL renders the scene once.
     * The old/new overlay areas alone could flush as partials,
     * which the whole-frame present drops and redraws whole --
     * two scene renders per presented frame, uneven intervals. */
    lv_obj_invalidate(lv_screen_active());
}

/* Snap-open finished: unfreeze and repaint whole once, which also
 * restores edge-bilinear rotate fill (nearest only while sliding). */
static void settings_overlay_opened(lv_anim_t *anim)
{
    (void)anim;
    settings_slide_set(false);
    lv_obj_invalidate(lv_screen_active());
}

static void settings_overlay_hidden(lv_anim_t *anim)
{
    lv_obj_add_flag(anim->var, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_y(anim->var, 0);
    s_settings_closing = false;
    settings_slide_set(false);   /* final whole redraw below is the sharp settle frame */
    /* 1.20: the slide is over and the overlay is hidden, so now --
     * not mid-animation, while the sub-page is still on screen --
     * go home, which drops the open sub-page chain (50-90 KB of
     * LVGL objects) instead of keeping it resident until the next
     * open. Reopening mid-slide cancels this callback, so a
     * half-closed Settings the user pulls back keeps its page. */
    muse_settings_ui_go_home();
    /* 1.17 (ning: lower half kept flashing after leaving Settings):
     * the avatar only invalidates changed cells while covered, so
     * the two frame buffers held different lower halves and partial
     * presents alternated them. Force one whole-screen redraw with
     * the cell cache invalidated: both buffers realign at once. */
    s_cells_valid = false;
    lv_obj_invalidate(lv_screen_active());
    ESP_LOGI(TAG, "1.17 settings exit: full redraw, free PSRAM %u largest %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

/* v22: show the overlay ready to be dragged/slid in, at y = -s_h
 * (fully above the screen) unless it is already partly visible. */
static void settings_overlay_prepare(void)
{
    if (!s_settings_open) {
        s_settings_return = s_tv ? lv_tileview_get_tile_active(s_tv) : s_face;
    }
    s_settings_open = true;
    s_settings_closing = false;
    lv_anim_delete(s_settings, settings_overlay_y);
    if (lv_obj_has_flag(s_settings, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(s_settings, LV_OBJ_FLAG_HIDDEN);
    }
    /* v23: a stale y (0 from the hidden callback, or past the top)
     * must not leave the overlay covering the page or unreachable:
     * only a partly-pulled overlay keeps its y. */
    int y = lv_obj_get_y(s_settings);
    if (y <= -s_h || y >= 0) {
        lv_obj_set_y(s_settings, -s_h);
    }
    lv_obj_move_foreground(s_settings);
    /* 1.39 (ning): the unread pill / option chip sits on lv_layer_top, above
     * this screen-level overlay, and update_chrome doesn't run while the
     * slide freezes the scene -- left alone it floated on top of the Control
     * Centre all the way down ("未读信息在最顶层"). Hide it the moment the
     * pull claims the touch; update_chrome brings it back when the overlay
     * closes. */
    muse_options_ui_tick(false);
}

static void settings_overlay_open(void)
{
    if (!s_settings) return;
    s_setdrag_tracking = false;
    s_setdrag_claimed = false;
    if (s_settings_open && !lv_obj_has_flag(s_settings, LV_OBJ_FLAG_HIDDEN) &&
        lv_obj_get_y(s_settings) == 0) {
        if (s_settings_sliding) {   /* drag released already at the top */
            settings_slide_set(false);
            lv_obj_invalidate(lv_screen_active());
        }
        return;   /* already fully open */
    }
    settings_overlay_prepare();
    int y = lv_obj_get_y(s_settings);
    if (y < 0) {
        lv_anim_t anim;
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, s_settings);
        lv_anim_set_exec_cb(&anim, settings_overlay_y);
        lv_anim_set_values(&anim, y, 0);
        /* Snap scaled by distance (v24: slower than v22's 120+180,
         * whose last ~350 px landed in ~250 ms -- the whoosh ning
         * felt as a trigger, not a follow). Same timing to close. */
        lv_anim_set_duration(&anim, 140 + (-y) * 220 / (s_h > 0 ? s_h : 466));
        s_present_anim_until_us = esp_timer_get_time() +
            (140 + (-y) * 220 / (s_h > 0 ? s_h : 466) + 60) * 1000;
        lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
        lv_anim_set_completed_cb(&anim, settings_overlay_opened);
        settings_slide_set(true);
        lv_anim_start(&anim);
    } else {
        settings_slide_set(false);
    }
    update_tileview_swipe();
    s_shown_page = -1;
    s_next_settings_tick = 0;
}

static void settings_overlay_close(bool animate)
{
    if (!s_settings) return;
    s_setdrag_tracking = false;
    s_setdrag_claimed = false;
    if (!s_settings_open && lv_obj_has_flag(s_settings, LV_OBJ_FLAG_HIDDEN)) return;
    s_settings_open = false;
    s_settings_closing = true;   /* 1.17: present protection must not lapse mid-slide */
    /* Back to the page it was opened from, even if something moved
     * the tileview under the overlay meanwhile. (Callers heading
     * elsewhere -- muse_ui_show_face, muse_ui_goto -- set their tile
     * right after, overriding this.) */
    if (s_tv && s_settings_return &&
        lv_tileview_get_tile_active(s_tv) != s_settings_return) {
        lv_tileview_set_tile(s_tv, s_settings_return, LV_ANIM_OFF);
    }
    lv_anim_delete(s_settings, settings_overlay_y);
    if (animate) {
        lv_anim_t anim;
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, s_settings);
        lv_anim_set_exec_cb(&anim, settings_overlay_y);
        int y = lv_obj_get_y(s_settings);
        lv_anim_set_values(&anim, y, -s_h);
        lv_anim_set_duration(&anim, 140 + (y + s_h) * 220 / (s_h > 0 ? s_h : 466));
        s_present_anim_until_us = esp_timer_get_time() +
            (140 + (y + s_h) * 220 / (s_h > 0 ? s_h : 466) + 60) * 1000;
        lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
        lv_anim_set_completed_cb(&anim, settings_overlay_hidden);
        settings_slide_set(true);
        lv_anim_start(&anim);
    } else {
        lv_obj_add_flag(s_settings, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(s_settings, 0);
        s_settings_closing = false;
        settings_slide_set(false);
        /* Whole-frame protection through the settle redraw below,
         * as the animated path's +60 ms tail already gives. */
        s_present_anim_until_us = esp_timer_get_time() + 120000;
        /* 1.20: already hidden (no slide to wait for): same
         * sub-page drop as settings_overlay_hidden(). */
        muse_settings_ui_go_home();
        s_cells_valid = false;   /* 1.17: same buffer realign as the animated exit */
        lv_obj_invalidate(lv_screen_active());
    }
    update_tileview_swipe();
    s_shown_page = -1;
    s_next_settings_tick = 0;
}

/* Edge handles (visual only since v22): the pill marks where the
 * settings drag starts -- top edge pulls Settings down following
 * the finger, bottom edge inside Settings pushes it back up
 * (settings_drag_tick). The strip stays clickable so a touch there
 * does not fall through to the page/settings list underneath, but
 * it no longer triggers anything itself.
 * 1.0.5 (ning): no top pill on the plush home -- it sat over the
 * status row. Visual only: the strip and the pull-down drag
 * (settings_drag_tick, SETDRAG_OPEN_ZONE) are untouched, and the
 * bottom pill inside Settings stays as the push-up affordance.
 * Other builds keep both pills. */
#define SETTINGS_HANDLE_H 90
#define SETTINGS_HANDLE_W 340

static lv_obj_t *settings_handle(lv_obj_t *parent, bool top)
{
    lv_obj_t *strip = lv_obj_create(parent);
    lv_obj_remove_style_all(strip);
    /* v42: the bottom strip is clickable only over the closing arm
     * zone (SETDRAG_ZONE is defined below; keep the two in step), so
     * list rows above it stay tappable/scrollable. The top strip is
     * visual only and keeps its full height. */
    lv_obj_set_size(strip, SETTINGS_HANDLE_W, top ? SETTINGS_HANDLE_H : 44);
    lv_obj_align(strip, top ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID, 0, 0);
    /* v23: the top strip is visual only. Clickable, it became the
     * pressed object for every top-edge touch and the pull-down
     * never reliably started on hardware (bottom push-up, whose
     * strip sits inside Settings, worked). Let top touches fall
     * through to the page; settings_drag_tick samples them. */
    if (top) {
        lv_obj_remove_flag(strip, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_add_flag(strip, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_remove_flag(strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
#if CONFIG_MUSE_PLUSH175
    if (top) return strip;   /* 1.0.5: no top pill (see above) */
#endif
    /* A small pill, so the edge reads as a handle. */
    lv_obj_t *pill = lv_obj_create(strip);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, 56, 5);
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(0x8a939e), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_60, 0);
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(pill, top ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID,
                 0, top ? 7 : -7);
    return strip;
}

#if CONFIG_MUSE_BAMBU175
/* ---- v17 custom page drag: face <-> printer, following the finger ----
 * The tileview scroll offset moves 1:1 with the finger, so the pages
 * can be held mid-way and dragged back; release snaps to the nearer
 * page (or the fling direction) with a short ease-out.
 * Direction arbitration with the other gestures on the face:
 * horizontal claim at dx >= 14 px and dx >= dy locks paging for the
 * touch (volume lets go, on_volume_swipe); a vertical claim by the
 * volume swipe (s_volume_swiping) or the top settings handle's
 * strip abandons the drag. Push-to-talk (mic icon) and Settings
 * open make a touch ineligible from the start.
 * v18: the move is sampled on swipe_tick's 15 ms timer, not on
 * LV_EVENT_PRESSING. LVGL's indev send_event forwards only PRESSED /
 * RELEASED / CLICKED / LONG_PRESSED (etc.) to indev callbacks --
 * PRESSING, PRESS_LOST and CANCEL go to the pressed object only --
 * so v17's indev PRESSING registration never fired and paging was
 * dead on hardware. PRESSED/RELEASED still arrive via the indev;
 * the timer also covers a release the indev never forwards
 * (wait_until_release turns it into an object-only PRESS_LOST). */
static void drag_scroll_to(void *obj, int32_t x)
{
    lv_obj_scroll_to_x(obj, x, LV_ANIM_OFF);
}

static void drag_snap_done(lv_anim_t *anim)
{
    (void)anim;
    if (!s_tv || !s_printer) return;
    int mid = (lv_obj_get_x(s_face) + lv_obj_get_x(s_printer)) / 2;
    lv_obj_t *target = lv_obj_get_scroll_x(s_tv) > mid ? s_printer : s_face;
    lv_tileview_set_tile(s_tv, target, LV_ANIM_OFF);   /* exact offset + tile_act */
    lv_obj_send_event(s_tv, LV_EVENT_VALUE_CHANGED, NULL);
    s_shown_page = -1;   /* dots follow at once */
}

static bool drag_eligible(lv_point_t *point)
{
    if (!s_tv || !s_printer || !muse_bambu175_enabled() || s_settings_open || !s_swipe_enabled ||
        s_touch_talk_down || muse_menu_is_open() || muse_passcode_ui_covering() ||
        muse_passcode_ui_locked_face() || s_image_dsc.data ||
        (s_cover && !lv_obj_has_flag(s_cover, LV_OBJ_FLAG_HIDDEN)) ||
        (s_pair && !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN))) {
        return false;
    }
    /* The top settings handle's strip keeps its touches. */
    if (point->y < SETTINGS_HANDLE_H && abs(point->x - s_w / 2) < SETTINGS_HANDLE_W / 2) {
        return false;
    }
    return true;
}

/* One drag sample while the finger is down (swipe_tick's timer). */
static void drag_move(lv_point_t *point)
{
    if (s_volume_swiping && !s_drag_claimed) {
        s_drag_tracking = false;   /* volume claimed vertical first */
        return;
    }
    int dx = point->x - s_drag_start.x, dy = point->y - s_drag_start.y;
    if (!s_drag_claimed) {
        if (abs(dx) < 10 || abs(dx) < abs(dy)) return;   /* 1.01: claim sooner, less dead travel */
        s_drag_claimed = true;   /* locked horizontal for this touch */
        finish_volume_swipe();
        s_drag_start = *point;   /* no jump: drag from the claim point */
        s_drag_start_scroll = lv_obj_get_scroll_x(s_tv);
        s_drag_last_x = point->x;
        s_drag_last_ms = lv_tick_get();
        s_drag_vel = 0;
        return;
    }
    uint32_t now = lv_tick_get();
    if (now > s_drag_last_ms) {
        float v = (float)(point->x - s_drag_last_x) / (float)(now - s_drag_last_ms);
        s_drag_vel = s_drag_vel * 0.6f + v * 0.4f;
        s_drag_last_x = point->x;
        s_drag_last_ms = now;
    }
    int lo = lv_obj_get_x(s_face), hi = lv_obj_get_x(s_printer);
    /* v61: sample the finger at the expected present moment, not
     * now, so waiting for the TE window does not add lag. Capped:
     * a stopped finger's velocity decays on the tick, and 20 px
     * bounds any overshoot. */
    int ahead = (int)(s_drag_vel * (float)muse_lcd_bands_present_horizon_us() / 1000.0f);
    if (ahead > 20) ahead = 20;
    if (ahead < -20) ahead = -20;
    int x = s_drag_start_scroll - (point->x + ahead - s_drag_start.x);
    if (x < lo) x = lo;
    if (x > hi) x = hi;
    lv_obj_scroll_to_x(s_tv, x, LV_ANIM_OFF);   /* 1:1 with the finger */
}

/* Finger up (or lost): snap to the nearer page / fling direction. */
static void drag_release(void)
{
    if (s_drag_tracking && s_drag_claimed && s_tv && s_printer) {
        int lo = lv_obj_get_x(s_face), hi = lv_obj_get_x(s_printer);
        int x = lv_obj_get_scroll_x(s_tv);
        int target;
        if (s_drag_vel < -0.35f) {
            target = hi;        /* fling left: printer */
        } else if (s_drag_vel > 0.35f) {
            target = lo;        /* fling right: face */
        } else {
            target = x > (lo + hi) / 2 ? hi : lo;
        }
        int dist = abs(target - x);
        if (dist == 0) {
            drag_snap_done(NULL);
        } else {
            lv_anim_t anim;
            lv_anim_init(&anim);
            lv_anim_set_var(&anim, s_tv);
            lv_anim_set_exec_cb(&anim, drag_scroll_to);
            lv_anim_set_values(&anim, x, target);
            lv_anim_set_duration(&anim, 120 + dist * 180 / (hi - lo > 0 ? hi - lo : 466));
            s_present_anim_until_us = esp_timer_get_time() +
                (120 + dist * 180 / (hi - lo > 0 ? hi - lo : 466) + 60) * 1000;
            lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
            lv_anim_set_completed_cb(&anim, drag_snap_done);
            lv_anim_start(&anim);
        }
    }
    s_drag_tracking = false;
    s_drag_claimed = false;
}

/* Called from swipe_tick every LV_DEF_REFR_PERIOD (15 ms): while a
 * tracked touch is down, follow it; if it lifted without an indev
 * RELEASED reaching us, release here so paging can never stick. */
static void drag_tick(void)
{
    if (!s_drag_tracking || !s_indev) return;
    if (lv_indev_get_state(s_indev) == LV_INDEV_STATE_PRESSED) {
        lv_point_t point;
        lv_indev_get_point(s_indev, &point);
        drag_move(&point);
    } else {
        drag_release();
    }
}

/* v22/v24: settings drag follows the finger, like the page drag.
 * Pull down from the top zone: the overlay's y tracks the finger
 * 1:1 from the touch start, can be held mid-way and dragged back;
 * release snaps open/closed by position or fling velocity. Push
 * up from the bottom zone inside Settings likewise. Sampled on
 * swipe_tick's 15 ms timer (same as drag_tick), so it does not
 * depend on the handle strip winning hit-testing, and moves at
 * the same full-frame refresh as horizontal paging.
 * Arbitration: mostly-vertical claim at |dy| >= 12 and |dy| > |dx| / 2
 * (a horizontal tie goes to paging, drag_move claims first in the
 * tick); claiming cancels paging and volume for this touch. A
 * middle-of-screen vertical swipe never starts tracking, so volume
 * keeps it; an upward swipe from the top zone is volume-up, not
 * Settings (only downward claims when opening). */
#define SETDRAG_ZONE 40        /* v42 (ning): closing arms only at the
                                * very bottom edge (bottom 40 px, the
                                * pill itself). v25's 90 px strip still
                                * stole ordinary list up-swipes that
                                * started low on the Settings page --
                                * a slight upward touch near the bottom
                                * closed Settings. Above the bottom
                                * 40 px the list owns the swipe; only a
                                * finger starting at the very bottom
                                * and pushing up closes. */
#define SETDRAG_OPEN_ZONE 110  /* v24: opening arms near the top handle
                                * (90 px) only. v23's 170 let a pull start
                                * 170 px down, so the overlay's bottom edge
                                * trailed the finger by up to ~182 px and
                                * the panel only arrived via the release
                                * snap; the bottom push-up, starting by
                                * its edge, never had that lag. */
#define SETDRAG_CLAIM 8   /* v26: opening claims sooner, less dead travel */
#define SETDRAG_CLOSE_CLAIM 28   /* v42: closing needs a deliberate 28 px
                                  * push up before it claims the touch,
                                  * so a slight upward brush at the
                                  * bottom edge scrolls/taps instead of
                                  * dragging Settings away. Release
                                  * still snaps by half-way/fling, so a
                                  * short push falls back open. */

/* Arm a possible settings drag from a touch-down point. Closed is
 * judged by the overlay itself (hidden or above the screen), not
 * only s_settings_open: a stale flag must not turn a top pull into
 * a bottom-zone close that can never start (v23). */
static void settings_drag_arm(lv_point_t *point)
{
    bool closed = !s_settings_open || !s_settings ||
                  lv_obj_has_flag(s_settings, LV_OBJ_FLAG_HIDDEN) ||
                  lv_obj_get_y(s_settings) < 0;
    s_setdrag_tracking = s_settings && !s_touch_talk_down && !muse_menu_is_open() &&
                         !muse_passcode_ui_covering() && !s_image_dsc.data &&
                         !(s_cover && !lv_obj_has_flag(s_cover, LV_OBJ_FLAG_HIDDEN)) &&
                         !(s_pair && !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN)) &&
                         ((closed && point->y <= SETDRAG_OPEN_ZONE) ||
                          (!closed && point->y >= s_h - SETDRAG_ZONE));
    s_setdrag_claimed = false;
    s_setdrag_opening = closed;
    s_setdrag_start = *point;
    s_setdrag_vel = 0;
    if (s_setdrag_tracking) {
        ESP_LOGI(TAG, "settings drag armed %s at y=%d", closed ? "open" : "close", point->y);
    }
}

static void settings_drag_release(void)
{
    if (s_setdrag_tracking && s_setdrag_claimed && s_settings) {
        int y = lv_obj_get_y(s_settings);
        bool open;
        /* v24: 0.35 px/ms is an ordinary pull speed, so almost every
         * release flung the panel the rest of the way -- the trigger
         * feel. A fling now needs 0.6 px/ms and a quarter of the
         * panel already travelling that way; anything slower, or
         * stopped mid-drag (velocity decays on the tick while held),
         * snaps by the half-way position alone, open and close alike. */
        if (s_setdrag_vel > 0.6f && y > -3 * s_h / 4) {
            open = true;        /* fling down */
        } else if (s_setdrag_vel < -0.6f && y < -s_h / 4) {
            open = false;       /* fling up */
        } else {
            open = y > -s_h / 2;
        }
        /* open()/close() clear the tracking flags and snap from y. */
        if (open) {
            settings_overlay_open();
        } else {
            settings_overlay_close(true);
        }
        return;
    }
    s_setdrag_tracking = false;
    s_setdrag_claimed = false;
}

static void settings_drag_tick(void)
{
    if (!s_indev || !s_settings) return;
    if (lv_indev_get_state(s_indev) != LV_INDEV_STATE_PRESSED) {
        s_setdrag_touch_down = false;
        if (s_setdrag_tracking) {
            settings_drag_release();   /* release the indev never forwarded */
        }
        return;
    }
    if (!s_setdrag_touch_down) {
        /* v23: arm from the tick's own touch-down transition too.
         * Relying only on the indev PRESSED callback left the top
         * pull dead on hardware while bottom push-up worked; the
         * 15 ms sample sees every touch regardless. One arm per
         * touch: a middle/volume or horizontal touch never re-arms. */
        s_setdrag_touch_down = true;
        if (!s_setdrag_tracking) {
            lv_point_t point;
            lv_indev_get_point(s_indev, &point);
            settings_drag_arm(&point);
        }
    }
    if (!s_setdrag_tracking) return;
    if (s_drag_claimed) {   /* paging locked horizontal */
        s_setdrag_tracking = false;
        s_setdrag_claimed = false;
        return;
    }
    lv_point_t point;
    lv_indev_get_point(s_indev, &point);
    int dx = point.x - s_setdrag_start.x, dy = point.y - s_setdrag_start.y;
    if (!s_setdrag_claimed) {
        if (s_touch_talk_down) {   /* push-to-talk owns this touch */
            s_setdrag_tracking = false;
            return;
        }
        int want = s_setdrag_opening ? dy : -dy;
        if (want < (s_setdrag_opening ? SETDRAG_CLAIM : SETDRAG_CLOSE_CLAIM) ||
            want * 2 <= abs(dx)) return;
        s_setdrag_claimed = true;   /* locked vertical for this touch */
        s_drag_tracking = false;
        /* v25: the rest of this touch is the settings drag, not a
         * list scroll or a row tap underneath it. wait_release
         * stops LVGL processing (scroll/click) until the finger
         * lifts; our 15 ms tick still samples point/state, and
         * covers the release LVGL then never forwards. */
        lv_indev_wait_release(s_indev);
        finish_volume_swipe();
        s_volume_swipe.tracking = false;
        if (s_setdrag_opening) {
            settings_overlay_prepare();   /* unhide at -s_h, foreground */
        } else {
            lv_anim_delete(s_settings, settings_overlay_y);   /* grab a snap */
        }
        settings_slide_set(true);   /* freeze the scene for the whole drag */
        ESP_LOGI(TAG, "settings drag claimed %s dy=%d", s_setdrag_opening ? "open" : "close", dy);
        /* v26: opening anchors the panel's bottom EDGE to the finger
         * (y = finger_y - s_h), the phone shade / LVGL native-scroll
         * feel ning asked us to look up: the edge is under the
         * fingertip from the claim on. v24 anchored by travel from
         * the touch start, so the edge trailed the finger by the
         * start height (up to the 110 px open zone) -- the panel
         * felt detached, arrived late, then snapped: "not following"
         * however exact the 1:1 delta was. Horizontal paging never
         * had this: its edge starts at the screen edge. Closing
         * keeps travel anchoring (push-up already felt right). */
        s_setdrag_base_y = s_setdrag_opening ? point.y - s_h
                                             : lv_obj_get_y(s_settings) + dy;
        s_setdrag_claim_y = point.y;
        s_setdrag_last_y = point.y;
        s_setdrag_last_ms = lv_tick_get();
        s_setdrag_vel = 0;
        /* fall through: position the overlay on this same tick */
    }
    uint32_t now = lv_tick_get();
    if (now > s_setdrag_last_ms) {
        float v = (float)(point.y - s_setdrag_last_y) / (float)(now - s_setdrag_last_ms);
        s_setdrag_vel = s_setdrag_vel * 0.6f + v * 0.4f;
        s_setdrag_last_y = point.y;
        s_setdrag_last_ms = now;
    }
    /* v61: finger position extrapolated to the expected present
     * moment (see drag_move), capped at 20 px. */
    int ahead = (int)(s_setdrag_vel * (float)muse_lcd_bands_present_horizon_us() / 1000.0f);
    if (ahead > 20) ahead = 20;
    if (ahead < -20) ahead = -20;
    int y = s_setdrag_base_y + (point.y + ahead - s_setdrag_claim_y);
    if (y < -s_h) y = -s_h;
    if (y > 0) y = 0;
    if (y != lv_obj_get_y(s_settings)) {
        settings_overlay_y(s_settings, y);   /* 1:1 with the finger, one whole render */
    }
}

static void on_page_drag(lv_event_t *e)
{
    lv_point_t point;
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        lv_indev_get_point(lv_indev_active(), &point);
        s_setdrag_touch_down = true;
        settings_drag_arm(&point);
        s_drag_tracking = drag_eligible(&point);
        s_drag_claimed = false;
        if (s_drag_tracking) {
            lv_anim_delete(s_tv, drag_scroll_to);   /* grab a snap mid-flight */
            s_drag_start = point;
            s_drag_start_scroll = lv_obj_get_scroll_x(s_tv);
            s_drag_last_x = point.x;
            s_drag_last_ms = lv_tick_get();
            s_drag_vel = 0;
        }
        break;
    case LV_EVENT_RELEASED:
        settings_drag_release();
        drag_release();
        break;
    default:
        break;
    }
}
#endif

/* After build_overlays: the overlay above the dots and the downloaded
 * image, its bottom handle above the settings pages, and the top
 * handle above both pages. */
static void build_settings_handles(void)
{
    if (!s_settings) return;
    /* Top handle first: the overlay, moved in front of it, covers it
     * while Settings is open (its title/back row stays touchable). */
    settings_handle(lv_screen_active(), true);
    lv_obj_move_foreground(s_settings);
    settings_handle(s_settings, false);
}
#endif /* CONFIG_MUSE_BAMBU175 */

/*
 * While Muse is thinking or speaking it shrinks to make room for the reply:
 * a little when the reply is heard, over a few lines to follow along, and
 * to the top when it's only read, over a page.
 */
typedef struct {
    const lv_font_t *font;
    int scale;               /* integer magnification keeps the caption typeface */
    int px, y;                /* Muse's size and centre */
    int cols, lines;          /* the reply's page */
    int w, h, top;            /* and where it goes */
    lv_text_align_t align;
    bool own_font;            /* font draws the reply's letters itself, not caption_font_for()'s */
    lv_obj_t *hides[4];       /* what it covers */
} answer_layout_t;

enum { ANSWER_HEARD, ANSWER_READ };
static answer_layout_t s_answers[2];
static int s_answer = -1;       /* the layout showing, or -1 */
static int s_page_for = -1;     /* the layout the reply's page is sized for */
static int s_read_size = -1;    /* the Text size the read layout is built for */
static int s_read_top, s_ring_in;   /* where a read page may start, and the ring's inner edge */
static int s_big_y;             /* Muse's centre at full size */
static int s_muse_y;            /* and now */
static bool s_muse_up;          /* long layout: up out of the reply's way */
static int s_from_px, s_from_y, s_to_px, s_to_y;

static const char *const MODE_NAMES[MUSE_MODE_COUNT] = {
    [MUSE_MODE_BOOT] = "Waking up",
    [MUSE_MODE_IDLE] = "Ready",
    [MUSE_MODE_LISTENING] = "",   /* no "Listening" text: the ring says it */
    [MUSE_MODE_THINKING] = "",    /* no text for these either: Muse or the turn dot */
    [MUSE_MODE_SPEAKING] = "",
    [MUSE_MODE_ERROR] = "Error",
    [MUSE_MODE_OFF] = "Goodbye",
};

/*
 * Muse reaches LVGL as an image whose pixels are made on demand: a decoder
 * scales the 64 px grid up one strip of rows at a time, so the full-size frame
 * never sits in RAM and LVGL never runs its (slow) image transform.
 *
 * LVGL splits each refresh into a tile per draw unit and draws them at once,
 * each with its own open decoder, so each one takes its own strip: with one
 * shared strip, a tile blended rows the other had just scaled into it.
 */
#define STRIP_ROWS 16
#define STRIPS LV_DRAW_SW_DRAW_UNIT_CNT

#define MUSE_PIXEL_MAX_PX 512   /* muse_pixel_set_size's cap */
#define DIRTY_RECTS_MAX 8       /* with the meter and labels, well inside LVGL's 32 areas */
#define DIRTY_MERGE_PX 2048     /* pixels that cost about one walk of the widget tree */

static lv_image_dsc_t s_muse_src;
static lv_draw_buf_t *s_strips[STRIPS];
static bool s_strip_busy[STRIPS];
#if CONFIG_MUSE_PIXEL_AVATAR
/* Without avatar sync (the avatar face's pixel pack) in PSRAM, as the face's own state. */
#if CONFIG_MUSE_AVATAR_SYNC
#define PIXEL_UI_PSRAM
#else
#define PIXEL_UI_PSRAM FACE_BG_PSRAM
#endif
static const muse_pixel_avatar_t *s_strip_pixels[STRIPS] PIXEL_UI_PSRAM;
static muse_pixel_pose_t s_strip_pixel_pose[STRIPS] PIXEL_UI_PSRAM,s_pixel_pose PIXEL_UI_PSRAM;
static muse_pixel_geometry_t s_pixel_geometry PIXEL_UI_PSRAM;
static uint32_t s_pixel_revision PIXEL_UI_PSRAM;
static bool s_pixel_visible PIXEL_UI_PSRAM;
#endif
#if CONFIG_MUSE_AVATAR_SYNC
static uint16_t s_strip_background[STRIPS];
#elif CONFIG_MUSE_PIXEL_AVATAR
static uint16_t s_strip_background[STRIPS] PIXEL_UI_PSRAM;
#endif
#if CONFIG_MUSE_AVATAR_SYNC
static const muse_avatar_image_t *s_strip_images[STRIPS];
static muse_avatar_transform_t s_strip_transform[STRIPS];
static muse_avatar_transform_t s_avatar_transform={1000,1000,0,MUSE_AVATAR_BILINEAR};
static float s_avatar_reaction_start=-10.0f,s_avatar_last_happy;
static uint32_t s_avatar_happy_seq;
static uint32_t s_avatar_revision;
static bool s_avatar_visible;
#endif
static uint16_t *s_cells;       /* each cell's colour as last invalidated */
static uint16_t *s_cell_row;    /* one screen row of Muse */
/* s_cells_valid is declared with the settings overlay state above. */

static lv_result_t muse_dec_info(lv_image_decoder_t *dec, lv_image_decoder_dsc_t *dsc, lv_image_header_t *header)
{
    (void)dec;
    if (dsc->src != &s_muse_src) {
        return LV_RESULT_INVALID;
    }
    *header = s_muse_src.header;
    return LV_RESULT_OK;
}

/* LVGL holds its decoder lock around open and close. */
static lv_result_t muse_dec_open(lv_image_decoder_t *dec, lv_image_decoder_dsc_t *dsc)
{
    (void)dec;
    for (int i = 0; i < STRIPS; i++) {
        if (!s_strip_busy[i]) {
            s_strip_busy[i] = true;
#if CONFIG_MUSE_AVATAR_SYNC
#if CONFIG_MUSE_PIXEL_AVATAR
            s_strip_pixels[i] = muse_pixel_avatar_acquire();
            s_strip_pixel_pose[i] = s_pixel_pose;
#endif
#if CONFIG_MUSE_AVATAR_ANIMATIONS
            s_strip_images[i] = muse_avatar_motion_acquire();
            if (!s_strip_images[i])
#endif
                s_strip_images[i] = muse_avatar_acquire();
            s_strip_transform[i] = s_avatar_transform;
            s_strip_background[i] = 0;
#if CONFIG_MUSE_UI_THEME
            /* Keep the image's own backdrop steady while its character bops,
             * including when the user explicitly selected the other UI mode. */
            uint32_t hint=muse_theme_hint();
#if CONFIG_MUSE_PIXEL_AVATAR
            /* A pack's transparent cells show the selected background, not the still's backdrop. */
            if (s_strip_pixels[i]) hint = 0;
#endif
            s_strip_background[i] = muse_theme_rgb565(hint&0x1000000u?hint:muse_theme_background());
#endif
#elif CONFIG_MUSE_PIXEL_AVATAR
            s_strip_pixels[i] = muse_pixel_avatar_acquire();
            s_strip_pixel_pose[i] = s_pixel_pose;
            s_strip_background[i] = 0;
#if CONFIG_MUSE_UI_THEME
            s_strip_background[i] = muse_theme_rgb565(muse_theme_background());
#endif
#endif
            dsc->user_data = s_strips[i];
            return LV_RESULT_OK;   /* the rest of the work is in get_area */
        }
    }
    return LV_RESULT_INVALID;
}

static lv_result_t muse_dec_get_area(lv_image_decoder_t *dec, lv_image_decoder_dsc_t *dsc,
                                     const lv_area_t *full, lv_area_t *area)
{
    (void)dec;
    int32_t y1 = area->y1 == LV_COORD_MIN ? full->y1 : area->y2 + 1;
    if (y1 > full->y2) {
        return LV_RESULT_INVALID;
    }
    int32_t y2 = LV_MIN(y1 + STRIP_ROWS - 1, full->y2);
    int32_t w = lv_area_get_width(full);
    lv_draw_buf_t *buf = lv_draw_buf_reshape(dsc->user_data, LV_COLOR_FORMAT_RGB565, w, y2 - y1 + 1, LV_STRIDE_AUTO);
    if (!buf) {
        return LV_RESULT_INVALID;
    }
#if CONFIG_MUSE_AVATAR_SYNC || CONFIG_MUSE_PIXEL_AVATAR
    bool personal = false;
    for (int i = 0; i < STRIPS; i++) {
#if CONFIG_MUSE_PIXEL_AVATAR
        if (s_strips[i] == dsc->user_data && s_strip_pixels[i]) {
            personal = muse_pixel_art_blit(&s_strip_pixels[i]->pack,dsc->header.w,
                &s_strip_pixel_pose[i],s_strip_background[i],(uint16_t *)buf->data,
                buf->header.stride / sizeof(uint16_t),full->x1,full->x2,y1,y2);
            break;
        }
#endif
#if CONFIG_MUSE_AVATAR_SYNC
        if (s_strips[i] == dsc->user_data && s_strip_images[i]) {
#if CONFIG_MUSE_AVATAR_WHITE_MATTE
            personal = muse_avatar_blit_alpha_transform(&s_strip_images[i]->data,muse_avatar_image_alpha(s_strip_images[i]),dsc->header.w,
                                        &s_strip_transform[i],s_strip_background[i],(uint16_t *)buf->data,
                                        buf->header.stride / sizeof(uint16_t),full->x1,full->x2,y1,y2);
#else
            personal = muse_avatar_blit_transform(&s_strip_images[i]->data,dsc->header.w,
                                        &s_strip_transform[i],s_strip_background[i],(uint16_t *)buf->data,
                                        buf->header.stride / sizeof(uint16_t),full->x1,full->x2,y1,y2);
#endif
            break;
        }
#endif
    }
    if (!personal)
#endif
        muse_pixel_scale((uint16_t *)buf->data, buf->header.stride / sizeof(uint16_t), full->x1, full->x2, y1, y2);
    area->x1 = full->x1;
    area->x2 = full->x2;
    area->y1 = y1;
    area->y2 = y2;
    dsc->decoded = buf;
    return LV_RESULT_OK;
}

static void muse_dec_close(lv_image_decoder_t *dec, lv_image_decoder_dsc_t *dsc)
{
    (void)dec;
    for (int i = 0; i < STRIPS; i++) {
        if (s_strips[i] == dsc->user_data) {
#if CONFIG_MUSE_PIXEL_AVATAR
            muse_pixel_avatar_release(s_strip_pixels[i]);
            s_strip_pixels[i] = NULL;
#endif
#if CONFIG_MUSE_AVATAR_SYNC
            muse_avatar_release(s_strip_images[i]);
            s_strip_images[i] = NULL;
#endif
            s_strip_busy[i] = false;   /* kept for the next open */
        }
    }
}

static void muse_image_init(void)
{
    s_muse_src.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_muse_src.header.cf = LV_COLOR_FORMAT_RGB565;
    s_muse_src.header.w = s_canvas_px;
    s_muse_src.header.h = s_canvas_px;
    s_muse_src.header.stride = s_canvas_px * sizeof(uint16_t);
    s_muse_src.data = (const uint8_t *)&s_muse_src;   /* LVGL skips sources without data */
    muse_pixel_set_size(s_canvas_px);

    for (int i = 0; i < STRIPS; i++) {
        s_strips[i] = lv_draw_buf_create(s_canvas_px, STRIP_ROWS, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
        assert(s_strips[i]);
    }
    lv_image_decoder_t *dec = lv_image_decoder_create();
    assert(dec);
    lv_image_decoder_set_info_cb(dec, muse_dec_info);
    lv_image_decoder_set_open_cb(dec, muse_dec_open);
    lv_image_decoder_set_get_area_cb(dec, muse_dec_get_area);
    lv_image_decoder_set_close_cb(dec, muse_dec_close);
    dec->name = "muse";

    s_cells = heap_caps_malloc(MUSE_PX_W * MUSE_PX_H * sizeof(uint16_t), MUSE_BIG_CAPS);
    bool direct = muse_pixel_cell_rgb565 && s_canvas_px >= MUSE_PX_W;
    if (!direct) {
        s_cell_row = heap_caps_malloc(MUSE_PIXEL_MAX_PX * sizeof(uint16_t), MUSE_BIG_CAPS);
    }
    if (!s_cells || (!direct && !s_cell_row)) {
        free(s_cells);
        free(s_cell_row);
        s_cells = s_cell_row = NULL;   /* redraw all of Muse every frame */
    }
}

/*
 * Most frames change only a few of Muse's cells, so only those are redrawn.
 * Each frame reads each cell's undimmed RGB565 color and compares it with the
 * last frame's. Custom avatars can omit that accessor: read back the cell's
 * first screen pixel instead (the faint grid never dims it). A row's
 * changed cells make one span, and neighbouring spans merge while the pixels
 * drawn for nothing cost less than LVGL's walk of the widget tree for one more
 * area.
 */
static int32_t cell_px(int cell, int size)
{
    return (cell * size + MUSE_PX_W - 1) / MUSE_PX_W;   /* a cell's first screen pixel */
}

static int32_t rect_cells(const lv_area_t *r)
{
    return lv_area_get_width(r) * lv_area_get_height(r);
}

static void invalidate_muse(void)
{
    int size = (int)s_muse_src.header.w;
    bool direct = muse_pixel_cell_rgb565 && size >= MUSE_PX_W;
    if (!s_cells || size < MUSE_PX_W || (!direct && !s_cell_row)) {
        /* A sub-64 px canvas skips grid cells, so representative sampling is
         * not meaningful (and a rounded-up sample can lie past the row). */
        lv_obj_invalidate(s_canvas);
        return;
    }
    lv_area_t r[MUSE_PX_H];   /* in cells */
    int n = 0;
    for (int cy = 0; cy < MUSE_PX_H; cy++) {
        if (!direct) {
            int32_t y = cell_px(cy, size);
            muse_pixel_scale(s_cell_row, size, 0, size - 1, y, y);
        }
        uint16_t *last = &s_cells[cy * MUSE_PX_W];
        int x1 = -1, x2 = -1;
        for (int cx = 0; cx < MUSE_PX_W; cx++) {
            uint16_t c = direct ? muse_pixel_cell_rgb565(cx, cy) : s_cell_row[cell_px(cx, size)];
            if (c != last[cx] || !s_cells_valid) {
                last[cx] = c;
                x1 = x1 < 0 ? cx : x1;
                x2 = cx;
            }
        }
        if (x2 >= 0) {
            r[n++] = (lv_area_t){x1, cy, x2, cy};
        }
    }
    s_cells_valid = true;

    int64_t merge_cells = (int64_t)DIRTY_MERGE_PX * MUSE_PX_W * MUSE_PX_H / (size * size);
    while (n > 1) {
        int best = 0;
        int32_t best_cost = INT32_MAX;
        for (int i = 0; i + 1 < n; i++) {
            lv_area_t j = {LV_MIN(r[i].x1, r[i + 1].x1), r[i].y1, LV_MAX(r[i].x2, r[i + 1].x2), r[i + 1].y2};
            int32_t cost = rect_cells(&j) - rect_cells(&r[i]) - rect_cells(&r[i + 1]);
            if (cost < best_cost) {
                best = i;
                best_cost = cost;
            }
        }
        if (n <= DIRTY_RECTS_MAX && best_cost > merge_cells) {
            break;
        }
        r[best].x1 = LV_MIN(r[best].x1, r[best + 1].x1);
        r[best].x2 = LV_MAX(r[best].x2, r[best + 1].x2);
        r[best].y2 = r[best + 1].y2;
        memmove(&r[best + 1], &r[best + 2], (n - best - 2) * sizeof(r[0]));
        n--;
    }

    lv_area_t at;
    lv_obj_get_coords(s_canvas, &at);
    for (int i = 0; i < n; i++) {
        lv_area_t a = {
            at.x1 + cell_px(r[i].x1, size),
            at.y1 + cell_px(r[i].y1, size),
            at.x1 + cell_px(r[i].x2 + 1, size) - 1,
            at.y1 + cell_px(r[i].y2 + 1, size) - 1,
        };
        lv_obj_invalidate_area(s_canvas, &a);
    }
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color);

/* A microphone from primitives: LVGL's symbol font has none. */
static lv_obj_t *make_mic(lv_obj_t *parent, int size)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, size, size);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
    int stroke = size / 10 > 1 ? size / 10 : 1;

    lv_obj_t *head = lv_obj_create(box);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, size * 3 / 8, size * 9 / 16);
    lv_obj_set_style_radius(head, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(head, LV_OPA_COVER, 0);
    lv_obj_align(head, LV_ALIGN_TOP_MID, 0, 0);

    lv_obj_t *cradle = lv_arc_create(box);
    lv_obj_set_size(cradle, size * 5 / 8 + stroke, size * 5 / 8 + stroke);
    lv_arc_set_bg_angles(cradle, 0, 180);
    lv_obj_remove_style(cradle, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(cradle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(cradle, 0, 0);
    lv_obj_set_style_arc_opa(cradle, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(cradle, stroke, LV_PART_MAIN);
    lv_obj_align(cradle, LV_ALIGN_TOP_MID, 0, 0);

    lv_obj_t *stem = lv_obj_create(box);
    lv_obj_remove_style_all(stem);
    lv_obj_set_size(stem, stroke, size * 7 / 8 - size * 5 / 8);
    lv_obj_set_style_bg_opa(stem, LV_OPA_COVER, 0);
    lv_obj_align(stem, LV_ALIGN_TOP_MID, 0, size * 5 / 8);

    lv_obj_t *base = lv_obj_create(box);
    lv_obj_remove_style_all(base);
    lv_obj_set_size(base, size * 3 / 8, stroke);
    lv_obj_set_style_bg_opa(base, LV_OPA_COVER, 0);
    lv_obj_align(base, LV_ALIGN_TOP_MID, 0, size * 7 / 8);
    return box;
}

static void color_mic(lv_obj_t *icon, uint32_t color)
{
    if (!icon) return;
    for (uint32_t i = 0; i < lv_obj_get_child_count(icon); i++) {
        lv_obj_t *part = lv_obj_get_child(icon, i);
        muse_theme_set_style_bg_color(part, lv_color_hex(color), 0);
        muse_theme_set_style_arc_color(part, lv_color_hex(color), LV_PART_MAIN);
    }
}

static void set_mic_color(uint32_t color)
{
    color_mic(s_mic_icon, color);   /* legacy face icon only */
}

static void on_touch_mic(lv_event_t *e)
{
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        if (!muse_input_talk_ok(muse_touch_real())) {
            ESP_LOGW(TAG, "talk button: a bench press: real press needed");   /* an injected one, on a release image */
            break;
        }
        s_touch_talk_down = true;
        update_tileview_swipe();
        if (muse_touch_real()) {
            muse_input_press(MUSE_PRESS_PANEL);   /* a finger's press (a bench press counts for nothing) */
        }
        muse_input_touch_talk(true);
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
    case LV_EVENT_CANCEL:
    case LV_EVENT_DEFOCUSED:
        muse_input_touch_talk(false);
        s_touch_talk_down = false;
        update_tileview_swipe();
        break;
    default:
        break;
    }
}

/* Icons beside the physical buttons, in place of an instruction caption. */
static void build_button_icons(lv_obj_t *face)
{
    if (muse_board->rim_controls) return;   /* dedicated rim hints below */
    const muse_button_hint_t *t = &muse_board->talk_hint, *a = &muse_board->aux_hint;
    /* 1.01 (ning): this mic is the Boot/talk key icon again -- v61
     * moved it into the status row as the Hey Muse icon and the Boot
     * key lost its marker. The status row gets its own listen mic. */
    s_mic_icon = make_mic(face, s_tall ? 24 : s_small ? 12 : 26);
    lv_obj_align(s_mic_icon, t->align, t->x, t->y);
    set_mic_color(COLOR_DIM);
    if (muse_board->touch_talk) {
        lv_obj_add_flag(s_mic_icon, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s_mic_icon, 12);
        for (uint32_t i = 0; i < lv_obj_get_child_count(s_mic_icon); i++) {
            lv_obj_remove_flag(lv_obj_get_child(s_mic_icon, i), LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_add_event_cb(s_mic_icon, on_touch_mic, LV_EVENT_ALL, NULL);
    }

    /* Without touch the aux button opens the menu rather than sleeping. A board
     * that leaves aux_hint out has no button to put an icon beside. */
    if (a->align == LV_ALIGN_DEFAULT) {
        return;
    }
    s_aux_icon = make_label(face, s_small ? &lv_font_montserrat_14 : &lv_font_montserrat_28, COLOR_DIM);
    lv_label_set_text(s_aux_icon, muse_board->touch ? LV_SYMBOL_POWER : LV_SYMBOL_LIST);
    lv_obj_align(s_aux_icon, a->align, a->x, a->y);
}

static void on_canvas_clicked(lv_event_t *e)
{
    (void)e;
    if (!s_volume_swipe.claimed) {
        muse_state_make_happy();
#if CONFIG_MUSE_ROTATE175
        speaker_reveal();   /* v43: tap Muse, the speaker button appears */
#endif
#if CONFIG_MUSE_AVATAR_SYNC
        s_avatar_reaction_start=(float)esp_timer_get_time()/1e6f;
#endif
    }
}

static const lv_font_t *font_pick(const lv_font_t *full, const lv_font_t *compact)
{
    return s_small ? compact : full;
}

#if CONFIG_MUSE_CJK_FONT_NOTO
LV_FONT_DECLARE(muse_font_cjk_noto_16)
#define CJK_FONT muse_font_cjk_noto_16
#elif CONFIG_MUSE_CJK_FONT
LV_FONT_DECLARE(muse_font_cjk_16)
#define CJK_FONT muse_font_cjk_16
#endif
#if CONFIG_MUSE_LATIN_FONT
LV_FONT_DECLARE(muse_font_latin_16)
#endif
#if CONFIG_MUSE_EMOJI
LV_FONT_DECLARE(muse_font_emoji_16)
#endif

#if CONFIG_MUSE_LATIN_FONT
/* Unifont's 8x16 for a caption with accented letters; with CONFIG_MUSE_EMOJI,
 * a copy that falls back to the emoji. */
static const lv_font_t *latin_caption_font(void)
{
#if CONFIG_MUSE_EMOJI
    static lv_font_t font;
    if (!font.get_glyph_dsc) {
        font = muse_font_latin_16;
        font.fallback = &muse_font_emoji_16;
    }
    return &font;
#else
    return &muse_font_latin_16;
#endif
}
#endif

/* unscii-16 for captions and replies; with CONFIG_MUSE_CJK_FONT, a copy that
 * falls back to Unifont's 16x16 CJK, the same cell, for what unscii lacks.
 * With CONFIG_MUSE_EMOJI, the last fallback is the emoji, 16 px images two
 * cells wide. */
static const lv_font_t *caption_font(void)
{
#if CONFIG_MUSE_CJK_FONT || CONFIG_MUSE_EMOJI
    static lv_font_t font;
    if (!font.get_glyph_dsc) {
        font = lv_font_unscii_16;
#if CONFIG_MUSE_EMOJI
        font.fallback = &muse_font_emoji_16;
#endif
#if CONFIG_MUSE_CJK_FONT
        font.fallback = &CJK_FONT;
#if CONFIG_MUSE_LATIN_FONT || CONFIG_MUSE_EMOJI
        static lv_font_t cjk;   /* and a copy of that for accented letters and emoji among CJK */
        cjk = CJK_FONT;
#if CONFIG_MUSE_LATIN_FONT
        cjk.fallback = latin_caption_font();
#else
        cjk.fallback = &muse_font_emoji_16;
#endif
        font.fallback = &cjk;
#endif
#endif
    }
    return &font;
#else
    return &lv_font_unscii_16;
#endif
}

/* The small screen's caption band: two lines of unscii-8, as replies are paged
 * there, 2 px apart with 2 px above and below. */
static int caption_band_h(void)
{
    return 2 * lv_font_get_line_height(&lv_font_unscii_8) + 2 + 2 * 2;
}

/* Where the small screen's band sits: full width along the bottom, above the
 * navigation dots on touch screens. The SpotPear's band sits higher, under
 * its avatar, and narrower, so every corner stays inside its 240 px circle. */
#if CONFIG_MUSE_BOARD_SPOTPEAR_ESP32_AI_128
#define SMALL_BAND_W 160
#define SMALL_BAND_Y (-34)
#else
#define SMALL_BAND_W s_w
#define SMALL_BAND_Y ((s_tall || s_tv) ? -30 : -3)
#endif

#if CONFIG_MUSE_CJK_FONT || CONFIG_MUSE_LATIN_FONT || CONFIG_MUSE_LATEST_REPLY
/* A caption's font off a small screen's band: caption_font(), or with
 * CONFIG_MUSE_LATIN_FONT, Unifont's 8x16 for the whole of a caption with
 * accented letters and no CJK. */
static const lv_font_t *caption_font_for(const char *text)
{
#if CONFIG_MUSE_LATIN_FONT
#if CONFIG_MUSE_CJK_FONT
    if (muse_text_has_cjk(text)) {
        return caption_font();   /* its CJK falls back to the accented letters */
    }
#endif
    if (muse_text_has_latin(text)) {
        return latin_caption_font();
    }
#endif
    (void)text;
    return caption_font();
}
#endif

#if CONFIG_MUSE_CJK_FONT || CONFIG_MUSE_LATIN_FONT
#if CONFIG_MUSE_CJK_FONT
#define CJK_BAND_PAD 6          /* px each side of a CJK caption on a small screen */
#define CJK_LINE_SPACE 4
static int s_cjk_lines;         /* lines of CJK the small screen's caption band holds */
#endif

/* The small screen's band: two lines of unscii-8, or s_cjk_lines of the 16 px
 * caption font with room between them for CJK, or for accented letters one
 * line of Unifont's 8x16 in the same band as unscii-8's two. */
static void set_caption_font(const char *caption)
{
#if CONFIG_MUSE_SMALL_FULL_REPLY
    if (s_full_reply) {
        return;   /* the reply keeps the screen: set_full_font() once its text is in */
    }
#endif
#if CONFIG_MUSE_CJK_FONT
    if (muse_text_has_cjk(caption)) {
        int lines = s_cjk_lines;
        int line_h = lv_font_get_line_height(caption_font());
        int space = lines > 1 ? CJK_LINE_SPACE : 2;
        lv_obj_set_style_text_font(s_caption_lbl, caption_font(), 0);
        lv_obj_set_style_text_line_space(s_caption_lbl, space, 0);
        lv_obj_set_style_pad_hor(s_caption_lbl, CJK_BAND_PAD, 0);
        lv_obj_set_height(s_caption_lbl, lines * line_h + (lines - 1) * space + 6);
        lv_label_set_long_mode(s_caption_lbl, LV_LABEL_LONG_MODE_DOTS);
        return;
    }
#endif
    const lv_font_t *font = &lv_font_unscii_8;
#if CONFIG_MUSE_LATIN_FONT
    if (muse_text_has_latin(caption)) {
        font = &muse_font_latin_16;
    }
#endif
    lv_obj_set_style_text_font(s_caption_lbl, font, 0);
    lv_obj_set_style_text_line_space(s_caption_lbl, 2, 0);
    lv_obj_set_style_pad_hor(s_caption_lbl, 0, 0);
    lv_obj_set_height(s_caption_lbl, caption_band_h());
    /* Replies are paged to fit; the firmware's own captions are whole, so an
     * accented one longer than the line rolls by rather than ending in dots. */
    lv_label_set_long_mode(s_caption_lbl, font == &lv_font_unscii_8 ? LV_LABEL_LONG_MODE_DOTS
                                                                    : LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
}
#endif

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    muse_theme_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, "");
    return l;
}

static void show_speaker(bool on)
{
    /* Off is the one that stands out, like a lit flashlight button. */
    /* Muted: #8E2426, darker than the mic ring's red. */
    muse_theme_set_style_bg_color(s_speaker, lv_color_hex(on ? COLOR_METER_OFF : 0x8e2426), 0);
    muse_theme_set_style_text_color(s_speaker_icon, lv_color_hex(on ? COLOR_DIM : 0xffffff), 0);
    lv_label_set_text(s_speaker_icon, on ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
    s_shown_speaker = on;
}

static void set_speaker_size(void *obj, int32_t px)
{
    lv_obj_set_size(obj, px, px);
}

/* Swells over the long press, so the toggle lands as it reaches full size. */
static void speaker_grow(bool grow)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_speaker);
    lv_anim_set_exec_cb(&a, set_speaker_size);
    lv_anim_set_values(&a, lv_obj_get_width(s_speaker), SPEAKER_PX + (grow ? SPEAKER_GROW_PX : 0));
    lv_anim_set_duration(&a, grow ? SPEAKER_HOLD_MS : 150);
    lv_anim_start(&a);
}

/* Touch and hold to toggle, like the lock screen's flashlight; a tap only says so. */
static void on_speaker_event(lv_event_t *e)
{
    bool on = muse_settings_speaker_on();
    bool idle = muse_state_mode(NULL) == MUSE_MODE_IDLE;   /* don't cover a reply's captions */
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
#if CONFIG_MUSE_ROTATE175
        speaker_reveal();
#endif
        speaker_grow(true);
        break;
    case LV_EVENT_LONG_PRESSED:
        muse_settings_set_speaker_on(!on);
        show_speaker(!on);
        if (idle) {
            muse_state_set_hint(on ? "Speaker off" : "Speaker on");
        }
        break;
    case LV_EVENT_SHORT_CLICKED:
        if (idle) {
            muse_state_set_hint(on ? "Hold to mute" : "Hold to unmute");
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        speaker_grow(false);
        break;
    default:
        break;
    }
}

/* Upper left by the status icons, where a thumb finds it without covering the reply. */
static void build_speaker(lv_obj_t *face, int x, int y)
{
    s_speaker = lv_obj_create(face);
    lv_obj_remove_style_all(s_speaker);
    lv_obj_set_size(s_speaker, SPEAKER_PX, SPEAKER_PX);
    lv_obj_set_style_radius(s_speaker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_speaker, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_speaker, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(s_speaker, 12);   /* a fingertip is bigger than the circle */
    static const lv_event_code_t EVENTS[] = { LV_EVENT_PRESSED, LV_EVENT_LONG_PRESSED, LV_EVENT_SHORT_CLICKED,
                                              LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST };
    for (size_t i = 0; i < sizeof(EVENTS) / sizeof(EVENTS[0]); i++) {
        lv_obj_add_event_cb(s_speaker, on_speaker_event, EVENTS[i], NULL);
    }
    s_speaker_icon = make_label(s_speaker, &lv_font_montserrat_28, COLOR_DIM);
    lv_obj_center(s_speaker_icon);
#if CONFIG_MUSE_ROTATE175
    x = SPEAKER_HOME_X;   /* left vertex of the fixed triangle */
    y = SPEAKER_HOME_Y;
#endif
    lv_obj_align(s_speaker, LV_ALIGN_CENTER, x, y);
#if CONFIG_MUSE_ROTATE175
    s_speaker_base[0] = x;
    s_speaker_base[1] = y;
    s_speaker_base_set = true;
    lv_obj_add_flag(s_speaker, LV_OBJ_FLAG_HIDDEN);   /* until Muse is tapped */
#endif
    show_speaker(muse_settings_speaker_on());
}

static void set_canvas_px(int px)
{
    if ((int)s_muse_src.header.w == px) {
        return;
    }
    s_muse_src.header.w = px;
    s_muse_src.header.h = px;
    s_muse_src.header.stride = px * sizeof(uint16_t);
    muse_pixel_set_size(px);
    lv_image_set_src(s_canvas, &s_muse_src);   /* picks up the new size */
}

static void move_muse_t(void *obj, int32_t t)
{
    (void)obj;
    set_canvas_px(s_from_px + (s_to_px - s_from_px) * t / 256);
    s_muse_y = s_from_y + (s_to_y - s_from_y) * t / 256;
    lv_obj_align(s_canvas, LV_ALIGN_CENTER, 0, s_muse_y);
}

/* Eases Muse to `px` centred at `y`, from wherever it is now. */
static void move_muse(int px, int y)
{
    s_from_px = s_muse_src.header.w;
    s_from_y = s_muse_y;
    s_to_px = px;
    s_to_y = y;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_canvas);
    lv_anim_set_exec_cb(&a, move_muse_t);
    lv_anim_set_values(&a, 0, 256);
    lv_anim_set_duration(&a, ANSWER_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static int reply_glyph_px(uint32_t letter, uint32_t next)
{
    int layout = s_page_for >= 0 ? s_page_for : ANSWER_HEARD;
    return lv_font_get_glyph_width(s_answers[layout].font, letter, next) * s_answers[layout].scale;
}

/* Live captions are a rolling tail, not paged voice-note replies. Keep the
 * latest whole words visible when the larger reading font fills its box. */
static const char *live_caption_tail(const char *text, const answer_layout_t *layout, const lv_font_t *font)
{
    lv_point_t size;
    for (;;) {
        lv_text_get_size(&size, text, font, 0, CAPTION_LINE_SPACE,
                         layout->w / layout->scale, LV_TEXT_FLAG_NONE);
        if (size.y * layout->scale <= layout->h || !*text) return text;
        const char *next = text;
        while (*next && *next != ' ' && *next != '\n') next++;
        if (!*next) {   /* a long word: discard one complete UTF-8 character */
            next = text + 1;
            while ((*next & 0xc0) == 0x80) next++;
        }
        while (*next == ' ' || *next == '\n') next++;
        text = next;
    }
}


#if CONFIG_MUSE_PLUSH175
/* 1.0.12 (ning): the caption capsule hugs its text -- short text a
 * small capsule, long text a bigger one (two lines), never the old
 * fixed box; the text sits vertically centred in the dark capsule
 * (it used to hug the top edge of a three-line box). Same helper
 * for the call reply and the long-press BOOT caption, so both
 * places match. Sized only when the text changes, and only
 * relaid out when the size actually changes, so a call's frame
 * rate pays nothing for it. Empty text hides the capsule whole:
 * normally nothing sits over the character. */
static void plush_capsule_fit(lv_obj_t *lbl, const char *text, int max_w,
                              int centre_y)
{
    if (!text || !text[0]) {
        lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const lv_font_t *font = lv_obj_get_style_text_font(lbl, 0);
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, CAPTION_LINE_SPACE,
                     max_w, LV_TEXT_FLAG_NONE);
    int w = (size.x < max_w ? size.x : max_w) + 36 + 2;
    int h = size.y + 14;
    if (lv_obj_get_width(lbl) != w || lv_obj_get_height(lbl) != h) {
        lv_obj_set_size(lbl, w, h);
        lv_obj_set_style_transform_pivot_x(lbl, w / 2, 0);
        lv_obj_set_style_transform_pivot_y(lbl, h / 2, 0);
    }
    lv_obj_align(lbl, LV_ALIGN_CENTER, 0, centre_y);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
}
#endif

/* Switches to answer layout `which`, or back to the usual one for -1. */
static void set_answer(int which)
{
    const answer_layout_t *was = s_answer >= 0 ? &s_answers[s_answer] : NULL;
    const answer_layout_t *l = which >= 0 ? &s_answers[which] : NULL;
    s_answer = which;
    const size_t n = sizeof(s_answers[0].hides) / sizeof(s_answers[0].hides[0]);
    for (size_t i = 0; was && i < n; i++) {
        if (was->hides[i]) {
            lv_obj_remove_flag(was->hides[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (size_t i = 0; l && i < n; i++) {
        if (l->hides[i]) {
            lv_obj_add_flag(l->hides[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (!muse_board->round && s_ring) {
        lv_obj_set_flag(s_ring, LV_OBJ_FLAG_HIDDEN, l != NULL);   /* the reply runs past a rectangle's ring */
    }
    if (s_home) {
        muse_home_set_hidden(l != NULL);
    }
#if CONFIG_MUSE_PLUSH175
    s_face_bg_reply = false;   /* 1.0.2: plush stays behind the reply text too */
#else
    s_face_bg_reply = l != NULL;   /* a reply's text reads on black, not over the picture */
#endif
    face_bg_visibility();
    if (l) {
        lv_obj_set_style_transform_scale_x(s_reply_lbl, l->scale * 256, 0);
        lv_obj_set_style_transform_scale_y(s_reply_lbl, l->scale * 256, 0);
#if CONFIG_MUSE_PLUSH175
        lv_obj_set_size(s_reply_lbl, l->w / l->scale + 36, l->h / l->scale + 14);
        lv_obj_set_style_transform_pivot_x(s_reply_lbl, (l->w / l->scale + 36) / 2, 0);
        lv_obj_set_style_transform_pivot_y(s_reply_lbl, (l->h / l->scale + 14) / 2, 0);
#else
        lv_obj_set_size(s_reply_lbl, l->w / l->scale, l->h / l->scale);
        lv_obj_set_style_transform_pivot_x(s_reply_lbl, l->w / l->scale / 2, 0);
        lv_obj_set_style_transform_pivot_y(s_reply_lbl, l->h / l->scale / 2, 0);
#endif
        lv_obj_align(s_reply_lbl, LV_ALIGN_CENTER, 0, l->top + l->h / 2);
        lv_obj_set_style_text_align(s_reply_lbl, l->align, 0);
    }
    move_muse(l ? l->px : s_canvas_px, l ? l->y : s_big_y);
}

/* Whether a reply `w` px wide fits across the screen `y` px from the centre. */
static bool fits_across(int w, int y, int ring_in)
{
    if (!muse_board->round) {
        return w <= s_w - 16;
    }
    int r = ring_in - 6;
    return w * w / 4 + y * y <= r * r;
}

/* How far down a reply `w` px wide can reach: inside the ring, above the page dots. */
static int reply_bottom(int w, int ring_in)
{
    int bottom = s_h / 2 - 28;
    if (muse_board->round) {
        int r = ring_in - 6;
        int chord = w / 2 < r ? (int)sqrtf((float)(r * r - w * w / 4)) : 0;
        bottom = chord < bottom ? chord : bottom;
    }
    return bottom;
}

static void set_reply_box(answer_layout_t *l, int cols, int lines, int top, int cw, int pitch)
{
    l->cols = cols;
    l->lines = lines;
    l->w = cols * cw;
    l->h = lines * pitch - CAPTION_LINE_SPACE * l->scale;
    l->top = top;
}

/* The hint icons a layout's reply would cover go while it's up. */
static void add_hides(answer_layout_t *l, int n)
{
    lv_area_t box = {
        .x1 = s_w / 2 - l->w / 2, .y1 = s_h / 2 + l->top,
        .x2 = s_w / 2 + l->w / 2 - 1, .y2 = s_h / 2 + l->top + l->h - 1,
    };
    lv_obj_t *const hints[] = { s_mic_icon, s_aux_icon };
    for (size_t i = 0; i < 2; i++) {
        if (!hints[i]) {
            continue;   /* no aux icon on this board */
        }
        lv_area_t a;
        lv_obj_get_coords(hints[i], &a);
        if (a.x1 <= box.x2 && a.x2 >= box.x1 && a.y1 <= box.y2 && a.y2 >= box.y1) {
            l->hides[n++] = hints[i];
        }
    }
}

/* Montserrat `base` for a reply page, falling back to what draws the letters
 * it lacks: the screen language's, or the caption's CJK, accented ones or emoji.
 * `copy` holds the font when it needs one of its own. */
static const lv_font_t *reply_font(const lv_font_t *base, lv_font_t *copy)
{
    const lv_font_t *font = muse_lang_montserrat(base);
    if (font != base) {
        return font;
    }
#if CONFIG_MUSE_CJK_FONT
    *copy = *base;
    copy->fallback = caption_font();
    return copy;
#elif CONFIG_MUSE_LATIN_FONT
    *copy = *base;
    copy->fallback = latin_caption_font();
    return copy;
#elif CONFIG_MUSE_EMOJI
    *copy = *base;
    copy->fallback = &muse_font_emoji_16;
    return copy;
#else
    (void)copy;
    return base;
#endif
}

/*
 * The read layout for Text size `size`: the biggest page of reply text that
 * fits inside the ring under Muse and the speaker button. Extra large is
 * unscii-16, doubled on screens 400 px and wider, as replies were before the
 * setting; the others are Montserrat 14, 16, 20 and 28.
 */
static void layout_read(int size)
{
    static lv_font_t copies[4];
    static const lv_font_t *const SIZES[] = {
        [MUSE_TEXT_XSMALL] = &lv_font_montserrat_14,
        [MUSE_TEXT_SMALL] = &lv_font_montserrat_16,
        [MUSE_TEXT_MEDIUM] = &lv_font_montserrat_20,
        [MUSE_TEXT_LARGE] = &lv_font_montserrat_28,
    };
    answer_layout_t *l = &s_answers[ANSWER_READ];
    s_read_size = size;
    l->own_font = size < MUSE_TEXT_XLARGE;
    if (l->own_font) {
        l->font = reply_font(SIZES[size], &copies[size]);
        l->scale = 1;
    } else {
        l->font = caption_font();
        /* Rim hints fix a narrow reading column; doubled letters wouldn't fit it. */
        l->scale = s_w >= 400 && !muse_board->rim_controls ? 2 : 1;
    }
    int ring_in = s_ring_in, top = s_read_top;
    int cw = lv_font_get_glyph_width(l->font, 'M', ' ') * l->scale;
    int pitch = (lv_font_get_line_height(l->font) + CAPTION_LINE_SPACE) * l->scale;
    set_reply_box(l, 4, 1, top, cw, pitch);
    /* The widest page isn't the biggest: a round screen narrows towards the bottom. */
    /* Keep read replies in a central column clear of dedicated rim hints:
     * 13 of unscii-16's cells wide, at every size. */
    int max_cols = muse_board->rim_controls ? 13 * 16 / cw : 24;
#if CONFIG_MUSE_BOARD_WXM_WG1200
    max_cols = s_w / cw;   /* columns of its widest letter: the page fills the screen's width */
#endif
    for (int c = 4; c <= max_cols && fits_across(c * cw, top, ring_in); c++) {
        int n = (reply_bottom(c * cw, ring_in) - top + CAPTION_LINE_SPACE) / pitch;
        /* A third of the caption spare for characters wider than a byte. */
        while ((c + 1) * n > MUSE_CAPTION_MAX * 2 / 3) {
            n--;
        }
        if (c * n > l->cols * l->lines) {
            set_reply_box(l, c, n, top, cw, pitch);
        }
    }
    /* Centre the reading area between the avatar and the round bezel. */
    int available = reply_bottom(l->w, ring_in) - top;
    l->top = top + (available - l->h) / 2;
    ESP_LOGI(TAG, "read pages at text size %d: %d x %d", size, l->cols, l->lines);
}

/* 1.36 (ning): the heard reply (the subtitle under the character) follows
 * Text size too. It used to be fixed to caption_font() (20 px), so on the
 * 1.75 the Text size slider -- Extra large especially -- had no visible
 * effect on the reply being read aloud. Montserrat 14 / 16 / 20 / 24 / 28
 * with the CJK fallback, three lines as before. */
static const lv_font_t *heard_font(int size)
{
    static lv_font_t copies[MUSE_TEXT_SIZES];
    static const lv_font_t *const SIZES[MUSE_TEXT_SIZES] = {
        [MUSE_TEXT_XSMALL] = &lv_font_montserrat_14,
        [MUSE_TEXT_SMALL] = &lv_font_montserrat_16,
        [MUSE_TEXT_MEDIUM] = &lv_font_montserrat_20,
        [MUSE_TEXT_LARGE] = &lv_font_montserrat_24,
        [MUSE_TEXT_XLARGE] = &lv_font_montserrat_28,
    };
    if (size < 0 || size >= MUSE_TEXT_SIZES) {
        size = MUSE_TEXT_MEDIUM;
    }
    return reply_font(SIZES[size], &copies[size]);
}

static void layout_heard(int size, int ring_in)
{
    answer_layout_t *l = &s_answers[ANSWER_HEARD];
    const lv_font_t *font = heard_font(size);
    int cw = lv_font_get_glyph_width(font, 'M', ' ');
    int pitch = lv_font_get_line_height(font) + CAPTION_LINE_SPACE;
    int cell = s_canvas_px / MUSE_PX_W - 1;
    cell = cell > MINI_CELL_PX ? cell : MINI_CELL_PX;
    l->font = font;
    l->scale = 1;
    l->own_font = true;
    l->px = MUSE_PX_W * cell;
    l->y = s_big_y;
    l->align = LV_TEXT_ALIGN_CENTER;
    int h = 3 * pitch - CAPTION_LINE_SPACE;
    int art_bottom = l->y + l->px / 2 - ART_BLANK_ROWS * cell;
    set_reply_box(l, CAPTION_W / cw, 3, reply_bottom(CAPTION_W, ring_in) - h, cw, pitch);
    for (int c = 24; c > l->cols; c--) {   /* wider if it still clears Muse */
        int top = reply_bottom(c * cw, ring_in) - h;
        if (top >= art_bottom + 6 && fits_across(c * cw, top, ring_in)) {
            set_reply_box(l, c, 3, top, cw, pitch);
            break;
        }
    }
    if (l->top < art_bottom + 6) {
        l->y -= art_bottom + 6 - l->top;   /* no room under Muse: it moves up */
    }
#if CONFIG_MUSE_PLUSH175
    /* 1.0.10 (ning): subtitles below the chest -- the heard reply's
     * top sits at y351 (character ink starts y216, face/chest above
     * it), whatever width the layout picked; the dark backdrop's
     * lower corners simply run past the circle's chord. */
    s_answers[ANSWER_HEARD].top = 118;
#endif
    ESP_LOGI(TAG, "heard pages at text size %d: %d x %d", size, l->cols, l->lines);
}

/*
 * The answer layouts, both with Muse centred. Heard: Muse a size smaller,
 * where it was if there's room, over three lines at the bottom. Read: Muse
 * small under the status line, and under it and the speaker button the
 * biggest page of reply text that fits inside the ring.
 */
static void build_answer(lv_obj_t *face, int ring_in)
{
    int spk_r = (SPEAKER_PX + SPEAKER_GROW_PX) / 2;
    int spk_x = -s_w / 2 + 8 + spk_r, spk_y = -s_h / 2 + 8 + spk_r;
    if (muse_board->round) {
        spk_y = -ring_in * 5 / 8;
        int d = ring_in - spk_r - 4;   /* just inside the ring, even when swollen */
        spk_x = -(int)sqrtf((float)(d * d - spk_y * spk_y));
    }
    const lv_font_t *font = caption_font();
    layout_heard(muse_settings_text_size(), ring_in);
    s_ring_in = ring_in;
    answer_layout_t *l = &s_answers[ANSWER_READ];
    int status_bottom = (muse_board->rim_controls ? 40 : 26 + s_dy) + 22 - s_h / 2; /* v29: icon row lower */
    l->px = MUSE_PX_W * MINI_CELL_PX;
    l->y = status_bottom + 2 + l->px / 2;   /* its sparkles clear of the status line */
    l->align = LV_TEXT_ALIGN_CENTER;
    int art_bottom = l->y + l->px / 2 - ART_BLANK_ROWS * MINI_CELL_PX;
    s_read_top = (art_bottom > spk_y + spk_r ? art_bottom : spk_y + spk_r) + 8;
    layout_read(muse_settings_text_size());
    ESP_LOGI(TAG, "reply pages: %d x %d heard", s_answers[ANSWER_HEARD].cols, s_answers[ANSWER_HEARD].lines);

    s_reply_lbl = make_label(face, font, COLOR_CAPTION);
#if CONFIG_MUSE_PLUSH175
    /* 1.0.10 (ning): white captions over the white character were
     * unreadable -- a translucent dark rounded backdrop behind the
     * text (the label box grows by the padding in set_answer, so
     * pre-wrapped pages keep their width). */
    muse_theme_set_style_bg_color(s_reply_lbl, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_reply_lbl, LV_OPA_60, 0);
    lv_obj_set_style_radius(s_reply_lbl, LV_RADIUS_CIRCLE, 0);   /* 1.0.11 capsule ends */
    lv_obj_set_style_pad_hor(s_reply_lbl, 18, 0);
    lv_obj_set_style_pad_ver(s_reply_lbl, 7, 0);
#endif
    lv_obj_set_style_text_line_space(s_reply_lbl, CAPTION_LINE_SPACE, 0);
    /* Pages come wrapped to fit; the transcript while thinking doesn't. */
    lv_label_set_long_mode(s_reply_lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(s_reply_lbl, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_MUSE_BOARD_SENSECAP_WATCHER
    s_review_position = make_label(face, &lv_font_unscii_8, COLOR_DIM);
    lv_obj_align(s_review_position, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_add_flag(s_review_position, LV_OBJ_FLAG_HIDDEN);
#endif

#if !CONFIG_MUSE_PLUSH175
    if (muse_board->touch && !muse_board->rim_controls && !s_home) {
        build_speaker(face, spk_x, spk_y);
    }
#endif

    /* Out of the way while a page is up: the mode name, where Muse was. On
     * the home those stay hidden; set_answer() hides its chrome instead. */
    lv_obj_update_layout(face);
    if (!s_home) {
        s_answers[ANSWER_READ].hides[0] = s_state_lbl;
#if CONFIG_MUSE_PLUSH175
        /* The name stays hidden for good under the clock: not in
         * hides[], or leaving a reply page would unhide it. */
#else
        s_answers[ANSWER_READ].hides[1] = s_name_lbl;   /* the reply takes the top too */
#endif
#if CONFIG_MUSE_PLUSH175
        s_answers[ANSWER_READ].hides[2] = s_plush_time_lbl;
        s_answers[ANSWER_READ].hides[3] = s_plush_date_lbl;
#endif
    }
#if !CONFIG_MUSE_PLUSH175
    add_hides(&s_answers[ANSWER_READ], 2);
#endif
    add_hides(&s_answers[ANSWER_HEARD], 0);
}

/*
 * A full circle's arc masks every pixel of every row it's asked to draw, hole
 * and corners included, which costs a full-screen redraw (a swipe) several ms.
 * So the ring is drawn a slab of rows at a time, each only as wide as the ring
 * is there: where a slab crosses the hole, a left piece and a right one.
 */
#define RING_SLAB_ROWS 52

static void on_ring_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const lv_area_t clip = layer->_clip_area;
    lv_area_t c;
    lv_obj_get_coords(s_ring, &c);
    int32_t cx = (c.x1 + c.x2) / 2;
    int32_t cy = (c.y1 + c.y2) / 2;
    int32_t out = lv_area_get_width(&c) / 2 + 1;                                     /* with antialiasing */
    int32_t hole = out - 1 - lv_obj_get_style_arc_width(s_ring, LV_PART_MAIN) - 2;   /* without */
    lv_event_stop_processing(e);
    for (int32_t y = LV_MAX(clip.y1, cy - out); y <= LV_MIN(clip.y2, cy + out); y += RING_SLAB_ROWS) {
        int32_t y2 = LV_MIN(y + RING_SLAB_ROWS - 1, clip.y2);
        int32_t near = y <= cy && cy <= y2 ? 0 : LV_MIN(LV_ABS(y - cy), LV_ABS(y2 - cy));
        int32_t far = LV_MAX(LV_ABS(y - cy), LV_ABS(y2 - cy));
        int32_t ow = muse_ring_outer_width(out, near);
        int32_t iw = muse_ring_inner_width(hole, far);
        lv_area_t pieces[2] = {
            { cx - ow, y, iw ? cx - iw : cx + ow, y2 },
            { cx + iw, y, cx + ow, y2 },
        };
        for (int i = 0; i < (iw ? 2 : 1); i++) {
            if (lv_area_intersect(&layer->_clip_area, &clip, &pieces[i])) {
                lv_obj_event_base(NULL, e);   /* the arc's own drawing */
            }
        }
    }
    layer->_clip_area = clip;
}

/* The long layout's caption font, for the pager (muse_chat_set_caption_px):
 * LVGL measures a label's lines the same way, and its built-in fonts are
 * read-only, so this is safe off the LVGL task. */
static int long_glyph_px(uint32_t letter, uint32_t next)
{
    return lv_font_get_glyph_width(&lv_font_montserrat_16, letter, next);
}

#if CONFIG_MUSE_CJK_FONT || CONFIG_MUSE_LATIN_FONT
/* The long layout's font for a caption: Montserrat, or as caption_font_for()
 * picks for one with CJK or accented letters, which are paged by characters. */
static const lv_font_t *long_caption_font(const char *text)
{
#if CONFIG_MUSE_CJK_FONT
    if (muse_text_has_cjk(text)) {
        return caption_font();
    }
#endif
#if CONFIG_MUSE_LATIN_FONT
    if (muse_text_has_latin(text)) {
        return &muse_font_latin_16;
    }
#endif
    return &lv_font_montserrat_16;
}
#endif

#if CONFIG_MUSE_SMALL_FULL_REPLY
/* The full-screen reply's font for the page the caption has now: the Text size
 * setting's, or as on the band, the caption font for a page with CJK and
 * Unifont's 8x16 for one with accented letters, the fonts that draw them. */
static void set_full_font(void)
{
#if CONFIG_MUSE_CJK_FONT || CONFIG_MUSE_LATIN_FONT
    const char *text = lv_label_get_text(s_caption_lbl);
#endif
#if CONFIG_MUSE_CJK_FONT
    if (muse_text_has_cjk(text)) {
        lv_obj_set_style_text_font(s_caption_lbl, caption_font(), 0);
        lv_obj_set_style_text_line_space(s_caption_lbl, CJK_LINE_SPACE, 0);
        return;
    }
#endif
    const lv_font_t *font = s_full_font;
#if CONFIG_MUSE_LATIN_FONT
    if (muse_text_has_latin(text)) {
        font = &muse_font_latin_16;
    }
#endif
    lv_obj_set_style_text_font(s_caption_lbl, font, 0);
    lv_obj_set_style_text_line_space(s_caption_lbl, CAPTION_LINE_SPACE, 0);
}

/* The full-screen reply's font, for the pager (muse_chat_set_caption_px), as
 * long_glyph_px() is for the long layout. */
static int full_glyph_px(uint32_t letter, uint32_t next)
{
    return lv_font_get_glyph_width(s_full_font, letter, next);
}

/* Lines of `font` with `space` between them in the full-screen caption. */
static int full_rows(const lv_font_t *font, int space)
{
    return (s_full_reply_h - 4 + space) / (lv_font_get_line_height(font) + space);
}

/* Picks the reply font for the Text size setting and pages replies to fit it:
 * unscii-8's fixed cell (the band's font), or Montserrat 14, 16, 20 or 28. The pager
 * wraps each line to the label's width in pixels as the label measures it
 * (set up in build_screen): a line never wraps again on screen, and every page
 * fits at any size, capitals included. */
static void apply_text_size(void)
{
    static const lv_font_t *const SIZES[] = {
        [MUSE_TEXT_XSMALL] = &lv_font_unscii_8,
        [MUSE_TEXT_SMALL] = &lv_font_montserrat_14,
        [MUSE_TEXT_MEDIUM] = &lv_font_montserrat_16,
        [MUSE_TEXT_LARGE] = &lv_font_montserrat_20,
        [MUSE_TEXT_XLARGE] = &lv_font_montserrat_28,
    };
    int size = muse_settings_text_size();
    if (size == s_full_size) {
        return;
    }
    s_full_size = size;
    s_full_font = SIZES[size];
    int lines = full_rows(s_full_font, CAPTION_LINE_SPACE);
    if (lines < 1) {
        lines = 1;   /* the columns below divide by it */
    }
    int cols;
    if (s_full_font == &lv_font_unscii_8) {
        cols = (s_w - 6) / 8;
        /* A third of the caption spare for characters wider than a byte. */
        while (lines > 1 && (cols + 1) * lines > MUSE_CAPTION_MAX * 2 / 3) {
            lines--;
        }
    } else {
        /* The same spare: this caps a line of narrow letters. */
        cols = MUSE_CAPTION_MAX * 2 / 3 / lines - 1;
    }
    muse_state_set_page(cols, lines);
    /* A reply with CJK or accented letters takes their font's columns, three
     * bytes of the caption a character at most, but its pages without any
     * show in the Text size font, so no more of its rows than that has. */
#if CONFIG_MUSE_CJK_FONT
    int cjk_cols = (s_w - 6) / lv_font_get_glyph_width(caption_font(), 'M', ' ');
    int cjk_lines = full_rows(caption_font(), CJK_LINE_SPACE);
    cjk_lines = cjk_lines < lines ? cjk_lines : lines;
    while (cjk_lines > 1 && (3 * cjk_cols + 1) * cjk_lines > MUSE_CAPTION_MAX - 1) {
        cjk_lines--;
    }
    muse_state_set_cjk_page(cjk_cols, cjk_lines);
#endif
#if CONFIG_MUSE_LATIN_FONT
    int latin_cols = (s_w - 6) / lv_font_get_glyph_width(&muse_font_latin_16, 'M', ' ');
    int latin_lines = full_rows(&muse_font_latin_16, CAPTION_LINE_SPACE);
    latin_lines = latin_lines < lines ? latin_lines : lines;
    while (latin_lines > 1 && (3 * latin_cols + 1) * latin_lines > MUSE_CAPTION_MAX - 1) {
        latin_lines--;
    }
    muse_state_set_latin_page(latin_cols, latin_lines);
#endif
    if (s_full_reply) {
        set_full_font();
    }
    ESP_LOGI(TAG, "full-screen reply pages: %d x %d", cols, lines);
}
#endif

/* Only the face background and avatar register this callback. Buttons, reply
 * paging, Settings, images and the wake cover keep their own touch handling. */
static bool volume_swipe_allowed(void)
{
#if CONFIG_MUSE_BAMBU175
    if (s_settings_open) return false;   /* Settings covers the face */
#endif
    if (!muse_board->audio_init || !s_face_active || !s_swipe_enabled ||
        s_touch_talk_down || muse_state_asleep() || muse_menu_is_open() ||
        s_image_dsc.data || !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN) ||
        !lv_obj_has_flag(s_cover, LV_OBJ_FLAG_HIDDEN) ||
        (s_tv && lv_obj_get_scroll_x(s_tv) != lv_obj_get_x(s_face))) return false;
#if CONFIG_MUSE_SMALL_FULL_REPLY
    if (s_full_reply) return false;
#endif
#if CONFIG_MUSE_VOICE_NOTE_TOGGLE
    if (s_note_listening) return false;
#endif
#if CONFIG_MUSE_VIDEO
    if (muse_video_is_open()) return false;
#endif
    return true;
}

static void volume_hint_opacity(void *obj, int32_t opacity)
{
    lv_obj_set_style_opa(obj, opacity, 0);
}

static void volume_hint_faded(lv_anim_t *animation)
{
    lv_obj_add_flag(animation->var, LV_OBJ_FLAG_HIDDEN);
}

static void show_volume_hint(int volume)
{
    /* A fresh drag immediately restores the indicator, even midway through
     * the previous drag's fade. Children inherit the panel's opacity. */
    lv_anim_delete(s_volume_hint, volume_hint_opacity);
    lv_obj_set_style_opa(s_volume_hint, LV_OPA_COVER, 0);
    lv_label_set_text_fmt(s_volume_percent, "%d%%", volume);
    lv_bar_set_value(s_volume_bar, volume, LV_ANIM_OFF);
    lv_obj_remove_flag(s_volume_hint, LV_OBJ_FLAG_HIDDEN);
}

static void finish_volume_swipe(void)
{
    if (s_volume_swiping) {
        /* Preview uses the codec only; persist once, rather than writing flash
         * on every touch sample. Reaching zero mutes separately below. */
        if (s_volume_swipe.value != muse_settings_volume()) {
            muse_settings_set_volume(s_volume_swipe.value);
        }
        lv_anim_t fade;
        lv_anim_init(&fade);
        lv_anim_set_var(&fade, s_volume_hint);
        lv_anim_set_exec_cb(&fade, volume_hint_opacity);
        lv_anim_set_values(&fade, LV_OPA_COVER, LV_OPA_TRANSP);
        lv_anim_set_delay(&fade, VOLUME_HINT_HOLD_MS);
        lv_anim_set_duration(&fade, VOLUME_HINT_FADE_MS);
        lv_anim_set_completed_cb(&fade, volume_hint_faded);
        lv_anim_start(&fade);
    }
    s_volume_swipe.tracking = false;
    s_volume_swiping = false;
    update_tileview_swipe();
}

/* A board's own volume control (a crown): the level waits here, plus one
 * (0: none), for the frame tick, so the caller never waits for LVGL. */
static atomic_int s_volume_hint_next;

void muse_ui_show_volume_hint(int volume)
{
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    atomic_store(&s_volume_hint_next, volume + 1);
}

/* LVGL's task, every frame: shows that level, then holds and fades as after a swipe. */
static void volume_hint_sync(void)
{
    int next = atomic_exchange(&s_volume_hint_next, 0);
    if (!next || !s_volume_hint) {
        return;
    }
    show_volume_hint(next - 1);
    lv_anim_t fade;
    lv_anim_init(&fade);
    lv_anim_set_var(&fade, s_volume_hint);
    lv_anim_set_exec_cb(&fade, volume_hint_opacity);
    lv_anim_set_values(&fade, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_delay(&fade, VOLUME_HINT_HOLD_MS);
    lv_anim_set_duration(&fade, VOLUME_HINT_FADE_MS);
    lv_anim_set_completed_cb(&fade, volume_hint_faded);
    lv_anim_start(&fade);
}

static void on_volume_swipe(lv_event_t *e)
{
    /* Do not treat bubbled events from a child control as background drags. */
    if (lv_event_get_target(e) != lv_event_get_current_target(e)) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t point;
    switch (code) {
    case LV_EVENT_PRESSED:
        s_volume_swipe = (muse_volume_swipe_t){0};
        if (volume_swipe_allowed()) {
            lv_indev_get_point(lv_indev_active(), &point);
            muse_volume_swipe_begin(&s_volume_swipe, point.x, point.y, s_h, muse_settings_volume());
        }
        break;
    case LV_EVENT_PRESSING:
#if CONFIG_MUSE_BAMBU175
        if (s_drag_claimed || s_setdrag_claimed) {   /* paging/settings locked: volume lets go */
            finish_volume_swipe();
            break;
        }
#endif
        if (!s_volume_swipe.tracking) break;
        s_volume_swipe_ms = lv_tick_get();   /* PRESSING keeps arriving while held */
        if (!volume_swipe_allowed()) {
            finish_volume_swipe();
            break;
        }
        lv_indev_get_point(lv_indev_active(), &point);
#if CONFIG_MUSE_BAMBU175
        /* v20: a downward pull from the top zone is Settings, not
         * volume-down; let settings_drag_tick claim it. */
        if (!s_settings_open && s_volume_swipe.y <= SETDRAG_OPEN_ZONE && point.y > s_volume_swipe.y) break;
#endif
        int old_value = s_volume_swipe.value;
        if (muse_volume_swipe_move(&s_volume_swipe, point.x, point.y)) {
            s_volume_swiping = true;
            update_tileview_swipe();
            if (old_value != s_volume_swipe.value) muse_audio_set_volume(s_volume_swipe.value);
            bool speaker_on = muse_settings_speaker_on();
            if ((s_volume_swipe.value == 0 && speaker_on) ||
                (s_volume_swipe.value > old_value && !speaker_on)) {
                speaker_on = s_volume_swipe.value > 0;
                muse_settings_set_speaker_on(speaker_on);
                if (s_speaker) show_speaker(speaker_on);
            }
            show_volume_hint(s_volume_swipe.value);
        } else if (!s_volume_swipe.tracking && s_volume_swiping) {
            /* Claimed, then turned horizontal: hand the touch to the page
             * swipe and clear the flag that was blocking it. */
            finish_volume_swipe();
        }
        break;
    case LV_EVENT_LONG_PRESSED:
        /* A stationary hold belongs to push-to-talk on some round boards. */
        if (!s_volume_swipe.claimed) s_volume_swipe.tracking = false;
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
    case LV_EVENT_CANCEL:
    case LV_EVENT_DEFOCUSED:
        finish_volume_swipe();
        break;
    default:
        break;
    }
}


#if CONFIG_MUSE_BAMBU175
/* ---- 1.30 tickle: rub the face or tap it four times, Muse laughs ----
 * Sampled on swipe_tick's 15 ms timer like the page/settings drags, so
 * it sees every touch whatever object LVGL gave it to. Arbitration:
 * the touch must start on the central face region -- below the top
 * settings zone (a pull-down there never arms), clear of the speaker
 * (left) and the key icons (right) -- while the face is idle and
 * uncovered, so Settings, the menu, the passcode, a push image and
 * push-to-talk (s_touch_talk_down) never count. A rub's legs still
 * claim the page drag / volume swipe on the way (they claim at
 * 10 / ~19 px, a leg is 22+): on the trigger those claims are
 * cancelled and what they moved is restored -- the page snaps back
 * to the face, the volume and speaker return to their touch-down
 * values and nothing is persisted -- so a tickle never turns a page
 * or changes the volume. A long run past the recognizer's travel
 * limits is a swipe and never triggers (muse_tickle.h). */
static bool __attribute__((noinline, optimize("Os")))
tickle_eligible(lv_point_t *point)
{
    return s_face_active && !s_settings_open && s_swipe_enabled &&
           !s_touch_talk_down && !muse_state_asleep() &&
           muse_state_mode(NULL) == MUSE_MODE_IDLE && !muse_voice_in_call() &&
           !muse_menu_is_open() && !muse_passcode_ui_covering() &&
           !muse_passcode_ui_locked_face() && !s_image_dsc.data &&
           !(s_cover && !lv_obj_has_flag(s_cover, LV_OBJ_FLAG_HIDDEN)) &&
           !(s_pair && !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN)) &&
           point->x > s_w * 18 / 100 && point->x < s_w * 82 / 100 &&
           point->y > s_h * 26 / 100 && point->y < s_h * 83 / 100;
}

static void __attribute__((noinline, optimize("Os"))) tickle_trigger(void)
{
    /* Cancel the page drag: back to the face, no snap to the printer. */
    if (s_drag_tracking || s_drag_claimed) {
        s_drag_tracking = false;
        s_drag_claimed = false;
        if (s_tv && s_face) {
            lv_anim_delete(s_tv, drag_scroll_to);
            if (lv_obj_get_scroll_x(s_tv) != lv_obj_get_x(s_face)) {
                lv_tileview_set_tile(s_tv, s_face, LV_ANIM_OFF);
                s_shown_page = -1;
            }
        }
    }
    /* Cancel the volume swipe: restore, never persist. */
    if (s_volume_swiping || s_volume_swipe.claimed) {
        muse_audio_set_volume(s_tickle_vol_origin);
        if (muse_settings_speaker_on() != s_tickle_speaker_origin) {
            muse_settings_set_speaker_on(s_tickle_speaker_origin);
            if (s_speaker) show_speaker(s_tickle_speaker_origin);
        }
        if (s_volume_hint) lv_obj_add_flag(s_volume_hint, LV_OBJ_FLAG_HIDDEN);
    }
    s_volume_swipe.tracking = false;
    s_volume_swipe.claimed = false;
    s_volume_swiping = false;
    update_tileview_swipe();
    int64_t now_us = esp_timer_get_time();
    if (!s_tickle_start_us) {
        s_tickle_start_us = now_us;
        ESP_LOGI(TAG, "tickle: laughing");
    }
    s_tickle_last_us = now_us;
}

static void __attribute__((noinline, optimize("Os"))) tickle_tick(void)
{
    if (!s_indev) return;
    lv_point_t point;
    uint32_t now_ms = lv_tick_get();
    if (lv_indev_get_state(s_indev) == LV_INDEV_STATE_PRESSED) {
        lv_indev_get_point(s_indev, &point);
        if (!s_tickle_touch_down) {
            s_tickle_touch_down = true;
            s_tickle_vol_origin = muse_settings_volume();
            s_tickle_speaker_origin = muse_settings_speaker_on();
            muse_tickle_down(&s_tickle, point.x, point.y, now_ms,
                             tickle_eligible(&point));
            return;
        }
        muse_tickle_event_t ev = muse_tickle_move(&s_tickle, point.x, point.y, now_ms);
        if (ev == MUSE_TICKLE_TRIGGER) {
            tickle_trigger();
        } else if (ev == MUSE_TICKLE_REVERSAL && s_tickle_start_us) {
            tickle_trigger();   /* keep laughing; cancel this touch's claims too */
        }
    } else if (s_tickle_touch_down) {
        s_tickle_touch_down = false;
        lv_indev_get_point(s_indev, &point);
        muse_tickle_event_t ev = muse_tickle_up(&s_tickle, point.x, point.y, now_ms);
        if (ev == MUSE_TICKLE_TRIGGER) {
            tickle_trigger();
        } else if (ev == MUSE_TICKLE_TAP && s_tickle_start_us) {
            s_tickle_last_us = esp_timer_get_time();
        }
    }
}
#endif

/* v24 battery icon, shared by the face status row and the printer
 * page. v22 drew this only in muse_home.c, which this board never
 * shows (MUSE_HOME_UI needs BLE gadget audio; the face kept the
 * "Battery %d%%" text and the printer page had nothing), so ning
 * saw no change. Drawn with LVGL objects only -- frame, nub, fill,
 * number, line bolt -- no font glyph to turn into tofu.
 * Segment colours are v22's (muse_home.c): <=20 red, 21-60 orange,
 * 61-80 green, >80 bright green. Nothing here is clickable, so the
 * top pull-down touch falls through to the page under it.
 * v25 (ning): the number sits INSIDE the frame, digits only, no
 * "%" -- v24 put "83%" outside to the left.
 * v27 (ning): fully hollow -- no solid fill at all, black inside,
 * only the digits; the segment colour lives on the frame, nub and
 * digits. Charging adds a yellow bolt at the frame's left inside
 * edge and shifts the digits right a little.
 * Children, in order: 0 frame, 1 nub, 2 fill, 3 bolt, 4 number.
 * 1.0.3 (ning): the badge's icon at the badge's proportions, scaled
 * from its 360 panel to this 466 one (x1.294): root 52x20 -> 67x26,
 * frame 46 -> 60, nub 4x10 -> 5x13, bolt points and line widths
 * scaled likewise, digits Montserrat 20 (the badge's 14 x1.294 is
 * 18, which this build does not enable; 20 is the nearest enabled).
 * Colour is the one deliberate difference: monochrome white frame,
 * nub, bolt and digits (ning), not the badge's segment colours.
 * Root is 67x26: frame 60 + nub 5.
 * 1.0.4: bolt moved outside the frame, to the nub's right, so the
 * root grew to 94x28 (frame 74).
 * 1.0.5 (ning): status row up and ~12% smaller -- root 83x25,
 * frame 65x25, nub 4x12, bolt still outside the frame, digits
 * Montserrat 16 ("100" is ~27 px, the frame's inner width 59).
 * The root size never changes with state, so the centred row
 * does not jump when the bolt appears. */
/* 1.0.6 (ning): the badge icon copied as-is, scaled 360->466
 * (x1.294): root 52x20 -> 67x26, frame 46 -> 60, nub 4x10 -> 5x13,
 * bolt back INSIDE the frame's left edge in the badge's yellow,
 * digits shift right of it while charging, segment colours back.
 * Digits Montserrat 20 (badge 14 x1.294 = 18, not enabled here).
 * 1.0.7 (ning, photo of 1.0.6): that copy brought the badge's
 * COLOURS back and stayed too small against the 74 px time (26 px
 * is 0.35 of it; the badge's battery is ~0.55 of its time). The
 * badge's shapes and proportions stay, scaled x32/26: root 83x32,
 * frame 74, nub 6x16, bolt inside the frame's left edge, digits
 * Montserrat 28 (enabled; "100" is ~48 px, the frame's inner
 * width 68, and right-shifted clear of the bolt while charging).
 * Colour is monochrome white throughout -- frame, nub, bolt and
 * digits -- no segment colours, no yellow bolt. */
/* 1.0.9 (ning): his two reference icons as A8 masks, drawn
 * white: Wi-Fi two thick arcs over a solid sector; solid bolt. */
/* 1.0.12 (ning): round-cap Wi-Fi -- three smooth arc bars with
 * semicircular ends over a round dot (his enlarged preview),
 * no sharp rectangular cut edges. A8 masks, drawn white. */
/* 1.0.13 (ning): Wi-Fi three bars -- the two upper round-cap
 * arcs stay, the dot and inner arc merge into one solid sector
 * (fan) below. A8 mask, drawn white, 36x24. */
/* 1.0.14 (ning): Wi-Fi and charging bolt cut directly from the
 * reference images he supplied (two thick arcs over a sector;
 * solid bolt), replacing the hand-drawn masks. Wi-Fi stays
 * white in three signal parts; the bolt is his blue. */
static const uint8_t s_wifi_sector_bits[864] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 17, 75, 104, 102, 72, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 116, 228, 255, 255, 255, 255, 226, 106, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 104, 255, 255, 252, 251, 251, 253, 255, 255, 80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 107, 255, 248, 255, 255, 255, 255, 249, 255, 83, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 159, 255, 251, 255, 255, 251, 255, 144, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 168, 255, 249, 250, 255, 158, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 173, 255, 255, 158, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 124, 110, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};
static const lv_image_dsc_t s_wifi_sector = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = 36, .h = 24, .stride = 36 }, .data_size = 864, .data = s_wifi_sector_bits };
static const uint8_t s_wifi_mid_bits[864] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 49, 92, 128, 143, 143, 125, 91, 51, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 35, 133, 214, 254, 255, 255, 255, 255, 255, 255, 255, 213, 131, 36, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 132, 240, 255, 255, 255, 251, 250, 249, 249, 250, 251, 255, 255, 255, 240, 131, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 38, 203, 255, 255, 251, 251, 251, 255, 255, 255, 255, 255, 255, 251, 251, 251, 255, 255, 202, 34, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 204, 255, 250, 253, 252, 255, 255, 249, 220, 201, 200, 219, 248, 255, 255, 252, 254, 249, 255, 188, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 22, 245, 250, 250, 255, 255, 216, 117, 45, 0, 0, 0, 0, 44, 119, 222, 255, 254, 249, 250, 230, 11, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 156, 255, 255, 250, 126, 0, 0, 0, 0, 0, 0, 0, 0, 0, 13, 137, 255, 255, 255, 138, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 119, 151, 55, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 75, 161, 113, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};
static const lv_image_dsc_t s_wifi_mid = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = 36, .h = 24, .stride = 36 }, .data_size = 864, .data = s_wifi_mid_bits };
static const uint8_t s_wifi_outer_bits[864] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 26, 72, 122, 156, 179, 190, 191, 182, 162, 130, 80, 35, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 25, 99, 179, 232, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 242, 192, 115, 37, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 35, 147, 237, 255, 255, 255, 254, 252, 250, 250, 250, 250, 250, 250, 252, 254, 255, 255, 255, 246, 160, 46, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 125, 238, 255, 255, 252, 251, 250, 252, 255, 255, 255, 255, 255, 255, 255, 255, 253, 251, 251, 251, 255, 255, 246, 142, 17, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 46, 201, 255, 255, 251, 252, 252, 255, 255, 255, 247, 220, 195, 184, 185, 196, 222, 246, 255, 255, 255, 252, 252, 251, 255, 255, 217, 65, 0, 0, 0, 0,
    0, 0, 0, 78, 239, 255, 251, 254, 252, 255, 255, 232, 157, 85, 34, 0, 0, 0, 0, 0, 0, 32, 82, 157, 231, 255, 255, 252, 254, 251, 255, 250, 96, 0, 0, 0,
    0, 0, 66, 252, 255, 252, 254, 254, 255, 224, 112, 23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 21, 111, 222, 255, 254, 254, 253, 255, 255, 74, 0, 0,
    0, 0, 170, 253, 250, 252, 255, 255, 144, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 17, 137, 254, 255, 252, 250, 252, 170, 0, 0,
    0, 0, 128, 255, 255, 255, 233, 75, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 72, 231, 255, 255, 255, 122, 0, 0,
    0, 0, 13, 159, 237, 188, 41, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 40, 188, 236, 158, 11, 0, 0,
    0, 0, 0, 0, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 14, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};
static const lv_image_dsc_t s_wifi_outer = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = 36, .h = 24, .stride = 36 }, .data_size = 864, .data = s_wifi_outer_bits };
static const uint8_t s_bolt_mask_bits[384] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 35, 11, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 2, 0, 43, 131, 7, 0, 1, 0, 0,
    0, 0, 0, 0, 0, 0, 2, 0, 13, 191, 142, 0, 2, 0, 0, 0,
    0, 0, 0, 0, 0, 1, 1, 3, 153, 255, 97, 0, 2, 0, 0, 0,
    0, 0, 0, 0, 0, 2, 0, 120, 255, 243, 59, 0, 2, 0, 0, 0,
    0, 0, 0, 0, 2, 0, 85, 247, 254, 220, 33, 0, 2, 0, 0, 0,
    0, 0, 0, 1, 0, 57, 228, 255, 255, 191, 11, 0, 1, 0, 0, 0,
    0, 0, 1, 0, 22, 198, 255, 251, 255, 158, 3, 3, 3, 3, 1, 0,
    0, 1, 1, 6, 154, 255, 252, 253, 255, 119, 0, 0, 0, 0, 0, 0,
    0, 2, 0, 108, 253, 253, 254, 255, 255, 168, 102, 104, 103, 90, 43, 0,
    2, 0, 59, 235, 255, 254, 255, 255, 255, 255, 255, 255, 255, 241, 75, 0,
    0, 26, 201, 255, 253, 255, 255, 255, 255, 254, 253, 252, 254, 123, 0, 0,
    7, 159, 255, 253, 255, 255, 255, 255, 255, 255, 253, 255, 180, 9, 0, 0,
    75, 230, 245, 250, 250, 250, 255, 255, 255, 253, 255, 227, 45, 0, 2, 0,
    23, 47, 61, 78, 90, 111, 233, 255, 253, 253, 252, 97, 0, 2, 0, 0,
    0, 0, 0, 0, 20, 77, 238, 255, 252, 255, 155, 6, 2, 1, 0, 0,
    1, 2, 2, 3, 10, 112, 254, 253, 255, 204, 23, 0, 1, 0, 0, 0,
    0, 0, 0, 1, 3, 135, 255, 253, 240, 71, 0, 2, 0, 0, 0, 0,
    0, 0, 1, 0, 1, 167, 254, 255, 124, 0, 2, 0, 0, 0, 0, 0,
    0, 0, 1, 0, 15, 202, 255, 186, 16, 1, 1, 0, 0, 0, 0, 0,
    0, 0, 2, 0, 49, 245, 224, 45, 0, 2, 0, 0, 0, 0, 0, 0,
    0, 0, 3, 0, 98, 249, 75, 0, 2, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 2, 0, 123, 129, 0, 2, 1, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 55, 14, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0,
};
static const lv_image_dsc_t s_bolt_mask = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = 16, .h = 24, .stride = 16 }, .data_size = 384, .data = s_bolt_mask_bits };

#define BATT_ICON_W 88   /* 1.0.15 (ning): bolt gap opened +4 px (preview) */
#define BATT_ICON_H 24
#define BATT_FRAME_W 62
#define BATT_FILL_W 52
#define BATT_NUM_W 56
#define BATT_NUM_H 22
#define BATT_NUM_X 3
#define BATT_NUM_Y 1
#define BATT_NUM_CHG_X 3    /* bolt outside: digits never shift */
#define BATT_NUM_CHG_W 56

lv_obj_t *muse_battery_icon_create(lv_obj_t *parent)
{
#if !CONFIG_MUSE_BAMBU175
    (void)parent;
    return NULL;   /* other boards keep the text label */
#else
    if (s_small) return NULL;   /* compact layout keeps the text label */
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, BATT_ICON_W, BATT_ICON_H);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *frame = lv_obj_create(root);
    lv_obj_remove_style_all(frame);
    lv_obj_set_size(frame, BATT_FRAME_W, BATT_ICON_H);
    lv_obj_set_pos(frame, 0, 0);
    /* 1.42 (ning): back to the original battery shape (radius 6 rounded
     * frame + 5x12 nub, exactly the 1.0.7-1.40 outline geometry), only the
     * inside is now solid white instead of hollow -- the level is told by
     * the black knockout digits; only the charging bolt is coloured. */
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(frame, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_border_width(frame, 0, 0);
    lv_obj_set_style_radius(frame, 6, 0);
    lv_obj_set_style_pad_all(frame, 0, 0);
    lv_obj_remove_flag(frame, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *nub = lv_obj_create(root);
    lv_obj_remove_style_all(nub);
    lv_obj_set_size(nub, 5, 12);
    lv_obj_set_pos(nub, BATT_FRAME_W + 1, 6);
    lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(nub, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_radius(nub, 2, 0);
    lv_obj_remove_flag(nub, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *fill = lv_obj_create(root);
    lv_obj_remove_style_all(fill);
    lv_obj_set_size(fill, 0, BATT_ICON_H - 10);
    lv_obj_set_pos(fill, 5, 5);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(fill, 3, 0);
    lv_obj_remove_flag(fill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* Charging bolt inside the frame's left edge, as a polyline.
     * The points must outlive the object (LVGL keeps the pointer). */
    /* Badge bolt inside the frame's left edge, the 1.0.6 points
     * scaled x32/26, monochrome white (1.0.7, not badge yellow). */
    /* 1.0.8 (ning): badge bolt shape (11,3)(5,11)(9,11)(5,17)
     * scaled x1.2, OUTSIDE the frame right of the nub. */
    /* 1.0.9: ning's solid bolt, outside the frame right of nub. */
    lv_obj_t *bolt = lv_image_create(root);
    lv_image_set_src(bolt, &s_bolt_mask);
    lv_obj_set_pos(bolt, BATT_ICON_W - 16, 0);
    lv_obj_set_style_image_recolor(bolt, lv_color_hex(0x54b9fd), 0);   /* 1.0.14: ning's blue bolt */
    lv_obj_set_style_image_recolor_opa(bolt, LV_OPA_COVER, 0);
    lv_obj_remove_flag(bolt, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* The digits, inside the hollow frame (v27): white on black
     * (monochrome, 1.0.7), no pill, no fill behind them. */
    lv_obj_t *num = make_label(root, &lv_font_montserrat_20, 0xffffff);
    lv_obj_set_size(num, BATT_NUM_W, BATT_NUM_H);
    lv_obj_set_pos(num, BATT_NUM_X, BATT_NUM_Y);
    lv_obj_set_style_bg_opa(num, LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_align(num, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_remove_flag(num, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    muse_battery_icon_update(root);   /* right from the first frame */
    return root;
#endif
}

void muse_battery_icon_update(lv_obj_t *icon)
{
    if (!icon) return;
    muse_power_t p = muse_state_power();
    int pct = p.battery_pct;
    /* 1.40 (ning): four tiers on this icon too -- <=20 % red, 21-60 % orange,
     * 61-99 % green, full (100 % or the charger's done flag) bright green.
     * The 1.38 palette went into muse_home.c's battery, but the plush 1.75
     * top row is built by THIS function, which was still monochrome white
     * (plus the fixed blue bolt 1.0.14) -- so charging never changed colour.
     * Frame, nub, digits and bolt all take the tier colour now. */
    bool full = pct >= 100 || (pct >= 0 && p.usb && p.charge_done);
    int tier = pct < 0 ? 0 : pct <= 20 ? 0 : pct <= 60 ? 1 : !full ? 2 : 3;
    int key = ((pct + 2) << 5) | (tier << 3) | (p.charge_done ? 4 : 0) |
              (p.charging ? 2 : 0) | (p.usb ? 1 : 0);
    if (lv_obj_get_user_data(icon) == (void *)(intptr_t)key) return;
    lv_obj_set_user_data(icon, (void *)(intptr_t)key);

    lv_obj_t *frame = lv_obj_get_child(icon, 0);
    lv_obj_t *nub = lv_obj_get_child(icon, 1);
    lv_obj_t *fill = lv_obj_get_child(icon, 2);
    lv_obj_t *bolt = lv_obj_get_child(icon, 3);
    lv_obj_t *num = lv_obj_get_child(icon, 4);
    if (pct < 0) {
        /* No battery: "USB" on external power, else nothing at all
         * -- never an empty frame. */
        lv_obj_add_flag(frame, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(nub, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(bolt, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_flag(icon, LV_OBJ_FLAG_HIDDEN, !p.usb);
        lv_obj_set_size(num, BATT_ICON_W, BATT_ICON_H);
        lv_obj_set_pos(num, 0, 1);
        lv_obj_set_style_bg_opa(num, LV_OPA_TRANSP, 0);
        muse_theme_set_style_text_color(num, lv_color_hex(0x8a8a8a), 0);
        lv_label_set_text(num, p.usb ? "USB" : "");
        return;
    }
    if (pct > 100) pct = 100;
    /* 1.41 (ning): the battery body stays white solid and the digits stay
     * knockout black (cutout look) at EVERY level; only the charging bolt
     * takes the tier colour (<=20 red, 21-60 orange, 61-99 green, full
     * bright green). */
    static const uint32_t seg_color[4] = { 0xe53935, 0xfb8c00, 0x43a047, 0x2ee66b };
    uint32_t c = seg_color[tier];
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(frame, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(nub, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);   /* v27: hollow, no fill */
    lv_obj_set_flag(bolt, LV_OBJ_FLAG_HIDDEN, !p.charging);
    lv_obj_set_size(num, p.charging ? BATT_NUM_CHG_W : BATT_NUM_W, BATT_NUM_H);
    lv_obj_set_style_bg_opa(num, LV_OPA_TRANSP, 0);
    /* Charging: digits shift right of the bolt, still inside the
     * frame and clear of it ("100" at Montserrat 28 is ~48 px in
     * the 53 px box). Root width never changes, so the centred
     * status row does not move. */
    lv_obj_set_pos(num, p.charging ? BATT_NUM_CHG_X : BATT_NUM_X, BATT_NUM_Y);
    muse_theme_set_style_text_color(num, lv_color_hex(0x000000), 0);   /* 1.41: knockout digits */
    lv_label_set_text_fmt(num, "%d", pct);   /* digits only, no % */
    lv_obj_set_style_bg_color(frame, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_bg_color(nub, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_image_recolor(bolt, lv_color_hex(c), 0);   /* 1.41: only the bolt is coloured */
}


/* 1.0.6 (ning): badge Wi-Fi copied as-is, scaled 360->466
 * (x1.294): root 36x20 -> 47x26, three line arcs + dot, badge
 * colours by RSSI (green/yellow/red, grey off, red blink
 * connecting) and lit-arc count by band. Children: 0..2 arcs
 * (inner to outer), 3 dot.
 * 1.0.7 (ning): same badge shapes scaled x32/26 to 58x32, but
 * monochrome -- lit arcs and the dot white, unlit arcs grey,
 * off/connecting grey/white blink; no green/yellow/red. */
#define WIFI_ICON_W 36   /* 1.0.10: narrower, compact fan */
#define WIFI_ICON_H 24

lv_obj_t *muse_wifi_icon_create(lv_obj_t *parent)
{
#if !CONFIG_MUSE_BAMBU175
    (void)parent;
    return NULL;   /* other boards keep the LV_SYMBOL_WIFI label */
#else
    if (s_small) return NULL;
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, WIFI_ICON_W, WIFI_ICON_H);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* 1.0.13 (ning): three bars. Children: 0 sector (fan),
     * 1 mid arc, 2 outer arc; strength lights them in that
     * order (band 1 = sector only). */
    static const lv_image_dsc_t *const parts[3] = {
        &s_wifi_sector, &s_wifi_mid, &s_wifi_outer,
    };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *part = lv_image_create(root);
        lv_image_set_src(part, parts[i]);
        lv_obj_set_pos(part, 0, 0);
        lv_obj_set_style_image_recolor_opa(part, LV_OPA_COVER, 0);
        lv_obj_remove_flag(part, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }

    muse_wifi_icon_update(root);   /* right from the first frame */
    return root;
#endif
}

void muse_wifi_icon_update(lv_obj_t *icon)
{
    if (!icon) return;
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    uint32_t c;
    int band;   /* cache key: only touch styles on a shown change */
    if (w.state == MUSE_WIFI_CONNECTED) {
        band = w.rssi >= -55 ? 3 : w.rssi >= -70 ? 2 : 1;
        c = 0xffffff;   /* 1.0.7: monochrome; strength is the lit-arc count */
    } else if (w.state == MUSE_WIFI_CONNECTING || w.state == MUSE_WIFI_FAILED) {
        band = 4 + (int)((lv_tick_get() / 500) % 2);   /* blink */
        c = band == 4 ? 0xffffff : 0x555555;
    } else {
        band = 0;   /* off / no network / not nearby */
        c = 0x555555;
    }
    if (lv_obj_get_user_data(icon) == (void *)(intptr_t)(band + 1)) return;
    lv_obj_set_user_data(icon, (void *)(intptr_t)(band + 1));
    /* Badge: strength by lit arcs -- band 3 lights all three,
     * 2 the inner two, 1 only the inner; unlit arcs dim grey.
     * Blink/off bands light all. */
    int lit = (band >= 1 && band <= 3) ? band : 3;   /* 1.0.13: three bars */
    for (int i = 0; i < 3; i++)
        lv_obj_set_style_image_recolor(lv_obj_get_child(icon, i),
                                       lv_color_hex(i < lit ? c : 0x444444), 0);
}

#if CONFIG_MUSE_PLUSH175
/* 1.0.7 (ning): the turn dot (muse_turn_dot.h) is flush-painted at
 * top centre (233,23) r8, box x224-244 y14-32 -- on the plush home
 * s_avatar_up stays false, so thinking/responding shows it right
 * where the status row sits, over the battery's left edge. This
 * transparent spacer sits between Wi-Fi and battery and opens
 * (plush_status_layout_sync) while the dot shows, so the icons
 * part around it and the dot stays whole; it closes after. The
 * -4 px side margins cancel the extra flex gap, so at width 0 the
 * pair is exactly Wi-Fi + 8 + battery, centred, as before. */
static void make_dot_spacer(lv_obj_t *parent)
{
    lv_obj_t *sp = lv_obj_create(parent);
    lv_obj_remove_style_all(sp);
    lv_obj_set_size(sp, 0, 24);
    lv_obj_set_style_margin_left(sp, -4, 0);
    lv_obj_set_style_margin_right(sp, -4, 0);
    lv_obj_remove_flag(sp, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    s_plush_dot_spacer = sp;
}
#endif

#if CONFIG_MUSE_WAKEWORD_ENABLE
/* Here rather than at the top, after the last assert: builds without the
 * wake word then compile this file exactly as before (assert() records its
 * line number). */
#include "muse_wakeword_glue.h"
static lv_obj_t *s_listen_icon;   /* status line: "Hey Muse" listening is on */
static int s_shown_listen = -1;   /* 0 hidden, 1 on but paused, 2 listening */
#endif

#if CONFIG_MUSE_PLUSH175
/* Home time/date (LVGL task, frame tick): repaint only when the
 * minute (or the sync state) changes. No clock yet: --:-- and an
 * empty date, never an invented time. */
static void plush_clock_sync(void)
{
    if (!s_plush_time_lbl) {
        return;
    }
    static int64_t shown_key = -2;
    struct tm tm;
    bool ok = muse_clock_local(&tm);
    int64_t key = ok ? ((int64_t)tm.tm_yday << 16) | (tm.tm_hour << 8) | tm.tm_min
                     : -1;
    if (key == shown_key) {
        return;
    }
    shown_key = key;
    if (!ok) {
        lv_label_set_text(s_plush_time_lbl, "--:--");
        lv_label_set_text(s_plush_date_lbl, "");
        return;
    }
    int hour = tm.tm_hour;
    if (!muse_clock_24h()) {
        hour %= 12;
        if (hour == 0) hour = 12;
    }
    lv_label_set_text_fmt(s_plush_time_lbl, "%02d:%02d", hour, tm.tm_min);
    static const char *const WEEKDAY[7] = {
        "周日", "周一", "周二", "周三", "周四", "周五", "周六",
    };
    lv_label_set_text_fmt(s_plush_date_lbl, "%d月%d日 %s",
                          tm.tm_mon + 1, tm.tm_mday,
                          WEEKDAY[tm.tm_wday >= 0 && tm.tm_wday < 7 ? tm.tm_wday : 0]);
    /* Label widths changed: keep both centred on the circle.
     * 1.0.3 ink targets (preview, 466 panel): time ink y56-110,
     * date ink y135-159; the label tops sit at 56 / 134 (the date
     * font's ink starts 1 px into its line box). */
    lv_obj_align(s_plush_time_lbl, LV_ALIGN_TOP_MID, 0, 56);
    lv_obj_align(s_plush_date_lbl, LV_ALIGN_TOP_MID, 0, 134);
}
#endif

static void build_screen(void)
{
#if CONFIG_MUSE_LATIN_FONT
    muse_text_keep_latin();   /* as muse_app_run() has: the fonts picked below depend on it */
#endif
    lv_obj_t *scr = lv_screen_active();
    muse_theme_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *face = scr;
    if (muse_board->touch) {
        /* Swipe left from Muse for settings. */
        s_tv = lv_tileview_create(scr);
        muse_theme_set_style_bg_color(s_tv, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_tv, LV_OPA_COVER, 0);
        lv_obj_set_scrollbar_mode(s_tv, LV_SCROLLBAR_MODE_OFF);
        bool left_pages = s_home;   /* pages left of the face or home */
#if CONFIG_MUSE_LATEST_REPLY
        /* The latest reply first (column 0, muse_latest_reply.c); on the v1.0
         * home, Status between it and the home. */
        muse_latest_reply_build(s_tv, caption_font_for);
        left_pages = true;
        if (s_home) {
            s_status = lv_tileview_add_tile(s_tv, 1, 0, LV_DIR_HOR);
        }
        s_face = lv_tileview_add_tile(s_tv, s_home ? 2 : 1, 0, LV_DIR_HOR);
#else
        if (s_home) {
            /* Status <- swipe right - home - swipe left -> Settings. */
            s_status = lv_tileview_add_tile(s_tv, 0, 0, LV_DIR_RIGHT);
        }
        s_face = lv_tileview_add_tile(s_tv, s_home ? 1 : 0, 0, s_home ? LV_DIR_HOR : LV_DIR_RIGHT);
#endif
        if (s_status) {
            lv_obj_set_scrollbar_mode(s_status, LV_SCROLLBAR_MODE_OFF);
            lv_obj_set_style_bg_color(s_status, lv_color_black(), 0);
            lv_obj_set_style_bg_opa(s_status, LV_OPA_COVER, 0);
        }
        /* It never scrolls, but LVGL would size its scrollbars from all its
         * children every time it draws any part of it. */
        lv_obj_set_scrollbar_mode(s_face, LV_SCROLLBAR_MODE_OFF);
        /* Match the avatar's black canvas; the tile's theme background otherwise
         * shows as a different-coloured square around the character. */
        muse_theme_set_style_bg_color(s_face, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
#if CONFIG_MUSE_BAMBU175
        /* v14: the tileview holds only the face and the printer page
         * (the printer is the last page: swipe back only). Settings
         * is a full-screen overlay on the screen, pulled down from
         * the top edge of either page -- see settings_overlay_open. */
        s_printer = lv_tileview_add_tile(s_tv, s_home ? 2 : 1, 0, LV_DIR_LEFT);
        muse_bambu175_build(s_printer);
        s_settings = lv_obj_create(scr);
        lv_obj_remove_style_all(s_settings);
        lv_obj_set_size(s_settings, lv_pct(100), lv_pct(100));
        muse_theme_set_style_bg_color(s_settings, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_settings, LV_OPA_COVER, 0);
        lv_obj_set_scrollbar_mode(s_settings, LV_SCROLLBAR_MODE_OFF);
        lv_obj_remove_flag(s_settings, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_settings, LV_OBJ_FLAG_HIDDEN);
#else
#if CONFIG_MUSE_LATEST_REPLY
        s_settings = lv_tileview_add_tile(s_tv, s_home ? 3 : 2, 0, LV_DIR_LEFT);
#else
        s_settings = lv_tileview_add_tile(s_tv, s_home ? 2 : 1, 0, LV_DIR_LEFT);
#endif
#endif
        lv_obj_add_event_cb(s_tv, tile_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
        face = s_face;
        if (left_pages) {
            lv_obj_update_layout(s_tv);
            lv_tileview_set_tile(s_tv, s_face, LV_ANIM_OFF);   /* the face or home, between the pages left of it and Settings */
        }
        if (muse_board->audio_init && !s_home) {
            /* Horizontal drags chain to the tileview; vertical drags belong
             * to volume rather than scrolling the avatar's children. The v1.0
             * home keeps its own touch contract (its holds and swipes): no
             * volume swipe there. */
            lv_obj_remove_flag(face, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_event_cb(face, on_volume_swipe, LV_EVENT_ALL, NULL);
        }
    }

#if CONFIG_MUSE_PLUSH175
    if (true) {
        /* 1.0.2 (ning): no progress/status ring on the plush home --
         * the blue arc sat on the character. The character, the
         * state word and the captions show the turn; the red mic
         * ring (muse_mic_ring.h) is a separate element and stays. */
    } else
#endif
    if (s_home) {
        /* No progress ring or bar: the avatar shows the turn, and nothing at
         * the edge competes with the red mic ring. */
    } else if (!s_small && muse_board->no_ring) {
        /* A square panel: progress along the bottom edge, as the compact
         * layout has it, rather than a circle around Muse. */
        s_bar = lv_obj_create(face);
        lv_obj_remove_style_all(s_bar);
        lv_obj_set_size(s_bar, 0, 6);
        lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, 0);
        lv_obj_align(s_bar, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    } else if (!s_small) {
        /* Progress ring around the bezel. */
        int d = (s_w < s_h ? s_w : s_h) - 8;
        s_ring = lv_arc_create(face);
        lv_obj_set_size(s_ring, d, d);
        lv_obj_center(s_ring);
        lv_arc_set_bg_angles(s_ring, 0, 360);
        lv_arc_set_rotation(s_ring, 270);
        lv_arc_set_range(s_ring, 0, RING_RANGE);
        lv_arc_set_value(s_ring, 0);
        lv_obj_remove_style(s_ring, NULL, LV_PART_KNOB);
        lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(s_ring, 6, LV_PART_MAIN);
        muse_theme_set_style_arc_color(s_ring, lv_color_hex(COLOR_RING_BG), LV_PART_MAIN);
        lv_obj_set_style_arc_width(s_ring, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(s_ring, false, LV_PART_INDICATOR);
        lv_obj_add_event_cb(s_ring, on_ring_draw, LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS, NULL);
    }

    /*
     * Full layout, from the bottom up (offsets from the centre): two caption
     * lines as low as the ring leaves them room, the level meter, then Muse,
     * whose blank bottom rows can tuck in behind the meter.
     */
    int ring_in = (s_w < s_h ? s_w : s_h) / 2 - 10;   /* the ring's inner edge */
    int cap_h = 2 * lv_font_get_line_height(&lv_font_unscii_16) + CAPTION_LINE_SPACE;
    int cap_bottom = 179;                              /* a 466 px circle's; fine for rectangles */
    if (muse_board->round) {
        cap_bottom = (int)sqrtf((float)(ring_in * ring_in - CAPTION_W * CAPTION_W / 4)) - 3;
    }
    int cap_top = cap_bottom - cap_h;
    int meter_y = cap_top - 6 - METER_SEG_PX / 2;
    int art_bottom = meter_y - METER_SEG_PX / 2 - 4;
    s_big_y = s_small ? 0 : art_bottom - (s_canvas_px / 2 - ART_BLANK_ROWS * (s_canvas_px / MUSE_PX_W));
    if (s_home) {
        s_big_y = s_hg.muse_y;
    }
#if CONFIG_MUSE_BOARD_SPOTPEAR_ESP32_AI_128
    /* The 128 px avatar ends at y=159; Japanese captions start at y=164. */
    s_big_y = -25;
#endif

    /* The avatar face's picture: under everything on the face,
     * hidden until there is one. Not clickable: taps and swipes reach the
     * face as on the plain one. */
    s_face_bg = lv_image_create(face);
    lv_obj_remove_flag(s_face_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_face_bg, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_MUSE_PLUSH175
    /* 1.0.4: TOP_LEFT, never CENTER -- lv_obj_set_pos only changes the
     * align offsets, so CENTER + set_pos(75,202) landed the character
     * at (150,303), clipped at the bottom right (ning's photo). */
    lv_obj_align(s_face_bg, LV_ALIGN_TOP_LEFT, MUSE_PLUSH_X, MUSE_PLUSH_Y);
#else
    lv_obj_align(s_face_bg, LV_ALIGN_CENTER, 0, 0);
#endif

    /* The character. */
    muse_image_init();
    s_canvas = lv_image_create(face);
    lv_image_set_src(s_canvas, &s_muse_src);
#if CONFIG_MUSE_PLUSH175
    lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_HIDDEN);   /* pixel theme deleted (1.0.2) */
#endif
    lv_obj_align(s_canvas, LV_ALIGN_CENTER, 0, s_big_y);
    s_muse_y = s_big_y;
    lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_canvas, on_canvas_clicked, LV_EVENT_CLICKED, NULL);
    if (muse_board->touch && muse_board->audio_init && !s_home) {   /* not on the v1.0 home: see build_screen's face */
        lv_obj_add_event_cb(s_canvas, on_volume_swipe, LV_EVENT_ALL, NULL);
    }
    if (s_ring) {
        /* The canvas's black corners reach the bezel; keep the ring on top. */
        lv_obj_move_foreground(s_ring);
    }
#if CONFIG_MUSE_PLUSH175
    /* Test 1.0: no round buttons on the home -- no speaker circle, no
     * mic/power key icons. Talk stays on the Boot key / face hold,
     * volume on the vertical swipe. */
#else
    if (!s_home) {
        build_button_icons(face);   /* the home has its own buttons; rim hints stay (build_overlays) */
    }
#endif

    /* Status line: connectivity icons + power. */
    lv_obj_t *status = lv_obj_create(face);
    lv_obj_remove_style_all(status);
    lv_obj_remove_flag(status, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(status, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status, s_small ? 4 : 8, 0);
    /* v29: icon row y26 (was 20, hard against the top rim and the
     * state word below it); state/name/call rows drop with it. */
#if CONFIG_MUSE_PLUSH175
    /* 1.0.7: Wi-Fi 58 + 8 + battery 83 = 149 wide, 32 tall, centred
     * as a pair at y17 (1.0.6's y12 sat under the red mic ring and
     * against the rim). The ring and the turn dot move it from
     * here -- plush_status_layout_sync. */
    lv_obj_align(status, LV_ALIGN_TOP_MID, 0, 20);
    s_plush_status_row = status;
#else
    lv_obj_align(status, LV_ALIGN_TOP_MID, 0, muse_board->rim_controls ? 40 : s_small ? 1 : 26 + s_dy);
#endif
#if CONFIG_MUSE_ROTATE175
    s_status_row = status;
#endif
#if CONFIG_MUSE_PLUSH175
    s_mute_icon = NULL;   /* 1.0.4: status row is Wi-Fi + battery only */
#else
    s_mute_icon = muse_board->audio_init && !s_home ? make_label(status, &lv_font_montserrat_14, COLOR_DIM) : NULL;
#endif
#if CONFIG_MUSE_ROTATE175
    /* 1.01 (ning): Wi-Fi left, battery right -- their original sides
     * (v61 swapped them flanking its centred mic). The Hey Muse
     * listen mic is its own icon between them, hidden while the
     * wake word is off: two icons centred as a pair then, three
     * evenly spaced (the row's 8 px gaps, all 20 px tall) while
     * Hey Muse is on. Its colour carries the listening state
     * (update_status). The Boot/talk mic stays on its key. */
    s_wifi_icon = muse_wifi_icon_create(status);   /* v28: coloured, battery-sized */
    if (!s_wifi_icon) s_wifi_icon = make_label(status, &lv_font_montserrat_14, COLOR_DIM);
#if CONFIG_MUSE_PLUSH175
    make_dot_spacer(status);   /* 1.0.7: opens for the turn dot */
#endif
#if CONFIG_MUSE_WAKEWORD_ENABLE
    s_listen_icon = make_mic(status, 20);
    lv_obj_add_flag(s_listen_icon, LV_OBJ_FLAG_HIDDEN);
    color_mic(s_listen_icon, COLOR_DIM);
#endif
    s_battery_icon = muse_battery_icon_create(status);   /* v24 */
    if (!s_battery_icon) {
        s_power_lbl = make_label(status, &lv_font_unscii_8, COLOR_DIM);
    }
#if CONFIG_MUSE_PLUSH175
    s_ble_icon = make_label(status, &lv_font_montserrat_14, COLOR_DIM);
    lv_obj_add_flag(s_ble_icon, LV_OBJ_FLAG_HIDDEN);
#else
    s_ble_icon = make_label(status, &lv_font_montserrat_14, COLOR_DIM);
#endif
#else
    s_wifi_icon = muse_wifi_icon_create(status);   /* v28: coloured, battery-sized */
    if (!s_wifi_icon) s_wifi_icon = make_label(status, &lv_font_montserrat_14, COLOR_DIM);
#if CONFIG_MUSE_PLUSH175
    make_dot_spacer(status);   /* 1.0.7: opens for the turn dot */
    s_ble_icon = make_label(status, &lv_font_montserrat_14, COLOR_DIM);
    lv_obj_add_flag(s_ble_icon, LV_OBJ_FLAG_HIDDEN);
#else
    s_ble_icon = make_label(status, &lv_font_montserrat_14, COLOR_DIM);
#endif
#if CONFIG_MUSE_WAKEWORD_ENABLE
    /* Whenever the wake word is on, so it's never listening unseen. */
    s_listen_icon = make_mic(status, s_small ? 10 : 14);
    lv_obj_add_flag(s_listen_icon, LV_OBJ_FLAG_HIDDEN);
#endif
    s_battery_icon = muse_battery_icon_create(status);   /* v24 */
    if (!s_battery_icon) {
        s_power_lbl = make_label(status, &lv_font_unscii_8, COLOR_DIM);
    }
#endif
    lv_obj_set_flag(status, LV_OBJ_FLAG_HIDDEN, s_home);   /* the home's battery stands in */

    /* The compact layout leaves the state to the avatar and the caption,
     * unless the screen is tall enough to fit it in small type above Muse. */
    /* Sentence case in the UI font; the compact layout keeps its 8 px cell. */
    s_state_lbl = make_label(face, s_small ? &lv_font_unscii_8 : &lv_font_montserrat_20, 0xffffff);
    lv_obj_set_style_text_letter_space(s_state_lbl, s_small ? 1 : 0, 0);
    /* v29 kept: Ready at 58, clear of the icons (v30: unchanged). */
#if CONFIG_MUSE_PLUSH175
    /* 1.0.3: under the date (ink ends 159), clear of the character's
     * head (ink from ~216, frame top 202). */
    lv_obj_align(s_state_lbl, LV_ALIGN_TOP_MID, 0, 176);
#else
    lv_obj_align(s_state_lbl, LV_ALIGN_TOP_MID, 0, muse_board->rim_controls ? 64 : s_small ? 22 : 58 + s_dy);
#endif
    lv_obj_set_flag(s_state_lbl, LV_OBJ_FLAG_HIDDEN, s_small && !s_tall && s_h < 200);

    /* This gadget's own name, dim under the state while it's unpaired: with
     * more than one on the bench, the screen says which one to pick in the
     * Muse app. update_chrome() fills it in, shortens it to the hex tail on a
     * screen too narrow for the whole thing, and empties it once paired. */
    s_name_lbl = make_label(face, s_small ? &lv_font_unscii_8 : &lv_font_unscii_16, COLOR_DIM);
    /* Under the state, which a small screen draws in unscii-8 or, with accented
     * letters, the caption font's 16 px (update_status). */
    int state_h = lv_font_get_line_height(muse_lang_label_font(muse_lang_status("READY"), &lv_font_unscii_8));
    lv_obj_align(s_name_lbl, LV_ALIGN_TOP_MID, 0, muse_board->rim_controls ? 88 : s_small ? 24 + state_h : 86 + s_dy);
    if (muse_board->rim_controls) {
        /* Safe chord below the round panel's top, not the full 466 px width. */
        lv_obj_set_size(s_state_lbl, 280, lv_font_get_line_height(&lv_font_unscii_16));
        lv_obj_set_size(s_name_lbl, 280, lv_font_get_line_height(&lv_font_unscii_16));
        lv_label_set_long_mode(s_state_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_long_mode(s_name_lbl, LV_LABEL_LONG_MODE_DOTS);
    }
    /* Same rule as the state label: a square 128 px screen centres Muse over
     * these rows, so there's nowhere to put this without covering the face. */
    lv_obj_set_flag(s_name_lbl, LV_OBJ_FLAG_HIDDEN, s_small && !s_tall && s_h < 200);
#if CONFIG_MUSE_PLUSH175
    /* Plush home header at the preview's proportions (1.0.3; ning:
     * 1.0.2's time was far too small and the character too big),
     * top to bottom: status row (y17, 32 tall since 1.0.7; the mic
     * ring drops it to y24, the turn dot parts the icons), big time
     * (Montserrat Medium 74, ink y56-110), date (CJK font Medium 26,
     * ink y135-159), state (y176); the character's 316x264 frame
     * starts at y202, its ink at ~216. The gadget name gives its
     * row to the clock (it is empty once paired anyway). */
    lv_obj_add_flag(s_name_lbl, LV_OBJ_FLAG_HIDDEN);
    s_plush_time_lbl = make_label(face, &muse_font_plush_time_74, 0xffffff);
    lv_label_set_text(s_plush_time_lbl, "--:--");
    lv_obj_align(s_plush_time_lbl, LV_ALIGN_TOP_MID, 0, 56);
    s_plush_date_lbl = make_label(face, &muse_font_plush_date_26, COLOR_CAPTION);
    lv_label_set_text(s_plush_date_lbl, "");
    lv_obj_align(s_plush_date_lbl, LV_ALIGN_TOP_MID, 0, 134);
#endif
    if (s_home) {
        /* The home's date / state line says these (muse_home.c). */
        lv_obj_add_flag(s_state_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_name_lbl, LV_OBJ_FLAG_HIDDEN);
        muse_home_build(face, &s_hg);
    }
    /* Muse's status shows only in the state label (update_status): a face
     * without it doesn't wake for an approval. */
    muse_state_show_presence(!s_home && !(s_small && !s_tall && s_h < 200));
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    /* A live call shows in the name's place (the name's gone once a client is
     * connected); on the home, over its state line. */
    muse_call_build(face, s_home ? s_h / 2 + muse_home_line_y() - 16
                          : muse_board->rim_controls ? 84 : s_small ? 30 : 96 + s_dy, s_small);
#endif

    s_caption_lbl = make_label(face, font_pick(caption_font(), &lv_font_unscii_8), COLOR_CAPTION);
#if CONFIG_MUSE_EMOJI
    if (!s_small) {
        /* Captions and replies here are in caption_font(), which draws the
         * emoji it has. A small screen's band and pages don't: they drop them. */
        muse_text_keep_emoji();
    }
#endif
    if (s_small) {
        /* Two lines over the bottom of the face, on a dark band so they stay
         * legible. A tall screen has room to keep them above the mic icon. */
        lv_obj_set_size(s_caption_lbl, SMALL_BAND_W, caption_band_h());
        lv_obj_set_style_pad_ver(s_caption_lbl, 2, 0);
        lv_obj_set_style_text_line_space(s_caption_lbl, 2, 0);
        muse_theme_set_style_bg_color(s_caption_lbl, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_caption_lbl, LV_OPA_70, 0);
        lv_label_set_long_mode(s_caption_lbl, LV_LABEL_LONG_MODE_DOTS);
        /* Touch screens need the caption above the navigation dots too. */
        lv_obj_align(s_caption_lbl, LV_ALIGN_BOTTOM_MID, 0, SMALL_BAND_Y);
#if CONFIG_MUSE_CJK_FONT
        /* CJK doesn't fit unscii-8's cell, so a reply with CJK in it fills the
         * band in the 16 px caption font instead: one line at a time, or two
         * on a landscape screen with the height for them, such as the
         * BOX-3's 320x240 (set_caption_font). */
        s_cjk_lines = !s_tall && s_h >= 200 ? 2 : 1;
        muse_state_set_cjk_page((SMALL_BAND_W - 2 * CJK_BAND_PAD) / lv_font_get_glyph_width(caption_font(), 'M', ' '),
                                s_cjk_lines);
#endif
#if CONFIG_MUSE_LATIN_FONT
        /* Accented letters take one line of Unifont's 8x16, clear of the
         * button icons in the band's corners (8 px in, up to 14 px wide) and
         * of a case's bezel. Bigger screens page them as their other replies,
         * Unifont being the narrower. So those pages fill half their width; a
         * page of their own there needs MUSE_CAPTION_MAX to allow for 3-byte
         * letters. */
        muse_state_set_latin_page((SMALL_BAND_W - 2 * LATIN_BAND_MARGIN) / lv_font_get_glyph_width(&muse_font_latin_16, 'M', ' '), 1);
#endif
#if CONFIG_MUSE_SMALL_FULL_REPLY
        if (!s_long) {   /* the long layout has its own page of the reply */
            s_full_reply_h = s_h - FULL_REPLY_TOP - 6;
            muse_chat_set_caption_px(s_w - 6, full_glyph_px);
            apply_text_size();
        }
#endif
        if (s_long) {
            /* Not a band over Muse but a page of the reply under it. Montserrat's
             * letters differ in width, so the pager wraps each line to the
             * label's width in pixels as the label measures it: a line never
             * wraps again on screen, and every page fits. */
            const lv_font_t *font = &lv_font_montserrat_16;
            int top = LONG_MUSE_TOP + s_canvas_px - ART_BLANK_ROWS * (s_canvas_px / MUSE_PX_W) + 14;
            int pitch = lv_font_get_line_height(font) + LONG_LINE_SPACE;
            int lines = (s_h - LONG_HINTS_H - top + LONG_LINE_SPACE) / pitch;
            if (lines < 1) {
                lines = 1;   /* the columns below divide by it */
            }
            int w = s_w - 24;
            /* A third of the caption spare for characters wider than a byte:
             * this caps a line of narrow letters. */
            int cols = MUSE_CAPTION_MAX * 2 / 3 / lines - 1;
            muse_chat_set_caption_px(w, long_glyph_px);
            lv_obj_set_style_text_font(s_caption_lbl, font, 0);
            lv_obj_set_style_text_line_space(s_caption_lbl, LONG_LINE_SPACE, 0);
            lv_obj_set_style_pad_all(s_caption_lbl, 0, 0);
            lv_obj_set_style_bg_opa(s_caption_lbl, LV_OPA_TRANSP, 0);
            lv_obj_set_style_text_align(s_caption_lbl, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_size(s_caption_lbl, w, lines * pitch - LONG_LINE_SPACE);
            lv_obj_align(s_caption_lbl, LV_ALIGN_TOP_MID, 0, top);
            muse_state_set_page(cols, lines);
            /* A reply with CJK or accented letters takes their font's columns,
             * but its pages without any show in Montserrat, so every page keeps
             * Montserrat's rows, and the pager its pixel widths too. */
#if CONFIG_MUSE_CJK_FONT
            muse_state_set_cjk_page(w / lv_font_get_glyph_width(caption_font(), 'M', ' '), lines);
#endif
#if CONFIG_MUSE_LATIN_FONT
            muse_state_set_latin_page(w / lv_font_get_glyph_width(&muse_font_latin_16, 'M', ' '), lines);
#endif
            if (muse_board->touch) {
                build_speaker(face, s_w / 2 - 96, s_h / 2 - 75);   /* in the bottom strip, left of the key hints */
            }
        }

        s_bar = lv_obj_create(face);
        lv_obj_remove_style_all(s_bar);
        lv_obj_set_size(s_bar, 0, 3);
        lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, 0);
        lv_obj_align(s_bar, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        return;
    }
    if (s_home) {
        /* Captions go to the home's state line; replies still get a page. */
        lv_obj_add_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN);
        build_answer(face, ring_in);
        return;
    }
    /* Fixed height: a longer caption ends in dots rather than growing into the ring. */
#if CONFIG_MUSE_PLUSH175
    muse_theme_set_style_bg_color(s_caption_lbl, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_caption_lbl, LV_OPA_60, 0);
    lv_obj_set_style_radius(s_caption_lbl, LV_RADIUS_CIRCLE, 0);   /* 1.0.11 capsule: semicircular ends, straight middle (ning) */
    lv_obj_set_style_pad_hor(s_caption_lbl, 18, 0);
    lv_obj_set_style_pad_ver(s_caption_lbl, 7, 0);
    lv_obj_set_size(s_caption_lbl, CAPTION_W + 36, cap_h + 14);
#else
    lv_obj_set_size(s_caption_lbl, CAPTION_W, cap_h);
#endif
    lv_obj_set_style_text_line_space(s_caption_lbl, CAPTION_LINE_SPACE, 0);
    lv_label_set_long_mode(s_caption_lbl, LV_LABEL_LONG_MODE_DOTS);
#if CONFIG_MUSE_PLUSH175
    lv_obj_align(s_caption_lbl, LV_ALIGN_CENTER, 0, cap_top + cap_h / 2 + 12);   /* below the chest */
#else
    lv_obj_align(s_caption_lbl, LV_ALIGN_CENTER, 0, cap_top + cap_h / 2);
#endif

#if CONFIG_MUSE_PLUSH175
    /* 1.0.11 (ning): the old level meter -- the row of dark blocks
     * at the character's neck above the caption -- is deleted, not
     * hidden. The red-ring waveform is the only level display. */
    s_meter_visible = false;
#else
    /* Chunky level meter. */
    int span = METER_SEGS * (METER_SEG_PX + METER_GAP_PX) - METER_GAP_PX;
    for (int i = 0; i < METER_SEGS; i++) {
        lv_obj_t *seg = lv_obj_create(face);
        lv_obj_remove_style_all(seg);
        lv_obj_remove_flag(seg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(seg, METER_SEG_PX, METER_SEG_PX);
        lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
        muse_theme_set_style_bg_color(seg, lv_color_hex(COLOR_METER_OFF), 0);
        int x = -span / 2 + i * (METER_SEG_PX + METER_GAP_PX) + METER_SEG_PX / 2;
        lv_obj_align(seg, LV_ALIGN_CENTER, x, meter_y);
        s_meter[i] = seg;
    }
#endif

    build_answer(face, ring_in);
}


#if CONFIG_MUSE_BAMBU175
/* 1.19 (ning: double-tap only, single tap must not wake): shared
 * detector for the screen-off clock and the true-dark cover.
 * Two short taps, first release -> second press 80-400 ms, finger
 * must lift between them, each press <=350 ms, slide >24 px or a
 * long press invalidates, taps within 60 px of each other. Wake is
 * reported on the second release, so the overlay still owns that
 * release and nothing underneath gets tapped. */
static struct {
    int64_t down_us, first_release_us;
    int32_t down_x, down_y, first_x, first_y;
    bool down, have_first, second, invalid;
} s_dtap;
static bool double_tap_feed(lv_event_code_t code, const char *where)
{
    int64_t now = esp_timer_get_time();
    lv_point_t pt = { 0, 0 };
    lv_indev_t *indev = lv_indev_active();
    if (indev) lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED) {
        int64_t gap = now - s_dtap.first_release_us;
        s_dtap.second = s_dtap.have_first && gap >= 80000 && gap <= 400000 &&
                        abs(pt.x - s_dtap.first_x) <= 60 &&
                        abs(pt.y - s_dtap.first_y) <= 60;
        if (s_dtap.have_first && !s_dtap.second) s_dtap.have_first = false;
        s_dtap.down = true;
        s_dtap.invalid = false;
        s_dtap.down_us = now;
        s_dtap.down_x = pt.x;
        s_dtap.down_y = pt.y;
        return false;
    }
    if (code == LV_EVENT_PRESSING) {
        if (s_dtap.down && (abs(pt.x - s_dtap.down_x) > 24 ||
                            abs(pt.y - s_dtap.down_y) > 24 ||
                            now - s_dtap.down_us > 350000)) {
            s_dtap.invalid = true;
        }
        return false;
    }
    if (code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return false;
    bool was_down = s_dtap.down;
    s_dtap.down = false;
    if (!was_down || code == LV_EVENT_PRESS_LOST || s_dtap.invalid ||
        now - s_dtap.down_us > 350000 ||
        abs(pt.x - s_dtap.down_x) > 24 || abs(pt.y - s_dtap.down_y) > 24) {
        s_dtap.have_first = false;
        s_dtap.second = false;
        return false;
    }
    if (s_dtap.second) {
        s_dtap.have_first = false;
        s_dtap.second = false;
        ESP_LOGI(TAG, "wake: double-tap state=%s plugged=%d", where,
                 muse_state_power().usb ? 1 : 0);
        return true;
    }
    s_dtap.have_first = true;
    s_dtap.first_release_us = now;
    s_dtap.first_x = pt.x;
    s_dtap.first_y = pt.y;
    return false;
}
#endif

static void on_cover_event(lv_event_t *e)
{
#if CONFIG_MUSE_BAMBU175
    /* 1.19: true dark wakes on double-tap only; single tap, long
     * press and slides stay dark. 1.29: plugged in only -- on battery
     * the display/touch/LVGL pause is forced (muse_input.c), so no
     * touch event should even arrive here; the gate keeps a tap that
     * lands before the pause engages from waking it anyway. The
     * screen-off clock face keeps its own double-tap (on_clock_event),
     * battery included, while the face is lit. */
    if (muse_state_asleep()) {
        if (!muse_state_on_battery() && double_tap_feed(lv_event_get_code(e), "cover")) {
            muse_state_set_asleep(false);
            lv_obj_set_style_bg_opa(s_cover, LV_OPA_TRANSP, 0);
            lv_obj_add_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    if (lv_event_get_code(e) == LV_EVENT_RELEASED ||
        lv_event_get_code(e) == LV_EVENT_PRESS_LOST) {
        lv_obj_add_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
    }
#else
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        muse_state_set_asleep(false);
        lv_obj_set_style_bg_opa(s_cover, LV_OPA_TRANSP, 0);
    } else if (!muse_state_asleep()) {
        lv_obj_add_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
    }
#endif
}

/* With the display lock held. */
static void image_hide_locked(void)
{
#if CONFIG_MUSE_BAMBU175
    atomic_store(&s_alert_on, false);   /* confirmed / taken over: stop chirping */
#endif
    atomic_store(&s_image_hide_ms, 0);
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    if (s_image_buf) {
        lv_obj_add_flag(s_image, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(s_image, NULL);
        heap_caps_free(s_image_buf);
        s_image_buf = NULL;
        s_image_dsc.data = NULL;
        s_image_dirty = false;
    }
    xSemaphoreGive(s_image_mutex);
}

/* Each frame: takes the image down when its time on screen is up
 * (muse_ui_image_hide_after), shows a new one and redraws
 * what the download changed. */
static void image_sync(void)
{
    unsigned hide_ms = atomic_load(&s_image_hide_ms);
    if (hide_ms && (int32_t)((uint32_t)(esp_timer_get_time() / 1000) - hide_ms) >= 0) {
        image_hide_locked();   /* display.show_image's showing is over */
        ESP_LOGI("mg.image", "picture hidden (its time on screen is up)");
    }
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (s_image_dsc.data && muse_call_active()) {
        image_hide_locked();   /* a call takes the screen at once */
        ESP_LOGI("mg.image", "picture hidden: a Live call started");
    }
#endif
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    if (s_image_buf && !s_image_dsc.data) {
        s_image_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_image_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        s_image_dsc.header.w = s_w;
        s_image_dsc.header.h = s_h;
        s_image_dsc.header.stride = s_w * sizeof(uint16_t);
        s_image_dsc.data_size = (size_t)s_w * s_h * sizeof(uint16_t);
        s_image_dsc.data = (const uint8_t *)s_image_buf;
        muse_menu_close();
        lv_image_set_src(s_image, &s_image_dsc);
        lv_obj_remove_flag(s_image, LV_OBJ_FLAG_HIDDEN);
        if (!muse_passcode_ui_locked_face()) {
            muse_state_set_asleep(false);
        }
    }
    /* Drawn files are held off the locked screen; one still up shows
     * once it's unlocked. */
    if (s_image_dsc.data && lv_obj_has_flag(s_image, LV_OBJ_FLAG_HIDDEN) != muse_passcode_ui_locked_face()) {
        lv_obj_set_flag(s_image, LV_OBJ_FLAG_HIDDEN, muse_passcode_ui_locked_face());
    }
    if (s_image_dirty) {
        lv_obj_invalidate_area(s_image, &s_image_area);
        s_image_dirty = false;
    }
    xSemaphoreGive(s_image_mutex);
}

/* LVGL's task, every frame: a new avatar face picture (or none) takes its
 * place; the old one is freed once LVGL no longer points at it. */
static void face_bg_sync(void)
{
    if (!s_face_bg) {
        return;
    }
    uintptr_t v = atomic_exchange(&s_face_bg_next, (uintptr_t)0);
    if (!v) {
        return;
    }
    uint16_t *next = v == FACE_BG_NONE ? NULL : (uint16_t *)v;
    uint16_t *old = s_face_bg_buf;
    if (next) {
        s_face_bg_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_face_bg_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
#if CONFIG_MUSE_PLUSH175
        /* The borrowed plush buffer is one frame (316x264 since
         * 1.0.3), placed centred/flush-bottom on the 466 panel --
         * not a full-panel picture (that was 434 KB of PSRAM). */
        bool borrowed = next == s_face_bg_borrowed;
        int bw = borrowed ? MUSE_PLUSH_FRAME_W : s_w;
        int bh = borrowed ? MUSE_PLUSH_FRAME_H : s_h;
        s_face_bg_dsc.header.w = bw;
        s_face_bg_dsc.header.h = bh;
        s_face_bg_dsc.header.stride = bw * sizeof(uint16_t);
        s_face_bg_dsc.data_size = (size_t)bw * bh * sizeof(uint16_t);
        if (borrowed) {
            lv_obj_align(s_face_bg, LV_ALIGN_TOP_LEFT, MUSE_PLUSH_X, MUSE_PLUSH_Y);
        }
#else
        s_face_bg_dsc.header.w = s_w;
        s_face_bg_dsc.header.h = s_h;
        s_face_bg_dsc.header.stride = s_w * sizeof(uint16_t);
        s_face_bg_dsc.data_size = (size_t)s_w * s_h * sizeof(uint16_t);
#endif
        s_face_bg_dsc.data = (const uint8_t *)next;
        lv_image_set_src(s_face_bg, NULL);
        lv_image_cache_drop(&s_face_bg_dsc);   /* the same descriptor, new pixels: nothing cached of the old */
        lv_image_set_src(s_face_bg, &s_face_bg_dsc);
        s_face_bg_buf = next;
    } else {
        lv_image_set_src(s_face_bg, NULL);
        s_face_bg_buf = NULL;
    }
    face_bg_visibility();
    lv_obj_invalidate(lv_obj_get_parent(s_face_bg));   /* the face (s_face exists only on touch boards) */
#if CONFIG_MUSE_PLUSH175
    if (old && old != next && old != s_face_bg_borrowed) {
#else
    if (old && old != next) {
#endif
        heap_caps_free(old);
    }
}

/* The plain picture (muse_ui_face_plain_set): what the calling screen shows
 * behind "Calling…", no scrim, no Size. Same hand-over as the face's;
 * the descriptor and the pixels are PSRAM. LVGL task only past the hand-over. */
static lv_image_dsc_t s_face_plain_dsc FACE_BG_PSRAM;
static uint16_t *s_face_plain_buf;
static atomic_uintptr_t s_face_plain_next;
static uint32_t s_face_plain_ver;

const void *muse_ui_face_image(uint32_t *ver)
{
    uintptr_t v = atomic_exchange(&s_face_plain_next, (uintptr_t)0);
    if (v) {
        uint16_t *next = v == FACE_BG_NONE ? NULL : (uint16_t *)v;
        uint16_t *old = s_face_plain_buf;
        lv_image_cache_drop(&s_face_plain_dsc);   /* the same descriptor, new pixels */
        memset(&s_face_plain_dsc, 0, sizeof(s_face_plain_dsc));
        if (next) {
            s_face_plain_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
            s_face_plain_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
            s_face_plain_dsc.header.w = s_w;
            s_face_plain_dsc.header.h = s_h;
            s_face_plain_dsc.header.stride = s_w * sizeof(uint16_t);
            s_face_plain_dsc.data_size = (size_t)s_w * s_h * sizeof(uint16_t);
            s_face_plain_dsc.data = (const uint8_t *)next;
        }
        s_face_plain_buf = next;
        s_face_plain_ver++;   /* the caller sets its image's source again in this same LVGL pass */
        if (old && old != next) {
            heap_caps_free(old);   /* nothing draws between here and the caller's new source (one task) */
        }
    }
    if (ver) {
        *ver = s_face_plain_ver;
    }
    return s_face_plain_buf ? &s_face_plain_dsc : NULL;
}

void muse_ui_face_plain_set(uint16_t *px)
{
#if CONFIG_MUSE_PLUSH175
    /* 1.0.2: no plain/avatar picture ever replaces the plush
     * character (calls included); drop the hand-over. */
    heap_caps_free(px);
    return;
#endif
    uintptr_t old = atomic_exchange(&s_face_plain_next, px ? (uintptr_t)px : FACE_BG_NONE);
    if (old > FACE_BG_NONE && old != (uintptr_t)px) {
        heap_caps_free((void *)old);   /* never shown */
    }
}

void muse_ui_face_bg_set(uint16_t *px)
{
#if CONFIG_MUSE_PLUSH175
    /* 1.0.2: only the borrowed plush buffer may be the face. An
     * avatar picture or a NULL (back-to-pixel) hand-over is dropped
     * here, so no path can fall back to the pixel theme. */
    if (px != s_face_bg_borrowed) {
        heap_caps_free(px);
        return;
    }
#endif
    uintptr_t old = atomic_exchange(&s_face_bg_next, px ? (uintptr_t)px : FACE_BG_NONE);
#if CONFIG_MUSE_PLUSH175
    if (old > FACE_BG_NONE && old != (uintptr_t)px &&
        (uint16_t *)old != s_face_bg_borrowed) {
#else
    if (old > FACE_BG_NONE && old != (uintptr_t)px) {
#endif
        heap_caps_free((void *)old);   /* never shown */
    }
}
#if CONFIG_MUSE_PLUSH175
void muse_ui_face_bg_borrowed_set(uint16_t *px)
{
    s_face_bg_borrowed = px;
    muse_ui_face_bg_set(px);
}

void muse_ui_face_bg_dirty(void)
{
    atomic_store(&s_face_bg_dirty_rect, -1);
    atomic_fetch_add(&s_face_bg_handed, 1);
    atomic_store(&s_face_bg_dirty, true);
}

void muse_ui_face_bg_dirty_rect(int x1, int y1, int x2, int y2)
{
    if (x2 < x1 || y2 < y1) {
        return;   /* frame identical to the last: nothing to repaint */
    }
    atomic_store(&s_face_bg_dirty_rect,
                 (int64_t)x1 | ((int64_t)y1 << 16) |
                     ((int64_t)x2 << 32) | ((int64_t)y2 << 48));
    atomic_fetch_add(&s_face_bg_handed, 1);
    atomic_store(&s_face_bg_dirty, true);
}

/* 1.0.7: the last handed-over frame has been rendered by LVGL
 * (or dropped while covered), so the decoder may write the
 * borrowed buffer again without tearing the character. */
bool muse_ui_face_bg_presented(void)
{
    return atomic_load(&s_face_bg_presented) >= atomic_load(&s_face_bg_handed);
}

/* LVGL task: a flush finished; if it carried (part of) the
 * awaiting plush rect, LVGL is done reading the borrowed buffer
 * for that frame. A caption/status flush elsewhere does not
 * release it. */
static void on_flush_finish_plush(lv_event_t *e)
{
    if (!s_face_bg_awaiting) {
        return;
    }
    const lv_area_t *a = lv_event_get_param(e);
    if (!a || a->x2 < s_face_bg_awaiting_rect.x1 ||
        a->x1 > s_face_bg_awaiting_rect.x2 ||
        a->y2 < s_face_bg_awaiting_rect.y1 ||
        a->y1 > s_face_bg_awaiting_rect.y2) {
        return;
    }
    atomic_store(&s_face_bg_presented, s_face_bg_awaiting);
    s_face_bg_awaiting = 0;
}

bool muse_ui_face_bg_showing(void)
{
    return s_face_bg_buf && s_face_bg_buf == s_face_bg_borrowed &&
           !s_dark && muse_ui_face_active();   /* replies/calls keep animating */
}

/* LVGL task, from the frame tick: a fresh plush frame landed in the
 * borrowed buffer; invalidate only the character's lower region
 * (muse_plush175.h geometry), and only while it is up -- under a
 * reply page or on another tile the decode is paused anyway, and a
 * stray dirty flag must not repaint the page over it. */
static void face_bg_dirty_sync(void)
{
    if (!atomic_exchange(&s_face_bg_dirty, false)) {
        return;
    }
    if (!s_face_bg || !face_bg_up()) {
        /* Covered/dark: nothing will render this frame, so release
         * the decoder at once instead of stalling it (1.0.7). The
         * next shown frame repaints through the usual paths. */
        atomic_store(&s_face_bg_presented, atomic_load(&s_face_bg_handed));
        s_face_bg_awaiting = 0;
        return;
    }
    /* 1.0.4: lv_obj_invalidate_area takes absolute panel coords, not
     * object-relative -- {0,0,...} never intersected the character
     * at (150,303), so fresh frames were never repainted and the
     * character looked frozen (ning: no reaction). */
    int64_t r = atomic_load(&s_face_bg_dirty_rect);
    lv_area_t a = { MUSE_PLUSH_X, MUSE_PLUSH_Y,
                    MUSE_PLUSH_X + MUSE_PLUSH_FRAME_W - 1,
                    MUSE_PLUSH_Y + MUSE_PLUSH_FRAME_H - 1 };
    if (r >= 0) {   /* 1.0.6: only the pixels that actually changed */
        a.x1 = MUSE_PLUSH_X + (int)(r & 0xFFFF);
        a.y1 = MUSE_PLUSH_Y + (int)((r >> 16) & 0xFFFF);
        a.x2 = MUSE_PLUSH_X + (int)((r >> 32) & 0xFFFF);
        a.y2 = MUSE_PLUSH_Y + (int)((r >> 48) & 0xFFFF);
    }
    s_face_bg_awaiting = atomic_load(&s_face_bg_handed);
    s_face_bg_awaiting_rect = a;
    lv_obj_invalidate_area(s_face_bg, &a);
}

/* WB (ning: idle micro-move stuttered 'move move move hitch'): a fast tick
 * of its own for the plush dirty rect. The 40 ms frame tick left 0..40 ms
 * of uneven latency before a fresh frame was even invalidated (measured 84
 * frames / 10 s, gaps 83..120 ms). 8 ms cuts the wait to 0..8 ms; LVGL's
 * refresh timer (LV_DEF_REFR_PERIOD 8 ms) renders it right after. */
static void face_bg_tick_cb(lv_timer_t *t)
{
    /* WB wb2 power: 8 ms only while the plush face is up; when the
     * screen-off clock (or a cover) is up, slow to 500 ms. The 8 ms
     * timer was waking the CPU ~125 times a second the whole time the
     * dark clock was lit (measured 68 wakeups/s overnight, slept 62%). */
    lv_timer_set_period(t, muse_ui_face_bg_showing() ? 8 : 500);
    face_bg_dirty_sync();
}
#endif

static void on_image_clicked(lv_event_t *e)
{
    (void)e;
#if CONFIG_MUSE_WATCHER_CAMERA
    if (watcher_camera_preview_active()) {
        watcher_camera_preview_toggle();
        return;
    }
#endif
    image_hide_locked();
}

#if CONFIG_MUSE_BOARD_WXM_WG1200 || CONFIG_MUSE_BAMBU175
/* 1.03: the card just went away -- force one whole-frame redraw so no
 * mosaic/ghost of card + caption survives, and make the caption label
 * re-read its text (a still-valid normal caption comes back; an acked
 * push caption was cleared in the session and stays gone). LVGL task. */
static void notify_gone_redraw(void)
{
    s_caption_version ^= 0x80000000u;
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

/* 1.28 (ning): round push card. The card is a 444 px circle on the
 * 466 round panel; text lives in the inscribed band (312 px wide,
 * chord-safe at every line's height), centred. Long text does not
 * push the card off-screen: the message sits in a 264 px viewport
 * and auto-scrolls (ping-pong) when it overflows; tap still
 * dismisses. Short text shrinks the viewport and centres. */
#if CONFIG_MUSE_BAMBU175
/* WBPUSH (2026-12-31): a push card is built twice: the interactive front
 * instance (aliased by the s_notify_* globals) and a non-interactive
 * preview instance that carries the next/previous card's text while the
 * user drags, so the hand-over is seamless (same layout, same pixels). */
typedef struct {
    lv_obj_t *card, *head, *avatar, *name, *sub, *time;
    lv_obj_t *title, *msg_box, *msg, *chips, *btn_ok, *btn_later, *footer;
    lv_obj_t *opt_box;      /* WBPUSH v2: system-choice option rows (hidden on push cards) */
    lv_obj_t *ok_lbl, *later_lbl;   /* 1.43: chip labels (已读/稍后 vs 允许/拒绝) */
    bool is_opt;            /* true while this instance shows a system choice */
    bool is_appr;           /* 1.43: true while this instance shows a pending approval */
} wb_card_parts_t;
static wb_card_parts_t s_wb_card;   /* front card */
static wb_card_parts_t s_wb_back;   /* preview card, visible only mid-swipe */
#endif
static bool wb_front_is_opt(void)
{
#if CONFIG_MUSE_BAMBU175
    return s_wb_card.is_opt;
#else
    return false;
#endif
}
static bool wb_front_is_appr(void)
{
#if CONFIG_MUSE_BAMBU175
    return s_wb_card.is_appr;
#else
    return false;
#endif
}

/* WB (1.0.18): long push bodies read themselves — timer-driven ping-pong
 * (wb_autoscroll_tick), same scheme as badge wb14. The flag marks our own
 * scroll writes; the timer pauses while the finger is down or a swipe runs. */
#define WB_AS_PERIOD_MS 25
#define WB_AS_WAIT_TICKS 36    /* ~0.9 s at each end */
static bool s_as_programmatic;
static lv_timer_t *s_as_timer;
static int s_as_wait;
static int s_as_dir;
static void wb_autoscroll_restart(void)
{
    s_as_dir = 1;
    s_as_wait = WB_AS_WAIT_TICKS;
}

/* 1.0.19: round-screen ceiling. The 1.75 is a 466x466 circle (R = 233): a
 * 340-wide card with 60 px corner radius stays inside it only while
 * sqrt((170-60)^2 + (H/2-60)^2) + 60 <= 233. At H = 364 the farthest
 * pixel sits at 224 (9 px inside the bezel), at 430 it was 250 (> 233,
 * corners cut off by the round panel). Anything taller scrolls inside. */
#define WB_CARD_MAX_H 364
/* The message viewport takes whatever the card can still hold above the
 * chips row, measured live (title may wrap, footer shows only on multi). */
static int32_t wb_card_view_max(wb_card_parts_t *c)
{
    if (!c->card || !c->head || !c->chips) return 116;
    lv_obj_update_layout(c->head);
    lv_obj_update_layout(c->chips);
    int32_t used = 32 + lv_obj_get_height(c->head) + lv_obj_get_height(c->chips);   /* pad_ver 16*2 */
    int nvis = 3;   /* head + msg_box + chips: gaps count every visible child */
    if (c->title && !lv_obj_has_flag(c->title, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_update_layout(c->title);
        used += lv_obj_get_height(c->title);
        nvis++;
    }
    if (c->footer && !lv_obj_has_flag(c->footer, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_update_layout(c->footer);
        used += lv_obj_get_height(c->footer);
        nvis++;
    }
    used += 10 * (nvis - 1);   /* pad_row gaps between visible children */
    int32_t vm = WB_CARD_MAX_H - used;
    return vm < 60 ? 60 : vm;
}

#if !CONFIG_MUSE_BAMBU175
static void notify_scroll_exec(void *obj, int32_t v)
{
    lv_obj_scroll_to_y((lv_obj_t *)obj, v, LV_ANIM_OFF);
}
#endif
/* WB: layout one card's message viewport. On the 1.75 the ping-pong is
 * timer-driven (wb_autoscroll_tick, badge-proven) instead of the old looping
 * anim, which kept scrolling under the user's finger; `animate` only selects
 * the legacy anim path on other boards. */
static void notify_layout_parts_max(lv_obj_t *msg_box, lv_obj_t *msg, bool animate, int32_t view_max)
{
    if (!msg_box || !msg) return;
    lv_obj_set_height(msg_box, LV_SIZE_CONTENT);
    lv_obj_update_layout(msg_box);
    int32_t full = lv_obj_get_height(msg);
    lv_obj_set_height(msg_box, full < view_max ? full : view_max);
#if CONFIG_MUSE_BAMBU175
    (void)animate;
    lv_obj_scroll_to_y(msg_box, 0, LV_ANIM_OFF);
    wb_autoscroll_restart();
#else
    if (full > view_max && animate) {
        int32_t over = full - view_max;
        uint32_t dur = (uint32_t)(over * 45);
        if (dur < 3000) dur = 3000;
        if (dur > 14000) dur = 14000;
        lv_anim_delete(msg_box, NULL);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, msg_box);
        lv_anim_set_values(&a, 0, over);
        lv_anim_set_duration(&a, dur);
        lv_anim_set_delay(&a, 1500);
        lv_anim_set_playback_duration(&a, dur);
        lv_anim_set_playback_delay(&a, 1500);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_exec_cb(&a, notify_scroll_exec);
        lv_anim_start(&a);
    }
#endif
}
static void notify_layout_parts(lv_obj_t *msg_box, lv_obj_t *msg, bool animate)
{
#if CONFIG_MUSE_BAMBU175
    notify_layout_parts_max(msg_box, msg, animate, wb_card_view_max(&s_wb_card));   /* 1.0.18: fill the card */
#else
    notify_layout_parts_max(msg_box, msg, animate, 264);
#endif
}
static void notify_layout(void)
{
    notify_layout_parts(s_notify_msg_box, s_notify_msg, true);
}

#define WB_UNREAD_MAX 5
static char s_unread_title[WB_UNREAD_MAX][96];
static char s_unread_msg[WB_UNREAD_MAX][768];
static bool s_unread_flag[WB_UNREAD_MAX];
static int s_unread_n;
static int s_unread_idx;
static bool s_notify_replay;
static char s_notify_footer_default[40];
static lv_obj_t *s_notify_peek1, *s_notify_peek2;

#if CONFIG_MUSE_BAMBU175
/* WBPUSH v2 (2026-12-31): a card shows either a push (title, message,
 * 知道了/稍后 chips) or a system choice (question in the message area,
 * option rows in opt_box). The choice card sits at stack position 0. */
#define WB_OPT_VIEW_MAX 137   /* three 40 px rows + 2x8 gaps */
static lv_point_t s_opt_press_pt;
static bool s_opt_dragged;
static void on_option_pick(lv_event_t *e);
static void wb_option_close_after_pick(void);

static void wb_card_set_push(wb_card_parts_t *c, int push_idx, int pos, int total, bool live)
{
    if (!c->card) return;
    c->is_opt = false;
    c->is_appr = false;
    if (c->ok_lbl) lv_label_set_text(c->ok_lbl, "\xe5\xb7\xb2\xe8\xaf\xbb");      /* 已读 */
    if (c->later_lbl) lv_label_set_text(c->later_lbl, "\xe7\xa8\x8d\xe5\x90\x8e"); /* 稍后 */
    if (c->btn_later) lv_obj_remove_flag(c->btn_later, LV_OBJ_FLAG_HIDDEN);
    if (c->title) {
        lv_label_set_text(c->title, s_unread_title[push_idx]);
        lv_obj_remove_flag(c->title, LV_OBJ_FLAG_HIDDEN);
    }
    if (c->msg) lv_label_set_text(c->msg, s_unread_msg[push_idx]);
    if (c->chips) {
        lv_obj_remove_flag(c->chips, LV_OBJ_FLAG_HIDDEN);
        if (c->btn_ok) lv_obj_remove_flag(c->btn_ok, LV_OBJ_FLAG_HIDDEN);
        if (c->btn_later) lv_obj_remove_flag(c->btn_later, LV_OBJ_FLAG_HIDDEN);
    }
    if (c->opt_box) lv_obj_add_flag(c->opt_box, LV_OBJ_FLAG_HIDDEN);
    if (c->footer) {
        if (total > 1) {
            lv_obj_remove_flag(c->footer, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text_fmt(c->footer, "%d/%d", pos + 1, total);
        } else {
            lv_obj_add_flag(c->footer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    notify_layout_parts_max(c->msg_box, c->msg, live, wb_card_view_max(c));   /* 1.0.18: fill the card, don't clip */
}

static void wb_card_set_option(wb_card_parts_t *c, const muse_options_t *q, int pos, int total, bool live)
{
    if (!c->card) return;
    c->is_opt = true;
    c->is_appr = false;
    if (c->title) lv_obj_add_flag(c->title, LV_OBJ_FLAG_HIDDEN);
    if (c->chips) lv_obj_add_flag(c->chips, LV_OBJ_FLAG_HIDDEN);
    if (c->footer) {
        if (total > 1) {
            lv_obj_remove_flag(c->footer, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text_fmt(c->footer, "%d/%d", pos + 1, total);
        } else {
            lv_obj_add_flag(c->footer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (c->msg) {
        lv_label_set_text(c->msg, q->question[0] ? q->question : muse_lang_message("Choose an option"));
    }
    notify_layout_parts_max(c->msg_box, c->msg, live, 48);
    if (c->opt_box) {
        lv_obj_clean(c->opt_box);
        lv_obj_remove_flag(c->opt_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_scroll_to_y(c->opt_box, 0, LV_ANIM_OFF);
        for (int i = 0; i < q->count; ++i) {
            lv_obj_t *btn = lv_button_create(c->opt_box);
            lv_obj_remove_style_all(btn);
            lv_obj_set_size(btn, lv_pct(100), LV_SIZE_CONTENT);
            lv_obj_set_style_min_height(btn, 40, 0);
            lv_obj_set_style_pad_ver(btn, 8, 0);
            lv_obj_set_style_pad_hor(btn, 14, 0);
            lv_obj_set_style_radius(btn, 20, 0);
            lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(btn, lv_color_hex(0x251f38), 0);
            lv_obj_set_style_border_color(btn, lv_color_hex(0x6d5da8), 0);
            lv_obj_set_style_border_opa(btn, LV_OPA_70, 0);
            lv_obj_set_style_border_width(btn, 1, 0);
            lv_obj_t *lbl = lv_label_create(btn);
            lv_label_set_text(lbl, q->labels[i]);
            lv_obj_set_width(lbl, lv_pct(100));
            lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(lbl, caption_font(), 0);
            lv_obj_set_style_text_color(lbl, lv_color_hex(0xf2efff), 0);
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_center(lbl);
            lv_obj_remove_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
            if (live) {
                lv_obj_add_event_cb(btn, on_option_pick, LV_EVENT_ALL, (void *)(intptr_t)i);
            } else {
                lv_obj_remove_flag(btn, LV_OBJ_FLAG_CLICKABLE);
            }
        }
        /* Cap the list at three rows: scroll only when it overflows. */
        lv_obj_update_layout(c->opt_box);
        uint32_t n = lv_obj_get_child_count(c->opt_box);
        int content = 0;
        for (uint32_t i = 0; i < n; ++i) content += lv_obj_get_height(lv_obj_get_child(c->opt_box, (int32_t)i));
        if (n > 1) content += 8 * (int)(n - 1);
        int h = content < 40 ? 40 : content;
        if (h > WB_OPT_VIEW_MAX) {
            h = WB_OPT_VIEW_MAX;
            lv_obj_add_flag(c->opt_box, LV_OBJ_FLAG_SCROLLABLE);
        } else {
            lv_obj_remove_flag(c->opt_box, LV_OBJ_FLAG_SCROLLABLE);
        }
        lv_obj_set_height(c->opt_box, h);
    }
}

/* 1.43: a pending approval (allow / deny) shown as a push-style card: the
 * action as the title, the explanation as the message, and the same two
 * symmetric chips relabelled 允许 / 拒绝. */
static void wb_card_set_approval(wb_card_parts_t *c, const muse_approval_t *a, int total, bool live)
{
    if (!c->card) return;
    c->is_opt = false;
    c->is_appr = true;
    if (c->title) {
        lv_label_set_text(c->title, a->title[0] ? a->title : "Muse");
        lv_obj_remove_flag(c->title, LV_OBJ_FLAG_HIDDEN);
    }
    if (c->msg) lv_label_set_text(c->msg, a->body);
    if (c->opt_box) lv_obj_add_flag(c->opt_box, LV_OBJ_FLAG_HIDDEN);
    if (c->chips) {
        /* 1.49: read-only approval card. The gadget credential is scope-gated
         * on the server (daemon and sentinel approval routes both 403), so a
         * 允许/拒绝 tap can never be submitted; the card now carries one
         * 知道了 chip that dismisses it locally (and from the unread pill). */
        lv_obj_remove_flag(c->chips, LV_OBJ_FLAG_HIDDEN);
        if (c->btn_ok) lv_obj_remove_flag(c->btn_ok, LV_OBJ_FLAG_HIDDEN);
        if (c->btn_later) lv_obj_add_flag(c->btn_later, LV_OBJ_FLAG_HIDDEN);
        if (c->ok_lbl) lv_label_set_text(c->ok_lbl, "\xe7\x9f\xa5\xe9\x81\x93\xe4\xba\x86");   /* 知道了 */
    }
    if (c->footer) {
        if (total > 1) {
            lv_obj_remove_flag(c->footer, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text_fmt(c->footer, "%d/%d", 1, total);
        } else {
            lv_obj_add_flag(c->footer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    notify_layout_parts_max(c->msg_box, c->msg, live, wb_card_view_max(c));
}
#endif

/* WB: notification card stack (up to 5). Every push is a card; the stack is
 * drawn as overlapping cards (peeks behind the front one). 知道了 removes the
 * front card (ack); 稍后 marks it unread and moves to the next card; timeout
 * marks all remaining unread. The home chip counts unread cards and reopens
 * the stack at the first unread card. */
static void wb_unread_reopen(void);
static void wb_unread_clear(void);

#if CONFIG_MUSE_BAMBU175
static uint32_t s_opt_dismissed_gen;   /* locally swiped away; hidden until a new question */
/* A pending system choice is stack position 0, so wb_card_total() and the
 * position/push-index converters include it while it is shown. */
EXT_RAM_BSS_ATTR static muse_options_t s_wb_opt_q;  /* PSRAM: never put this struct on the UI task stack */
static bool wb_opt_visible(void)
{
    if (!muse_options_snapshot(&s_wb_opt_q)) return false;
    if (s_wb_opt_q.status != MUSE_OPTIONS_READY) return false;
    if (s_wb_opt_q.generation == s_opt_dismissed_gen) return false;
    return true;
}
/* 1.43: a pending approval is stack position 0 (ahead of a system choice).
 * 1.44: a swipe only collapses the stack; the unread pill brings it back.
 * 1.49: the card is read-only (server refuses device decisions) -- 知道了 or
 * clearing the unread pill dismisses this approval locally, by approval id,
 * and the same approval never pops up again on its own. A new approval (new
 * id) pops again. */
EXT_RAM_BSS_ATTR static muse_approval_t s_wb_appr;   /* PSRAM copy, never on the UI stack */
/* 1.50: the dismissed approval id lives in settings (NVS "appr_done"), so a reboot
 * does not pop the same still-pending approval again; a new id shows normally. */
static void wb_appr_dismiss(const char *id)
{
    if (id && id[0]) muse_settings_set_appr_done(id);
}
static bool wb_appr_visible(void)
{
    if (!muse_approval_snapshot(&s_wb_appr)) return false;
    const char *done = muse_settings_appr_done();
    if (done[0] && !strcmp(done, s_wb_appr.id)) return false;
    return true;
}
static int wb_special_count(void)
{
    return (wb_appr_visible() ? 1 : 0) + (wb_opt_visible() ? 1 : 0);
}
static int wb_opt_pos(void)
{
    return wb_opt_visible() ? (wb_appr_visible() ? 1 : 0) : -1;
}
static int wb_card_total(void)
{
    return s_unread_n + wb_special_count();
}
static int wb_push_pos(int push_idx)
{
    return push_idx + wb_special_count();
}
static int wb_pos_push(int pos)
{
    return pos - wb_special_count();
}
#endif
/* Compile-safe position/push-index converters for the shared (all-board) code. */
static int wb_pos_to_push(int pos)
{
#if CONFIG_MUSE_BAMBU175
    return wb_pos_push(pos);
#else
    return pos;
#endif
}
static int wb_push_to_pos(int push_idx)
{
#if CONFIG_MUSE_BAMBU175
    return wb_push_pos(push_idx);
#else
    return push_idx;
#endif
}

static int wb_unread_count(void)
{
    int k = 0;
    for (int i = 0; i < s_unread_n; i++) {
        if (s_unread_flag[i]) k++;
    }
    return k;
}

static void wb_unread_chip2(void)
{
#if CONFIG_MUSE_BAMBU175
    int n = 0;
    if (!s_notify_active) {
        n = wb_unread_count() + wb_special_count();
    }
    muse_options_ui_set_unread(n, wb_unread_reopen, wb_unread_clear);
#else
    muse_options_ui_set_unread(s_notify_active ? 0 : wb_unread_count(), wb_unread_reopen, wb_unread_clear);
#endif
}

static void wb_peeks_hide(void)
{
    if (s_notify_peek1) lv_obj_add_flag(s_notify_peek1, LV_OBJ_FLAG_HIDDEN);
    if (s_notify_peek2) lv_obj_add_flag(s_notify_peek2, LV_OBJ_FLAG_HIDDEN);
}

static int s_wb_shown_push = -1;   /* 1.43: push index the front card shows (-1: a special card) */
static void wb_unread_show(int idx)
{
#if CONFIG_MUSE_BAMBU175
    int total = wb_card_total();
    if (total <= 0) return;
    if (idx < 0) idx = total - 1;
    if (idx >= total) idx = 0;
    s_unread_idx = idx;
    s_notify_replay = true;
    if (wb_appr_visible() && idx == 0) {
        wb_card_set_approval(&s_wb_card, &s_wb_appr, total, true);
        s_notify_expire_us = 0;   /* an unanswered approval never times out */
        s_wb_shown_push = -1;
    } else if (wb_opt_visible() && idx == wb_opt_pos()) {
        wb_card_set_option(&s_wb_card, &s_wb_opt_q, idx, total, true);
        s_notify_expire_us = 0;   /* an unanswered choice never times out */
        s_wb_shown_push = -1;
    } else {
        int pi = wb_pos_push(idx);
        if (pi < 0) pi = 0;
        if (pi >= s_unread_n) pi = s_unread_n - 1;
        if (pi >= 0) wb_card_set_push(&s_wb_card, pi, idx, total, true);
        s_wb_shown_push = pi;
        if (s_notify_active && s_notify_expire_us == 0) {
            int dur = muse_settings_notify_s();
            if (dur > 0) s_notify_expire_us = esp_timer_get_time() + (int64_t)dur * 1000000LL;
        }
    }
#if CONFIG_MUSE_BOARD_SDGOODS_BADGE
    if (s_notify_scroll) lv_obj_scroll_to_y(s_notify_scroll, 0, LV_ANIM_OFF);
#endif
    if (s_notify_card) {
        lv_obj_update_layout(s_notify_card);
        int cw = lv_obj_get_width(s_notify_card), chh = lv_obj_get_height(s_notify_card);
        int behind = total - 1;
        if (behind > 2) behind = 2;
        for (int k = 0; k < 2; k++) {
            lv_obj_t *pk = k == 0 ? s_notify_peek1 : s_notify_peek2;
            if (!pk) continue;
            if (k < behind) {
                lv_obj_set_size(pk, cw - 22 * (k + 1), chh);
                lv_obj_align_to(pk, s_notify_card, LV_ALIGN_TOP_MID, 0, -9 * (k + 1));
                lv_obj_remove_flag(pk, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(pk, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
#else
    if (s_unread_n <= 0) return;
    if (idx < 0) idx = s_unread_n - 1;
    if (idx >= s_unread_n) idx = 0;
    s_unread_idx = idx;
    s_notify_replay = true;
    if (s_notify_title) lv_label_set_text(s_notify_title, s_unread_title[idx]);
    if (s_notify_msg) lv_label_set_text(s_notify_msg, s_unread_msg[idx]);
#if CONFIG_MUSE_BOARD_SDGOODS_BADGE
    if (s_notify_scroll) lv_obj_scroll_to_y(s_notify_scroll, 0, LV_ANIM_OFF);
#endif
    if (s_notify_footer) {
        if (s_unread_n > 1) {
            lv_obj_remove_flag(s_notify_footer, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text_fmt(s_notify_footer, "%d/%d", idx + 1, s_unread_n);
        } else {
            lv_obj_add_flag(s_notify_footer, LV_OBJ_FLAG_HIDDEN);
        }
    }
#if !CONFIG_MUSE_BOARD_SDGOODS_BADGE
    notify_layout();
#endif
    if (s_notify_card) {
        lv_obj_update_layout(s_notify_card);
        int cw = lv_obj_get_width(s_notify_card), chh = lv_obj_get_height(s_notify_card);
        int behind = s_unread_n - 1;
        if (behind > 2) behind = 2;
        for (int k = 0; k < 2; k++) {
            lv_obj_t *pk = k == 0 ? s_notify_peek1 : s_notify_peek2;
            if (!pk) continue;
            if (k < behind) {
                lv_obj_set_size(pk, cw - 22 * (k + 1), chh);
                lv_obj_align_to(pk, s_notify_card, LV_ALIGN_TOP_MID, 0, -9 * (k + 1));
                lv_obj_remove_flag(pk, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(pk, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
#endif
}

static void wb_card_add(const char *title, const char *msg, bool unread)
{
    if (!title) title = "";
    if (!msg || !msg[0]) return;
    for (int i = 0; i < s_unread_n; i++) {
        if (!strcmp(s_unread_title[i], title) && !strcmp(s_unread_msg[i], msg)) {
            s_unread_flag[i] = s_unread_flag[i] || unread;
            return;
        }
    }
    if (s_unread_n == WB_UNREAD_MAX) {
        for (int j = 0; j < WB_UNREAD_MAX - 1; j++) {
            strlcpy(s_unread_title[j], s_unread_title[j + 1], sizeof(s_unread_title[0]));
            strlcpy(s_unread_msg[j], s_unread_msg[j + 1], sizeof(s_unread_msg[0]));
            s_unread_flag[j] = s_unread_flag[j + 1];
        }
        s_unread_n--;
    }
    strlcpy(s_unread_title[s_unread_n], title, sizeof(s_unread_title[0]));
    strlcpy(s_unread_msg[s_unread_n], msg, sizeof(s_unread_msg[0]));
    s_unread_flag[s_unread_n] = unread;
    s_unread_n++;
    wb_unread_chip2();
}

static void wb_unread_push(const char *title, const char *msg)
{
    wb_card_add(title, msg, true);
}

static void wb_card_remove(int idx)
{
    if (idx < 0) idx = 0;
    if (idx >= s_unread_n) idx = s_unread_n - 1;
    for (int j = idx; j < s_unread_n - 1; j++) {
        strlcpy(s_unread_title[j], s_unread_title[j + 1], sizeof(s_unread_title[0]));
        strlcpy(s_unread_msg[j], s_unread_msg[j + 1], sizeof(s_unread_msg[0]));
        s_unread_flag[j] = s_unread_flag[j + 1];
    }
    if (s_unread_n > 0) s_unread_n--;
}

static void wb_unread_reopen(void)
{
#if CONFIG_MUSE_BAMBU175
    int total = wb_card_total();
    if (!s_notify_card || total <= 0) return;
    int pos = -1;
    if (wb_appr_visible()) {
        pos = 0;   /* a pending approval opens first */
    } else if (wb_opt_visible()) {
        pos = wb_opt_pos();   /* then a pending system choice */
    } else {
        for (int i = 0; i < s_unread_n; i++) {
            if (s_unread_flag[i]) { pos = wb_push_pos(i); break; }
        }
    }
    if (pos < 0) pos = 0;
    if (pos >= total) pos = 0;
    if (s_image_mutex) xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    s_notify_active = true;
    s_notify_pending_show = false;
    s_notify_pending_hide = false;
    int dur = muse_settings_notify_s();
    s_notify_expire_us = dur > 0 ? esp_timer_get_time() + (int64_t)dur * 1000000LL : 0;
    if (s_notify_card) {
        lv_obj_remove_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);   /* show first: hidden cards skip layout */
        lv_obj_move_foreground(s_notify_card);
    }
    wb_unread_show(pos);
    wb_unread_chip2();
    if (s_caption_lbl) lv_obj_add_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN);
    if (s_reply_lbl) lv_obj_add_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
    muse_state_set_asleep(false);
    muse_state_poke();
    alert_start_until(s_notify_expire_us ? s_notify_expire_us : INT64_MAX);
    if (s_image_mutex) xSemaphoreGive(s_image_mutex);
#else
    int idx = -1;
    for (int i = 0; i < s_unread_n; i++) {
        if (s_unread_flag[i]) { idx = i; break; }
    }
    if (idx < 0) idx = 0;
    if (s_unread_n <= 0 || idx >= s_unread_n) return;
    if (s_image_mutex) xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    s_notify_active = true;
    s_notify_pending_show = false;
    s_notify_pending_hide = false;
    int dur = muse_settings_notify_s();
    s_notify_expire_us = dur > 0 ? esp_timer_get_time() + (int64_t)dur * 1000000LL : 0;
    wb_unread_show(idx);
    if (s_notify_card) {
        lv_obj_remove_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_notify_card);
    }
    wb_unread_chip2();
    if (s_caption_lbl) lv_obj_add_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN);
    if (s_reply_lbl) lv_obj_add_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
    muse_state_set_asleep(false);
    muse_state_poke();
    if (s_image_mutex) xSemaphoreGive(s_image_mutex);
#endif
}

static void wb_unread_clear(void)
{
#if CONFIG_MUSE_BAMBU175
    /* Swiping the unread pill away clears pushes AND hides a pending system
     * choice locally (no answer is sent; the question stays pending, and a
     * newer question from the system will show again). */
    bool had_opt = muse_options_snapshot(&s_wb_opt_q) && s_wb_opt_q.status == MUSE_OPTIONS_READY &&
                   s_wb_opt_q.generation != s_opt_dismissed_gen;
    if (had_opt) s_opt_dismissed_gen = s_wb_opt_q.generation;
    bool had_appr = wb_appr_visible();
    if (had_appr) {   /* 1.49: clearing unread dismisses the approval locally (new id pops again) */
        wb_appr_dismiss(s_wb_appr.id);
    }
    bool had_push = s_unread_n > 0;
    if (had_push) {
        s_unread_n = 0;
        s_unread_idx = 0;
        s_notify_replay = false;
        wb_peeks_hide();
    }
    if (had_push || had_opt || had_appr) wb_unread_chip2();
#else
    if (s_unread_n) {
        s_unread_n = 0;
        s_unread_idx = 0;
        s_notify_replay = false;
        wb_peeks_hide();
        wb_unread_chip2();
    }
#endif
}

#if CONFIG_MUSE_BAMBU175
/* WBPUSH (2026-12-31): push-card stack swipe rebuilt.
 * - The front card follows the finger; the rear stack follows with
 *   parallax and rises out from behind as the drag grows.
 * - With 2+ cards a real preview card (s_wb_back) already carries the
 *   target card's text. Past 70 px the front card slides off (192 ms)
 *   while the preview rises into the centre; the front instance is then
 *   handed the same text at the same spot and the preview is dropped:
 *   identical pixels, no blank frame, no fly-in from off-screen.
 * - Short drags ease back; a lone card gives a 30 px rubber band.
 * - One bounded 16 ms timer (no LVGL anim chain in the touch callback);
 *   every interrupt (new touch, timeout, click, new push) settles
 *   through wb_card_anim_cancel() so the card can never stay mid-way. */
#define WB_SWIPE_TRAVEL    420
#define WB_SWIPE_SLOP      10
#define WB_SWIPE_SINGLE    30
#define WB_SWIPE_THRESHOLD 70
#define WB_SWIPE_TICK_MS   16

typedef enum {
    WB_SWIPE_IDLE = 0,
    WB_SWIPE_DRAG,
    WB_SWIPE_OUT,
    WB_SWIPE_BACK
} wb_swipe_state_t;

static wb_swipe_state_t s_wb_state;
static lv_point_t s_wb_press_pt;
static int s_wb_dx;
static int s_wb_dir;        /* -1: finger left (next card), +1: right (previous) */
static int s_wb_target;
static bool s_wb_moved;
static bool s_wb_back_ready;
static lv_timer_t *s_wb_timer;
static int s_wb_from, s_wb_to, s_wb_step, s_wb_steps;

/* WB (1.0.18): long bodies read themselves — slow ping-pong inside the
 * message viewport while the front card sits still; pauses at both ends,
 * while the card is touched/dragged (WB_SWIPE_DRAG) or a swipe runs, and
 * on the system-choice card. */
static void wb_autoscroll_tick(lv_timer_t *t)
{
    (void)t;
    if (!s_notify_active || !s_notify_card ||
        lv_obj_has_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN)) return;
    if (s_wb_state != WB_SWIPE_IDLE || s_wb_card.is_opt || s_wb_card.is_appr) return;
    lv_obj_t *sc = s_wb_card.msg_box;
    if (!sc) return;
    if (lv_obj_get_scroll_top(sc) <= 0 && lv_obj_get_scroll_bottom(sc) <= 0) return;
    if (s_as_wait > 0) { s_as_wait--; return; }
    if (s_as_dir > 0) {
        /* Reading down: content moves UP, i.e. scroll by a negative dy
         * (lv_obj_scroll_by_raw does scroll.y += dy and moves children by dy). */
        if (lv_obj_get_scroll_bottom(sc) <= 0) { s_as_dir = -1; s_as_wait = WB_AS_WAIT_TICKS; return; }
        s_as_programmatic = true;
        lv_obj_scroll_by_bounded(sc, 0, -1, LV_ANIM_OFF);
        s_as_programmatic = false;
    } else {
        if (lv_obj_get_scroll_top(sc) <= 0) { s_as_dir = 1; s_as_wait = WB_AS_WAIT_TICKS; return; }
        s_as_programmatic = true;
        lv_obj_scroll_by_bounded(sc, 0, 1, LV_ANIM_OFF);
        s_as_programmatic = false;
    }
}

static int wb_swipe_abs(int v) { return v < 0 ? -v : v; }
static int wb_swipe_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int wb_swipe_pct(int dx)
{
    int mag = wb_swipe_abs(dx);
    if (mag > 140) mag = 140;
    return mag * 100 / 140;
}
static int wb_swipe_ease_out(int k, int n)
{
    int32_t rest = n - k;
    return (int32_t)((int64_t)(n * n * n - rest * rest * rest) * 1000 / (n * n * n));
}
static void wb_swipe_stop_timer(void)
{
    if (s_wb_timer) { lv_timer_delete(s_wb_timer); s_wb_timer = NULL; }
}
static void wb_swipe_reset_styles(void)
{
    if (s_notify_card) lv_obj_set_style_translate_x(s_notify_card, 0, 0);
    if (s_notify_peek1) lv_obj_set_style_translate_x(s_notify_peek1, 0, 0);
    if (s_notify_peek2) {
        lv_obj_set_style_translate_x(s_notify_peek2, 0, 0);
        lv_obj_set_style_translate_y(s_notify_peek2, 0, 0);
    }
    if (s_wb_back.card) {
        lv_obj_set_style_translate_x(s_wb_back.card, 0, 0);
        lv_obj_set_style_translate_y(s_wb_back.card, 0, 0);
    }
}
static void wb_back_hide(void)
{
    if (s_wb_back.card) lv_obj_add_flag(s_wb_back.card, LV_OBJ_FLAG_HIDDEN);
    s_wb_back_ready = false;
}
/* Interrupt path: drop any running ease and land on a known-good card. */
static void wb_card_anim_cancel(void)
{
    bool was = s_wb_state != WB_SWIPE_IDLE;
    wb_swipe_stop_timer();
    s_wb_state = WB_SWIPE_IDLE;
    s_wb_dx = 0; s_wb_dir = 0; s_wb_target = -1; s_wb_moved = false;
    wb_back_hide();
    wb_swipe_reset_styles();
    if (was && s_notify_card && wb_card_total() > 0) wb_unread_show(s_unread_idx);
}
static void wb_swipe_apply(int dx)
{
    int pct = wb_swipe_pct(dx);
    if (s_notify_card) lv_obj_set_style_translate_x(s_notify_card, dx, 0);
    if (s_notify_peek1) lv_obj_set_style_translate_x(s_notify_peek1, dx * 35 / 100, 0);
    if (s_notify_peek2) {
        lv_obj_set_style_translate_x(s_notify_peek2, dx * 20 / 100, 0);
        lv_obj_set_style_translate_y(s_notify_peek2, 9 * pct / 100, 0);
    }
    if (s_wb_back.card && s_wb_back_ready) {
        lv_obj_set_style_translate_x(s_wb_back.card, dx * 55 / 100, 0);
        lv_obj_set_style_translate_y(s_wb_back.card, -9 + 9 * pct / 100, 0);
    }
}
/* Fill the preview card with the target card (push text or system choice)
 * and pin its layout the same way wb_unread_show() pins the front one. */
static void wb_back_prepare(int target)
{
    int total = wb_card_total();
    if (!s_wb_back.card || target < 0 || target >= total) return;
    if (wb_appr_visible() && target == 0) {
        wb_card_set_approval(&s_wb_back, &s_wb_appr, total, false);
    } else if (wb_opt_visible() && target == wb_opt_pos()) {
        wb_card_set_option(&s_wb_back, &s_wb_opt_q, target, total, false);
    } else {
        int pi = wb_pos_push(target);
        if (pi < 0 || pi >= s_unread_n) return;
        wb_card_set_push(&s_wb_back, pi, target, total, false);
    }
    if (s_wb_back.time && s_notify_time)
        lv_label_set_text(s_wb_back.time, lv_label_get_text(s_notify_time));
    lv_obj_update_layout(s_wb_back.card);
    s_wb_back_ready = true;
}
static void wb_swipe_tick(lv_timer_t *t)
{
    (void)t;
    if (s_wb_state != WB_SWIPE_OUT && s_wb_state != WB_SWIPE_BACK) {
        wb_card_anim_cancel();
        return;
    }
    s_wb_step++;
    int k = s_wb_step, n = s_wb_steps;
    int eased = wb_swipe_ease_out(k, n);
    if (eased > 1000) eased = 1000;
    int from = s_wb_from;
    int dx = from + (int)((int64_t)(s_wb_to - from) * eased / 1000);
    if (k >= n) dx = s_wb_to;
    if (s_wb_state == WB_SWIPE_OUT) {
        /* Front leaves; the preview rises from its stack offset to centre. */
        int start_pct = wb_swipe_pct(from);
        int cur_pct = start_pct + (100 - start_pct) * eased / 1000;
        int remain = 1000 - eased;
        if (s_notify_card) lv_obj_set_style_translate_x(s_notify_card, dx, 0);
        if (s_wb_back.card && s_wb_back_ready) {
            lv_obj_set_style_translate_x(s_wb_back.card, from * 55 / 100 * remain / 1000, 0);
            lv_obj_set_style_translate_y(s_wb_back.card, -9 + 9 * cur_pct / 100, 0);
        }
        if (s_notify_peek1) lv_obj_set_style_translate_x(s_notify_peek1, from * 35 / 100 * remain / 1000, 0);
        if (s_notify_peek2) {
            lv_obj_set_style_translate_x(s_notify_peek2, from * 20 / 100 * remain / 1000, 0);
            lv_obj_set_style_translate_y(s_notify_peek2, 9 * cur_pct / 100, 0);
        }
        if (k < n) return;
        wb_swipe_stop_timer();
        s_wb_state = WB_SWIPE_IDLE;
        s_wb_dx = 0;
        int target = s_wb_target;
        int total = wb_card_total();
        wb_swipe_reset_styles();
        if (target < 0) {
            /* Lone system-choice/approval card swiped off: collapse the stack;
             * the question stays pending and the unread pill comes back
             * (1.44: an approval stays in the pill and reopens at position 0). */
            s_wb_shown_push = -1;
            wb_back_hide();
            s_wb_target = -1;
            s_wb_dir = 0;
            s_notify_active = false;
            s_notify_expire_us = 0;
            s_notify_pending_show = false;
            s_notify_pending_hide = false;
            s_notify_replay = false;
            if (s_notify_card) lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
            wb_peeks_hide();
            atomic_store(&s_alert_on, false);
            wb_unread_chip2();
            notify_gone_redraw();
            return;
        }
        if (target >= total) target = s_unread_idx;
        if (target >= total) target = 0;
        /* The preview already shows `target` at centre; the front card
         * takes the same content at the same spot, then the preview is
         * dropped. One frame, identical pixels. */
        wb_unread_show(target);
        wb_back_hide();
        s_wb_target = -1;
        s_wb_dir = 0;
        wb_unread_chip2();
        ESP_LOGI(TAG, "push swipe: %d/%d", s_unread_idx + 1, wb_card_total());
        return;
    }
    /* WB_SWIPE_BACK: ease home. */
    int pct = wb_swipe_pct(dx);
    if (s_notify_card) lv_obj_set_style_translate_x(s_notify_card, dx, 0);
    if (s_wb_back.card && s_wb_back_ready) {
        lv_obj_set_style_translate_x(s_wb_back.card, dx * 55 / 100, 0);
        lv_obj_set_style_translate_y(s_wb_back.card, -9 + 9 * pct / 100, 0);
    }
    if (s_notify_peek2) {
        lv_obj_set_style_translate_x(s_notify_peek2, dx * 20 / 100, 0);
        lv_obj_set_style_translate_y(s_notify_peek2, 9 * pct / 100, 0);
    }
    if (k < n) return;
    wb_swipe_stop_timer();
    s_wb_state = WB_SWIPE_IDLE;
    s_wb_dx = 0; s_wb_target = -1; s_wb_dir = 0;
    wb_back_hide();
    wb_swipe_reset_styles();
    if (wb_card_total() > 0) wb_unread_show(s_unread_idx);
}
static void wb_swipe_start(wb_swipe_state_t st, int from, int to, int steps)
{
    wb_swipe_stop_timer();
    s_wb_state = st;
    s_wb_from = from; s_wb_to = to;
    s_wb_step = 0; s_wb_steps = steps;
    s_wb_timer = lv_timer_create(wb_swipe_tick, WB_SWIPE_TICK_MS, NULL);
}
static void on_notify_pressed(lv_event_t *e)
{
    lv_indev_t *in = lv_event_get_indev(e);
    if (s_wb_state != WB_SWIPE_IDLE) wb_card_anim_cancel();   /* settle first */
    s_wb_state = WB_SWIPE_DRAG;
    s_wb_dx = 0; s_wb_dir = 0; s_wb_target = -1; s_wb_moved = false;
    if (in) lv_indev_get_point(in, &s_wb_press_pt);
}
static void on_notify_pressing(lv_event_t *e)
{
    if (s_wb_state != WB_SWIPE_DRAG) return;
    int total = wb_card_total();
    if (total <= 0) return;
    lv_indev_t *in = lv_event_get_indev(e);
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int dx = p.x - s_wb_press_pt.x, dy = p.y - s_wb_press_pt.y;
    int adx = wb_swipe_abs(dx), ady = wb_swipe_abs(dy);
    if (!s_wb_moved) {
        if (adx < WB_SWIPE_SLOP || adx <= ady) return;   /* wait for a clear horizontal intent */
        s_wb_moved = true;
        s_wb_dir = dx < 0 ? -1 : 1;
        if (total > 1) {
            s_wb_target = (s_unread_idx + (s_wb_dir < 0 ? 1 : total - 1)) % total;
            /* Show before laying out: LVGL skips hidden widgets. */
            if (s_wb_back.card) lv_obj_remove_flag(s_wb_back.card, LV_OBJ_FLAG_HIDDEN);
            wb_back_prepare(s_wb_target);
            if (s_notify_peek1) lv_obj_add_flag(s_notify_peek1, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (total > 1) {
        int dir = dx < 0 ? -1 : 1;
        if (dir != s_wb_dir) {        /* reversed mid-drag: retarget the preview */
            s_wb_dir = dir;
            s_wb_target = (s_unread_idx + (dir < 0 ? 1 : total - 1)) % total;
            wb_back_prepare(s_wb_target);
        }
    }
    if (total > 1 || wb_opt_visible() || wb_appr_visible()) {
        /* Multi-card swipe, or the lone option/approval card sliding off to collapse. */
        dx = wb_swipe_clamp(dx, -WB_SWIPE_TRAVEL, WB_SWIPE_TRAVEL);
    } else {
        dx = wb_swipe_clamp(dx, -WB_SWIPE_SINGLE, WB_SWIPE_SINGLE);
    }
    s_wb_dx = dx;
    wb_swipe_apply(dx);
}
static void on_notify_released(lv_event_t *e)
{
    (void)e;
    if (s_wb_state != WB_SWIPE_DRAG) return;
    if (!s_wb_moved) {           /* plain tap: nothing to animate */
        s_wb_state = WB_SWIPE_IDLE;
        s_wb_dx = 0;
        return;
    }
    int dx = s_wb_dx;
    int total = wb_card_total();
    if (total > 1 && s_wb_target >= 0 && wb_swipe_abs(dx) >= WB_SWIPE_THRESHOLD) {
        wb_swipe_start(WB_SWIPE_OUT, dx, s_wb_dir < 0 ? -WB_SWIPE_TRAVEL : WB_SWIPE_TRAVEL, 12);
    } else if (total == 1 && (s_wb_card.is_opt || s_wb_card.is_appr) && wb_swipe_abs(dx) >= WB_SWIPE_THRESHOLD) {
        s_wb_target = -1;        /* slide the lone choice/approval card off (collapse, keep pending) */
        wb_swipe_start(WB_SWIPE_OUT, dx, s_wb_dir < 0 ? -WB_SWIPE_TRAVEL : WB_SWIPE_TRAVEL, 12);
    } else {
        wb_swipe_start(WB_SWIPE_BACK, dx, 0, 9);
    }
}

/* WBPUSH v2: an option row on the live choice card. */
static void on_option_pick(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_CLICKED) return;
    lv_indev_t *input = lv_event_get_indev(e);
    if (code == LV_EVENT_PRESSED) {
        s_opt_dragged = false;
        if (input) lv_indev_get_point(input, &s_opt_press_pt);
        return;
    }
    if (code == LV_EVENT_PRESSING && input) {
        lv_point_t pt;
        lv_indev_get_point(input, &pt);
        int dx = pt.x - s_opt_press_pt.x, dy = pt.y - s_opt_press_pt.y;
        if (dx * dx + dy * dy > 100) s_opt_dragged = true;
        return;
    }
    if (code != LV_EVENT_CLICKED || s_opt_dragged) return;
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!muse_options_snapshot(&s_wb_opt_q) || s_wb_opt_q.status != MUSE_OPTIONS_READY) return;
    if (idx < 0 || idx >= s_wb_opt_q.count) return;
    if (muse_options_request(s_wb_opt_q.generation, idx)) wb_option_close_after_pick();
}

static void wb_option_close_after_pick(void)
{
    wb_card_anim_cancel();
    if (s_image_mutex) xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    if (s_notify_active) {
        s_notify_active = false;
        s_notify_expire_us = 0;
        s_notify_pending_show = false;
        s_notify_pending_hide = false;
        s_notify_replay = false;
        if (s_notify_card) lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
        wb_peeks_hide();
        atomic_store(&s_alert_on, false);
        wb_unread_chip2();
    }
    if (s_image_mutex) xSemaphoreGive(s_image_mutex);
    notify_gone_redraw();
}

/* WBPUSH v2: keep the card stack in sync with the system question. A new
 * READY question pops up as the first card when the face can show it (the
 * old picker's auto-expand); content refreshes keep the card current; a
 * question answered elsewhere (or gone stale) leaves the stack consistent. */
static uint32_t s_opt_seen_gen;
static uint32_t s_opt_revision_seen;
static bool s_opt_was_vis;

/* 1.43: open the card stack for a new approval or system choice (the old
 * auto-expand, shared by both). */
static void wb_stack_popup(void)
{
    if (s_image_mutex) xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    s_notify_active = true;
    s_notify_pending_show = false;
    s_notify_pending_hide = false;
    s_notify_expire_us = 0;
    if (s_notify_card) {
        lv_obj_remove_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_notify_card);
    }
    wb_unread_show(0);
    wb_unread_chip2();
    if (s_caption_lbl) lv_obj_add_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN);
    if (s_reply_lbl) lv_obj_add_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
    muse_state_set_asleep(false);
    muse_state_poke();
    alert_start_until(INT64_MAX);
    if (s_image_mutex) xSemaphoreGive(s_image_mutex);
}

/* 1.43: an approval / choice card appeared or vanished while the stack is on
 * screen: keep the push that was being read, else show the new front card,
 * else close the stack. */
static void wb_stack_resettle(void)
{
    wb_swipe_stop_timer();
    s_wb_state = WB_SWIPE_IDLE;
    s_wb_dx = 0; s_wb_dir = 0; s_wb_target = -1; s_wb_moved = false;
    wb_back_hide();
    wb_swipe_reset_styles();
    if (s_wb_shown_push >= 0 && s_wb_shown_push < s_unread_n) {
        wb_unread_show(wb_push_pos(s_wb_shown_push));
    } else if (wb_card_total() > 0) {
        wb_unread_show(0);
    } else {
        s_wb_shown_push = -1;
        s_notify_active = false;
        s_notify_expire_us = 0;
        s_notify_pending_show = false;
        s_notify_pending_hide = false;
        s_notify_replay = false;
        lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
        wb_peeks_hide();
        atomic_store(&s_alert_on, false);
        wb_unread_chip2();
        notify_gone_redraw();
    }
}

static void wb_options_tick(bool available)
{
    if (!s_notify_card) return;
    bool have = muse_options_snapshot(&s_wb_opt_q);
    uint32_t gen = have ? s_wb_opt_q.generation : 0;
    uint32_t rev = have ? s_wb_opt_q.revision : 0;
    bool ready = have && s_wb_opt_q.status == MUSE_OPTIONS_READY;
    bool vis = ready && gen != s_opt_dismissed_gen;

    /* New question: present it once the face is free to show it. */
    if (vis && gen != s_opt_seen_gen && available) {
        s_opt_seen_gen = gen;
        s_opt_revision_seen = rev;
        if (!s_notify_active) {
            wb_stack_popup();
        }
    }
    /* Same question, new revision (question text, selection state...). */
    if (vis && gen == s_opt_seen_gen && rev != s_opt_revision_seen) {
        s_opt_revision_seen = rev;
        if (s_notify_active && s_wb_card.is_opt && s_wb_state == WB_SWIPE_IDLE) {
            wb_unread_show(s_unread_idx);
        }
    }
    /* The option card appeared or vanished while the stack is on screen. */
    if (vis != s_opt_was_vis) {
        s_opt_was_vis = vis;
        wb_unread_chip2();
        if (s_notify_active && s_notify_card) {
            wb_stack_resettle();
        }
    }
}

/* 1.43: keep the stack in sync with a pending approval (approvals.snapshot).
 * A new approval opens the stack at position 0 (ahead of choices/pushes);
 * one answered here or elsewhere leaves like a choice card did. */
static char s_appr_seen_id[MUSE_APPROVAL_ID_MAX];
static bool s_appr_was_vis;
static void wb_approval_tick(bool available)
{
    if (!s_notify_card) return;
    bool vis = wb_appr_visible();
    if (vis && strcmp(s_appr_seen_id, s_wb_appr.id) != 0) {
        strlcpy(s_appr_seen_id, s_wb_appr.id, sizeof(s_appr_seen_id));
        if (available && !s_notify_active) {
            wb_stack_popup();
        } else if (s_notify_active && s_wb_card.is_appr && s_wb_state == WB_SWIPE_IDLE) {
            wb_unread_show(s_unread_idx);
        }
    }
    if (vis != s_appr_was_vis) {
        s_appr_was_vis = vis;
        wb_unread_chip2();
        if (s_notify_active && s_notify_card) {
            wb_stack_resettle();
        }
    }
}
#else
/* Non-BAMBU boards keep the wb10 single-card swipe. */
static lv_point_t s_notify_press_pt;
static bool s_notify_dragged;
static int s_notify_dx;
static lv_timer_t *s_notify_anim_timer;
static int s_notify_anim_from, s_notify_anim_to, s_notify_anim_step, s_notify_anim_steps;
static int s_notify_anim_target;
static int s_notify_anim_dir;

static void wb_card_translate(int dx)
{
    if (s_notify_card) lv_obj_set_style_translate_x(s_notify_card, dx, 0);
    if (s_notify_peek1) lv_obj_set_style_translate_x(s_notify_peek1, dx / 3, 0);
    if (s_notify_peek2) lv_obj_set_style_translate_x(s_notify_peek2, dx / 5, 0);
}
static void wb_card_anim_cancel(void)
{
    if (s_notify_anim_timer) { lv_timer_delete(s_notify_anim_timer); s_notify_anim_timer = NULL; }
    s_notify_anim_target = -1;
    s_notify_dx = 0;
    wb_card_translate(0);
}
static void wb_card_anim_tick(lv_timer_t *t)
{
    (void)t;
    s_notify_anim_step++;
    int n = s_notify_anim_steps;
    int32_t k = s_notify_anim_step;
    int32_t eased = (int32_t)((int64_t)(n * n * n - (n - k) * (n - k) * (n - k)) * 1000 / (n * n * n));
    int dx = s_notify_anim_from + (int)((int64_t)(s_notify_anim_to - s_notify_anim_from) * eased / 1000);
    wb_card_translate(dx);
    if (s_notify_anim_step < n) return;
    if (s_notify_anim_target >= 0) {
        int target = s_notify_anim_target;
        s_notify_anim_target = -2;
        wb_unread_show(target);
        s_notify_anim_from = -s_notify_anim_dir * 466;
        s_notify_anim_to = 0;
        s_notify_anim_step = 0;
        wb_card_translate(s_notify_anim_from);
        return;
    }
    lv_timer_delete(s_notify_anim_timer);
    s_notify_anim_timer = NULL;
    s_notify_dx = 0;
    wb_card_translate(0);
    ESP_LOGI(TAG, "wb10 card swipe done idx=%d/%d", s_unread_idx + 1, s_unread_n);
}
static void wb_card_anim_start(int from, int to, int target, int dir)
{
    if (s_notify_anim_timer) { lv_timer_delete(s_notify_anim_timer); s_notify_anim_timer = NULL; }
    s_notify_anim_from = from; s_notify_anim_to = to;
    s_notify_anim_target = target; s_notify_anim_dir = dir;
    s_notify_anim_step = 0; s_notify_anim_steps = 8;
    s_notify_anim_timer = lv_timer_create(wb_card_anim_tick, 16, NULL);
}
static void on_notify_pressed(lv_event_t *e)
{
    lv_indev_t *in = lv_event_get_indev(e);
    s_notify_dragged = false;
    s_notify_dx = 0;
    wb_card_anim_cancel();
    if (in) lv_indev_get_point(in, &s_notify_press_pt);
}
static void on_notify_pressing(lv_event_t *e)
{
    if (s_unread_n <= 1) return;
    lv_indev_t *in = lv_event_get_indev(e);
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int dx = p.x - s_notify_press_pt.x, dy = p.y - s_notify_press_pt.y;
    if ((dx < 0 ? -dx : dx) <= (dy < 0 ? -dy : dy)) return;
    if (dx > 466) dx = 466;
    if (dx < -466) dx = -466;
    s_notify_dx = dx;
    if (dx > 10 || dx < -10) s_notify_dragged = true;
    wb_card_translate(dx);
}
static void on_notify_released(lv_event_t *e)
{
    (void)e;
    if (s_unread_n <= 1 || !s_notify_dragged) { wb_card_translate(0); s_notify_dx = 0; return; }
    int dx = s_notify_dx;
    if (dx <= -70) {
        wb_card_anim_start(dx, -466, s_unread_idx + 1, -1);
    } else if (dx >= 70) {
        wb_card_anim_start(dx, 466, s_unread_idx - 1, 1);
    } else {
        wb_card_anim_start(dx, 0, -1, 0);
    }
    s_notify_dragged = false;
}
#endif

/* 稍后: mark this card unread; move to the next card, or close when none left. */
static void on_notify_later(lv_event_t *e)
{
    (void)e;
    wb_card_anim_cancel();
    if (!s_image_mutex) return;
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    if (!s_notify_active) {
        xSemaphoreGive(s_image_mutex);
        return;
    }
#if CONFIG_MUSE_BAMBU175
    if (wb_front_is_appr()) {   /* 1.49: the approval card's only chip is 知道了 */
        xSemaphoreGive(s_image_mutex);
        return;
    }
#endif
    if (wb_front_is_opt()) {   /* the choice card has no 稍后 chip */
        xSemaphoreGive(s_image_mutex);
        return;
    }
    if (s_unread_n > 0) {
        int idx = wb_pos_to_push(s_unread_idx);
        if (idx < 0) idx = 0;
        if (idx >= s_unread_n) idx = s_unread_n - 1;
        s_unread_flag[idx] = true;
        int next = -1;
        for (int k = 1; k < s_unread_n; k++) {
            int j = (idx + k) % s_unread_n;
            if (!s_unread_flag[j]) { next = j; break; }
        }
        if (next >= 0) {
            int dur = muse_settings_notify_s();
            s_notify_expire_us = dur > 0 ? esp_timer_get_time() + (int64_t)dur * 1000000LL : 0;
            wb_unread_show(wb_push_to_pos(next));
            wb_unread_chip2();
            xSemaphoreGive(s_image_mutex);
            return;
        }
    }
    s_notify_active = false;
    s_notify_expire_us = 0;
    s_notify_pending_show = false;
    s_notify_pending_hide = false;
    s_notify_replay = false;
    if (s_notify_card) lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
    wb_peeks_hide();
#if CONFIG_MUSE_BAMBU175
    atomic_store(&s_alert_on, false);
#endif
    wb_unread_chip2();
    xSemaphoreGive(s_image_mutex);
    notify_gone_redraw();
}

static void on_notify_clicked(lv_event_t *e)
{
    (void)e;
    wb_card_anim_cancel();
#if CONFIG_MUSE_BAMBU175
    atomic_store(&s_alert_on, false);   /* confirmed: stop chirping */
#endif
    if (!s_image_mutex) return;
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    if (!s_notify_active) {
        xSemaphoreGive(s_image_mutex);
        return;
    }
#if CONFIG_MUSE_BAMBU175
    if (wb_front_is_appr()) {   /* 1.49: 知道了 -- dismiss this approval locally, then next card / close */
        wb_card_anim_cancel();
        if (wb_appr_visible()) {
            wb_appr_dismiss(s_wb_appr.id);
        }
        wb_stack_resettle();
        xSemaphoreGive(s_image_mutex);
        notify_gone_redraw();
        return;
    }
#endif
    if (wb_front_is_opt()) {   /* the choice card has no 知道了 chip */
        xSemaphoreGive(s_image_mutex);
        return;
    }
    if (s_unread_n > 0) {
        int pi = wb_pos_to_push(s_unread_idx);
        if (pi < 0) pi = 0;
        if (pi >= s_unread_n) pi = s_unread_n - 1;
        wb_card_remove(pi);
    }
    /* 1.0.27: reverting 1.0.24 — 已读 removes the shown card and jumps to the
     * next fresh card; only when none is left does the stack close to home. */
    {
        int next = -1;
        for (int i = 0; i < s_unread_n; i++) {
            if (!s_unread_flag[i]) { next = i; break; }
        }
        if (next >= 0) {
            /* more fresh cards: keep the stack up, show the next one */
            int dur = muse_settings_notify_s();
            s_notify_expire_us = dur > 0 ? esp_timer_get_time() + (int64_t)dur * 1000000LL : 0;
            wb_unread_show(wb_push_to_pos(next));
            wb_unread_chip2();
            xSemaphoreGive(s_image_mutex);
#if CONFIG_MUSE_BAMBU175
            muse_hatch_push_ack();
#endif
            return;
        }
    }
    s_notify_active = false;
    s_notify_expire_us = 0;
    s_notify_pending_show = false;
    s_notify_pending_hide = false;
    s_notify_replay = false;
    if (s_notify_card) lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
    wb_peeks_hide();
    wb_unread_chip2();
    xSemaphoreGive(s_image_mutex);
#if CONFIG_MUSE_BOARD_SDGOODS_BADGE
    ESP_LOGI(TAG, "0.19 push card hidden: close button after %.1f s",
             s_notify_shown_us ? (esp_timer_get_time() - s_notify_shown_us) / 1e6 : -1.0);
#endif
    notify_gone_redraw();
#if CONFIG_MUSE_BAMBU175
    muse_hatch_push_ack();
#endif
}

#if CONFIG_MUSE_BAMBU175
/* WBPUSH: one builder for the interactive front card and the
 * non-interactive preview card, so geometry, colours and typography
 * match pixel for pixel during the hand-over. */
static void wb_notify_card_build(wb_card_parts_t *c, bool interactive)
{
    lv_obj_t *card = c->card;

    c->head = lv_obj_create(card);
    lv_obj_remove_style_all(c->head);
    lv_obj_set_size(c->head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c->head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c->head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c->head, 10, 0);
    lv_obj_remove_flag(c->head, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(c->head, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c->head, LV_OBJ_FLAG_EVENT_BUBBLE);
    c->avatar = lv_image_create(c->head);
    lv_image_set_src(c->avatar, &muse_notify_avatar_small);   /* 1.0.19: 60x60, compact header */
    lv_obj_remove_flag(c->avatar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *namecol = lv_obj_create(c->head);
    lv_obj_remove_style_all(namecol);
    lv_obj_set_size(namecol, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(namecol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(namecol, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(namecol, 2, 0);
    lv_obj_set_flex_grow(namecol, 1);
    lv_obj_remove_flag(namecol, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(namecol, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(namecol, LV_OBJ_FLAG_EVENT_BUBBLE);
    c->name = make_label(namecol, &lv_font_montserrat_20, 0xffffff);
    lv_label_set_text(c->name, "Muse");
    lv_obj_remove_flag(c->name, LV_OBJ_FLAG_CLICKABLE);
    c->sub = make_label(namecol, caption_font(), 0x7c7696);
    lv_label_set_text(c->sub, "\xe7\x8e\xb0\xe5\x9c\xa8");   /* now */
    lv_obj_remove_flag(c->sub, LV_OBJ_FLAG_CLICKABLE);
    c->time = make_label(c->head, &lv_font_montserrat_20, 0x7c7696);
    lv_label_set_text(c->time, "--:--");
    lv_obj_remove_flag(c->time, LV_OBJ_FLAG_CLICKABLE);

    c->title = make_label(card, caption_font(), 0xffffff);
    lv_obj_set_width(c->title, lv_pct(100));
    lv_obj_set_style_text_align(c->title, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(c->title, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(c->title, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(c->title, "Muse \xe9\x80\x9a\xe7\x9f\xa5");

    c->msg_box = lv_obj_create(card);
    lv_obj_remove_style_all(c->msg_box);
    lv_obj_set_width(c->msg_box, lv_pct(100));
    lv_obj_set_style_pad_all(c->msg_box, 0, 0);
    /* 1.0.18: clickable + vertical-only scroll so a finger drag on the body
     * scrolls it by hand (the press must land here, not bubble to the card,
     * or LVGL finds no scrollable target and vertical drags do nothing). */
    lv_obj_add_flag(c->msg_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(c->msg_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(c->msg_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_flag(c->msg_box, LV_OBJ_FLAG_EVENT_BUBBLE);
    c->msg = make_label(c->msg_box, caption_font(), 0xb4b0c8);
    lv_obj_set_width(c->msg, lv_pct(100));
    lv_obj_set_style_text_align(c->msg, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_line_space(c->msg, 4, 0);
    lv_label_set_long_mode(c->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(c->msg, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(c->msg, "");

    /* chips: 已读 + 稍后, symmetric 143x44 pair. 1.0.19 palette: both in the
     * card's violet family — 已读 soft lavender fill, 稍后 muted violet
     * surface with a thin lavender rim (same weight, no clashing navy). */
    c->chips = lv_obj_create(card);
    lv_obj_remove_style_all(c->chips);
    lv_obj_set_size(c->chips, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c->chips, LV_FLEX_FLOW_ROW);
    /* 1.0.20: card content box is 340 - 2*22 pad - 2*2 border = 292 px, so the
     * two chips are 140 (+10 gap = 290) and centred: old 143+10+143=296
     * overflowed the content box and the right edge of 稍后 was clipped. */
    lv_obj_set_flex_align(c->chips, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c->chips, 10, 0);
    lv_obj_remove_flag(c->chips, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(c->chips, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c->chips, LV_OBJ_FLAG_EVENT_BUBBLE);
    c->btn_ok = lv_button_create(c->chips);
    lv_obj_remove_style_all(c->btn_ok);
    lv_obj_set_size(c->btn_ok, 140, 44);   /* 1.0.20: 140+10+140 = 290 <= content box 292 */
    lv_obj_set_style_radius(c->btn_ok, 22, 0);
    lv_obj_set_style_bg_opa(c->btn_ok, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c->btn_ok, lv_color_hex(0xb8a1ff), 0);
    c->ok_lbl = make_label(c->btn_ok, caption_font(), 0x1a1230);
    lv_label_set_text(c->ok_lbl, "\xe5\xb7\xb2\xe8\xaf\xbb");   /* 1.0.18: 已读 */
    lv_obj_center(c->ok_lbl);
    lv_obj_remove_flag(c->ok_lbl, LV_OBJ_FLAG_CLICKABLE);
    c->btn_later = lv_button_create(c->chips);
    lv_obj_remove_style_all(c->btn_later);
    lv_obj_set_size(c->btn_later, 140, 44);   /* 1.0.20: symmetric to btn_ok */
    lv_obj_set_style_radius(c->btn_later, 22, 0);
    lv_obj_set_style_bg_opa(c->btn_later, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c->btn_later, lv_color_hex(0x332a52), 0);
    lv_obj_set_style_border_color(c->btn_later, lv_color_hex(0x5a4b92), 0);
    lv_obj_set_style_border_opa(c->btn_later, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c->btn_later, 1, 0);
    c->later_lbl = make_label(c->btn_later, caption_font(), 0xe2dbff);
    lv_label_set_text(c->later_lbl, "\xe7\xa8\x8d\xe5\x90\x8e");   /* later */
    lv_obj_center(c->later_lbl);
    lv_obj_remove_flag(c->later_lbl, LV_OBJ_FLAG_CLICKABLE);

    /* WBPUSH v2: option rows for a system choice card; hidden on pushes. */
    c->opt_box = lv_obj_create(card);
    lv_obj_remove_style_all(c->opt_box);
    lv_obj_set_width(c->opt_box, lv_pct(100));
    lv_obj_set_height(c->opt_box, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c->opt_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c->opt_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(c->opt_box, 8, 0);
    lv_obj_set_scroll_dir(c->opt_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(c->opt_box, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(c->opt_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(c->opt_box, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_remove_flag(c->opt_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c->opt_box, LV_OBJ_FLAG_HIDDEN);

    c->footer = make_label(card, caption_font(), 0x686082);
    lv_label_set_text(c->footer, "");
    lv_obj_remove_flag(c->footer, LV_OBJ_FLAG_CLICKABLE);

    if (interactive) {
        lv_obj_add_event_cb(c->btn_ok, on_notify_clicked, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(c->btn_later, on_notify_later, LV_EVENT_PRESSED, NULL);
    } else {
        lv_obj_remove_flag(c->btn_ok, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(c->btn_later, LV_OBJ_FLAG_CLICKABLE);
    }
}

static lv_obj_t *wb_notify_card_new(wb_card_parts_t *c, bool interactive)
{
    memset(c, 0, sizeof(*c));
    lv_obj_t *card = lv_obj_create(lv_layer_top());
    c->card = card;
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 340, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(card, WB_CARD_MAX_H, 0);
    lv_obj_set_style_radius(card, 60, 0);
    lv_obj_set_style_pad_ver(card, 16, 0);   /* 1.0.19: 18->16, tighter short card */
    lv_obj_set_style_pad_hor(card, 22, 0);
    lv_obj_set_style_pad_row(card, 10, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(card);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x16141f), 0);
    /* WBPUSH: visible 2 px lavender hairline (was 1 px at 10 % white)
     * so the card reads as a message rather than a dark patch. */
    lv_obj_set_style_border_color(card, lv_color_hex(0x9d8ae6), 0);
    lv_obj_set_style_border_opa(card, LV_OPA_60, 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
    if (interactive) {
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        /* WB: no tap-to-close any more (知道了 / 稍后 are the only ways out);
         * horizontal swipe walks through unread. */
        lv_obj_add_event_cb(card, on_notify_pressed, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(card, on_notify_pressing, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(card, on_notify_released, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(card, on_notify_released, LV_EVENT_PRESS_LOST, NULL);
    } else {
        lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE);
    }
    wb_notify_card_build(c, interactive);
    return card;
}
#endif

static void notify_sync(void)
{
    if (!s_image_mutex || !s_notify_card) return;
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    if (s_notify_pending_hide) {
#if CONFIG_MUSE_BAMBU175
        atomic_store(&s_alert_on, false);
#endif
        s_notify_pending_hide = false;
        wb_card_anim_cancel();   /* WBPUSH: never leave a swipe half-way under a hide */
        bool was_active = s_notify_active;
        s_notify_active = false;
        s_notify_expire_us = 0;
        lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
        if (was_active) notify_gone_redraw();
    }
    if (s_notify_pending_show) {
        wb_card_anim_cancel();
        s_notify_pending_show = false;
        s_notify_active = true;
        if (s_unread_n > 0) wb_unread_show(wb_push_to_pos(s_unread_n - 1));
        wb_unread_chip2();
        wb_unread_chip2();
#if CONFIG_MUSE_BAMBU175
        if (s_notify_time) {
            struct tm tm;
            if (muse_clock_local(&tm)) {
                lv_label_set_text_fmt(s_notify_time, "%02d:%02d", tm.tm_hour, tm.tm_min);
            }
        }
#endif
        /* v37: raise over the sleep cover / passcode screens (made
         * after this card on the top layer): a push that wakes the
         * screen must not stay buried under the dark cover. */
        lv_obj_remove_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_notify_card);
        /* 1.03: no same-text caption under the card (mosaic source). */
        if (s_caption_lbl) lv_obj_add_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN);
        if (s_reply_lbl) lv_obj_add_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
        muse_state_set_asleep(false);
        muse_state_poke();
    }
    bool expired = false;
#if CONFIG_MUSE_BAMBU175 && CONFIG_MUSE_LINGTTS175
    /* 1.08: a long push (>30 s of speech) was cut off by its own
     * card expiry ack. While local TTS is still speaking the push,
     * roll the expiry forward; it expires 5 s after speech ends. */
    if (s_notify_active && s_notify_expire_us > 0 &&
        esp_timer_get_time() >= s_notify_expire_us &&
        muse_lingtts175_speaking()) {
        s_notify_expire_us = esp_timer_get_time() + 5000000LL;
        /* The chirps follow the rolled expiry: quiet while the push
         * is read aloud, sounding again after it if the card is
         * still up (alert_task). */
        atomic_store(&s_alert_chirp_until_us, s_notify_expire_us);
    }
#endif
    if (muse_notify_expired(s_notify_active, s_notify_expire_us, esp_timer_get_time())) {
#if CONFIG_MUSE_BAMBU175
        atomic_store(&s_alert_on, false);
#endif
        wb_card_anim_cancel();
        s_notify_active = false;
        s_notify_expire_us = 0;
        lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < s_unread_n; i++) s_unread_flag[i] = true;
        s_notify_replay = false;
        wb_peeks_hide();
        wb_unread_chip2();
        notify_gone_redraw();   /* 1.03: whole frame, no ghost; caption may return */
        expired = true;
    }
    xSemaphoreGive(s_image_mutex);
#if CONFIG_MUSE_BAMBU175
    /* 1.06: auto-expire must clear the same four layers as a tap.
     * 1.03 only acked on tap, so an untouched card vanished but the
     * caption + pink spinner stayed until the TTS/turn ended or the
     * 180 s watchdog fired (~3 min, nothing tappable). Ack after
     * releasing the mutex: it posts to the session and stops TTS. */
    if (expired) {
        ESP_LOGI(TAG, "1.08 push card expired untouched -> ack (same clear as tap)");
        muse_hatch_push_ack();
    }
#endif
}
#endif

#if CONFIG_MUSE_WATCHER_CAMERA
static void on_camera_hint_clicked(lv_event_t *e)
{
    (void)e;
    if (watcher_camera_preview_active()) watcher_camera_preview_toggle();
}
#endif

#if CONFIG_MUSE_BOARD_WXM_WG1200
static lv_point_t s_swipe_start_pt;
static int64_t s_swipe_start_us;
static int64_t s_last_swipe_trigger_us;
static bool s_swipe_eligible;
static void wg1200_swipe_release(void);
#endif

/* When the current touch went down (0: none), for telling a stuck
 * panel from a finger: LVGL counts a held touch as activity for as long as
 * it lasts, which would keep the menu open forever. */
static int64_t s_press_us;

static void swipe_sample(void);
static muse_swipe_t s_swipe;

static void on_any_release(lv_event_t *e)
{
    (void)e;
    s_press_us = 0;
    swipe_sample();   /* the lift's own point, then up (its swiped stays for the click events after it) */
    s_swipe.down = false;
#if CONFIG_MUSE_BOARD_WXM_WG1200
    wg1200_swipe_release();
#endif
}

/* ---- a swipe that starts on a control is a swipe (muse_swipe.h) ---- */

static bool s_swipe_told;   /* this touch's "a swipe" line went */

/* The pointer's sample now (LVGL's last read of the panel) into the swipe
 * tracker: at its touch-down and lift (the indev's events), on a timer at
 * LVGL's read period while it's down, and whenever a control asks. LVGL task. */
static void swipe_sample(void)
{
    if (!s_indev || !s_swipe.down) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(s_indev, &p);
    muse_swipe_sample(&s_swipe, true, p.x, p.y);
}

static void swipe_down(void)
{
    lv_point_t p = { 0 };
    if (s_indev) {
        lv_indev_get_point(s_indev, &p);
    }
    s_swipe.down = false;   /* a new touch, whatever the last lift's sample was */
    muse_swipe_sample(&s_swipe, true, p.x, p.y);
    s_swipe_told = false;
}

static void swipe_tick(lv_timer_t *t)
{
    (void)t;
    if (s_indev && lv_indev_get_state(s_indev) == LV_INDEV_STATE_PRESSED) {
        swipe_sample();
    }
#if CONFIG_MUSE_BAMBU175
    drag_tick();   /* v18: page drag follows the finger from here */
    settings_drag_tick();   /* v22: settings drag follows the finger */
    tickle_tick();   /* 1.30: rub / four taps -> laugh (arbitrates above) */
#endif
}

bool muse_ui_touch_swiped(void)
{
    swipe_sample();
    return s_swipe.swiped || (s_indev && s_swipe.down && lv_indev_get_scroll_obj(s_indev));
}

/* Before a click, short click or long press reaches the control under a
 * touch's start: none for a swipe (LVGL stops its own once a page or list
 * scrolls; this covers a drag nothing scrolls with, as a vertical one on the
 * home). LVGL task. */
static void on_swipe_click(lv_event_t *e)
{
    if (!muse_ui_touch_swiped()) {
        return;
    }
    (void)e;   /* an indev event's param is the object, not the indev */
    lv_indev_stop_processing(s_indev);
    if (!s_swipe_told) {
        s_swipe_told = true;
        ESP_LOGI(TAG, "touch: a swipe (%d px), the control under its start gets no tap or hold", s_swipe.max);
        if (muse_link_state() == MUSE_LINK_CONFIRM && muse_link_confirm_dismiss()) {
            muse_state_set_caption("Not now");   /* the pairing prompt: a swipe is the back gesture */
        }
    }
}

/* How long the UI has been idle for the menu's close: LVGL's own count, or
 * for a touch held past STUCK_PRESS_MS, the time since it stopped counting. */
static uint32_t ui_inactive_ms(void)
{
    uint32_t idle = lv_display_get_inactive_time(NULL);
    int64_t since = s_press_us;
    if (since) {
        int64_t held = (esp_timer_get_time() - since) / 1000;
        static int64_t logged;
        if (held > STUCK_PRESS_MS) {
            if (logged != since) {
                logged = since;
                ESP_LOGW(TAG, "touch held %d s: no longer counted as activity", STUCK_PRESS_MS / 1000);
            }
            uint32_t stuck_idle = (uint32_t)(held - STUCK_PRESS_MS);
            if (stuck_idle > idle) idle = stuck_idle;
        }
    }
    return idle;
}

static void swipe_down(void);

static void on_any_press(lv_event_t *e)
{
    s_press_us = esp_timer_get_time();
#if CONFIG_MUSE_GADGET_BLE_AUDIO
    if (s_pair_ok == PAIR_OK_UPDATE && muse_local_press_prompting() && atomic_load(&s_ask_shown)) {
        /* The update card's Confirm, a real tap on it, confirms the update (on_pair_ok, at the tap's release on the
         * control); a real touch elsewhere cancels it (rc 11 next); injected touches do neither. A touch on Confirm
         * goes on to the control; any other goes no further. */
        lv_point_t pt;
        lv_area_t ok;
        /* The indev this callback is registered on (its user data: the panel's, or the mirror's), never a guess
         * from the event: an indev event's param is the pressed object. None, and nothing confirms or cancels. */
        lv_indev_t *indev = lv_event_get_user_data(e);
        if (!indev) {
            ESP_LOGW(TAG, "update prompt: a press with no input device: ignored");
            return;
        }
        lv_indev_get_point(indev, &pt);
        lv_obj_get_coords(s_pair_code, &ok);
        bool on = !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN) && lv_area_is_point_on(&ok, &pt, 0);
        if (!touch_confirms()) {
            ESP_LOGW(TAG, "update prompt: a real press is needed");
        } else if (on) {
            muse_state_poke();
            return;   /* to Confirm: its tap confirms (on_pair_ok) */
        } else {
            muse_local_press_cancel("a touch elsewhere on the update card");   /* the next change: rc 11 */
        }
        lv_indev_stop_processing(indev);   /* not to the control under the finger */
        lv_indev_wait_release(indev);      /* ...nor the rest of this touch (its CLICKED) */
        muse_state_poke();
        return;
    }
#endif
    (void)e;
    /* The pairing prompt: a tap anywhere but its Confirm does nothing (the back gesture or the phone dismisses it). */
    swipe_down();
#if CONFIG_MUSE_BOARD_WXM_WG1200
    if (s_indev) {
        lv_indev_get_point(s_indev, &s_swipe_start_pt);
        s_swipe_start_us = esp_timer_get_time();
        s_swipe_eligible = s_face_active && !s_dark &&
                           (!s_cover || lv_obj_has_flag(s_cover, LV_OBJ_FLAG_HIDDEN)) &&
                           (!s_pair || lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN)) &&
                           (!s_notify_card || lv_obj_has_flag(s_notify_card, LV_OBJ_FLAG_HIDDEN));
    }
#endif
    muse_state_poke();
}

#if CONFIG_MUSE_BOARD_WXM_WG1200
/* A swipe down on Muse's face asks for the weather card (on_any_release). */
static void wg1200_swipe_release(void)
{
    if (!s_swipe_eligible || !s_indev) {
        s_swipe_eligible = false;
        return;
    }
    s_swipe_eligible = false;
    lv_point_t end_pt = {0, 0};
    lv_indev_get_point(s_indev, &end_pt);
    int32_t dx = end_pt.x - s_swipe_start_pt.x;
    int32_t dy = end_pt.y - s_swipe_start_pt.y;
    int64_t now_us = esp_timer_get_time();
    int64_t dt_ms = (now_us - s_swipe_start_us) / 1000;
    if (dy >= 70 && LV_ABS(dy) > LV_ABS(dx) * 2 &&
        dt_ms >= 50 && dt_ms <= 1500 &&
        (now_us - s_last_swipe_trigger_us) > 4000000LL) {
        s_last_swipe_trigger_us = now_us;
        image_hide_locked();
        muse_settings_ui_trigger_wg1200_weather_card();
    }
}
#endif

/* The rim hints' glyph size: the standard icon set's masks generated at 32 px
 * (muse_icons_gen.h), in a 36 px black box as the old symbol labels had. */
#define RIM_ICON_PX 32
#define RIM_ICON_BOX 36

/* A standard icon beside a physical key, in the key's color. */
static lv_obj_t *make_control_icon(lv_obj_t *scr, const muse_button_hint_t *pos, muse_icon_t glyph, uint32_t color)
{
    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, RIM_ICON_BOX, RIM_ICON_BOX);
    muse_theme_set_style_bg_color(box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 6, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    muse_icon_create(box, glyph, RIM_ICON_PX, color);
    lv_obj_align(box, pos->align, pos->x, pos->y);
    return box;
}

static void set_control_icon(lv_obj_t *box, muse_icon_t glyph, uint32_t color)
{
    muse_icon_set(lv_obj_get_child(box, 0), glyph, RIM_ICON_PX, color);
}

/* Icons only beside the physical controls, including before pairing. */
static void update_control_hints(muse_mode_t mode)
{
    if (!s_ptt_hint) return;
    /* Don't obscure settings rows/keyboards with floating physical icons. */
    bool settings = s_tv && lv_tileview_get_tile_active(s_tv) != s_face;   /* Settings or Status */
#if CONFIG_MUSE_BAMBU175
    settings = settings || s_settings_open;
#endif
    settings = settings || muse_passcode_ui_locked_face() || muse_passcode_ui_covering();   /* locked: no key hints */
    lv_obj_set_flag(s_ptt_hint, LV_OBJ_FLAG_HIDDEN, settings);
    lv_obj_set_flag(s_spk_hint, LV_OBJ_FLAG_HIDDEN, settings);
    lv_obj_set_flag(s_pwr_hint, LV_OBJ_FLAG_HIDDEN, settings);
    static int last_mode = -1;
    if ((int)mode != last_mode) {
        /* Each rim icon in its key's color: yellow talks and blue is the speaker, or
         * the other way round (rim_talk_blue). */
        bool listening = mode == MUSE_MODE_LISTENING;
        set_control_icon(s_ptt_hint, MUSE_ICON_MIC, muse_board->rim_talk_blue ? (listening ? 0x64d4ff : 0x80bfff)
                                                                              : (listening ? 0xffe680 : 0xffd060));
        last_mode = (int)mode;
    }
    static int last_speaker = -1;
    int speaker_on = muse_settings_speaker_on();
    if (speaker_on != last_speaker) {
        last_speaker = speaker_on;
        set_control_icon(s_spk_hint, speaker_on ? MUSE_ICON_VOLUME_UP : MUSE_ICON_VOLUME_OFF,
                         muse_board->rim_talk_blue ? (speaker_on ? 0xffd060 : 0x8b7845)
                                                   : (speaker_on ? 0x80bfff : 0x8e2426));   /* off: muted */
    }
}

/* The volume swipe's fading vertical indicator (#401), on the top layer;
 * not on the v1.0 home (build_screen). */
static void build_volume_hint(void)
{
    if (!muse_board->touch || !muse_board->audio_init || s_home) {
        return;
    }
    int bar_height = s_h / 3;
    if (bar_height > 160) bar_height = 160;
    int pad = s_small ? 6 : 10;
    const lv_font_t *font = font_pick(&lv_font_montserrat_20, FONT_COMPACT);
    s_volume_hint = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_volume_hint);
    lv_obj_set_size(s_volume_hint, s_small ? 48 : 64,
                    bar_height + lv_font_get_line_height(font) + pad * 3);
    muse_theme_set_style_bg_color(s_volume_hint, lv_color_hex(0x201a35), 0);
    lv_obj_set_style_bg_opa(s_volume_hint, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_volume_hint, pad, 0);
    lv_obj_set_style_radius(s_volume_hint, 16, 0);
    lv_obj_align(s_volume_hint, LV_ALIGN_CENTER, s_w / 4, 0);
    lv_obj_remove_flag(s_volume_hint, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_volume_percent = make_label(s_volume_hint, font, COLOR_LIT);
    lv_obj_align(s_volume_percent, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_remove_flag(s_volume_percent, LV_OBJ_FLAG_CLICKABLE);
    s_volume_bar = lv_bar_create(s_volume_hint);
    lv_obj_set_size(s_volume_bar, s_small ? 12 : 20, bar_height);
    lv_obj_align(s_volume_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_bar_set_orientation(s_volume_bar, LV_BAR_ORIENTATION_VERTICAL);
    lv_bar_set_range(s_volume_bar, 0, 100);
    muse_theme_set_style_bg_color(s_volume_bar, lv_color_hex(0x3a3052), LV_PART_MAIN);
    muse_theme_set_style_bg_color(s_volume_bar, lv_color_hex(COLOR_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_volume_bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_radius(s_volume_bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_remove_flag(s_volume_bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_volume_hint, LV_OBJ_FLAG_HIDDEN);
}

#if CONFIG_MUSE_ROTATE175
/*
 * v42: physical-key icons stick to their keys while the picture turns.
 *
 * The whole scene is rotate-sampled by phi in the send path, so an
 * object whose scene offset is R(-phi) of its home offset lands on the
 * panel exactly at home, while its glyph still turns with the picture
 * (ning: position贴物理键, icon direction follows the character).
 * That is the power (aux) and Boot/talk (mic) icons: counter-orbit
 * them about the centre and they never leave their keys, at any phi,
 * in 360 and in the fixed 90/180 modes alike. Touch already maps back
 * by R(-phi), so the mic icon stays tappable where it is seen.
 *
 * The speaker, the Wi-Fi/battery row and the Ready/state word keep
 * turning with the character (readable against it, as in v41), so
 * twice a turn each of them sweeps past the now-fixed key icons.
 * Instead of overlapping, they yield together: one common step
 * inwards from whichever key is being passed, applied as the same
 * translation to all three, so their spacing to each other never
 * changes (yielding one by one squeezed the wide status row into
 * the speaker button in the corridor between the keys -- host
 * geometry check, every half degree: worst clearance to a key icon
 * 4.9 px with the values below, mutual clearances unchanged). The
 * step is a smooth cos^2 bump of the nearest object's angular
 * distance to each key, summed over the two keys, so between the
 * keys on the right the whole cluster travels inside their arc and
 * eases back out. At phi = 0 every bump is out of range, so the
 * resting layout is v41's exactly. The page dots, opposite the
 * cluster, yield on their own smaller bump.
 *
 * Positions are centre offsets applied with LV_ALIGN_CENTER, only
 * when the rounded offset actually changes, so a still picture costs
 * no invalidations. Called from the 15 ms mode watch (tracking phi
 * between frames) and at the end of the frame tick (after the state
 * word's height may have changed).
 */
static float wrap_deg(float a)
{
    while (a > 180.0f) a -= 360.0f;
    while (a <= -180.0f) a += 360.0f;
    return a;
}

#define ROT_SLOTS 9   /* mic, aux, status, state, speaker, up to 4 dots */
static int s_rot_last[ROT_SLOTS][2];
static bool s_rot_last_set[ROT_SLOTS];

static void rot_apply(int slot, lv_obj_t *obj, float x, float y)
{
    if (!obj || slot >= ROT_SLOTS) return;
    int ix = (int)lroundf(x), iy = (int)lroundf(y);
    if (s_rot_last_set[slot] && s_rot_last[slot][0] == ix && s_rot_last[slot][1] == iy) return;
    s_rot_last_set[slot] = true;
    s_rot_last[slot][0] = ix;
    s_rot_last[slot][1] = iy;
    lv_obj_align(obj, LV_ALIGN_CENTER, ix, iy);
}

/* Scene offset for a picture-fixed object at home offset (bx, by)
 * that yields to the physical keys: phi_deg is the picture angle,
 * range_deg how near a key (panel angle) the yield starts,
 * inward_px the deepest step in, side_px the sideways step. */
static void rot_dodge(float bx, float by, float phi_deg, float range_deg,
                      float inward_px, float side_px, float *ox, float *oy)
{
    float r = sqrtf(bx * bx + by * by);
    if (r < 1.0f) { *ox = bx; *oy = by; return; }
    float panel_ang = atan2f(by, bx) * 180.0f / (float)M_PI + phi_deg;
    const muse_button_hint_t *keys[2] = { &muse_board->talk_hint, &muse_board->aux_hint };
    float inward = 0, side = 0;
    for (int i = 0; i < 2; i++) {
        if (keys[i]->align == LV_ALIGN_DEFAULT) continue;   /* no such key */
        float key_ang = atan2f((float)keys[i]->y, (float)keys[i]->x) * 180.0f / (float)M_PI;
        float d = wrap_deg(panel_ang - key_ang);
        if (fabsf(d) >= range_deg) continue;
        float c = cosf((float)M_PI * d / (2.0f * range_deg));
        inward += inward_px * c * c;
        side += side_px * sinf((float)M_PI * d / range_deg);
    }
    /* Inwards is -home/r; sideways (clockwise, away from the key the
     * object is passing) is the home offset turned a quarter turn.
     * Both are rotation-invariant, so they apply in scene offsets
     * directly and the panel sees the same step. */
    *ox = bx - inward * bx / r + side * (-by) / r;
    *oy = by - inward * by / r + side * bx / r;
}

/* v45 yield springs (scheme A): per-object angular offset + velocity,
 * integrated in the sync below; unsettled springs keep the sync awake
 * even when phi itself has stopped, so the catch-up finishes. */
static float s_yield_x[2], s_yield_v[2];
static int s_yield_opa[2] = { -1, -1 };
static int s_yield_scale[2] = { -1, -1 };   /* v48 elastic stretch, x256 */
static bool s_yield_settled = true;

static void rotate175_ui_sync(void)
{
#if CONFIG_MUSE_BAMBU175
    /* 1.06: under the screen-off clock the status row/icons are not
     * visible; syncing them only invalidates partials, which at
     * phi!=0 force whole-frame redraws fighting the rotcache. */
    if (muse_ui_clock175_showing()) return;
#endif
    static int32_t last_phi;
    static int last_status_h = -1, last_state_h = -1;
    static bool synced;
    if (s_speaker && !speaker_revealed() &&
        !lv_obj_has_flag(s_speaker, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_speaker, LV_OBJ_FLAG_HIDDEN);
    }
    int32_t phi_mdeg = muse_rotate175_phi_mdeg();
    int status_h = s_status_row ? lv_obj_get_height(s_status_row) : 0;
    int state_h = s_state_lbl ? lv_obj_get_height(s_state_lbl) : 0;
    if (synced && phi_mdeg == last_phi && status_h == last_status_h &&
        state_h == last_state_h && s_yield_settled) return;
    bool phi_jump = synced && fabsf(wrap_deg((float)(phi_mdeg - last_phi) / 1000.0f)) > 25.0f;
    synced = true;
    last_phi = phi_mdeg;
    last_status_h = status_h;
    last_state_h = state_h;

    float phi_deg = (float)phi_mdeg / 1000.0f;
    /* v44 (ning): fixed Boot/power icons jittered while turning.
     * Their scene offset is integer-rounded, then panel-rotated, so
     * IMU/phi noise flips them +-1 px. Counter-orbit them with a
     * slower, dead-banded phi (tau 120 ms, 0.2-degree steps): they
     * glide on their keys instead of buzzing; the picture itself
     * keeps the fast phi, so rotation stays silky. */
    static float icon_phi_deg, icon_phi_t;
    static bool icon_phi_set;
    float now_s = (float)esp_timer_get_time() / 1000000.0f;
    if (!icon_phi_set) { icon_phi_deg = phi_deg; icon_phi_set = true; }
    float dphi = wrap_deg(phi_deg - icon_phi_deg);
    float dt = now_s - icon_phi_t;
    if (dt < 0.001f) dt = 0.001f;
    if (dt > 0.25f) dt = 0.25f;
    if (fabsf(dphi) > 0.08f)
        icon_phi_deg += dphi * (1.0f - expf(-dt / 0.12f));
    icon_phi_t = now_s;
    float icon_phi_q = roundf(icon_phi_deg / 0.2f) * 0.2f;
    float phi = icon_phi_q * (float)M_PI / 180.0f;
    float c = cosf(phi), sn = sinf(phi);

    /* Boot/talk and power: counter-orbit to stay on their physical
     * keys; the glyphs turn with the picture. 1.01: the Boot mic is
     * back on its key (v61 had moved it into the status row). */
    const muse_button_hint_t *t = &muse_board->talk_hint, *a = &muse_board->aux_hint;
    if (t->align != LV_ALIGN_DEFAULT) {
        rot_apply(0, s_mic_icon, t->x * c + t->y * sn, -t->x * sn + t->y * c);
    }
    if (a->align != LV_ALIGN_DEFAULT) {
        rot_apply(1, s_aux_icon, a->x * c + a->y * sn, -a->x * sn + a->y * c);
    }

    /* Speaker: counter-orbit like the keys, fixed at the triangle's
     * left vertex; its glyph turns with the picture. */
    if (s_speaker && s_speaker_base_set) {
        float bx = (float)s_speaker_base[0], by = (float)s_speaker_base[1];
        rot_apply(4, s_speaker, bx * c + by * sn, -bx * sn + by * c);
    }

    /* v43 (ning, IMG_7219/7220): the Wi-Fi/battery row and the
     * Ready/state word yield sideways along the rim, away from
     * whichever fixed icon they pass (power, Boot, speaker), keeping
     * their radius -- never pushed down onto Muse.
     *
     * v45 (ning picked preview scheme A, 沿环弹性滑开): the offset is
     * no longer an instant function of phi (v43's steep tanh flip +
     * fade-to-zero read as an inelegant pop). Each object now rides
     * an underdamped spring toward a softer repulsion target
     * (swing*tanh(d/11deg) under a cos^2 bump, easing in from ~50
     * degrees out): approaching an icon it decelerates and lags
     * behind, the row's faster spring vs the word's slower one
     * compresses their angular spacing, then it slips past and
     * springs after the picture with a small overshoot. Dead-on an
     * icon the target holds the side it came from (hysteresis), so
     * stopping exactly there parks the cluster slid aside instead
     * of on top of the icon; the brief crossing itself only light-
     * fades (floor 35%, smoothstep on the effective separation),
     * never vanishing. Host-simulated at 5-180 deg/s: lag on
     * approach, ~200 deg/s slip-through, settled aside at rest. */
#if CONFIG_MUSE_PLUSH175
    float status_by = 17 + (status_h > 0 ? status_h : 32) / 2.0f - s_h / 2.0f;
#else
    float status_by = (muse_board->rim_controls ? 40 : s_small ? 1 : 26 + s_dy)
                      + (status_h > 0 ? status_h : 20) / 2.0f - s_h / 2.0f;
#endif
    float state_by = (muse_board->rim_controls ? 64 : s_small ? 22 : 58 + s_dy)
                     + (state_h > 0 ? state_h : 24) / 2.0f - s_h / 2.0f;
    const float icon_ang[3] = {
        t->align == LV_ALIGN_DEFAULT ? 1e9f
            : atan2f((float)t->y, (float)t->x) * 180.0f / (float)M_PI,
        a->align == LV_ALIGN_DEFAULT ? 1e9f
            : atan2f((float)a->y, (float)a->x) * 180.0f / (float)M_PI,
        atan2f((float)SPEAKER_HOME_Y, (float)SPEAKER_HOME_X) * 180.0f / (float)M_PI,
    };
    const float icon_w[3] = { 1.0f, 1.0f, 1.3f };   /* speaker is bigger */
    struct { lv_obj_t *obj; float by; float swing; float tau; float zeta; int slot; } scatter[2] = {
        { s_status_row, status_by, 36.0f, 0.12f, 0.70f, 2 },
        { s_state_lbl, state_by, 27.0f, 0.18f, 0.80f, 3 },
    };
    static float yield_t;
    float ydt = now_s - yield_t;
    yield_t = now_s;
    if (ydt < 0.001f) ydt = 0.001f;
    if (ydt > 0.050f) ydt = 0.050f;
    s_yield_settled = true;
    for (int j = 0; j < 2; j++) {
        float base_ang = atan2f(scatter[j].by, 0.0f) * 180.0f / (float)M_PI;
        float target = 0, nearest_d = 1e9f, nearest_w = 1.0f;
        for (int i = 0; i < 3; i++) {
            if (icon_ang[i] > 1e8f) continue;
            float d = wrap_deg(base_ang + phi_deg - icon_ang[i]);
            if (fabsf(d) < fabsf(nearest_d)) { nearest_d = d; nearest_w = icon_w[i]; }
            if (fabsf(d) >= 50.0f) continue;
            float cb = cosf((float)M_PI * d / 100.0f);
            target += scatter[j].swing * icon_w[i] * tanhf(d / 11.0f) * cb * cb;
        }
        if (fabsf(nearest_d) < 11.0f) {
            /* Hysteresis hold: stay slid to the side we came from. */
            float sgn = s_yield_x[j] > 0.5f ? 1.0f : s_yield_x[j] < -0.5f ? -1.0f
                        : (nearest_d < 0 ? -1.0f : 1.0f);
            target = sgn * scatter[j].swing * nearest_w * 0.62f;
        }
        if (phi_jump) {   /* wake re-seed / mode switch: no swoop */
            s_yield_x[j] = target;
            s_yield_v[j] = 0;
        } else {
            float omega = 1.0f / scatter[j].tau;
            /* v48 magnetic home slot (preview 1): when the repulsion
             * target is back near the home slot, an extra attraction
             * to exactly 0 pulls the cluster in and seats it, instead
             * of creeping the last degrees on the plain spring. The
             * pull fades in as the target nears home, so there is no
             * threshold pop; a hard seat finishes it. */
            float magnet = 0;
            if (fabsf(target) < 4.0f && fabsf(s_yield_x[j]) < 12.0f) {
                magnet = 1.0f - fabsf(target) / 4.0f;
                magnet = magnet * magnet * (3.0f - 2.0f * magnet);
            }
            for (int s = 0; s < 3; s++) {
                float acc = omega * omega * (target - s_yield_x[j])
                            - 2.0f * scatter[j].zeta * omega * s_yield_v[j]
                            - magnet * 90.0f * s_yield_x[j];
                s_yield_v[j] += acc * (ydt / 3.0f);
                s_yield_x[j] += s_yield_v[j] * (ydt / 3.0f);
            }
            if (magnet > 0.9f && fabsf(s_yield_x[j]) < 0.35f &&
                fabsf(s_yield_v[j]) < 4.0f) {
                s_yield_x[j] = 0;   /* seated in the slot */
                s_yield_v[j] = 0;
            }
        }
        if (fabsf(target - s_yield_x[j]) > 0.15f || fabsf(s_yield_v[j]) > 2.0f)
            s_yield_settled = false;
        /* Light fade on the effective (post-spring) separation. */
        if (scatter[j].obj) {
            float sep = 1e9f;
            for (int i = 0; i < 3; i++) {
                if (icon_ang[i] > 1e8f) continue;
                float d = fabsf(wrap_deg(base_ang + phi_deg + s_yield_x[j] - icon_ang[i])) / icon_w[i];
                if (d < sep) sep = d;
            }
            float f = (sep - 4.0f) / 11.0f;
            if (f < 0) f = 0;
            if (f > 1) f = 1;
            f = f * f * (3.0f - 2.0f * f);   /* smoothstep ease-in-out */
            int opa = (int)lroundf((0.35f + 0.65f * f) * LV_OPA_COVER);
            if (abs(opa - s_yield_opa[j]) > 2) {
                s_yield_opa[j] = opa;
                lv_obj_set_style_opa(scatter[j].obj, (lv_opa_t)opa, 0);
            }
        }
        /* v48 elastic stretch (preview 2): while the spring is
         * sliding the cluster along the rim, stretch it tangentially
         * like a rubber band -- scale_x grows with slide speed
         * (capped +12%), scale_y gives a little back, and the
         * overshoot on arrival stretches it the other way before it
         * settles at exactly 1.0. Scene x is tangential at the home
         * slot, and the panel rotation carries the stretch with the
         * picture, so it always reads along the rim. Transform only,
         * no layout change, no new buffers. */
        if (scatter[j].obj) {
            float sx = 1.0f + 0.00045f * fabsf(s_yield_v[j]);
            if (sx > 1.12f) sx = 1.12f;
            if (s_yield_x[j] == 0 && s_yield_v[j] == 0) sx = 1.0f;
            int isx = (int)lroundf(sx * 256.0f);
            if (abs(isx - s_yield_scale[j]) > 2 ||
                (isx == 256 && s_yield_scale[j] != 256)) {
                s_yield_scale[j] = isx;
                lv_obj_set_style_transform_pivot_x(scatter[j].obj, lv_pct(50), 0);
                lv_obj_set_style_transform_pivot_y(scatter[j].obj, lv_pct(50), 0);
                lv_obj_set_style_transform_scale_x(scatter[j].obj, isx, 0);
                lv_obj_set_style_transform_scale_y(
                    scatter[j].obj,
                    (int)lroundf((1.0f - 0.4f * (sx - 1.0f)) * 256.0f), 0);
            }
        }
        float ang = (base_ang + s_yield_x[j]) * (float)M_PI / 180.0f;
        float r = fabsf(scatter[j].by);
        rot_apply(scatter[j].slot, scatter[j].obj,
                  cosf(ang) * r, sinf(ang) * r);
    }
    float ox, oy;

    /* Page dots sweep past the keys too. */
    for (int i = 0; i < s_ndots && i < PAGE_DOTS; i++) {
        rot_dodge((float)s_dot_base[i][0], (float)s_dot_base[i][1], phi_deg,
                  36.0f, 30.0f, 22.0f, &ox, &oy);
        rot_apply(5 + i, s_dots[i], ox, oy);
    }
}
#endif

#if CONFIG_MUSE_BAMBU175
static void build_clock175(void);   /* v42, defined with the clock below */
#endif
static void build_overlays(void)
{
    lv_obj_t *scr = lv_screen_active();

    build_volume_hint();

    /* Page dots: Status, home, Settings on the v1.0 home; else face, Settings;
     * the latest reply's first (CONFIG_MUSE_LATEST_REPLY). Sized and placed
     * 8 px on a 20 px pitch at 466. */
#if CONFIG_MUSE_LATEST_REPLY
    const int latest = 1;
#else
    const int latest = 0;
#endif
#if CONFIG_MUSE_BAMBU175
    s_ndots = s_tv ? latest + (s_home ? 3 : 2) : 0;   /* face + printer; Settings is an overlay */
#else
    s_ndots = s_tv ? latest + (s_home ? 3 : 2) : 0;
#endif
    muse_home_geom_t dg;
    muse_home_geom(s_w, s_h, muse_board->round, muse_board->corner_px, &dg);
    for (int i = 0; i < s_ndots; i++) {
        lv_obj_t *d = lv_obj_create(scr);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, dg.dot_d, dg.dot_d);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        muse_theme_set_style_bg_color(d, lv_color_hex(COLOR_DOT_OFF), 0);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
        int dx = (int)lroundf((i - (s_ndots - 1) / 2.0f) * dg.dot_pitch);
        lv_obj_set_pos(d, s_w / 2 + dx - dg.dot_d / 2, dg.dot_cy - dg.dot_d / 2);
        s_dots[i] = d;
#if CONFIG_MUSE_ROTATE175
        s_dot_base[i][0] = dx;
        s_dot_base[i][1] = dg.dot_cy - s_h / 2;
#endif
    }

    /* A downloaded image: over everything on the screen (and in snapshots),
     * under the pairing code and sleep cover on the top layer. */
    s_image = lv_image_create(scr);
    lv_obj_set_pos(s_image, 0, 0);
    lv_obj_add_flag(s_image, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_image, on_image_clicked, LV_EVENT_CLICKED, NULL);
#if CONFIG_MUSE_WATCHER_CAMERA
    s_camera_hint = lv_btn_create(scr);
    lv_obj_set_size(s_camera_hint, 244, 46);
    lv_obj_align(s_camera_hint, LV_ALIGN_BOTTOM_MID, 0, -20);
    muse_theme_set_style_bg_color(s_camera_hint, lv_color_hex(0x201a35), 0);
    lv_obj_set_style_bg_opa(s_camera_hint, LV_OPA_90, 0);
    muse_theme_set_style_border_color(s_camera_hint, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_border_width(s_camera_hint, 2, 0);
    lv_obj_set_style_radius(s_camera_hint, 18, 0);
    lv_obj_add_flag(s_camera_hint, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *hint_text = lv_label_create(s_camera_hint);
    lv_label_set_text(hint_text, "Tap to take a photo");
    lv_obj_center(hint_text);
    lv_obj_add_event_cb(s_camera_hint, on_camera_hint_clicked, LV_EVENT_CLICKED, NULL);
#endif

    if (muse_board->rim_controls) {
        /* Dedicated ownership: legacy chrome/reply hides must never claim it. */
        /* The standard glyphs: mic by the talk key, the speaker by its
         * key (muted: volume_off), power by the power key. */
        s_ptt_hint = make_control_icon(scr, &muse_board->talk_hint, MUSE_ICON_MIC, 0xffd060);
        s_spk_hint = make_control_icon(scr, &muse_board->speaker_hint, MUSE_ICON_VOLUME_UP, 0x80bfff);
        s_pwr_hint = make_control_icon(scr, &muse_board->power_hint, MUSE_ICON_POWER, 0xff8080);
#if CONFIG_MUSE_BOARD_M5STACK_STOPWATCH_FAMILY && CONFIG_MUSE_REALTIME_VOICE
        /* During a push-to-talk call: what yellow does now, and that blue
         * hangs up. Under each rim icon, pushed out towards the rim, clear of
         * the avatar and its sparkles (CALL_HINT_OUT). */
        const muse_button_hint_t *t = &muse_board->talk_hint, *k = &muse_board->speaker_hint;
        s_talk_hint_lbl = make_label(scr, &lv_font_montserrat_14, 0xffdc55);
        s_end_hint_lbl = make_label(scr, &lv_font_montserrat_14, 0x70baff);
        lv_obj_set_style_text_align(s_talk_hint_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_align(s_end_hint_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(s_talk_hint_lbl, t->align, t->x + (t->x < 0 ? -CALL_HINT_OUT : CALL_HINT_OUT), t->y + 36);
        lv_obj_align(s_end_hint_lbl, k->align, k->x + (k->x < 0 ? -CALL_HINT_OUT : CALL_HINT_OUT), k->y + 36);
        lv_label_set_text(s_end_hint_lbl, "End call");
        lv_obj_add_flag(s_talk_hint_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_end_hint_lbl, LV_OBJ_FLAG_HIDDEN);
#endif
        update_control_hints(MUSE_MODE_BOOT);
    }

#if CONFIG_MUSE_BAMBU175
    /* WB (ning, V5 "Wear card"): 340-wide rounded card (radius 60) on
     * #16141F with a 1 px 10 % white hairline; header = plush avatar 48
     * + "Muse" / "现在" + time; white title; scrollable body in #B4B0C8;
     * chips 知道了 (accent) / 稍后 (ghost); tap anywhere or a chip still
     * dismisses (on_notify_clicked is idempotent). */
    /* WB: card-stack peeks behind the front card */
    for (int pk_i = 0; pk_i < 2; pk_i++) {
        lv_obj_t *pk = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(pk);
        lv_obj_set_style_bg_opa(pk, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(pk, lv_color_hex(pk_i == 0 ? 0x12101a : 0x0e0c15), 0);
        lv_obj_set_style_border_color(pk, lv_color_hex(0x8c7bd0), 0);
        lv_obj_set_style_border_opa(pk, pk_i == 0 ? LV_OPA_50 : LV_OPA_30, 0);
        lv_obj_set_style_border_width(pk, 2, 0);
        lv_obj_set_style_radius(pk, 54, 0);
        lv_obj_remove_flag(pk, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(pk, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(pk, LV_OBJ_FLAG_HIDDEN);
        if (pk_i == 0) s_notify_peek1 = pk; else s_notify_peek2 = pk;
    }
    /* WBPUSH: preview card under the front card, then the live front
     * card; the s_notify_* globals alias the front card's widgets. */
    wb_notify_card_new(&s_wb_back, false);
    s_notify_card = wb_notify_card_new(&s_wb_card, true);
    s_notify_head = s_wb_card.head;
    s_notify_avatar = s_wb_card.avatar;
    s_notify_name = s_wb_card.name;
    s_notify_sub = s_wb_card.sub;
    s_notify_time = s_wb_card.time;
    s_notify_title = s_wb_card.title;
    s_notify_msg_box = s_wb_card.msg_box;
    s_notify_msg = s_wb_card.msg;
    s_notify_chips = s_wb_card.chips;
    s_notify_btn_ok = s_wb_card.btn_ok;
    s_notify_btn_later = s_wb_card.btn_later;
    s_notify_footer = s_wb_card.footer;
    strlcpy(s_notify_footer_default, "", sizeof(s_notify_footer_default));
    if (!s_as_timer) s_as_timer = lv_timer_create(wb_autoscroll_tick, WB_AS_PERIOD_MS, NULL);   /* 1.0.18 */
#elif CONFIG_MUSE_BOARD_WXM_WG1200
    /* Notification card overlay (wg1200.notify / display.notify): shows title, wrapped message,
     * and "Tap to dismiss" footer on the top layer. */
    s_notify_card = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_notify_card);
#if CONFIG_MUSE_BAMBU175
    /* 1.28: circular card fitted to the 466 round panel (444 px,
     * radius = half). Content band 312 px wide stays inside the
     * chord at every text line; nothing can overflow the circle. */
    lv_obj_set_size(s_notify_card, 444, 444);
    lv_obj_set_style_radius(s_notify_card, 222, 0);
    lv_obj_set_style_pad_ver(s_notify_card, 54, 0);
    lv_obj_set_style_pad_hor(s_notify_card, 66, 0);
    lv_obj_set_style_pad_row(s_notify_card, 12, 0);
    lv_obj_remove_flag(s_notify_card, LV_OBJ_FLAG_SCROLLABLE);
#else
    lv_obj_set_size(s_notify_card, s_small ? s_w - 8 : 420, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(s_notify_card, s_h - 32, 0);
    lv_obj_set_style_pad_ver(s_notify_card, s_small ? 10 : 22, 0);
    lv_obj_set_style_pad_hor(s_notify_card, s_small ? 8 : 22, 0);
    lv_obj_set_style_pad_row(s_notify_card, s_small ? 6 : 14, 0);
    lv_obj_set_style_radius(s_notify_card, s_small ? 10 : 24, 0);
#endif
    lv_obj_center(s_notify_card);
    lv_obj_set_flex_flow(s_notify_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_notify_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(s_notify_card, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_notify_card, lv_color_hex(0x1a1530), 0);
    lv_obj_set_style_border_color(s_notify_card, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_border_width(s_notify_card, 2, 0);
    lv_obj_add_flag(s_notify_card, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_notify_card, on_notify_clicked, LV_EVENT_CLICKED, NULL);
    /* v58 (ning: push card tap would not close): dismiss on the press
     * itself, not only LVGL CLICKED -- a rotated/drifting release
     * cancels CLICKED. on_notify_clicked is idempotent. */
    lv_obj_add_event_cb(s_notify_card, on_notify_clicked, LV_EVENT_PRESSED, NULL);

#if CONFIG_MUSE_BAMBU175
    s_notify_title = make_label(s_notify_card, caption_font(), COLOR_ACCENT);
#else
    s_notify_title = make_label(s_notify_card, font_pick(&lv_font_montserrat_20, FONT_COMPACT), COLOR_ACCENT);
#endif
    lv_obj_set_width(s_notify_title, lv_pct(100));
    lv_obj_set_style_text_align(s_notify_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_notify_title, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(s_notify_title, LV_OBJ_FLAG_CLICKABLE);
#if CONFIG_MUSE_BAMBU175
    lv_label_set_text(s_notify_title, "Muse \xe9\x80\x9a\xe7\x9f\xa5");   /* Muse notification */
#else
    lv_label_set_text(s_notify_title, "MUSE NOTIFICATION");
#endif

#if CONFIG_MUSE_BAMBU175
    /* 1.28: message viewport inside the circle; notify_layout()
     * caps it at 264 px and auto-scrolls overflow. */
    s_notify_msg_box = lv_obj_create(s_notify_card);
    lv_obj_remove_style_all(s_notify_msg_box);
    lv_obj_set_width(s_notify_msg_box, lv_pct(100));
    lv_obj_set_style_pad_all(s_notify_msg_box, 0, 0);
    lv_obj_set_scrollbar_mode(s_notify_msg_box, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_notify_msg_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_notify_msg_box, LV_OBJ_FLAG_EVENT_BUBBLE);
    /* caption_font carries the 16 px CJK fallback; Montserrat has none. */
    s_notify_msg = make_label(s_notify_msg_box, caption_font(), COLOR_LIT);
#else
    s_notify_msg = make_label(s_notify_card, font_pick(&lv_font_montserrat_20, FONT_COMPACT), COLOR_LIT);
#endif
    lv_obj_set_width(s_notify_msg, lv_pct(100));
    lv_obj_set_style_text_align(s_notify_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_notify_msg, 4, 0);
    lv_label_set_long_mode(s_notify_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(s_notify_msg, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(s_notify_msg, "");

#if CONFIG_MUSE_BAMBU175
    /* v39: caption_font carries CJK; Montserrat rendered the footer as tofu boxes. */
    s_notify_footer = make_label(s_notify_card, caption_font(), COLOR_DIM);
#else
    s_notify_footer = make_label(s_notify_card, font_pick(&lv_font_montserrat_14, FONT_COMPACT), COLOR_DIM);
#endif
    lv_obj_remove_flag(s_notify_footer, LV_OBJ_FLAG_CLICKABLE);
#if CONFIG_MUSE_BAMBU175
    lv_label_set_text(s_notify_footer, "\xe7\x82\xb9\xe6\x8c\x89\xe5\x85\xb3\xe9\x97\xad");   /* tap to dismiss */
#else
    lv_label_set_text(s_notify_footer, "Tap to dismiss");
#endif

#endif
#if CONFIG_MUSE_HATCH
    /* Answers go out through the voice task, which display-only boards don't run.
     * v62: the collapsed "Options" button goes one line below the state word
     * (same top/font arithmetic as s_state_lbl above), not in its slot: while
     * an approval waits, "Needs approval" and a collapsed "Options" are on
     * screen together and used to draw centred over each other. The status
     * row above does not move. The home keeps its
     * legacy slot; its state line has its own geometry (muse_home.c). */
    if (muse_board->touch && (muse_board->audio_init || muse_board->mic_init)) {
        int state_top = muse_board->rim_controls ? 64 : s_small ? 22 : 58 + s_dy;
        int state_line = lv_font_get_line_height(muse_board->rim_controls ? &lv_font_unscii_16
                                                 : s_small ? &lv_font_unscii_8
                                                           : &lv_font_montserrat_20);
        /* 1.0.21: the unread pill starts on the state row (y=172, covering the
         * short Ready/在呢 word). update_chrome() moves it up to the date row
         * (y=133) only while the system is busy (s_state_busy), so an idle
         * screen keeps its date. */
#if CONFIG_MUSE_PLUSH175
        int open_y = s_h > 300 ? 172 : 22;
#else
        int open_y = s_home ? (s_h > 300 ? 54 : 22) : state_top + state_line + 6;
#endif
        muse_options_ui_start(s_w, s_h, muse_board->round, caption_font(), open_y);
    }
    wb_unread_chip2();
#endif

    /* The passcode lock's screens on the v1.0 home: on the top layer
     * under the pairing card (the Link setup prompt shows over the lock) and
     * the sleep cover. */
    if (s_home) {
        muse_passcode_ui_build();
    }

    /* BLE pairing code, or the Muse app's ask for the talk button: a centred
     * column in one typeface, the code large. The small card grows with the hint. */
    s_pair = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_pair);
    lv_obj_set_size(s_pair, s_small ? s_w - 8 : 300, s_small ? LV_SIZE_CONTENT : 150);
    lv_obj_center(s_pair);
    lv_obj_set_flex_flow(s_pair, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_pair, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(s_pair, s_small ? 10 : 18, 0);
    lv_obj_set_style_pad_hor(s_pair, s_small ? 6 : 16, 0);
    lv_obj_set_style_pad_row(s_pair, s_small ? 4 : 10, 0);
    lv_obj_set_style_radius(s_pair, s_small ? 10 : 24, 0);
    lv_obj_set_style_bg_opa(s_pair, LV_OPA_COVER, 0);
    muse_theme_set_style_bg_color(s_pair, lv_color_hex(0x1a1530), 0);
    muse_theme_set_style_border_color(s_pair, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_border_width(s_pair, 2, 0);
    lv_obj_remove_flag(s_pair, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_pair, LV_OBJ_FLAG_HIDDEN);
    s_pair_title = make_label(s_pair, muse_lang_montserrat(font_pick(&lv_font_montserrat_20, FONT_COMPACT)), COLOR_LIT);
    lv_label_set_text(s_pair_title, muse_lang_menu("Pairing code"));
    s_pair_code = make_label(s_pair, muse_lang_montserrat(font_pick(&lv_font_montserrat_28, &lv_font_montserrat_20)),
                             COLOR_ACCENT);
    lv_obj_set_style_text_letter_space(s_pair_code, s_small ? 2 : 6, 0);
    lv_obj_set_style_radius(s_pair_code, 8, 0);
    muse_theme_set_style_border_color(s_pair_code, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_border_width(s_pair_code, 0, 0);
    lv_obj_remove_flag(s_pair_code, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_pair_code, on_pair_ok, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_pair_code, on_pair_ok, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_pair_code, on_pair_ok, LV_EVENT_PRESS_LOST, NULL);
    s_pair_hint = make_label(s_pair, font_pick(&lv_font_montserrat_14, FONT_COMPACT), COLOR_DIM);
    lv_obj_set_style_text_font(s_pair_hint, muse_lang_montserrat(lv_obj_get_style_text_font(s_pair_hint, 0)), 0);   /* and the UI language's letters */
    lv_label_set_text(s_pair_hint, muse_lang_menu(s_small ? "Enter on phone" : "Enter it on your phone"));
    /* Wraps: "bottom right button" is wider than the AIPI's card. */
    lv_obj_set_width(s_pair_hint, lv_pct(100));
    lv_label_set_long_mode(s_pair_hint, LV_LABEL_LONG_MODE_WRAP);

#if CONFIG_MUSE_REPLY_NOTIFY
    /* Reply flash: drawn over everything, never takes a touch. */
    s_flash = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_flash);
    lv_obj_set_size(s_flash, lv_pct(100), lv_pct(100));
    muse_theme_set_style_bg_color(s_flash, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_flash, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_flash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
#endif

    /* Sleep cover: swallows the waking touch. */
    s_cover = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_cover);
    lv_obj_set_size(s_cover, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s_cover, lv_color_black(), 0);
    lv_obj_add_flag(s_cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_cover, on_cover_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_cover, on_cover_event, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_cover, on_cover_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_cover, on_cover_event, LV_EVENT_PRESS_LOST, NULL);
#if CONFIG_MUSE_BAMBU175
    build_clock175();   /* above the cover: the screen-off big clock */
#endif

    if (s_indev) {
        lv_indev_add_event_cb(s_indev, on_any_press, LV_EVENT_PRESSED, s_indev);   /* its own indev: the point's */
        lv_indev_add_event_cb(s_indev, on_any_release, LV_EVENT_RELEASED, NULL);
#if CONFIG_MUSE_BAMBU175
        /* Only PRESSED/RELEASED reach indev callbacks (LVGL send_event
         * forwards no PRESSING/PRESS_LOST/CANCEL there); the drag move
         * is sampled on swipe_tick's timer instead (drag_tick). */
        lv_indev_add_event_cb(s_indev, on_page_drag, LV_EVENT_PRESSED, NULL);
        lv_indev_add_event_cb(s_indev, on_page_drag, LV_EVENT_RELEASED, NULL);
#endif
        static const lv_event_code_t TAPS[] = { LV_EVENT_SHORT_CLICKED, LV_EVENT_CLICKED, LV_EVENT_LONG_PRESSED,
                                                LV_EVENT_LONG_PRESSED_REPEAT };
        for (size_t i = 0; i < sizeof(TAPS) / sizeof(TAPS[0]); i++) {
            lv_indev_add_event_cb(s_indev, on_swipe_click, TAPS[i], NULL);
        }
        lv_timer_create(swipe_tick, LV_DEF_REFR_PERIOD, NULL);   /* a sample per LVGL read while down */
    }

    /* The mic ring (muse_mic_ring.h): painted into every area on its way to
     * the panel, over everything LVGL draws (on_flush_start). */
    lv_display_add_event_cb(lv_display_get_default(), on_flush_start, LV_EVENT_FLUSH_START, NULL);
#if CONFIG_MUSE_PLUSH175
    lv_display_add_event_cb(lv_display_get_default(), on_flush_finish_plush,
                            LV_EVENT_FLUSH_FINISH, NULL);
#endif
    s_mic_ring_ready = true;
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    muse_subs_ui_init();   /* Live call subtitles: their band, below the ring */
#endif
}

/* Shows or hides the mic ring when capture starts or stops, and draws it
 * again when its shape changes (the console's >ring.corner=N). LVGL's task. */
static void mic_ring_sync(void)
{
    static uint32_t gen;
    uint32_t g = muse_mic_ring_generation();
    if (s_mic_ring_ready && g != gen) {
        gen = g;
        invalidate_ring();   /* its band only, not the screen */
    }
}

#if CONFIG_MUSE_PLUSH175
/* 1.0.7 (ning): the status row yields, animated, and comes back.
 * The red mic ring (10 px, inner circle r223) covered the row's
 * top corners at y12 and still would at y17 (corner r230), so
 * while capture runs -- a call's open mic, a PTT hold -- the row
 * drops to y24 (corner r222, inside the ring; its bottom 56 just
 * meets the time's ink top, the time/date never move). The turn
 * dot (thinking/responding, mic off, ring off -- the two never
 * show together) sits at (233,23) over the battery's left edge,
 * so while it shows the dot spacer opens to 36 (row 185 wide:
 * Wi-Fi ends x198, battery starts x246, the dot's box x224-244
 * clear on both sides) and the row eases to y19 for the round
 * chord. Neither: y17, spacer closed, the centred pair. One
 * 240 ms ease for both motions, from wherever they currently are
 * (a state flipping mid-flight retargets, never jumps), and the
 * whole header band is invalidated each step so no icon residue
 * survives; the ring and dot are flush-painted over the result. */
#define PLUSH_STATUS_Y 20
#define PLUSH_STATUS_RING_Y 26
#define PLUSH_STATUS_DOT_Y 20
#define PLUSH_DOT_SPACER_W 36
static int s_plush_status_y = PLUSH_STATUS_Y;
static int s_plush_spacer_w;
static int s_plush_status_y_to = PLUSH_STATUS_Y;
static int s_plush_spacer_w_to;
static int s_plush_status_y_from = PLUSH_STATUS_Y;
static int s_plush_spacer_w_from;
static int s_plush_status_x, s_plush_status_x_to, s_plush_status_x_from;

static void plush_status_anim_exec(void *var, int32_t v)
{
    (void)var;
    s_plush_status_y = s_plush_status_y_from +
        (s_plush_status_y_to - s_plush_status_y_from) * (int)v / 256;
    s_plush_spacer_w = s_plush_spacer_w_from +
        (s_plush_spacer_w_to - s_plush_spacer_w_from) * (int)v / 256;
    s_plush_status_x = s_plush_status_x_from +
        (s_plush_status_x_to - s_plush_status_x_from) * (int)v / 256;
    if (s_plush_status_row) {
        lv_obj_align(s_plush_status_row, LV_ALIGN_TOP_MID,
                     s_plush_status_x, s_plush_status_y);
    }
    if (s_plush_dot_spacer) {
        lv_obj_set_width(s_plush_dot_spacer, s_plush_spacer_w);
    }
    lv_area_t header = { 128, 6, 338, 60 };
    lv_obj_invalidate_area(lv_layer_sys(), &header);
}

static void plush_status_layout_sync(void)
{
    if (!s_plush_status_row || !s_plush_dot_spacer) {
        return;
    }
    bool ring = muse_mic_ring_on();
    bool dot = muse_turn_dot_shown() != MUSE_TURN_DOT_OFF;
    int y_to = ring ? PLUSH_STATUS_RING_Y : dot ? PLUSH_STATUS_DOT_Y : PLUSH_STATUS_Y;
    int w_to = dot ? PLUSH_DOT_SPACER_W : 0;
    /* 1.0.8 (ning): dot dead centre, Wi-Fi left, battery right.
     * Battery unit (82) is wider than Wi-Fi (44), so a centred row
     * puts the spacer centre 19 left of screen centre; shift the
     * row right 19 while the dot shows and the dot sits exactly
     * between the two icons. */
    int x_to = dot ? 23 : 0;   /* (82-36)/2 since 1.0.10's narrower Wi-Fi */
    if (y_to == s_plush_status_y_to && w_to == s_plush_spacer_w_to &&
        x_to == s_plush_status_x_to) {
        return;
    }
    s_plush_status_y_from = s_plush_status_y;
    s_plush_spacer_w_from = s_plush_spacer_w;
    s_plush_status_x_from = s_plush_status_x;
    s_plush_status_y_to = y_to;
    s_plush_spacer_w_to = w_to;
    s_plush_status_x_to = x_to;
    lv_anim_delete(s_plush_status_row, plush_status_anim_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_plush_status_row);
    lv_anim_set_exec_cb(&a, plush_status_anim_exec);
    lv_anim_set_values(&a, 0, 256);
    lv_anim_set_duration(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}
#endif

#if CONFIG_MUSE_APP_VIEW
static atomic_int s_app_brightness;   /* an app's own, 0 for the person's setting */
#endif

static void apply_brightness(int pct)
{
    if (pct != s_brightness) {
        muse_board->set_brightness(pct);
        s_brightness = pct;
    }
}

bool muse_ui_dark(void)
{
    return s_dark;
}

bool muse_ui_settings_open(void)
{
#if CONFIG_MUSE_BAMBU175
    return s_settings_open;
#else
    return false;
#endif
}

bool muse_ui_settings_sliding(void)
{
#if CONFIG_MUSE_BAMBU175
    return s_settings_sliding;
#else
    return false;
#endif
}

/* A bottom-edge push-up is armed/claimed (closing Settings), or the
 * slide is moving: the settings list underneath must not detent-tick
 * for the first 28 px before the close claims the touch (ning
 * 2026-12-25: every push-up ticked). Any task. */
bool muse_ui_settings_close_drag(void)
{
#if CONFIG_MUSE_BAMBU175
    return s_settings_sliding || (s_setdrag_tracking && !s_setdrag_opening);
#else
    return false;
#endif
}

/* v61: a moving picture (pull-down, page drag, snap animation,
 * Settings up with its list scroll, push/alert image, volume
 * swipe) presents as one whole frame through the TE scheduler:
 * partial bands in these contexts merge into a single present
 * frame in queue_band, so no band seam can land in two refreshes. */
bool muse_ui_present_whole_frame(void)
{
#if CONFIG_MUSE_BAMBU175
    return s_setdrag_claimed || s_drag_claimed || s_settings_open || s_settings_closing ||
           s_settings_sliding ||
           atomic_load(&s_alert_on) || s_image_dsc.data != NULL ||
           s_volume_swiping || esp_timer_get_time() < s_present_anim_until_us;
#else
    return false;
#endif
}

/* A Live call or the gadget's own talk turn is on: no passcode lock until
 * the first screen-off after it ends. */
static bool passcode_busy(void)
{
    muse_mode_t m = muse_state_mode(NULL);
    bool turn = (m == MUSE_MODE_LISTENING || m == MUSE_MODE_THINKING || m == MUSE_MODE_SPEAKING) && muse_state_own_turn();
    bool call = muse_voice_in_call();
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    call = call || muse_call_owner_active();   /* an unproven one never does */
#endif
    return turn || call;
}


#if CONFIG_MUSE_BAMBU175
/*
 * v42 screen-off big clock, B1 sundial orbit / B2 obsidian hands
 * (ning picked both, Settings-selectable; previews in
 * from the preview (workspace/proactivity/clock-preview): black
 * ground, orange seconds ring, big HH:MM, weekday + date, Jinan
 * weather under it. It replaces true panel sleep while enabled
 * (Settings switch, default on): normal brightness (v47, ning), tap / Hey
 * Muse / push wakes to the face as before, and it turns upright
 * with the 360 rotation (the IMU keeps sampling while it shows --
 * muse_rotate175.c). With the switch off, or before the clock is
 * ever set, screen-off is the old true dark panel sleep.
 *
 * Time/weather: this Wi-Fi board's clock is only ever set by a
 * phone over BLE, which may never happen, so a small background
 * task fetches Jinan weather from Open-Meteo (no key) over HTTPS
 * and sets the clock from the response's Date header (UTC+8,
 * 24-hour) when it is unset or minutes out. Fetching is gated:
 * Wi-Fi up, nobody talking/listening, free PSRAM comfortable, at
 * most every 30 min after a success (5 min retry after a failure).
 * No weather yet: the weather line stays empty, never invented.
 */
static lv_obj_t *s_clock;
 * (2 bold / 4 weather / 5 image / 35 ribbon / 17 arc), first as
 * procedural redraws. v47 (ning explicitly approved 2026-12-19, own
 * rendering code and Barlow font subsets are ported directly
 * the weather artwork live in the watch175 data partition (mmap'd
 * only while the clock shows, like LingTTS), never embedded in the
 * app (PSRAM). Styles 0..4 = faces 2/4/5/35/17. */
#define CLOCK_STYLES 3   /* 曜白 + 天气 + 点阵; 节日不是样式 (1.28) */
static int s_clock_wx_code = -1;
static int s_clock_wx_temp, s_clock_wx_low, s_clock_wx_high, s_clock_wx_hum;
static bool s_clock_wx_valid;
static lv_image_dsc_t s_f5_dsc, s_wx_dsc;
static esp_partition_mmap_handle_t s_asset_map;
static const uint8_t *s_asset_base;
static uint32_t s_asset_total;
static bool s_asset_mapped, s_asset_bad;
static void clock175_img_release(void);
static bool s_clock_shown, s_clock_wake_hold;
static bool s_clock_enabled = true, s_clock_loaded;
/* v46 (ning): plugged-in always-on switch (default on) + the face
 * shows for ~5 min after screen-off, then true dark unless plugged
 * in with always-on. Preview: picking a style flashes it full
 * screen so the tap visibly does something. */
static bool s_clock_plugged_always = true;
static int64_t s_clock_sleep_since_us, s_clock_unplugged_since_us;
static bool s_clock_expired;
static int64_t s_clock_preview_until_us;
static int s_clock_style;   /* v55: always 0 = 曜白 */
static char s_clock_wx_text[48];
static SemaphoreHandle_t s_clock_wx_mux;
static int64_t s_clock_last_key = -1;
/* 1.16: the decoded weather icon (RGB565A8, PSRAM) used to be a
 * function-local static in clock175_wx_image(), so clock175_img_release()
 * could never free it: it stayed resident after leaving the weather
 * face and squeezed local TTS (1.15: captions only, memory short).
 * File scope now, freed on every hide path and on the pre-TTS request
 * below; the next weather draw re-decodes it. */
static uint8_t *s_wx_buf;
static int s_wx_buf_code = -1;
static bool s_wx_buf_night;
static uint32_t s_wx_buf_bytes;
/* 1.16 pre-TTS foreground release: the TTS worker is not the LVGL
 * task, so it only raises this flag; frame_tick_body (LVGL task)
 * does the actual free/munmap/cache-drop between draws. */
static atomic_bool s_clock_release_req;

/* 1.27 festival screensaver (ning): normally the fixed face; on a
 * festival date the clock face is replaced by that festival's base
 * image pulled from the NAS/HA www (festivals/<name>.bin, raw
 * 466x466 RGB565, background+circle pre-composited offline), with
 * time/date drawn dynamically here. Nothing resident off-festival:
 * the 434 KB buffer exists only while the clock shows, and every
 * hide / pre-TTS path frees it (clock175_img_release). Fetch
 * failure falls back to the normal face. 1.28 (ning): festival
 * is NOT a selectable style -- whatever face the user picked
 * (e.g. dot-matrix) stays normally, the festival image takes
 * over automatically on the festival day only, and the next day
 * the user's own face returns by itself. Manual preview is a
 * separate settings action (next festival, 20 s), never a
 * persistent style. */
#define FEST_BYTES (466 * 466 * 2)
typedef struct { const char *file; const char *cn; } fest_t;
static const fest_t FESTS[8] = {
    { "yuandan",  "\xe5\x85\x83\xe6\x97\xa6" },              /* 元旦 */
    { "chunjie",  "\xe6\x98\xa5\xe8\x8a\x82" },              /* 春节 */
    { "yuanxiao", "\xe5\x85\x83\xe5\xae\xb5" },              /* 元宵 */
    { "duanwu",   "\xe7\xab\xaf\xe5\x8d\x88" },              /* 端午 */
    { "zhongqiu", "\xe4\xb8\xad\xe7\xa7\x8b" },              /* 中秋 */
    { "guoqing",  "\xe5\x9b\xbd\xe5\xba\x86" },              /* 国庆 */
    { "dongzhi",  "\xe5\x86\xac\xe8\x87\xb3" },              /* 冬至 */
    { "shengdan", "\xe5\x9c\xa3\xe8\xaf\x9e" },              /* 圣诞 */
};
/* Lunar/solar-term dates 2026-2028 (fest idx, y, m, d); fixed
 * dates (元旦1/1 国庆10/1 圣诞12/25) are computed in code. */
/* chunjie (fest 1) shows on both 除夕 and 初一 per ning 2026-12-28:
 * 除夕 2026-02-16/2027-02-05/2028-01-25, 初一 the next day. */
static const struct { int8_t fest; int16_t y; int8_t m, d; } FEST_DATES[] = {
    {1,2026,2,16},{1,2026,2,17},{2,2026,3,3},{3,2026,6,19},{4,2026,9,25},{6,2026,12,22},
    {1,2027,2,5},{1,2027,2,6},{2,2027,2,20},{3,2027,6,9},{4,2027,9,15},{6,2027,12,22},
    {1,2028,1,25},{1,2028,1,26},{2,2028,2,9},{3,2028,5,28},{4,2028,10,3},{6,2028,12,21},
};
static uint8_t *s_fest_buf;
static lv_image_dsc_t s_fest_dsc;
static int s_fest_loaded = -1;          /* fest idx in s_fest_buf */
static atomic_bool s_fest_fetching;
static atomic_bool s_fest_ready;        /* fetch done -> tick redraws */
static int64_t s_fest_last_try_us;
static int s_fest_want = -1;            /* fest idx fetch task loads */
static int s_fest_preview = -1;         /* manual preview fest idx */
static int64_t s_fest_preview_until_us;

static int64_t fest_days(int y, int m, int d)
{
    int yy = y - (m <= 2);
    int era = (yy >= 0 ? yy : yy - 399) / 400;
    unsigned yoe = (unsigned)(yy - era * 400);
    unsigned doy = (153u * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe;
}
/* Festival index for a date, or -1. */
static int fest_on(int y, int m, int d)
{
    if (m == 1 && d == 1) return 0;
    if (m == 10 && d == 1) return 5;
    if (m == 12 && d == 25) return 7;
    for (unsigned i = 0; i < sizeof(FEST_DATES) / sizeof(FEST_DATES[0]); i++)
        if (FEST_DATES[i].y == y && FEST_DATES[i].m == m && FEST_DATES[i].d == d)
            return FEST_DATES[i].fest;
    return -1;
}
/* Next festival on/after today (manual 节日 style preview). */
static int fest_next(int y, int m, int d)
{
    int64_t today = fest_days(y, m, d), best = INT64_MAX;
    int best_fest = 7;
    static const int8_t FIXED[3][3] = { {0,1,1}, {5,10,1}, {7,12,25} };
    for (int yy = y; yy <= y + 1; yy++)
        for (int i = 0; i < 3; i++) {
            int64_t t = fest_days(yy, FIXED[i][1], FIXED[i][2]);
            if (t >= today && t < best) { best = t; best_fest = FIXED[i][0]; }
        }
    for (unsigned i = 0; i < sizeof(FEST_DATES) / sizeof(FEST_DATES[0]); i++) {
        int64_t t = fest_days(FEST_DATES[i].y, FEST_DATES[i].m, FEST_DATES[i].d);
        if (t >= today && t < best) { best = t; best_fest = FEST_DATES[i].fest; }
    }
    return best_fest;
}
/* Which festival the clock should show now, or -1 for fixed face. */
static int fest_effective(const struct tm *tm, bool time_ok)
{
    if (!time_ok) return -1;
    int y = tm->tm_year + 1900, m = tm->tm_mon + 1, d = tm->tm_mday;
    int today = fest_on(y, m, d);
    if (today >= 0) return today;   /* festival day: auto, any style */
    if (s_fest_preview >= 0 &&
        esp_timer_get_time() < s_fest_preview_until_us)
        return s_fest_preview;      /* manual preview only */
    return -1;                      /* else the user's own face */
}
static void fest_fetch_task(void *arg)
{
    (void)arg;
    int fest = s_fest_want;
    char host[64];
    muse_bambu175_host(host, sizeof(host));
    uint8_t *buf = NULL;
    bool ok = false;
    if (host[0] && fest >= 0 && fest < 8) {
        char url[160];
        snprintf(url, sizeof(url), "http://%s/local/muse175/festivals/%s.bin",
                 host, FESTS[fest].file);
        esp_http_client_config_t cfg = {
            .url = url, .timeout_ms = 10000,
            .buffer_size = 4096, .buffer_size_tx = 1024,
        };
        esp_http_client_handle_t http = esp_http_client_init(&cfg);
        if (http && esp_http_client_open(http, 0) == ESP_OK) {
            int64_t total = esp_http_client_fetch_headers(http);
            int status = esp_http_client_get_status_code(http);
            ESP_LOGI(TAG, "fest175: GET %s -> %d total %lld", url, status,
                     (long long)total);
            if (status == 200 && total == FEST_BYTES) {
                buf = heap_caps_malloc(FEST_BYTES,
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                int64_t done = 0, last_us = esp_timer_get_time();
                while (buf && done < total) {
                    int n = esp_http_client_read(http, (char *)buf + done,
                                                 (int)(total - done > 16384
                                                       ? 16384 : total - done));
                    if (n > 0) { done += n; last_us = esp_timer_get_time(); }
                    else if (n < 0 || esp_timer_get_time() - last_us > 10000000)
                        break;
                }
                ok = buf && done == total;
                if (!ok) { heap_caps_free(buf); buf = NULL; }
            }
        }
        if (http) esp_http_client_cleanup(http);
    }
    if (ok && (!s_clock_shown || s_fest_want != fest)) {
        heap_caps_free(buf); buf = NULL; ok = false;  /* hidden mid-fetch */
    }
    if (ok) {
        /* Publish: old buffer (other festival) goes back first. The
         * LVGL task only reads s_fest_buf in on_clock_draw, and the
         * clock is showing this festival, so swap then flag redraw. */
        heap_caps_free(s_fest_buf);
        s_fest_buf = buf;
        s_fest_loaded = fest;
        memset(&s_fest_dsc, 0, sizeof(s_fest_dsc));
        s_fest_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_fest_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        s_fest_dsc.header.w = 466;
        s_fest_dsc.header.h = 466;
        s_fest_dsc.header.stride = 466 * 2;
        s_fest_dsc.data_size = FEST_BYTES;
        s_fest_dsc.data = buf;
        atomic_store(&s_fest_ready, true);
        ESP_LOGI(TAG, "fest175: %s loaded, free PSRAM %u", FESTS[fest].file,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    } else {
        ESP_LOGW(TAG, "fest175: fetch failed (fest %d), fixed face stays", fest);
    }
    atomic_store(&s_fest_fetching, false);
    vTaskDelete(NULL);
}
/* LVGL task (clock tick): start a fetch when the festival face is
 * wanted but not resident. Never competes with a voice turn. */
static void fest_maybe_fetch(int fest)
{
    if (fest < 0 || s_fest_loaded == fest) return;
    if (atomic_load(&s_fest_fetching)) return;
    int64_t now = esp_timer_get_time();
    if (s_fest_last_try_us && now - s_fest_last_try_us < 10000000) return;
    muse_wifi_status_t w;
    muse_wifi_status(&w);
    if (w.state != MUSE_WIFI_CONNECTED) return;
    muse_mode_t mode = muse_state_mode(NULL);
    if (mode == MUSE_MODE_SPEAKING || mode == MUSE_MODE_LISTENING ||
        muse_voice_in_call()) return;
#if CONFIG_MUSE_LINGTTS175
    if (muse_lingtts175_speaking()) return;
#endif
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 600 * 1024) return;
    s_fest_want = fest;
    s_fest_last_try_us = now;
    atomic_store(&s_fest_fetching, true);
    if (xTaskCreate(fest_fetch_task, "fest175", 8192, NULL, 3, NULL) != pdPASS)
        atomic_store(&s_fest_fetching, false);
}
LV_FONT_DECLARE(font_wf_semibold_56);

/* 1.16 memory trace (ning: foreground-only loading): one line at
 * weather-face enter/exit, back-to-main and pre-TTS, so a hardware
 * log shows exactly what the face holds and returns. */
static void clock175_log_psram(const char *where)
{
    ESP_LOGI(TAG, "clock175 mem %s: free PSRAM %u largest %u (style %d shown %d wx_buf %u mapped %d)",
             where,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             s_clock_style, s_clock_shown ? 1 : 0,
             (unsigned)s_wx_buf_bytes, s_asset_mapped ? 1 : 0);
}

bool muse_ui_clock175_enabled(void)
{
    if (!s_clock_loaded) {
        s_clock_loaded = true;
        nvs_handle_t h;
        /* READWRITE for the one-time 1.29 migration below; the reads
         * are the same as before. */
        if (nvs_open("clock175", NVS_READWRITE, &h) == ESP_OK) {
            uint8_t v;
            if (nvs_get_u8(h, "on", &v) == ESP_OK) s_clock_enabled = v != 0;
            if (nvs_get_u8(h, "plug", &v) == ESP_OK) s_clock_plugged_always = v != 0;
            /* 1.29: the battery double-tap switch is gone and true-dark
             * low-power pause on battery is forced; erase its NVS item
             * so a stale "on" cannot outlive the switch. */
            if (nvs_erase_key(h, "dtbat") == ESP_OK) {
                nvs_commit(h);
                ESP_LOGI(TAG, "clock175: erased the removed battery double-tap NVS item (dtbat)");
            }
            /* v53: only 曜白/雪山/珊瑚. New key style3 (0..2).
             * Migrate style2 (0=2大字,1=4天气,2=5图片,3=35色带,4=17弧线):
             * kept faces map 0->0, 2->1, 3->2; removed 1/4 -> 曜白.
             * Older style (0 B1,1 B2,2..6 faces) likewise. */
            if (nvs_get_u8(h, "style3", &v) == ESP_OK && v <= 3) {
                /* 1.28: old style 3 was 节日, no longer a style;
                 * migrate to dot-matrix (ning's usual face). */
                s_clock_style = v == 3 ? 2 : v;
            } else if (nvs_get_u8(h, "style2", &v) == ESP_OK && v < 5) {
                static const int8_t MIG[5] = {0, 0, 0, 0, 0};
                s_clock_style = MIG[v];
            } else if (nvs_get_u8(h, "style", &v) == ESP_OK && v >= 2 && v < 7) {
                static const int8_t MIG[5] = {0, 0, 0, 0, 0};
                s_clock_style = MIG[v - 2];
            }
            nvs_close(h);
        }
    }
    return s_clock_enabled;
}

void muse_ui_clock175_set_enabled(bool on)
{
    (void)muse_ui_clock175_enabled();
    s_clock_enabled = on;
    nvs_handle_t h;
    if (nvs_open("clock175", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "on", on ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "clock175: screen-off big clock %s", on ? "on" : "off (true dark sleep)");
}

bool muse_ui_clock175_plugged_always(void)
{
    (void)muse_ui_clock175_enabled();
    return s_clock_plugged_always;
}

void muse_ui_clock175_set_plugged_always(bool on)
{
    (void)muse_ui_clock175_enabled();
    s_clock_plugged_always = on;
    nvs_handle_t h;
    if (nvs_open("clock175", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "plug", on ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "clock175: plugged always-on %s", on ? "on" : "off");
}

/* 1.35: Display > Night sleep: inside the scheduled window the screen-off
 * clock stays hidden (true dark, panel off) and Wi-Fi may nap on battery.
 * Uses local time; before the clock is ever set there is nothing to
 * schedule on and the window is inactive. */
bool muse_ui_night_sleep_active(void)
{
#if CONFIG_MUSE_BAMBU175
    if (!muse_settings_night_sleep()) {
        return false;
    }
    struct tm tm;
    if (!muse_clock_local(&tm)) {
        return false;
    }
    int now = tm.tm_hour * 60 + tm.tm_min;
    int start = muse_settings_night_start_min();
    int end = muse_settings_night_end_min();
    if (start == end) {
        return false;
    }
    return start < end ? (now >= start && now < end) : (now >= start || now < end);
#else
    return false;
#endif
}

int muse_ui_clock175_style(void)
{
    (void)muse_ui_clock175_enabled();
    return s_clock_style;
}

void muse_ui_clock175_set_style(int style)
{
    (void)muse_ui_clock175_enabled();
    s_clock_style = (style >= 0 && style < CLOCK_STYLES) ? style : 0;
    nvs_handle_t h;
    if (nvs_open("clock175", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "style3", (uint8_t)s_clock_style);
        nvs_commit(h);
        nvs_close(h);
    }
    s_clock_last_key = -1;
    if (s_clock) lv_obj_invalidate(s_clock);
    static const char *const NAMES[CLOCK_STYLES] = { "yaobai", "weather", "dot" };
    ESP_LOGI(TAG, "clock175: style %s", NAMES[s_clock_style]);
}

void muse_ui_clock175_preview(void)
{
    if (!s_clock) return;
    s_clock_preview_until_us = esp_timer_get_time() + 3000000;
    s_clock_shown = true;
    s_clock_last_key = -1;
    lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(s_clock);
    lv_obj_move_foreground(s_clock);
    ESP_LOGI(TAG, "clock175: preview style %d", s_clock_style);
    clock175_log_psram("enter preview");
}

/* 1.28: manual festival preview (settings action, not a style):
 * shows today/next festival for 20 s to allow the LAN fetch;
 * the user's picked face is untouched and returns after. */
void muse_ui_clock175_fest_preview(void)
{
    if (!s_clock) return;
    struct tm tm;
    if (!muse_clock_local(&tm)) return;
    int y = tm.tm_year + 1900, m = tm.tm_mon + 1, d = tm.tm_mday;
    int today = fest_on(y, m, d);
    s_fest_preview = today >= 0 ? today : fest_next(y, m, d);
    s_fest_preview_until_us = esp_timer_get_time() + 20000000;
    s_fest_last_try_us = 0;   /* fetch immediately */
    s_clock_preview_until_us = s_fest_preview_until_us;
    s_clock_shown = true;
    s_clock_last_key = -1;
    lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(s_clock);
    lv_obj_move_foreground(s_clock);
    ESP_LOGI(TAG, "clock175: festival preview %s", FESTS[s_fest_preview].file);
}

bool muse_ui_clock175_showing(void)
{
    return s_clock_shown;
}

static void on_clock_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED && s_clock_preview_until_us &&
        !muse_state_asleep()) {
        s_clock_preview_until_us = 0;
        s_clock_shown = false;
        lv_obj_add_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
        clock175_img_release();
    } else if (muse_state_asleep()) {
        /* 1.19: screen-off clock wakes on double-tap only; the
         * detector reports on the second release, overlay still up,
         * so that release cannot land underneath. */
        if (double_tap_feed(code, "clock")) {
            s_clock_wake_hold = true;
            muse_state_set_asleep(false);
            s_clock_wake_hold = false;
            s_clock_shown = false;
            lv_obj_add_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
            clock175_img_release();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        s_clock_wake_hold = false;
        if (!muse_state_asleep() && s_clock) {
            s_clock_shown = false;
            lv_obj_add_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
            clock175_img_release();
        }
    }
}

/* v47 asset blob (watch175 partition, mmap'd only while the clock
 * shows): 64B header "W175" ver2, face5 raw RGB565 (original TYPE
 * background JPEG decoded offline), weather artwork directory +
 * original compressed icon bytes. Bad/missing asset: faces still
 * draw without image/icon, never a crash. */
static uint32_t asset_u32(const uint8_t *p)
{
    uint32_t v; memcpy(&v, p, 4); return v;
}
static uint16_t asset_u16(const uint8_t *p)
{
    uint16_t v; memcpy(&v, p, 2); return v;
}
static void clock175_asset_ensure(void)
{
    if (s_asset_mapped || s_asset_bad) return;
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x42, "watch175");
    const void *ptr = NULL;
    if (!part || esp_partition_mmap(part, 0, part->size,
                                    ESP_PARTITION_MMAP_DATA, &ptr,
                                    &s_asset_map) != ESP_OK || !ptr) {
        s_asset_bad = true;
        ESP_LOGW(TAG, "clock175: watch175 partition missing/unmappable");
        return;
    }
    const uint8_t *h = ptr;
    uint16_t ver = asset_u16(h + 4);
    uint32_t total = asset_u32(h + 8);
    if (memcmp(h, "W175", 4) || ver != 2 || total < 64 || total > part->size) {
        esp_partition_munmap(s_asset_map);
        s_asset_bad = true;
        ESP_LOGW(TAG, "clock175: watch175 asset header bad (ver %u total %u)",
                 ver, (unsigned)total);
        return;
    }
    s_asset_base = h;
    s_asset_total = total;
    s_asset_mapped = true;
    ESP_LOGI(TAG, "clock175: watch175 assets mmap %u bytes", (unsigned)total);
}
static const lv_image_dsc_t *clock175_face5_image(void)
{
    clock175_asset_ensure();
    if (!s_asset_mapped) return NULL;
    uint32_t off = asset_u32(s_asset_base + 16), len = asset_u32(s_asset_base + 20);
    uint16_t w = asset_u16(s_asset_base + 24), hh = asset_u16(s_asset_base + 26);
    if (!w || !hh || off + len > s_asset_total || len < (uint32_t)w * hh * 2)
        return NULL;
    memset(&s_f5_dsc, 0, sizeof(s_f5_dsc));
    s_f5_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_f5_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_f5_dsc.header.w = w;
    s_f5_dsc.header.h = hh;
    s_f5_dsc.header.stride = w * 2;
    s_f5_dsc.data_size = (size_t)w * hh * 2;
    s_f5_dsc.data = s_asset_base + off;
    return &s_f5_dsc;
}
static const lv_image_dsc_t *clock175_wx_image(int code, bool night)
{
    clock175_asset_ensure();
    if (!s_asset_mapped) return NULL;
    uint32_t dir = asset_u32(s_asset_base + 28);
    uint16_t count = asset_u16(s_asset_base + 32);
    uint16_t entry_len = asset_u16(s_asset_base + 34);
    if (entry_len < 24 || dir + (uint32_t)count * entry_len > s_asset_total)
        return NULL;
    const uint8_t *best = NULL;
    for (int pass = 0; pass < 2 && !best; pass++) {
        for (int i = 0; i < count; i++) {
            const uint8_t *e = s_asset_base + dir + i * entry_len;
            int16_t ecode; memcpy(&ecode, e, 2);
            if (ecode != code) continue;
            if (pass == 0 && (e[2] != 0) != night) continue;
            best = e;
            break;
        }
    }
    if (!best) return NULL;
    uint32_t off = asset_u32(best + 12), len = asset_u32(best + 16);
    if (off + len > s_asset_total || len < 12) return NULL;
    /* 1.12 root cause: artwork is LVGL RLE-compressed RGB565, but
     * LV_BIN_DECODER_RAM_LOAD/LV_USE_RLE were never enabled (enabling
     * them hits an LVGL -Werror format bug), so the icon silently
     * never drew (v52 hardware, 1.11 blank face). Decode the RLE
     * here (blk=2) into RGB565A8, black -> transparent so the icon
     * sits on the background image; cache one icon in PSRAM. */
    uint16_t w = asset_u16(best + 4), hh = asset_u16(best + 6);
    if (s_wx_buf && s_wx_buf_code == code && s_wx_buf_night == night &&
        s_wx_dsc.header.w == w && s_wx_dsc.header.h == hh)
        return &s_wx_dsc;
    const uint8_t *src = s_asset_base + off;
    uint32_t method = asset_u32(src), csize = asset_u32(src + 4);
    uint32_t dsize = asset_u32(src + 8);
    if (method != 1 || csize + 12 != len || dsize != (uint32_t)w * hh * 2)
        return NULL;
    uint32_t total = dsize + (uint32_t)w * hh;   /* colour + alpha */
    uint8_t *buf = heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = heap_caps_malloc(total, MALLOC_CAP_8BIT);
    if (!buf) return NULL;
    const uint8_t *in = src + 12, *in_end = in + csize;
    uint8_t *out = buf, *out_end = buf + dsize;
    while (in < in_end && out < out_end) {
        uint8_t ctrl = *in++;
        if (ctrl & 0x80) {
            uint32_t n = 2u * (ctrl & 0x7f);
            if (in + n > in_end || out + n > out_end) break;
            memcpy(out, in, n); in += n; out += n;
        } else {
            if (in + 2 > in_end || out + 2u * ctrl > out_end) break;
            for (int i = 0; i < ctrl; i++) { memcpy(out, in, 2); out += 2; }
            in += 2;
        }
    }
    if (out != out_end) { heap_caps_free(buf); return NULL; }
    uint8_t *alpha = buf + dsize;
    for (uint32_t i = 0; i < (uint32_t)w * hh; i++) {
        uint16_t v; memcpy(&v, buf + i * 2, 2);
        int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
        int m = r * 8; if (g * 4 > m) m = g * 4; if (b * 8 > m) m = b * 8;
        alpha[i] = m > 255 ? 255 : (uint8_t)m;
    }
    heap_caps_free(s_wx_buf);
    s_wx_buf = buf; s_wx_buf_code = code; s_wx_buf_night = night;
    s_wx_buf_bytes = total;
    memset(&s_wx_dsc, 0, sizeof(s_wx_dsc));
    s_wx_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_wx_dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    s_wx_dsc.header.w = w;
    s_wx_dsc.header.h = hh;
    s_wx_dsc.header.stride = w * 2;
    s_wx_dsc.data_size = total;
    s_wx_dsc.data = buf;
    ESP_LOGI(TAG, "clock175: wx icon code %d night %d decoded %ux%u",
             code, night, w, hh);
    return &s_wx_dsc;
}
/* LVGL task only (hide paths, frame tick). 1.16: return everything
 * the weather face holds -- decoded icon buffer, LVGL image-cache
 * entries for the icon/background descriptors, and the watch175
 * partition mmap (its window also counts against PSRAM capacity).
 * The background pixels themselves are mmap'd flash, never copied.
 * Safe while the clock is still showing (pre-TTS request): the
 * rendered frame stays up, and the next draw re-mmaps/re-decodes
 * via on_clock_draw. Idempotent; logs only when something went. */
static void clock175_img_release(void)
{
    bool had_wx = s_wx_buf != NULL;
    bool had_map = s_asset_mapped;
    bool had_fest = s_fest_buf != NULL;
    if (!had_wx && !had_map && !had_fest) return;
    /* Drop cache entries before the pixels they may reference go.
     * CONFIG_LV_CACHE_DEF_SIZE=0 in this build, so today this is a
     * no-op; it keeps the release correct if the cache is enabled. */
    lv_image_cache_drop(&s_wx_dsc);
    lv_image_cache_drop(&s_f5_dsc);
    lv_image_cache_drop(&s_fest_dsc);
    heap_caps_free(s_fest_buf);
    s_fest_buf = NULL;
    s_fest_loaded = -1;
    s_fest_dsc.data = NULL;
    s_fest_last_try_us = 0;   /* refetch on next festival showing */
    s_fest_want = -1;         /* in-flight fetch drops its buffer */
    heap_caps_free(s_wx_buf);
    s_wx_buf = NULL;
    s_wx_buf_code = -1;
    s_wx_dsc.data = NULL;
    s_f5_dsc.data = NULL;
    if (had_map) {
        esp_partition_munmap(s_asset_map);
        s_asset_mapped = false;
        s_asset_base = NULL;
        s_asset_total = 0;
    }
    clock175_log_psram("released (exit/back-to-main/pre-TTS)");
    s_wx_buf_bytes = 0;   /* after the log: it reports what went back */
}

/* 1.16: any task (the TTS worker before it allocates its arenas).
 * True when something is resident and the caller should wait for
 * muse_ui_clock175_release_done(); false when there is nothing to
 * return, so speech is not delayed a frame for nothing.
 * 1.20: the full-screen picture counts as resident too -- its
 * 434 KB buffer used to stay until tapped away, squeezing the
 * next long TTS sentence into captions only. Speech starting
 * takes the picture down (clock175_release_poll); the next pushed
 * image reallocates the buffer in muse_ui_image_draw(). */
bool muse_ui_clock175_release_request(void)
{
    if (!s_wx_buf && !s_asset_mapped && !s_image_buf && !s_fest_buf) return false;
    atomic_store(&s_clock_release_req, true);
    return true;
}
bool muse_ui_clock175_release_done(void)
{
    return !atomic_load(&s_clock_release_req);
}
/* 1.0.2: same release, waited on -- for the chat-session connect
 * and the first voice-call allocation, which 1.0.1 starved beside
 * the plush buffer. Foreground residents (weather/festival/full-
 * screen picture, up to ~434 KB) go back to PSRAM first; the plush
 * character itself is never released, so the theme holds through
 * the call. Any task; bounded wait, then proceed either way. */
void muse_ui_foreground_release_wait(int timeout_ms)
{
    if (!muse_ui_clock175_release_request()) {
        return;
    }
    int waited_ms = 0;
    while (!muse_ui_clock175_release_done() && waited_ms < timeout_ms) {
        vTaskDelay(pdMS_TO_TICKS(5));
        waited_ms += 5;
    }
    ESP_LOGI(TAG, "foreground release %s after %d ms: free PSRAM %u largest %u",
             muse_ui_clock175_release_done() ? "done" : "TIMED OUT", waited_ms,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}
/* Frame tick (LVGL task): service the pre-TTS request between
 * draws. Also drops image-cache entries for the avatar face
 * descriptors -- cache only; the avatar stays foreground. With
 * the image cache disabled this costs nothing; if it is ever
 * enabled, raw RGB565 re-decode is a re-reference, not a JPEG
 * decode, so no visible stall is expected.
 * 1.20: the full-screen picture is the exception -- TTS starting
 * hides and frees it (434 KB) through the same image_hide_locked()
 * as a tap, so object/descriptor/buffer/alert state stay
 * consistent and the next image rebuilds from scratch. */
static void clock175_release_poll(void)
{
    if (!atomic_exchange(&s_clock_release_req, false)) return;
    clock175_img_release();
    if (s_image_buf) {
        lv_image_cache_drop(&s_image_dsc);   /* before the pixels go */
        image_hide_locked();
        ESP_LOGI(TAG, "1.20 pre-TTS: picture released, free PSRAM %u largest %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
    lv_image_cache_drop(&s_face_bg_dsc);
    lv_image_cache_drop(&s_face_plain_dsc);
}

static void on_clock_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target_obj(e), &area);
    muse_sr_data_t data;
    memset(&data, 0, sizeof(data));
    data.time_ok = muse_clock_local(&data.time);
    if (!data.time_ok) {
        memset(&data.time, 0, sizeof(data.time));
        data.time.tm_mday = 1;
    }
    if (s_clock_wx_mux && xSemaphoreTake(s_clock_wx_mux, 0) == pdTRUE) {
        data.weather_valid = s_clock_wx_valid;
        data.temperature = s_clock_wx_temp;
        data.low = s_clock_wx_low;
        data.high = s_clock_wx_high;
        data.humidity = s_clock_wx_hum;
        data.code = s_clock_wx_code;
        xSemaphoreGive(s_clock_wx_mux);
    }
    int fest_pre = fest_effective(&data.time, data.time_ok);
    if (s_clock_style == 1 && fest_pre < 0) {
        data.image = clock175_face5_image();   /* 1.12: weather bg */
        if (data.weather_valid)
            data.wx_image = clock175_wx_image(data.code,
                data.time.tm_hour < 6 || data.time.tm_hour >= 18);
    }
    muse_power_t pw = muse_state_power();
    data.battery_valid = pw.battery_pct >= 0;
    data.battery = pw.battery_pct;
    data.charging = pw.charging;
    /* 1.27: festival face when resident; else fixed face (fetch is
     * kicked from clock175_tick, redraw on s_fest_ready). */
    int fest = fest_effective(&data.time, data.time_ok);
    if (fest >= 0 && s_fest_buf && s_fest_loaded == fest) {
        lv_draw_image_dsc_t image; lv_draw_image_dsc_init(&image);
        image.src = &s_fest_dsc;
        image.pivot = (lv_point_t){0, 0};
        image.scale_x = image.scale_y = 256;
        lv_area_t full = {area.x1, area.y1, area.x1 + 465, area.y1 + 465};
        lv_draw_image(layer, &image, &full);
        char tbuf[16], dbuf[48];
        if (data.time_ok)
            snprintf(tbuf, sizeof(tbuf), "%02d:%02d",
                     data.time.tm_hour, data.time.tm_min);
        else
            snprintf(tbuf, sizeof(tbuf), "--:--");
        snprintf(dbuf, sizeof(dbuf), "%d\xe6\x9c\x88%d\xe6\x97\xa5 %s",
                 data.time.tm_mon + 1, data.time.tm_mday, FESTS[fest].cn);
        lv_draw_label_dsc_t l; lv_draw_label_dsc_init(&l);
        l.color = lv_color_hex(0xFFF8E8); l.align = LV_TEXT_ALIGN_CENTER;
        l.font = &font_wf_semibold_56; l.text = tbuf; l.text_local = 1;
        lv_area_t ta = {area.x1, area.y1 + 306, area.x1 + 465, area.y1 + 306 + 70};
        lv_draw_label(layer, &l, &ta);
        l.color = lv_color_hex(0xECC780);
        l.font = caption_font(); l.text = dbuf;  /* Montserrat+CJK fallback: digits+中文 */
        lv_area_t da = {area.x1, area.y1 + 388, area.x1 + 465, area.y1 + 388 + 30};
        lv_draw_label(layer, &l, &da);
        return;
    }
    muse_sr_render(layer, &area, s_clock_style, &data);
}

static void build_clock175(void)
{
    s_clock_wx_mux = xSemaphoreCreateMutex();
    s_clock = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_clock);
    lv_obj_set_size(s_clock, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s_clock, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_clock, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_clock, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_clock, on_clock_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_clock, on_clock_event, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_clock, on_clock_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_clock, on_clock_event, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(s_clock, on_clock_draw, LV_EVENT_DRAW_MAIN, NULL);
    (void)muse_ui_clock175_enabled();
}

/* LVGL task, while the clock shows (from update_sleep, which the
 * frame tick reaches even while dark). Invalidate only when what
 * the face shows changes: per second for ribbon/hand (second
 * marks/hands), per minute otherwise, plus weather/battery. */
static void clock175_tick(void)
{
    if (!s_clock_shown || !s_clock) return;
    struct tm tm;
    bool time_ok = muse_clock_local(&tm);
    int fest = fest_effective(&tm, time_ok);
    fest_maybe_fetch(fest);
    if (atomic_exchange(&s_fest_ready, false)) s_clock_last_key = -1;
    if (!time_ok) memset(&tm, 0, sizeof(tm));
    muse_power_t pw = muse_state_power();
    int64_t key = (int64_t)(s_clock_style + (fest + 1) * 8 +
                            (s_fest_loaded == fest && fest >= 0 ? 64 : 0)) << 56 |
                  (int64_t)(time_ok ? 1 : 0) << 55 |
                  (int64_t)(pw.charging ? 1 : 0) << 54 |  /* dot-face battery arc recolours on plug */
                  (int64_t)tm.tm_yday << 40 | (int64_t)tm.tm_hour << 32 |
                  (int64_t)tm.tm_min << 24 |
                  (int64_t)((s_clock_wx_temp + 64) & 0xff) << 16 |
                  (int64_t)(s_clock_wx_valid ? (s_clock_wx_code + 1) : 0) << 8 |
                  (pw.battery_pct & 0xff);
    /* 1.0.9 (ning): dot face colon blinks per second -- repaint
     * only the colon box, not the whole face. */
    static int s_colon_parity = -1;
    int parity = (s_clock_style == 2 && fest < 0 && time_ok) ? (tm.tm_sec & 1) : -1;
    if (key == s_clock_last_key) {
        if (parity >= 0 && parity != s_colon_parity) {
            s_colon_parity = parity;
            lv_area_t colon = {220, 178, 246, 230};
            lv_obj_invalidate_area(s_clock, &colon);
        }
        return;
    }
    s_clock_last_key = key;
    s_colon_parity = parity;
    lv_obj_invalidate(s_clock);
}

typedef struct {
    char body[4096];
    size_t len;
    char date[64];
} clock_http_t;

static esp_err_t on_clock_http(esp_http_client_event_t *evt)
{
    clock_http_t *c = evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_HEADER && evt->header_key &&
        !strcasecmp(evt->header_key, "Date") && evt->header_value) {
        strlcpy(c->date, evt->header_value, sizeof(c->date));
    } else if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data_len > 0 &&
               c->len + (size_t)evt->data_len < sizeof(c->body)) {
        memcpy(c->body + c->len, evt->data, (size_t)evt->data_len);
        c->len += (size_t)evt->data_len;
        c->body[c->len] = '\0';
    }
    return ESP_OK;
}

/* "Sat, 19 Dec 2026 13:05:00 GMT" -> unix seconds, 0 if unreadable. */
static int64_t clock_parse_date(const char *s)
{
    static const char *const MON[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                       "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int day, year, hh, mm, ss;
    char mon[4] = { 0 };
    if (sscanf(s, "%*3s, %d %3s %d %d:%d:%d", &day, mon, &year, &hh, &mm, &ss) != 6) return 0;
    int month = 0;
    for (int i = 0; i < 12; i++) if (!strcmp(mon, MON[i])) month = i + 1;
    if (!month || day < 1 || day > 31 || year < 2024 || year > 2100) return 0;
    /* Days from civil (Howard Hinnant's algorithm). */
    int y = year - (month <= 2);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    return days * 86400 + hh * 3600 + mm * 60 + ss;
}

static const char *clock_wx_desc(int code)
{
    switch (code) {
    case 0: return "\xe6\x99\xb4";                    /* clear */
    case 1: case 2: return "\xe5\xa4\x9a\xe4\xba\x91"; /* partly cloudy */
    case 3: return "\xe9\x98\xb4";                    /* overcast */
    case 45: case 48: return "\xe9\x9b\xbe";          /* fog */
    case 51: case 53: case 55: return "\xe6\xaf\x9b\xe6\xaf\x9b\xe9\x9b\xa8";
    case 56: case 57: case 66: case 67: return "\xe5\x86\xbb\xe9\x9b\xa8";
    case 61: case 63: case 65: return "\xe9\x9b\xa8"; /* rain */
    case 71: case 73: case 75: case 77: return "\xe9\x9b\xaa"; /* snow */
    case 80: case 81: case 82: return "\xe9\x98\xb5\xe9\x9b\xa8";
    case 85: case 86: return "\xe9\x98\xb5\xe9\x9b\xaa";
    case 95: return "\xe9\x9b\xb7\xe9\x98\xb5\xe9\x9b\xa8";
    case 96: case 99: return "\xe9\x9b\xb7\xe9\x98\xb5\xe9\x9b\xa8\xe5\x86\xb0\xe9\x9b\xb9";
    default: return "";
    }
}

/* "2026-12-20T08:12" (Asia/Shanghai) -> unix seconds, 0 if bad. */
static int64_t clock_parse_local(const char *s)
{
    int y, mo, d, hh, mm;
    if (!s || sscanf(s, "%d-%d-%dT%d:%d", &y, &mo, &d, &hh, &mm) != 5) return 0;
    if (y < 2024 || y > 2100 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    char buf[40];
    static const char *const MON[] = { "Jan","Feb","Mar","Apr","May","Jun",
                                       "Jul","Aug","Sep","Oct","Nov","Dec" };
    snprintf(buf, sizeof(buf), "Sat, %d %s %d %02d:%02d:00 GMT", d, MON[mo-1], y, hh, mm);
    int64_t v = clock_parse_date(buf);
    return v > 0 ? v - 8 * 3600 : 0;
}

/* v50 root cause: SNTP is already initialised at boot by
 * noise_device_key_time_init() (time.facebook.com, for device-key
 * attestation), so v49's second esp_netif_sntp_init() always
 * failed and its callback was never installed -- and even a
 * successful system SNTP sync never set muse_clock's synced flag,
 * so the face stayed --:-- (only the colon showed). Fix: keep the
 * original callback (attestation needs it), just point the
 * existing SNTP at ntp.aliyun.com and restart it, then poll the
 * system clock and stamp muse_clock ourselves. Plus a plain-HTTP
 * Date fallback (TCP, no TLS heap, no UDP) in case NTP/UDP is
 * blocked on ning's proxied Wi-Fi. */
static bool clock_stamp_system(const char *src)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (tv.tv_sec <= 1700000000) return false;
    struct tm tm;
    if (muse_clock_local(&tm)) return true;   /* already stamped */
    muse_clock_set((int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000,
                   true, 480, true, 1, true);
    ESP_LOGI(TAG, "clock175: clock set from %s (UTC+8)", src);
    return true;
}
/* 1.06: periodic re-sync. clock_stamp_system() above is one-shot
 * (already stamped -> return), and the weather path only corrected
 * >180 s, so a clock running 2-3 min fast (light-sleep RTC drift
 * after unplugging) was never pulled back. The force variant
 * compares against the system clock and re-stamps on >2 s drift. */
static bool clock_stamp_system_force(const char *src)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (tv.tv_sec <= 1700000000) return false;
    int64_t sys_ms = (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
    int64_t have_ms;
    int16_t off;
    uint8_t fl;
    muse_clock_get(&have_ms, &off, &fl);
    if (have_ms != INT64_MIN && llabs(sys_ms - have_ms) <= 2000) return true;
    muse_clock_set(sys_ms, true, 480, true, 1, true);
    ESP_LOGI(TAG, "clock175: clock re-synced from %s (drift %lld ms)",
             src, have_ms == INT64_MIN ? 0LL : (long long)(sys_ms - have_ms));
    return true;
}
static bool clock_sntp_try(void)
{
    if (clock_stamp_system("system SNTP")) return true;
    static bool repointed;
    if (!repointed) {
        repointed = true;
        if (esp_sntp_enabled()) {
            /* Already running (boot init): repoint + restart. The
             * sync callback stays the attestation one on purpose. */
            esp_sntp_setservername(0, "ntp.aliyun.com");
            esp_sntp_restart();
            ESP_LOGI(TAG, "clock175: SNTP repointed to ntp.aliyun.com");
        } else {
            esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
            esp_err_t err = esp_netif_sntp_init(&cfg);
            ESP_LOGI(TAG, "clock175: SNTP init %s", esp_err_to_name(err));
            if (err != ESP_OK) return false;
        }
    } else if (esp_sntp_enabled()) {
        esp_sntp_restart();
    }
    esp_err_t w = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(8000));
    ESP_LOGI(TAG, "clock175: SNTP wait %s", esp_err_to_name(w));
    return clock_stamp_system("SNTP");
}

/* 1.06: re-run SNTP even when already stamped (periodic re-sync). */
static bool clock_sntp_resync(void)
{
    if (esp_sntp_enabled()) {
        esp_sntp_setservername(0, "ntp.aliyun.com");
        esp_sntp_restart();
    } else {
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
        if (esp_netif_sntp_init(&cfg) != ESP_OK) return false;
    }
    esp_err_t w = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(8000));
    ESP_LOGI(TAG, "clock175: SNTP re-sync wait %s", esp_err_to_name(w));
    return w == ESP_OK && clock_stamp_system_force("SNTP re-sync");
}

/* Plain HTTP HEAD, parse the Date header. Raw socket, ~1 KB, no
 * TLS: works wherever TCP internet works, even if UDP NTP and the
 * weather HTTPS heap gate both fail. Net task only. */
static bool clock_http_date_try(const char *host, const char *port)
{
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        ESP_LOGW(TAG, "clock175: HTTP date DNS fail %s", host);
        return false;
    }
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    bool ok = false;
    if (fd >= 0) {
        struct timeval to = { .tv_sec = 5, .tv_usec = 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));
        if (connect(fd, res->ai_addr, res->ai_addrlen) == 0) {
            char req[160];
            int n = snprintf(req, sizeof(req),
                             "HEAD / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                             host);
            if (send(fd, req, n, 0) == n) {
                static char buf[1024];
                int got = 0, r;
                while (got < (int)sizeof(buf) - 1 &&
                       (r = recv(fd, buf + got, sizeof(buf) - 1 - got, 0)) > 0) {
                    got += r;
                    buf[got] = '\0';
                    if (strstr(buf, "\r\n\r\n")) break;
                }
                const char *d = strcasestr(buf, "\nDate:");
                if (d) {
                    char date[64];
                    if (sscanf(d + 6, " %63[^\r\n]", date) == 1) {
                        int64_t unix_s = clock_parse_date(date);
                        if (unix_s > 1700000000) {
                            muse_clock_set(unix_s * 1000, true, 480, true, 1, true);
                            ESP_LOGI(TAG, "clock175: clock set from HTTP Date %s (UTC+8)", host);
                            ok = true;
                        }
                    }
                }
                if (!ok)
                    ESP_LOGW(TAG, "clock175: HTTP date no usable Date from %s (%d bytes)",
                             host, got);
            }
        } else {
            ESP_LOGW(TAG, "clock175: HTTP date connect fail %s errno %d", host, errno);
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

/* v52: v51's api.muse.ai HEAD fallback was dead on arrival --
 * verified 2026-12-20: that host answers 403 with NO Date header,
 * so it could never stamp the clock (and cost a TLS handshake per
 * cycle). The deterministic source on ning's LAN is Home Assistant
 * itself: the printer page already reaches it from the proxied
 * subnet (masquerade), and any HA HTTP response carries a Date
 * header, no token needed for a HEAD on /. Host comes from the
 * same NVS/bambu.txt config as the printer page. */
static bool clock_ha_date_try(void)
{
    char hostport[64];
    muse_bambu175_host(hostport, sizeof(hostport));
    char *colon = strrchr(hostport, ':');
    const char *port = "8123";
    if (colon && colon[1]) {
        *colon = '\0';
        port = colon + 1;
    }
    if (!hostport[0]) return false;
    return clock_http_date_try(hostport, port);
}

/* One Open-Meteo fetch: Jinan weather + the Date header as the
 * clock. True on a usable answer. Net task only. */
static bool clock175_fetch(void)
{
    static clock_http_t c;
    memset(&c, 0, sizeof(c));
    esp_http_client_config_t cfg = {
        .url = "https://api.open-meteo.com/v1/forecast?latitude=36.6512&longitude=117.1201"
               "&current=temperature_2m,relative_humidity_2m,weather_code"
               "&daily=temperature_2m_max,temperature_2m_min&forecast_days=1"
               "&timezone=Asia%2FShanghai",
        .event_handler = on_clock_http,
        .user_data = &c,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (!http) return false;
    esp_err_t err = esp_http_client_perform(http);
    int status = esp_http_client_get_status_code(http);
    esp_http_client_cleanup(http);
    if (err != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "clock175: weather fetch err=%s status=%d", esp_err_to_name(err), status);
        return false;
    }
    int64_t unix_s = clock_parse_date(c.date);
    if (unix_s <= 0) {
        const char *ct = strstr(c.body, "\"current\":{\"time\":\"");
        if (ct) unix_s = clock_parse_local(ct + 19);
        if (unix_s <= 0)
            ESP_LOGW(TAG, "clock175: no Date header/body time (date='%s')", c.date);
    }
    if (unix_s > 0) {
        int64_t have_ms;
        int16_t off;
        uint8_t fl;
        muse_clock_get(&have_ms, &off, &fl);
        if (have_ms == INT64_MIN || llabs(unix_s * 1000 - have_ms) > 2000) {
            muse_clock_set(unix_s * 1000, true, 480, true, 1, true);
            ESP_LOGI(TAG, "clock175: clock set from HTTPS Date (UTC+8)");
        }
    }
    const char *cur = strstr(c.body, "\"current\":{");
    const char *tp = cur ? strstr(cur, "\"temperature_2m\":") : NULL;
    const char *cp = cur ? strstr(cur, "\"weather_code\":") : NULL;
    if (!tp || !cp) {
        ESP_LOGW(TAG, "clock175: weather answer unreadable");
        return unix_s > 0;
    }
    double temp = strtod(tp + 17, NULL);
    int code = (int)strtol(cp + 15, NULL, 10);
    const char *hp = strstr(cur, "\"relative_humidity_2m\":");
    const char *daily = strstr(c.body, "\"daily\":{");
    const char *mx = daily ? strstr(daily, "\"temperature_2m_max\":[") : NULL;
    const char *mn = daily ? strstr(daily, "\"temperature_2m_min\":[") : NULL;
    int hum = hp ? (int)lround(strtod(hp + 23, NULL)) : 0;
    int high = mx ? (int)lround(strtod(mx + 22, NULL)) : (int)lround(temp);
    int low = mn ? (int)lround(strtod(mn + 22, NULL)) : (int)lround(temp);
    char text[48];
    snprintf(text, sizeof(text), "\xe6\xb5\x8e\xe5\x8d\x97%s %d\xc2\xb0",
             clock_wx_desc(code), (int)lround(temp));
    if (s_clock_wx_mux && xSemaphoreTake(s_clock_wx_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
        strlcpy(s_clock_wx_text, text, sizeof(s_clock_wx_text));
        s_clock_wx_valid = true;
        s_clock_wx_temp = (int)lround(temp);
        s_clock_wx_low = low;
        s_clock_wx_high = high;
        s_clock_wx_hum = hum;
        s_clock_wx_code = code;
        xSemaphoreGive(s_clock_wx_mux);
    }
    ESP_LOGI(TAG, "clock175: weather %s (code %d)", text, code);
    return true;
}

static void clock175_net_task(void *arg)
{
    (void)arg;
    int64_t last_ok_us = 0;
    int64_t last_sync_us = 0;   /* 1.06: periodic clock re-sync */
    for (;;) {
        struct tm tm0;
        vTaskDelay(pdMS_TO_TICKS(muse_clock_local(&tm0) ? 20000 : 5000));
        clock_stamp_system("system SNTP");   /* v50: even if face off */
        if (!muse_ui_clock175_enabled()) continue;
        int64_t now = esp_timer_get_time();
        struct tm tm;
        bool time_ok = muse_clock_local(&tm);
        bool wx_stale = !last_ok_us || now - last_ok_us > 30LL * 60 * 1000000;
        /* 1.06: every 10 min re-sync the clock even when already
         * stamped (drift after unplugged light sleep ran 2-3 min
         * fast and nothing ever corrected it). Wake after a long
         * dark nap lands here too, since last_sync_us is then old. */
        if (time_ok && !last_sync_us) last_sync_us = now;
        bool sync_due = time_ok && last_sync_us &&
                        now - last_sync_us > 10LL * 60 * 1000000;
        if (time_ok && !wx_stale && !sync_due) continue;
        muse_wifi_status_t w;
        muse_wifi_status(&w);
        if (w.state != MUSE_WIFI_CONNECTED) continue;
        if (sync_due) {
            /* SNTP first, then the cheap LAN HA Date, then public
             * HTTP Date; each stamps only on >2 s drift (HTTP Date
             * paths stamp unconditionally, second precision). */
            bool ok = clock_sntp_resync() || clock_ha_date_try() ||
                      clock_http_date_try("www.baidu.com", "80");
            last_sync_us = ok ? esp_timer_get_time()
                              : esp_timer_get_time() - 9LL * 60 * 1000000;
            ESP_LOGI(TAG, "clock175: periodic re-sync %s", ok ? "ok" : "failed, retry in ~1 min");
            if (!wx_stale) continue;
        }
        if (!time_ok && clock_sntp_try()) {
            time_ok = muse_clock_local(&tm);
            if (time_ok && !wx_stale) continue;
        }
        if (!time_ok) {
            /* v50: UDP NTP may be blocked on the proxied Wi-Fi;
             * plain HTTP Date over TCP is the reliable path. Tiny
             * socket, so it runs before the mode/heap gates below.
             * v52: HA on the LAN first (deterministic, no token);
             * captive.apple.com dropped -- its Date is CDN-cached
             * (Age 1372 s when checked), a wrong clock is worse
             * than 00:00 + NO TIME. */
            if (clock_ha_date_try() ||
                clock_http_date_try("api.open-meteo.com", "80") ||
                clock_http_date_try("www.baidu.com", "80")) {
                time_ok = muse_clock_local(&tm);
                if (time_ok && !wx_stale) continue;
            }
        }
        muse_mode_t mode = muse_state_mode(NULL);
        if (mode == MUSE_MODE_SPEAKING || mode == MUSE_MODE_LISTENING ||
            muse_voice_in_call()) {
            continue;   /* never compete with a turn for memory */
        }
#if CONFIG_MUSE_LINGTTS175
        if (muse_lingtts175_speaking()) continue;
#endif
        if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 180 * 1024) continue;   /* v49: 500 KB gate never passed in-session */
        if (clock175_fetch()) {
            last_ok_us = esp_timer_get_time();
        } else {
            vTaskDelay(pdMS_TO_TICKS(60 * 1000));   /* v49: shorter failure backoff */
        }
    }
}

static void clock175_start(void)
{
    static bool started;
    if (started) return;
    started = true;
    #if CONFIG_MUSE_BAMBU175
    xTaskCreatePinnedToCoreWithCaps(clock175_net_task, "clock175", 10240, NULL, 2, NULL, 0,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);   /* 1.02: +10K internal */
#else
    xTaskCreatePinnedToCore(clock175_net_task, "clock175", 10240, NULL, 2, NULL, 0);
#endif
}
#endif /* CONFIG_MUSE_BAMBU175 */

/* Returns true while asleep (skip rendering). */
static bool update_sleep(void)
{
    bool asleep = muse_state_asleep();
#if CONFIG_MUSE_BAMBU175
    /* v42: screen-off shows the big clock instead of a dark panel
     * while it is enabled and the time is known. */
    /* v46: face on screen-off regardless of time sync; stays while
     * plugged in + always-on, else ~5 min then true dark. */
    (void)muse_ui_clock175_enabled();   /* load plug switch */
    int64_t clock_now_us = esp_timer_get_time();
    bool clock_plugged = muse_state_power().usb;
    if (!asleep) {
        s_clock_sleep_since_us = 0;
        s_clock_unplugged_since_us = 0;
        s_clock_expired = false;
    } else {
        if (!s_clock_sleep_since_us) s_clock_sleep_since_us = clock_now_us;
        if (clock_plugged && s_clock_plugged_always) {
            s_clock_unplugged_since_us = 0;
            s_clock_expired = false;
        } else if (!s_clock_unplugged_since_us) {
            s_clock_unplugged_since_us = clock_now_us;
        }
        /* 1.06: stage two (clock -> true dark) follows the same sleep
         * setting as stage one (Muse face -> clock): 30 s setting =
         * 30 s to the clock, then 30 s more to fully dark (burn-in).
         * Never (0) keeps a 300 s cap so a manual sleep still ends
         * dark; plugged + Plugged-clock on never expires (above). */
        int clock_after_s = muse_settings_sleep_s();
        if (clock_after_s <= 0) clock_after_s = 300;
        if (s_clock_unplugged_since_us &&
            clock_now_us - s_clock_unplugged_since_us >
                (int64_t)clock_after_s * 1000000)
            s_clock_expired = true;
    }
    bool want_clock = asleep && muse_ui_clock175_enabled() && s_clock &&
                      !s_clock_expired && !muse_ui_night_sleep_active();
#else
    bool want_clock = false;
#endif
    if (asleep && !s_dark) {
#if CONFIG_MUSE_BAMBU175
        s_dark_since_us = esp_timer_get_time();   /* 1.29: waking needs the dark spell */
        s_waking_start_us = 0;
        atomic_store(&s_snore_cancel, true);      /* dark: no snore into the clock */
#endif
        if (s_home) {
            muse_passcode_screen_off(passcode_busy());   /* the lock at screen-off */
            muse_passcode_ui_screen_off();               /* an open keypad goes: a wake shows the locked face */
        }
        muse_menu_close();
#if CONFIG_MUSE_LATEST_REPLY
        if (s_tv) lv_tileview_set_tile(s_tv, s_face, LV_ANIM_OFF);
#endif
        if (want_clock) {
#if CONFIG_MUSE_BAMBU175
            s_clock_shown = true;
            s_clock_last_key = -1;
            lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
            apply_brightness(muse_settings_brightness()); /* v47 ning: clock at normal brightness, not 10% */
            { struct tm _tm; ESP_LOGI(TAG, "clock175: showing screen-off big clock style %d time_ok %d", s_clock_style, muse_clock_local(&_tm) ? 1 : 0); }
            clock175_log_psram("enter clock");
#endif
        } else {
            apply_brightness(0);
            if (muse_board->panel_sleep) {
                muse_board->panel_sleep(true);
            }
            lv_obj_set_style_bg_opa(s_cover, LV_OPA_COVER, 0);
            lv_obj_remove_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
        }
        s_dark = true;
        muse_link_prompt_hidden();   /* a setup prompt on a dark screen isn't on show: it arms again once lit */
    } else if (asleep && s_dark) {
#if CONFIG_MUSE_BAMBU175
        if (want_clock && !s_clock_shown) {
            /* The time arrived (or the switch went on) while dark. */
            if (muse_board->panel_sleep) muse_board->panel_sleep(false);
            s_clock_shown = true;
            s_clock_last_key = -1;
            lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
            apply_brightness(muse_settings_brightness()); /* v47 ning: clock at normal brightness, not 10% */
            ESP_LOGI(TAG, "clock175: showing screen-off big clock (time arrived)");
            clock175_log_psram("enter clock");
        } else if (!want_clock && s_clock_shown && !s_clock_wake_hold) {
            s_clock_shown = false;
            lv_obj_add_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
            clock175_img_release();
            apply_brightness(0);
            if (muse_board->panel_sleep) muse_board->panel_sleep(true);
            lv_obj_set_style_bg_opa(s_cover, LV_OPA_COVER, 0);
            lv_obj_remove_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
            ESP_LOGI(TAG, "clock175: hidden, true dark sleep");
        }
        clock175_tick();
#endif
    } else if (!asleep && s_dark) {
        s_dark = false;
#if CONFIG_MUSE_BAMBU175
        /* 1.29 waking stretch: a user wake after a real dark spell
         * only -- a push wake stamped s_push_wake_until_us on its
         * way in (night pushes never perform), and a quick off/on
         * under 3 s is not a wake-up. The pose feed below cancels
         * it if a turn takes the face. */
        {
            int64_t now_us = esp_timer_get_time();
            if (now_us >= atomic_load(&s_push_wake_until_us) && s_dark_since_us &&
                now_us - s_dark_since_us > 3000000LL) {
                s_waking_start_us = now_us;
            }
            atomic_store(&s_push_wake_until_us, 0);
            s_dark_since_us = 0;
        }
#endif
        if (s_home) {
            muse_passcode_screen_on();   /* "After 5 min": locks here once they passed, before a frame shows */
        }
        if (muse_board->panel_sleep) {
            muse_board->panel_sleep(false);
        }
#if CONFIG_MUSE_BAMBU175
        if (s_clock && !s_clock_wake_hold && !s_clock_preview_until_us) {
            s_clock_shown = false;
            lv_obj_add_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
            clock175_img_release();
        }
#endif
        /* Woken by a button: drop the cover now. Woken by touch: on release. */
        if (lv_obj_get_style_bg_opa(s_cover, 0) == LV_OPA_COVER) {
            lv_obj_add_flag(s_cover, LV_OBJ_FLAG_HIDDEN);
        }
    }
#if CONFIG_MUSE_BAMBU175
    if (!asleep && s_clock_preview_until_us) {
        if (esp_timer_get_time() > s_clock_preview_until_us) {
            s_clock_preview_until_us = 0;
            s_clock_shown = false;
            if (s_clock) lv_obj_add_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
            clock175_img_release();
        } else {
            clock175_tick();
        }
    }
#endif
    if (!s_dark) {
        int target = muse_settings_brightness();
#if CONFIG_MUSE_APP_VIEW
        int app = atomic_load(&s_app_brightness);
        if (app > 0) {
            target = app;
        }
#endif
        if (s_preview_brightness >= 0) {
            if (s_preview_brightness == target) {
                s_preview_brightness = -1;
            } else {
                target = s_preview_brightness;
            }
        }
        apply_brightness(target);
    }
    return s_dark;
}

/* Idle's label: whether a press reaches Muse now or waits for Wi-Fi. */
static const char *idle_name(muse_wifi_state_t wifi)
{
    static bool joined;   /* since boot: from then on, a drop is reconnecting */
    switch (wifi) {
    case MUSE_WIFI_CONNECTED:
        joined = true;
        return MODE_NAMES[MUSE_MODE_IDLE];
    case MUSE_WIFI_OFF:
        return "Wi-Fi off";
    case MUSE_WIFI_NO_NETWORK:
        return "Set up Wi-Fi";
    case MUSE_WIFI_NOT_NEARBY:
        return "No Wi-Fi";   /* none of the saved networks is in range */
    default:
        return joined ? "Reconnecting" : "Connecting";
    }
}

/* An update shows itself, whether or not the display sleeps: asked before the dark screen's early return
 * (update_sleep), so an update that starts while it's dark wakes it. */
static void update_card_wake(void)
{
#if CONFIG_MUSE_GADGET_BLE_AUDIO
    uint8_t pct;
    if (mg_ble_update_ui(&pct)) {
#if CONFIG_MUSE_BAMBU175
        if (muse_state_asleep())  /* 1.29: not a user wake, no stretch */
            atomic_store(&s_push_wake_until_us, esp_timer_get_time() + 2000000LL);
#endif
        if (muse_state_asleep()) muse_state_set_asleep(false);
        muse_state_poke();
    }
#endif
}

/* v16 stuck-flag fallback: every flag that can switch the tileview's
 * SCROLLABLE off must also be able to come back on its own. A RELEASED
 * swallowed by a page change (or lv_indev_wait_release) used to leave
 * s_volume_swiping set forever -- one swipe, then no page swipe at all. */
static void stuck_flag_fallback(void)
{
    if (s_volume_swiping && lv_tick_elaps(s_volume_swipe_ms) > 1000) {
        finish_volume_swipe();   /* no PRESSING for 1 s: the release was lost */
    }
    if (s_touch_talk_down && s_indev &&
        lv_indev_get_state(s_indev) != LV_INDEV_STATE_PRESSED) {
        muse_input_touch_talk(false);
        s_touch_talk_down = false;
        update_tileview_swipe();
    }
#if CONFIG_MUSE_BAMBU175
    if (s_settings_open && s_settings &&
        lv_obj_has_flag(s_settings, LV_OBJ_FLAG_HIDDEN)) {
        s_settings_open = false;   /* overlay gone but flag left set */
        update_tileview_swipe();
    }
#endif
}

static void update_chrome(float now)
{
    bool opt_avail = face_shown() && !muse_voice_in_call() && !s_image_dsc.data &&
                     muse_state_mode(NULL) != MUSE_MODE_LISTENING &&
                     lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_MUSE_BAMBU175
    wb_options_tick(opt_avail);   /* system choice lives in the card stack */
    wb_approval_tick(opt_avail);  /* 1.43: pending approval card (允许/拒绝) */
#endif
    muse_options_ui_tick(opt_avail);
#if CONFIG_MUSE_PLUSH175
    /* 1.0.21: pill placement follows the system state:
     * - idle (Ready/在呢): pill stays on the state row (y=172) and covers the
     *   short word; the date row stays visible.
     * - busy (working / thinking / listening / speaking / approval / server
     *   activity text): pill moves up onto the date row (y=133..165, between
     *   the clock ink at 110 and the state row at 176) and the date hides;
     *   the state row stays whole so long activity text never peeks out.
     * ANSWER_READ still hides the date through hides[] as before. */
    if (s_plush_date_lbl && s_h > 300) {
        bool up = s_state_busy;
        muse_options_ui_pill_set_y(up ? 133 : 172);
        bool hide_date = (up && muse_options_ui_pill_visible()) || s_answer == ANSWER_READ;
        if (lv_obj_has_flag(s_plush_date_lbl, LV_OBJ_FLAG_HIDDEN) != hide_date) {
            lv_obj_set_flag(s_plush_date_lbl, LV_OBJ_FLAG_HIDDEN, hide_date);
        }
    }
#endif
    if (now < s_next_settings_tick) {
        return;
    }
    s_next_settings_tick = now + SETTINGS_TICK_S;
    stuck_flag_fallback();

    if (s_tv) {
        lv_obj_t *active = lv_tileview_get_tile_active(s_tv);
#if CONFIG_MUSE_BAMBU175
        /* v32: printer switch turned off (maybe under the Settings
         * overlay): the face is the only page again. */
        if (s_printer && active == s_printer && !muse_bambu175_enabled()) {
            lv_tileview_set_tile(s_tv, s_face, LV_ANIM_OFF);
            active = s_face;
            s_shown_page = -1;
        }
        /* v33 lazy load: HA polling only while the printer tile is
         * the page on screen (not under the Settings overlay). */
        muse_bambu175_set_page_visible(s_printer && active == s_printer &&
                                       muse_bambu175_enabled() &&
                                       !s_settings_open);
#endif
#if CONFIG_MUSE_BAMBU175
        int page = s_settings_open;   /* Settings is an overlay, not a tile */
#else
        int page = active == s_settings;
#endif
        bool subpage = muse_settings_ui_in_subpage();
        bool call = false;
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
        call = muse_call_active();   /* in a call the face stays */
#endif
        /* A sub-page goes back with its own swipe; a hold that's talking
         * keeps the face still until release. */
        bool locked = muse_passcode_ui_locked_face();   /* locked: no Status, Settings or menus */
#if CONFIG_MUSE_BAMBU175
        s_swipe_enabled = !page && !muse_home_holding() && !call && !locked;
#else
        s_swipe_enabled = (!page || !subpage) && !muse_home_holding() && !call && !locked;
#endif
        update_tileview_swipe();   /* nor while the screen mic, a volume swipe or a toggled note holds it */
#if CONFIG_MUSE_BAMBU175
        int dot = active == s_printer ? s_ndots - 1 : active == s_face ? s_ndots - 2 : active == s_status ? s_ndots - 3 : 0;
#else
        int dot = page ? s_ndots - 1 : active == s_face ? s_ndots - 2 : active == s_status ? s_ndots - 3 : 0;
#endif
        bool bench = muse_home_bench_shown();   /* the "Bench" mark takes their place */
        int shown = dot * 2 + (page && subpage) + (locked ? 8 : 0) + (bench ? 16 : 0);
#if CONFIG_MUSE_PLUSH175
        /* 1.0.10 (ning): no page dots during a call -- the dark dots
         * at the bottom sat on the character; the waveform owns the
         * bottom arc while a call runs. */
        bool wave_call = muse_voice_in_call();
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
        wave_call = wave_call || muse_call_active();
#endif
        shown += 128;   /* 1.0.11 (ning): no page dots on the plush face at all */ (void)wave_call;
#endif
#if CONFIG_MUSE_BAMBU175
        shown += page ? 32 : 0;   /* dots hide under the overlay, whatever the page under it */
        shown += muse_bambu175_enabled() ? 0 : 64;   /* v32: one page, no dots */
#endif
        if (shown != s_shown_page) {
            for (int i = 0; i < s_ndots; i++) {
                muse_theme_set_style_bg_color(s_dots[i], lv_color_hex(i == dot ? COLOR_DOT_ON : COLOR_DOT_OFF), 0);
                /* None on the Settings list either (the cards
                 * run to the bottom), nor on the locked face (its lock glyph
                 * takes their place, muse_home.c), nor while "Bench" shows. */
#if CONFIG_MUSE_PLUSH175
                lv_obj_set_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN, true);
#elif CONFIG_MUSE_BAMBU175
                lv_obj_set_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN,
                                page || locked || bench || !muse_bambu175_enabled());
#else
                lv_obj_set_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN, (page && (subpage || s_home)) || locked || bench);
#endif
            }
            s_shown_page = shown;
        }
        int face_x = lv_obj_get_x(s_face), scroll_x = lv_obj_get_scroll_x(s_tv);
#if CONFIG_MUSE_BAMBU175
        muse_settings_ui_tick(page);
#else
        muse_settings_ui_tick(scroll_x > face_x);
#endif
        if (s_home && s_status && scroll_x < face_x && scroll_x > lv_obj_get_x(s_status) - s_w) {
            muse_status_tick();
        }
        /* The menu (and Status) close to the home after 30 s untouched;
         * the latest reply is a page to read, not a menu: it stays. */
        bool reading = false;
#if CONFIG_MUSE_LATEST_REPLY
        reading = active == muse_latest_reply_tile();
#endif
#if CONFIG_MUSE_BAMBU175
        /* 30 s untouched: the overlay closes and the face comes back,
         * from the printer page as from Settings. */
        if ((active != s_face || page) && !reading && ui_inactive_ms() > MENU_IDLE_CLOSE_MS) {
#else
        if (active != s_face && !reading && ui_inactive_ms() > MENU_IDLE_CLOSE_MS) {
#endif
            muse_settings_ui_go_home();
            muse_ui_show_face();
        }
    }

    /* Joining, the icon blinks: the compact layout has no state label. */
    muse_wifi_status_t w;
    muse_wifi_status(&w);
#if CONFIG_MUSE_BAMBU175
    muse_wifi_icon_update(s_wifi_icon);   /* v28: RSSI colour, cached */
#else
    bool joining = w.state == MUSE_WIFI_CONNECTING || w.state == MUSE_WIFI_FAILED;
    const char *wifi = w.state == MUSE_WIFI_CONNECTED ||
                       (joining && (muse_board->epaper || (int)(now * 2) % 2 == 0)) ? LV_SYMBOL_WIFI : "";
    if (strcmp(wifi, lv_label_get_text(s_wifi_icon)) != 0) {
        lv_label_set_text(s_wifi_icon, wifi);
    }
#endif
    if (s_mute_icon) {   /* speaker_volume 0, for as long as it lasts (the home has its own row) */
        const char *mute = muse_vol_muted(muse_settings_speaker_on(), muse_settings_volume()) ? LV_SYMBOL_MUTE : "";
        if (strcmp(mute, lv_label_get_text(s_mute_icon)) != 0) {
            lv_label_set_text(s_mute_icon, mute);
            ESP_LOGI(TAG, "top row: muted icon %s", mute[0] ? "on" : "off");
        }
    }
    s_idle_name = idle_name(w.state);
    muse_hatch_status_t h;
    muse_hatch_status(&h);
#if !CONFIG_MUSE_GADGET_BLE_STANDALONE
    /*
     * On Wi-Fi, Ready also needs Muse: a VM the gateway can't reach (a 502
     * from a sleeping VM, say) says so instead. The retries' Connecting keeps
     * the last failure, so the label doesn't flicker back to Ready between them.
     */
    static bool s_vm_unreachable;
    if (w.state == MUSE_WIFI_CONNECTED) {
        if (h.state == MUSE_HATCH_UNREACHABLE) {
            s_vm_unreachable = true;
        } else if (h.state != MUSE_HATCH_TESTING) {
            s_vm_unreachable = false;
        }
        if (s_vm_unreachable) s_idle_name = "Can't reach Muse";
    } else {
        s_vm_unreachable = false;
    }
#endif
    muse_ble_status_t b;
    muse_ble_status(&b);
#if CONFIG_MUSE_GADGET_BLE_STANDALONE
    /*
     * A BLE-only gadget: the musegadgets client is the connection that
     * matters. READY only with a client connected, subscribed (and
     * authenticated) and push-to-talk on; the icons follow the same state.
     */
    mg_link_t link = mg_ble_link();
    static const char *const LINK_LABEL[] = {
        [MG_LINK_NEVER] = "Open Muse app",       /* nobody has set it up */
        [MG_LINK_DISCONNECTED] = "Disconnected",
        [MG_LINK_CONNECTING] = "Connecting",     /* a link, but no client session yet */
        [MG_LINK_SESSION] = "App connected",     /* push-to-talk off */
        [MG_LINK_READY] = "Ready",
    };
    s_idle_name = link == MG_LINK_READY ? MODE_NAMES[MUSE_MODE_IDLE] : LINK_LABEL[link];
    static mg_link_t s_shown_link = MG_LINK_NEVER;
    if (link != s_shown_link) {
        s_shown_link = link;
        char what[40];
        snprintf(what, sizeof(what), "label %s", LINK_LABEL[link]);
        mg_voice_face(what);
    }
    b.state = link >= MG_LINK_SESSION ? MUSE_BLE_CONNECTED : MUSE_BLE_ADVERTISING;
#endif
    const char *ble = b.state != MUSE_BLE_OFF ? LV_SYMBOL_BLUETOOTH : "";
    if (strcmp(ble, lv_label_get_text(s_ble_icon)) != 0) {
        lv_label_set_text(s_ble_icon, ble);
        muse_theme_set_style_text_color(s_ble_icon, lv_color_hex(b.state == MUSE_BLE_CONNECTED ? COLOR_ACCENT : COLOR_DIM), 0);
    }

#if CONFIG_MUSE_WAKEWORD_ENABLE
    /* Lit while the wake word is listening, dim while it's on but paused
     * (Muse talking, a button turn, the runner stopped). */
    int listen = !muse_wakeword_enabled() ? 0 : muse_wakeword_listening() ? 2 : 1;
    if (listen != s_shown_listen) {
        if (s_listen_icon) {
            /* 1.01: hidden while Hey Muse is off, so the status row
             * re-centres Wi-Fi/battery as a pair; shown between them
             * while it is on (dim paused, accent listening). */
#if CONFIG_MUSE_PLUSH175
            lv_obj_add_flag(s_listen_icon, LV_OBJ_FLAG_HIDDEN);
#else
            lv_obj_set_flag(s_listen_icon, LV_OBJ_FLAG_HIDDEN, listen == 0);
#endif
            color_mic(s_listen_icon, listen == 2 ? COLOR_ACCENT : COLOR_DIM);
        }
        s_shown_listen = listen;
    }
#endif

    /* Paired, the name has done its job (picking this one out in the Muse
     * app) and the speaker button has replies to mute. */
    bool paired = h.state != MUSE_HATCH_NOT_SET;
#if CONFIG_MUSE_GADGET_BLE_STANDALONE
    /* A BLE-only gadget never pairs with Muse itself: a client's session stands in. */
    paired = link >= MG_LINK_SESSION;
#endif

    /* The gadget's name, until it's paired. Emptied rather than hidden: the
     * read layout unhides it on the way out. A narrow screen gets the hex tail
     * on its own, which is the part that differs between two of them, rather
     * than a head that ends in dots before it gets there. */
    const lv_font_t *name_font = s_small ? &lv_font_unscii_8 : &lv_font_unscii_16;
    int name_cw = lv_font_get_glyph_width(name_font, 'M', ' ');
    const char *shown = paired ? "" : b.name;
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (muse_call_active()) shown = "";   /* the call's pill has its place */
#endif
#if LV_USE_SNAPSHOT
    if (!paired && s_bench_demo) shown = "MuseGadget-DEMO";
#endif
    if (name_cw > 0 && (int)strlen(shown) * name_cw > (muse_board->rim_controls ? 280 : s_w)) {
        const char *tail = strrchr(shown, '-');
        if (tail && tail[1]) {
            shown = tail + 1;
        }
    }
    if (strcmp(shown, lv_label_get_text(s_name_lbl)) != 0) {
        lv_label_set_text(s_name_lbl, shown);
    }

    /* The same card asks for the talk button when the Muse app pairs. */
    bool confirm = !b.passkey && muse_link_state() == MUSE_LINK_CONFIRM;
    /* A firmware update says so on the screen, on the same card:
     * "Updating N%" with a neutral bar (never the red mic ring) and the dim
     * "Don't touch it until it's done", "Installing, don't remove"
     * once checked, "Update stopped" for 4 s on an abort, a refused file or
     * the link gone, with what that left: "Nothing was installed" before the
     * commit, else the image's state ("Installed; restart to finish").
     * Drawn here, at the chrome's 4 Hz, only when it changes. */
    uint8_t upd_pct = 0, upd = 0;
#if CONFIG_MUSE_GADGET_BLE_AUDIO
    upd = mg_ble_update_ui(&upd_pct);
    static float stopped_since;
    if (upd == 3) {
        if (!stopped_since) stopped_since = now;
        if (now - stopped_since > 4.0f) {
            mg_ble_update_ui_clear();
            upd = 0;
            stopped_since = 0;
        }
    } else {
        stopped_since = 0;
    }
#endif
    /* The power key still held from the press that switched the board
     * on: tell the user to let go (the StopWatch's power chip enters ROM
     * download mode at a 4 s hold, its physical recovery tier). */
    bool let_go = muse_board->power_held_from_boot && muse_board->power_held_from_boot();
    if (upd && !s_upd_bar) {
        s_upd_bar = lv_bar_create(s_pair);
        lv_obj_set_size(s_upd_bar, lv_pct(80), s_small ? 6 : 10);
        lv_bar_set_range(s_upd_bar, 0, 100);
        lv_obj_set_style_bg_color(s_upd_bar, lv_color_hex(COLOR_METER_OFF), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(s_upd_bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(s_upd_bar, lv_color_hex(COLOR_CAPTION), LV_PART_INDICATOR);   /* neutral, never red */
        lv_obj_set_style_radius(s_upd_bar, LV_RADIUS_CIRCLE, 0);
        lv_obj_move_to_index(s_upd_bar, 2);   /* under the percent, above the hint */
    }
#if CONFIG_MUSE_GADGET_BLE_AUDIO
    bool ask = upd == MG_BLE_UPDATE_UI_ASK;   /* an update asks for its confirm press */
#else
    bool ask = false;
#endif
    if (s_upd_bar) {
        bool bar = upd == 1;
        lv_obj_set_flag(s_upd_bar, LV_OBJ_FLAG_HIDDEN, !bar);
        if (bar && lv_bar_get_value(s_upd_bar) != upd_pct) lv_bar_set_value(s_upd_bar, upd_pct, LV_ANIM_OFF);
    }
    if (upd) {
        char code[24];
        const char *title = ask ? "Confirm update" : upd == 1 ? "Updating" : upd == 2 ? "Installing" : "Update stopped";
#if CONFIG_MUSE_GADGET_BLE_AUDIO
        const char *stopped = mg_ble_update_stop_text();
#else
        const char *stopped = "Nothing was installed";
#endif
        char ask_hint[40];
        if (ask) {
            /* One press confirms it (a touch board's Confirm, else the board's own key); nothing else does. */
            if (muse_board->touch) {
                strlcpy(ask_hint, s_small ? "Tap Confirm" : "Tap Confirm to update", sizeof(ask_hint));
            } else {
                strlcpy(ask_hint, s_small ? "Press to confirm" : "Press to confirm update", sizeof(ask_hint));
            }
        }
        const char *hint = ask ? ask_hint
                         : upd == 1 ? MUSE_UPDATE_HINT_WRITING
                         : upd == 2 ? (s_small ? "Don't remove" : "Don't remove power")
                                    : stopped;
        set_pair_ok(ask && muse_board->touch ? PAIR_OK_UPDATE : PAIR_OK_NONE);   /* the update's Confirm, on a touch board */
        if (upd == 1) {
            snprintf(code, sizeof(code), "%u%%", (unsigned)upd_pct);
        } else if (ask && muse_board->touch) {
            strlcpy(code, "Confirm", sizeof(code));
        } else {
            code[0] = 0;
        }
        if (strcmp(code, lv_label_get_text(s_pair_code)) != 0 || strcmp(title, lv_label_get_text(s_pair_title)) != 0 ||
            strcmp(hint, lv_label_get_text(s_pair_hint)) != 0 || lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN)) {
            lv_label_set_text(s_pair_code, code);
            lv_label_set_text(s_pair_title, title);
            lv_label_set_text(s_pair_hint, hint);
            if (upd == 2) {
                /* "Installing": drawn now (the restart is waiting on it). */
                lv_obj_remove_flag(s_pair, LV_OBJ_FLAG_HIDDEN);
                if (s_upd_bar) lv_obj_add_flag(s_upd_bar, LV_OBJ_FLAG_HIDDEN);
                lv_refr_now(NULL);
            }
        }
#if CONFIG_MUSE_GADGET_BLE_AUDIO
        mg_ble_update_ui_shown(upd);
#endif
    } else if (let_go) {
        /* What happens if it isn't: the power chip's long press is ROM
         * download mode (the physical recovery tier, kept as it is). */
        const char *hint = s_small ? "Power on" : "4 s starts update mode";
        if (strcmp("Let go", lv_label_get_text(s_pair_code)) != 0 || strcmp(hint, lv_label_get_text(s_pair_hint)) != 0) {
            lv_label_set_text(s_pair_code, "Let go");
            lv_label_set_text(s_pair_title, "Power");
            lv_label_set_text(s_pair_hint, hint);
        }
    } else if (b.passkey || confirm) {
        char code[24], hint[40];
        bool ok = false;
        if (confirm) {
            /* A first setup or a re-setup: one tap on the Confirm control on a
             * touch board; else one press of the second key on a set-up
             * gadget (the talk key never confirms a re-setup), or of the talk
             * key. */
            if (muse_board->touch) {
                strlcpy(code, "Confirm", sizeof(code));
                strlcpy(hint, "Tap Confirm to pair", sizeof(hint));
                ok = true;
            } else if (muse_link_token_stored() && muse_board->aux_button) {
                strlcpy(code, s_small ? "Press" : "Press button", sizeof(code));
                snprintf(hint, sizeof(hint), muse_lang_menu(s_small ? "%s button" : "Press the %s button"),
                         muse_board->aux_button);
            } else {
                strlcpy(code, s_small ? "Press" : "Press button", sizeof(code));
                snprintf(hint, sizeof(hint), muse_lang_menu(s_small ? "%s button" : "Press the %s button"),
                         muse_board->talk_button);
            }
#if CONFIG_MUSE_GADGET_BLE_AUDIO
            if (mg_ble_pair_auto_armed()) {
                strlcpy(hint, "Auto-confirm on", sizeof(hint));   /* the bench auto-confirm */
            }
#endif
        } else {
            snprintf(code, sizeof(code), "%06lu", (unsigned long)b.passkey);
            strlcpy(hint, s_small ? "Enter on phone" : "Enter it on your phone", sizeof(hint));
        }
        set_pair_ok(ok ? PAIR_OK_SETUP : PAIR_OK_NONE);
        const char *title = confirm ? (s_small ? "Muse app" : "Pair with Muse") : "Pairing code";
        const char *shown = muse_lang_menu(code), *shown_hint = muse_lang_menu(hint);
        if (strcmp(shown, lv_label_get_text(s_pair_code)) != 0 || strcmp(shown_hint, lv_label_get_text(s_pair_hint)) != 0) {
            lv_label_set_text(s_pair_code, shown);
            lv_label_set_text(s_pair_title, muse_lang_menu(title));
            lv_label_set_text(s_pair_hint, shown_hint);
        }
    }
    if (upd ? !ask : (let_go || (!b.passkey && !confirm))) {
        set_pair_ok(PAIR_OK_NONE);   /* (an update that isn't asking, or a passkey on the card) */
    }
    lv_obj_set_flag(s_pair, LV_OBJ_FLAG_HIDDEN, !b.passkey && !confirm && !let_go && !upd);
    sync_card();   /* the subtitle band and the call's controls go at once */
    /* The confirm press counts only while the card is on show: drawn, not under the video view
     * (it writes the panel past LVGL) or a subtitle band, the screen lit. */
    bool covered = muse_state_asleep();
#if CONFIG_MUSE_VIDEO
    covered |= muse_video_is_open();
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    covered |= muse_subs_band_drawn();
#endif
    atomic_store(&s_ask_shown, ask && !covered && !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN));
    if (confirm && !upd && !let_go && !covered && !lv_obj_has_flag(s_pair, LV_OBJ_FLAG_HIDDEN)) {
        muse_link_prompt_shown();   /* the setup prompt is on show: it arms (a press from now on may confirm it) */
    } else if (muse_link_state() == MUSE_LINK_CONFIRM) {
        muse_link_prompt_hidden();  /* up but replaced or covered (the passkey, an update, the video): disarmed */
    }

    bool speaker = muse_settings_speaker_on();   /* also set from settings, the phone and serial */
    if (s_speaker && (int)speaker != s_shown_speaker) {
        show_speaker(speaker);
    }
    /* A musegadgets client that takes push-to-talk (and plays replies) counts too. */
    bool talks = paired;
#if CONFIG_MUSE_GADGET_BLE_STANDALONE
    talks = link == MG_LINK_READY;   /* a press goes nowhere else */
#elif CONFIG_MUSE_GADGET_BLE_AUDIO
    talks = talks || mg_ble_ptt_ready();
#endif
    bool spk = talks && muse_board->audio_init;
#if CONFIG_MUSE_ROTATE175
    spk = spk && speaker_revealed();   /* v43: hidden until tapped */
#endif
    if (s_speaker && spk == lv_obj_has_flag(s_speaker, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(s_speaker, LV_OBJ_FLAG_HIDDEN, !spk);
    }
    /* Unpaired, a press only says "SET UP MUSE FIRST", so the mic goes too.
     * While a reply's layout is up it decides; that's only ever paired. A
     * microphone without a speaker (mic_init) still talks. */
    bool mic = talks && (muse_board->audio_init || muse_board->mic_init);
    if (s_mic_icon && !muse_board->rim_controls && s_answer < 0 && mic == lv_obj_has_flag(s_mic_icon, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(s_mic_icon, LV_OBJ_FLAG_HIDDEN, !mic);
    }

    if (s_home) {
        muse_home_state_t hs = {
            .paired = paired,
            .token = muse_link_token_stored(),
            .talks = mic,
            .name = b.name,
        };
#if CONFIG_MUSE_GADGET_BLE_STANDALONE
        static const char *const HOME_LINK[] = {
            [MG_LINK_NEVER] = "Open Muse app",
            [MG_LINK_DISCONNECTED] = "Disconnected",
            [MG_LINK_CONNECTING] = "Connecting",
            [MG_LINK_SESSION] = "App connected",
            [MG_LINK_READY] = NULL,
        };
        hs.link = HOME_LINK[link];
#else
        hs.link = w.state == MUSE_WIFI_CONNECTED ? (paired ? NULL : "Set up Muse") : s_idle_name;
#endif
#if LV_USE_SNAPSHOT
        if (!paired && s_bench_demo) hs.name = "MuseGadget-DEMO";
#endif
        muse_home_tick(&hs);
    }
}

/* One area for the whole meter before its segments change: LVGL won't join
 * squares with gaps between them, and each area it keeps costs a walk of the
 * widget tree. The segments' own areas then fall inside this one. */
static void invalidate_meter(void)
{
    lv_area_t a, last;
    lv_obj_get_coords(s_meter[0], &a);
    lv_obj_get_coords(s_meter[METER_SEGS - 1], &last);
    a.x2 = last.x2;
    lv_obj_invalidate_area(lv_obj_get_parent(s_meter[0]), &a);
}

static void set_meter_visible(bool visible)
{
#if CONFIG_MUSE_PLUSH175
    (void)visible;   /* 1.0.11: no meter objects exist on the plush face */
    return;
#endif
    if (s_small || s_home || visible == s_meter_visible) {
        return;
    }
    invalidate_meter();
    for (int i = 0; i < METER_SEGS; i++) {
        if (visible) {
            lv_obj_remove_flag(s_meter[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_meter[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    s_meter_visible = visible;
    s_shown_lit = -1;
}

static void update_power(float now)
{
    if (now < s_next_power_update) {
        return;
    }
    s_next_power_update = now + 1.0f;

    if (s_battery_icon) {
        muse_battery_icon_update(s_battery_icon);
        return;
    }
    if (!s_power_lbl) return;
    muse_power_t p = muse_state_power();
    char buf[32];
    if (p.battery_pct < 0) {
        strlcpy(buf, p.usb ? (s_small ? "USB" : muse_lang_status("USB power")) : "", sizeof(buf));
    } else if (s_small) {
        snprintf(buf, sizeof(buf), "%s%d%%", p.charging ? "+" : "", p.battery_pct);
    } else if (p.charging) {
        snprintf(buf, sizeof(buf), muse_lang_status("Charging %d%%"), p.battery_pct);
    } else {
        snprintf(buf, sizeof(buf), muse_lang_status("Battery %d%%"), p.battery_pct);
    }
    if (strcmp(buf, lv_label_get_text(s_power_lbl)) != 0) {
        lv_obj_set_style_text_font(s_power_lbl, muse_lang_label_font(buf, &lv_font_unscii_8), 0);
        lv_label_set_text(s_power_lbl, buf);
    }
}

/* An avatar without a working pose keeps THINKING's accent. */
__attribute__((weak)) uint32_t muse_pixel_working_accent(void)
{
    return 0;
}

#if CONFIG_MUSE_SMALL_FULL_REPLY
/* While Muse thinks or answers, the caption takes the screen and Muse steps
 * aside; otherwise it's the usual two-line band over the bottom of the face. */
static void set_full_reply(bool on)
{
    if (on == s_full_reply) {
        return;
    }
    s_full_reply = on;
    lv_obj_set_flag(s_canvas, LV_OBJ_FLAG_HIDDEN, on);
    if (on) {
        lv_obj_set_size(s_caption_lbl, s_w, s_full_reply_h);
        lv_obj_set_style_pad_hor(s_caption_lbl, 3, 0);
        lv_obj_set_style_bg_opa(s_caption_lbl, LV_OPA_COVER, 0);
        lv_label_set_long_mode(s_caption_lbl, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_align(s_caption_lbl, LV_ALIGN_TOP_MID, 0, FULL_REPLY_TOP);
        set_full_font();
    } else {
        lv_obj_set_size(s_caption_lbl, SMALL_BAND_W, caption_band_h());
        lv_obj_set_style_bg_opa(s_caption_lbl, LV_OPA_70, 0);
        lv_label_set_long_mode(s_caption_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(s_caption_lbl, LV_ALIGN_BOTTOM_MID, 0, SMALL_BAND_Y);
#if CONFIG_MUSE_CJK_FONT || CONFIG_MUSE_LATIN_FONT
        set_caption_font(lv_label_get_text(s_caption_lbl));   /* the band's font, padding, height and long mode */
#else
        lv_obj_set_style_text_font(s_caption_lbl, &lv_font_unscii_8, 0);
        lv_obj_set_style_pad_hor(s_caption_lbl, 0, 0);
#endif
    }
}
#endif

/* 1.0.25: true when the caption is a page of an unread push card's message.
 * The caption page is NOT a verbatim substring of the card text: the pager
 * (muse_hatch_caption_at) wraps lines and joins them with '\n', and
 * muse_text_strip_markdown drops markdown punctuation. So both sides are
 * normalized (whitespace + markdown chars removed) before the containment
 * test; a page is always a contiguous run of the original characters. */
static void wb_norm_text(const char *src, char *dst, size_t cap)
{
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)src; p && *p && k + 1 < cap; ++p) {
        unsigned char c = *p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
        if (c == '*' || c == '`' || c == '#' || c == '_' || c == '~' || c == '>') continue;
        dst[k++] = (char)c;
    }
    dst[k] = '\0';
}
static bool caption_matches_unread(const char *shown)
{
    if (!shown || strlen(shown) < 9) return false;   /* ignore tiny coincidences */
    static char s_cap_norm[512];
    static char s_msg_norm[800];
    wb_norm_text(shown, s_cap_norm, sizeof(s_cap_norm));
    size_t clen = strlen(s_cap_norm);
    if (clen < 9) return false;
    for (int i = 0; i < s_unread_n; i++) {
        if (!s_unread_msg[i][0]) continue;
        wb_norm_text(s_unread_msg[i], s_msg_norm, sizeof(s_msg_norm));
        /* 1.0.26: the caption can keep the push marker prefix the card text
         * has stripped ("【圆屏】…"): a page's tail after dropping the leading
         * marker is a contiguous run of the card message. Try each small
         * leading offset (up to 24 bytes ≈ two bracketed tokens). */
        for (size_t k = 0; k + 9 <= clen && k <= 24; k++) {
            if (strstr(s_msg_norm, s_cap_norm + k)) return true;
        }
    }
    return false;
}

static void update_status(muse_mode_t mode, float now)
{
#if CONFIG_MUSE_PLUSH175
    uint32_t accent = 0xffffff;   /* 1.0.2: no pixel-theme accent colours */
#else
    uint32_t accent = muse_pixel_accent(mode);
#endif
    const char *name = mode == MUSE_MODE_IDLE ? s_idle_name : MODE_NAMES[mode];
    if (mode == MUSE_MODE_THINKING && muse_voice_call_view() == MUSE_VOICE_VIEW_WORKING) {
        name = "Working";   /* sentence case, as MODE_NAMES */
#if !CONFIG_MUSE_PLUSH175
        uint32_t working = muse_pixel_working_accent();
        if (working) accent = working;   /* the ring and label match the working avatar */
#endif
    }
#if CONFIG_MUSE_BOARD_M5STACK_STOPWATCH_FAMILY && CONFIG_MUSE_REALTIME_VOICE
    const char *call_name = muse_voice_call_label();
    const char *hint = muse_voice_call_hint();
    if (call_name) name = call_name;
    if (s_talk_hint_lbl) {
        /* Hidden over the settings rows, as the rim icons are, and once the
         * call is ending (an empty hint). */
        bool show = hint && hint[0] && !(s_tv && lv_tileview_get_tile_active(s_tv) == s_settings);
#if CONFIG_MUSE_BAMBU175
        show = show && !s_settings_open;
#endif
        lv_obj_set_flag(s_talk_hint_lbl, LV_OBJ_FLAG_HIDDEN, !show);
        lv_obj_set_flag(s_end_hint_lbl, LV_OBJ_FLAG_HIDDEN, !show);
        if (show && strcmp(lv_label_get_text(s_talk_hint_lbl), hint)) {
            lv_label_set_text(s_talk_hint_lbl, hint);
        }
    }
#endif
    /* Muse's own status in place of Ready while no turn (or call) runs, so a
     * request from the phone or a scheduled task shows here too: the
     * server's label when it sent one, in the owner's language. */
    muse_state_presence(&s_presence, s_presence_text, sizeof(s_presence_text), &s_presence_version);
    muse_presence_t presence = mode == MUSE_MODE_IDLE && name == MODE_NAMES[MUSE_MODE_IDLE]
                                   ? s_presence : MUSE_PRESENCE_UNKNOWN;
    if (presence == MUSE_PRESENCE_BUSY) {
        name = "Working";
#if CONFIG_MUSE_PLUSH175
        accent = 0xffffff;
#else
        uint32_t working = muse_pixel_working_accent();
        accent = working ? working : muse_pixel_accent(MUSE_MODE_THINKING);
#endif
    } else if (presence == MUSE_PRESENCE_APPROVAL) {
        name = "Needs approval";
        accent = COLOR_APPROVAL;
    } else if (presence == MUSE_PRESENCE_NO_CREDITS) {
        name = "Out of credits";
        accent = COLOR_NO_CREDITS;
    }
    bool server_text = presence > MUSE_PRESENCE_IDLE && s_presence_text[0];
    if (server_text) name = s_presence_text;

    if (name != s_shown_name || (server_text && s_presence_version != s_shown_presence_version)) {
        const char *shown = server_text ? name : muse_lang_status(name);   /* the server's is translated already */
        /* The state in the UI font (Montserrat 20), the compact layout in its 8 px cell. */
        const lv_font_t *font = muse_lang_label_font(shown, s_small ? &lv_font_unscii_8 : &lv_font_montserrat_20);
        lv_obj_set_style_text_font(s_state_lbl, font, 0);
        static bool s_label_cut;   /* sized for a server label: one line, cut with dots */
        if ((server_text || s_label_cut) && !muse_board->rim_controls) {
            /* The server's label can be long: one line inside the ring (the
             * screen's width on a compact one), cut with dots, as tall as
             * this label's font, which follows its script. The round
             * StopWatch's label is cut to its safe chord already. */
            int line = lv_font_get_line_height(font), w = s_small ? s_w : s_w * 3 / 5;
            if (server_text && muse_board->round) {
                /* No wider than the circle where the line sits (a compact
                 * round face's label is near the top). */
                lv_area_t at;
                lv_obj_get_coords(s_state_lbl, &at);
                int r = (s_w < s_h ? s_w : s_h) / 2, d = s_h / 2 - (at.y1 + line / 2);
                int chord = d > -r && d < r ? 2 * (int)sqrtf((float)(r * r - d * d)) : 0;
                w = chord < w ? chord : w;
            }
            lv_label_set_long_mode(s_state_lbl, server_text ? LV_LABEL_LONG_MODE_DOTS : LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_size(s_state_lbl, server_text ? w : LV_SIZE_CONTENT, server_text ? line : LV_SIZE_CONTENT);
            lv_obj_set_style_text_align(s_state_lbl, LV_TEXT_ALIGN_CENTER, 0);
            s_label_cut = server_text;
        }
        if (s_small) {
            /* The compact cell's 1 px letter gap, unless it would make the
             * label wider than the screen ("Can't reach Muse" on 135 px). */
            lv_point_t sz;
            lv_text_get_size(&sz, shown, font, 1, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            lv_obj_set_style_text_letter_space(s_state_lbl, sz.x <= s_w ? 1 : 0, 0);
        }
        lv_label_set_text(s_state_lbl, shown);
        s_shown_name = name;
        s_shown_presence_version = s_presence_version;
    }
    if ((int)mode != s_shown_state || accent != s_shown_status_accent) {
        muse_theme_set_style_text_color(s_state_lbl, lv_color_hex(accent), 0);
        if (s_ring) {
            muse_theme_set_style_arc_color(s_ring, lv_color_hex(accent), LV_PART_INDICATOR);
        } else if (s_bar) {
            muse_theme_set_style_bg_color(s_bar, lv_color_hex(accent), 0);
        }
        #if CONFIG_MUSE_ROTATE175 && CONFIG_MUSE_WAKEWORD_ENABLE
        set_mic_color(mode == MUSE_MODE_LISTENING || muse_wakeword_listening() ? accent : COLOR_DIM);
#else
        set_mic_color(mode == MUSE_MODE_LISTENING ? accent : COLOR_DIM);   /* legacy face icon */
#endif
        s_shown_state = (int)mode;
        s_shown_status_accent = accent;
        s_shown_lit = -1;
    }

    /* Ring: phase progress while listening/speaking, a spinner while thinking
     * or while Muse is busy, and all of it while it waits for an approval. */
    bool spin = mode == MUSE_MODE_THINKING || (presence == MUSE_PRESENCE_BUSY && !muse_board->epaper);
    int ring = 0;
    if (mode == MUSE_MODE_LISTENING || mode == MUSE_MODE_SPEAKING) {
        ring = (int)(muse_state_progress() * RING_RANGE);
    } else if (spin) {
        ring = RING_RANGE / 6;
    } else if (presence == MUSE_PRESENCE_APPROVAL) {
        ring = RING_RANGE;
    }
    if (s_ring && spin && !notify_card_active()) {
        /* Move the indicator rather than rotate the arc: a rotation redraws
         * the whole ring, and with it the whole screen. 1.03: frozen under
         * the push card -- its per-frame redraw under the card text was
         * part of the mosaic; the card itself says Muse wants ning. */
        int start = (int)(now * 300.0f) % 360;
        lv_arc_set_angles(s_ring, start, start + ring * 360 / RING_RANGE);
        s_ring_value = -1;
    } else if (s_ring && !notify_card_active()) {
        if (s_ring_value < 0) {
            lv_arc_set_bg_start_angle(s_ring, 0);   /* unchanged, but puts the value's angles back */
        }
        if (ring != s_ring_value) {
            lv_arc_set_value(s_ring, ring);
            s_ring_value = ring;
        }
    } else if (s_bar) {
        /* Bar along the bottom edge; a sliding segment while thinking. */
        int x = spin ? (int)(now * s_w) % s_w : 0;
        int w = ring * s_w / RING_RANGE;
        if (ring != s_ring_value || x) {
            lv_obj_set_width(s_bar, w);
            lv_obj_align(s_bar, LV_ALIGN_BOTTOM_LEFT, x, 0);
            s_ring_value = ring;
        }
    }

    /* The mic's meter; a reply's page has the room while answering. */
    bool meter = mode == MUSE_MODE_LISTENING;
    set_meter_visible(meter);
    if (meter && !s_small && !s_home) {
        int lit = (int)lroundf(s_level * METER_SEGS);
        if (lit != s_shown_lit || accent != s_shown_accent) {
            invalidate_meter();
            for (int i = 0; i < METER_SEGS; i++) {
                /* Outer segments light last, like a centred VU. */
                int rank = abs(2 * i - (METER_SEGS - 1)) / 2;
                bool on = rank < (lit + 1) / 2;
                muse_theme_set_style_bg_color(s_meter[i], lv_color_hex(on ? accent : COLOR_METER_OFF), 0);
            }
            s_shown_lit = lit;
            s_shown_accent = accent;
        }
    }

    MUSE_CAPTION_BSS static char caption[MUSE_CAPTION_MAX];
    bool fresh = muse_state_caption(caption, sizeof(caption), &s_caption_version);
#if CONFIG_MUSE_PLUSH175
    /* 1.0.21: a card over the character (push card or the system's full-screen
     * image push) suppresses the caption below the character for as long as
     * it is up. The flag used to be recomputed only when the caption text
     * changed, so a card arriving over an unchanged caption left it visible.
     * Forcing fresh on every card up/down edge re-applies the hidden flag. */
    bool card_up = notify_card_active() || s_image_dsc.data != NULL ||
                   caption_matches_unread(caption);
    static bool s_card_up_prev;
    if (card_up != s_card_up_prev) {
        s_card_up_prev = card_up;
        fresh = true;
    }
#else
    bool card_up = notify_card_active();
#endif
    const char *shown = caption;
#if CONFIG_MUSE_PLUSH175
    /* 1.0.11 (ning): no "Muse 挂断了" line after a call. */
    if (strstr(shown, "\xe6\x8c\x82\xe6\x96\xad\xe4\xba\x86") ||
        strstr(shown, "CALL ENDED") || strstr(shown, "ENDED THE CALL")) {
        shown = "";
    }
#endif
    int answer = -1;
    bool relaid = false;   /* the read page moved under the reply showing */
#if CONFIG_MUSE_BOARD_SENSECAP_WATCHER
    /* The review page has its own buffer, so the live caption is still there to
     * go back to when review ends, including any that arrived meanwhile. */
    static char review[MUSE_CAPTION_MAX];
    static muse_review_view_t view;
    bool reviewing = muse_review_active();
#endif
    if (s_reply_lbl) {
        /* The speaker picks the layout, even mid-reply: the voice task pages to fit. */
        int layout = muse_board->audio_init && muse_settings_speaker_on() ? ANSWER_HEARD : ANSWER_READ;
#if CONFIG_MUSE_BOARD_SENSECAP_WATCHER
        if (reviewing) layout = ANSWER_READ;
#endif
        if (muse_settings_text_size() != s_read_size) {
            layout_read(muse_settings_text_size());
            layout_heard(muse_settings_text_size(), s_ring_in);   /* 1.36 */
            if (s_page_for == ANSWER_READ || s_page_for == ANSWER_HEARD) {
                s_page_for = -1;   /* its pages wrap again for the new size */
            }
            relaid = s_answer == ANSWER_READ || s_answer == ANSWER_HEARD;   /* set_answer() puts the label in its new place */
        }
        if (layout != s_page_for) {
            s_page_for = layout;
            muse_chat_set_caption_px(s_answers[layout].w, reply_glyph_px);
            muse_state_set_page(MUSE_CAPTION_MAX * 2 / 3 / s_answers[layout].lines - 1,
                                s_answers[layout].lines);
#if CONFIG_MUSE_BOARD_SENSECAP_WATCHER
            view.stale = true;   /* a page wrapped for the old layout is wrapped again */
#endif
        }
        if ((mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING) && !muse_passcode_ui_locked_face()) {
            answer = layout;   /* no reply text on the locked face */
        }
#if CONFIG_MUSE_BOARD_SENSECAP_WATCHER
        bool review_changed;
        reviewing = muse_review_frame(&view, review, sizeof(review), &review_changed);
        if (reviewing) {
            answer = ANSWER_READ;
            shown = review;
        }
        if (review_changed) {
            fresh = true;
            if (reviewing) {
                char position[24];
                snprintf(position, sizeof(position), "%d / %d", view.page, view.pages);
                lv_label_set_text(s_review_position, position);
            }
            lv_obj_set_flag(s_review_position, LV_OBJ_FLAG_HIDDEN, !reviewing);
        }
#endif
    }
    if (answer != s_answer || relaid) {
        set_answer(answer);
        fresh = true;   /* the caption moves between labels */
    }
    if (fresh) {
        lv_obj_t *lbl = answer >= 0 ? s_reply_lbl : s_caption_lbl;
        if (answer >= 0) lv_obj_set_style_text_font(lbl, s_answers[answer].font, 0);
#if CONFIG_MUSE_CJK_FONT || CONFIG_MUSE_LATIN_FONT
        if (s_long) {
            lv_obj_set_style_text_font(s_caption_lbl, long_caption_font(shown), 0);
        } else if (s_small) {
            set_caption_font(shown);
        }
        if (lbl == s_caption_lbl ? !s_small : !s_answers[answer].own_font) {
            lv_obj_set_style_text_font(lbl, caption_font_for(shown), 0);
        }
#endif
        if (lbl == s_caption_lbl && shown == caption) {
            muse_text_sentence_case(caption);   /* captions in sentence case; a reply's own text stays as written */
        }
        if (answer >= 0 && muse_voice_in_call()) {
            shown = live_caption_tail(shown, &s_answers[answer], lv_obj_get_style_text_font(lbl, 0));
        }
        lv_label_set_text(lbl, shown);
#if CONFIG_MUSE_PLUSH175
        /* 1.0.12: capsule hugs the text, vertically centred, in
         * the call (reply) and long-press (caption) alike; the
         * centre stays below the chest. */
        if (answer >= 0) {
            const answer_layout_t *l = &s_answers[answer];
            plush_capsule_fit(lbl, shown, l->w / l->scale,
                              l->top + l->h / 2);
        } else if (lbl == s_caption_lbl && !s_small && !s_home) {
            plush_capsule_fit(lbl, shown, CAPTION_W,
                              lv_obj_get_y(lbl) + lv_obj_get_height(lbl) / 2
                                  - s_h / 2);
        }
#else
        if (answer == ANSWER_READ) {
            const answer_layout_t *l = &s_answers[answer];
            lv_point_t size;
            const lv_font_t *font = lv_obj_get_style_text_font(lbl, 0);
            lv_text_get_size(&size, shown, font, 0, CAPTION_LINE_SPACE,
                             l->w / l->scale, LV_TEXT_FLAG_NONE);
            int height = size.y < l->h / l->scale ? size.y : l->h / l->scale;
            if (height < 1) height = 1;
#if CONFIG_MUSE_PLUSH175
            height += 14;   /* the caption backdrop's vertical padding */
#endif
            lv_obj_set_height(lbl, height);
            lv_obj_set_style_transform_pivot_y(lbl, height / 2, 0);
#if CONFIG_MUSE_PLUSH175
            lv_obj_align(lbl, LV_ALIGN_CENTER, 0, l->top + l->h / 2 + 18);   /* below the chest */
#else
            lv_obj_align(lbl, LV_ALIGN_CENTER, 0, l->top + l->h / 2);
#endif
        }
#endif
#if CONFIG_MUSE_SMALL_FULL_REPLY
        if (s_full_reply) {
            set_full_font();
        }
#endif
        if (s_long && s_muse_up != (shown[0] != '\0')) {
            s_muse_up = shown[0] != '\0';
            move_muse(s_canvas_px, s_muse_up ? LONG_MUSE_TOP + s_canvas_px / 2 - s_h / 2 : s_big_y);
        }
        /* The home shows captions in its state line (muse_home.c). */
        /* 1.03 / 1.0.21: card up = caption suppressed (same push text, one showing);
         * the system's full-screen image push suppresses it the same way. */
        lv_obj_set_flag(lbl, LV_OBJ_FLAG_HIDDEN,
                        !shown[0] || card_up || (s_home && lbl == s_caption_lbl));
        if (s_reply_lbl) {
            lv_obj_add_flag(answer >= 0 ? s_caption_lbl : s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
        }
#if CONFIG_MUSE_SMALL_FULL_REPLY
        s_caption_shown = shown[0] != '\0';
#endif
    }
#if CONFIG_MUSE_SMALL_FULL_REPLY
    if (s_small && !s_long) {
        apply_text_size();
        set_full_reply(s_caption_shown && (mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING));
    }
#endif
#if CONFIG_MUSE_PLUSH175
    /* 1.0.12 (ning): normally nothing over the character -- with
     * no caption text, neither capsule (text or black backdrop)
     * stays up, call end included. Flag checks only, no redraw
     * when already hidden. */
    if (!shown[0]) {
        if (s_caption_lbl && !lv_obj_has_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(s_caption_lbl, LV_OBJ_FLAG_HIDDEN);
        if (s_reply_lbl && !lv_obj_has_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(s_reply_lbl, LV_OBJ_FLAG_HIDDEN);
    }
#endif
#if CONFIG_MUSE_PLUSH175
    /* 1.0.22: the pill takes the date row only while there is a real
     * working/activity word on the state row to protect: the label is visible
     * and shows something other than the short idle word. Speaking / thinking
     * / listening have an EMPTY state word (MODE_NAMES) and the reply page
     * hides the label — in both cases the date must stay, pill stays on the
     * state row (y=172). */
    s_state_busy = s_state_lbl && !lv_obj_has_flag(s_state_lbl, LV_OBJ_FLAG_HIDDEN) &&
                   (presence >= MUSE_PRESENCE_BUSY ||
                    (name && name[0] && strcmp(name, s_idle_name) != 0));
#endif
    update_power(now);
}

static volatile bool s_snapshot;

/* muse_ui_run_in_lvgl: one function and its argument waiting for the LVGL
 * task. 0 free, 1 being written, 2 ready (any task may post; the frame tick
 * takes it). */
static atomic_int s_run_state;
static void (*s_run_fn)(const char *arg);
static char s_run_arg[48];

bool muse_ui_run_in_lvgl(void (*fn)(const char *arg), const char *arg)
{
    int expect = 0;
    if (!fn || strlen(arg) >= sizeof(s_run_arg) || !atomic_compare_exchange_strong(&s_run_state, &expect, 1)) {
        return false;
    }
    strcpy(s_run_arg, arg);
    s_run_fn = fn;
    atomic_store(&s_run_state, 2);
    return true;
}

static void run_posted(void)
{
    if (atomic_load(&s_run_state) != 2) {
        return;
    }
    char arg[sizeof(s_run_arg)];
    void (*fn)(const char *) = s_run_fn;
    strcpy(arg, s_run_arg);
    atomic_store(&s_run_state, 0);
    fn(arg);
}
bool muse_ui_update_prompt_shown(void)
{
    return atomic_load(&s_ask_shown);
}

bool muse_ui_card_shown(void)
{
    return atomic_load(&s_card_shown);
}

#if LV_USE_SNAPSHOT
static volatile int s_bench_page = -1;
void muse_ui_bench_page(bool settings)
{
    s_bench_page = settings ? 1 : 0;   /* applied in the LVGL task */
}
#endif

/* Streams the screen over the USB cable as base64 RGB565 (bench testing; needs
 * LV_USE_SNAPSHOT, which devices/sdkconfig.muse-bench turns on). */
static void send_snapshot(void)
{
#if LV_USE_SNAPSHOT
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
    if (!buf) {
        return;
    }
    enum { RAW = 144 };   /* lines must fit the driver's 256-byte TX ring */
    char hdr[48];
    int n = snprintf(hdr, sizeof(hdr), "\nSNAP BEGIN %d %d %d\n", (int)buf->header.w, (int)buf->header.h, RAW);
    if (!muse_console_write(hdr, n)) {
        goto done;
    }
    static unsigned char b64[4 * RAW / 3 + 4];
    for (uint32_t y = 0; y < buf->header.h; y++) {
        const unsigned char *p = buf->data + y * buf->header.stride;
        size_t left = buf->header.w * 2;
        while (left) {
            size_t chunk = left > RAW ? RAW : left, olen;
            mbedtls_base64_encode(b64, sizeof(b64), &olen, p, chunk);
            b64[olen++] = '\n';
            if (!muse_console_write(b64, olen)) {
                goto done;
            }
            p += chunk;
            left -= chunk;
        }
    }
    muse_console_write("SNAP END\n", 9);
done:
    lv_draw_buf_destroy(buf);
#else
    muse_console_write("\nSNAP OFF\n", 10);   /* so snap.py can say why */
#endif
}

void muse_ui_request_snapshot(void)
{
    s_snapshot = true;
}

/* A legacy custom C renderer can keep its original four-function API. */
__attribute__((weak)) void muse_pixel_set_background(uint32_t rgb) {(void)rgb;}

void muse_ui_page_name(char *buf, size_t n)
{
    const char *pass = muse_passcode_ui_page_name();   /* the passcode screens: "keypad", "wait", "forgot", "locked" */
    if (pass) {
        snprintf(buf, n, "passcode/%s", pass);
    } else if (s_image_dsc.data) {
        strlcpy(buf, "image", n);
    } else if (!s_tv) {
        strlcpy(buf, muse_menu_is_open() ? "menu" : "face", n);
#if CONFIG_MUSE_BAMBU175
    } else if (s_settings_open) {
        if (muse_settings_ui_in_subpage()) {
            snprintf(buf, n, "settings/%s", muse_settings_ui_page_name());
        } else {
            strlcpy(buf, "settings", n);
        }
    } else if (s_printer && lv_tileview_get_tile_active(s_tv) == s_printer) {
        strlcpy(buf, "printer", n);
#endif
    } else if (s_status && lv_tileview_get_tile_active(s_tv) == s_status) {
        strlcpy(buf, "status", n);
#if CONFIG_MUSE_LATEST_REPLY
    } else if (lv_tileview_get_tile_active(s_tv) == muse_latest_reply_tile()) {
        strlcpy(buf, "latest_reply", n);
#endif
    } else if (lv_tileview_get_tile_active(s_tv) != s_settings) {
        strlcpy(buf, "face", n);
    } else if (muse_settings_ui_in_subpage()) {
        snprintf(buf, n, "settings/%s", muse_settings_ui_page_name());
    } else {
        strlcpy(buf, "settings", n);
    }
}

/* The passcode's rules, every frame, lit or dark: "After 5 min"
 * while dark, 5 minutes idle where the screen stays on (the timeout Never,
 * or Sleep when charged: Never holding it on USB). */
static void passcode_rules_tick(void)
{
    if (s_home) {
        bool stays_on = muse_input_charged_hold() || muse_settings_sleep_s() == 0;
        muse_passcode_tick((uint32_t)(muse_state_idle_secs() * 1000.0f), stays_on, passcode_busy());
    }
}

/* ...and its screens, every lit frame before anything is drawn. */
static void passcode_screens_tick(void)
{
    if (s_home) {
        muse_passcode_ui_tick(!s_tv || lv_tileview_get_tile_active(s_tv) == s_face);
    }
}

/* Drawn files are held off the locked face. */
static bool image_held_off(void)
{
    return muse_passcode_ui_locked_face();
}

/* Every speaker change the
 * gadget didn't make itself shows at once with the volume overlay its own
 * controls use, plus who made it. In a call, the call's controls (their
 * level bar, the source on their hint line); on the home layout, Speaker's
 * volume card with the source under the level; on the compact and keys-only
 * faces (no volume card), the caption line, as their speaker key's "Speaker
 * on" / "Speaker off". muse_app.c wakes a dark panel for it. LVGL task. */
static muse_vol_watch_t s_vol_watch;

static void volume_watch(void)
{
    muse_vol_by_t by_who;
    uint32_t changes = muse_settings_volume_changes(&by_who);   /* sets by_who: before it's passed */
    const char *by = muse_vol_watch(&s_vol_watch, changes, by_who);
    if (!by) {
        return;
    }
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (muse_call_volume_by(by)) {
        return;
    }
#endif
    /* The volume card isn't opened over a passcode screen or the locked face
     * (muse_home_volume_by says no there): the caption line says it. */
    if (s_home && !muse_passcode_ui_covering() && muse_home_volume_by(by)) {
        return;
    }
    if (muse_board->audio_init) {
        int v = muse_settings_speaker_on() ? muse_settings_volume() : 0;
        if (v) {
            muse_state_set_caption("%s: %d%%", muse_lang_message(by), v);
        } else {
            muse_state_set_caption("%s: muted", muse_lang_message(by));
        }
        ESP_LOGI(TAG, "volume %d%% (%s): on the caption line", v, by);
    }
}

static void frame_tick_body(void)
{
#if CONFIG_MUSE_BAMBU175
    clock175_release_poll();   /* 1.16: pre-TTS foreground release, LVGL task */
#endif
#if CONFIG_MUSE_PIXEL_AVATAR
    muse_pixel_avatar_poll(); /* bounded retry; independent of cloud success */
#endif
#if CONFIG_MUSE_AVATAR_SYNC && CONFIG_MUSE_UI_THEME
    muse_avatar_theme_tick();
#endif
#if CONFIG_MUSE_UI_THEME
    if (muse_theme_lvgl_tick()) {
        muse_pixel_set_background(muse_theme_background());
        s_cells_valid = false;
        if (s_canvas) lv_obj_invalidate(s_canvas);
    }
#endif
    run_posted();   /* a bench press that reads LVGL's objects (muse_ui_run_in_lvgl) */
#if LV_USE_SNAPSHOT
    if (s_bench_page >= 0) {
        bool settings = s_bench_page != 0;
        s_bench_page = -1;
#if CONFIG_MUSE_BAMBU175
        if (settings) {
            settings_overlay_open();
        } else if (s_tv) {
            settings_overlay_close(false);
            lv_tileview_set_tile(s_tv, s_face, LV_ANIM_OFF);
        }
#else
        if (s_tv) lv_tileview_set_tile(s_tv, settings ? s_settings : s_face, LV_ANIM_OFF);
#endif
    }
#endif
#if CONFIG_MUSE_LATEST_REPLY
    muse_latest_reply_tick();
#endif
    update_control_hints(muse_state_mode(NULL));
    if (s_snapshot) {
        s_snapshot = false;
        send_snapshot();
    }
    image_sync();
#if CONFIG_MUSE_BOARD_WXM_WG1200 || CONFIG_MUSE_BAMBU175
    notify_sync();
#endif
    face_bg_sync();
#if CONFIG_MUSE_PLUSH175
    face_bg_dirty_sync();   /* a fresh plush frame: repaint its region */
    plush_clock_sync();     /* home time/date, once a minute */
#endif
    volume_hint_sync();
    s_avatar_up = false;   /* until this frame gets to drawing Muse */
    float mode_t;
    muse_mode_t mode = muse_state_mode(&mode_t);
    float now = (float)esp_timer_get_time() / 1e6f;

    if (mode != s_last_mode) {
        if (muse_voice_in_call()) s_level = 0;   /* do not smooth speaker energy into the mic meter */
        muse_perf_face();
        bool to_face = mode == MUSE_MODE_LISTENING;
#if CONFIG_MUSE_BOARD_WXM_WG1200
        /* A touchscreen turn has no listening: it starts by thinking. */
        to_face = to_face || (mode == MUSE_MODE_THINKING && s_last_mode == MUSE_MODE_IDLE);
#endif
        if (to_face) {
            image_hide_locked();
            muse_ui_show_face();
        }
#if CONFIG_MUSE_VOICE_NOTE_TOGGLE
        s_note_listening = mode == MUSE_MODE_LISTENING;
        update_tileview_swipe();
#endif
        s_last_mode = mode;
    }
    passcode_rules_tick();
    update_card_wake();
    if (update_sleep()) {
        atomic_store(&s_ask_shown, false);   /* dark: the update card isn't on show, and its presses don't count */
        return;
    }
#if CONFIG_MUSE_REPLY_NOTIFY
    {
        float flash = muse_state_flash_level();
        if (flash > 0) {
            lv_obj_set_style_bg_opa(s_flash, (lv_opa_t)(flash * 170), 0);
            lv_obj_remove_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
        } else if (!lv_obj_has_flag(s_flash, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
        }
    }
#endif
    passcode_screens_tick();
    muse_home_bench_tick();   /* the "Bench" mark, over whatever LVGL shows (over video: muse_call.c) */
    volume_watch();   /* before video, so a call's video shows it too */
#if CONFIG_MUSE_VIDEO
    if (muse_video_tick()) {
        muse_menu_close();
        atomic_store(&s_ask_shown, false);   /* the update card under it isn't on show: its presses don't count */
        muse_link_prompt_hidden();   /* nor is a setup prompt: disarmed, it arms again once back on show */
        return;   /* video covers everything */
    }
#endif
#if CONFIG_MUSE_APP_VIEW
    if (muse_app_view_tick()) {
        muse_menu_close();
        update_chrome(now);   /* the pairing card stays above the app */
        return;   /* an app covers everything else */
    }
#endif
#if CONFIG_MUSE_BAMBU175
    if (s_settings_sliding) {
        /* Frozen layer: no avatar render, no chrome/settings tick
         * invalidations competing with the slide's one whole render
         * per present. Mode/sleep above still ran; the settle frame
         * at slide end repaints everything current. Watchdog: a
         * missed end path must never freeze the face for good. */
        if (!s_setdrag_claimed && s_settings &&
            !lv_anim_get(s_settings, settings_overlay_y)) {
            ESP_LOGW(TAG, "settings slide watchdog: clearing stuck slide state");
            settings_slide_set(false);
            lv_obj_invalidate(lv_screen_active());
        } else {
            return;
        }
    }
#endif
    update_chrome(now);
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    sync_card();   /* a keypad opened since */
    muse_call_tick();
    muse_subs_tick();   /* a Live call's subtitles without video */
#endif
    if (muse_menu_tick(now)) {
        image_hide_locked();
        return;   /* the menu covers the face */
    }
    if (s_image_dsc.data && !image_held_off()) {
        return;   /* the image covers the face */
    }
    if (s_tv && lv_obj_get_scroll_x(s_tv) != lv_obj_get_x(s_face)) {
        /* Off screen, or sliding to or from settings: hold still so the
         * slide gets the whole frame time. */
        return;
    }

#if CONFIG_MUSE_BAMBU175
    /* v26: call-quiet. The avatar redraws every frame_ms (40 ms) and
     * each redraw is a full-frame 80 MHz QSPI burst next to the codec
     * and amp -- ning hears it as a hiss under Muse's voice in live
     * calls (audio code itself is unchanged since before v17; the
     * full-frame chase refresh is what is new). During a call the
     * face redraws at 4 fps instead of 25: chrome, call pill and
     * captions above still tick every frame, only the avatar render
     * (and its QSPI burst) is throttled. Mode changes pass at once.
     * v33: same throttle while local TTS speaks, so full-frame
     * redraws do not starve synthesis/playback into underruns. */
    #if CONFIG_MUSE_LINGTTS175
    if (muse_voice_in_call() || muse_lingtts175_speaking()) {
#else
    if (muse_voice_in_call()) {
#endif
        static int64_t s_call_draw_us;
        int64_t now_us = esp_timer_get_time();
        /* 1.08: local TTS at 10 fps (was 4) so the character keeps
         * moving while speaking; the worker now yields duty-cycle
         * (muse_lingtts175.c) so synthesis is not starved. Calls
         * keep 4 fps (hiss). Captions tick every frame even when
         * the avatar draw is throttled -- before, update_status sat
         * after this return and captions were 4 fps too. */
        int64_t draw_gap_us = muse_voice_in_call() ? 250000 : 100000;
        if (mode == s_last_mode && now_us - s_call_draw_us < draw_gap_us) {
            update_status(mode, now);
            return;
        }
        s_call_draw_us = now_us;
    }
#endif
    /* Fast attack, slow release keeps the mouth and meter lively but readable. */
    float level = muse_state_level();
    /* The voice task can switch sources after this frame read its mode. */
    if (muse_voice_in_call() &&
        ((mode == MUSE_MODE_LISTENING) != (muse_voice_call_view() == MUSE_VOICE_VIEW_LISTENING))) level = 0;
    s_level += (level - s_level) * (level > s_level ? 0.6f : 0.2f);

    if (face_bg_up()) {
        /* The avatar face: no Pixel Muse to draw, so the turn shows
         * on the turn dot (s_avatar_up stays false). */
        update_status(mode, now);
        return;
    }
    s_avatar_up = true;
    float pose_dizzy = 0.0f, pose_sleepy = 0.0f, pose_waking = 0.0f;
    float pose_tickle = 0.0f, pose_pant = 0.0f;
#if CONFIG_MUSE_BAMBU175
    expr_pose_feed(mode, &pose_dizzy, &pose_sleepy, &pose_waking,
                   &pose_tickle, &pose_pant);
#elif CONFIG_MUSE_ROTATE175
    if (s_face_active && (mode == MUSE_MODE_IDLE || mode == MUSE_MODE_THINKING)) {
        pose_dizzy = muse_rotate175_dizzy_progress();
    }
#endif
    muse_pose_t pose = {
        /* A pending reply keeps its green progress ring, but isn't speech. */
        .mode = mode == MUSE_MODE_SPEAKING && muse_voice_reply_waiting() ? MUSE_MODE_IDLE : mode,
        .t = now,
        .mode_t = mode_t,
        .level = s_level,
        .happy = muse_state_happiness(),
        .working = muse_voice_call_view() == MUSE_VOICE_VIEW_WORKING ? 1.0f : 0,
        .dizzy = pose_dizzy,
        .sleepy = pose_sleepy,
        .waking = pose_waking,
        .tickle = pose_tickle,
        .pant = pose_pant,
    };
    bool render_builtin = true;
#if CONFIG_MUSE_PIXEL_AVATAR
    bool pixel_drawn=false;
    const muse_pixel_avatar_t *pixel=muse_pixel_avatar_acquire();
    if(pixel) {
        muse_pixel_pose_t p={
            .time_ms=(uint32_t)(esp_timer_get_time()/1000),
            .happy=(uint16_t)(pose.happy<0?0:pose.happy>1?1000:pose.happy*1000),
            .level=(uint16_t)(pose.level<0?0:pose.level>1?1000:pose.level*1000),
            .mode=(uint8_t)pose.mode,
            .working=pose.working>0,
            .reply_has_audio=muse_voice_in_call(),
        };
        muse_pixel_geometry_t g;
        if(muse_pixel_geometry(&pixel->pack,s_muse_src.header.w,&p,&g)) {
            if(!s_pixel_visible || pixel->revision!=s_pixel_revision ||
               g.width!=s_pixel_geometry.width || g.height!=s_pixel_geometry.height ||
               g.left!=s_pixel_geometry.left || g.top!=s_pixel_geometry.top ||
               g.tint!=s_pixel_geometry.tint || g.tint_amount!=s_pixel_geometry.tint_amount) {
                s_pixel_pose=p;s_pixel_geometry=g;s_pixel_revision=pixel->revision;
                lv_obj_invalidate(s_canvas);
            }
            s_pixel_visible=true;pixel_drawn=true;render_builtin=false;
        }
        muse_pixel_avatar_release(pixel);
    } else if(s_pixel_visible) {
        s_pixel_visible=false;s_cells_valid=false;lv_obj_invalidate(s_canvas);
#if CONFIG_MUSE_AVATAR_SYNC
        s_avatar_visible=false;
#endif
    }
    if(!pixel_drawn) {
#endif
#if CONFIG_MUSE_AVATAR_SYNC
#if CONFIG_MUSE_AVATAR_ANIMATIONS
    muse_avatar_motion_tick(&pose);
    const muse_avatar_image_t *personal = muse_avatar_motion_acquire();
    if (!personal) personal = muse_avatar_acquire();
#else
    const muse_avatar_image_t *personal = muse_avatar_acquire();
#endif
    if (personal) {
#if CONFIG_MUSE_AVATAR_ANIMATIONS
        /* End the procedural speaking state when personal idle resumes, so
         * the next fallback turn starts its normal mouth/hand controller. */
        if (!s_avatar_visible) muse_pixel_render(&pose);
        if (personal->release) muse_avatar_motion_seen(personal->revision);
#endif
        uint32_t happy_seq=muse_state_happy_seq();
        if(pose.happy>s_avatar_last_happy+0.1f || (happy_seq!=s_avatar_happy_seq && pose.happy>0))s_avatar_reaction_start=now;
        s_avatar_happy_seq=happy_seq;
        s_avatar_last_happy=pose.happy;
        float age=now-s_avatar_reaction_start,bounce=0;
        if(age>=0 && age<0.85f)bounce=fabsf(sinf(age*7.3919827f))*(1.0f-age/0.85f);
        int voice=pose.mode==MUSE_MODE_SPEAKING?(int)(pose.level*15):0;
        muse_avatar_filter_t filter=MUSE_AVATAR_BILINEAR;
        bool video_frame=false;
#if CONFIG_MUSE_AVATAR_ANIMATIONS
        if(personal->release) {filter=MUSE_AVATAR_FAST_SMOOTH;video_frame=true;}
#endif
        int breath=!video_frame && pose.mode==MUSE_MODE_IDLE?(int)((sinf(now*1.9634954f)+1.0f)*6):0;
        muse_avatar_transform_t transform={1000-(int)(bounce*30)-voice,1000-(int)(bounce*100)-voice-breath,-(int)(bounce*5),filter};
        if(transform.zoom_y<900)transform.zoom_y=900;
        if (!s_avatar_visible || personal->revision != s_avatar_revision ||
            s_canvas_px*transform.zoom_x/1000!=s_canvas_px*s_avatar_transform.zoom_x/1000 ||
            s_canvas_px*transform.zoom_y/1000!=s_canvas_px*s_avatar_transform.zoom_y/1000 ||
            transform.offset_y!=s_avatar_transform.offset_y || transform.filter!=s_avatar_transform.filter) {
            s_avatar_transform=transform;
            s_avatar_revision = personal->revision;
            lv_obj_invalidate(s_canvas);
        }
        s_avatar_visible = true;
        render_builtin = false;
        muse_avatar_release(personal);
    } else if (s_avatar_visible) {
        s_avatar_visible = false;
        s_cells_valid = false;
        lv_obj_invalidate(s_canvas);
    }
#endif
#if CONFIG_MUSE_PIXEL_AVATAR
    }
#endif
#if CONFIG_MUSE_BAMBU175
    /* 1.17: Settings covers the face -- do not spend frame time
     * rendering/invalidating the avatar underneath it. The exit
     * full redraw (settings_overlay_hidden) repaints it whole. */
    if (s_settings_open || s_settings_closing) render_builtin = false;
#endif
#if CONFIG_MUSE_PLUSH175
    render_builtin = false;   /* 1.0.2: pixel theme deleted, never rendered */
#endif
    if (render_builtin && (!muse_board->epaper || mode != s_last_epaper_pose)) {
        muse_pixel_render(&pose);
        invalidate_muse();
        s_last_epaper_pose = mode;
    }

    update_status(mode, now);
#if CONFIG_MUSE_ROTATE175
    rotate175_ui_sync();   /* v42: key icons on their keys, cluster yields */
#endif
}

#define MODE_WATCH_MS 15   /* how soon the face answers a mode change: about one refresh */

static lv_timer_t *s_frame_timer;

/* The face's frame tick runs every frame_ms; a mode change (a talk press
 * starting to listen) shouldn't wait up to a whole frame for it. */
static void mode_watch(lv_timer_t *timer)
{
    (void)timer;
    if (muse_state_mode(NULL) != s_last_mode) {
        lv_timer_ready(s_frame_timer);
    }
    mic_ring_sync();
    turn_dot_sync();   /* within a refresh of the change, like the ring */
#if CONFIG_MUSE_PLUSH175
    plush_status_layout_sync();   /* 1.0.7: row yields to ring/dot */
    plush_wave_sync();           /* 1.0.10: call waveform inside the ring */
#endif
#if CONFIG_MUSE_ROTATE175
#if CONFIG_MUSE_BAMBU175
    if (!s_settings_sliding)   /* icons frozen with the layer; phi still sampled at fill */
#endif
    rotate175_ui_sync();   /* track phi between frames (15 ms) */
#endif
}

static void frame_tick(lv_timer_t *timer)
{
    /* WB wb2 power: the 40 ms frame tick kept LVGL waking 25x/s while the
     * screen-off clock was lit; the clock only needs ~4 updates/s. */
#if CONFIG_MUSE_BAMBU175
    lv_timer_set_period(timer, (muse_state_asleep() && muse_ui_clock175_showing()) ? 250
                                                                                   : muse_board->frame_ms);
#else
    lv_timer_set_period(timer, muse_board->frame_ms);
#endif
    /* 1.17 frame budget log: UI tick cost avg/max every 5 s, with
     * settings state and free PSRAM, so smoothness claims are
     * measured on hardware (present gear/dropped-mid ride the
     * existing 10 s present log in muse_lcd_bands.c). Budget:
     * tick well under one TE period (16.8 ms); settings scroll
     * should hold gear 1-2 (60/30 fps present). */
    static int64_t s_ft_sum, s_ft_max, s_ft_log_us;
    static uint32_t s_ft_n;
    int64_t t0 = esp_timer_get_time();
    frame_tick_body();
    turn_dot_sync();
    int64_t dt = esp_timer_get_time() - t0;
#if CONFIG_MUSE_PERF
    muse_perf_ui_tick(dt);
#endif
    s_ft_sum += dt;
    if (dt > s_ft_max) s_ft_max = dt;
    s_ft_n++;
    if (t0 - s_ft_log_us >= 5000000 && s_ft_n) {
        s_ft_log_us = t0;
        ESP_LOGI(TAG, "1.17 frame: ui_tick avg %lld us max %lld us n %u settings %d free PSRAM %u",
                 (long long)(s_ft_sum / s_ft_n), (long long)s_ft_max, (unsigned)s_ft_n,
#if CONFIG_MUSE_BAMBU175
                 (int)s_settings_open,
#else
                 0,
#endif
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        s_ft_sum = s_ft_max = 0;
        s_ft_n = 0;
    }
}

esp_err_t muse_ui_start(void)
{
    muse_link_set_prompt_ui();   /* the pairing card draws Link's prompt: each one arms at its first showing */
    s_w = muse_board->width;
    s_h = muse_board->height;
    /* The full layout assumes room for the 466 px board's header and bottom
     * captions. Short landscape panels (BOX-3, and 480x320, where the full
     * layout's status line would sit above the screen) need the compact
     * layout too, as does anything narrower than its fixed 256 px captions. */
    bool short_landscape = s_w > s_h && s_h <= 320;
    s_small = s_h < 200 || s_w < 200 || short_landscape || s_w < 300;
    s_tall = s_small && s_h >= s_w + 64;
    s_long = s_tall && s_h >= 3 * s_w;
    /* Small screens keep room for the status line and button icons. A narrow
     * one is as wide as Muse gets, in whole pixels. */
    s_canvas_px = s_small ? s_h * 3 / 4 : MUSE_PX_W * 5;
    if (short_landscape) {
        /* Leave the header's first 40 rows and bottom captions clear. */
        s_canvas_px = s_h * 2 / 3;
    }
    if (muse_board->avatar_px > 0) {
        s_canvas_px = muse_board->avatar_px;
    }
    if (s_canvas_px > s_w) {
        s_canvas_px = s_w / MUSE_PX_W * MUSE_PX_W;
    }
    s_dy = (s_h - 466) / 2;
    if (!s_small && muse_board->round && s_dy < 0) {
        /* A shorter screen moves the labels out towards its edges, but a
         * smaller circle's edges curve away from them. Keep them where they
         * are and shrink Muse to whole pixels that fit between them. */
        s_canvas_px = (MUSE_PX_W * 5 + 2 * s_dy) / MUSE_PX_W * MUSE_PX_W;
        s_dy = 0;
    }

#if MUSE_HOME_UI
    s_home = muse_board->touch && !s_small && !muse_board->epaper;
#endif
    muse_passcode_set_supported(s_home);   /* the passcode lock on the v1.0 home's panels (Settings > Passcode) */
    if (s_home) {
        muse_home_geom(s_w, s_h, muse_board->round, muse_board->corner_px, &s_hg);
        s_canvas_px = s_hg.muse_px;
        s_dy = 0;
    }

    muse_mic_ring_init(s_w, s_h, muse_board->round, muse_board->corner_px);
    muse_turn_dot_init(s_w, s_h, muse_board->round, muse_board->corner_px);
#if CONFIG_MUSE_PLUSH175
    muse_turn_dot_set_cy(32.0f);   /* 1.0.13 (ning): centred on the status row (y20+24/2), not above it */
#endif
    muse_turn_dot_set_static(muse_board->epaper);
    s_avatar_std = muse_turn_dot_avatar_ok(muse_pixel_accent(MUSE_MODE_THINKING), muse_pixel_accent(MUSE_MODE_SPEAKING));
    if (!s_avatar_std) {
        ESP_LOGI(TAG, "avatar accents aren't the standard ones: the turn dot shows over the face too");
    }
    lv_display_t *disp = muse_board->display_start(&s_indev);
    muse_touch_attach(s_indev);   /* touches for a phone's app too (muse_touch.h) */
    muse_touch_set_shareable(touch_shareable);   /* only the face's */
    if (!disp) {
        ESP_LOGE(TAG, "display init failed");
        return ESP_FAIL;
    }

    s_image_mutex = xSemaphoreCreateMutex();
    muse_board->display_lock(-1);
    /* Until someone picks a Text size, replies keep the size they had before
     * there was one: Montserrat 14 on a small screen's full-screen page,
     * unscii-16 (doubled from 400 px) on a bigger screen's. Brazilian
     * Portuguese has accented letters on most pages, which unscii lacks, so
     * there a bigger screen starts at Large, Montserrat 28 with the letters. */
#if CONFIG_MUSE_BOARD_WXM_WG1200
    /* No speaker, so every caption is read, the long "SENT:" prompt of a
     * swipe-down card included: Montserrat 14 puts it on a page or two. */
    muse_settings_set_text_size_default(MUSE_TEXT_XSMALL);
#elif CONFIG_MUSE_UI_LANG_PT_BR
    muse_settings_set_text_size_default(s_small ? MUSE_TEXT_SMALL : MUSE_TEXT_LARGE);
#else
    muse_settings_set_text_size_default(s_small ? MUSE_TEXT_SMALL : MUSE_TEXT_XLARGE);
#endif
    muse_theme_lvgl_init();
    muse_pixel_set_background(muse_theme_background());
    build_screen();
    if (s_home && s_status) {   /* the Status page is the home's */
        muse_status_build(s_status);
    }
    if (s_settings) {
        muse_settings_ui_build(s_settings);
    } else {
        muse_menu_build(lv_screen_active(), s_w, s_h);
    }
    build_overlays();
#if CONFIG_MUSE_BAMBU175
    build_settings_handles();
#endif
#if CONFIG_MUSE_ROTATE175
    muse_rotate175_init();   /* v41: rotation + dizzy sampling timer */
#endif
    s_frame_timer = lv_timer_create(frame_tick, muse_board->frame_ms, NULL);
#if CONFIG_MUSE_PLUSH175
    lv_timer_create(face_bg_tick_cb, 8, NULL);
#endif
    lv_timer_create(mode_watch, MODE_WATCH_MS, NULL);
    muse_perf_start(disp, s_indev);
#if CONFIG_MUSE_MIRROR
    lv_indev_t *mirror_pointer = muse_mirror_start(disp);
    if (mirror_pointer) lv_indev_add_event_cb(mirror_pointer, on_any_press, LV_EVENT_PRESSED, mirror_pointer);
#endif
#if CONFIG_MUSE_BAMBU175
    clock175_start();
#endif
    s_ready = true;
    muse_board->display_unlock();

    ESP_LOGI(TAG, "UI up: %dx%d, %d px Muse, %d ms frames", s_w, s_h, s_canvas_px, muse_board->frame_ms);
    return ESP_OK;
}

void muse_ui_goto(const char *page)
{
    if (!s_tv || !page) {
        return;
    }
    lv_display_trigger_activity(NULL);   /* counts as a touch for the menu's 30 s close */
    if (!strcmp(page, "status") && s_status) {
#if CONFIG_MUSE_BAMBU175
        settings_overlay_close(false);
#endif
        lv_tileview_set_tile(s_tv, s_status, LV_ANIM_OFF);
#if CONFIG_MUSE_BAMBU175
    } else if (!strcmp(page, "printer") && s_printer && muse_bambu175_enabled()) {
        settings_overlay_close(false);
        lv_tileview_set_tile(s_tv, s_printer, LV_ANIM_OFF);
#endif
    } else if (!strncmp(page, "settings", 8)) {
#if CONFIG_MUSE_BAMBU175
        settings_overlay_open();   /* over the current page; closing returns to it */
#else
        lv_tileview_set_tile(s_tv, s_settings, LV_ANIM_OFF);
#endif
        muse_settings_ui_go_home();
        if (page[8] == '/') {
            muse_settings_ui_open(page + 9);
        }
    } else {
#if CONFIG_MUSE_BAMBU175
        settings_overlay_close(false);
#endif
        lv_tileview_set_tile(s_tv, s_face, LV_ANIM_OFF);
    }
    s_shown_page = -1;
    s_next_settings_tick = 0;
}

bool muse_ui_has_hold_region(void)
{
    return s_home;
}

void muse_ui_show_face(void)
{
    if (!s_tv) {
        return;
    }
#if CONFIG_MUSE_BAMBU175
    settings_overlay_close(true);
#endif
    s_swipe_enabled = true;
    update_tileview_swipe();   /* still locked while the screen mic is held */
    lv_tileview_set_tile(s_tv, s_face, muse_board->epaper ? LV_ANIM_OFF : LV_ANIM_ON);
}

void muse_ui_set_swipe_enabled(bool enabled)
{
    if (!s_tv) {
        return;
    }
    s_swipe_enabled = enabled;
    update_tileview_swipe();
    s_shown_page = -1;
    s_next_settings_tick = 0;
}

#if CONFIG_MUSE_APP_VIEW
void muse_ui_app_brightness(int pct)
{
    atomic_store(&s_app_brightness, pct > 100 ? 100 : pct);
}
#endif

bool muse_ui_text_size_applies(void)
{
#if CONFIG_MUSE_SMALL_FULL_REPLY
    if (s_small && !s_long) {
        return true;
    }
#endif
    return !s_small;
}

void muse_ui_preview_brightness(int pct)
{
    s_preview_brightness = pct;
    apply_brightness(pct);
}

bool muse_ui_image_size(int *w, int *h)
{
    if (!heap_caps_get_total_size(MALLOC_CAP_SPIRAM)) {
        return false;
    }
    if (s_ready) {
        *w = s_w;
        *h = s_h;
        return true;
    }
    if (muse_board && muse_board->width > 0 && muse_board->height > 0) {
        *w = muse_board->width;
        *h = muse_board->height;
        return true;
    }
    return false;
}

bool muse_ui_image_round(void)
{
    return muse_board && muse_board->round;
}

int muse_ui_image_bits(void)
{
    return (muse_board && muse_board->epaper) ? 2 : 16;
}

/* Floyd-Steinberg to four grays, in place: each pixel becomes black, 85, 170
 * or white, so a panel that rounds every pixel to its nearest gray (the
 * Sticky's) shows shading instead of bands. err holds 2 * (w + 2) values. */
static void dither_gray4_565(uint16_t *px, int w, int h, int16_t *err)
{
    static const uint16_t grays[4] = { 0x0000, 0x52AA, 0xAD55, 0xFFFF };
    int16_t *cur = err, *next = err + w + 2;
    memset(err, 0, 2 * (size_t)(w + 2) * sizeof(*err));
    for (int y = 0; y < h; y++) {
        memset(next, 0, (size_t)(w + 2) * sizeof(*next));
        for (int x = 0; x < w; x++) {
            uint16_t p = px[(size_t)y * w + x];
            int r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
            int v = ((77 * (r * 255 / 31) + 150 * (g * 255 / 63) + 29 * (b * 255 / 31)) >> 8) + cur[x + 1];
            int level = (v * 3 + 127) / 255;
            level = level < 0 ? 0 : level > 3 ? 3 : level;
            int e = v - level * 85;
            cur[x + 2] += (int16_t)(e * 7 / 16);
            next[x] += (int16_t)(e * 3 / 16);
            next[x + 1] += (int16_t)(e * 5 / 16);
            next[x + 2] += (int16_t)(e / 16);
            px[(size_t)y * w + x] = grays[level];
        }
        int16_t *t = cur;
        cur = next;
        next = t;
    }
}

void muse_ui_image_done(void)
{
    if (!s_ready) {
        return;
    }
    muse_state_poke();
    if (muse_ui_image_bits() != 2) {
        return;   /* a colour panel shows each rectangle as it comes */
    }
    int16_t *err = malloc(2 * (size_t)(s_w + 2) * sizeof(int16_t));
    if (!err) {
        return;   /* shown undithered: banded, but whole */
    }
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    if (s_image_buf) {
        dither_gray4_565(s_image_buf, s_w, s_h, err);
        s_image_area = (lv_area_t){ 0, 0, s_w - 1, s_h - 1 };
        s_image_dirty = true;
    }
    xSemaphoreGive(s_image_mutex);
    free(err);
}

bool muse_ui_image_draw(int x, int y, int w, int h, const uint16_t *pixels)
{
    if (!s_ready || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > s_w || y + h > s_h) {
        return false;
    }
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    bool wake = false;
    if (!s_image_buf) {
        /* The first rectangle of an image: a black screen to draw onto. */
        s_image_buf = heap_caps_calloc((size_t)s_w * s_h, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        if (!s_image_buf) {
            xSemaphoreGive(s_image_mutex);
            return false;
        }
        wake = true;
#if CONFIG_MUSE_BAMBU175
        /* New attention image: chirp until confirmed -- unless a
         * push card is up (or about to show), whose chirps already
         * run to its expiry and must not drop back to 4. */
        if (!s_notify_active && !s_notify_pending_show) {
            alert_start();
        }
#endif
    }
#if CONFIG_MUSE_WATCHER_CAMERA
    else if (!watcher_camera_preview_active()) {
        wake = true;
    }
#else
    else {
        wake = true;
    }
#endif
    if (wake) {
#if CONFIG_MUSE_BAMBU175
        if (muse_state_asleep())  /* 1.29: attention image, no waking stretch */
            atomic_store(&s_push_wake_until_us, esp_timer_get_time() + 2000000LL);
#endif
        /* Now, not when it's shown: asleep, the display may be paused (muse_input.c). */
        muse_state_set_asleep(false);
        atomic_store(&s_image_hide_ms, 0);   /* a new image: an earlier one's timed hide isn't its own */
    }
    const uint8_t *src = (const uint8_t *)pixels;
    for (int row = 0; row < h; row++) {
        uint16_t *dst = s_image_buf + (size_t)(y + row) * s_w + x;
        for (int i = 0; i < w; i++, src += 2) {
            dst[i] = (uint16_t)(src[0] << 8 | src[1]);
        }
    }
    lv_area_t *a = &s_image_area;
    if (!s_image_dirty) {
        *a = (lv_area_t){ x, y, x + w - 1, y + h - 1 };
        s_image_dirty = true;
    } else {
        a->x1 = LV_MIN(a->x1, x);
        a->y1 = LV_MIN(a->y1, y);
        a->x2 = LV_MAX(a->x2, x + w - 1);
        a->y2 = LV_MAX(a->y2, y + h - 1);
    }
    xSemaphoreGive(s_image_mutex);
    return true;
}

void muse_ui_image_hide_after(int ms)
{
    unsigned at = (uint32_t)(esp_timer_get_time() / 1000) + (uint32_t)ms;
    atomic_store(&s_image_hide_ms, ms > 0 ? (at ? at : 1) : 0);
}

void muse_ui_image_hide(void)
{
    if (!s_ready) {
        return;
    }
    muse_board->display_lock(-1);
    image_hide_locked();
#if CONFIG_MUSE_WATCHER_CAMERA
    if (s_camera_hint) lv_obj_add_flag(s_camera_hint, LV_OBJ_FLAG_HIDDEN);
#endif
    muse_board->display_unlock();
}

#if CONFIG_MUSE_BOARD_WXM_WG1200 || CONFIG_MUSE_BAMBU175
static void clean_notify_text(char *dst, size_t cap, const char *src, const char *fallback)
{
    if (!dst || cap == 0) return;
    snprintf(dst, cap, "%s", (src && src[0]) ? src : (fallback ? fallback : ""));
    muse_text_strip_system(dst);   /* 1.20 red line: no system English on the push card */
#if CONFIG_MUSE_BAMBU175
    /* v39: drop codepoints the caption font cannot draw (controls,
     * private use, replacement char, symbols/emoji planes) instead of
     * tofu boxes trailing the push text; keep ASCII, CJK and CJK
     * punctuation. Invalid UTF-8 bytes are dropped too. */
    {
        char *w = dst;
        const unsigned char *r = (const unsigned char *)dst;
        while (*r) {
            unsigned cp; int len;
            if (*r < 0x80) { cp = *r; len = 1; }
            else if ((*r & 0xE0) == 0xC0 && (r[1] & 0xC0) == 0x80) { cp = ((*r & 0x1F) << 6) | (r[1] & 0x3F); len = 2; }
            else if ((*r & 0xF0) == 0xE0 && (r[1] & 0xC0) == 0x80 && (r[2] & 0xC0) == 0x80) { cp = ((*r & 0x0F) << 12) | ((r[1] & 0x3F) << 6) | (r[2] & 0x3F); len = 3; }
            else if ((*r & 0xF8) == 0xF0 && (r[1] & 0xC0) == 0x80 && (r[2] & 0xC0) == 0x80 && (r[3] & 0xC0) == 0x80) { cp = ((*r & 0x07) << 18) | ((r[1] & 0x3F) << 12) | ((r[2] & 0x3F) << 6) | (r[3] & 0x3F); len = 4; }
            else { r++; continue; }
            bool keep = (cp >= 0x20 && cp < 0x7F) || cp == '\n' ||
                        (cp >= 0x3000 && cp <= 0x30FF) ||   /* CJK punct + kana */
                        (cp >= 0x3400 && cp <= 0x9FFF) ||   /* CJK unified */
                        (cp >= 0xF900 && cp <= 0xFAFF) ||   /* CJK compat */
                        (cp >= 0xFF00 && cp <= 0xFF65);     /* fullwidth forms */
            if (keep) { memmove(w, r, len); w += len; }
            r += len;
        }
        *w = '\0';
        /* trim trailing whitespace left by dropped tail chars */
        size_t m = strlen(dst);
        while (m > 0 && (dst[m - 1] == ' ' || dst[m - 1] == '\t' || dst[m - 1] == '\n' || dst[m - 1] == '\r')) dst[--m] = '\0';
    }
    /* Chinese stays Chinese on the round screen; only drop a UTF-8
     * sequence the truncation split. */
    size_t n = strlen(dst);
    while (n > 0 && (dst[n - 1] & 0xC0) == 0x80) n--;
    if (n > 0 && (dst[n - 1] & 0xC0) == 0xC0) {
        int need = (dst[n - 1] & 0xE0) == 0xC0 ? 1 : (dst[n - 1] & 0xF0) == 0xE0 ? 2 : 3;
        if ((int)(strlen(dst) - n) < need) dst[n - 1] = '\0';
    }
#else
    muse_text_to_ascii(dst, cap);
#endif
    char *p = dst;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (p != dst) {
        memmove(dst, p, strlen(p) + 1);
    }
    if (!dst[0] && fallback && fallback[0]) {
        snprintf(dst, cap, "%s", fallback);
    }
}

bool muse_ui_notify_show(const char *title, const char *message, int duration_s)
{
    if (!s_ready || !s_image_mutex || !message || !message[0]) {
        return false;
    }
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    clean_notify_text(s_notify_title_buf, sizeof(s_notify_title_buf), title, "MUSE NOTIFICATION");
    clean_notify_text(s_notify_msg_buf, sizeof(s_notify_msg_buf), message, "");
    if (!s_notify_msg_buf[0]) {
        xSemaphoreGive(s_image_mutex);
        return false;
    }
    wb_card_add(s_notify_title_buf, s_notify_msg_buf, false);   /* WB stack: one card per push */
    int64_t now_us = esp_timer_get_time();
    s_notify_expire_us = muse_notify_expire_us(now_us, duration_s);
    s_notify_pending_show = true;
    s_notify_pending_hide = false;
    s_notify_replay = false;   /* a fresh push is not an unread replay */
#if CONFIG_MUSE_BAMBU175
    if (muse_state_asleep())  /* 1.29: push wake (night included), no stretch */
        atomic_store(&s_push_wake_until_us, esp_timer_get_time() + 2000000LL);
#endif
    muse_state_set_asleep(false);
    muse_state_poke();
#if CONFIG_MUSE_BAMBU175
    /* v35 proactive push: light the screen and chirp every 2.5 s for
     * as long as the card is up (ning: sound matches display), until
     * ning taps the card (on_notify_clicked) or it expires; quiet
     * while it is read aloud or a call is on (alert_task). 1.31: an
     * Always card (duration_s 0) never expires but chirps 60 s at
     * most, then stays up in silence until tapped. */
    alert_start_until(muse_notify_chirp_until_us(now_us, duration_s));
#endif
    xSemaphoreGive(s_image_mutex);
    return true;
}

void muse_ui_notify_hide(void)
{
    if (!s_ready || !s_image_mutex) {
        return;
    }
    xSemaphoreTake(s_image_mutex, portMAX_DELAY);
    s_notify_pending_hide = true;
    s_notify_pending_show = false;
    xSemaphoreGive(s_image_mutex);
}
#endif

#if CONFIG_MUSE_WATCHER_CAMERA
void muse_ui_camera_hint(bool visible)
{
    if (!s_ready || !s_camera_hint) return;
    muse_board->display_lock(-1);
    if (visible) lv_obj_remove_flag(s_camera_hint, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_camera_hint, LV_OBJ_FLAG_HIDDEN);
    muse_board->display_unlock();
}
#endif

void muse_ui_redraw_cost(int n, uint32_t *min_us, uint32_t *avg_us, uint32_t *max_us)
{
    /* Bench (ui.redraw=N), on the LVGL task (muse_ui_run_in_lvgl: a render on the console task's stack
     * overflows it): N full redraws of the screen on show, every layer invalidated, rendered and sent to
     * the panel now (lv_refr_now; its last piece may still be on the bus), timed: what a full redraw costs, the
     * baseline for the ring's share. One unmeasured warm-up first. */
    uint64_t sum = 0;
    uint32_t lo = UINT32_MAX, hi = 0;
    if (n < 1) n = 1;
    for (int i = -1; i < n; i++) {
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
        lv_obj_invalidate(lv_layer_sys());
        int64_t t0 = esp_timer_get_time();
        lv_refr_now(NULL);
        uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
        if (i >= 0) {
            sum += us;
            lo = us < lo ? us : lo;
            hi = us > hi ? us : hi;
        }
    }
    *min_us = lo;
    *max_us = hi;
    *avg_us = (uint32_t)(sum / (uint64_t)n);
}
