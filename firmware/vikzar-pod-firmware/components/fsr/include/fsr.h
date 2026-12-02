/**
 * FSR (Force Sensing Resistor) driver — public API.
 *
 * Scope (Phase 2 of docs/FINAL_IMPLEMENTATION_ROADMAP.md, this
 * component): all three FSR zones, ESP32-S3 ADC1 configuration,
 * oversampling/averaging for noise reduction, an optional per-channel
 * calibration hook, and clamping into the exact 0-4095 range VDPP's
 * Smart Pod payload already defines for these channels.
 *
 * "Engineering value" for this driver means a clean, oversampled,
 * optionally-calibrated 12-bit ADC count (0-4095) — not a converted
 * voltage or a normalized 0.0-1.0 fraction. This is deliberate, not a
 * simplification: VDPP_v1.0.md's Smart Pod SENSOR_DATA payload already
 * defines fsr_1/2/3 as raw uint16 0-4095 12-bit-ADC values, and this
 * project's own hardware-summary source material is explicit that FSRs
 * "do not measure exact Newtons... unless calibrated" — any further
 * count-to-force conversion is an ETL/AI-side concern, not this driver's
 * job. Matching that contract exactly is what lets
 * fsr_read_all()'s output type (fsr_reading_t) be assigned directly into
 * vdpp_smart_pod_sensor_data_t's fsr_1/2/3 fields with no conversion
 * step in between — "the VDPP encoder can later consume the FSR data
 * without changes," per this phase's requirement.
 *
 * Architecture: mirrors components/bmi270 and components/max17048.
 * `fsr_core.c` is pure ISO C99 depending only on the `fsr_bus_if_t`
 * function-pointer interface below — host-testable with a mock bus (see
 * tools/host_tests/test_fsr_core.c), same pattern as every other driver
 * in this repo. Only `fsr_adc.c` (ESP-IDF esp_adc/adc_oneshot.h glue)
 * needs real hardware/toolchain to verify.
 */

#ifndef VIKZAR_FSR_H
#define VIKZAR_FSR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FSR_NUM_CHANNELS 3

typedef enum {
    FSR_CHANNEL_1 = 0, /* GPIO4 / ADC1_CH3, see vikzar_config.h */
    FSR_CHANNEL_2 = 1, /* GPIO5 / ADC1_CH4 */
    FSR_CHANNEL_3 = 2, /* GPIO6 / ADC1_CH5 */
} fsr_channel_t;

/* --------------------------------------------------------------------- */
/* Bus abstraction                                                        */
/* --------------------------------------------------------------------- */

/**
 * Reads one raw ADC sample for `channel` (an fsr_channel_t value) into
 * `out_raw`. Unlike bmi270_bus_if_t/max17048_bus_if_t, there is no
 * register address concept here — ADC channels aren't addressed
 * registers, just "read this input now". Returns true on success.
 */
typedef bool (*fsr_bus_read_raw_fn_t)(void *ctx, uint8_t channel, int *out_raw);

typedef void (*fsr_bus_delay_us_fn_t)(void *ctx, uint32_t microseconds);

typedef struct {
    fsr_bus_read_raw_fn_t read_raw;
    fsr_bus_delay_us_fn_t delay_us; /* used only for retry backoff, not */
                                     /* inter-oversample timing — see    */
                                     /* fsr_core.c                       */
    void *ctx;
} fsr_bus_if_t;

/* --------------------------------------------------------------------- */
/* Status codes                                                          */
/* --------------------------------------------------------------------- */

typedef enum {
    FSR_OK = 0,
    FSR_ERR_BUS_IO,           /* retries exhausted on a read */
    FSR_ERR_OUT_OF_RANGE,     /* a raw sample fell outside 0-4095 — the ADC */
                              /* driver/hardware reported something this   */
                              /* driver's 12-bit-configured range can't    */
                              /* represent; treated as a fault, not        */
                              /* silently clamped, since it likely means   */
                              /* misconfiguration rather than a real       */
                              /* reading */
    FSR_ERR_INVALID_ARGUMENT,
    FSR_ERR_NOT_INITIALIZED,
} fsr_status_t;

/* --------------------------------------------------------------------- */
/* Calibration hook                                                       */
/* --------------------------------------------------------------------- */

/**
 * Per-channel linear correction: calibrated = raw_averaged * scale +
 * offset, clamped to [0, 4095] afterward. Defaults to the identity
 * transform (scale=1.0, offset=0.0) — a mathematical no-op, not an
 * invented calibration constant. Real per-unit/per-mount calibration
 * values don't exist yet anywhere in this project (the same
 * "identity-transform placeholder" state already true of vikzar-ai's own
 * ETL calibration stage, per the prior architecture review) — this hook
 * exists so a real value can be supplied later via
 * fsr_set_calibration() without any change to this driver's structure,
 * not because this driver is asserting what that value should be.
 */
typedef struct {
    float scale;
    float offset;
} fsr_calibration_t;

/** Returns {scale=1.0, offset=0.0} — the no-op default. */
fsr_calibration_t fsr_calibration_identity(void);

/* --------------------------------------------------------------------- */
/* Driver handle                                                         */
/* --------------------------------------------------------------------- */

typedef struct {
    fsr_bus_if_t bus;
    fsr_calibration_t calibration[FSR_NUM_CHANNELS];
    bool initialized;
} fsr_dev_t;

/**
 * One reading per zone — field names and uint16_t/0-4095 range match
 * vdpp_smart_pod_sensor_data_t's fsr_1/2/3 fields exactly, by design
 * (see this file's header comment).
 */
typedef struct {
    uint16_t fsr_1;
    uint16_t fsr_2;
    uint16_t fsr_3;
} fsr_reading_t;

/**
 * Initializes `dev` with the given bus interface and sets every
 * channel's calibration to the identity transform. There is no
 * hardware identity/self-test possible here the way BMI270's CHIP_ID or
 * MAX17048's VERSION register provide — FSRs are passive analog
 * elements with no digital identity, and ADC configuration itself
 * already happened in the ESP-IDF glue layer (fsr_adc_bus_init(),
 * called before this) — so this is intentionally a simple bookkeeping
 * step, not a gap.
 */
fsr_status_t fsr_init(fsr_dev_t *dev, const fsr_bus_if_t *bus);

/** Replaces `channel`'s calibration (see fsr_calibration_t). */
fsr_status_t fsr_set_calibration(fsr_dev_t *dev, fsr_channel_t channel,
                                  const fsr_calibration_t *calibration);

/**
 * Reads one channel: takes FSR_OVERSAMPLE_COUNT raw ADC samples
 * (fsr_core.c), averages them, applies that channel's calibration, and
 * clamps to [0, 4095]. Blocking.
 */
fsr_status_t fsr_read_channel(fsr_dev_t *dev, fsr_channel_t channel, uint16_t *out_value);

/** Reads all three channels via fsr_read_channel(). */
fsr_status_t fsr_read_all(fsr_dev_t *dev, fsr_reading_t *out);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_FSR_H */
