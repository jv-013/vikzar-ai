/**
 * Host-side sanity tests for the FSR driver core
 * (components/fsr/src/fsr_core.c), using an in-memory mock bus — same
 * rationale as test_bmi270_core.c/test_max17048_core.c: fsr_core.c is
 * pure ISO C99 against fsr_bus_if_t, so it compiles and runs natively
 * here today.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "fsr.h"

static int g_tests_run = 0;

#define RUN(test_fn)                            \
    do {                                         \
        printf("  RUN  %s\n", #test_fn);         \
        test_fn();                               \
        g_tests_run++;                           \
        printf("  OK   %s\n", #test_fn);         \
    } while (0)

/* --------------------------------------------------------------------- */
/* Mock bus                                                               */
/* --------------------------------------------------------------------- */

typedef struct {
    int fixed_values[FSR_NUM_CHANNELS];
    int transient_fail_channel;     /* -1 = none */
    int transient_fail_count;
    int permanent_fail_channel;     /* -1 = none */
    int forced_out_of_range_channel; /* -1 = none */
    int forced_out_of_range_value;
    int read_call_count;
} mock_fsr_bus_t;

static void mock_reset(mock_fsr_bus_t *m) {
    memset(m, 0, sizeof(*m));
    m->transient_fail_channel = -1;
    m->permanent_fail_channel = -1;
    m->forced_out_of_range_channel = -1;
}

static bool mock_read_raw(void *ctx, uint8_t channel, int *out_raw) {
    mock_fsr_bus_t *m = (mock_fsr_bus_t *)ctx;
    m->read_call_count++;

    if ((int)channel == m->permanent_fail_channel) {
        return false;
    }
    if ((int)channel == m->transient_fail_channel && m->transient_fail_count > 0) {
        m->transient_fail_count--;
        return false;
    }
    if ((int)channel == m->forced_out_of_range_channel) {
        *out_raw = m->forced_out_of_range_value;
        return true;
    }

    *out_raw = m->fixed_values[channel];
    return true;
}

static void mock_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    (void)microseconds; /* no-op: host tests must run fast, not realtime */
}

static fsr_bus_if_t mock_bus_if(mock_fsr_bus_t *m) {
    fsr_bus_if_t bus;
    bus.read_raw = mock_read_raw;
    bus.delay_us = mock_delay_us;
    bus.ctx = m;
    return bus;
}

/* --------------------------------------------------------------------- */
/* Tests                                                                  */
/* --------------------------------------------------------------------- */

static void test_calibration_identity_values(void) {
    fsr_calibration_t cal = fsr_calibration_identity();
    assert(cal.scale == 1.0f);
    assert(cal.offset == 0.0f);
}

static void test_init_success(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;

    assert(fsr_init(&dev, &bus) == FSR_OK);
    assert(dev.initialized == true);
    for (int i = 0; i < FSR_NUM_CHANNELS; i++) {
        assert(dev.calibration[i].scale == 1.0f);
        assert(dev.calibration[i].offset == 0.0f);
    }
}

static void test_init_rejects_invalid_bus(void) {
    fsr_bus_if_t bus = {0};
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_ERR_INVALID_ARGUMENT);
    assert(fsr_init(NULL, &bus) == FSR_ERR_INVALID_ARGUMENT);
}

static void test_read_channel_averages_constant_value(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    m.fixed_values[FSR_CHANNEL_1] = 2000;
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_1, &value) == FSR_OK);
    assert(value == 2000);
    assert(m.read_call_count == 16); /* exactly FSR_OVERSAMPLE_COUNT */
}

static void test_read_channel_applies_calibration_scale_offset(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    m.fixed_values[FSR_CHANNEL_2] = 1000;
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    fsr_calibration_t cal = {.scale = 2.0f, .offset = 100.0f};
    assert(fsr_set_calibration(&dev, FSR_CHANNEL_2, &cal) == FSR_OK);

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_2, &value) == FSR_OK);
    assert(value == 2100); /* 1000*2 + 100 */
}

static void test_read_channel_clamps_high(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    m.fixed_values[FSR_CHANNEL_1] = 4095;
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    fsr_calibration_t cal = {.scale = 2.0f, .offset = 0.0f};
    assert(fsr_set_calibration(&dev, FSR_CHANNEL_1, &cal) == FSR_OK);

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_1, &value) == FSR_OK);
    assert(value == 4095); /* would be 8190 uncalibrated; clamped */
}

static void test_read_channel_clamps_low(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    m.fixed_values[FSR_CHANNEL_1] = 0;
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    fsr_calibration_t cal = {.scale = 1.0f, .offset = -500.0f};
    assert(fsr_set_calibration(&dev, FSR_CHANNEL_1, &cal) == FSR_OK);

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_1, &value) == FSR_OK);
    assert(value == 0); /* would be negative uncalibrated; clamped */
}

static void test_read_channel_out_of_range_rejected(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    m.forced_out_of_range_channel = FSR_CHANNEL_3;
    m.forced_out_of_range_value = 5000; /* > 4095, outside configured 12-bit range */
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_3, &value) == FSR_ERR_OUT_OF_RANGE);
}

static void test_read_channel_retry_succeeds(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    m.fixed_values[FSR_CHANNEL_1] = 1500;
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    /* Fails twice, succeeds on the 3rd attempt (exactly FSR_MAX_ATTEMPTS)
     * — only during the first oversample iteration; the rest of the
     * batch proceeds normally afterward. */
    m.transient_fail_channel = FSR_CHANNEL_1;
    m.transient_fail_count = 2;
    m.read_call_count = 0;

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_1, &value) == FSR_OK);
    assert(value == 1500);
    assert(m.read_call_count == 18); /* 16 successful + 2 retried failures */
}

static void test_read_channel_retry_exhausted(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    m.permanent_fail_channel = FSR_CHANNEL_3;
    m.read_call_count = 0;

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_3, &value) == FSR_ERR_BUS_IO);
    assert(m.read_call_count == 3); /* exactly FSR_MAX_ATTEMPTS, not 16x3 */
}

static void test_read_channel_invalid_channel(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, (fsr_channel_t)99, &value) == FSR_ERR_INVALID_ARGUMENT);
}

static void test_read_channel_rejects_uninitialized(void) {
    fsr_dev_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.initialized = false;

    uint16_t value = 0;
    assert(fsr_read_channel(&dev, FSR_CHANNEL_1, &value) == FSR_ERR_INVALID_ARGUMENT);
    assert(fsr_set_calibration(&dev, FSR_CHANNEL_1, NULL) == FSR_ERR_INVALID_ARGUMENT);

    fsr_reading_t reading;
    assert(fsr_read_all(&dev, &reading) == FSR_ERR_INVALID_ARGUMENT);
}

static void test_set_calibration_invalid_channel(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    fsr_calibration_t cal = fsr_calibration_identity();
    assert(fsr_set_calibration(&dev, (fsr_channel_t)99, &cal) == FSR_ERR_INVALID_ARGUMENT);
}

static void test_read_all_combined(void) {
    mock_fsr_bus_t m;
    mock_reset(&m);
    m.fixed_values[FSR_CHANNEL_1] = 100;
    m.fixed_values[FSR_CHANNEL_2] = 2000;
    m.fixed_values[FSR_CHANNEL_3] = 4095;
    fsr_bus_if_t bus = mock_bus_if(&m);
    fsr_dev_t dev;
    assert(fsr_init(&dev, &bus) == FSR_OK);

    fsr_reading_t reading;
    assert(fsr_read_all(&dev, &reading) == FSR_OK);
    assert(reading.fsr_1 == 100);
    assert(reading.fsr_2 == 2000);
    assert(reading.fsr_3 == 4095);
}

int main(void) {
    printf("FSR core host test suite\n");

    RUN(test_calibration_identity_values);
    RUN(test_init_success);
    RUN(test_init_rejects_invalid_bus);
    RUN(test_read_channel_averages_constant_value);
    RUN(test_read_channel_applies_calibration_scale_offset);
    RUN(test_read_channel_clamps_high);
    RUN(test_read_channel_clamps_low);
    RUN(test_read_channel_out_of_range_rejected);
    RUN(test_read_channel_retry_succeeds);
    RUN(test_read_channel_retry_exhausted);
    RUN(test_read_channel_invalid_channel);
    RUN(test_read_channel_rejects_uninitialized);
    RUN(test_set_calibration_invalid_channel);
    RUN(test_read_all_combined);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
