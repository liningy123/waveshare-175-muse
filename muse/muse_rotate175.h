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
 * v41: 360-degree continuous screen rotation + shake-to-dizzy (Waveshare
 * 1.75, QMI8658). The whole LVGL scene stays unrotated; the panel send
 * path (boards/muse_lcd_bands.c) rotate-samples each full frame by the
 * angle published here, and muse_touch.c inverse-rotates touch points by
 * the same angle, so the character/captions/cards all turn as one rigid
 * picture and gestures keep visual directions.
 *
 * v42 (ning's v41 test): the power and Boot/talk icons no longer run
 * round with the picture -- muse_ui counter-orbits them by -phi so they
 * stay beside their physical keys at every angle, glyphs still turning
 * with the character; the speaker, Wi-Fi/battery row, Ready word and
 * page dots keep turning with the character and yield inwards as they
 * sweep past the fixed key icons. Shake-to-dizzy now renders in the
 * avatar itself (spiral eyes replacing the bead eyes, swaying body,
 * flailing arms, staggering feet, wavy mouth, orbiting stars) instead
 * of an overlay icon.
 *
 * Modes (Settings): 360 continuous (gravity+gyro fusion), fixed 90,
 * fixed 180. The switch turns the whole gyro feature (rotation + dizzy)
 * off and the picture springs back to 0. Sampling runs on an LVGL timer
 * only while the screen is awake; asleep it stops and the IMU powers
 * down, and on wake the angle re-seeds from gravity without spinning.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MUSE_ROTATE175_360 = 0,   /* follow gravity continuously */
    MUSE_ROTATE175_90 = 1,    /* fixed +90 degrees (picture clockwise) */
    MUSE_ROTATE175_180 = 2,   /* fixed 180 degrees */
} muse_rotate175_mode_t;

/* After the display and overlays exist (muse_ui_init, LVGL lock held):
 * loads NVS, creates the sampling timer. No-op without the board hooks. */
void muse_rotate175_init(void);

bool muse_rotate175_enabled(void);
void muse_rotate175_set_enabled(bool on);
muse_rotate175_mode_t muse_rotate175_mode(void);
void muse_rotate175_set_mode(muse_rotate175_mode_t mode);

/* The picture rotation to apply, millidegrees, clockwise positive as
 * seen looking at the screen, normalised to (-180000, 180000]. Read by
 * the send task and the touch read; updated by the sampling timer. */
int32_t muse_rotate175_phi_mdeg(void);

/* True while a non-zero rotation is on show: the send path must rotate
 * full frames and turn partial flushes into full redraws. */
bool muse_rotate175_active(void);

/* Shake-to-dizzy is showing (the 4 s timeline after a shake). */
bool muse_rotate175_dizzy(void);

/* 1.29: progress (0..1) through the 4 s dizzy timeline -- startled
 * lean-back, accelerating spiral sway, sitting dazed, head shake,
 * pop back up -- or 0 when not dizzy. muse_ui feeds this to the
 * avatar pose as pose.dizzy; the renderer derives the envelope and
 * every phase from it, so a throttled frame rate still lands on the
 * right phase. A re-shake mid-timeline does not restart it. */
float muse_rotate175_dizzy_progress(void);

/* v58: finger down/up (muse_touch read). While down, phi freezes so
 * the picture does not turn under the finger and the touch transform
 * stays one rigid mapping for the whole gesture; the send path also
 * drops to nearest-neighbour while touching (smoothness first). */
void muse_rotate175_set_touch(bool down);
bool muse_rotate175_touch_down(void);
