# BMI270 IMU driver.
#
# bmi270_core.c is pure ISO C99 (no REQUIRES needed for it specifically —
# same rationale as components/vdpp and components/vikzar_state_machine),
# but this component also contains the ESP-IDF-specific SPI glue
# (bmi270_spi.c), so the component as a whole does need REQUIRES below.
# bmi270_core.c's host-testability is exercised by compiling it directly
# with a host compiler in tools/host_tests, bypassing this file entirely
# — see tools/host_tests/run.sh.
#
# bmi270_config_file.c (the Bosch-supplied configuration blob — see
# include/bmi270_config_file.h) is intentionally NOT listed below: it
# does not exist yet in this repository. Add it here once supplied.

idf_component_register(
    SRCS
        "src/bmi270_core.c"
        "src/bmi270_spi.c"
        # "src/bmi270_config_file.c"  # add once the real Bosch blob is supplied
    INCLUDE_DIRS
        "include"
    REQUIRES
        driver
        esp_rom
        vikzar_config
        vikzar_log
)
