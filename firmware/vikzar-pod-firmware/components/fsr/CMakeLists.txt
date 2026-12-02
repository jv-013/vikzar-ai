# FSR (Force Sensing Resistor) driver.
#
# fsr_core.c is pure ISO C99 (no REQUIRES needed for it specifically —
# same rationale as components/bmi270's and components/max17048's
# core/glue split), but this component also contains the ESP-IDF-specific
# ADC glue (fsr_adc.c), so the component as a whole needs REQUIRES below.
# fsr_core.c's host-testability is exercised by compiling it directly
# with a host compiler in tools/host_tests, bypassing this file entirely
# — see tools/host_tests/run.sh.

idf_component_register(
    SRCS
        "src/fsr_core.c"
        "src/fsr_adc.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        esp_adc
        esp_rom
        vikzar_config
        vikzar_log
)
