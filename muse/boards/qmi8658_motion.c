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

/* Register programming checked against Waveshare's 1.75C SensorLib examples:
 * https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C
 * 0x6b, WHO_AM_I=5, little-endian auto increment, +/-2 g, low-power 21 Hz.
 * Only the input task owns this device. Reuse the BSP's shared bus. */
#include "qmi8658_motion.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static i2c_master_dev_handle_t s_dev;

static esp_err_t read_regs(uint8_t reg, uint8_t *data, size_t n)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, data, n, 20);
}

static esp_err_t write_reg(uint8_t reg, uint8_t value)
{
    uint8_t data[] = { reg, value };
    return i2c_master_transmit(s_dev, data, sizeof(data), 20);
}

#if CONFIG_MUSE_MOTION_GESTURES
esp_err_t muse_qmi8658_enable(i2c_master_bus_handle_t bus, bool enable)
{
    if (!s_dev) {
        if (!enable) return ESP_OK;
        const i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = 0x6b, .scl_speed_hz = 400000,
        };
        esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_dev);
        if (err != ESP_OK) return err;
    }
    if (!enable) return write_reg(0x08, 0);   /* gyro and accelerometer off */
    uint8_t id;
    esp_err_t err = read_regs(0, &id, 1);
    if (err != ESP_OK) return err;
    if (id != 5) return ESP_ERR_NOT_FOUND;
    /* Reset also clears a previous firmware's FIFO/interrupt configuration. */
    if ((err = write_reg(0x60, 0xb0)) != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(20));
    uint8_t result;
    if ((err = read_regs(0x4d, &result, 1)) != ESP_OK) return err;
    if (result != 0x80) return ESP_ERR_INVALID_RESPONSE;
    if ((err = write_reg(0x02, 0x40)) != ESP_OK) return err;
    if ((err = write_reg(0x03, 0x0d)) != ESP_OK) return err;
    /* Disable data-ready interrupt routing: this version polls status. */
    return write_reg(0x08, 0x21);
}

esp_err_t muse_qmi8658_read(muse_motion_sample_t *out)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    uint8_t status, data[6];
    esp_err_t err = read_regs(0x2e, &status, 1);
    if (err != ESP_OK) return err;
    if (!(status & 1)) return ESP_ERR_NOT_FINISHED;
    if ((err = read_regs(0x35, data, sizeof(data))) != ESP_OK) return err;
    int16_t *axes[] = { &out->x, &out->y, &out->z };
    for (int i = 0; i < 3; i++) {
        int16_t raw = (int16_t)((uint16_t)data[2*i] | (uint16_t)data[2*i+1] << 8);
        *axes[i] = (int32_t)raw * 1000 / 16384;
    }
    return ESP_OK;
}

#endif

#if CONFIG_MUSE_ROTATE175
/*
 * v41 6-axis mode. Register values from Waveshare's SensorLib
 * (repo/examples/arduino/libraries/SensorLib/src/SensorQMI8658.hpp):
 * CTRL2 aFS/aODR, CTRL3 gFS/gODR, CTRL5 LPF, CTRL7 aEN|gEN with bit5
 * disabling data-ready interrupt routing (polled, as above). In 6DOF
 * mode the output rate derives from the gyro ODR (112.1 Hz here); the
 * rotation timer polls at 40 Hz and uses real dt, so repeats/skips are
 * harmless. Accel +/-4 g (a shake must not saturate at 2 g), gyro
 * +/-1024 dps.
 */
static esp_err_t probe_addr(i2c_master_bus_handle_t bus, uint8_t addr)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr, .scl_speed_hz = 400000,
    };
    i2c_master_dev_handle_t dev;
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev);
    if (err != ESP_OK) return err;
    uint8_t reg = 0, id = 0;
    err = i2c_master_transmit_receive(dev, &reg, 1, &id, 1, 20);
    if (err != ESP_OK || id != 5) {
        i2c_master_bus_rm_device(dev);
        return err != ESP_OK ? err : ESP_ERR_NOT_FOUND;
    }
    s_dev = dev;
    return ESP_OK;
}

esp_err_t muse_qmi8658_enable6(i2c_master_bus_handle_t bus, bool enable)
{
    if (!s_dev) {
        if (!enable) return ESP_OK;
        esp_err_t err = probe_addr(bus, 0x6b);
        if (err != ESP_OK) err = probe_addr(bus, 0x6a);
        if (err != ESP_OK) return err;
    }
    if (!enable) return write_reg(0x08, 0);   /* gyro and accelerometer off */
    uint8_t id;
    esp_err_t err = read_regs(0, &id, 1);
    if (err != ESP_OK) return err;
    if (id != 5) return ESP_ERR_NOT_FOUND;
    if ((err = write_reg(0x60, 0xb0)) != ESP_OK) return err;   /* reset */
    vTaskDelay(pdMS_TO_TICKS(20));
    uint8_t result;
    if ((err = read_regs(0x4d, &result, 1)) != ESP_OK) return err;
    if (result != 0x80) return ESP_ERR_INVALID_RESPONSE;
    if ((err = write_reg(0x02, 0x40)) != ESP_OK) return err;   /* CTRL1: auto-increment */
    if ((err = write_reg(0x03, 0x17)) != ESP_OK) return err;   /* CTRL2: +/-4 g, 62.5 Hz */
    if ((err = write_reg(0x04, 0x66)) != ESP_OK) return err;   /* CTRL3: +/-1024 dps, 112.1 Hz */
    if ((err = write_reg(0x06, 0x55)) != ESP_OK) return err;   /* CTRL5: LPF mode 2, accel+gyro on */
    return write_reg(0x08, 0x23);                              /* CTRL7: aEN|gEN, no DRDY routing */
}

esp_err_t muse_qmi8658_read6(muse_imu6_sample_t *out)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    uint8_t status, data[12];
    esp_err_t err = read_regs(0x2e, &status, 1);
    if (err != ESP_OK) return err;
    if (!(status & 0x03)) return ESP_ERR_NOT_FINISHED;
    if ((err = read_regs(0x35, data, sizeof(data))) != ESP_OK) return err;
    int16_t raw[6];
    for (int i = 0; i < 6; i++) {
        raw[i] = (int16_t)((uint16_t)data[2 * i] | (uint16_t)data[2 * i + 1] << 8);
    }
    out->ax = (int32_t)raw[0] * 4000 / 32768;
    out->ay = (int32_t)raw[1] * 4000 / 32768;
    out->az = (int32_t)raw[2] * 4000 / 32768;
    out->gx = raw[3] / 32;   /* 1024 dps / 32768 */
    out->gy = raw[4] / 32;
    out->gz = raw[5] / 32;
    return ESP_OK;
}
#endif
