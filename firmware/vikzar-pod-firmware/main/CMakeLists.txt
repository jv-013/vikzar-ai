idf_component_register(
    SRCS "vikzar_main.c"
    INCLUDE_DIRS "."
    REQUIRES
        nvs_flash
        vikzar_config
        vikzar_log
        vikzar_state_machine
        vikzar_ble
        vikzar_tasks
)
