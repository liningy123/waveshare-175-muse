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

/*
 * v41 rotation + dizzy. Axis mapping from Waveshare's own 1.75 example
 * (repo/examples/esp-idf/04_Immersive_block: move_x=-accelY,
 * move_y=accelX): screen gravity g=(-ay, ax) mg with x right, y down,
 * +Z out of the face. Device angle theta (clockwise from upright) is
 * atan2(-ay, ax); the picture counter-rotates by phi=-theta. Gyro Z is
 * counter-clockwise positive seen from the face, so d(theta)/dt=-gz.
 * If a hardware test shows the picture turning the wrong way, flip
 * THETA_SIGN (and the gyro sign follows it) -- one place.
 */
#include "muse_rotate175.h"

#include <math.h>
#include <stdatomic.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "nvs.h"

#include "boards/muse_lcd_bands.h"
#include "muse_board.h"
#include "muse_state.h"
#include "muse_ui.h"
#if CONFIG_MUSE_LINGTTS175
#include "muse_lingtts175.h"
#endif
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
#include "muse_call.h"
#endif

static const char *TAG = "rotate175";

#define THETA_SIGN 1.0f
#define SAMPLE_MS 16            /* v59: ~62 Hz sampling (QMI8658 accel ODR 62.5 Hz is the cap) */
#define INVALIDATE_MS 16        /* v62: emit at sample rate; the TE present scheduler paces
                                 * presents to the measured gear (1 TE period when the
                                 * frame service fits, else 2/3) and snapshots phi at
                                 * present time, merging emissions between presents */
#define FLAT_ENTER_MG 320       /* in-plane gravity below: lying flat, hold */
#define FLAT_EXIT_MG 450
#define SNAP_DEG 1.2f           /* settle onto a cardinal angle inside this */
#define SNAP_RELEASE_DEG 3.0f
#define MAGNET_RANGE_DEG 10.0f  /* v48 magnetic well around each cardinal */
#define MAGNET_FULL_DPS 25.0f   /* magnet at full strength turning slower */
#define MAGNET_OFF_DPS 70.0f    /* ...and gone by here: fast spins stay free */
#define DIZZY_GYRO_DPS 380      /* shake: angular speed AND accel excursion */
#define DIZZY_ACC_HI_MG 1550
#define DIZZY_ACC_LO_MG 550
#define DIZZY_WINDOW_MS 120     /* the two thresholds within this window */
#define DIZZY_SHOW_MS 4000   /* 1.29: the whole timeline -- startle, accelerating
                              * spiral sway, sitting dazed, head shake, pop up */
#define DIZZY_COOLDOWN_MS 4600  /* from the trigger: 0.6 s of calm after the show
                                 * before another shake can start it again */
#define DIZZY_BOOT_SHIELD_MS 6000  /* v54: no dizzy while being picked up at boot */

static bool s_enabled = true;   /* NVS "on", default on (ning asked for it) */
static muse_rotate175_mode_t s_mode = MUSE_ROTATE175_360;
static bool s_loaded;
static bool s_imu_on;
static bool s_imu_failed;

static float s_theta;           /* fused device angle, degrees, unwrapped */
static float s_phi;             /* picture angle on show, degrees, unwrapped */
static float s_gyro_bias;       /* gz bias, dps, learned while still */
static bool s_seeded;
static bool s_flat;
static float s_snap_theta;      /* cardinal theta snapped to, or NAN */
static int64_t s_last_us;
static int64_t s_last_invalidate_us;
static float s_invalidated_phi;
static int64_t s_phi_moved_us;   /* v56: last visible phi move (settle redraw) */
static int s_settle_tries = 3;   /* 1.06: settle refresh retries left */
static int64_t s_gyro_hot_us, s_acc_hot_us;
static int64_t s_dizzy_until_us, s_dizzy_cooldown_us;
static int64_t s_log_us;
static int64_t s_init_us;
static bool s_dizzy_armed;   /* set once a calm sample is seen after the shield */

static atomic_int s_phi_mdeg;
static atomic_bool s_dizzy;
static _Atomic int64_t s_dizzy_start_pub_us;  /* 1.29: timeline start, for progress */
static atomic_bool s_touch_down;

void muse_rotate175_set_touch(bool down) { atomic_store(&s_touch_down, down); }
bool muse_rotate175_touch_down(void) { return atomic_load(&s_touch_down); }

static float wrap180(float a)
{
    while (a > 180.0f) a -= 360.0f;
    while (a <= -180.0f) a += 360.0f;
    return a;
}

/* a moved by whole turns to sit nearest ref (continuous unwrapping). */
static float near(float a, float ref)
{
    return ref + wrap180(a - ref);
}

static void publish_phi(void)
{
    atomic_store(&s_phi_mdeg, (int32_t)lroundf(wrap180(s_phi) * 1000.0f));
}

int32_t muse_rotate175_phi_mdeg(void)
{
    return atomic_load(&s_phi_mdeg);
}

bool muse_rotate175_active(void)
{
    int32_t m = muse_rotate175_phi_mdeg();
    return m > 50 || m < -50;
}

bool muse_rotate175_dizzy(void)
{
    return atomic_load(&s_dizzy);
}

float muse_rotate175_dizzy_progress(void)
{
    int64_t start = atomic_load(&s_dizzy_start_pub_us);
    if (!start) return 0.0f;
    float p = (float)(esp_timer_get_time() - start) / (DIZZY_SHOW_MS * 1000.0f);
    if (p <= 0.0f) p = 0.001f;   /* just triggered: on show, never read as idle */
    return p > 1.0f ? 1.0f : p;
}

static void dizzy_clear(void)
{
    atomic_store(&s_dizzy, false);
    atomic_store(&s_dizzy_start_pub_us, 0);
}

static void nvs_load(void)
{
    if (s_loaded) return;
    s_loaded = true;
    nvs_handle_t h;
    if (nvs_open("rotate175", NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v;
    if (nvs_get_u8(h, "on", &v) == ESP_OK) s_enabled = v != 0;
    if (nvs_get_u8(h, "mode", &v) == ESP_OK && v <= MUSE_ROTATE175_180) {
        s_mode = (muse_rotate175_mode_t)v;
    }
    nvs_close(h);
}

static void nvs_save(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open("rotate175", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, v);
    nvs_commit(h);
    nvs_close(h);
}

bool muse_rotate175_enabled(void)
{
    nvs_load();
    return s_enabled;
}

void muse_rotate175_set_enabled(bool on)
{
    nvs_load();
    s_enabled = on;
    nvs_save("on", on ? 1 : 0);
    if (!on) dizzy_clear();
    ESP_LOGI(TAG, "rotation %s", on ? "on" : "off (picture back to 0, IMU off)");
}

muse_rotate175_mode_t muse_rotate175_mode(void)
{
    nvs_load();
    return s_mode;
}

void muse_rotate175_set_mode(muse_rotate175_mode_t mode)
{
    nvs_load();
    s_mode = mode;
    nvs_save("mode", (uint8_t)mode);
    ESP_LOGI(TAG, "rotation mode %s",
             mode == MUSE_ROTATE175_360 ? "360 continuous" :
             mode == MUSE_ROTATE175_90 ? "fixed 90" : "fixed 180");
}

static bool imu_set(bool on)
{
    if (on == s_imu_on) return true;
    if (!muse_board->imu6_enable) return false;
    esp_err_t err = muse_board->imu6_enable(on);
    if (err != ESP_OK) {
        if (!s_imu_failed) {
            s_imu_failed = true;
            ESP_LOGW(TAG, "QMI8658 %s failed (%s): rotation/dizzy unavailable",
                     on ? "enable" : "disable", esp_err_to_name(err));
        }
        return false;
    }
    s_imu_on = on;
    if (on) s_imu_failed = false;
    return true;
}

static void invalidate_all(void)
{
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    lv_obj_invalidate(lv_layer_sys());
}

/* v59 render-once: an angle-only change re-samples the cached whole
 * frame (muse_lcd_bands_rotate_refresh) instead of invalidating LVGL
 * for a full scene re-rasterise every frame -- that redraw, not the
 * sampler, was the rotation lag's first stage. Only when no valid
 * cache exists (partial flush / give-up / direct write since the
 * last whole frame) does one real full redraw happen, and its flush
 * re-establishes the cache. Content changes still invalidate as
 * before (dizzy, wake re-seed, LVGL's own redraws). */
static void angle_refresh(void)
{
    if (!muse_lcd_bands_rotate_refresh()) {
        invalidate_all();
    }
}

/* Spring phi toward target; refresh the angle when it has visibly moved. */
static void drive_phi(float target, float dt, int64_t now)
{
    float err = near(target, s_phi) - s_phi;
    float step = err * (1.0f - expf(-dt / 0.060f));   /* tau 60 ms: silky, no hand-shake */
    float cap = 720.0f * dt;
    if (step > cap) step = cap;
    if (step < -cap) step = -cap;
    if (fabsf(err) < 0.02f) step = err;                /* land exactly (cardinal fast path) */
    s_phi += step;
    publish_phi();
    if (fabsf(s_phi - s_invalidated_phi) > 0.12f &&
        now - s_last_invalidate_us >= INVALIDATE_MS * 1000) {
        s_last_invalidate_us = now;
        s_invalidated_phi = s_phi;
        s_phi_moved_us = now;
        s_settle_tries = 0;
        angle_refresh();
    }
    /* v56: fast turning draws nearest-neighbour (smoothness first);
     * once phi has been still ~180 ms, one extra refresh lets the
     * panel path use its slow/settled edge-bilinear tier. v59: that
     * settle refresh is also the guarantee that the final angle is
     * shown even if the last moving tick merged, was suppressed
     * behind a content frame, or dropped on a full queue. */
    /* 1.06: retry the settle refresh (180/450/800 ms): one shot could
     * be silently dropped (full queue / stale rot frame / TE window)
     * leaving the fast-turn nearest-neighbour frame on show -- thin
     * 20 px strokes broken into mosaic on a static card/settings/
     * clock. Retries re-sample the rotcache in the smooth tier. */
    static const int64_t settle_at_us[3] = { 180000, 450000, 800000 };
    if (s_settle_tries < 3 && fabsf(s_phi) > 0.05f &&
        now - s_phi_moved_us > settle_at_us[s_settle_tries]) {
        s_settle_tries++;
        s_last_invalidate_us = now;
        s_invalidated_phi = s_phi;
        angle_refresh();
    }
}

static bool dizzy_allowed(void)
{
    if (muse_state_asleep()) return false;   /* v42: no dizzy over the screen-off clock */
    if (!muse_ui_face_active()) return false;
    muse_mode_t mode = muse_state_mode(NULL);
    if (mode == MUSE_MODE_SPEAKING || mode == MUSE_MODE_LISTENING) return false;
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
    if (muse_call_active()) return false;
#endif
#if CONFIG_MUSE_LINGTTS175
    if (muse_lingtts175_speaking()) return false;
#endif
    return true;
}

static void tick(lv_timer_t *timer)
{
    (void)timer;
    int64_t now = esp_timer_get_time();
    float dt = s_last_us ? (float)(now - s_last_us) / 1e6f : SAMPLE_MS / 1000.0f;
    bool gap = dt > 0.300f;    /* slept / LVGL held: re-seed, never spin up */
    s_last_us = now;
    if (dt > 0.100f) dt = 0.100f;

    /* v49 (ning reversed v46): the watch face follows the same
     * rotation mode as the character -- 360 continuous, fixed 90,
     * fixed 180. While the screen-off clock shows, the IMU keeps
     * running so the face turns with the board; true dark sleep
     * (clock expired/off) still rests it. */
    bool clock_showing = false;
#if CONFIG_MUSE_BAMBU175
    clock_showing = muse_ui_clock175_showing();
#endif
    bool want_imu = s_enabled && (!muse_state_asleep() || clock_showing);
    if (!want_imu) {
        imu_set(false);
        dizzy_clear();
        if (!s_enabled) drive_phi(0.0f, dt, now);   /* spring home, no IMU needed */
        return;
    }
    if (!imu_set(true)) {
        drive_phi(s_mode == MUSE_ROTATE175_90 ? 90.0f :
                  s_mode == MUSE_ROTATE175_180 ? 180.0f : 0.0f, dt, now);
        return;
    }

    muse_imu6_sample_t s;
    esp_err_t err = muse_board->imu6_read(&s);
    if (err == ESP_ERR_NOT_FINISHED) return;        /* no new sample yet */
    if (err != ESP_OK) {
        imu_set(false);
        return;
    }

    float ax = s.ax, ay = s.ay, az = s.az;
    float acc_mag = sqrtf(ax * ax + ay * ay + az * az);
    float in_plane = sqrtf(ax * ax + ay * ay);
    float gyro_mag = sqrtf((float)s.gx * s.gx + (float)s.gy * s.gy + (float)s.gz * s.gz);

    /* --- shake to dizzy: angular speed AND accel excursion together ---
     * v54 boot shield: handling the board while it boots (v53 log:
     * dizzy at 3.5 s, gyro 561) must not trigger. No trigger for the
     * first seconds after init, and none until one calm sample has
     * armed it; hot timestamps are cleared meanwhile so nothing
     * fires late the moment the shield lifts. */
    if (!s_dizzy_armed) {
        s_gyro_hot_us = 0;
        s_acc_hot_us = 0;
        if (now - s_init_us > DIZZY_BOOT_SHIELD_MS * 1000 &&
            gyro_mag < 80.0f && acc_mag > 800.0f && acc_mag < 1200.0f) {
            s_dizzy_armed = true;
        }
    }
    if (gyro_mag > DIZZY_GYRO_DPS) s_gyro_hot_us = now;
    if (acc_mag > DIZZY_ACC_HI_MG || acc_mag < DIZZY_ACC_LO_MG) s_acc_hot_us = now;
    if (now < s_dizzy_until_us) {
        atomic_store(&s_dizzy, true);
    } else {
        dizzy_clear();
        if (now >= s_dizzy_cooldown_us &&
            now - s_gyro_hot_us < DIZZY_WINDOW_MS * 1000 &&
            now - s_acc_hot_us < DIZZY_WINDOW_MS * 1000 &&
            s_dizzy_armed && dizzy_allowed()) {
            atomic_store(&s_dizzy_start_pub_us, now);
            s_dizzy_until_us = now + DIZZY_SHOW_MS * 1000;
            s_dizzy_cooldown_us = now + DIZZY_COOLDOWN_MS * 1000;
            atomic_store(&s_dizzy, true);
            ESP_LOGI(TAG, "dizzy! gyro %d dps accel %d mg (thresholds %d dps, >%d/<%d mg)",
                     (int)gyro_mag, (int)acc_mag, DIZZY_GYRO_DPS,
                     DIZZY_ACC_HI_MG, DIZZY_ACC_LO_MG);
            invalidate_all();
        }
    }

    /* v58 sprang the picture upright while Settings was open so
     * partial flushes flowed; ning hardware-tested v59 and rejected
     * that feel (v60): Settings now opens and scrolls at whatever
     * angle the board is held, following gravity like every other
     * page (render-once carries the angle frames; content frames at
     * phi!=0 still take the full-frame path). While a finger is
     * down phi freezes wherever it is, so gestures keep one rigid
     * touch mapping and submenu taps land. */
    /* 1.06: while touching, frames present nearest-neighbour; on
     * release phi may not move again, so without this the nearest
     * frame (broken thin strokes) stayed indefinitely (settings
     * scroll). Arm the settle retries from the release moment. */
    {
        static bool was_touch_down;
        bool td = atomic_load(&s_touch_down);
        if (was_touch_down && !td) {
            s_phi_moved_us = now;
            s_settle_tries = 0;
        }
        was_touch_down = td;
        if (td) {
            /* Still drive the settle clock? No: phi is frozen and
             * the finger owns the screen; retries start at release. */
            return;   /* frozen under the finger; dizzy above still runs */
        }
    }
    if (s_mode != MUSE_ROTATE175_360) {
        drive_phi(s_mode == MUSE_ROTATE175_90 ? 90.0f : 180.0f, dt, now);
        return;
    }

    /* --- 360 fusion --- */
    if (s_flat) {
        if (in_plane > FLAT_EXIT_MG) s_flat = false;
    } else if (in_plane < FLAT_ENTER_MG) {
        s_flat = true;          /* lying flat: hold the last direction */
    }

    float theta_acc = THETA_SIGN * atan2f(-ay, ax) * 180.0f / (float)M_PI;
    bool gravity_ok = !s_flat && in_plane > FLAT_ENTER_MG &&
                      acc_mag > 750.0f && acc_mag < 1250.0f;

    if (!s_seeded || gap) {
        if (gravity_ok) {
            s_theta = theta_acc;
            s_seeded = true;
            s_snap_theta = NAN;
            s_phi = near(-s_theta, s_phi);
            if (gap) {          /* wake: already upright, no spin animation */
                s_invalidated_phi = s_phi;
                publish_phi();
                invalidate_all();
            }
        }
        if (!s_seeded) return;
    } else if (!s_flat) {
        /* Gyro predicts, gravity corrects (complementary, tau 250 ms). */
        s_theta += THETA_SIGN * -(s.gz - s_gyro_bias) * dt;
        if (gravity_ok) {
            float k = dt / (dt + 0.250f);
            s_theta += wrap180(theta_acc - s_theta) * k;
            if (gyro_mag < 5.0f) {   /* still: learn the Z bias slowly */
                s_gyro_bias += (s.gz - s_gyro_bias) * 0.002f;
            }
        }
    }

    /* Cardinal snap: crisp exact-90 sampling at rest, hysteresis out. */
    float cardinal = roundf(s_theta / 90.0f) * 90.0f;
    if (isnan(s_snap_theta)) {
        if (!s_flat && fabsf(wrap180(s_theta - cardinal)) < SNAP_DEG &&
            fabsf(s.gz - s_gyro_bias) < 15.0f) {
            s_snap_theta = cardinal;
        }
    } else if (fabsf(wrap180(s_theta - s_snap_theta)) > SNAP_RELEASE_DEG) {
        s_snap_theta = NAN;
    }
    float theta_show = isnan(s_snap_theta) ? s_theta : s_snap_theta;
    /* v48 (ning picked preview 1, magnetic snap): a soft magnetic
     * well around each cardinal, on top of the exact snap above.
     * Inside MAGNET_RANGE_DEG the shown angle is pulled toward the
     * cardinal along a power curve (shown offset = range*(d/range)
     * ^1.9, max pull ~2.3 degrees near d=5), so slowly turning
     * through upright/sideways the picture eases in, holds a beat
     * on the cardinal, then releases -- no jump anywhere: the curve
     * meets the identity at the range edge and the cardinal. The
     * magnet fades out with turning speed, so a deliberate spin
     * never feels sticky. Hysteresis is inherent: entering and
     * leaving follow the same continuous curve. */
    if (isnan(s_snap_theta) && !s_flat) {
        float d = wrap180(s_theta - cardinal);
        float ad = fabsf(d);
        float speed = fabsf(s.gz - s_gyro_bias);
        if (ad < MAGNET_RANGE_DEG && speed < MAGNET_OFF_DPS) {
            float m = (MAGNET_OFF_DPS - speed) /
                      (MAGNET_OFF_DPS - MAGNET_FULL_DPS);
            if (m > 1.0f) m = 1.0f;
            m = m * m * (3.0f - 2.0f * m);   /* smoothstep gate */
            float well = MAGNET_RANGE_DEG *
                         powf(ad / MAGNET_RANGE_DEG, 1.9f);
            if (d < 0) well = -well;
            theta_show = s_theta - m * (d - well);
        }
    }
    drive_phi(-theta_show, dt, now);

    if (now - s_log_us > 5000000) {   /* calibration line for hardware test */
        s_log_us = now;
        ESP_LOGI(TAG, "acc mg [%d %d %d] gyro dps [%d %d %d] theta %.1f phi %.1f flat %d",
                 s.ax, s.ay, s.az, s.gx, s.gy, s.gz,
                 (double)wrap180(s_theta), (double)wrap180(s_phi), s_flat ? 1 : 0);
    }
}

void muse_rotate175_init(void)
{
    nvs_load();
    s_init_us = esp_timer_get_time();
    s_snap_theta = NAN;
    if (!muse_board->imu6_enable || !muse_board->imu6_read) {
        ESP_LOGW(TAG, "board has no QMI8658 hooks: rotation unavailable");
        return;
    }
    lv_timer_create(tick, SAMPLE_MS, NULL);
    ESP_LOGI(TAG, "1.08 rotation %s, mode %s (QMI8658 16ms sampling, TE present scheduler measured gear 1/2/3 TE periods never abort mid-frame, render-once cached-frame rotate-refresh, Boot/power/speaker icons fixed to keys, Wi-Fi left battery right with Hey Muse mic between them when on, clock follows rotation mode, magnetic cardinal well, motion-nearest/settled-bilinear rotation sampling, dizzy boot shield, CJK font, settings follows rotation no upright spring, touch-frozen phi)",
             s_enabled ? "on" : "off",
             s_mode == MUSE_ROTATE175_360 ? "360" :
             s_mode == MUSE_ROTATE175_90 ? "90" : "180");
}
