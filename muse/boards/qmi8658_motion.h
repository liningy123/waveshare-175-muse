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
#include "driver/i2c_master.h"
#if CONFIG_MUSE_MOTION_GESTURES
#include "muse_motion_core.h"
#endif
#if CONFIG_MUSE_ROTATE175
#include "muse_board.h"   /* muse_imu6_sample_t */
#endif

#if CONFIG_MUSE_MOTION_GESTURES
esp_err_t muse_qmi8658_enable(i2c_master_bus_handle_t bus, bool enable);
esp_err_t muse_qmi8658_read(muse_motion_sample_t *out);
#endif
#if CONFIG_MUSE_ROTATE175
/* v41: accel +/-4 g + gyro +/-1024 dps at ~112 Hz for rotation/dizzy.
 * Probes 0x6B then 0x6A (SA0 strapping differs between board revisions). */
esp_err_t muse_qmi8658_enable6(i2c_master_bus_handle_t bus, bool enable);
esp_err_t muse_qmi8658_read6(muse_imu6_sample_t *out);
#endif
