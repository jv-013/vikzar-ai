# VDPP v1.0 protocol codec component.
#
# Deliberately has NO REQUIRES on any ESP-IDF/FreeRTOS component: this is
# pure ISO C99 so it can also be compiled and unit-tested on the host
# (see tools/host_tests at the project root).

idf_component_register(
    SRCS
        "src/vdpp_crc.c"
        "src/vdpp_codec.c"
        "src/vdpp_payloads.c"
    INCLUDE_DIRS
        "include"
)
