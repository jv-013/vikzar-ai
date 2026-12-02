/**
 * Host-side sanity tests for the ADXL372 driver core
 * (components/adxl372/src/adxl372_core.c), using an in-memory mock bus
 * — same rationale as test_bmi270_core.c/test_max17048_core.c/
 * test_fsr_core.c: adxl372_core.c is pure ISO C99 against
 * adxl372_bus_if_t, so it compiles and runs natively here today.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "adxl372.h"
#include "adxl372_regs.h"

static int g_tests_run = 0;

#define RUN(test_fn)                            \
    do {                                         \
        printf("  RUN  %s\n", #test_fn);         \
        test_fn();                               \
        g_tests_run++;                           \
        printf("  OK   %s\n", #test_fn);         \
    } while (0)

/* --------------------------------------------------------------------- */
/* Mock bus — includes a write-order log so init()'s "standby before     */
/* config, measurement mode last" sequencing can actually be verified,   */
/* not just the final register values.                                  */
/* --------------------------------------------------------------------- */

#define WRITE_LOG_CAPACITY 32

typedef struct {
    uint8_t regs[256];
    int fail_read_on_reg;    /* -1 = never */
    int fail_write_on_reg;   /* -1 = never */
    int transient_fail_reg;  /* -1 = none */
    int transient_fail_count;
    int read_call_count;
    int write_call_count;
    uint8_t write_log_regs[WRITE_LOG_CAPACITY];
    uint8_t write_log_values[WRITE_LOG_CAPACITY];
    int write_log_count;
} mock_adxl372_bus_t;

static void mock_reset(mock_adxl372_bus_t *m) {
    memset(m, 0, sizeof(*m));
    m->fail_read_on_reg = -1;
    m->fail_write_on_reg = -1;
    m->transient_fail_reg = -1;
    m->regs[ADXL372_REG_DEVID_AD] = ADXL372_DEVID_AD_VALUE;
    m->regs[ADXL372_REG_DEVID_MST] = ADXL372_DEVID_MST_VALUE;
    m->regs[ADXL372_REG_PARTID] = ADXL372_PARTID_VALUE;
}

static bool mock_read(void *ctx, uint8_t reg, uint8_t *out, size_t len) {
    mock_adxl372_bus_t *m = (mock_adxl372_bus_t *)ctx;
    m->read_call_count++;

    if ((int)reg == m->fail_read_on_reg) {
        return false;
    }
    if ((int)reg == m->transient_fail_reg && m->transient_fail_count > 0) {
        m->transient_fail_count--;
        return false;
    }

    for (size_t i = 0; i < len; i++) {
        out[i] = m->regs[(uint8_t)(reg + i)];
    }
    return true;
}

static bool mock_write(void *ctx, uint8_t reg, const uint8_t *data, size_t len) {
    mock_adxl372_bus_t *m = (mock_adxl372_bus_t *)ctx;
    m->write_call_count++;

    if ((int)reg == m->fail_write_on_reg) {
        return false;
    }
    if ((int)reg == m->transient_fail_reg && m->transient_fail_count > 0) {
        m->transient_fail_count--;
        return false;
    }

    for (size_t i = 0; i < len; i++) {
        m->regs[(uint8_t)(reg + i)] = data[i];
    }

    if (len == 1 && m->write_log_count < WRITE_LOG_CAPACITY) {
        m->write_log_regs[m->write_log_count] = reg;
        m->write_log_values[m->write_log_count] = data[0];
        m->write_log_count++;
    }

    return true;
}

static void mock_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    (void)microseconds; /* no-op: host tests must run fast, not realtime */
}

static adxl372_bus_if_t mock_bus_if(mock_adxl372_bus_t *m) {
    adxl372_bus_if_t bus;
    bus.read = mock_read;
    bus.write = mock_write;
    bus.delay_us = mock_delay_us;
    bus.ctx = m;
    return bus;
}

static int find_log_index(const mock_adxl372_bus_t *m, uint8_t reg, uint8_t value) {
    for (int i = 0; i < m->write_log_count; i++) {
        if (m->write_log_regs[i] == reg && m->write_log_values[i] == value) {
            return i;
        }
    }
    return -1;
}

/* --------------------------------------------------------------------- */
/* Tests                                                                  */
/* --------------------------------------------------------------------- */

static void test_check_device_id_success(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    adxl372_bus_if_t bus = mock_bus_if(&m);

    assert(adxl372_check_device_id(&bus) == ADXL372_OK);
}

static void test_check_device_id_mismatch(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    m.regs[ADXL372_REG_PARTID] = 0x00; /* wrong */
    adxl372_bus_if_t bus = mock_bus_if(&m);

    assert(adxl372_check_device_id(&bus) == ADXL372_ERR_DEVICE_ID_MISMATCH);
}

static void test_init_rejects_invalid_bus(void) {
    adxl372_bus_if_t bus = {0};
    adxl372_dev_t dev;
    assert(adxl372_init(&dev, &bus) == ADXL372_ERR_INVALID_ARGUMENT);
    assert(adxl372_init(NULL, &bus) == ADXL372_ERR_INVALID_ARGUMENT);
}

static void test_init_device_id_mismatch_propagates(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    m.regs[ADXL372_REG_DEVID_AD] = 0x00;
    adxl372_bus_if_t bus = mock_bus_if(&m);
    adxl372_dev_t dev;

    assert(adxl372_init(&dev, &bus) == ADXL372_ERR_DEVICE_ID_MISMATCH);
    assert(dev.initialized == false);
    assert(m.write_call_count == 0); /* must not proceed to configuration */
}

static void test_init_happy_path_register_values(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    adxl372_bus_if_t bus = mock_bus_if(&m);
    adxl372_dev_t dev;

    assert(adxl372_init(&dev, &bus) == ADXL372_OK);
    assert(dev.initialized == true);

    assert(m.regs[ADXL372_REG_POWER_CTL] == ADXL372_MODE_MEASURE); /* final state */
    assert(m.regs[ADXL372_REG_TIMING] == ADXL372_ODR_1600HZ);
    assert(m.regs[ADXL372_REG_INT1_MAP] == ADXL372_INT_MAP_DATA_RDY);
    assert(m.regs[ADXL372_REG_INT2_MAP] == 0x00);
}

static void test_init_configures_registers_before_entering_measurement_mode(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    adxl372_bus_if_t bus = mock_bus_if(&m);
    adxl372_dev_t dev;

    assert(adxl372_init(&dev, &bus) == ADXL372_OK);

    /* Must enter standby first. */
    int standby_index = find_log_index(&m, ADXL372_REG_POWER_CTL, ADXL372_MODE_STANDBY);
    assert(standby_index == 0);

    /* TIMING/INT1_MAP/INT2_MAP writes must happen while still in
     * standby, i.e. before the final measurement-mode write. */
    int timing_index = find_log_index(&m, ADXL372_REG_TIMING, ADXL372_ODR_1600HZ);
    int int1_index = find_log_index(&m, ADXL372_REG_INT1_MAP, ADXL372_INT_MAP_DATA_RDY);
    int int2_index = find_log_index(&m, ADXL372_REG_INT2_MAP, 0x00);
    int measure_index = find_log_index(&m, ADXL372_REG_POWER_CTL, ADXL372_MODE_MEASURE);

    assert(timing_index > standby_index && timing_index < measure_index);
    assert(int1_index > standby_index && int1_index < measure_index);
    assert(int2_index > standby_index && int2_index < measure_index);

    /* Measurement mode is the last thing init() does. */
    assert(measure_index == m.write_log_count - 1);
}

static void test_init_bus_io_failure_propagates(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    m.fail_write_on_reg = ADXL372_REG_TIMING;
    adxl372_bus_if_t bus = mock_bus_if(&m);
    adxl372_dev_t dev;

    assert(adxl372_init(&dev, &bus) == ADXL372_ERR_BUS_IO);
    assert(dev.initialized == false);
    /* Must not have proceeded to enter measurement mode. */
    assert(m.regs[ADXL372_REG_POWER_CTL] == ADXL372_MODE_STANDBY);
}

static void test_read_raw_positive_negative_zero(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    adxl372_bus_if_t bus = mock_bus_if(&m);
    adxl372_dev_t dev;
    assert(adxl372_init(&dev, &bus) == ADXL372_OK);

    /* X = +100 (0x064): DATA_H=0x06, DATA_L=0x40 */
    m.regs[ADXL372_REG_XDATA_H] = 0x06;
    m.regs[ADXL372_REG_XDATA_L] = 0x40;
    /* Y = -50 (12-bit two's complement 0xFCE): DATA_H=0xFC, DATA_L=0xE0 */
    m.regs[ADXL372_REG_YDATA_H] = 0xFC;
    m.regs[ADXL372_REG_YDATA_L] = 0xE0;
    /* Z = 0 */
    m.regs[ADXL372_REG_ZDATA_H] = 0x00;
    m.regs[ADXL372_REG_ZDATA_L] = 0x00;

    adxl372_raw_sample_t sample;
    assert(adxl372_read_raw(&dev, &sample) == ADXL372_OK);
    assert(sample.x == 100);
    assert(sample.y == -50);
    assert(sample.z == 0);
}

static void test_read_raw_rejects_uninitialized(void) {
    adxl372_dev_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.initialized = false;

    adxl372_raw_sample_t sample;
    assert(adxl372_read_raw(&dev, &sample) == ADXL372_ERR_INVALID_ARGUMENT);
}

static void test_self_test_enable_disable(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    adxl372_bus_if_t bus = mock_bus_if(&m);
    adxl372_dev_t dev;
    assert(adxl372_init(&dev, &bus) == ADXL372_OK);

    assert(adxl372_set_self_test(&dev, true) == ADXL372_OK);
    assert(m.regs[ADXL372_REG_SELF_TEST] == ADXL372_SELF_TEST_ST_BIT);

    assert(adxl372_set_self_test(&dev, false) == ADXL372_OK);
    assert(m.regs[ADXL372_REG_SELF_TEST] == 0x00);
}

static void test_self_test_rejects_uninitialized(void) {
    adxl372_dev_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.initialized = false;

    assert(adxl372_set_self_test(&dev, true) == ADXL372_ERR_INVALID_ARGUMENT);
}

static void test_retry_succeeds_after_transient_failure(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    adxl372_bus_if_t bus = mock_bus_if(&m);

    /* Fails twice, succeeds on the 3rd attempt (exactly ADXL372_MAX_ATTEMPTS). */
    m.transient_fail_reg = ADXL372_REG_DEVID_AD;
    m.transient_fail_count = 2;
    m.read_call_count = 0;

    assert(adxl372_check_device_id(&bus) == ADXL372_OK);
    assert(m.read_call_count == 3);
}

static void test_retry_exhausted_returns_bus_io_error(void) {
    mock_adxl372_bus_t m;
    mock_reset(&m);
    m.fail_read_on_reg = ADXL372_REG_DEVID_AD;
    adxl372_bus_if_t bus = mock_bus_if(&m);

    assert(adxl372_check_device_id(&bus) == ADXL372_ERR_BUS_IO);
    assert(m.read_call_count == 3); /* exactly ADXL372_MAX_ATTEMPTS */
}

int main(void) {
    printf("ADXL372 core host test suite\n");

    RUN(test_check_device_id_success);
    RUN(test_check_device_id_mismatch);
    RUN(test_init_rejects_invalid_bus);
    RUN(test_init_device_id_mismatch_propagates);
    RUN(test_init_happy_path_register_values);
    RUN(test_init_configures_registers_before_entering_measurement_mode);
    RUN(test_init_bus_io_failure_propagates);
    RUN(test_read_raw_positive_negative_zero);
    RUN(test_read_raw_rejects_uninitialized);
    RUN(test_self_test_enable_disable);
    RUN(test_self_test_rejects_uninitialized);
    RUN(test_retry_succeeds_after_transient_failure);
    RUN(test_retry_exhausted_returns_bus_io_error);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
