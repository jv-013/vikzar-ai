/**
 * On-target smoke test for the MAX17048 driver. Deliberately smaller in
 * scope than tools/host_tests/test_max17048_core.c (the primary,
 * currently-executed regression suite for this driver's logic) — see
 * components/vdpp/test_apps/vdpp_test for why both exist.
 *
 * Unlike BMI270, MAX17048 needs no external configuration blob to
 * function — it's self-configuring at power-on — so this test exercises
 * the real init + a real battery-state read, not just a presence check.
 */

#include "unity.h"

#include "max17048.h"
#include "max17048_i2c.h"

TEST_CASE("MAX17048 initializes and reads a plausible battery state over real I2C",
          "[max17048]") {
    max17048_bus_if_t bus;
    TEST_ASSERT_TRUE_MESSAGE(max17048_i2c_bus_init(&bus),
                              "I2C bus/device init failed — check wiring against "
                              "vikzar_config.h's VIKZAR_PIN_I2C_*/VIKZAR_I2C_PORT "
                              "and the production PCB schematic");

    max17048_dev_t dev;
    max17048_status_t status = max17048_init(&dev, &bus);
    TEST_ASSERT_EQUAL_MESSAGE(MAX17048_OK, status,
                               "init failed — MAX17048_ERR_DEVICE_NOT_RESPONDING means "
                               "VERSION read as 0x0000/0xFFFF, check SDA/SCL wiring and "
                               "pull-ups; MAX17048_ERR_BUS_IO means retries exhausted");

    max17048_battery_state_t state;
    TEST_ASSERT_EQUAL(MAX17048_OK, max17048_read_battery_state(&dev, &state));

    /* Sanity bounds on a real Li-Po cell, not exact-value assertions —
     * this is a wiring/bring-up smoke test, not a calibration check. */
    TEST_ASSERT_TRUE(state.voltage_v > 2.5f && state.voltage_v < 4.5f);
    TEST_ASSERT_TRUE(state.percent_soc >= 0.0f && state.percent_soc <= 100.5f);
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
