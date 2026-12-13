#include "monitoring.h"
#include <stdio.h>
#include <string.h>

void monitoring_init(monitor_ctx_t *ctx) {
    memset(ctx, 0, sizeof(monitor_ctx_t));
    ctx->confirmed_state = PLANT_STATE_UNKNOWN;
    ctx->candidate_state = PLANT_STATE_UNKNOWN;
    ctx->last_alerted_state = PLANT_STATE_UNKNOWN;
}

plant_state_t monitoring_classify_moisture(float moisture_pct) {
    if (moisture_pct < DRY_THRESHOLD_PCT) {
        return PLANT_STATE_DRY;
    } else if (moisture_pct > WET_THRESHOLD_PCT) {
        return PLANT_STATE_WET;
    }
    return PLANT_STATE_NORMAL;
}

const char *monitoring_state_to_str(plant_state_t state) {
    switch (state) {
        case PLANT_STATE_DRY:    return "DRY";
        case PLANT_STATE_NORMAL: return "NORMAL";
        case PLANT_STATE_WET:    return "WET";
        default:                 return "UNKNOWN";
    }
}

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
) {
    if (!ctx || !out_event) return false;
    memset(out_event, 0, sizeof(alert_event_t));

    plant_state_t current = monitoring_classify_moisture(moisture_pct);

    if (current == ctx->candidate_state) {
        ctx->candidate_streak++;
    } else {
        ctx->candidate_state = current;
        ctx->candidate_streak = 1;
    }

    /* Require 3 consecutive valid readings before confirming a state */
    if (ctx->candidate_streak < CONFIRMATION_COUNT) {
        return false;
    }

    plant_state_t prev_confirmed = ctx->confirmed_state;
    ctx->confirmed_state = current;

    bool state_changed = (prev_confirmed != PLANT_STATE_UNKNOWN && prev_confirmed != current);
    bool is_initial = (!ctx->initial_report_sent);
    bool cooldown_elapsed = ((now_sec - ctx->last_alert_time_sec) >= cooldown_sec);

    if (is_initial) {
        snprintf(out_event->reason, sizeof(out_event->reason),
                 "Initial Startup Status (%s)", monitoring_state_to_str(current));
        ctx->initial_report_sent = true;
    } else if (state_changed) {
        if (current == PLANT_STATE_NORMAL) {
            snprintf(out_event->reason, sizeof(out_event->reason),
                     "Recovery: %s -> NORMAL", monitoring_state_to_str(prev_confirmed));
        } else {
            snprintf(out_event->reason, sizeof(out_event->reason),
                     "Alert: %s -> %s",
                     monitoring_state_to_str(prev_confirmed),
                     monitoring_state_to_str(current));
        }
    } else if (current != PLANT_STATE_NORMAL && cooldown_elapsed) {
        snprintf(out_event->reason, sizeof(out_event->reason),
                 "Reminder: Persistent %s condition", monitoring_state_to_str(current));
    } else {
        return false;
    }

    /* Enforce cooldown on repeated identical states (never suppress genuine state transitions) */
    if (!is_initial && !state_changed && !cooldown_elapsed) {
        return false;
    }

    ctx->last_alert_time_sec = now_sec;
    ctx->last_alerted_state = current;

    out_event->should_notify = true;
    out_event->state = current;
    out_event->temperature_c = temp_c;
    out_event->humidity_pct = hum_pct;
    out_event->moisture_pct = moisture_pct;
    out_event->raw_adc = raw_adc;
    snprintf(out_event->timestamp_str, sizeof(out_event->timestamp_str), "%s",
             timestamp_str ? timestamp_str : "UNSYNCED");

    return true;
}