/**
 * FSR driver core — oversample/average, calibration, and clamping logic.
 * Pure ISO C99, depends only on the fsr_bus_if_t interface (fsr.h) — no
 * ESP-IDF/FreeRTOS dependency, host-testable (see
 * tools/host_tests/test_fsr_core.c).
 */

#include "fsr.h"

/* Oversample count is this driver's own engineering choice (a noise/
 * latency tradeoff), not a datasheet-mandated value — documented as
 * such, same disclosure style as bmi270_core.c's/max17048_core.c's own
 * "this driver's choice, not a spec value" constants. 16 samples/channel
 * at 100 Hz-cadence single-shot ADC reads (each on the order of low
 * microseconds to ~100us) comfortably fits inside the ~10 ms per-sample
 * budget with wide margin, across all three channels combined. */
#define FSR_OVERSAMPLE_COUNT 16

/* Retry policy for a single failed raw read within an oversampling
 * batch — same shape/reasoning as bmi270_core.c's and max17048_core.c's
 * retry constants. */
#define FSR_MAX_ATTEMPTS   3
#define FSR_RETRY_DELAY_US 1000 /* 1 ms; this driver's own choice */

#define FSR_ADC_MIN_VALUE 0
#define FSR_ADC_MAX_VALUE 4095

fsr_calibration_t fsr_calibration_identity(void) {
    fsr_calibration_t identity;
    identity.scale = 1.0f;
    identity.offset = 0.0f;
    return identity;
}

static bool bus_valid(const fsr_bus_if_t *bus) {
    return bus != NULL && bus->read_raw != NULL && bus->delay_us != NULL;
}

static bool read_raw_with_retry(const fsr_bus_if_t *bus, uint8_t channel, int *out_raw) {
    for (int attempt = 0; attempt < FSR_MAX_ATTEMPTS; attempt++) {
        if (bus->read_raw(bus->ctx, channel, out_raw)) {
            return true;
        }
        if (attempt < FSR_MAX_ATTEMPTS - 1) {
            bus->delay_us(bus->ctx, FSR_RETRY_DELAY_US);
        }
    }
    return false;
}

static uint16_t apply_calibration_and_clamp(double averaged_raw,
                                             const fsr_calibration_t *cal) {
    double calibrated = averaged_raw * (double)cal->scale + (double)cal->offset;

    if (calibrated < (double)FSR_ADC_MIN_VALUE) {
        calibrated = (double)FSR_ADC_MIN_VALUE;
    } else if (calibrated > (double)FSR_ADC_MAX_VALUE) {
        calibrated = (double)FSR_ADC_MAX_VALUE;
    }

    /* Round to nearest rather than truncate. */
    return (uint16_t)(calibrated + 0.5);
}

fsr_status_t fsr_init(fsr_dev_t *dev, const fsr_bus_if_t *bus) {
    if (dev == NULL || !bus_valid(bus)) {
        return FSR_ERR_INVALID_ARGUMENT;
    }

    dev->bus = *bus;
    for (int i = 0; i < FSR_NUM_CHANNELS; i++) {
        dev->calibration[i] = fsr_calibration_identity();
    }
    dev->initialized = true;

    return FSR_OK;
}

fsr_status_t fsr_set_calibration(fsr_dev_t *dev, fsr_channel_t channel,
                                  const fsr_calibration_t *calibration) {
    if (dev == NULL || calibration == NULL || !dev->initialized) {
        return FSR_ERR_INVALID_ARGUMENT;
    }
    if ((int)channel < 0 || (int)channel >= FSR_NUM_CHANNELS) {
        return FSR_ERR_INVALID_ARGUMENT;
    }

    dev->calibration[channel] = *calibration;
    return FSR_OK;
}

fsr_status_t fsr_read_channel(fsr_dev_t *dev, fsr_channel_t channel, uint16_t *out_value) {
    if (dev == NULL || out_value == NULL || !dev->initialized) {
        return FSR_ERR_INVALID_ARGUMENT;
    }
    if ((int)channel < 0 || (int)channel >= FSR_NUM_CHANNELS) {
        return FSR_ERR_INVALID_ARGUMENT;
    }

    long sum = 0;
    for (int i = 0; i < FSR_OVERSAMPLE_COUNT; i++) {
        int raw = 0;
        if (!read_raw_with_retry(&dev->bus, (uint8_t)channel, &raw)) {
            return FSR_ERR_BUS_IO;
        }
        /* A sample outside the configured 12-bit range indicates a
         * misconfigured ADC or a bus/driver fault, not a legitimate
         * reading — rejected outright rather than silently clamped, so
         * a real hardware problem doesn't get quietly absorbed into an
         * artificially "valid-looking" average. */
        if (raw < FSR_ADC_MIN_VALUE || raw > FSR_ADC_MAX_VALUE) {
            return FSR_ERR_OUT_OF_RANGE;
        }
        sum += raw;
    }

    double average = (double)sum / (double)FSR_OVERSAMPLE_COUNT;
    *out_value = apply_calibration_and_clamp(average, &dev->calibration[channel]);

    return FSR_OK;
}

fsr_status_t fsr_read_all(fsr_dev_t *dev, fsr_reading_t *out) {
    if (dev == NULL || out == NULL || !dev->initialized) {
        return FSR_ERR_INVALID_ARGUMENT;
    }

    fsr_status_t status;

    status = fsr_read_channel(dev, FSR_CHANNEL_1, &out->fsr_1);
    if (status != FSR_OK) {
        return status;
    }

    status = fsr_read_channel(dev, FSR_CHANNEL_2, &out->fsr_2);
    if (status != FSR_OK) {
        return status;
    }

    status = fsr_read_channel(dev, FSR_CHANNEL_3, &out->fsr_3);
    if (status != FSR_OK) {
        return status;
    }

    return FSR_OK;
}
