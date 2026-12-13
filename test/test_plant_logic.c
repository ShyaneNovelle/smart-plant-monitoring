#include <unity.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    TEST_STATE_UNKNOWN = 0,
    TEST_STATE_DRY,
    TEST_STATE_NORMAL,
    TEST_STATE_WET
} test_plant_state_t;

static float adc_to_moisture_pct(int raw_adc) {
    if (raw_adc < 0) raw_adc = 0;
    if (raw_adc > 4095) raw_adc = 4095;
    return ((float)raw_adc / 4095.0f) * 100.0f;
}

static test_plant_state_t classify_moisture(float moisture_pct) {
    if (moisture_pct < 30.0f) return TEST_STATE_DRY;
    if (moisture_pct <= 70.0f) return TEST_STATE_NORMAL;
    return TEST_STATE_WET;
}

static const char *state_to_str(test_plant_state_t s) {
    switch (s) {
        case TEST_STATE_DRY:    return "DRY";
        case TEST_STATE_NORMAL: return "NORMAL";
        case TEST_STATE_WET:    return "WET";
        default:                return "UNKNOWN";
    }
}

typedef struct {
    test_plant_state_t confirmed_state;
    test_plant_state_t candidate_state;
    int streak;
} hysteresis_tracker_t;

static bool update_hysteresis(hysteresis_tracker_t *tr, test_plant_state_t sample_state) {
    if (sample_state == tr->candidate_state) {
        tr->streak++;
    } else {
        tr->candidate_state = sample_state;
        tr->streak = 1;
    }

    if (tr->streak >= 3 && tr->confirmed_state != sample_state) {
        tr->confirmed_state = sample_state;
        return true;
    }
    return false;
}

void setUp(void) {}
void tearDown(void) {}

void test_moisture_conversion(void) {
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f, adc_to_moisture_pct(0));
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 50.0f, adc_to_moisture_pct(2048));
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 100.0f, adc_to_moisture_pct(4095));
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f, adc_to_moisture_pct(-50));
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 100.0f, adc_to_moisture_pct(5000));
}

void test_status_classification(void) {
    TEST_ASSERT_EQUAL(TEST_STATE_DRY, classify_moisture(15.0f));
    TEST_ASSERT_EQUAL_STRING("DRY", state_to_str(classify_moisture(29.9f)));
    TEST_ASSERT_EQUAL(TEST_STATE_NORMAL, classify_moisture(30.0f));
    TEST_ASSERT_EQUAL(TEST_STATE_NORMAL, classify_moisture(50.0f));
    TEST_ASSERT_EQUAL_STRING("NORMAL", state_to_str(classify_moisture(70.0f)));
    TEST_ASSERT_EQUAL(TEST_STATE_WET, classify_moisture(70.1f));
    TEST_ASSERT_EQUAL_STRING("WET", state_to_str(classify_moisture(95.0f)));
}

void test_hysteresis_persistence(void) {
    hysteresis_tracker_t tr = {
        .confirmed_state = TEST_STATE_NORMAL,
        .candidate_state = TEST_STATE_NORMAL,
        .streak = 3
    };

    TEST_ASSERT_FALSE(update_hysteresis(&tr, TEST_STATE_DRY));
    TEST_ASSERT_EQUAL(TEST_STATE_NORMAL, tr.confirmed_state);

    TEST_ASSERT_FALSE(update_hysteresis(&tr, TEST_STATE_DRY));
    TEST_ASSERT_EQUAL(TEST_STATE_NORMAL, tr.confirmed_state);

    TEST_ASSERT_TRUE(update_hysteresis(&tr, TEST_STATE_DRY));
    TEST_ASSERT_EQUAL(TEST_STATE_DRY, tr.confirmed_state);
}

void test_message_formatting(void) {
    char payload[256];
    int len = snprintf(payload, sizeof(payload),
                       "[%s] Status: %s | Moisture: %.1f%% | Temp: %.1f C | Hum: %.1f%%",
                       "PLANT-NODE-01", "DRY", 12.5f, 31.2f, 85.0f);

    TEST_ASSERT_GREATER_THAN(0, len);
    TEST_ASSERT_NOT_NULL(strstr(payload, "PLANT-NODE-01"));
    TEST_ASSERT_NOT_NULL(strstr(payload, "Status: DRY"));
    TEST_ASSERT_NOT_NULL(strstr(payload, "Moisture: 12.5%"));
    TEST_ASSERT_NOT_NULL(strstr(payload, "Temp: 31.2 C"));
    TEST_ASSERT_NOT_NULL(strstr(payload, "Hum: 85.0%"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_moisture_conversion);
    RUN_TEST(test_status_classification);
    RUN_TEST(test_hysteresis_persistence);
    RUN_TEST(test_message_formatting);
    return UNITY_END();
}