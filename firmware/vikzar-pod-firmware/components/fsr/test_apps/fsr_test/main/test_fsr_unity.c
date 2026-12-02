/**
 * On-target smoke test for the FSR driver. Deliberately smaller in scope
 * than tools/host_tests/test_fsr_core.c (the primary, currently-executed
 * regression suite for this driver's logic) — see
 * components/vdpp/test_apps/vdpp_test for why both exist.
 *
 * FSRs have no digital identity to check (unlike BMI270's CHIP_ID or
 * MAX17048's VERSION), so this test simply confirms ADC init succeeds
 * and every channel reads a value inside the configured 12-bit range —
 * a real reading (finger-pressing a zone should visibly move the value
 * between runs) is a manual bring-up check, not something this
 * automated test can assert on without physical interaction.
 */

#include "unity.h"

#include "fsr.h"
#include "fsr_adc.h"

TEST_CASE("FSR ADC initializes and all three channels read in range", "[fsr]") {
    fsr_bus_if_t bus;
    TEST_ASSERT_TRUE_MESSAGE(fsr_adc_bus_init(&bus),
                              "ADC bus/channel init failed — check wiring against "
                              "vikzar_config.h's VIKZAR_PIN_FSR1/2/3 and the "
                              "production PCB schematic");

    fsr_dev_t dev;
    TEST_ASSERT_EQUAL(FSR_OK, fsr_init(&dev, &bus));

    fsr_reading_t reading;
    fsr_status_t status = fsr_read_all(&dev, &reading);
    TEST_ASSERT_EQUAL_MESSAGE(FSR_OK, status,
                               "read failed — FSR_ERR_OUT_OF_RANGE means the ADC "
                               "returned something outside 0-4095 (check "
                               "VIKZAR_ADC_ATTEN/BITWIDTH config); FSR_ERR_BUS_IO "
                               "means retries exhausted on the underlying ADC read");

    TEST_ASSERT_TRUE(reading.fsr_1 <= 4095);
    TEST_ASSERT_TRUE(reading.fsr_2 <= 4095);
    TEST_ASSERT_TRUE(reading.fsr_3 <= 4095);
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
