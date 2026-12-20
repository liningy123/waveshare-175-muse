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
 * Bambu printer status page for the Waveshare ESP32-S3-Touch-AMOLED-1.75:
 * a tile between the face and Settings (swipe left from the face), showing
 * both printers from Home Assistant's Bambu Lab integration. Local
 * addition, not part of the upstream SDK.
 *
 * The HA address and long-lived token live in NVS (namespace "bambu175"),
 * set from Settings > Printer HA / Printer token, or from /bambu.txt on
 * the SD card (two lines: host:port, then token) read once at boot.
 * Neither is compiled into the firmware. With no token, or HA
 * unreachable, the page says so and nothing else is affected.
 */

#if CONFIG_MUSE_BAMBU175
struct _lv_obj_t;
/* Builds the page into its tile. LVGL task, during build_screen. */
void muse_bambu175_build(struct _lv_obj_t *tile);
/* Starts the HA polling task. Call once the UI is up (after the SD card
 * mount, so /bambu.txt can be read). */
void muse_bambu175_start(void);
/* Settings rows: current values and setters (NVS). */
void muse_bambu175_host(char *out, unsigned size);
void muse_bambu175_set_host(const char *host);
bool muse_bambu175_has_token(void);
void muse_bambu175_set_token(const char *token);
/* v32: printer page on/off (Settings switch, NVS-backed).
 * v33: default OFF (ning: turn it on himself when wanted; a fresh
 * "enabled33" key so the v32 default-on value does not carry over).
 * Off: the page leaves the swipe rotation and HA polling stops (no HA
 * traffic at all, saves power); on restores both, no restart needed. */
bool muse_bambu175_enabled(void);
void muse_bambu175_set_enabled(bool on);
/* v33 lazy load: the UI reports whether the printer tile is the page
 * on screen. Polling/cover fetch run only while visible (and awake,
 * and not in a call); leaving the page stops HA traffic and releases
 * cover buffers, so the Muse page / calls keep the memory. */
void muse_bambu175_set_page_visible(bool visible);
#endif
