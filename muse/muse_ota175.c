/* 1.11 LAN OTA (see muse_ota175.h). Plain HTTP on the home LAN only:
 * the URL is built from the HA host already stored for the printer
 * page, never from the network. Image integrity is esp_ota_end()'s
 * SHA-256 check plus the bootloader rollback safety net. */
#include "muse_ota175.h"
#include "muse_bambu175.h"

#include <string.h>
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

static const char *TAG = "ota175";
static volatile bool s_busy;
static char s_status[64] = "";

bool muse_ota175_busy(void) { return s_busy; }
const char *muse_ota175_status(void) { return s_status; }

static void set_status(const char *s)
{
    strlcpy(s_status, s, sizeof(s_status));
    ESP_LOGI(TAG, "%s", s);
}

static void ota_task(void *arg)
{
    (void)arg;
    char host[64];
    muse_bambu175_host(host, sizeof(host));
    char url[160];
    /* 1.16: fixed name, overwritten per release, deleted after upgrading. */
    snprintf(url, sizeof(url), "http://%s/local/muse175/update.bin", host);
    ESP_LOGI(TAG, "fetching %s", url);
    set_status("\xe4\xb8\x8b\xe8\xbd\xbd\xe4\xb8\xad");   /* 下载中 */

    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (!target) {
        set_status("\xe6\x97\xa0\xe5\x8d\x87\xe7\xba\xa7\xe6\xa7\xbd");   /* 无升级槽 */
        s_busy = false;
        vTaskDelete(NULL);
        return;
    }
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 15000,
        .buffer_size = 4096,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    esp_err_t err = http ? esp_http_client_open(http, 0) : ESP_FAIL;
    int64_t total = -1;
    if (err == ESP_OK) {
        total = esp_http_client_fetch_headers(http);
        int status = esp_http_client_get_status_code(http);
        if (status != 200) {
            ESP_LOGW(TAG, "HTTP %d from %s", status, url);
            err = ESP_FAIL;
        }
    }
    if (err != ESP_OK || total <= 0 || total > (int64_t)target->size) {
        ESP_LOGW(TAG, "fetch failed err=%s total=%lld slot=%u",
                 esp_err_to_name(err), (long long)total, (unsigned)target->size);
        if (http) esp_http_client_cleanup(http);
        set_status("\xe4\xb8\x8b\xe8\xbd\xbd\xe5\xa4\xb1\xe8\xb4\xa5");   /* 下载失败 */
        s_busy = false;
        vTaskDelete(NULL);
        return;
    }
    esp_ota_handle_t ota = 0;
    err = esp_ota_begin(target, (size_t)total, &ota);
    char *buf = malloc(4096);
    int64_t done = 0;
    int64_t last_progress_us = esp_timer_get_time();
    int64_t start_us = last_progress_us;
    const char *fail_reason = NULL;
    while (err == ESP_OK && buf && done < total) {
        int n = esp_http_client_read(http, buf, 4096);
        int64_t now = esp_timer_get_time();
        if (n < 0) { err = ESP_FAIL; fail_reason = "\xe4\xb8\x8b\xe8\xbd\xbd\xe4\xb8\xad\xe6\x96\xad"; break; }
        if (n == 0) {
            /* read timed out with no data: retry until 20 s of silence */
            if (now - last_progress_us > 20000000) {
                err = ESP_ERR_TIMEOUT;
                fail_reason = "\xe4\xb8\x8b\xe8\xbd\xbd\xe8\xb6\x85\xe6\x97\xb6";
                break;
            }
            continue;
        }
        err = esp_ota_write(ota, buf, n);
        if (err != ESP_OK) { fail_reason = "\xe5\x86\x99\xe5\x85\xa5\xe5\xa4\xb1\xe8\xb4\x9f"; break; }
        done += n;
        last_progress_us = now;
        if (now - start_us > 600000000) {   /* 10 min hard cap */
            err = ESP_ERR_TIMEOUT;
            fail_reason = "\xe4\xb8\x8b\xe8\xbd\xbd\xe8\xb6\x85\xe6\x97\xb6";
            break;
        }
        if ((done & 0xFFFF) < 4096 || done == total) {
            char pct[64];
            snprintf(pct, sizeof(pct),
                     "\xe4\xb8\x8b\xe8\xbd\xbd\xe4\xb8\xad %d%%",
                     (int)(done * 100 / total));
            set_status(pct);
        }
    }
    if (err == ESP_OK && done < total && !fail_reason)
        fail_reason = "\xe4\xb8\x8b\xe8\xbd\xbd\xe4\xb8\xad\xe6\x96\xad";
    free(buf);
    esp_http_client_cleanup(http);
    if (err == ESP_OK && done == total) {
        set_status("\xe6\xa0\xa1\xe9\xaa\x8c\xe4\xb8\xad");   /* 校验中 */
        err = esp_ota_end(ota);
        if (err != ESP_OK) fail_reason = "\xe6\xa0\xa1\xe9\xaa\x8c\xe5\xa4\xb1\xe8\xb4\x9f";
    }
    else if (ota) esp_ota_abort(ota);
    if (err == ESP_OK) err = esp_ota_set_boot_partition(target);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "OTA failed: %s (done %lld/%lld)",
                 esp_err_to_name(err), (long long)done, (long long)total);
        set_status("\xe5\x8d\x87\xe7\xba\xa7\xe5\xa4\xb1\xe8\xb4\xa5");   /* 升级失败 */
        s_busy = false;
        vTaskDelete(NULL);
        return;
    }
    set_status("\xe9\x87\x8d\xe5\x90\xaf\xe4\xb8\xad");   /* 重启中 */
    ESP_LOGI(TAG, "OTA ok, %lld bytes -> %s, restarting",
             (long long)total, target->label);
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
}

bool muse_ota175_start(void)
{
    if (s_busy) return false;
    char host[64];
    muse_bambu175_host(host, sizeof(host));
    if (!host[0]) {
        set_status("\xe6\x9c\xaa\xe9\x85\x8d\xe7\xbd\xaeHA");   /* 未配置HA */
        return false;
    }
    s_busy = true;
    /* Internal-RAM stack (default): flash writes stall the cache. */
    if (xTaskCreate(ota_task, "ota175", 8192, NULL, 5, NULL) != pdPASS) {
        s_busy = false;
        set_status("\xe5\x90\xaf\xe5\x8a\xa8\xe5\xa4\xb1\xe8\xb4\xa5");   /* 启动失败 */
        return false;
    }
    return true;
}
