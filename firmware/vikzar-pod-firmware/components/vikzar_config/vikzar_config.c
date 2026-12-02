#include "vikzar_config.h"

#include "sdkconfig.h"

vikzar_device_role_t vikzar_config_device_role(void) {
#if CONFIG_VIKZAR_DEVICE_ROLE_EMG_BAND
    return VIKZAR_ROLE_EMG_BAND;
#else
    return VIKZAR_ROLE_SMART_POD;
#endif
}

vikzar_laterality_t vikzar_config_laterality(void) {
#if CONFIG_VIKZAR_LATERALITY_RIGHT
    return VIKZAR_LATERALITY_RIGHT;
#else
    return VIKZAR_LATERALITY_LEFT;
#endif
}

vdpp_device_identifier_t vikzar_config_vdpp_device_identifier(void) {
    vikzar_device_role_t role = vikzar_config_device_role();
    vikzar_laterality_t lat = vikzar_config_laterality();

    if (role == VIKZAR_ROLE_SMART_POD) {
        return (lat == VIKZAR_LATERALITY_LEFT) ? VDPP_DEVICE_SMART_POD_LEFT
                                                : VDPP_DEVICE_SMART_POD_RIGHT;
    }
    return (lat == VIKZAR_LATERALITY_LEFT) ? VDPP_DEVICE_EMG_BAND_LEFT
                                            : VDPP_DEVICE_EMG_BAND_RIGHT;
}

vdpp_mount_location_t vikzar_config_default_mount_location(void) {
#if CONFIG_VIKZAR_MOUNT_LOCATION_SHIN_GUARD
    return VDPP_MOUNT_SHIN_GUARD;
#elif CONFIG_VIKZAR_MOUNT_LOCATION_COMPRESSION_SLEEVE
    return VDPP_MOUNT_COMPRESSION_SLEEVE;
#elif CONFIG_VIKZAR_MOUNT_LOCATION_THIGH_BAND
    return VDPP_MOUNT_THIGH_BAND;
#elif CONFIG_VIKZAR_MOUNT_LOCATION_COMPRESSION_SHORTS
    return VDPP_MOUNT_COMPRESSION_SHORTS;
#else
    return VDPP_MOUNT_UNSPECIFIED;
#endif
}

const char *vikzar_config_ble_device_name_prefix(void) {
    vikzar_device_role_t role = vikzar_config_device_role();
    vikzar_laterality_t lat = vikzar_config_laterality();

    if (role == VIKZAR_ROLE_SMART_POD) {
        return (lat == VIKZAR_LATERALITY_LEFT) ? "VKZ-POD-L" : "VKZ-POD-R";
    }
    return (lat == VIKZAR_LATERALITY_LEFT) ? "VKZ-EMG-L" : "VKZ-EMG-R";
}

const char *vikzar_config_dis_model_number(void) {
    /* 11_PRODUCTION_BLE_GATT_SPECIFICATION.md section 2.3.A */
    vikzar_device_role_t role = vikzar_config_device_role();
    return (role == VIKZAR_ROLE_SMART_POD) ? "Universal Pod v1" : "EMG Band v1";
}

uint32_t vikzar_config_sample_interval_us(void) {
    vikzar_device_role_t role = vikzar_config_device_role();
    return (role == VIKZAR_ROLE_SMART_POD) ? VIKZAR_SAMPLE_INTERVAL_US
                                            : VIKZAR_EMG_SAMPLE_INTERVAL_US;
}

size_t vikzar_config_stream_batch_size(void) {
    vikzar_device_role_t role = vikzar_config_device_role();
    return (role == VIKZAR_ROLE_SMART_POD) ? VIKZAR_SMART_POD_STREAM_BATCH_SIZE
                                            : VIKZAR_EMG_STREAM_BATCH_SIZE;
}
