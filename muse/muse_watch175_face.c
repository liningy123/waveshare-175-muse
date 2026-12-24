/*
 * Original watch faces for the Waveshare ESP32-S3-Touch-AMOLED-1.75,
 * written for this firmware (Apache-2.0, see /LICENSE):
 *   style 0 -- minimal: big HH:MM, date line, optional weather and
 *              battery lines on black.
 *   style 2 -- dot-matrix: 5x7 dot digits, fixed-seed star field and
 *              English arc text (battery / weather) along the rim.
 *              The dot-matrix / arc-text style is inspired by
 *              PopkaStudio's MIT-licensed watchface work (inspired by
 *              PopkaStudio, MIT); this is an original implementation
 *              and no code or assets were copied.
 * Style numbering matches the author's private build, where style 1
 * is a third face that is not part of this tree; any style other
 * than 2 renders the minimal face. Drawn with LVGL primitives only,
 * so the faces rotate with the rest of the UI (render-once
 * cached-frame rotation) and hold nothing between draws.
 */
#include "muse_watch175_face.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define WHITE 0xf3f1eb
#define PI 3.14159265358979323846f

typedef struct {
    lv_layer_t *layer;
    int x, y, size;
} draw_t;
static int scaled(const draw_t *d, float v) { return (int)lroundf(v * d->size / 466.0f); }
static inline bool area_hits_clip(lv_layer_t *layer, int x1, int y1, int x2, int y2)
{
    const lv_area_t *c = &layer->_clip_area;
    return !(x2 < c->x1 || x1 > c->x2 || y2 < c->y1 || y1 > c->y2);
}
static void dot(const draw_t *d, float x, float y, float diameter, uint32_t color)
{
    int px = d->x + scaled(d, x), py = d->y + scaled(d, y);
    int diam = LV_MAX(1, scaled(d, diameter));
    int r = diam / 2 + 1;
    if (!area_hits_clip(d->layer, px - r, py - r, px + r, py + r)) return;
    lv_area_t a = {px - diam / 2, py - diam / 2,
                   px - diam / 2 + diam - 1, py - diam / 2 + diam - 1};
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = lv_color_hex(color);
    rd.bg_opa = LV_OPA_COVER;
    lv_draw_rect(d->layer, &rd, &a);
}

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

static void minimal_face(lv_layer_t *layer, const lv_area_t *area,
                         const muse_face_data_t *data)
{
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

/* ---- Dot-matrix face (style 2) ----
 * Original code written for this firmware; the dot-matrix / arc-text
 * style is inspired by PopkaStudio's MIT-licensed watchface work
 * (inspired by PopkaStudio, MIT) -- no code or assets copied.
 * Static draw only: stars are a fixed-seed LCG (no buffer), digits
 * are 5x7 dot patterns, arc letters are single glyphs rotated by
 * LVGL. Nothing is allocated or kept between draws, so leaving the
 * face releases everything; muse_ui invalidates per minute / on
 * battery or weather change only. English arc text stays English. */
#define DOT_BG     0x05050c
#define DOT_COLON  0xff6e8c
#define DOT_GREEN  0x5adc96
#define DOT_PURPLE 0xa582ff

/* 5x7 dot digits, rows top to bottom, bit 4 = leftmost column.
 * 0/1/3/5 match the author's preview; the rest follow the same shapes. */
static const uint8_t DOT_DIGITS[10][7] = {
    {0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e},   /* 0 */
    {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e},   /* 1 */
    {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f},   /* 2 */
    {0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e},   /* 3 */
    {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02},   /* 4 */
    {0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e},   /* 5 */
    {0x0e, 0x10, 0x10, 0x1e, 0x11, 0x11, 0x0e},   /* 6 */
    {0x1f, 0x01, 0x02, 0x04, 0x04, 0x04, 0x04},   /* 7 */
    {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e},   /* 8 */
    {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x01, 0x0e},   /* 9 */
};

static void dot_stars(const draw_t *d)
{
    uint32_t s = 0x1a2b3c4du;   /* fixed seed: same sky every draw */
    for (int i = 0; i < 130; i++) {
        s = s * 1664525u + 1013904223u;
        int x = (int)((s >> 9) % 466u);
        s = s * 1664525u + 1013904223u;
        int y = (int)((s >> 9) % 466u);
        int dx = x - 233, dy = y - 233;
        int r2 = dx * dx + dy * dy;
        if (r2 > 224 * 224) continue;
        if (x > 58 && x < 408 && y > 148 && y < 260 && i % 3) continue;
        if (r2 > 182 * 182 && y > 250 && (i & 1)) continue;
        int pick = (int)((s >> 24) % 10u);
        float diam = pick < 6 ? 2.0f : pick < 9 ? 1.0f : 3.0f;
        uint32_t color = pick < 5 ? 0x565e73 : pick < 8 ? 0x8a93a8 : 0xc7cede;
        dot(d, (float)x, (float)y, diam, color);
    }
}

/* One arc of English text along the bottom rim, letter tops toward
 * the centre so it reads upright (never upside down): the baseline
 * sits at radius 186, letters advance counter-clockwise on screen
 * (angle decreasing from the segment's left end), each glyph rotated
 * by angle-90 degrees. centre_deg is the segment's middle (screen
 * angle: 0 = east, 90 = south, 180 = west); max_span_deg bounds a
 * long string by tightening spacing first, then the angular step. */
static void dot_arc_text(const draw_t *d, const char *text, float centre_deg,
                         float max_span_deg, uint32_t color)
{
    const lv_font_t *font = &lv_font_montserrat_20;   /* 1.24: Montserrat 20, full ASCII + degree sign (the earlier subset font had no letters, so arc text never drew) */
    const float radius = 186.0f;   /* 1.23: pulled in from 214 -- at 214 with 28px glyphs the arc letters ran off the round rim (hardware photo: only 100% / temp visible). Author's preview proportion. */
    uint32_t cps[28];
    int widths[28], n = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && n < 28;) {
        uint32_t cp;
        if (*p < 0x80) { cp = *p++; }
        else if ((*p & 0xe0) == 0xc0 && (p[1] & 0xc0) == 0x80) {
            cp = ((uint32_t)(*p & 0x1f) << 6) | (p[1] & 0x3f);
            p += 2;
        } else { p++; continue; }
        cps[n] = cp;
        widths[n] = lv_font_get_glyph_width(font, cp, 0);
        n++;
    }
    if (!n) return;
    float max_arc = radius * max_span_deg * PI / 180.0f;
    int spacing = 1;
    float total = 0;
    for (;;) {
        total = 0;
        for (int i = 0; i < n; i++) total += (float)(widths[i] + spacing);
        total -= (float)spacing;
        if (total <= max_arc || spacing == 0) break;
        spacing--;
    }
    float step_scale = total > max_arc ? max_arc / total : 1.0f;
    float start_deg = centre_deg + (total * step_scale / 2.0f) / radius * 180.0f / PI;
    float cum = 0;
    for (int i = 0; i < n; i++) {
        float mid = (cum + widths[i] / 2.0f) * step_scale;
        cum += (float)(widths[i] + spacing);
        if (cps[i] == ' ') continue;
        float deg = start_deg - mid / radius * 180.0f / PI;
        float rad = deg * PI / 180.0f;
        float px = 233.0f + radius * cosf(rad);
        float py = 233.0f + radius * sinf(rad);
        int ix = d->x + scaled(d, px), iy = d->y + scaled(d, py);
        int pad = scaled(d, 28);
        if (!area_hits_clip(d->layer, ix - pad, iy - pad, ix + pad, iy + pad))
            continue;
        lv_draw_letter_dsc_t l;
        lv_draw_letter_dsc_init(&l);
        l.font = font;
        l.color = lv_color_hex(color);
        l.unicode = cps[i];
        l.rotation = (int32_t)lroundf((deg - 90.0f) * 10.0f);
        lv_point_t point = {ix, iy};
        lv_draw_letter(d->layer, &l, &point);
    }
}

static const char *dot_weather_en(int code)
{
    switch (code) {
    case 0: return "CLEAR";
    case 1: case 2: return "PARTLY CLOUDY";
    case 3: return "CLOUDY";
    case 45: case 48: return "FOG";
    case 51: case 53: case 55: return "DRIZZLE";
    case 56: case 57: case 66: case 67: return "ICE RAIN";
    case 61: case 63: case 65: return "RAIN";
    case 71: case 73: case 75: case 77: return "SNOW";
    case 80: case 81: case 82: return "SHOWERS";
    case 85: case 86: return "SNOW SHOWERS";
    case 95: return "STORM";
    case 96: case 99: return "HAIL STORM";
    default: return "WEATHER";
    }
}

static void dot_face(const draw_t *d, const muse_face_data_t *data)
{
    lv_draw_rect_dsc_t bg;
    lv_draw_rect_dsc_init(&bg);
    bg.bg_color = lv_color_hex(DOT_BG);
    bg.bg_opa = LV_OPA_COVER;
    lv_area_t full = {d->x, d->y, d->x + d->size - 1, d->y + d->size - 1};
    lv_draw_rect(d->layer, &bg, &full);
    dot_stars(d);
    /* HH:MM dot digits centred on 233: digit centres 97/175/291/369
     * (13 px pitch, 10 px dots), so the red colon at x=233 sits in
     * the middle of the gap, equidistant from the 5 and the 0. */
    static const int centres[4] = {97, 175, 291, 369};
    int digits[4];
    if (data->time_ok) {
        digits[0] = data->time.tm_hour / 10;
        digits[1] = data->time.tm_hour % 10;
        digits[2] = data->time.tm_min / 10;
        digits[3] = data->time.tm_min % 10;
    } else {
        digits[0] = digits[1] = digits[2] = digits[3] = 0;
    }
    for (int i = 0; i < 4; i++) {
        const uint8_t *rows = DOT_DIGITS[digits[i] % 10];
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (rows[r] & (0x10 >> c))
                    dot(d, (float)(centres[i] + 13 * (c - 2)),
                        (float)(165 + 13 * r), 10.0f, WHITE);
    }
    dot(d, 233.0f, 191.0f, 12.0f, DOT_COLON);
    dot(d, 233.0f, 217.0f, 12.0f, DOT_COLON);
    char battery[24], weather[40];
    if (data->battery_valid)
        snprintf(battery, sizeof battery, "BATTERY %d%%", data->battery);
    else
        snprintf(battery, sizeof battery, "BATTERY --%%");
    if (data->weather_valid)
        snprintf(weather, sizeof weather, "%s %d\xc2\xb0" "C",
                 dot_weather_en(data->code), data->temperature);
    else
        snprintf(weather, sizeof weather, "NO WEATHER");
    dot_arc_text(d, battery, 135.0f, 60.0f, DOT_GREEN);
    dot_arc_text(d, weather, 45.0f, 70.0f, DOT_PURPLE);
}

void muse_face_render(lv_layer_t *layer, const lv_area_t *area, int style,
                      const muse_face_data_t *data)
{
    if (style == 2) {   /* dot-matrix face */
        draw_t d = {.layer = layer, .x = area->x1, .y = area->y1,
                    .size = lv_area_get_width(area)};
        dot_face(&d, data);
        return;
    }
    minimal_face(layer, area, data);
}
