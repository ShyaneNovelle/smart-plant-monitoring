#ifndef MONITORING_H
#define MONITORING_H

#include <stdbool.h>
#include <stdint.h>

#define DRY_THRESHOLD_PCT       30.0f
#define WET_THRESHOLD_PCT       70.0f
#define CONFIRMATION_COUNT      3

typedef enum {
    PLANT_STATE_UNKNOWN = 0,
    PLANT_STATE_DRY,
    PLANT_STATE_NORMAL,
    PLANT_STATE_WET
} plant_state_t;

typedef struct {
    plant_state_t confirmed_state;
    plant_state_t candidate_state;
    int candidate_streak;
    int64_t last_alert_time_sec;
    plant_state_t last_alerted_state;
    bool initial_report_sent;
} monitor_ctx_t;

typedef struct {
    bool should_notify;
    plant_state_t state;
    float temperature_c;
    float humidity_pct;
    float moisture_pct;
    int raw_adc;
    char reason[64];
    char timestamp_str[32];
} alert_event_t;

void monitoring_init(monitor_ctx_t *ctx);
plant_state_t monitoring_classify_moisture(float moisture_pct);
const char *monitoring_state_to_str(plant_state_t state);
bool monitoring_process_sample(
    monitor_ctx_t *ctx,
    float temp_c,
    float hum_pct,
    float moisture_pct,
    int raw_adc,
    int64_t now_sec,
    int64_t cooldown_sec,
    const char *timestamp_str,
    alert_event_t *out_event
);

#endif /* MONITORING_H */