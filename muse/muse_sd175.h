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

#include "sdkconfig.h"

/*
 * SD-card music and photo frame for the Waveshare ESP32-S3-Touch-AMOLED-1.75
 * (base model, TF slot on SDMMC 1-bit: CMD GPIO1, CLK GPIO2, D0 GPIO3, no
 * card-detect pin). Local addition, not part of the upstream SDK.
 *
 * Card layout (FAT32): MP3 files in the music folder, JPEGs in photos. Music plays through
 * the shared 16 kHz mono speaker path (decoded with minimp3, downmixed and
 * resampled) and pauses while a voice turn or call owns the speaker. The
 * photo frame takes over after 45 s idle, dimmed, and stops at night
 * (23:00-07:00 local) so the panel can sleep.
 */

#if CONFIG_MUSE_SD175
/* Mounts the card (if present) and starts the music/frame tasks. Call once
 * the UI and audio are up; safe with no card inserted. */
void muse_sd175_start(void);
/* Opens the SD overlay (music list + photo frame) over the current screen.
 * LVGL task only (a settings row's click handler). */
void muse_sd175_open(void);
/* One-line status for the settings row value, e.g. "12 songs, 30 photos"
 * or "No card". Any task. */
const char *muse_sd175_status(void);
#endif
