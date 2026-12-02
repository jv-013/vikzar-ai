/**
 * Host-side sanity tests for the BioAmp Candy driver core
 * (components/bioamp_candy/src/bioamp_candy_core.c), using an in-memory
 * mock bus — same rationale as test_fsr_core.c: bioamp_candy_core.c is
 * pure ISO C99 against bioamp_candy_bus_if_t, so it compiles and runs
 * natively here today.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bioamp_candy.h"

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
    int fixed_values[BIOAMP_CANDY_NUM_CHANNELS];
    int transient_fail_channel;      /* -1 = none */
    int transient_fail_count;
    int permanent_fail_channel;      /* -1 = none */
    int forced_out_of_range_channel; /* -1 = none */
    int forced_out_of_range_value;
    int read_call_count;
    uint32_t total_delay_us;
} mock_bioamp_candy_bus_t;

static void mock_reset(mock_bioamp_candy_bus_t *m) {
    memset(m, 0, sizeof(*m));
    m->transient_fail_channel = -1;
    m->permanent_fail_channel = -1;
    m->forced_out_of_range_channel = -1;
}

static bool mock_read_raw(void *ctx, uint8_t channel, int *out_raw) {
    mock_bioamp_candy_bus_t *m = (mock_bioamp_candy_bus_t *)ctx;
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
    mock_bioamp_candy_bus_t *m = (mock_bioamp_candy_bus_t *)ctx;
    m->total_delay_us += microseconds; /* tracked, not slept — host tests must run fast */
}

static bioamp_candy_bus_if_t mock_bus_if(mock_bioamp_candy_bus_t *m) {
    bioamp_candy_bus_if_t bus;
    bus.read_raw = mock_read_raw;
    bus.delay_us = mock_delay_us;
    bus.ctx = m;
    return bus;
}

/* --------------------------------------------------------------------- */
/* Tests                                                                  */
/* --------------------------------------------------------------------- */

static void test_init_success(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;

    assert(bioamp_candy_init(&dev, &bus) == BIOAMP_CANDY_OK);
    assert(dev.initialized == true);
}

static void test_init_rejects_null_dev(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);

    assert(bioamp_candy_init(NULL, &bus) == BIOAMP_CANDY_ERR_INVALID_ARGUMENT);
}

static void test_init_rejects_incomplete_bus(void) {
    bioamp_candy_dev_t dev;
    bioamp_candy_bus_if_t bad_bus = {0};

    assert(bioamp_candy_init(&dev, &bad_bus) == BIOAMP_CANDY_ERR_INVALID_ARGUMENT);
}

static void test_read_channel_returns_raw_value_unmodified(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    m.fixed_values[BIOAMP_CANDY_CHANNEL_QUADRICEPS] = 2048;
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    uint16_t value = 0;
    assert(bioamp_candy_read_channel(&dev, BIOAMP_CANDY_CHANNEL_QUADRICEPS, &value) ==
           BIOAMP_CANDY_OK);
    /* No oversampling/averaging, no calibration: the raw ADC count
     * comes back byte-for-byte, unlike fsr_core.c's averaged/clamped
     * output — this is the whole point (see bioamp_candy.h). */
    assert(value == 2048);
    assert(m.read_call_count == 1);
}

static void test_read_all_reads_both_channels_independently(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    m.fixed_values[BIOAMP_CANDY_CHANNEL_QUADRICEPS] = 1000;
    m.fixed_values[BIOAMP_CANDY_CHANNEL_HAMSTRINGS] = 3000;
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    bioamp_candy_reading_t reading;
    assert(bioamp_candy_read_all(&dev, &reading) == BIOAMP_CANDY_OK);
    assert(reading.quadriceps == 1000);
    assert(reading.hamstring == 3000);
    assert(m.read_call_count == 2);
}

static void test_read_channel_boundary_values_accepted(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    m.fixed_values[BIOAMP_CANDY_CHANNEL_QUADRICEPS] = 0;
    m.fixed_values[BIOAMP_CANDY_CHANNEL_HAMSTRINGS] = 4095;
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    uint16_t value = 0;
    assert(bioamp_candy_read_channel(&dev, BIOAMP_CANDY_CHANNEL_QUADRICEPS, &value) ==
           BIOAMP_CANDY_OK);
    assert(value == 0);
    assert(bioamp_candy_read_channel(&dev, BIOAMP_CANDY_CHANNEL_HAMSTRINGS, &value) ==
           BIOAMP_CANDY_OK);
    assert(value == 4095);
}

static void test_read_channel_rejects_out_of_range_sample(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    m.forced_out_of_range_channel = BIOAMP_CANDY_CHANNEL_QUADRICEPS;
    m.forced_out_of_range_value = 4096;
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    uint16_t value = 0;
    assert(bioamp_candy_read_channel(&dev, BIOAMP_CANDY_CHANNEL_QUADRICEPS, &value) ==
           BIOAMP_CANDY_ERR_OUT_OF_RANGE);
}

static void test_read_channel_retries_once_on_transient_failure(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    m.fixed_values[BIOAMP_CANDY_CHANNEL_QUADRICEPS] = 1500;
    m.transient_fail_channel = BIOAMP_CANDY_CHANNEL_QUADRICEPS;
    m.transient_fail_count = 1; /* fails once, succeeds on retry */
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    uint16_t value = 0;
    assert(bioamp_candy_read_channel(&dev, BIOAMP_CANDY_CHANNEL_QUADRICEPS, &value) ==
           BIOAMP_CANDY_OK);
    assert(value == 1500);
    assert(m.read_call_count == 2);
    /* Retry backoff must stay short enough to fit inside the 2ms/500Hz
     * sampling budget — see bioamp_candy_core.c's own rationale. */
    assert(m.total_delay_us <= 100);
}

static void test_read_channel_fails_after_exhausting_retries(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    m.permanent_fail_channel = BIOAMP_CANDY_CHANNEL_HAMSTRINGS;
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    uint16_t value = 0;
    assert(bioamp_candy_read_channel(&dev, BIOAMP_CANDY_CHANNEL_HAMSTRINGS, &value) ==
           BIOAMP_CANDY_ERR_BUS_IO);
}

static void test_read_channel_rejects_invalid_channel(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    uint16_t value = 0;
    assert(bioamp_candy_read_channel(&dev, (bioamp_candy_channel_t)99, &value) ==
           BIOAMP_CANDY_ERR_INVALID_ARGUMENT);
}

static void test_read_channel_rejects_uninitialized_device(void) {
    bioamp_candy_dev_t dev;
    memset(&dev, 0, sizeof(dev));

    uint16_t value = 0;
    assert(bioamp_candy_read_channel(&dev, BIOAMP_CANDY_CHANNEL_QUADRICEPS, &value) ==
           BIOAMP_CANDY_ERR_INVALID_ARGUMENT);
}

static void test_read_all_stops_at_first_failure(void) {
    mock_bioamp_candy_bus_t m;
    mock_reset(&m);
    m.permanent_fail_channel = BIOAMP_CANDY_CHANNEL_QUADRICEPS;
    bioamp_candy_bus_if_t bus = mock_bus_if(&m);
    bioamp_candy_dev_t dev;
    bioamp_candy_init(&dev, &bus);

    bioamp_candy_reading_t reading;
    assert(bioamp_candy_read_all(&dev, &reading) == BIOAMP_CANDY_ERR_BUS_IO);
    /* Only the failing (first) channel was attempted with retries (2,
     * exactly BIOAMP_CANDY_MAX_ATTEMPTS — a private constant in
     * bioamp_candy_core.c, so asserted as a literal here rather than
     * referenced by name, same as test_fsr_core.c's equivalent
     * "exactly FSR_MAX_ATTEMPTS" assertions do for FSR_MAX_ATTEMPTS=3);
     * hamstrings must never be read once quadriceps has already failed. */
    assert(m.read_call_count == 2);
}

int main(void) {
    RUN(test_init_success);
    RUN(test_init_rejects_null_dev);
    RUN(test_init_rejects_incomplete_bus);
    RUN(test_read_channel_returns_raw_value_unmodified);
    RUN(test_read_all_reads_both_channels_independently);
    RUN(test_read_channel_boundary_values_accepted);
    RUN(test_read_channel_rejects_out_of_range_sample);
    RUN(test_read_channel_retries_once_on_transient_failure);
    RUN(test_read_channel_fails_after_exhausting_retries);
    RUN(test_read_channel_rejects_invalid_channel);
    RUN(test_read_channel_rejects_uninitialized_device);
    RUN(test_read_all_stops_at_first_failure);

    printf("All %d bioamp_candy_core tests passed.\n", g_tests_run);
    return 0;
}
