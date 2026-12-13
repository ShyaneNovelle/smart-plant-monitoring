#include "sensors.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "SENSORS";
static adc_oneshot_unit_handle_t s_adc_handle = NULL;
static portMUX_TYPE s_dht_mux = portMUX_INITIALIZER_UNLOCKED;

static int wait_for_level(gpio_num_t pin, int level, int timeout_us) {
    int elapsed = 0;
    while (gpio_get_level(pin) != level) {
        if (elapsed >= timeout_us) {
            return -1;
        }
        esp_rom_delay_us(1);
        elapsed++;
    }
    return elapsed;
}

static esp_err_t read_dht11(float *temp_c, float *hum_pct) {
    uint8_t bytes[5] = {0};

    /* Ensure idle HIGH before starting */
    gpio_set_level(DHT11_GPIO, 1);
    esp_rom_delay_us(50);

    /* Open-drain start signal: pull LOW for 20ms, then release (set 1) */
    gpio_set_level(DHT11_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(20));

    taskENTER_CRITICAL(&s_dht_mux);
    gpio_set_level(DHT11_GPIO, 1);
    esp_rom_delay_us(30);

    /* Sensor response: 80us LOW -> 80us HIGH -> start of bit 0 LOW */
    if (wait_for_level(DHT11_GPIO, 0, 150) < 0 ||
        wait_for_level(DHT11_GPIO, 1, 150) < 0 ||
        wait_for_level(DHT11_GPIO, 0, 150) < 0) {
        taskEXIT_CRITICAL(&s_dht_mux);
        return ESP_ERR_TIMEOUT;
    }

    /* Read 40 bits (5 bytes) */
    for (int i = 0; i < 40; i++) {
        if (wait_for_level(DHT11_GPIO, 1, 90) < 0) {
            taskEXIT_CRITICAL(&s_dht_mux);
            return ESP_ERR_TIMEOUT;
        }
        int high_us = wait_for_level(DHT11_GPIO, 0, 110);
        if (high_us < 0) {
            taskEXIT_CRITICAL(&s_dht_mux);
            return ESP_ERR_TIMEOUT;
        }
        bytes[i / 8] <<= 1;
        if (high_us > 40) {
            bytes[i / 8] |= 1;
        }
    }
    taskEXIT_CRITICAL(&s_dht_mux);

    uint8_t checksum = (uint8_t)(bytes[0] + bytes[1] + bytes[2] + bytes[3]);
    if (checksum != bytes[4]) {
        ESP_LOGW(TAG, "DHT11 checksum mismatch: calc=0x%02X, recv=0x%02X", checksum, bytes[4]);
        return ESP_ERR_INVALID_CRC;
    }

    *hum_pct = (float)bytes[0] + ((float)bytes[1] * 0.1f);
    *temp_c  = (float)bytes[2] + ((float)bytes[3] * 0.1f);

    /* Plausibility check per T3 requirement */
    if (*hum_pct < 5.0f || *hum_pct > 100.0f || *temp_c < 0.0f || *temp_c > 60.0f) {
        ESP_LOGW(TAG, "DHT11 out-of-range reading: T=%.1f C, H=%.1f%%", *temp_c, *hum_pct);
        return ESP_ERR_INVALID_RESPONSE;
    }

    return ESP_OK;
}

float sensors_adc_to_moisture_pct(int raw_adc) {
    if (raw_adc < 0) raw_adc = 0;
    if (raw_adc > 4095) raw_adc = 4095;
    return ((float)raw_adc / 4095.0f) * 100.0f;
}

esp_err_t sensors_init(void) {
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << DHT11_GPIO),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));
    gpio_set_level(DHT11_GPIO, 1);

    /* DHT11 requires at least 1 second after power-on to stabilize */
    vTaskDelay(pdMS_TO_TICKS(1500));

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = MOISTURE_ADC_UNIT,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &s_adc_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = ADC_ATTEN_DB_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc_handle, MOISTURE_ADC_CHAN, &chan_cfg));

    ESP_LOGI(TAG, "Sensors initialized (DHT11 on GPIO%d, Potentiometer on GPIO34)", DHT11_GPIO);
    return ESP_OK;
}

esp_err_t sensors_read_all(sensor_reading_t *out_reading) {
    if (!out_reading) return ESP_ERR_INVALID_ARG;

    out_reading->valid = false;
    out_reading->timestamp_us = esp_timer_get_time();

    /* Oversample ADC (16 readings) to reduce potentiometer/Wi-Fi noise */
    int sum = 0;
    for (int i = 0; i < 16; i++) {
        int sample = 0;
        esp_err_t err = adc_oneshot_read(s_adc_handle, MOISTURE_ADC_CHAN, &sample);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ADC read failed: %s", esp_err_to_name(err));
            return err;
        }
        if (sample < 0 || sample > 4095) {
            ESP_LOGE(TAG, "ADC reading out of range: %d", sample);
            return ESP_ERR_INVALID_RESPONSE;
        }
        sum += sample;
    }
    out_reading->raw_adc = sum / 16;
    out_reading->moisture_pct = sensors_adc_to_moisture_pct(out_reading->raw_adc);

    /* Read live DHT11 data (up to 2 attempts in case of transient timing jitter) */
    esp_err_t dht_err = ESP_FAIL;
    for (int attempt = 0; attempt < 2; attempt++) {
        dht_err = read_dht11(&out_reading->temperature_c, &out_reading->humidity_pct);
        if (dht_err == ESP_OK) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    if (dht_err != ESP_OK) {
        ESP_LOGE(TAG, "DHT11 read error: %s (GPIO%d level=%d)",
                 esp_err_to_name(dht_err), DHT11_GPIO, gpio_get_level(DHT11_GPIO));
        return dht_err;
    }

    out_reading->valid = true;
    return ESP_OK;
}