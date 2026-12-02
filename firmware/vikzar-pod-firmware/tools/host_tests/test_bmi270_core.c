/**
 * Host-side sanity tests for the BMI270 driver core
 * (components/bmi270/src/bmi270_core.c), using an in-memory mock bus
 * instead of real SPI/hardware — same rationale as test_vdpp.c and
 * test_state_machine.c: bmi270_core.c is pure ISO C99 depending only on
 * bmi270_bus_if_t, so it compiles and runs natively here today.
 *
 * The mock simulates a flat 256-byte BMI270 register file plus a few
 * counters for asserting on the config-file upload sequence specifically
 * (byte count and chunk count delivered to INIT_DATA), since the actual
 * Bosch config-file bytes aren't part of this repository (see
 * components/bmi270/include/bmi270_config_file.h) — these tests use a
 * synthetic placeholder blob to verify the *orchestration* logic
 * (addressing, chunking, sequencing) is correct, independent of the
 * blob's real content.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bmi270.h"
#include "bmi270_regs.h"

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
    uint8_t regs[256];
    bool internal_status_reports_ok;
    int internal_status_read_count;
    size_t init_data_bytes_written;
    int init_data_write_count;
    int fail_write_on_reg; /* -1 = never fail */
    int fail_read_on_reg;  /* -1 = never fail */
} mock_bmi270_bus_t;

static void mock_reset(mock_bmi270_bus_t *m) {
    memset(m, 0, sizeof(*m));
    m->regs[BMI270_REG_CHIP_ID] = BMI270_CHIP_ID_VALUE;
    m->internal_status_reports_ok = true;
    m->fail_write_on_reg = -1;
    m->fail_read_on_reg = -1;
}

static bool mock_read(void *ctx, uint8_t reg, uint8_t *out_data, size_t len) {
    mock_bmi270_bus_t *m = (mock_bmi270_bus_t *)ctx;

    if (reg == (uint8_t)m->fail_read_on_reg) {
        return false;
    }

    if (reg == BMI270_REG_INTERNAL_STATUS) {
        m->internal_status_read_count++;
        out_data[0] = m->internal_status_reports_ok ? BMI270_INTERNAL_STATUS_INIT_OK : 0x00;
        return true;
    }

    /* Flat register-address-indexed store covers both single-byte reads
     * and the 12-byte burst read starting at ACC_X_7_0. */
    for (size_t i = 0; i < len; i++) {
        out_data[i] = m->regs[(uint8_t)(reg + i)];
    }
    return true;
}

static bool mock_write(void *ctx, uint8_t reg, const uint8_t *data, size_t len) {
    mock_bmi270_bus_t *m = (mock_bmi270_bus_t *)ctx;

    if (reg == (uint8_t)m->fail_write_on_reg) {
        return false;
    }

    if (reg == BMI270_REG_INIT_DATA) {
        m->init_data_bytes_written += len;
        m->init_data_write_count++;
        return true;
    }

    for (size_t i = 0; i < len; i++) {
        m->regs[(uint8_t)(reg + i)] = data[i];
    }
    return true;
}

static void mock_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    (void)microseconds; /* no-op: host tests must run fast, not realtime */
}

static bmi270_bus_if_t mock_bus_if(mock_bmi270_bus_t *m) {
    bmi270_bus_if_t bus;
    bus.read = mock_read;
    bus.write = mock_write;
    bus.delay_us = mock_delay_us;
    bus.ctx = m;
    return bus;
}

/* Synthetic config blob — NOT the real Bosch data (see file header
 * comment). Sized to require multiple 32-byte upload chunks so the
 * chunking logic is actually exercised, not just the single-chunk path. */
#define TEST_CONFIG_LEN 100
static uint8_t g_test_config[TEST_CONFIG_LEN];

static void init_test_config(void) {
    for (size_t i = 0; i < TEST_CONFIG_LEN; i++) {
        g_test_config[i] = (uint8_t)(i & 0xFF);
    }
}

/* --------------------------------------------------------------------- */
/* Tests                                                                  */
/* --------------------------------------------------------------------- */

static void test_check_chip_id_success(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    bmi270_bus_if_t bus = mock_bus_if(&m);

    assert(bmi270_check_chip_id(&bus) == BMI270_OK);
}

static void test_check_chip_id_mismatch(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    m.regs[BMI270_REG_CHIP_ID] = 0x00;
    bmi270_bus_if_t bus = mock_bus_if(&m);

    assert(bmi270_check_chip_id(&bus) == BMI270_ERR_CHIP_ID_MISMATCH);
}

static void test_init_rejects_null_config(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    bmi270_bus_if_t bus = mock_bus_if(&m);
    bmi270_dev_t dev;

    assert(bmi270_init(&dev, &bus, NULL, 0) == BMI270_ERR_INVALID_ARGUMENT);
    assert(bmi270_init(&dev, &bus, g_test_config, 0) == BMI270_ERR_INVALID_ARGUMENT);
}

static void test_init_chip_id_mismatch_propagates(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    m.regs[BMI270_REG_CHIP_ID] = 0x00;
    bmi270_bus_if_t bus = mock_bus_if(&m);
    bmi270_dev_t dev;

    bmi270_status_t status = bmi270_init(&dev, &bus, g_test_config, TEST_CONFIG_LEN);
    assert(status == BMI270_ERR_CHIP_ID_MISMATCH);
    assert(dev.initialized == false);
    /* Must not have proceeded to config upload. */
    assert(m.init_data_write_count == 0);
}

static void test_init_happy_path(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    bmi270_bus_if_t bus = mock_bus_if(&m);
    bmi270_dev_t dev;

    bmi270_status_t status = bmi270_init(&dev, &bus, g_test_config, TEST_CONFIG_LEN);
    assert(status == BMI270_OK);
    assert(dev.initialized == true);

    /* Config file was fully uploaded, chunked at 32 bytes/write. */
    assert(m.init_data_bytes_written == TEST_CONFIG_LEN);
    assert(m.init_data_write_count == 4); /* 32+32+32+4 = 100 */

    /* Accel/gyro enabled. */
    assert(m.regs[BMI270_REG_PWR_CTRL] ==
           (BMI270_PWR_CTRL_ACC_EN | BMI270_PWR_CTRL_GYR_EN));

    /* Range matches VDPP_v1.0.md exactly: +-16g / +-2000 deg/s. */
    assert(m.regs[BMI270_REG_ACC_RANGE] == BMI270_ACC_RANGE_16G);
    assert(m.regs[BMI270_REG_GYR_RANGE] == BMI270_GYR_RANGE_2000DPS);

    /* ODR/filter config bytes match the documented bit layout. */
    uint8_t expected_acc_conf =
        BMI270_ODR_100HZ | BMI270_ACC_BWP_NORMAL | BMI270_ACC_FILTER_PERF_HIGH;
    assert(m.regs[BMI270_REG_ACC_CONF] == expected_acc_conf);

    uint8_t expected_gyr_conf = BMI270_ODR_100HZ | BMI270_GYR_BWP_NORMAL |
                                 BMI270_GYR_NOISE_PERF_HIGH | BMI270_GYR_FILTER_PERF_HIGH;
    assert(m.regs[BMI270_REG_GYR_CONF] == expected_gyr_conf);

    /* Advanced power save was disabled before config load. */
    assert(m.regs[BMI270_REG_PWR_CONF] == 0x00);
}

static void test_init_config_load_failure(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    m.internal_status_reports_ok = false; /* INTERNAL_STATUS never reaches "OK" */
    bmi270_bus_if_t bus = mock_bus_if(&m);
    bmi270_dev_t dev;

    bmi270_status_t status = bmi270_init(&dev, &bus, g_test_config, TEST_CONFIG_LEN);
    assert(status == BMI270_ERR_CONFIG_LOAD_FAILED);
    assert(dev.initialized == false);
    /* Polled the documented maximum number of times, not forever and not once. */
    assert(m.internal_status_read_count == 10);
}

static void test_init_bus_io_failure_propagates(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    m.fail_write_on_reg = BMI270_REG_PWR_CTRL; /* simulate an SPI failure mid-init */
    bmi270_bus_if_t bus = mock_bus_if(&m);
    bmi270_dev_t dev;

    bmi270_status_t status = bmi270_init(&dev, &bus, g_test_config, TEST_CONFIG_LEN);
    assert(status == BMI270_ERR_BUS_IO);
    assert(dev.initialized == false);
}

static void test_read_raw_before_init_rejected(void) {
    bmi270_dev_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.initialized = false;

    bmi270_raw_sample_t sample;
    assert(bmi270_read_raw(&dev, &sample) == BMI270_ERR_INVALID_ARGUMENT);
}

static void test_read_raw_decodes_little_endian(void) {
    mock_bmi270_bus_t m;
    mock_reset(&m);
    bmi270_bus_if_t bus = mock_bus_if(&m);
    bmi270_dev_t dev;
    assert(bmi270_init(&dev, &bus, g_test_config, TEST_CONFIG_LEN) == BMI270_OK);

    /* accel_x = 0x0102 -> [0x02, 0x01]
     * accel_y = -1     -> [0xFF, 0xFF]
     * accel_z = 16000  -> 16000 = 0x3E80 -> [0x80, 0x3E]
     * gyro_x  = -20000 -> (uint16_t)-20000 = 0xB1E0 -> [0xE0, 0xB1]
     * gyro_y  = 0       -> [0x00, 0x00]
     * gyro_z  = 32767   -> 0x7FFF -> [0xFF, 0x7F] */
    uint8_t burst[BMI270_REG_DATA_BURST_LEN] = {
        0x02, 0x01, 0xFF, 0xFF, 0x80, 0x3E, 0xE0, 0xB1, 0x00, 0x00, 0xFF, 0x7F,
    };
    for (size_t i = 0; i < sizeof(burst); i++) {
        m.regs[(uint8_t)(BMI270_REG_ACC_X_7_0 + i)] = burst[i];
    }

    bmi270_raw_sample_t sample;
    assert(bmi270_read_raw(&dev, &sample) == BMI270_OK);
    assert(sample.accel_x == 0x0102);
    assert(sample.accel_y == -1);
    assert(sample.accel_z == 16000);
    assert(sample.gyro_x == -20000);
    assert(sample.gyro_y == 0);
    assert(sample.gyro_z == 32767);
}

int main(void) {
    printf("BMI270 core host test suite\n");
    init_test_config();

    RUN(test_check_chip_id_success);
    RUN(test_check_chip_id_mismatch);
    RUN(test_init_rejects_null_config);
    RUN(test_init_chip_id_mismatch_propagates);
    RUN(test_init_happy_path);
    RUN(test_init_config_load_failure);
    RUN(test_init_bus_io_failure_propagates);
    RUN(test_read_raw_before_init_rejected);
    RUN(test_read_raw_decodes_little_endian);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
