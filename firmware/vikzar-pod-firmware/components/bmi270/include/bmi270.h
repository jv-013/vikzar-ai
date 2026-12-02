/**
 * BMI270 driver — public API.
 *
 * Scope (Phase 1 of docs/FINAL_IMPLEMENTATION_ROADMAP.md, this
 * component): initialization, register configuration (accel +-16g,
 * gyro +-2000 deg/s per VDPP_v1.0.md), and raw accel+gyro data reading.
 * Deliberately does NOT implement BMI270's advanced feature engine
 * (step counter, gesture/any-motion detection, etc.) — this application
 * only needs raw motion data, and the feature engine needs its own,
 * separately-configured virtual-register space that adds real
 * complexity for no use this project has for it.
 *
 * Architecture: `bmi270_core.c` (this header's implementation) is pure
 * ISO C99 with no ESP-IDF/FreeRTOS dependency — it depends only on the
 * `bmi270_bus_if_t` function-pointer interface below, mirroring Bosch's
 * own `bmi2_dev` abstraction pattern. This makes the driver's init
 * sequencing, register configuration, and data-scaling logic host-
 * testable with a mock bus (see tools/host_tests/test_bmi270_core.c) —
 * the same pattern already used for components/vdpp and
 * components/vikzar_state_machine in this repo. Only the bus
 * *implementation* (components/bmi270/src/bmi270_spi.c, using ESP-IDF's
 * spi_master driver) needs real hardware/toolchain to verify.
 */

#ifndef VIKZAR_BMI270_H
#define VIKZAR_BMI270_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Bus abstraction — implemented by bmi270_spi.c on-target, or by a mock */
/* in host tests. No transaction here may block indefinitely; `delay_us` */
/* is a plain busy/sleep wait, not a semaphore/queue wait.                */
/* --------------------------------------------------------------------- */

/**
 * Reads `len` bytes starting at register `reg` into `out_data`.
 * Returns true on success.
 */
typedef bool (*bmi270_bus_read_fn_t)(void *ctx, uint8_t reg, uint8_t *out_data,
                                      size_t len);

/**
 * Writes `len` bytes from `data` starting at register `reg`.
 * Returns true on success.
 */
typedef bool (*bmi270_bus_write_fn_t)(void *ctx, uint8_t reg, const uint8_t *data,
                                       size_t len);

typedef void (*bmi270_bus_delay_us_fn_t)(void *ctx, uint32_t microseconds);

typedef struct {
    bmi270_bus_read_fn_t read;
    bmi270_bus_write_fn_t write;
    bmi270_bus_delay_us_fn_t delay_us;
    void *ctx; /* opaque, passed back to every call above */
} bmi270_bus_if_t;

/* --------------------------------------------------------------------- */
/* Status codes                                                          */
/* --------------------------------------------------------------------- */

typedef enum {
    BMI270_OK = 0,
    BMI270_ERR_BUS_IO,          /* a bus read/write callback returned false */
    BMI270_ERR_CHIP_ID_MISMATCH,/* CHIP_ID register didn't read 0x24 */
    BMI270_ERR_CONFIG_LOAD_FAILED, /* INTERNAL_STATUS never reached "init OK" */
    BMI270_ERR_INVALID_ARGUMENT,
} bmi270_status_t;

/* --------------------------------------------------------------------- */
/* Driver handle                                                         */
/* --------------------------------------------------------------------- */

typedef struct {
    bmi270_bus_if_t bus;
    bool initialized;
} bmi270_dev_t;

/**
 * One accel+gyro sample, raw register counts — directly assignable into
 * vdpp_smart_pod_sensor_data_t's accel_x/y/z, gyro_x/y/z fields
 * (components/vdpp/include/vdpp_payloads.h). No scaling is applied here:
 * with the driver configured for +-16g / +-2000 deg/s (bmi270_init's
 * only supported configuration, matching VDPP_v1.0.md exactly), the raw
 * register value *is* the VDPP payload value — the LSB-to-physical-unit
 * scale factor is metadata interpreted downstream (ETL/AI), not a
 * firmware-side conversion.
 */
typedef struct {
    int16_t accel_x;
    int16_t accel_y;
    int16_t accel_z;
    int16_t gyro_x;
    int16_t gyro_y;
    int16_t gyro_z;
} bmi270_raw_sample_t;

/**
 * Initializes `dev` with the given bus interface, performs a soft reset,
 * uploads the BMI270 configuration file, enables the accelerometer and
 * gyroscope, and configures them for +-16g / +-2000 deg/s at 100 Hz
 * (matching VDPP_v1.0.md's Smart Pod SENSOR_DATA spec and this repo's
 * current base VIKZAR_SAMPLE_RATE_HZ — see
 * docs/FINAL_IMPLEMENTATION_ROADMAP.md if/when the 200 Hz IMU rate from
 * that document's VDPP v1.1 decision is applied; this driver's ODR
 * config would need updating alongside it, orthogonal to everything
 * else here).
 *
 * `config_file_data`/`config_file_len` is the BMI270 configuration file
 * (a Bosch-supplied binary blob, NOT reproduced in this repository — see
 * bmi270_config_file.h for why). Passing a NULL/zero-length blob is a
 * caller error (BMI270_ERR_INVALID_ARGUMENT), not silently skipped —
 * BMI270 will not function correctly without it.
 *
 * Blocking; performs several bus transactions and a config-file-load
 * wait. Call from task context, not an ISR.
 */
bmi270_status_t bmi270_init(bmi270_dev_t *dev, const bmi270_bus_if_t *bus,
                             const uint8_t *config_file_data, size_t config_file_len);

/**
 * Reads CHIP_ID and confirms it matches the expected BMI270 value
 * (0x24). Useful standalone (e.g. a factory functional-test self-check,
 * MANUFACTURING_CONFIGURATION.md §1.4 Station 4) as well as internally
 * during bmi270_init.
 */
bmi270_status_t bmi270_check_chip_id(const bmi270_bus_if_t *bus);

/**
 * Reads one raw accel+gyro sample. `dev` must already be initialized
 * (bmi270_init returned BMI270_OK). Performs one 12-byte burst SPI read.
 */
bmi270_status_t bmi270_read_raw(bmi270_dev_t *dev, bmi270_raw_sample_t *out);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BMI270_H */
