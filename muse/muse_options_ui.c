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
#include "muse_options_ui.h"
#include "muse_options.h"
#include "muse_state.h"
#include "muse_lang.h"
#include "sdkconfig.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

static lv_obj_t *s_overlay, *s_panel, *s_open;
static lv_obj_t *s_open_label;
/* WB unread notifications: chip shows 未读通知 / 未读信息 N 条 */
static int s_unread_n;
static void (*s_unread_open)(void);
static void (*s_unread_clear)(void);
static int32_t s_open_press_x;
static bool s_open_swiped;
static char s_open_text[40];
static int s_open_y = -1;
static const lv_font_t *s_font;
static muse_options_t *s_view;
static uint32_t s_seen_generation, s_seen_revision;
static bool s_expanded;
static lv_point_t s_press_point;
static bool s_dragged;
static volatile bool s_shown;   /* read by the boards' touch-hold detectors */

bool muse_options_ui_open(void)
{
    return s_shown;
}

void muse_options_ui_set_unread(int n, void (*open)(void), void (*clear)(void))
{
    s_unread_n = n < 0 ? 0 : n;
    s_unread_open = open;
    s_unread_clear = clear;
}

bool muse_options_ui_pill_visible(void)
{
    return s_open && !lv_obj_has_flag(s_open, LV_OBJ_FLAG_HIDDEN);
}

/* 1.0.21: move the pill vertically (top offset from the screen top centre).
 * Only a re-align: the horizontal drag uses translate_x, untouched. */
void muse_options_ui_pill_set_y(int y)
{
    if (!s_open || s_open_y == y) return;
    s_open_y = y;
    lv_obj_align(s_open, LV_ALIGN_TOP_MID, 0, y);
}

static void open_options(lv_event_t *e)
{
    (void)e;
    if (s_open_swiped) {
        s_open_swiped = false;
        return;
    }
#if CONFIG_MUSE_BAMBU175
    /* WBPUSH v2: the system choice is a card in the push-card stack; the
     * pill always opens that stack (muse_ui picks the first unread card,
     * with a pending choice at position 0). The old box panel is retired. */
    if (s_unread_open) s_unread_open();
#else
    bool pending_opt = s_view && muse_options_snapshot(s_view) && s_view->status == MUSE_OPTIONS_READY;
    if (s_unread_n > 0 && !pending_opt) {
        if (s_unread_open) s_unread_open();   /* reopen the unread notification card */
        return;
    }
    s_expanded = true;
    muse_state_poke();
#endif
}

/* wb10 (ning): the unread chip itself follows the finger; release past
 * 70 px slides the whole chip (red dot + text) out and clears the unread
 * stack (all read); release short of that springs back. No card appears.
 * Bounded 16 ms timer, no LVGL anim chain from the touch callback. */
static int32_t s_open_press_y;
static int s_open_dx;
static lv_timer_t *s_open_anim_timer;
static int s_open_anim_from, s_open_anim_to, s_open_anim_step;
static bool s_open_anim_clear;
static int s_open_anim_n;

static void open_chip_translate(int dx)
{
    if (s_open) lv_obj_set_style_translate_x(s_open, dx, 0);
}
static void open_anim_cancel(void)
{
    if (s_open_anim_timer) { lv_timer_delete(s_open_anim_timer); s_open_anim_timer = NULL; }
    s_open_dx = 0;
    open_chip_translate(0);
}
static void open_anim_tick(lv_timer_t *tm)
{
    (void)tm;
    if (s_open_anim_clear && s_unread_n != s_open_anim_n) { open_anim_cancel(); return; }
    s_open_anim_step++;
    int n = 12;   /* 12*16=192 ms */
    int32_t k = s_open_anim_step;
    int32_t eased = (int32_t)((int64_t)(n * n * n - (n - k) * (n - k) * (n - k)) * 1000 / (n * n * n));
    open_chip_translate(s_open_anim_from + (int)((int64_t)(s_open_anim_to - s_open_anim_from) * eased / 1000));
    if (s_open_anim_step < n) return;
    bool clear = s_open_anim_clear;
    open_anim_cancel();
    if (clear && s_unread_clear) s_unread_clear();   /* slid away = all read */
}
static void open_anim_start(int from, int to, bool clear)
{
    if (s_open_anim_timer) { lv_timer_delete(s_open_anim_timer); s_open_anim_timer = NULL; }
    s_open_anim_from = from; s_open_anim_to = to; s_open_anim_step = 0;
    s_open_anim_clear = clear; s_open_anim_n = s_unread_n;
    s_open_anim_timer = lv_timer_create(open_anim_tick, 16, NULL);
}
static void open_pressed(lv_event_t *e)
{
    lv_indev_t *in = lv_event_get_indev(e);
    s_open_swiped = false;
    s_open_dx = 0;
    open_anim_cancel();
    if (in) {
        lv_point_t p;
        lv_indev_get_point(in, &p);
        s_open_press_x = p.x;
        s_open_press_y = p.y;
    }
}

static void open_pressing(lv_event_t *e)
{
    if (s_unread_n <= 0) return;
    lv_indev_t *in = lv_event_get_indev(e);
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int dx = p.x - s_open_press_x, dy = p.y - s_open_press_y;
    if ((dx < 0 ? -dx : dx) <= (dy < 0 ? -dy : dy)) return;
    if (dx > 466) dx = 466;
    if (dx < -466) dx = -466;
    s_open_dx = dx;
    if (dx > 10 || dx < -10) s_open_swiped = true;
    open_chip_translate(dx);
}

static void open_released(lv_event_t *e)
{
    (void)e;
    if (s_unread_n <= 0 || !s_open_swiped) { open_chip_translate(0); s_open_dx = 0; return; }
    int dx = s_open_dx;
    if (dx <= -70) open_anim_start(dx, -466, true);
    else if (dx >= 70) open_anim_start(dx, 466, true);
    else open_anim_start(dx, 0, false);
}

static void outside_clicked(lv_event_t *e)
{
    if (lv_event_get_target(e) != s_overlay) return;
    s_expanded = false;
    muse_state_poke();
}

static void select_option(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_CLICKED) return;
    lv_indev_t *input = lv_event_get_indev(e);
    if (code == LV_EVENT_PRESSED) {
        s_dragged = false;
        if (input) lv_indev_get_point(input, &s_press_point);
        return;
    }
    if (code == LV_EVENT_PRESSING && input) {
        lv_point_t point;
        lv_indev_get_point(input, &point);
        int dx = point.x - s_press_point.x, dy = point.y - s_press_point.y;
        if (dx * dx + dy * dy > 100) s_dragged = true;
        return;
    }
    /* A list that fits has no scroll object to consume a drag. Still require
     * a stationary tap, rather than selecting its row on release. */
    if (code != LV_EVENT_CLICKED || s_dragged) return;
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    if (muse_options_request(s_view->generation, index)) s_expanded = false;
    muse_state_poke();
    muse_state_nudge();
}

static lv_obj_t *label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_width(obj, lv_pct(100));
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(obj, s_font, 0);
    muse_theme_set_style_text_color(obj, lv_color_hex(0xf0edf8), 0);
    return obj;
}

void muse_options_ui_start(int width, int height, bool round, const lv_font_t *font, int open_y)
{
    s_view = lv_malloc_zeroed(sizeof(*s_view));
    if (!s_view) return;
    s_font = font;
    s_open = lv_button_create(lv_layer_top());
    /* WB (ning): the collapsed chip reads "通知" and sits below the date as an
     * opaque pill, so it no longer overlaps the clock / state word. */
    lv_obj_set_size(s_open, LV_SIZE_CONTENT, 32);
    lv_obj_set_style_pad_hor(s_open, 14, 0);
    lv_obj_set_style_radius(s_open, 16, 0);
    lv_obj_set_style_bg_color(s_open, lv_color_hex(0x241f38), 0);
    lv_obj_set_style_bg_opa(s_open, LV_OPA_COVER, 0);
    /* WBPUSH: 2 px accent outline so the unread pill reads as a tappable
     * message chip instead of a faint label. */
    lv_obj_set_style_border_color(s_open, lv_color_hex(0xa77dff), 0);
    lv_obj_set_style_border_opa(s_open, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_open, 2, 0);
    /* v62: open_y comes from the face layout, one line below the state
     * word. The old hardcoded 54 (22 small) was the state word's own slot
     * (58 on the 466 face, 22 small), so a collapsed picker drew "Options"
     * centred over "Needs approval" -- the two are up together exactly
     * while an approval waits and the picker is collapsed. */
    lv_obj_align(s_open, LV_ALIGN_TOP_MID, 0, open_y);
    s_open_y = open_y;
    lv_obj_add_event_cb(s_open, open_options, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_open, open_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_open, open_pressing, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_open, open_released, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_open, open_released, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_set_style_shadow_width(s_open, 0, 0);
    /* A percent-width child in a content-width button creates a sizing cycle
     * and collapses the control to a small blank square on the device. */
    lv_obj_t *open_label = label(s_open, muse_lang_menu("Options"));
    s_open_label = open_label;
    lv_obj_set_width(open_label, LV_SIZE_CONTENT);
    /* WB (ning): red unread dot before the word 通知. */
    lv_obj_set_flex_flow(s_open, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_open, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_open, 6, 0);
    lv_obj_t *open_dot = lv_obj_create(s_open);
    lv_obj_remove_style_all(open_dot);
    lv_obj_set_size(open_dot, 7, 7);
    lv_obj_set_style_radius(open_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(open_dot, lv_color_hex(0xff4d5a), 0);
    lv_obj_set_style_bg_opa(open_dot, LV_OPA_COVER, 0);
    lv_obj_remove_flag(open_dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(open_dot, 0);
    lv_obj_add_flag(s_open, LV_OBJ_FLAG_HIDDEN);

    /* A separate top-layer object owns touches; its gestures never bubble to
     * the face's volume, avatar, microphone or tile handlers. Sleep is above it. */
    s_overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_overlay);
    lv_obj_set_size(s_overlay, lv_pct(100), lv_pct(100));
    muse_theme_set_style_bg_color(s_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_70, 0);
    lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_overlay, outside_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_remove_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    s_panel = lv_obj_create(s_overlay);
    int panel_w = width * 78 / 100, panel_h = height * 72 / 100;
    if (round) {
        /* Every corner, including the scrollbar, must fit within the circle.
         * Rounded card corners alone do not make a wide rectangle fit. Leave
         * ten pixels for the bezel, antialiasing and integer centering. */
        int diameter = (width < height ? width : height) - 20;
        float diagonal = hypotf((float)panel_w, (float)panel_h);
        if (diagonal > diameter) {
            panel_w = (int)(panel_w * diameter / diagonal);
            panel_h = (int)(panel_h * diameter / diagonal);
        }
    }
    lv_obj_set_size(s_panel, panel_w, panel_h);
    lv_obj_center(s_panel);
    muse_theme_set_style_bg_color(s_panel, lv_color_hex(0x1a1530), 0);
    lv_obj_set_style_border_width(s_panel, 1, 0);
    muse_theme_set_style_border_color(s_panel, lv_color_hex(0x8c6ed4), 0);
    lv_obj_set_style_radius(s_panel, 18, 0);
    lv_obj_set_style_shadow_width(s_panel, 0, 0);
    lv_obj_set_style_outline_width(s_panel, 0, 0);
    lv_obj_set_style_clip_corner(s_panel, true, 0);
    lv_obj_set_style_pad_all(s_panel, 12, 0);
    lv_obj_set_flex_flow(s_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_panel, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_panel, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLL_CHAIN_VER | LV_OBJ_FLAG_GESTURE_BUBBLE);
}

void muse_options_ui_tick(bool available)
{
    if (!s_overlay) return;
#if CONFIG_MUSE_BAMBU175
    /* WBPUSH v2: the choice card lives in the push-card stack. muse_ui
     * supplies the total unread count (unread pushes + a visible pending
     * choice) through muse_options_ui_set_unread(); this function only
     * drives the unread pill. The old panel is never shown. */
    s_expanded = false;
    s_shown = false;
    lv_obj_set_flag(s_overlay, LV_OBJ_FLAG_HIDDEN, true);
    int total = s_unread_n;
    if (total > 0 && s_open_label) {
        char t[40];
        if (total > 1) {
            snprintf(t, sizeof(t), "\xe6\x9c\xaa\xe8\xaf\xbb\xe4\xbf\xa1\xe6\x81\xaf %d \xe6\x9d\xa1", total);
        } else {
            strlcpy(t, "\xe6\x9c\xaa\xe8\xaf\xbb\xe9\x80\x9a\xe7\x9f\xa5", sizeof(t));
        }
        if (strcmp(t, s_open_text)) {
            strlcpy(s_open_text, t, sizeof(s_open_text));
            lv_label_set_text(s_open_label, s_open_text);
        }
    }
    lv_obj_set_flag(s_open, LV_OBJ_FLAG_HIDDEN, total == 0 || !available);
    return;
#else
    bool have = muse_options_snapshot(s_view);
    if (have && s_view->generation != s_seen_generation) {
        s_seen_generation = s_view->generation;
        s_expanded = s_view->status == MUSE_OPTIONS_READY;
    }
    if (!have) s_expanded = false;
    if (s_view->revision != s_seen_revision) {
        s_seen_revision = s_view->revision;
        lv_obj_clean(s_panel);
        if (have) {
            lv_obj_t *question = label(s_panel, s_view->question[0] ? s_view->question
                                                                    : muse_lang_message("Choose an option"));
            lv_obj_set_style_text_line_space(question, 4, 0);
            for (int i = 0; i < s_view->count; ++i) {
                lv_obj_t *button = lv_button_create(s_panel);
                lv_obj_set_width(button, lv_pct(100));
                lv_obj_set_height(button, LV_SIZE_CONTENT);
                lv_obj_set_style_min_height(button, 44, 0);
                muse_theme_set_style_bg_color(button, lv_color_hex(i == s_view->selected ? 0x67508e : 0x302642), 0);
                label(button, s_view->labels[i]);
                lv_obj_add_event_cb(button, select_option, LV_EVENT_ALL, (void *)(intptr_t)i);
                if (s_view->status != MUSE_OPTIONS_READY) lv_obj_add_state(button, LV_STATE_DISABLED);
            }
            /* The detail is firmware-generated English; the screen
             * reads it in its own language (muse_lang.c ZH table). */
            const char *status = muse_lang_message(s_view->detail);
            if (!status[0]) {
                status = muse_lang_message(
                    s_view->status == MUSE_OPTIONS_SELECTED ? "Answer selected"
                    : s_view->status == MUSE_OPTIONS_QUEUED || s_view->status == MUSE_OPTIONS_SENDING ? "Sending answer..."
                    : s_view->status == MUSE_OPTIONS_READY ? "" : "Continue in the Muse app");
            }
            if (status[0]) label(s_panel, status);
            lv_obj_scroll_to_y(s_panel, 0, LV_ANIM_OFF);
        }
    }
    bool unanswered = have && s_view->status == MUSE_OPTIONS_READY;
    if (!unanswered) s_expanded = false;
    /* WB: chip = red dot + 未读通知 (1) / 未读信息 N 条 (>1); unread pushes + pending options */
    int total = (unanswered && available ? 1 : 0) + s_unread_n;
    if (total > 0 && s_open_label) {
        char t[40];
        if (total > 1) {
            snprintf(t, sizeof(t), "\xe6\x9c\xaa\xe8\xaf\xbb\xe4\xbf\xa1\xe6\x81\xaf %d \xe6\x9d\xa1", total);
        } else {
            strlcpy(t, "\xe6\x9c\xaa\xe8\xaf\xbb\xe9\x80\x9a\xe7\x9f\xa5", sizeof(t));
        }
        if (strcmp(t, s_open_text)) {
            strlcpy(s_open_text, t, sizeof(s_open_text));
            lv_label_set_text(s_open_label, s_open_text);
        }
    }
    lv_obj_set_flag(s_open, LV_OBJ_FLAG_HIDDEN, total == 0 || !available || (s_expanded && unanswered));
    s_shown = have && available && s_expanded;
    lv_obj_set_flag(s_overlay, LV_OBJ_FLAG_HIDDEN, !s_shown);
#endif
}
