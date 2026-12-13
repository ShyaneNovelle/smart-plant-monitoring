#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "secrets.h"
#include "sensors.h"
#include "monitoring.h"
#include "notifications.h"

static const char *TAG = "MAIN_APP";

#define WIFI_CONNECTED_BIT  BIT0
#define SAMPLE_PERIOD_MS    5000

static EventGroupHandle_t s_wifi_event_group;
static QueueHandle_t s_sensor_queue;
static QueueHandle_t s_alert_queue;

/* ---------- Wi-Fi Event Handler (Auto-Reconnect per T5) ---------- */
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data) {
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        ESP_LOGW(TAG, "Wi-Fi lost! Local sensing continues; attempting reconnect...");
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Wi-Fi connected, IP: " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init_sta(void) {
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t wifi_config = {0};
    strncpy((char *)wifi_config.sta.ssid, WIFI_SSID, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, WIFI_PASS, sizeof(wifi_config.sta.password) - 1);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void time_sync_init(void) {
    setenv("TZ", "PST-8", 1); /* Philippine Standard Time (UTC+8) */
    tzset();
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    esp_sntp_init();
}

static void wait_for_sntp_sync(int max_wait_ms) {
    time_t now = 0;
    struct tm timeinfo = {0};
    int waited = 0;

    while (waited < max_wait_ms) {
        time(&now);
        localtime_r(&now, &timeinfo);
        if (timeinfo.tm_year >= (2025 - 1900)) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
        waited += 250;
    }
}

static void get_formatted_time(char *buf, size_t len) {
    time_t now = 0;
    struct tm timeinfo = {0};
    time(&now);
    localtime_r(&now, &timeinfo);
    if (timeinfo.tm_year < (2025 - 1900)) {
        snprintf(buf, len, "UPTIME_%llds", (long long)(esp_timer_get_time() / 1000000LL));
    } else {
        strftime(buf, len, "%Y-%m-%d %H:%M:%S PST", &timeinfo);
    }
}

/* ---------- Task 1: Periodic Sensor Acquisition (Priority 5) ---------- */
static void sensor_task(void *pvParameters) {
    (void)pvParameters;
    TickType_t last_wake = xTaskGetTickCount();
    sensor_reading_t reading;

    while (1) {
        esp_err_t err = sensors_read_all(&reading);
        if (err == ESP_OK && reading.valid) {
            ESP_LOGI("SENSOR_TASK", "Temp=%.1f C | Hum=%.1f%% | Moisture=%.1f%% (Raw=%d)",
                     reading.temperature_c, reading.humidity_pct,
                     reading.moisture_pct, reading.raw_adc);
            if (xQueueSend(s_sensor_queue, &reading, pdMS_TO_TICKS(100)) != pdTRUE) {
                ESP_LOGW("SENSOR_TASK", "Sensor queue full, dropping sample");
            }
        } else {
            ESP_LOGE("SENSOR_TASK", "Invalid sensor sample rejected (err=%s)", esp_err_to_name(err));
        }

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
    }
}

/* ---------- Task 2: Threshold & State Monitoring (Priority 4) ---------- */
static void monitoring_task(void *pvParameters) {
    (void)pvParameters;
    monitor_ctx_t ctx;
    monitoring_init(&ctx);

    const int64_t cooldown_sec = DEMO_MODE ? 15 : 900; /* 15s demo vs 15m policy */
    sensor_reading_t reading;
    alert_event_t event;
    char ts_buf[32];

    while (1) {
        if (xQueueReceive(s_sensor_queue, &reading, portMAX_DELAY) == pdTRUE) {
            get_formatted_time(ts_buf, sizeof(ts_buf));
            int64_t now_sec = esp_timer_get_time() / 1000000LL;

            bool trigger = monitoring_process_sample(
                &ctx,
                reading.temperature_c,
                reading.humidity_pct,
                reading.moisture_pct,
                reading.raw_adc,
                now_sec,
                cooldown_sec,
                ts_buf,
                &event
            );

            ESP_LOGI("MONITOR_TASK", "State=%s (streak=%d/%d) | Notify=%s",
                     monitoring_state_to_str(ctx.confirmed_state),
                     ctx.candidate_streak, CONFIRMATION_COUNT,
                     trigger ? "YES" : "NO");

            if (trigger) {
                if (xQueueSend(s_alert_queue, &event, pdMS_TO_TICKS(200)) != pdTRUE) {
                    ESP_LOGW("MONITOR_TASK", "Alert queue full!");
                }
            }
        }
    }
}

/* ---------- Task 3: Network Notification Dispatcher (Priority 3) ---------- */
static void notification_task(void *pvParameters) {
    (void)pvParameters;
    alert_event_t event;

    while (1) {
        if (xQueueReceive(s_alert_queue, &event, portMAX_DELAY) == pdTRUE) {
            /* Block until Wi-Fi is available without stalling sensor_task */
            xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT,
                                pdFALSE, pdTRUE, portMAX_DELAY);

            /* Ensure SNTP clock is synced before mbedTLS X.509 certificate checks */
            wait_for_sntp_sync(5000);
            notify_dispatch_all(&event);
        }
    }
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(sensors_init());
    wifi_init_sta();
    time_sync_init();

    /* Brief wait for Wi-Fi + SNTP so initial samples carry real PST timestamps */
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT,
                                           pdFALSE, pdTRUE, pdMS_TO_TICKS(5000));
    if (bits & WIFI_CONNECTED_BIT) {
        wait_for_sntp_sync(3000);
    }

    s_sensor_queue = xQueueCreate(8, sizeof(sensor_reading_t));
    s_alert_queue  = xQueueCreate(4, sizeof(alert_event_t));

    /* Sized cleanly: notification_task gets 10240 bytes for mbedTLS handshakes */
    xTaskCreate(sensor_task,       "sensor_task",       4096,  NULL, 5, NULL);
    xTaskCreate(monitoring_task,   "monitoring_task",   4096,  NULL, 4, NULL);
    xTaskCreate(notification_task, "notification_task", 10240, NULL, 3, NULL);

    ESP_LOGI(TAG, "Smart Plant Monitoring System booted (DEMO_MODE=%d)", DEMO_MODE);
}