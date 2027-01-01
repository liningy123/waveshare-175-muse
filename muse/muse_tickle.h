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
#include <stdlib.h>

/*
 * Tickle recognizer (1.30, Waveshare 1.75): rub the face back and forth
 * (4 direction reversals within 1 s, travel limited) or tap it 4 times
 * in a row, and Muse bursts out laughing; while the hand keeps it up
 * the laugh loops, and when it stops Muse pants and recovers (the UI
 * owns that timeline, this only recognizes).
 *
 * Coordinate/time-only, like muse_volume_swipe.h, so the host tests
 * exercise the production logic. The caller decides eligibility and
 * the face region (a touch that starts on the top settings zone, the
 * speaker or the key icons never reaches here) and arbitrates with
 * the other face gestures: a rub's legs are long enough to claim the
 * page drag (10 px) or the volume swipe (~19 px) on the way, so on
 * MUSE_TICKLE_TRIGGER the caller cancels those claims and restores
 * what they moved (page back to the face, volume back to its origin).
 * The travel limits are what keep an ordinary page swipe, a volume
 * drag or a settings pull from ever counting: a leg or an excursion
 * past them kills the touch for tickle purposes.
 *
 * Events: MUSE_TICKLE_REVERSAL / MUSE_TICKLE_TAP are activity (the UI
 * extends a running laugh on them), MUSE_TICKLE_TRIGGER starts one.
 * A stationary hold (push-to-talk) is neither: no reversal, and a tap
 * must lift within MUSE_TICKLE_TAP_MAX_MS with little travel.
 */

#define MUSE_TICKLE_MIN_LEG_PX 22      /* a leg shorter than this is jitter */
#define MUSE_TICKLE_MAX_LEG_PX 160     /* one leg: a longer run is a swipe */
#define MUSE_TICKLE_MAX_EXCURSION_PX 120 /* from the touch-down point, either axis */
#define MUSE_TICKLE_REVERSALS 4
#define MUSE_TICKLE_WINDOW_MS 1000     /* 4 reversals inside this span */
#define MUSE_TICKLE_TAPS 4
#define MUSE_TICKLE_TAP_MAX_MS 300
#define MUSE_TICKLE_TAP_MAX_PX 24
#define MUSE_TICKLE_TAP_GAP_MS 500     /* lift to next touch-down */

typedef enum {
    MUSE_TICKLE_NONE = 0,
    MUSE_TICKLE_REVERSAL,   /* one rub reversal (activity) */
    MUSE_TICKLE_TAP,        /* one counted tap (activity) */
    MUSE_TICKLE_TRIGGER,    /* 4 reversals in 1 s, or the 4th tap */
} muse_tickle_event_t;

typedef struct {
    /* The touch in progress. */
    bool down;
    bool eligible;          /* started on the face region, UI willing */
    bool dead;              /* travel past a limit: never this touch */
    int start_x, start_y;
    int anchor_x, anchor_y; /* the current leg's extreme point */
    int leg_x, leg_y;       /* the previous extreme: this leg runs from it */
    int dir;                /* leg direction: 0 none, +-1 x, +-2 y */
    int max_move;           /* farthest from start, for the tap test */
    uint32_t down_ms;
    uint32_t rev_ms[MUSE_TICKLE_REVERSALS]; /* last reversal times, oldest first */
    int rev_count;          /* reversals this touch (ring above holds the last 4) */
    /* The tap sequence, across touches. */
    int taps;
    uint32_t last_tap_up_ms;
} muse_tickle_t;

static inline void muse_tickle_down(muse_tickle_t *s, int x, int y,
                                    uint32_t now_ms, bool eligible)
{
    s->down = true;
    s->eligible = eligible;
    s->dead = !eligible;
    s->start_x = s->anchor_x = s->leg_x = x;
    s->start_y = s->anchor_y = s->leg_y = y;
    s->dir = 0;
    s->max_move = 0;
    s->down_ms = now_ms;
    s->rev_count = 0;
    if (!eligible || (s->taps && now_ms - s->last_tap_up_ms > MUSE_TICKLE_TAP_GAP_MS)) {
        s->taps = 0;   /* an ineligible touch, or too slow: sequence over */
    }
}

static inline muse_tickle_event_t muse_tickle_move(muse_tickle_t *s, int x, int y,
                                                   uint32_t now_ms)
{
    if (!s->down || s->dead) {
        return MUSE_TICKLE_NONE;
    }
    int dx = x - s->start_x, dy = y - s->start_y;
    int move = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    if (move > s->max_move) {
        s->max_move = move;
    }
    if (abs(dx) > MUSE_TICKLE_MAX_EXCURSION_PX ||
        abs(dy) > MUSE_TICKLE_MAX_EXCURSION_PX) {
        s->dead = true;   /* a page/volume/settings run, not a rub */
        return MUSE_TICKLE_NONE;
    }
    int ax = x - s->anchor_x, ay = y - s->anchor_y;
    if (!s->dir) {
        /* The first leg picks the axis: dominant, and clearly so. */
        if (abs(ax) >= MUSE_TICKLE_MIN_LEG_PX && abs(ax) * 2 >= abs(ay) * 3) {
            s->dir = ax > 0 ? 1 : -1;
        } else if (abs(ay) >= MUSE_TICKLE_MIN_LEG_PX && abs(ay) * 2 >= abs(ax) * 3) {
            s->dir = ay > 0 ? 2 : -2;
        } else {
            return MUSE_TICKLE_NONE;
        }
        s->anchor_x = x;
        s->anchor_y = y;
        return MUSE_TICKLE_NONE;
    }
    /* Along the leg's axis: track the extreme, watch for the turn. */
    int along = (s->dir == 1 || s->dir == -1) ? ax * (s->dir > 0 ? 1 : -1)
                                               : ay * (s->dir > 0 ? 1 : -1);
    if (along > 0) {
        int leg = (s->dir == 1 || s->dir == -1) ? abs(x - s->leg_x) : abs(y - s->leg_y);
        if (leg > MUSE_TICKLE_MAX_LEG_PX) {
            s->dead = true;   /* one long run is a swipe, however it ends */
            return MUSE_TICKLE_NONE;
        }
        s->anchor_x = x;   /* still going: the extreme moves with it */
        s->anchor_y = y;
        return MUSE_TICKLE_NONE;
    }
    if (-along < MUSE_TICKLE_MIN_LEG_PX) {
        return MUSE_TICKLE_NONE;   /* not turned yet (or jitter at the extreme) */
    }
    /* A reversal: the leg back has travelled a full minimum leg. */
    s->dir = -s->dir;
    s->leg_x = s->anchor_x;
    s->leg_y = s->anchor_y;
    s->anchor_x = x;
    s->anchor_y = y;
    s->rev_count++;
    for (int i = 0; i < MUSE_TICKLE_REVERSALS - 1; i++) {
        s->rev_ms[i] = s->rev_ms[i + 1];
    }
    s->rev_ms[MUSE_TICKLE_REVERSALS - 1] = now_ms;
    if (s->rev_count >= MUSE_TICKLE_REVERSALS &&
        now_ms - s->rev_ms[0] <= MUSE_TICKLE_WINDOW_MS) {
        return MUSE_TICKLE_TRIGGER;
    }
    return MUSE_TICKLE_REVERSAL;
}

static inline muse_tickle_event_t muse_tickle_up(muse_tickle_t *s, int x, int y,
                                                 uint32_t now_ms)
{
    if (!s->down) {
        return MUSE_TICKLE_NONE;
    }
    s->down = false;
    int dx = abs(x - s->start_x), dy = abs(y - s->start_y);
    int move = dx > dy ? dx : dy;
    if (move > s->max_move) {
        s->max_move = move;
    }
    bool tap = s->eligible && !s->dead && s->rev_count == 0 &&
               now_ms - s->down_ms <= MUSE_TICKLE_TAP_MAX_MS &&
               s->max_move <= MUSE_TICKLE_TAP_MAX_PX;
    if (!tap) {
        s->taps = 0;   /* a drag, a hold or a rub ends the tap sequence */
        return MUSE_TICKLE_NONE;
    }
    s->taps++;
    s->last_tap_up_ms = now_ms;
    if (s->taps >= MUSE_TICKLE_TAPS) {
        s->taps = 0;
        return MUSE_TICKLE_TRIGGER;
    }
    return MUSE_TICKLE_TAP;
}
