/**
 * BMI270 driver core — init sequencing, register configuration, raw data
 * reading. Pure ISO C99, depends only on the bmi270_bus_if_t interface
 * (bmi270.h) — no ESP-IDF/FreeRTOS dependency, host-testable (see
 * tools/host_tests/test_bmi270_core.c).
 */

#include <string.h>

#include "bmi270.h"
#include "bmi270_regs.h"

/* Bosch's reference implementation uploads the config file in fixed-size
 * chunks, addressed as 16-bit words (byte_offset / 2) written to
 * INIT_ADDR_0 (low byte) / INIT_ADDR_1 (high byte) before each chunk's
 * burst write to INIT_DATA. 32 bytes/chunk matches the commonly-used
 * reference chunk size. */
#define BMI270_CONFIG_CHUNK_SIZE 32

#define BMI270_RESET_DELAY_US            2000
#define BMI270_POST_DUMMY_READ_DELAY_US  200
#define BMI270_ADV_POWER_SAVE_OFF_DELAY_US 450
#define BMI270_CONFIG_LOAD_DELAY_US      20000
#define BMI270_INTERNAL_STATUS_POLL_DELAY_US 2000
#define BMI270_INTERNAL_STATUS_MAX_POLLS 10

static int16_t get_i16le(const uint8_t *p) {
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static bool bus_write_u8(const bmi270_bus_if_t *bus, uint8_t reg, uint8_t value) {
    return bus->write(bus->ctx, reg, &value, 1);
}

static bool bus_read_u8(const bmi270_bus_if_t *bus, uint8_t reg, uint8_t *out_value) {
    return bus->read(bus->ctx, reg, out_value, 1);
}

bmi270_status_t bmi270_check_chip_id(const bmi270_bus_if_t *bus) {
    if (bus == NULL || bus->read == NULL) {
        return BMI270_ERR_INVALID_ARGUMENT;
    }

    uint8_t chip_id = 0;
    if (!bus_read_u8(bus, BMI270_REG_CHIP_ID, &chip_id)) {
        return BMI270_ERR_BUS_IO;
    }
    if (chip_id != BMI270_CHIP_ID_VALUE) {
        return BMI270_ERR_CHIP_ID_MISMATCH;
    }
    return BMI270_OK;
}

static bmi270_status_t upload_config_file(const bmi270_bus_if_t *bus,
                                           const uint8_t *config_data, size_t config_len) {
    size_t offset = 0;

    while (offset < config_len) {
        size_t chunk_len = config_len - offset;
        if (chunk_len > BMI270_CONFIG_CHUNK_SIZE) {
            chunk_len = BMI270_CONFIG_CHUNK_SIZE;
        }

        /* Word address = byte offset / 2 (config RAM is word-addressed). */
        uint16_t word_addr = (uint16_t)(offset / 2);
        if (!bus_write_u8(bus, BMI270_REG_INIT_ADDR_0, (uint8_t)(word_addr & 0x0Fu))) {
            return BMI270_ERR_BUS_IO;
        }
        if (!bus_write_u8(bus, BMI270_REG_INIT_ADDR_1, (uint8_t)(word_addr >> 4))) {
            return BMI270_ERR_BUS_IO;
        }
        if (!bus->write(bus->ctx, BMI270_REG_INIT_DATA, &config_data[offset], chunk_len)) {
            return BMI270_ERR_BUS_IO;
        }

        offset += chunk_len;
    }

    return BMI270_OK;
}

static bmi270_status_t wait_for_config_load_ok(const bmi270_bus_if_t *bus) {
    for (int attempt = 0; attempt < BMI270_INTERNAL_STATUS_MAX_POLLS; attempt++) {
        uint8_t status = 0;
        if (!bus_read_u8(bus, BMI270_REG_INTERNAL_STATUS, &status)) {
            return BMI270_ERR_BUS_IO;
        }
        if ((status & BMI270_INTERNAL_STATUS_MSG_MASK) == BMI270_INTERNAL_STATUS_INIT_OK) {
            return BMI270_OK;
        }
        bus->delay_us(bus->ctx, BMI270_INTERNAL_STATUS_POLL_DELAY_US);
    }
    return BMI270_ERR_CONFIG_LOAD_FAILED;
}

bmi270_status_t bmi270_init(bmi270_dev_t *dev, const bmi270_bus_if_t *bus,
                             const uint8_t *config_file_data, size_t config_file_len) {
    if (dev == NULL || bus == NULL || bus->read == NULL || bus->write == NULL ||
        bus->delay_us == NULL || config_file_data == NULL || config_file_len == 0) {
        return BMI270_ERR_INVALID_ARGUMENT;
    }

    dev->bus = *bus;
    dev->initialized = false;

    /* Soft reset. */
    if (!bus_write_u8(bus, BMI270_REG_CMD, BMI270_CMD_SOFT_RESET)) {
        return BMI270_ERR_BUS_IO;
    }
    bus->delay_us(bus->ctx, BMI270_RESET_DELAY_US);

    /* BMI270 defaults to I2C-mode pin behavior until its first SPI
     * transaction; a throwaway register read forces SPI mode selection
     * before any transaction whose result actually matters. The value
     * read here is intentionally discarded. */
    uint8_t dummy = 0;
    (void)bus_read_u8(bus, BMI270_REG_CHIP_ID, &dummy);
    bus->delay_us(bus->ctx, BMI270_POST_DUMMY_READ_DELAY_US);

    bmi270_status_t status = bmi270_check_chip_id(bus);
    if (status != BMI270_OK) {
        return status;
    }

    /* Disable advanced power save before loading the config file — a
     * documented BMI270 prerequisite for the config-load sequence to
     * succeed. */
    if (!bus_write_u8(bus, BMI270_REG_PWR_CONF, 0x00)) {
        return BMI270_ERR_BUS_IO;
    }
    bus->delay_us(bus->ctx, BMI270_ADV_POWER_SAVE_OFF_DELAY_US);

    /* Prepare config load. */
    if (!bus_write_u8(bus, BMI270_REG_INIT_CTRL, 0x00)) {
        return BMI270_ERR_BUS_IO;
    }

    status = upload_config_file(bus, config_file_data, config_file_len);
    if (status != BMI270_OK) {
        return status;
    }

    /* Complete config load. */
    if (!bus_write_u8(bus, BMI270_REG_INIT_CTRL, 0x01)) {
        return BMI270_ERR_BUS_IO;
    }
    bus->delay_us(bus->ctx, BMI270_CONFIG_LOAD_DELAY_US);

    status = wait_for_config_load_ok(bus);
    if (status != BMI270_OK) {
        return status;
    }

    /* Enable accelerometer and gyroscope (not aux, not temp — this
     * driver doesn't use either). */
    if (!bus_write_u8(bus, BMI270_REG_PWR_CTRL,
                       BMI270_PWR_CTRL_ACC_EN | BMI270_PWR_CTRL_GYR_EN)) {
        return BMI270_ERR_BUS_IO;
    }

    /* Range: +-16g / +-2000 deg/s, matching VDPP_v1.0.md's Smart Pod
     * SENSOR_DATA payload spec exactly (see bmi270.h's bmi270_raw_sample_t
     * doc comment for why this means no firmware-side scaling is
     * needed). */
    if (!bus_write_u8(bus, BMI270_REG_ACC_RANGE, BMI270_ACC_RANGE_16G)) {
        return BMI270_ERR_BUS_IO;
    }
    if (!bus_write_u8(bus, BMI270_REG_GYR_RANGE, BMI270_GYR_RANGE_2000DPS)) {
        return BMI270_ERR_BUS_IO;
    }

    /* Output data rate + filter configuration, "performance" mode
     * (component 6.4 of docs/MANUFACTURING_CONFIGURATION.md's debug/
     * production distinction doesn't apply here — this is a data-quality
     * choice, not a security one; see bmi270_regs.h for the bit-level
     * justification). */
    uint8_t acc_conf = BMI270_ODR_100HZ | BMI270_ACC_BWP_NORMAL | BMI270_ACC_FILTER_PERF_HIGH;
    if (!bus_write_u8(bus, BMI270_REG_ACC_CONF, acc_conf)) {
        return BMI270_ERR_BUS_IO;
    }

    uint8_t gyr_conf = BMI270_ODR_100HZ | BMI270_GYR_BWP_NORMAL |
                        BMI270_GYR_NOISE_PERF_HIGH | BMI270_GYR_FILTER_PERF_HIGH;
    if (!bus_write_u8(bus, BMI270_REG_GYR_CONF, gyr_conf)) {
        return BMI270_ERR_BUS_IO;
    }

    /* Interrupt pins (INT1/INT2, wired per vikzar_config.h) are
     * deliberately left unconfigured: this driver polls on a timer
     * (matching components/vikzar_tasks/src/task_sensor_sample.c's
     * existing design) rather than using BMI270's own data-ready/FIFO
     * interrupts. Configuring INT1_IO_CTRL/INT2_IO_CTRL/INT_MAP_DATA is
     * future work if an interrupt-driven mode is ever adopted, not a
     * gap in this phase's scope. */

    dev->initialized = true;
    return BMI270_OK;
}

bmi270_status_t bmi270_read_raw(bmi270_dev_t *dev, bmi270_raw_sample_t *out) {
    if (dev == NULL || out == NULL || !dev->initialized) {
        return BMI270_ERR_INVALID_ARGUMENT;
    }

    uint8_t buf[BMI270_REG_DATA_BURST_LEN];
    if (!dev->bus.read(dev->bus.ctx, BMI270_REG_ACC_X_7_0, buf, sizeof(buf))) {
        return BMI270_ERR_BUS_IO;
    }

    out->accel_x = get_i16le(&buf[0]);
    out->accel_y = get_i16le(&buf[2]);
    out->accel_z = get_i16le(&buf[4]);
    out->gyro_x = get_i16le(&buf[6]);
    out->gyro_y = get_i16le(&buf[8]);
    out->gyro_z = get_i16le(&buf[10]);

    return BMI270_OK;
}
