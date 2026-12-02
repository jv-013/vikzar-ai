/**
 * On-target smoke test for the ADXL372 driver. Deliberately smaller in
 * scope than tools/host_tests/test_adxl372_core.c (the primary,
 * currently-executed regression suite for this driver's logic) — see
 * components/vdpp/test_apps/vdpp_test for why both exist.
 *
 * The device-ID check exercised here is also the single most useful
 * real-hardware test available without physical excitation of the
 * sensor: unlike BMI270/MAX17048, this is the first driver in the repo
 * sharing an SPI bus with another already-initialized device (BMI270),
 * so a passing DEVID/PARTID read here also incidentally confirms the
 * shared-bus CS/mode configuration didn't collide with BMI270's.
 */

#include "unity.h"

#include "adxl372.h"
#include "adxl372_spi.h"

TEST_CASE("ADXL372 identifies correctly and initializes over the shared SPI bus",
          "[adxl372]") {
    adxl372_bus_if_t bus;
    TEST_ASSERT_TRUE_MESSAGE(adxl372_spi_bus_init(&bus),
                              "SPI bus/device init failed — check wiring against "
                              "vikzar_config.h's VIKZAR_PIN_ADXL372_CS and the "
                              "production PCB schematic");

    adxl372_status_t status = adxl372_check_device_id(&bus);
    TEST_ASSERT_EQUAL_MESSAGE(
        ADXL372_OK, status,
        "DEVID/PARTID mismatch or bus I/O failure — if this fails while BMI270's "
        "equivalent test passes, suspect this driver's SPI command-byte framing "
        "(adxl372_regs.h's confidence disclosure flags this as the single most "
        "likely wrong assumption in this driver) before suspecting wiring");

    adxl372_dev_t dev;
    TEST_ASSERT_EQUAL(ADXL372_OK, adxl372_init(&dev, &bus));

    adxl372_raw_sample_t sample;
    TEST_ASSERT_EQUAL(ADXL372_OK, adxl372_read_raw(&dev, &sample));
    /* No assertion on the sample's value: at rest, gravity alone should
     * read roughly +-1g on whichever axis is vertical (~1g / 100mg-LSB
     * =~ 10 counts) — small relative to this part's +-2048-count full
     * scale, and this is a wiring/bring-up smoke test, not a calibration
     * check. */
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
