/*
 * Original minimal watch face for the Waveshare ESP32-S3-Touch-AMOLED-1.75,
 * written for this open-source release (Apache-2.0, see /LICENSE).
 */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <time.h>

typedef struct {
    struct tm time;
    bool time_ok;
    bool weather_valid;
    int temperature, low, high, code, humidity;
    bool battery_valid, charging;
    int battery;
} muse_face_data_t;

/* Full-screen 466x466 surface; style is currently always 0. */
void muse_face_render(lv_layer_t *layer, const lv_area_t *area, int style,
                      const muse_face_data_t *data);
