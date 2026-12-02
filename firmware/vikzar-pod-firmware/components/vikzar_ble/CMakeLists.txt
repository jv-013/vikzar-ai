# NimBLE GATT server component. REQUIRES "bt" for the ESP-IDF NimBLE host
# (host/ble_hs.h, nimble/nimble_port*.h, services/gap, services/gatt).
#
# Not built/verified in this environment (no ESP-IDF toolchain installed —
# see the top-level firmware README).

idf_component_register(
    SRCS
        "src/vikzar_ble.c"
        "src/vikzar_ble_gap.c"
        "src/vikzar_ble_gatt_svc.c"
        "src/vikzar_ble_transport_routing.c"
    INCLUDE_DIRS
        "include"
    PRIV_INCLUDE_DIRS
        "src"
    REQUIRES
        bt
        vdpp
        vikzar_config
        vikzar_log
)
