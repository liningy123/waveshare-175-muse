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

/*
 * Push-card display time (1.31, ning): Settings > Display >
 * Notification time cycles 30 s -> 1 min -> 2 min -> 5 min ->
 * Always. Always is stored as 0, the same value
 * muse_ui_notify_show already meant by "stay until tapped"
 * (and sleep_s 0 = never), so old NVS values 30/60/120 keep
 * their meaning untouched. The default for a gadget with no
 * stored choice is 60 s (was 30); a stored choice is kept.
 *
 * An Always card never expires on its own -- a tap dismisses
 * it -- but it does not chirp forever: the chirps stop after
 * MUSE_NOTIFY_CHIRP_CAP_S while the card stays up. Finite
 * cards chirp for their whole span, as before.
 *
 * Pure logic, like muse_tickle.h, so the host tests exercise
 * the production rules without ESP-IDF or NVS.
 */

#define MUSE_NOTIFY_DEFAULT_S 60
#define MUSE_NOTIFY_FOREVER_S 0
#define MUSE_NOTIFY_CHIRP_CAP_S 60   /* Always: chirp at most this long */

static inline bool muse_notify_valid(int secs)
{
    return secs == 30 || secs == 60 || secs == 120 || secs == 300 ||
           secs == MUSE_NOTIFY_FOREVER_S;
}

/* A stored or requested value, made safe: anything that is not
 * one of the five choices falls back to the default. */
static inline int muse_notify_normalize(int secs)
{
    return muse_notify_valid(secs) ? secs : MUSE_NOTIFY_DEFAULT_S;
}

/* The settings row's tap cycle; an unknown current value lands
 * on the default instead of guessing a neighbour. */
static inline int muse_notify_next(int cur)
{
    switch (cur) {
    case 30: return 60;
    case 60: return 120;
    case 120: return 300;
    case 300: return MUSE_NOTIFY_FOREVER_S;
    case MUSE_NOTIFY_FOREVER_S: return 30;
    default: return MUSE_NOTIFY_DEFAULT_S;
    }
}

/* When the card auto-dismisses (esp_timer us), 0 = never. Any
 * non-positive duration is Always, as muse_ui_notify_show has
 * always treated it. */
static inline int64_t muse_notify_expire_us(int64_t now_us, int duration_s)
{
    return duration_s > 0 ? now_us + (int64_t)duration_s * 1000000LL : 0;
}

/* When the chirps stop (esp_timer us): with the card for a
 * finite span, capped for Always so the card can stay up in
 * silence until it is tapped. */
static inline int64_t muse_notify_chirp_until_us(int64_t now_us, int duration_s)
{
    int span_s = duration_s > 0 ? duration_s : MUSE_NOTIFY_CHIRP_CAP_S;
    return now_us + (int64_t)span_s * 1000000LL;
}

static inline bool muse_notify_expired(bool active, int64_t expire_us, int64_t now_us)
{
    return active && expire_us > 0 && now_us >= expire_us;
}
