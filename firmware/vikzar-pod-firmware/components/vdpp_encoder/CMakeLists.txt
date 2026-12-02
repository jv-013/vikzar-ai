# VDPP packet encoder — combines the four Smart Pod driver outputs into
# complete VDPP packets. Pure ISO C99 (no REQUIRES needed for the ESP-IDF
# build system's sake — same rationale as components/vdpp,
# components/vikzar_state_machine, and every other *_core.c file in this
# repo). REQUIRES below exist only to resolve the four drivers' and
# vdpp's public header include paths, not because this component uses
# any ESP-IDF API directly — it is fully host-testable, see
# tools/host_tests/run.sh.

idf_component_register(
    SRCS
        "src/vdpp_encoder.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        vdpp
        bmi270
        fsr
        adxl372
        max17048
        bioamp_candy
)
