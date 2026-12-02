/**
 * BioAmp Candy (analog EMG) driver — public API.
 *
 * Scope (EMG Band firmware phase): both channels (quadriceps GPIO3,
 * hamstrings GPIO4), ESP32-C3 ADC1-only configuration (per the VIKZAR
 * Hardware Summary's "ADC/BLE Conflict" section: ADC2 is corrupted by
 * radio activity on this chip, so both signal wires are strictly ADC1),
 * and a single raw 12-bit sample per channel per call.
 *
 * "Engineering value" for this driver means one raw 12-bit ADC count
 * (0-4095) per channel, unmodified. This mirrors components/fsr's own
 * "raw count, not a converted unit" contract exactly — but deliberately
 * does NOT mirror its oversampling/averaging: FSR averages 16 samples
 * per read because a slower-changing force signal tolerates it, while
 * this driver's whole purpose (per the hardware summary: "captures the
 * fast electrical transients of muscle firing without aliasing") is
 * capturing the raw waveform at full temporal resolution. Averaging
 * multiple ADC samples per 500 Hz tick would act as a low-pass filter,
 * attenuating exactly the muscle-activation transients this hardware
 * exists to record — the same "a careless filter is most likely to
 * damage the transient you actually care about" principle already
 * documented in this project's ETL-side SignalFilter (app/etl/filtering).
 * There is likewise no calibration hook here (unlike fsr.h's
 * fsr_calibration_t): the hardware summary is explicit that raw 0-4095
 * ADC counts ARE this device's deliverable ("Data Output: raw
 * analog-to-digital (ADC) values ranging from 0 to 4095... Team
 * Utilization: extract critical clinical metrics" from that raw
 * stream) — any H:Q ratio / %MVC / activation-timing computation is
 * explicitly downstream analysis, not a firmware calibration step, so
 * inventing a scale/offset hook here would be speculative rather than
 * matching a real, documented requirement.
 *
 * Architecture: mirrors components/fsr (core/glue split). bioamp_candy_
 * core.c is pure ISO C99 depending only on the bioamp_candy_bus_if_t
 * function-pointer interface below — host-testable with a mock bus (see
 * tools/host_tests/test_bioamp_candy_core.c), same pattern as every
 * other driver in this repo. Only bioamp_candy_adc.c (ESP-IDF esp_adc/
 * adc_oneshot.h glue) needs real hardware/toolchain to verify.
 */

#ifndef VIKZAR_BIOAMP_CANDY_H
#define VIKZAR_BIOAMP_CANDY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BIOAMP_CANDY_NUM_CHANNELS 2

typedef enum {
    BIOAMP_CANDY_CHANNEL_QUADRICEPS = 0, /* GPIO3, see vikzar_config.h */
    BIOAMP_CANDY_CHANNEL_HAMSTRINGS = 1, /* GPIO4 */
} bioamp_candy_channel_t;

/* --------------------------------------------------------------------- */
/* Bus abstraction                                                        */
/* --------------------------------------------------------------------- */

/**
 * Reads one raw ADC sample for `channel` (a bioamp_candy_channel_t
 * value) into `out_raw`. Same shape as fsr_bus_read_raw_fn_t — ADC
 * channels aren't addressed registers, just "read this input now".
 * Returns true on success.
 */
typedef bool (*bioamp_candy_bus_read_raw_fn_t)(void *ctx, uint8_t channel, int *out_raw);

typedef void (*bioamp_candy_bus_delay_us_fn_t)(void *ctx, uint32_t microseconds);

typedef struct {
    bioamp_candy_bus_read_raw_fn_t read_raw;
    bioamp_candy_bus_delay_us_fn_t delay_us; /* retry backoff only, kept */
                                              /* deliberately short — see */
                                              /* bioamp_candy_core.c      */
    void *ctx;
} bioamp_candy_bus_if_t;

/* --------------------------------------------------------------------- */
/* Status codes                                                          */
/* --------------------------------------------------------------------- */

typedef enum {
    BIOAMP_CANDY_OK = 0,
    BIOAMP_CANDY_ERR_BUS_IO,        /* retries exhausted on a read */
    BIOAMP_CANDY_ERR_OUT_OF_RANGE,  /* a raw sample fell outside 0-4095 */
    BIOAMP_CANDY_ERR_INVALID_ARGUMENT,
    BIOAMP_CANDY_ERR_NOT_INITIALIZED,
} bioamp_candy_status_t;

/* --------------------------------------------------------------------- */
/* Driver handle                                                         */
/* --------------------------------------------------------------------- */

typedef struct {
    bioamp_candy_bus_if_t bus;
    bool initialized;
} bioamp_candy_dev_t;

/**
 * One reading per channel — field names/uint16_t/0-4095 range match
 * vdpp_emg_band_sensor_data_t's quadriceps/hamstring fields exactly, by
 * design (see this file's header comment). raw_emg_ref has no
 * corresponding field here: this hardware has exactly two physical ADC
 * channels (BioAmp Candy's own reference electrode is part of its
 * analog front end, not a separate ESP32 ADC input) — see
 * vdpp_encoder_build_emg_band_sensor_data()'s documentation of how the
 * VDPP payload's third field is populated given that.
 */
typedef struct {
    uint16_t quadriceps;
    uint16_t hamstring;
} bioamp_candy_reading_t;

/**
 * Initializes `dev` with the given bus interface. There is no hardware
 * identity/self-test possible here (BioAmp Candy is a passive analog
 * front-end with no digital identity), and ADC configuration itself
 * already happened in the ESP-IDF glue layer (bioamp_candy_adc_bus_init(),
 * called before this) — so this is intentionally a simple bookkeeping
 * step, matching fsr_init()'s own documented rationale.
 */
bioamp_candy_status_t bioamp_candy_init(bioamp_candy_dev_t *dev, const bioamp_candy_bus_if_t *bus);

/**
 * Reads one channel: a single raw ADC sample (bioamp_candy_core.c),
 * validated against [0, 4095] and range-checked, with a short retry on
 * bus I/O failure. No oversampling/averaging and no calibration — see
 * this file's header comment for why. Blocking, but bounded to fit
 * comfortably inside a 500 Hz (2 ms) sampling budget across both
 * channels.
 */
bioamp_candy_status_t bioamp_candy_read_channel(bioamp_candy_dev_t *dev,
                                                 bioamp_candy_channel_t channel,
                                                 uint16_t *out_value);

/** Reads both channels via bioamp_candy_read_channel(). */
bioamp_candy_status_t bioamp_candy_read_all(bioamp_candy_dev_t *dev, bioamp_candy_reading_t *out);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BIOAMP_CANDY_H */
