/**
 * ADXL372 driver core — device identification, standby-mode
 * configuration, raw data reading, self-test bit control. Pure ISO C99,
 * depends only on the adxl372_bus_if_t interface (adxl372.h) — no
 * ESP-IDF/FreeRTOS dependency, host-testable (see
 * tools/host_tests/test_adxl372_core.c).
 */

#include "adxl372.h"
#include "adxl372_regs.h"

/* Retry policy — this driver's own choice, same shape/reasoning as
 * bmi270_core.c's/max17048_core.c's/fsr_core.c's retry constants. */
#define ADXL372_MAX_ATTEMPTS   3
#define ADXL372_RETRY_DELAY_US 1000 /* 1 ms; this driver's own choice */

/* Output data rate: this driver's own engineering choice, NOT a
 * datasheet-mandated value (contrast with adxl372_regs.h's register
 * addresses/bitfield encodings, which ARE datasheet-sourced). Reasoning:
 * this sensor exists specifically to resolve fast impact transients
 * (10-50ms rise times per the project's sampling-architecture analysis)
 * that the main IMU's much lower rate under-resolves. 1600 Hz (0.625ms
 * period) gives roughly 16-25 samples across even the sharpest expected
 * transient — comfortably resolving peak/rate-of-loading without
 * reaching for the part's maximum 6400 Hz, which would over-resolve at
 * a disproportionate data-rate cost for no corresponding benefit at
 * this project's transient timescales. */
#define ADXL372_CONFIGURED_ODR ADXL372_ODR_1600HZ

static bool bus_valid(const adxl372_bus_if_t *bus) {
    return bus != NULL && bus->read != NULL && bus->write != NULL && bus->delay_us != NULL;
}

static bool bus_read_retrying(const adxl372_bus_if_t *bus, uint8_t reg, uint8_t *out,
                               size_t len) {
    for (int attempt = 0; attempt < ADXL372_MAX_ATTEMPTS; attempt++) {
        if (bus->read(bus->ctx, reg, out, len)) {
            return true;
        }
        if (attempt < ADXL372_MAX_ATTEMPTS - 1) {
            bus->delay_us(bus->ctx, ADXL372_RETRY_DELAY_US);
        }
    }
    return false;
}

static bool bus_write_retrying(const adxl372_bus_if_t *bus, uint8_t reg,
                                const uint8_t *data, size_t len) {
    for (int attempt = 0; attempt < ADXL372_MAX_ATTEMPTS; attempt++) {
        if (bus->write(bus->ctx, reg, data, len)) {
            return true;
        }
        if (attempt < ADXL372_MAX_ATTEMPTS - 1) {
            bus->delay_us(bus->ctx, ADXL372_RETRY_DELAY_US);
        }
    }
    return false;
}

static bool bus_write_u8(const adxl372_bus_if_t *bus, uint8_t reg, uint8_t value) {
    return bus_write_retrying(bus, reg, &value, 1);
}

adxl372_status_t adxl372_check_device_id(const adxl372_bus_if_t *bus) {
    if (bus == NULL || bus->read == NULL) {
        return ADXL372_ERR_INVALID_ARGUMENT;
    }

    /* DEVID_AD, DEVID_MST, PARTID are contiguous (0x00-0x02) — one
     * 3-byte burst read covers all three. */
    uint8_t ids[3];
    if (!bus_read_retrying(bus, ADXL372_REG_DEVID_AD, ids, sizeof(ids))) {
        return ADXL372_ERR_BUS_IO;
    }

    if (ids[0] != ADXL372_DEVID_AD_VALUE || ids[1] != ADXL372_DEVID_MST_VALUE ||
        ids[2] != ADXL372_PARTID_VALUE) {
        return ADXL372_ERR_DEVICE_ID_MISMATCH;
    }

    return ADXL372_OK;
}

adxl372_status_t adxl372_init(adxl372_dev_t *dev, const adxl372_bus_if_t *bus) {
    if (dev == NULL || !bus_valid(bus)) {
        return ADXL372_ERR_INVALID_ARGUMENT;
    }

    dev->bus = *bus;
    dev->initialized = false;

    adxl372_status_t status = adxl372_check_device_id(bus);
    if (status != ADXL372_OK) {
        return status;
    }

    /* Config registers are believed to require standby mode to change
     * safely (a common MEMS accelerometer requirement, applied here
     * defensively — see adxl372_regs.h's confidence disclosure). */
    if (!bus_write_u8(bus, ADXL372_REG_POWER_CTL, ADXL372_MODE_STANDBY)) {
        return ADXL372_ERR_BUS_IO;
    }

    if (!bus_write_u8(bus, ADXL372_REG_TIMING, ADXL372_CONFIGURED_ODR)) {
        return ADXL372_ERR_BUS_IO;
    }

    /* Map DATA_RDY to INT1 (chip-side interrupt routing configuration
     * only — no ESP32 GPIO ISR is registered anywhere in this repo yet;
     * that's application-layer work explicitly out of this phase's
     * scope). INT2 is explicitly written to "no mapping" rather than
     * left at an assumed reset value, for deterministic behavior across
     * warm reboots — reserved for future use (e.g. activity/inactivity
     * or FIFO-related interrupts), matching BMI270's INT1/INT2 "wired,
     * partially configured, not yet consumed" pattern. */
    if (!bus_write_u8(bus, ADXL372_REG_INT1_MAP, ADXL372_INT_MAP_DATA_RDY)) {
        return ADXL372_ERR_BUS_IO;
    }
    if (!bus_write_u8(bus, ADXL372_REG_INT2_MAP, 0x00)) {
        return ADXL372_ERR_BUS_IO;
    }

    /* MEASURE register's bandwidth/low-noise bits are left at their
     * power-on-reset default (not explicitly written) — see
     * adxl372_regs.h for why this driver doesn't assert a specific
     * value there. */

    if (!bus_write_u8(bus, ADXL372_REG_POWER_CTL, ADXL372_MODE_MEASURE)) {
        return ADXL372_ERR_BUS_IO;
    }

    dev->initialized = true;
    return ADXL372_OK;
}

adxl372_status_t adxl372_read_raw(adxl372_dev_t *dev, adxl372_raw_sample_t *out) {
    if (dev == NULL || out == NULL || !dev->initialized) {
        return ADXL372_ERR_INVALID_ARGUMENT;
    }

    uint8_t buf[ADXL372_REG_DATA_BURST_LEN];
    if (!dev->bus.read(dev->bus.ctx, ADXL372_REG_XDATA_H, buf, sizeof(buf))) {
        return ADXL372_ERR_BUS_IO;
    }

    /* Each axis: [DATA_H: 8 bits][DATA_L: bits 7:4 used, bits 3:0
     * reserved] -> 12-bit two's-complement value, sign-extended to
     * int16 by checking bit 11 (0x800) and OR-ing 0xF000 if set. */
    for (int axis = 0; axis < 3; axis++) {
        uint8_t data_h = buf[axis * 2];
        uint8_t data_l = buf[axis * 2 + 1];
        uint16_t raw12 = (uint16_t)(((uint16_t)data_h << 4) | ((uint16_t)data_l >> 4));
        if (raw12 & 0x0800u) {
            raw12 = (uint16_t)(raw12 | 0xF000u);
        }

        int16_t signed_value = (int16_t)raw12;
        switch (axis) {
            case 0:
                out->x = signed_value;
                break;
            case 1:
                out->y = signed_value;
                break;
            default:
                out->z = signed_value;
                break;
        }
    }

    return ADXL372_OK;
}

adxl372_status_t adxl372_set_self_test(adxl372_dev_t *dev, bool enable) {
    if (dev == NULL || !dev->initialized) {
        return ADXL372_ERR_INVALID_ARGUMENT;
    }

    uint8_t value = enable ? ADXL372_SELF_TEST_ST_BIT : 0x00;
    if (!bus_write_u8(&dev->bus, ADXL372_REG_SELF_TEST, value)) {
        return ADXL372_ERR_BUS_IO;
    }

    return ADXL372_OK;
}
