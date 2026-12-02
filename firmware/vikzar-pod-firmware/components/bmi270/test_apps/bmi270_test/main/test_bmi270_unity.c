/**
 * On-target smoke test for the BMI270 driver. Deliberately smaller in
 * scope than tools/host_tests/test_bmi270_core.c (the primary,
 * currently-executed regression suite for this driver's logic) — see
 * components/vdpp/test_apps/vdpp_test for why both exist.
 *
 * Only exercises bmi270_check_chip_id(), not the full bmi270_init()
 * sequence: init requires the real Bosch configuration file
 * (components/bmi270/include/bmi270_config_file.h), which is not part of
 * this repository yet. This test still verifies real SPI wiring/CS/mode
 * against real silicon — CHIP_ID is readable before any config-file
 * upload — so it's a meaningful hardware smoke test on its own, and a
 * useful first thing to run once a board exists, independent of the
 * config-file dependency being resolved.
 */

#include "unity.h"

#include "bmi270.h"
#include "bmi270_spi.h"

TEST_CASE("BMI270 CHIP_ID reads back the expected value over real SPI", "[bmi270]") {
    bmi270_bus_if_t bus;
    TEST_ASSERT_TRUE_MESSAGE(bmi270_spi_bus_init(&bus),
                              "SPI bus/device init failed — check wiring against "
                              "vikzar_config.h's VIKZAR_PIN_SPI_*/VIKZAR_PIN_BMI270_* "
                              "and the production PCB schematic");

    bmi270_status_t status = bmi270_check_chip_id(&bus);
    TEST_ASSERT_EQUAL_MESSAGE(BMI270_OK, status,
                               "CHIP_ID mismatch or bus I/O failure — see bmi270_status_t "
                               "for which, and cross-check register map against the "
                               "BMI270 datasheet per this component's disclosed caveat");
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
