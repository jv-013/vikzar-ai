/**
 * ADXL372 high-g impact accelerometer driver — public API.
 *
 * Scope (per this phase's requirements): device identification,
 * standby-mode configuration of measurement mode / output data rate /
 * INT1 data-ready interrupt mapping, raw X/Y/Z reading, and a self-test
 * bit-toggle mechanism. Deliberately does NOT implement: FIFO (left
 * disabled — see below), the activity/inactivity threshold-detection
 * feature engine, MaxPeak capture registers, or offset-trim calibration
 * — all out of scope for "reading raw acceleration data" and each would
 * need either more register-map confidence or calibration data this
 * driver doesn't have (see adxl372_regs.h's confidence disclosure and
 * this project's established "don't invent calibration constants"
 * precedent from components/fsr).
 *
 * FIFO specifically: this phase has no consumer task to size a watermark
 * against (BLE/streaming/application logic is explicitly out of scope
 * here), so enabling FIFO now would be configuring something nothing
 * uses yet, possibly with a guessed depth. Left in its default
 * (bypassed) state; FIFO_CTL's address is documented in adxl372_regs.h
 * for whenever a consumer exists to design it against.
 *
 * VDPP note: VDPP_v1.0.md's Smart Pod SENSOR_DATA payload has exactly
 * one accel_x/y/z field set (BMI270's, +-16g), and no field for
 * ADXL372's +-200g data at all — this is a real, currently-unfilled gap
 * in the wire protocol, not something this driver works around. Its
 * output type (adxl372_raw_sample_t) is a clean, independent struct
 * that a future VDPP revision can encode once that gap is addressed;
 * this driver does not attempt to reuse or repurpose BMI270's existing
 * accel fields, which would misrepresent a different sensor's different
 * range as if it were the same data.
 *
 * Architecture: mirrors components/bmi270, components/max17048, and
 * components/fsr exactly. `adxl372_core.c` is pure ISO C99 depending
 * only on the `adxl372_bus_if_t` function-pointer interface below —
 * host-testable with a mock bus (see
 * tools/host_tests/test_adxl372_core.c). Only `adxl372_spi.c` (ESP-IDF
 * spi_master glue, sharing the same SPI bus already configured for
 * BMI270) needs real hardware/toolchain to verify.
 */

#ifndef VIKZAR_ADXL372_H
#define VIKZAR_ADXL372_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Bus abstraction — same shape as bmi270_bus_if_t (SPI, register-        */
/* addressed). The command-byte framing convention (address/R-W bit      */
/* position) is implemented in adxl372_spi.c and is this driver's        */
/* single highest-uncertainty item — see adxl372_regs.h.                 */
/* --------------------------------------------------------------------- */

typedef bool (*adxl372_bus_read_fn_t)(void *ctx, uint8_t reg, uint8_t *out_data,
                                       size_t len);
typedef bool (*adxl372_bus_write_fn_t)(void *ctx, uint8_t reg, const uint8_t *data,
                                        size_t len);
typedef void (*adxl372_bus_delay_us_fn_t)(void *ctx, uint32_t microseconds);

typedef struct {
    adxl372_bus_read_fn_t read;
    adxl372_bus_write_fn_t write;
    adxl372_bus_delay_us_fn_t delay_us;
    void *ctx;
} adxl372_bus_if_t;

/* --------------------------------------------------------------------- */
/* Status codes                                                          */
/* --------------------------------------------------------------------- */

typedef enum {
    ADXL372_OK = 0,
    ADXL372_ERR_BUS_IO,
    ADXL372_ERR_DEVICE_ID_MISMATCH, /* DEVID_AD/DEVID_MST/PARTID didn't match */
    ADXL372_ERR_INVALID_ARGUMENT,
} adxl372_status_t;

/* --------------------------------------------------------------------- */
/* Driver handle                                                         */
/* --------------------------------------------------------------------- */

typedef struct {
    adxl372_bus_if_t bus;
    bool initialized;
} adxl372_dev_t;

/**
 * One raw sample, 12-bit signed values sign-extended into int16 (not
 * scaled to g — see this file's header comment on why raw counts are
 * kept, matching this project's established convention). Sensitivity is
 * documented (not applied here) as ~100 mg/LSB at the fixed +-200g
 * range, for whatever future consumer converts these to physical units.
 */
typedef struct {
    int16_t x;
    int16_t y;
    int16_t z;
} adxl372_raw_sample_t;

/**
 * Initializes `dev`, confirms device identity (DEVID_AD/DEVID_MST/
 * PARTID, all three — a stronger check than a single CHIP_ID byte), and
 * configures the device: enters standby, sets TIMING's ODR to 1600 Hz
 * (this driver's own choice — see adxl372_core.c), maps DATA_RDY to
 * INT1 (INT2 left unmapped/unused, wired but reserved for future use —
 * matching bmi270's INT1/INT2 pattern), then enters full-bandwidth
 * measurement mode. MEASURE register's bandwidth-related bits are left
 * at power-on-reset defaults — see adxl372_regs.h for why.
 *
 * Blocking; performs several bus transactions. Call from task context,
 * not an ISR.
 */
adxl372_status_t adxl372_init(adxl372_dev_t *dev, const adxl372_bus_if_t *bus);

/** Standalone device-identity check (DEVID_AD/DEVID_MST/PARTID), usable
 * on its own for a factory functional-test self-check as well as
 * internally during adxl372_init(). */
adxl372_status_t adxl372_check_device_id(const adxl372_bus_if_t *bus);

/** Reads one raw X/Y/Z sample (one 6-byte burst read + 12-bit unpack). */
adxl372_status_t adxl372_read_raw(adxl372_dev_t *dev, adxl372_raw_sample_t *out);

/**
 * Writes ADXL372_REG_SELF_TEST's ST bit (see adxl372_regs.h for this
 * register's confidence caveat — the lowest in this driver). Enabling it
 * electrostatically deflects the sensing element, producing a known
 * offset in subsequent adxl372_read_raw() calls. This function only
 * toggles the bit; it does NOT read before/after or judge pass/fail —
 * this driver's author doesn't have a confident expected-delta
 * threshold to assert against (the same "don't invent a calibration-
 * like constant" principle applied to components/fsr's calibration
 * hook). A caller wanting an actual self-test result should read
 * adxl372_read_raw() before enabling, after enabling, and compare the
 * delta against a threshold from the real datasheet.
 */
adxl372_status_t adxl372_set_self_test(adxl372_dev_t *dev, bool enable);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_ADXL372_H */
