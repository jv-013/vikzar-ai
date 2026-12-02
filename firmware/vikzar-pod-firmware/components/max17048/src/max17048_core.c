/**
 * MAX17048 driver core — init, retry-wrapped register I/O, scaling, and
 * charge-state classification. Pure ISO C99, depends only on the
 * max17048_bus_if_t interface (max17048.h) — no ESP-IDF/FreeRTOS
 * dependency, host-testable (see tools/host_tests/test_max17048_core.c).
 */

#include "max17048.h"
#include "max17048_regs.h"

/* Retry policy is this driver's own choice (robustness against
 * transient I2C bus noise/contention), not a Maxim-specified value —
 * documented as such, distinct from the datasheet-sourced register
 * constants in max17048_regs.h. */
#define MAX17048_MAX_ATTEMPTS   3
#define MAX17048_RETRY_DELAY_US 2000 /* 2 ms; I2C transactions are fast, no need
                                       * for BLE-reconnect-scale backoff */

static bool bus_read_retrying(const max17048_bus_if_t *bus, uint8_t reg, uint8_t *out,
                               size_t len) {
    for (int attempt = 0; attempt < MAX17048_MAX_ATTEMPTS; attempt++) {
        if (bus->read(bus->ctx, reg, out, len)) {
            return true;
        }
        if (attempt < MAX17048_MAX_ATTEMPTS - 1) {
            bus->delay_us(bus->ctx, MAX17048_RETRY_DELAY_US);
        }
    }
    return false;
}

static bool bus_write_retrying(const max17048_bus_if_t *bus, uint8_t reg,
                                const uint8_t *data, size_t len) {
    for (int attempt = 0; attempt < MAX17048_MAX_ATTEMPTS; attempt++) {
        if (bus->write(bus->ctx, reg, data, len)) {
            return true;
        }
        if (attempt < MAX17048_MAX_ATTEMPTS - 1) {
            bus->delay_us(bus->ctx, MAX17048_RETRY_DELAY_US);
        }
    }
    return false;
}

/* MAX17048 registers are 16-bit, MSB-first on the wire. */
static bool read_register_u16(const max17048_bus_if_t *bus, uint8_t reg, uint16_t *out) {
    uint8_t buf[2];
    if (!bus_read_retrying(bus, reg, buf, 2)) {
        return false;
    }
    *out = (uint16_t)(((uint16_t)buf[0] << 8) | (uint16_t)buf[1]);
    return true;
}

static bool write_register_u16(const max17048_bus_if_t *bus, uint8_t reg, uint16_t value) {
    uint8_t buf[2] = {(uint8_t)(value >> 8), (uint8_t)(value & 0xFFu)};
    return bus_write_retrying(bus, reg, buf, 2);
}

static bool bus_valid(const max17048_bus_if_t *bus) {
    return bus != NULL && bus->read != NULL && bus->write != NULL && bus->delay_us != NULL;
}

max17048_status_t max17048_init(max17048_dev_t *dev, const max17048_bus_if_t *bus) {
    if (dev == NULL || !bus_valid(bus)) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    dev->bus = *bus;
    dev->initialized = false;

    uint16_t version;
    if (!read_register_u16(&dev->bus, MAX17048_REG_VERSION, &version)) {
        return MAX17048_ERR_BUS_IO;
    }

    /* 0x0000 and 0xFFFF are the classic "no device / bus stuck" I2C
     * patterns (all-zero or all-one lines with no ACKing device) — not
     * an exact-VERSION-value check, since this driver's author didn't
     * have a confident exact expected value across MAX17048's die
     * revisions (see max17048_regs.h). */
    if (version == 0x0000u || version == 0xFFFFu) {
        return MAX17048_ERR_DEVICE_NOT_RESPONDING;
    }

    dev->initialized = true;
    return MAX17048_OK;
}

max17048_status_t max17048_read_voltage(max17048_dev_t *dev, float *out_volts) {
    if (dev == NULL || out_volts == NULL || !dev->initialized) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    uint16_t raw;
    if (!read_register_u16(&dev->bus, MAX17048_REG_VCELL, &raw)) {
        return MAX17048_ERR_BUS_IO;
    }

    *out_volts = (float)((double)raw * MAX17048_VCELL_VOLTS_PER_LSB);
    return MAX17048_OK;
}

max17048_status_t max17048_read_soc_percent(max17048_dev_t *dev, float *out_percent) {
    if (dev == NULL || out_percent == NULL || !dev->initialized) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    uint16_t raw;
    if (!read_register_u16(&dev->bus, MAX17048_REG_SOC, &raw)) {
        return MAX17048_ERR_BUS_IO;
    }

    uint8_t msb = (uint8_t)(raw >> 8);
    uint8_t lsb = (uint8_t)(raw & 0xFFu);
    *out_percent = (float)msb + (float)((double)lsb * MAX17048_SOC_LSB_FRACTION);
    return MAX17048_OK;
}

max17048_status_t max17048_read_charge_rate(max17048_dev_t *dev, float *out_percent_per_hr) {
    if (dev == NULL || out_percent_per_hr == NULL || !dev->initialized) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    uint16_t raw;
    if (!read_register_u16(&dev->bus, MAX17048_REG_CRATE, &raw)) {
        return MAX17048_ERR_BUS_IO;
    }

    int16_t signed_raw = (int16_t)raw;
    *out_percent_per_hr = (float)((double)signed_raw * MAX17048_CRATE_PERCENT_PER_HR_PER_LSB);
    return MAX17048_OK;
}

static max17048_charge_state_t classify_charge_state(float rate_percent_per_hr) {
    if (rate_percent_per_hr > MAX17048_CHARGE_STATE_THRESHOLD_PERCENT_PER_HR) {
        return MAX17048_CHARGE_STATE_CHARGING;
    }
    if (rate_percent_per_hr < -MAX17048_CHARGE_STATE_THRESHOLD_PERCENT_PER_HR) {
        return MAX17048_CHARGE_STATE_DISCHARGING;
    }
    return MAX17048_CHARGE_STATE_IDLE_OR_FULL;
}

max17048_status_t max17048_read_battery_state(max17048_dev_t *dev,
                                               max17048_battery_state_t *out) {
    if (dev == NULL || out == NULL || !dev->initialized) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    max17048_status_t status;

    status = max17048_read_voltage(dev, &out->voltage_v);
    if (status != MAX17048_OK) {
        return status;
    }

    status = max17048_read_soc_percent(dev, &out->percent_soc);
    if (status != MAX17048_OK) {
        return status;
    }

    status = max17048_read_charge_rate(dev, &out->charge_rate_percent_per_hr);
    if (status != MAX17048_OK) {
        return status;
    }

    out->charge_state = classify_charge_state(out->charge_rate_percent_per_hr);
    return MAX17048_OK;
}

max17048_status_t max17048_alert_is_active(max17048_dev_t *dev, bool *out_active) {
    if (dev == NULL || out_active == NULL || !dev->initialized) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    uint16_t config;
    if (!read_register_u16(&dev->bus, MAX17048_REG_CONFIG, &config)) {
        return MAX17048_ERR_BUS_IO;
    }

    *out_active = (config & MAX17048_CONFIG_ALRT_BIT) != 0;
    return MAX17048_OK;
}

max17048_status_t max17048_clear_alert(max17048_dev_t *dev) {
    if (dev == NULL || !dev->initialized) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    uint16_t config;
    if (!read_register_u16(&dev->bus, MAX17048_REG_CONFIG, &config)) {
        return MAX17048_ERR_BUS_IO;
    }

    config = (uint16_t)(config & (uint16_t)~MAX17048_CONFIG_ALRT_BIT);
    if (!write_register_u16(&dev->bus, MAX17048_REG_CONFIG, config)) {
        return MAX17048_ERR_BUS_IO;
    }

    return MAX17048_OK;
}

max17048_status_t max17048_quick_start(max17048_dev_t *dev) {
    if (dev == NULL || !dev->initialized) {
        return MAX17048_ERR_INVALID_ARGUMENT;
    }

    if (!write_register_u16(&dev->bus, MAX17048_REG_MODE, MAX17048_MODE_QUICK_START)) {
        return MAX17048_ERR_BUS_IO;
    }
    return MAX17048_OK;
}
