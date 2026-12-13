#ifndef SENSORS_H
#define SENSORS_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define DHT11_GPIO          27
#define MOISTURE_ADC_UNIT   ADC_UNIT_1
#define MOISTURE_ADC_CHAN   ADC_CHANNEL_6  /* GPIO 34 */

typedef struct {
    float temperature_c;
    float humidity_pct;
    int raw_adc;
    float moisture_pct;
    bool valid;
    int64_t timestamp_us;
} sensor_reading_t;

esp_err_t sensors_init(void);
esp_err_t sensors_read_all(sensor_reading_t *out_reading);
float sensors_adc_to_moisture_pct(int raw_adc);

#endif /* SENSORS_H */