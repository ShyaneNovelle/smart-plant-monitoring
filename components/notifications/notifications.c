#include "notifications.h"
#include "secrets.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_tls.h"
#include "mbedtls/base64.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "NOTIFY";

/* ---------- Helper: HTTPS JSON POST with TLS Certificate Verification ---------- */
static esp_err_t https_post_json(const char *url, const char *json_payload, const char *service_name) {
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return ESP_ERR_NO_MEM;

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, json_payload, strlen(json_payload));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, "[%s] HTTP Status = %d", service_name, status);
        if (status < 200 || status >= 300) {
            err = ESP_FAIL;
        }
    } else {
        ESP_LOGE(TAG, "[%s] HTTP request failed: %s", service_name, esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return err;
}

/* ---------- 1. Telegram Bot API ---------- */
esp_err_t notify_send_telegram(const alert_event_t *ev) {
    char url[256];
    char payload[640];

    snprintf(url, sizeof(url), "https://api.telegram.org/bot%s/sendMessage", TELEGRAM_BOT_TOKEN);
    snprintf(payload, sizeof(payload),
             "{\"chat_id\":\"%s\",\"text\":"
             "\"[%s] Smart Plant Monitor\\n"
             "Status: %s (%s)\\n"
             "Soil Moisture: %.1f%% (Raw ADC: %d)\\n"
             "Temperature: %.1f C\\n"
             "Humidity: %.1f%%\\n"
             "Time: %s\"}",
             TELEGRAM_CHAT_ID,
             DEVICE_ID,
             monitoring_state_to_str(ev->state), ev->reason,
             ev->moisture_pct, ev->raw_adc,
             ev->temperature_c,
             ev->humidity_pct,
             ev->timestamp_str);

    return https_post_json(url, payload, "Telegram");
}

/* ---------- 2. Discord Webhook ---------- */
esp_err_t notify_send_discord(const alert_event_t *ev) {
    char payload[640];
    snprintf(payload, sizeof(payload),
             "{\"content\":"
             "\"**[%s] Smart Plant Monitor**\\n"
             "**Status:** %s (`%s`)\\n"
             "**Soil Moisture:** %.1f%% (Raw ADC: %d)\\n"
             "**Temperature:** %.1f C | **Humidity:** %.1f%%\\n"
             "**Timestamp:** %s\"}",
             DEVICE_ID,
             monitoring_state_to_str(ev->state), ev->reason,
             ev->moisture_pct, ev->raw_adc,
             ev->temperature_c, ev->humidity_pct,
             ev->timestamp_str);

    return https_post_json(DISCORD_WEBHOOK_URL, payload, "Discord");
}

/* ---------- 3. Gmail SMTP over Implicit TLS (Port 465) ---------- */
static bool smtp_cmd_expect(esp_tls_t *tls, const char *cmd, const char *expected_prefix) {
    if (cmd != NULL) {
        size_t len = strlen(cmd);
        size_t written = 0;
        while (written < len) {
            int ret = esp_tls_conn_write(tls, cmd + written, len - written);
            if (ret == ESP_TLS_ERR_SSL_WANT_WRITE || ret == ESP_TLS_ERR_SSL_WANT_READ) {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            if (ret <= 0) {
                ESP_LOGE(TAG, "[Gmail SMTP] Socket write failed");
                return false;
            }
            written += ret;
        }
    }

    /* Read SMTP response line-by-line until the final line (space after 3-digit code) */
    char line[256];
    while (1) {
        size_t idx = 0;
        while (idx < sizeof(line) - 1) {
            char c = 0;
            int r = esp_tls_conn_read(tls, &c, 1);
            if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            if (r <= 0) {
                ESP_LOGE(TAG, "[Gmail SMTP] Socket read failed or closed");
                return false;
            }
            line[idx++] = c;
            if (c == '\n') {
                break;
            }
        }
        line[idx] = '\0';

        /* Strip trailing CR/LF for clean log output */
        while (idx > 0 && (line[idx - 1] == '\r' || line[idx - 1] == '\n')) {
            line[--idx] = '\0';
        }

        /* Standard SMTP reply starts with 3 digits: '-' = more lines follow, ' ' = final line */
        if (idx >= 3 &&
            line[0] >= '0' && line[0] <= '9' &&
            line[1] >= '0' && line[1] <= '9' &&
            line[2] >= '0' && line[2] <= '9') {
            if (idx >= 4 && line[3] == '-') {
                continue; /* Drain multi-line continuation (e.g., 250-SIZE...) */
            }
            if (strncmp(line, expected_prefix, strlen(expected_prefix)) != 0) {
                ESP_LOGE(TAG, "[Gmail SMTP] Expected %s, got: %s", expected_prefix, line);
                return false;
            }
            return true;
        }
    }
}

esp_err_t notify_send_gmail(const alert_event_t *ev) {
    esp_tls_cfg_t cfg = {
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 12000,
    };

    esp_tls_t *tls = esp_tls_init();
    if (!tls) return ESP_ERR_NO_MEM;

    if (esp_tls_conn_new_sync("smtp.gmail.com", strlen("smtp.gmail.com"), 465, &cfg, tls) != 1) {
        ESP_LOGE(TAG, "[Gmail SMTP] TLS connection failed");
        esp_tls_conn_destroy(tls);
        return ESP_FAIL;
    }

    char b64_user[128] = {0};
    char b64_pass[128] = {0};
    size_t olen = 0;
    mbedtls_base64_encode((unsigned char *)b64_user, sizeof(b64_user), &olen,
                          (const unsigned char *)GMAIL_USER, strlen(GMAIL_USER));
    mbedtls_base64_encode((unsigned char *)b64_pass, sizeof(b64_pass), &olen,
                          (const unsigned char *)GMAIL_APP_PASS, strlen(GMAIL_APP_PASS));

    char line[256];
    char body[768];
    bool ok = false;

    do {
        if (!smtp_cmd_expect(tls, NULL, "220")) break;
        if (!smtp_cmd_expect(tls, "EHLO esp32-plant\r\n", "250")) break;
        if (!smtp_cmd_expect(tls, "AUTH LOGIN\r\n", "334")) break;

        snprintf(line, sizeof(line), "%s\r\n", b64_user);
        if (!smtp_cmd_expect(tls, line, "334")) break;

        snprintf(line, sizeof(line), "%s\r\n", b64_pass);
        if (!smtp_cmd_expect(tls, line, "235")) break;

        snprintf(line, sizeof(line), "MAIL FROM:<%s>\r\n", GMAIL_USER);
        if (!smtp_cmd_expect(tls, line, "250")) break;

        snprintf(line, sizeof(line), "RCPT TO:<%s>\r\n", GMAIL_RECIPIENT);
        if (!smtp_cmd_expect(tls, line, "250")) break;

        if (!smtp_cmd_expect(tls, "DATA\r\n", "354")) break;

        snprintf(body, sizeof(body),
                 "From: Smart Plant Monitor <%s>\r\n"
                 "To: <%s>\r\n"
                 "Subject: [%s] Plant Status: %s - %s\r\n"
                 "Content-Type: text/plain; charset=UTF-8\r\n\r\n"
                 "Device ID: %s\r\n"
                 "Condition: %s\r\n"
                 "Trigger Reason: %s\r\n"
                 "Soil Moisture Index: %.1f%% (Raw ADC: %d)\r\n"
                 "Ambient Temperature: %.1f C\r\n"
                 "Relative Humidity: %.1f%%\r\n"
                 "Measurement Time: %s\r\n"
                 "\r\n.\r\n",
                 GMAIL_USER, GMAIL_RECIPIENT,
                 DEVICE_ID, monitoring_state_to_str(ev->state), ev->reason,
                 DEVICE_ID,
                 monitoring_state_to_str(ev->state),
                 ev->reason,
                 ev->moisture_pct, ev->raw_adc,
                 ev->temperature_c,
                 ev->humidity_pct,
                 ev->timestamp_str);

        if (!smtp_cmd_expect(tls, body, "250")) break;
        smtp_cmd_expect(tls, "QUIT\r\n", "221");
        ok = true;
    } while (0);

    esp_tls_conn_destroy(tls);
    if (ok) {
        ESP_LOGI(TAG, "[Gmail SMTP] Email delivered to %s", GMAIL_RECIPIENT);
        return ESP_OK;
    }
    return ESP_FAIL;
}

/* ---------- Bounded Retry Wrapper (Satisfies T6) ---------- */
typedef esp_err_t (*send_fn_t)(const alert_event_t *);

static void send_with_retry(const char *name, send_fn_t fn, const alert_event_t *ev) {
    for (int attempt = 1; attempt <= 3; attempt++) {
        if (fn(ev) == ESP_OK) {
            return;
        }
        ESP_LOGW(TAG, "[%s] Attempt %d/3 failed; backing off...", name, attempt);
        vTaskDelay(pdMS_TO_TICKS(1500 * attempt));
    }
    ESP_LOGE(TAG, "[%s] Delivery failed after 3 bounded retries", name);
}

void notify_dispatch_all(const alert_event_t *ev) {
    ESP_LOGI(TAG, "Dispatching notifications for event: %s", ev->reason);
    send_with_retry("Gmail", notify_send_gmail, ev);
    send_with_retry("Telegram", notify_send_telegram, ev);
    send_with_retry("Discord", notify_send_discord, ev);
}