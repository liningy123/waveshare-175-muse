/*
 * Original minimal watch face: big HH:MM, date line, optional weather
 * and battery lines on black. Drawn with LVGL primitives only, so it
 * rotates with the rest of the UI (render-once cached-frame rotation).
 * Apache-2.0, see /LICENSE.
 */
#include "muse_watch175_face.h"
#include <stdio.h>
#include <string.h>

static void label(lv_layer_t *layer, const lv_area_t *area, int y,
                  const lv_font_t *font, uint32_t color, const char *text)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = text;
    d.font = font;
    d.color = lv_color_hex(color);
    d.align = LV_TEXT_ALIGN_CENTER;
    int h = lv_font_get_line_height(font);
    lv_area_t a = { area->x1, area->y1 + y, area->x2, area->y1 + y + h - 1 };
    lv_draw_label(layer, &d, &a);
}

void muse_face_render(lv_layer_t *layer, const lv_area_t *area, int style,
                      const muse_face_data_t *data)
{
    (void)style;
    lv_draw_rect_dsc_t bg;
    lv_draw_rect_dsc_init(&bg);
    bg.bg_color = lv_color_black();
    bg.bg_opa = LV_OPA_COVER;
    lv_draw_rect(layer, &bg, area);

    char buf[64];
    if (data->time_ok)
        snprintf(buf, sizeof(buf), "%02d:%02d", data->time.tm_hour,
                 data->time.tm_min);
    else
        snprintf(buf, sizeof(buf), "--:--");
    label(layer, area, 150, &lv_font_montserrat_48, 0xf5f5f7, buf);

    static const char *const WD[7] = { "Sun", "Mon", "Tue", "Wed",
                                       "Thu", "Fri", "Sat" };
    if (data->time_ok) {
        snprintf(buf, sizeof(buf), "%04d-%02d-%02d %s",
                 data->time.tm_year + 1900, data->time.tm_mon + 1,
                 data->time.tm_mday, WD[data->time.tm_wday % 7]);
        label(layer, area, 225, &lv_font_montserrat_20, 0x9a9aa0, buf);
    }
    if (data->weather_valid) {
        snprintf(buf, sizeof(buf), "%d C  %d/%d  %d%%", data->temperature,
                 data->low, data->high, data->humidity);
        label(layer, area, 265, &lv_font_montserrat_20, 0x9a9aa0, buf);
    }
    if (data->battery_valid) {
        snprintf(buf, sizeof(buf), "%d%%%s", data->battery,
                 data->charging ? " charging" : "");
        label(layer, area, 380, &lv_font_montserrat_16, 0x636366, buf);
    }
}
