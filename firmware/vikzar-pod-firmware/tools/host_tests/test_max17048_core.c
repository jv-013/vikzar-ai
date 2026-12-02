/**
 * Host-side sanity tests for the MAX17048 driver core
 * (components/max17048/src/max17048_core.c), using an in-memory mock
 * bus — same rationale as test_bmi270_core.c: max17048_core.c is pure
 * ISO C99 against max17048_bus_if_t, so it compiles and runs natively
 * here today.
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "max17048.h"
#include "max17048_regs.h"

static int g_tests_run = 0;

#define RUN(test_fn)                            \
    do {                                         \
        printf("  RUN  %s\n", #test_fn);         \
        test_fn();                               \
        g_tests_run++;                           \
        printf("  OK   %s\n", #test_fn);         \
    } while (0)

#define ASSERT_FLOAT_NEAR(a, b, eps) assert(fabs((double)(a) - (double)(b)) < (eps))

/* --------------------------------------------------------------------- */
/* Mock bus                                                               */
/* --------------------------------------------------------------------- */

typedef struct {
    uint8_t regs[256];
    int transient_fail_reg;   /* -1 = none */
    int transient_fail_count; /* remaining forced failures before succeeding */
    int permanent_fail_reg;   /* -1 = none, always fails */
    int read_call_count;
    int write_call_count;
} mock_max17048_bus_t;

static void mock_reset(mock_max17048_bus_t *m) {
    memset(m, 0, sizeof(*m));
    m->transient_fail_reg = -1;
    m->permanent_fail_reg = -1;
    /* A plausible, non-zero/non-0xFFFF VERSION so init() succeeds by
     * default; individual tests override where they need a different
     * value. */
    m->regs[MAX17048_REG_VERSION] = 0x00;
    m->regs[MAX17048_REG_VERSION + 1] = 0x12;
}

static bool mock_read(void *ctx, uint8_t reg, uint8_t *out, size_t len) {
    mock_max17048_bus_t *m = (mock_max17048_bus_t *)ctx;
    m->read_call_count++;

    if ((int)reg == m->permanent_fail_reg) {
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
    mock_max17048_bus_t *m = (mock_max17048_bus_t *)ctx;
    m->write_call_count++;

    if ((int)reg == m->permanent_fail_reg) {
        return false;
    }
    if ((int)reg == m->transient_fail_reg && m->transient_fail_count > 0) {
        m->transient_fail_count--;
        return false;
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

static max17048_bus_if_t mock_bus_if(mock_max17048_bus_t *m) {
    max17048_bus_if_t bus;
    bus.read = mock_read;
    bus.write = mock_write;
    bus.delay_us = mock_delay_us;
    bus.ctx = m;
    return bus;
}

static void set_reg_u16(mock_max17048_bus_t *m, uint8_t reg, uint16_t value) {
    m->regs[reg] = (uint8_t)(value >> 8);
    m->regs[(uint8_t)(reg + 1)] = (uint8_t)(value & 0xFFu);
}

static uint16_t get_reg_u16(const mock_max17048_bus_t *m, uint8_t reg) {
    return (uint16_t)(((uint16_t)m->regs[reg] << 8) | (uint16_t)m->regs[(uint8_t)(reg + 1)]);
}

/* --------------------------------------------------------------------- */
/* Tests                                                                  */
/* --------------------------------------------------------------------- */

static void test_init_success(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;

    assert(max17048_init(&dev, &bus) == MAX17048_OK);
    assert(dev.initialized == true);
}

static void test_init_rejects_invalid_bus(void) {
    max17048_bus_if_t bus = {0};
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_ERR_INVALID_ARGUMENT);
    assert(max17048_init(NULL, &bus) == MAX17048_ERR_INVALID_ARGUMENT);
}

static void test_init_device_not_responding_zero(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    set_reg_u16(&m, MAX17048_REG_VERSION, 0x0000);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;

    assert(max17048_init(&dev, &bus) == MAX17048_ERR_DEVICE_NOT_RESPONDING);
    assert(dev.initialized == false);
}

static void test_init_device_not_responding_ff(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    set_reg_u16(&m, MAX17048_REG_VERSION, 0xFFFF);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;

    assert(max17048_init(&dev, &bus) == MAX17048_ERR_DEVICE_NOT_RESPONDING);
    assert(dev.initialized == false);
}

static void test_read_voltage_scaling(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    set_reg_u16(&m, MAX17048_REG_VCELL, 0xC000); /* 49152 * 78.125uV = 3.84V exactly */
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    float volts = 0.0f;
    assert(max17048_read_voltage(&dev, &volts) == MAX17048_OK);
    ASSERT_FLOAT_NEAR(volts, 3.84f, 0.001f);
}

static void test_read_soc_scaling(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    m.regs[MAX17048_REG_SOC] = 87;      /* integer percent */
    m.regs[MAX17048_REG_SOC + 1] = 128; /* 128/256 = 0.5 fractional */
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    float percent = 0.0f;
    assert(max17048_read_soc_percent(&dev, &percent) == MAX17048_OK);
    ASSERT_FLOAT_NEAR(percent, 87.5f, 0.001f);
}

static void test_charge_rate_classification(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    float rate = 0.0f;

    /* +10 LSB * 0.208 = 2.08 %/hr -> CHARGING */
    set_reg_u16(&m, MAX17048_REG_CRATE, (uint16_t)10);
    assert(max17048_read_charge_rate(&dev, &rate) == MAX17048_OK);
    ASSERT_FLOAT_NEAR(rate, 2.08f, 0.001f);

    max17048_battery_state_t state;
    assert(max17048_read_battery_state(&dev, &state) == MAX17048_OK);
    assert(state.charge_state == MAX17048_CHARGE_STATE_CHARGING);

    /* -10 LSB (two's complement) -> -2.08 %/hr -> DISCHARGING */
    set_reg_u16(&m, MAX17048_REG_CRATE, (uint16_t)(int16_t)-10);
    assert(max17048_read_battery_state(&dev, &state) == MAX17048_OK);
    ASSERT_FLOAT_NEAR(state.charge_rate_percent_per_hr, -2.08f, 0.001f);
    assert(state.charge_state == MAX17048_CHARGE_STATE_DISCHARGING);

    /* +1 LSB -> 0.208 %/hr, below the +-0.5 threshold -> IDLE_OR_FULL */
    set_reg_u16(&m, MAX17048_REG_CRATE, (uint16_t)1);
    assert(max17048_read_battery_state(&dev, &state) == MAX17048_OK);
    assert(state.charge_state == MAX17048_CHARGE_STATE_IDLE_OR_FULL);
}

static void test_read_battery_state_combined(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    set_reg_u16(&m, MAX17048_REG_VCELL, 0xC000);
    m.regs[MAX17048_REG_SOC] = 50;
    m.regs[MAX17048_REG_SOC + 1] = 0;
    set_reg_u16(&m, MAX17048_REG_CRATE, (uint16_t)0);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    max17048_battery_state_t state;
    assert(max17048_read_battery_state(&dev, &state) == MAX17048_OK);
    ASSERT_FLOAT_NEAR(state.voltage_v, 3.84f, 0.001f);
    ASSERT_FLOAT_NEAR(state.percent_soc, 50.0f, 0.001f);
    ASSERT_FLOAT_NEAR(state.charge_rate_percent_per_hr, 0.0f, 0.001f);
    assert(state.charge_state == MAX17048_CHARGE_STATE_IDLE_OR_FULL);
}

static void test_retry_succeeds_after_transient_failure(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    set_reg_u16(&m, MAX17048_REG_VCELL, 0xC000);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    /* Fails twice, succeeds on the 3rd attempt — exactly the documented
     * MAX17048_MAX_ATTEMPTS (3), the boundary that must still succeed. */
    m.transient_fail_reg = MAX17048_REG_VCELL;
    m.transient_fail_count = 2;
    m.read_call_count = 0;

    float volts = 0.0f;
    assert(max17048_read_voltage(&dev, &volts) == MAX17048_OK);
    ASSERT_FLOAT_NEAR(volts, 3.84f, 0.001f);
    assert(m.read_call_count == 3);
}

static void test_retry_exhausted_returns_bus_io_error(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    m.permanent_fail_reg = MAX17048_REG_VCELL;
    m.read_call_count = 0;

    float volts = 0.0f;
    assert(max17048_read_voltage(&dev, &volts) == MAX17048_ERR_BUS_IO);
    assert(m.read_call_count == 3); /* exactly MAX17048_MAX_ATTEMPTS, not more/fewer */
}

static void test_alert_active_and_clear(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    set_reg_u16(&m, MAX17048_REG_CONFIG, MAX17048_CONFIG_ALRT_BIT | 0x1C /* default ATHD */);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    bool active = false;
    assert(max17048_alert_is_active(&dev, &active) == MAX17048_OK);
    assert(active == true);

    assert(max17048_clear_alert(&dev) == MAX17048_OK);
    uint16_t config_after = get_reg_u16(&m, MAX17048_REG_CONFIG);
    assert((config_after & MAX17048_CONFIG_ALRT_BIT) == 0);
    assert((config_after & 0x1C) == 0x1C); /* other bits preserved by read-modify-write */

    assert(max17048_alert_is_active(&dev, &active) == MAX17048_OK);
    assert(active == false);
}

static void test_quick_start_writes_mode_register(void) {
    mock_max17048_bus_t m;
    mock_reset(&m);
    max17048_bus_if_t bus = mock_bus_if(&m);
    max17048_dev_t dev;
    assert(max17048_init(&dev, &bus) == MAX17048_OK);

    assert(max17048_quick_start(&dev) == MAX17048_OK);
    assert(get_reg_u16(&m, MAX17048_REG_MODE) == MAX17048_MODE_QUICK_START);
}

static void test_functions_reject_uninitialized_dev(void) {
    max17048_dev_t dev;
    memset(&dev, 0, sizeof(dev));
    dev.initialized = false;

    float f = 0.0f;
    bool b = false;
    max17048_battery_state_t state;

    assert(max17048_read_voltage(&dev, &f) == MAX17048_ERR_INVALID_ARGUMENT);
    assert(max17048_read_soc_percent(&dev, &f) == MAX17048_ERR_INVALID_ARGUMENT);
    assert(max17048_read_charge_rate(&dev, &f) == MAX17048_ERR_INVALID_ARGUMENT);
    assert(max17048_read_battery_state(&dev, &state) == MAX17048_ERR_INVALID_ARGUMENT);
    assert(max17048_alert_is_active(&dev, &b) == MAX17048_ERR_INVALID_ARGUMENT);
    assert(max17048_clear_alert(&dev) == MAX17048_ERR_INVALID_ARGUMENT);
    assert(max17048_quick_start(&dev) == MAX17048_ERR_INVALID_ARGUMENT);
}

int main(void) {
    printf("MAX17048 core host test suite\n");

    RUN(test_init_success);
    RUN(test_init_rejects_invalid_bus);
    RUN(test_init_device_not_responding_zero);
    RUN(test_init_device_not_responding_ff);
    RUN(test_read_voltage_scaling);
    RUN(test_read_soc_scaling);
    RUN(test_charge_rate_classification);
    RUN(test_read_battery_state_combined);
    RUN(test_retry_succeeds_after_transient_failure);
    RUN(test_retry_exhausted_returns_bus_io_error);
    RUN(test_alert_active_and_clear);
    RUN(test_quick_start_writes_mode_register);
    RUN(test_functions_reject_uninitialized_dev);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
