# MAX17048 fuel gauge driver.
#
# max17048_core.c is pure ISO C99 (no REQUIRES needed for it specifically
# — same rationale as components/bmi270's core/spi split), but this
# component also contains the ESP-IDF-specific I2C glue
# (max17048_i2c.c), so the component as a whole needs REQUIRES below.
# max17048_core.c's host-testability is exercised by compiling it
# directly with a host compiler in tools/host_tests, bypassing this file
# entirely — see tools/host_tests/run.sh.

idf_component_register(
    SRCS
        "src/max17048_core.c"
        "src/max17048_i2c.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        driver
        esp_rom
        vikzar_config
        vikzar_log
)
