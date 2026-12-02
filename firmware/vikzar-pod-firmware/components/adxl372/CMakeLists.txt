# ADXL372 high-g impact accelerometer driver.
#
# adxl372_core.c is pure ISO C99 (no REQUIRES needed for it specifically
# — same rationale as components/bmi270's/max17048's/fsr's core/glue
# split), but this component also contains the ESP-IDF-specific SPI glue
# (adxl372_spi.c), so the component as a whole needs REQUIRES below.
# adxl372_core.c's host-testability is exercised by compiling it
# directly with a host compiler in tools/host_tests, bypassing this file
# entirely — see tools/host_tests/run.sh.

idf_component_register(
    SRCS
        "src/adxl372_core.c"
        "src/adxl372_spi.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        driver
        esp_rom
        vikzar_config
        vikzar_log
)
