/**
 * BioAmp Candy driver core — single-sample read, range validation, and
 * a short bus-I/O retry. Pure ISO C99, depends only on the
 * bioamp_candy_bus_if_t interface (bioamp_candy.h) — no ESP-IDF/
 * FreeRTOS dependency, host-testable (see
 * tools/host_tests/test_bioamp_candy_core.c).
 */

#include "bioamp_candy.h"

/* Unlike fsr_core.c's FSR_MAX_ATTEMPTS=3 / FSR_RETRY_DELAY_US=1000 (1 ms
 * budget headroom at FSR's 100 Hz/10 ms cadence), this driver samples
 * both channels within a single 2 ms tick (500 Hz). A single retry with
 * a much shorter delay preserves that budget — a real ADC oneshot read
 * essentially never fails on working hardware; this exists purely as
 * the same defensive pattern every other driver in this repo uses, not
 * because a slow retry loop is expected to matter in practice. */
#define BIOAMP_CANDY_MAX_ATTEMPTS   2
#define BIOAMP_CANDY_RETRY_DELAY_US 50 /* this driver's own choice */

#define BIOAMP_CANDY_ADC_MIN_VALUE 0
#define BIOAMP_CANDY_ADC_MAX_VALUE 4095

static bool bus_valid(const bioamp_candy_bus_if_t *bus) {
    return bus != NULL && bus->read_raw != NULL && bus->delay_us != NULL;
}

static bool read_raw_with_retry(const bioamp_candy_bus_if_t *bus, uint8_t channel,
                                 int *out_raw) {
    for (int attempt = 0; attempt < BIOAMP_CANDY_MAX_ATTEMPTS; attempt++) {
        if (bus->read_raw(bus->ctx, channel, out_raw)) {
            return true;
        }
        if (attempt < BIOAMP_CANDY_MAX_ATTEMPTS - 1) {
            bus->delay_us(bus->ctx, BIOAMP_CANDY_RETRY_DELAY_US);
        }
    }
    return false;
}

bioamp_candy_status_t bioamp_candy_init(bioamp_candy_dev_t *dev,
                                         const bioamp_candy_bus_if_t *bus) {
    if (dev == NULL || !bus_valid(bus)) {
        return BIOAMP_CANDY_ERR_INVALID_ARGUMENT;
    }

    dev->bus = *bus;
    dev->initialized = true;

    return BIOAMP_CANDY_OK;
}

bioamp_candy_status_t bioamp_candy_read_channel(bioamp_candy_dev_t *dev,
                                                 bioamp_candy_channel_t channel,
                                                 uint16_t *out_value) {
    if (dev == NULL || out_value == NULL || !dev->initialized) {
        return BIOAMP_CANDY_ERR_INVALID_ARGUMENT;
    }
    if ((int)channel < 0 || (int)channel >= BIOAMP_CANDY_NUM_CHANNELS) {
        return BIOAMP_CANDY_ERR_INVALID_ARGUMENT;
    }

    int raw = 0;
    if (!read_raw_with_retry(&dev->bus, (uint8_t)channel, &raw)) {
        return BIOAMP_CANDY_ERR_BUS_IO;
    }

    /* A sample outside the configured 12-bit range indicates a
     * misconfigured ADC or a bus/driver fault, not a legitimate
     * reading — rejected outright rather than silently clamped, same
     * reasoning as fsr_core.c's identical check. Clamping here would
     * also, specifically for EMG, risk quietly flattening a real signal
     * excursion into a false ceiling/floor value. */
    if (raw < BIOAMP_CANDY_ADC_MIN_VALUE || raw > BIOAMP_CANDY_ADC_MAX_VALUE) {
        return BIOAMP_CANDY_ERR_OUT_OF_RANGE;
    }

    *out_value = (uint16_t)raw;
    return BIOAMP_CANDY_OK;
}

bioamp_candy_status_t bioamp_candy_read_all(bioamp_candy_dev_t *dev,
                                             bioamp_candy_reading_t *out) {
    if (dev == NULL || out == NULL || !dev->initialized) {
        return BIOAMP_CANDY_ERR_INVALID_ARGUMENT;
    }

    bioamp_candy_status_t status;

    status = bioamp_candy_read_channel(dev, BIOAMP_CANDY_CHANNEL_QUADRICEPS, &out->quadriceps);
    if (status != BIOAMP_CANDY_OK) {
        return status;
    }

    status = bioamp_candy_read_channel(dev, BIOAMP_CANDY_CHANNEL_HAMSTRINGS, &out->hamstring);
    if (status != BIOAMP_CANDY_OK) {
        return status;
    }

    return BIOAMP_CANDY_OK;
}
