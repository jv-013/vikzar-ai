# BioAmp Candy (analog EMG) driver.
#
# bioamp_candy_core.c is pure ISO C99 (no REQUIRES needed for it
# specifically — same rationale as components/fsr's core/glue split),
# but this component also contains the ESP-IDF-specific ADC glue
# (bioamp_candy_adc.c), so the component as a whole needs REQUIRES
# below. bioamp_candy_core.c's host-testability is exercised by
# compiling it directly with a host compiler in tools/host_tests,
# bypassing this file entirely — see tools/host_tests/run.sh.

idf_component_register(
    SRCS
        "src/bioamp_candy_core.c"
        "src/bioamp_candy_adc.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        esp_adc
        esp_rom
        vikzar_config
        vikzar_log
)
