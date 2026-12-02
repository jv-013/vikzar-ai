#include "vikzar_log.h"

#include "vikzar_config.h"

void vikzar_log_startup_banner(void) {
    const char *role =
        (vikzar_config_device_role() == VIKZAR_ROLE_SMART_POD) ? "SMART_POD" : "EMG_BAND";
    const char *laterality =
        (vikzar_config_laterality() == VIKZAR_LATERALITY_LEFT) ? "LEFT" : "RIGHT";

    VIKZAR_LOGI(VIKZAR_LOG_TAG_MAIN,
                "Vikzar Pod Firmware starting | role=%s laterality=%s "
                "name_prefix=%s vdpp=1.0",
                role, laterality, vikzar_config_ble_device_name_prefix());
}
