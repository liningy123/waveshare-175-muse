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
#include "lvgl.h"
/* open_y: top of the collapsed "Options" button, chosen by the face layout
 * (muse_ui.c) so it sits below the state word instead of on top of it. */
void muse_options_ui_start(int width, int height, bool round, const lv_font_t *font, int open_y);
void muse_options_ui_tick(bool available);
/* The picker covers the screen: its touches are not the face's push-to-talk. */
bool muse_options_ui_open(void);
/* WB unread notifications on the chip (red dot + 未读通知 / 未读信息 N 条) */
void muse_options_ui_set_unread(int n, void (*open)(void), void (*clear)(void));
/* 1.0.20/1.0.21: true while the unread pill is actually on screen, and the
 * pill's top offset (the plush home moves it between state row and date row). */
bool muse_options_ui_pill_visible(void);
void muse_options_ui_pill_set_y(int y);
