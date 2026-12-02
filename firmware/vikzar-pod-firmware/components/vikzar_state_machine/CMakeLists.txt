# Pure ISO C99, no REQUIRES — same rationale as components/vdpp/CMakeLists.txt.

idf_component_register(
    SRCS "src/vikzar_state_machine.c"
    INCLUDE_DIRS "include"
)
