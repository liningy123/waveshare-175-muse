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
 * See the License for the specific language goverpermissions and
 * limitations under the License.
 */

/*
 * SDGOODS badge (谷仓电子徽章): ESP32-S3-R8, 32 MB flash, 8 MB octal PSRAM,
 * round 360 px ST77916 QSPI panel with CST816 touch, no codec chip and no
 * PMU. Pins and sequences are from the SDGOODS platform BSP
 * (components/sdgoods_board/include/board_pins.h and its lcd/audio/power
 * sources in the vendor tree); the panel/touch/LVGL shape follows
 * board_waveshare_s3_185c.c (same panel, touch and speaker pins), the
 * register-less audio follows board_waveshare_s3_lcd19.c.
 *
 * Power: GPIO7 is the battery self-hold latch (high keeps the board on;
 * the vendor main() raises it first thing, power_off releases it).
 * GPIO12 is the panel power enable, driven LOW to power the panel
 * (vendor lcd_pow_on()). The single key on GPIO6 (active low) is the
 * AUX/power key: muse_input.c gives a short press screen-off, a double
 * press phone setup and a long press the settings menu on this board.
 * Talking is a finger held on the face tile, as on the 1.85C.
 *
 * Audio is raw I2S both ways: speaker on I2S0 (16 kHz, 16-bit stereo,
 * MCLK GPIO15 at 384x, PA enable GPIO3 active high) built on
 * esp_codec_dev's dummy codec, microphone on I2S1 (16 kHz, 32-bit mono
 * left slot, samples >> 14 as the vendor recorder does) read through a
 * custom data interface. Neither data interface has set_fmt, so
 * esp_codec_dev_open() cannot reconfigure the channels away from the
 * vendor formats (the speaker's 384x MCLK in particular).
 */
#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/usb_serial_jtag.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "dummy_codec.h"              /* dummy_codec_new: the register-less codec */
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"   /* audio_codec_new_gpio */
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "muse_audio.h"               /* MUSE_AUDIO_RATE */
#include "muse_board.h"
#include "muse_ui.h"
#include "muse_input.h"
#include "muse_touch.h"
#include "muse_lcd_bands.h"
#include "muse_mem.h"

#include "esp_lcd_st77916.h"
#include "esp_lcd_touch_cst816s.h"
#include "sdgoods_badge/st77916_init_badge.h"
#include "muse_lvgl_hold.h"
#if CONFIG_MUSE_ROTATE175
#include "qmi8658_motion.h"   /* muse_qmi8658_enable6/read6 (probes 0x6B/0x6A) */
#endif

static const char *TAG = "board";

/* Pins (SDGOODS board_pins.h). */
#define LCD_SCLK GPIO_NUM_40
#define LCD_D0 GPIO_NUM_46
#define LCD_D1 GPIO_NUM_45
#define LCD_D2 GPIO_NUM_42
#define LCD_D3 GPIO_NUM_41
#define LCD_CS GPIO_NUM_21
#define LCD_TE GPIO_NUM_18   /* torn-effect output; not read here */
#define LCD_RST GPIO_NUM_9
#define LCD_POW_EN GPIO_NUM_12   /* driven low to power the panel */
#define LCD_BL GPIO_NUM_13       /* LEDC, not inverted */
#define LCD_RES 360
#define LCD_MADCTL 0x60          /* vendor BOARD_ST77916_VENDOR_MADCTL, RGB */

#define I2C_SDA GPIO_NUM_11
#define I2C_SCL GPIO_NUM_10
#define TOUCH_INT GPIO_NUM_4
#define TOUCH_RST GPIO_NUM_5

#define KEY_GPIO GPIO_NUM_6          /* the one key, active low */
#define BAT_LATCH GPIO_NUM_7         /* high holds battery power on */

#define MIC_BCLK GPIO_NUM_16         /* I2S1 */
#define MIC_WS GPIO_NUM_2
#define MIC_DIN GPIO_NUM_17
#define SPK_MCLK GPIO_NUM_15         /* I2S0, 384x */
#define SPK_BCLK GPIO_NUM_48
#define SPK_WS GPIO_NUM_38
#define SPK_DOUT GPIO_NUM_47
#define PA_EN GPIO_NUM_3             /* active high */

#if CONFIG_MUSE_ROTATE175
#define DRAW_BUF_LINES LCD_RES  /* rotate sampling needs whole frames (bands drops partial flushes at phi!=0) */
#else
#define DRAW_BUF_LINES 72      /* five bands to the screen (muse_lcd_bands.h) */
#endif
#define LCD_CHUNK_BYTES (LCD_RES * 8 * 2)

static i2c_master_bus_handle_t s_i2c;
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_touch_handle_t s_tp;
static lv_indev_t *s_touch_indev;
static atomic_bool s_touch_irq;

static void on_touch_irq(esp_lcd_touch_handle_t touch)
{
    (void)touch;
    atomic_store(&s_touch_irq, true);
}

/* Poll-while-down (EchoEar CST816S precedent, board_echoear.c): the
 * adapter's IRQ-gated read returns the last state until an IRQ fires,
 * so a release IRQ merged/lost during a full-frame render leaves LVGL
 * seeing PRESSED forever and every latch waiting on release locks up
 * (control-center freeze since 1.28). Here: IRQ wakes the first read,
 * then keep really reading the chip every cycle until release; read
 * failure for >100 ms forces release (PRESS_LOST, no stray click). */
static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    static uint16_t x, y;
    static bool down;
    static int64_t retry_until;
    enum { TOUCH_RETRY_US = 100000 };
    if (atomic_exchange(&s_touch_irq, false) || down || retry_until) {
        esp_lcd_touch_point_data_t point;
        uint8_t count = 0;
        if (esp_lcd_touch_read_data(s_tp) == ESP_OK &&
            esp_lcd_touch_get_data(s_tp, &point, &count, 1) == ESP_OK) {
            retry_until = 0;
            down = count == 1 && point.x < LCD_RES && point.y < LCD_RES;
            if (down) {
                x = point.x;
                y = point.y;
            }
        } else {
            const int64_t now = esp_timer_get_time();
            if (!retry_until) retry_until = now + TOUCH_RETRY_US;
            if (now >= retry_until) {
                if (down) {
                    ESP_LOGW(TAG, "freeze-trace: touch read failed >100ms, forcing release");
                    if (lv_indev_active() == indev) lv_indev_wait_release(indev);
                }
                down = false;
                retry_until = 0;
            }
        }
    }
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->point.x = x;
    data->point.y = y;
}
static muse_gpio_button_t s_key;

/* The ST77916 needs even-aligned update windows over the QSPI command path. */
static void round_area(lv_event_t *e)
{
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

/* The battery latch and the panel rail, before anything else: on battery
 * the board stays on only while GPIO7 is high. Also SAFE mode's minimum
 * (init() is skipped there, and SAFE must not power the board off). */
static esp_err_t power_rails(void)
{
    const gpio_config_t out = {
        .pin_bit_mask = (1ULL << BAT_LATCH) | (1ULL << LCD_POW_EN) | (1ULL << PA_EN),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&out), TAG, "power pins");
    ESP_RETURN_ON_ERROR(gpio_set_level(BAT_LATCH, 1), TAG, "battery latch");
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_POW_EN, 0), TAG, "panel power");
    ESP_RETURN_ON_ERROR(gpio_set_level(PA_EN, 0), TAG, "pa off");
    return ESP_OK;
}

static esp_err_t safe_init(void)
{
    return power_rails();
}

static esp_err_t init(void)
{
    ESP_RETURN_ON_ERROR(power_rails(), TAG, "power rails");
    vTaskDelay(pdMS_TO_TICKS(10));   /* vendor lcd_pow_on() settle */

    const i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = I2C_NUM_1,   /* vendor BOARD_I2C_PORT */
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_cfg, &s_i2c), TAG, "i2c");

    ESP_RETURN_ON_ERROR(muse_gpio_button_init(&s_key, KEY_GPIO), TAG, "key");
    /* The key that switched the board on may still be held; don't count
     * a held key as a press. */
    s_key.pressed = gpio_get_level(KEY_GPIO) == 0;
    return ESP_OK;
}

/* muse_lcd_bands_register takes over the panel IO's color-done callback and,
 * with the bands, needs the bus set up on the same core as the UI task. */
static lv_display_t *display_start(lv_indev_t **touch)
{
    const ledc_timer_config_t bl_timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 20000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t bl_ch = {
        .gpio_num = LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
    };
    if (ledc_timer_config(&bl_timer) != ESP_OK || ledc_channel_config(&bl_ch) != ESP_OK) {
        ESP_LOGE(TAG, "backlight pwm");
        return NULL;
    }

    const spi_bus_config_t bus = {
        .sclk_io_num = LCD_SCLK,
        .data0_io_num = LCD_D0,
        .data1_io_num = LCD_D1,
        .data2_io_num = LCD_D2,
        .data3_io_num = LCD_D3,
        .max_transfer_sz = LCD_CHUNK_BYTES,
    };
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(TAG, "spi bus");
        return NULL;
    }
    const esp_lcd_panel_io_spi_config_t io_cfg = ST77916_PANEL_IO_QSPI_CONFIG(LCD_CS, NULL, NULL);
    if (esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &s_io) != ESP_OK) {
        ESP_LOGE(TAG, "panel io");
        return NULL;
    }
    st77916_vendor_config_t vendor_cfg = {
        .init_cmds = ST77916_INIT_BADGE_CMDS,
        .init_cmds_size = ST77916_INIT_BADGE_SIZE,
        .flags = { .use_qspi_interface = 1 },
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor_cfg,
    };
    if (esp_lcd_new_panel_st77916(s_io, &panel_cfg, &s_panel) != ESP_OK) {
        ESP_LOGE(TAG, "st77916");
        return NULL;
    }
    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    /* The vendor BSP applies its MADCTL after init (0x60: MV+MX, RGB);
     * the driver's own orientation handling would otherwise decide. */
    if (esp_lcd_panel_io_tx_param(s_io, 0x36, (uint8_t[]){ LCD_MADCTL }, 1) != ESP_OK) {
        ESP_LOGW(TAG, "MADCTL 0x%02x not applied", LCD_MADCTL);
    }
    esp_lcd_panel_disp_on_off(s_panel, true);

    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_cfg.task_core_id = MUSE_UI_CORE;
    adapter_cfg.task_priority = MUSE_UI_PRIORITY;
    if (esp_lv_adapter_init(&adapter_cfg) != ESP_OK) {
        return NULL;
    }
    const esp_lv_adapter_display_config_t disp_cfg = {
        .panel = s_panel,
        .panel_io = s_io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = LCD_RES,
            .ver_res = LCD_RES,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *disp = muse_lcd_bands_register(disp_cfg, DRAW_BUF_LINES, LCD_CHUNK_BYTES);
    if (!disp) {
        return NULL;
    }
    lv_display_add_event_cb(disp, round_area, LV_EVENT_INVALIDATE_AREA, NULL);

    esp_lcd_panel_io_handle_t tp_io;
    esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG();
    tp_io_cfg.transaction_timeout_ms = 50;   /* 0 waits forever under the LVGL lock (1.30 freeze suspect #1) */
    if (esp_lcd_new_panel_io_i2c(s_i2c, &tp_io_cfg, &tp_io) != ESP_OK) {
        ESP_LOGE(TAG, "touch io");
        return NULL;
    }
    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = LCD_RES,
        .y_max = LCD_RES,
        .rst_gpio_num = TOUCH_RST,
        .int_gpio_num = TOUCH_INT,
        .interrupt_callback = on_touch_irq,
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    /* The touch driver installs the GPIO ISR service again (the
     * key already did, muse_gpio_isr_service) and the gpio driver
     * logs an ERROR for the duplicate. It is harmless; mute just
     * that tag for this one call. */
    esp_log_level_set("gpio", ESP_LOG_NONE);
    esp_err_t tp_err = esp_lcd_touch_new_i2c_cst816s(tp_io, &tp_cfg, &s_tp);
    esp_log_level_set("gpio", ESP_LOG_INFO);
    if (tp_err != ESP_OK) {
        ESP_LOGE(TAG, "cst816");
        return NULL;
    }
    /* Custom indev (poll-while-down, see touch_read) instead of the
     * adapter's IRQ-gated touch: a lost release IRQ froze the UI. */
    *touch = lv_indev_create();
    if (!*touch) {
        return NULL;
    }
    lv_indev_set_type(*touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(*touch, disp);
    lv_indev_set_read_cb(*touch, touch_read);
    if (!*touch || esp_lv_adapter_start() != ESP_OK) {
        return NULL;
    }
    s_touch_indev = *touch;
    return disp;
}

static bool display_lock(int timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

static void set_brightness(int pct)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, pct * 1023 / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/* The esp_lcd_st77916 driver implements no disp_sleep (it errors
 * "sleep is not supported by this panel"), so SLPIN/SLPOUT go out as raw
 * QSPI commands in the driver's own encoding (opcode 0x02 << 24 | cmd << 8,
 * as panel_st77916 tx_param sends the init sequence's 0x11), through the
 * bands' send task so they never land inside a pixel write. GRAM is kept;
 * the backlight is already off by the time muse_ui calls this. */
static void send_panel_sleep(void *arg)
{
    bool sleep = *(bool *)arg;
    esp_lcd_panel_io_tx_param(s_io, (0x02 << 24) | ((sleep ? 0x10 : 0x11) << 8), NULL, 0);
}

static void panel_sleep(bool sleep)
{
    if (!s_panel || !s_io) {
        return;
    }
    muse_lcd_bands_run(send_panel_sleep, &sleep);
    vTaskDelay(pdMS_TO_TICKS(120));             /* settle before the next command */
}

static void display_pause(bool pause)
{
    if (pause) {
        muse_lvgl_hold(MUSE_LVGL_HOLD_SCREEN, true);   /* bounded, shared with video */
    } else {
        muse_lvgl_hold(MUSE_LVGL_HOLD_SCREEN, false);
    }
}

/*
 * Raw I2S audio, no codec chip. Speaker: I2S0 TX, 16 kHz 16-bit stereo,
 * MCLK 384x (vendor spk_ensure), PA on GPIO3 through the dummy codec's
 * pa_pin. Microphone: I2S1 RX, 16 kHz 32-bit mono left slot (vendor
 * mic_ensure), samples >> 14 (vendor MIC_SHIFT) widened to the stereo
 * int16 muse_audio reads, with the gain set_mic_gain applies (there is
 * no codec gain register). The custom data interfaces have no set_fmt,
 * so opea codec dev never reconfigures a channel.
 */
static i2s_chan_handle_t s_spk_tx;
static i2s_chan_handle_t s_mic_rx;
static bool s_spk_on;
static bool s_mic_on;
static int s_mic_gain_q8 = 256;
/* The raw MEMS mic has a large DC offset (self-test dc 30333 at the old
 * 30 dB with no DC removal: the offset alone clipped). Track the zero
 * level (seeded from the first sample, ~16 ms time constant at 16 kHz)
 * and take it off before the gain, as board_waveshare_s3_lcd19 does.
 * The Settings gain is also offset by 9 dB on this board (30 dB in
 * Settings = 21 dB applied), and a soft limiter caps peaks at 0.9 FS,
 * so the self-test peak stays under 30000 with DC near 0. */
#define MIC_GAIN_OFFSET_DB 12   /* 1.30: +3 dB headroom, loud speech clipped at 9 */
static int32_t s_mic_dc;          /* zero level, x256, in raw>>14 units */
static bool s_mic_dc_seeded;

static int chan_enable(i2s_chan_handle_t chan, bool *on, bool enable)
{
    if (*on == enable) {
        return ESP_CODEC_DEV_OK;
    }
    esp_err_t err = enable ? i2s_channel_enable(chan) : i2s_channel_disable(chan);
    if (err != ESP_OK) {
        return ESP_CODEC_DEV_DRV_ERR;
    }
    *on = enable;
    return ESP_CODEC_DEV_OK;
}

static int spk_enable(const audio_codec_data_if_t *h, esp_codec_dev_type_t type, bool on)
{
    (void)h;
    (void)type;
    return chan_enable(s_spk_tx, &s_spk_on, on);
}

static int spk_write(const audio_codec_data_if_t *h, uint8_t *data, int size)
{
    (void)h;
    int done = 0;
    while (done < size) {
        size_t wrote = 0;
        if (i2s_channel_write(s_spk_tx, data + done, size - done, &wrote, 1000) != ESP_OK ||
            wrote == 0) {
            return ESP_CODEC_DEV_WRITE_FAIL;
        }
        done += (int)wrote;
    }
    return ESP_CODEC_DEV_OK;
}

static int mic_enable(const audio_codec_data_if_t *h, esp_codec_dev_type_t type, bool on)
{
    (void)h;
    (void)type;
    return chan_enable(s_mic_rx, &s_mic_on, on);
}

static int mic_read(const audio_codec_data_if_t *h, uint8_t *data, int size)
{
    (void)h;
    int16_t *out = (int16_t *)data;
    int frames = size / (2 * (int)sizeof(int16_t));   /* stereo int16 out */
    static int32_t raw[256];
    for (int done = 0; done < frames;) {
        int n = frames - done > 256 ? 256 : frames - done;
        size_t got = 0;
        if (i2s_channel_read(s_mic_rx, raw, n * sizeof(int32_t), &got, 1000) != ESP_OK ||
            got != n * sizeof(int32_t)) {
            return ESP_CODEC_DEV_READ_FAIL;
        }
        for (int i = 0; i < n; i++) {
            int x = (int)(raw[i] >> 14);
            if (!s_mic_dc_seeded) {
                s_mic_dc = x * 256;
                s_mic_dc_seeded = true;
            }
            s_mic_dc += (x * 256 - s_mic_dc) >> 7;   /* DC blocker: faster track, residual was -1021 */
            int v = (x - (s_mic_dc >> 8)) * s_mic_gain_q8 >> 8;
            /* Soft limiter: knee at 24000, cap 29491 (0.9 FS). */
            if (v > 24000) {
                v = 24000 + (v - 24000) / 4;
                if (v > 29491) v = 29491;
            } else if (v < -24000) {
                v = -24000 + (v + 24000) / 4;
                if (v < -29491) v = -29491;
            }
            int16_t s = (int16_t)v;
            out[2 * (done + i)] = s;
            out[2 * (done + i) + 1] = s;
        }
        done += n;
    }
    return ESP_CODEC_DEV_OK;
}

/* No codec gain register: the gain is applied in mic_read. */
static void set_mic_gain(esp_codec_dev_handle_t mic, int db)
{
    (void)mic;
    int eff = db - MIC_GAIN_OFFSET_DB;
    if (eff < 0) eff = 0;
    s_mic_gain_q8 = (int)(256.0f * powf(10.0f, eff / 20.0f));
    ESP_LOGI(TAG, "mic gain %d dB in Settings, %d dB applied (DC blocker on)", db, eff);
}

static esp_err_t audio_init(esp_codec_dev_handle_t *spk, esp_codec_dev_handle_t *mic)
{
    i2s_chan_config_t spk_chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    spk_chan.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&spk_chan, &s_spk_tx, NULL), TAG, "spk channel");
    i2s_std_config_t spk_std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MUSE_AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = SPK_MCLK,
            .bclk = SPK_BCLK,
            .ws = SPK_WS,
            .dout = SPK_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    spk_std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_spk_tx, &spk_std), TAG, "spk std");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_spk_tx), TAG, "spk enable");
    s_spk_on = true;

    i2s_chan_config_t mic_chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    mic_chan.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&mic_chan, NULL, &s_mic_rx), TAG, "mic channel");
    i2s_std_config_t mic_std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MUSE_AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = MIC_BCLK,
            .ws = MIC_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = MIC_DIN,
        },
    };
    mic_std.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_mic_rx, &mic_std), TAG, "mic std");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_mic_rx), TAG, "mic enable");
    s_mic_on = true;

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    ESP_RETURN_ON_FALSE(gpio_if, ESP_ERR_NO_MEM, TAG, "gpio if");
    dummy_codec_cfg_t amp_dummy = { .gpio_if = gpio_if, .pa_pin = PA_EN, .pa_reverted = false };
    const audio_codec_if_t *amp_codec = dummy_codec_new(&amp_dummy);
    ESP_RETURN_ON_FALSE(amp_codec, ESP_FAIL, TAG, "dummy codec");

    static const audio_codec_data_if_t spk_data = { .enable = spk_enable, .write = spk_write };
    static const audio_codec_data_if_t mic_data = { .enable = mic_enable, .read = mic_read };
    esp_codec_dev_cfg_t out_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = amp_codec,
        .data_if = &spk_data,
    };
    esp_codec_dev_cfg_t in_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .data_if = &mic_data,
    };
    *spk = esp_codec_dev_new(&out_cfg);
    *mic = esp_codec_dev_new(&in_cfg);
    ESP_RETURN_ON_FALSE(*spk && *mic, ESP_FAIL, TAG, "codec dev");
    ESP_LOGI(TAG, "audio: raw I2S spk on I2S0 (MCLK 384x, PA GPIO3), mic on I2S1 (32-bit mono)");
    return ESP_OK;
}

/* The one key is the AUX/power key (muse_input.c: short = screen off,
 * double = phone setup, long = settings menu on this board); talking is
 * a finger held on the face tile for TOUCH_HOLD_MS, as on the 1.85C.
 * Taps and touches on other tiles never trigger talk. Touch state comes
 * from LVGL's input device, which owns the CST816 driver handle. */
#define TOUCH_HOLD_MS 3000   /* hold 3 s = voice note, ring shows progress */

static unsigned poll_buttons(void)
{
    /* muse_gpio_button_poll reports TALK edges; shift them to AUX. */
    unsigned ev = muse_gpio_button_poll(&s_key) << 2;

    static bool tp_down = false;          /* finger currently on screen */
    static bool tp_talking = false;       /* hold threshold reached */
    static TickType_t tp_press_tick = 0;  /* when the current press began */
    static bool tp_on_face = false;       /* press started on the face tile */
    static bool tp_real = false;          /* every read of this touch so far was the panel's (muse_touch_real) */
    static bool tp_own = false;           /* the talk it started is the gadget's own (a finger), not injected */

    bool pressed = false;
    if (s_touch_indev) {
        pressed = (lv_indev_get_state(s_touch_indev) == LV_INDEV_STATE_PRESSED);
    }

    if (pressed && !tp_down) {
        /* New press: only a hold that starts on the face tile can talk. */
        tp_down = true;
        tp_on_face = muse_ui_face_active();
        tp_press_tick = xTaskGetTickCount();
        muse_input_touch_down();   /* a hold it reports later went down here */
        tp_talking = false;
        tp_real = muse_touch_real();
    } else if (!pressed && tp_down) {
        /* Release: end the talk if one started. */
        if (tp_talking && tp_own) {
            ev |= MUSE_BTN_TALK_RELEASE;
        } else if (tp_talking) {
            muse_input_touch_talk(false);   /* the injected hold's release, the way it went in */
        }
        tp_down = false;
        tp_talking = false;
    } else if (pressed && tp_down && tp_on_face && !tp_talking) {
        tp_real = tp_real && muse_touch_real();
        /* Still held on the face: start talking once the hold threshold passes. */
        if (muse_ui_volume_swiping()) {
            tp_on_face = false;   /* a volume drag owns this touch */
        } else if ((xTaskGetTickCount() - tp_press_tick) >= pdMS_TO_TICKS(TOUCH_HOLD_MS)) {
            /* An injected touch stays injected: never the gadget's own talk
             * press. It talks through the UI's path, where an injected press
             * may talk at all (muse_input_talk_ok). */
            tp_own = tp_real && muse_touch_real();
            if (tp_own) {
                tp_talking = true;
                ev |= MUSE_BTN_TALK_PRESS | MUSE_BTN_TALK_HELD;   /* a hold, not an edge: never confirms pairing */
            } else if (muse_input_talk_ok(false)) {
                tp_talking = true;
                muse_input_touch_talk(true);
            } else {
                tp_on_face = false;   /* a release image: an injected hold never talks */
            }
        }
    }
    return ev;
}

static void wait_buttons(int timeout_ms)
{
    muse_gpio_buttons_wait((muse_gpio_button_t *const[]){ &s_key }, 1, timeout_ms);
}

static esp_err_t power_off(void)
{
    set_brightness(0);
    if (s_panel) {
        esp_lcd_panel_disp_on_off(s_panel, false);
        panel_sleep(true);   /* raw SLPIN; the driver has no disp_sleep */
    }
    gpio_set_level(PA_EN, 0);
    vTaskDelay(pdMS_TO_TICKS(200));
    /* Release the self-holding battery latch: a hard power cut on
     * battery (vendor sdgoods_power_off). */
    gpio_hold_dis(BAT_LATCH);
    gpio_set_level(BAT_LATCH, 0);
    /* Fallback: if power was not cut (USB holds the board on, or the key
     * is still held), deep-sleep and wake on the key, as the vendor does. */
    esp_sleep_enable_ext0_wakeup(KEY_GPIO, 0);
    esp_deep_sleep_start();
    return ESP_FAIL;
}

/* SAFE mode (muse_board_t.safe_display_off): the backlight off (active
 * high: its PWM's duty 0). */
static void safe_display_off(void)
{
    muse_board_pin_hold(LCD_BL, 0);
}

/* The SAFE key (muse_board_t.safe_key: the way into and out of SAFE):
 * the one key, read raw. */
static bool safe_key(void)
{
    return muse_gpio_safe_key(KEY_GPIO, true);
}

#if CONFIG_MUSE_ROTATE175
/* QMI8658 on the board I2C bus (SDA11/SCL10, shared with touch):
 * rotation sampling runs in muse_rotate175's own task, never LVGL. */
static esp_err_t imu6_enable(bool enable)
{
    return muse_qmi8658_enable6(s_i2c, enable);
}
#endif

/* Battery voltage: vendor sdgoods_hw_info.c reads ADC1 channel 7
 * (GPIO8) at 12 dB through a 3:1 divider (bat_v = mv * 3 / 1000).
 * Percent from a Li-ion discharge curve; USB sense via USB-Serial-JTAG. */
static esp_err_t read_power(muse_power_t *out)
{
    static adc_oneshot_unit_handle_t adc;
    static adc_cali_handle_t cali;
    if (!adc) {
        const adc_oneshot_unit_init_cfg_t unit = { .unit_id = ADC_UNIT_1 };
        ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit, &adc), TAG, "adc unit");
        const adc_oneshot_chan_cfg_t ch = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12 };
        ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(adc, ADC_CHANNEL_7, &ch), TAG, "adc chan");
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
        const adc_cali_curve_fitting_config_t cc = {
            .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_7,
            .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12,
        };
        adc_cali_create_scheme_curve_fitting(&cc, &cali);
#endif
    }
    int sum = 0;
    for (int i = 0; i < 8; i++) {
        int raw;
        ESP_RETURN_ON_ERROR(adc_oneshot_read(adc, ADC_CHANNEL_7, &raw), TAG, "adc read");
        sum += raw;
    }
    int raw = sum / 8, mv = 0;
    if (!cali || adc_cali_raw_to_voltage(cali, raw, &mv) != ESP_OK) {
        mv = raw * 3300 / 4095;
    }
    int bat_mv_raw = mv * 3;
    /* 0.13 (87% plugged, 56-60% unplugged): terminal voltage
     * rises under charge and sags under load, and the curve below is
     * steep mid-range, so raw pct jumped ~30 points on unplug.
     * Smooth the voltage (EMA) and slew-limit the shown percent;
     * charging reads get a terminal-voltage allowance so plugged
     * and unplugged agree. battery_mv stays the smoothed value. */
    static int s_mv_ema, s_pct_shown = -1;
    bool usb_now = usb_serial_jtag_is_connected();
    int bat_mv = bat_mv_raw - (usb_now ? 120 : 0);
    if (!s_mv_ema) s_mv_ema = bat_mv;
    s_mv_ema += (bat_mv - s_mv_ema) / 4;
    bat_mv = s_mv_ema;
    static const struct { int mv, pct; } curve[] = {
        { 3300, 0 }, { 3600, 10 }, { 3700, 25 }, { 3800, 45 },
        { 3900, 65 }, { 4000, 80 }, { 4100, 92 }, { 4200, 100 },
    };
    int pct = bat_mv <= curve[0].mv ? 0 : 100;
    for (int i = 0; i + 1 < (int)(sizeof(curve) / sizeof(curve[0])); i++) {
        if (bat_mv >= curve[i].mv && bat_mv < curve[i + 1].mv) {
            pct = curve[i].pct + (bat_mv - curve[i].mv) * (curve[i + 1].pct - curve[i].pct) /
                                      (curve[i + 1].mv - curve[i].mv);
        }
    }
    if (s_pct_shown < 0) {
        s_pct_shown = pct;
    } else if (pct > s_pct_shown + 1) {
        s_pct_shown += 1;   /* slew: at most 1 point per read */
    } else if (pct < s_pct_shown - 1) {
        s_pct_shown -= 1;
    } else {
        s_pct_shown = pct;
    }
    out->battery_pct = s_pct_shown;
    out->battery_mv = bat_mv;
    out->usb = usb_now;
    out->charging = out->usb && pct < 100;
    return ESP_OK;
}

static const muse_board_t s_board = {
    .name = "SDGOODS Badge",
    .width = LCD_RES,
    .height = LCD_RES,
    .round = true,
    .touch = true,
    .diagonal_in = 1.85f,
    .talk_button = "screen microphone",
    .touch_talk = true,   /* 1.32: no physical talk key; without this
                           * muse_input_talk_choice() misreads the badge
                           * as button+screen and screen_talks() stays
                           * false, swallowing home taps (1.31) */
    .aux_button = "power",
    .talk_hint = { LV_ALIGN_BOTTOM_MID, 0, -24 },
    .frame_ms = 40,
    .init = init,
    .safe_init = safe_init,
    .display_start = display_start,
    .display_lock = display_lock,
    .display_unlock = esp_lv_adapter_unlock,
    .set_brightness = set_brightness,
    .safe_display_off = safe_display_off,
    .panel_sleep = panel_sleep,
    .display_pause = display_pause,
    .audio_init = audio_init,
    .mic_slot = 0,   /* one mic, duplicated to both slots */
    .set_mic_gain = set_mic_gain,
    .poll_buttons = poll_buttons,
    .wait_buttons = wait_buttons,
    .read_power = read_power,   /* ADC GPIO8, vendor 3:1 divider */
    .power_off = power_off,
    .safe_key = safe_key,
#if CONFIG_MUSE_ROTATE175
    .imu6_enable = imu6_enable,
    .imu6_read = muse_qmi8658_read6,
#endif
};

/* Home Link's app_main starts Muse with this board (main/main.c). */
const muse_board_t *muse_board_get(void)
{
    return &s_board;
}
