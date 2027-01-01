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

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "muse_state.h"

/*
 * Procedural pixel-art renderer for the Muse character.
 *
 * Muse is drawn on a coarse MUSE_PX_W x MUSE_PX_H grid with a small palette,
 * ordered dithering and hard outlines, then blown up to the screen with
 * nearest-neighbour blocks so the pixels stay chunky.
 */

#define MUSE_PX_W 64
#define MUSE_PX_H 64

typedef struct {
    muse_mode_t mode;
    float t;         /* seconds since boot */
    float mode_t;    /* seconds in current mode */
    float level;     /* 0..1 live audio level */
    float happy;     /* 0..1 pet reaction */
    float working;   /* 0 or 1 in THINKING: a call's Muse is busy on work it was asked
                      * for, nothing playing. A renderer that ignores it shows THINKING. */
    float dizzy;     /* 0 = not dizzy; else progress (0..1) through the 4 s
                      * shake-to-dizzy timeline (1.29, Waveshare 1.75): startled
                      * lean-back, spiral eyes with an accelerating sway, sitting
                      * down dazed (sunk, wider, feet splayed, hands planted),
                      * a head shake, then a pop back up to standing. The
                      * renderer derives its own attack/release envelope from
                      * the progress. A renderer that ignores it shows the
                      * normal pose. */
    float sleepy;    /* 0 = not sleepy; else progress (0..1) through the 4 s
                      * pre-sleep timeline (1.29): a yawn, drooping lids, two
                      * sleepy nods and rising Zzz, eyes shut by the end as the
                      * panel goes dark. Any interaction cancels it (the UI
                      * stops feeding it), so it never needs a release tail. */
    float waking;    /* 0 = not waking; else progress (0..1) through the 1.5 s
                      * wake-up timeline (1.29): squinting yawn, both arms up
                      * in a stretch, then a blink awake. Fed only on a
                      * user-initiated wake, never on a push wake. */
    float tickle;    /* 0..1 laugh envelope (1.30): a rub or four taps on the
                      * face set Muse laughing -- squeezed-shut happy eyes, a
                      * wide open laughing mouth, a shaking body, paws
                      * clutching its belly, tears flying. The UI holds the
                      * envelope up while the hand keeps it going and lets
                      * it fall when the hand stops; the loop's phase is
                      * the renderer's own clock. */
    float pant;      /* 0..1 recovery envelope after a tickle laugh (1.30):
                      * heaving breaths, a small pulsing o mouth, drooped
                      * paws, settling back to idle. Never with tickle. */
} muse_pose_t;

/* Accent colour of a mode (for the surrounding UI), as 0xRRGGBB. */
uint32_t muse_pixel_accent(muse_mode_t mode);

/* Optional: the accent of the working pose (pose->working), as 0xRRGGBB, so
 * the UI around the avatar matches it. 0, or a renderer without it (the UI
 * links a weak default), keeps THINKING's accent. */
uint32_t muse_pixel_working_accent(void);

/* Render one frame into Muse's own MUSE_PX_W x MUSE_PX_H grid. */
void muse_pixel_render(const muse_pose_t *pose);

/*
 * Optional fast path, implemented by the default avatar. After render(), returns
 * the current cell's palette-resolved, undimmed RGB565 (0 outside the grid),
 * independent of set_size(). Like scale(), call on the rendering task only.
 * Custom renderers need not implement it: optional callers define
 * MUSE_PIXEL_OPTIONAL_CELLS before including this header, declare the function
 * weak locally, check its pointer, and fall back to scale() if NULL.
 */
#ifndef MUSE_PIXEL_OPTIONAL_CELLS
uint16_t muse_pixel_cell_rgb565(int x, int y);
#endif

/* Size (square, in screen pixels) muse_pixel_scale() blows the grid up to. */
void muse_pixel_set_size(int px);

/*
 * Write screen pixels [x0, x1] x [y0, y1] of the blown-up frame as RGB565,
 * stride_px apart. Cheap enough to call per display strip, so the full-size
 * image never has to exist in RAM.
 */
void muse_pixel_scale(uint16_t *dst, int stride_px, int x0, int x1, int y0, int y1);

/* Optional theme hook. The bundled renderer recolors only its backdrop. */
void muse_pixel_set_background(uint32_t rgb);
