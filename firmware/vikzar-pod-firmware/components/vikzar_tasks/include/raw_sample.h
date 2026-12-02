/**
 * In-memory sample handed from Task_SensorSample to Task_PacketEncoder via
 * xSensorQueue (12_ESP32_FIRMWARE_ARCHITECTURE.md section 3).
 *
 * Which union member is valid is determined by the firmware's compile-time
 * device role (vikzar_config_device_role()) — a single flashed unit is
 * always exactly one role, so there is no need to carry a runtime
 * discriminant through the hot path.
 */

#ifndef VIKZAR_RAW_SAMPLE_H
#define VIKZAR_RAW_SAMPLE_H

#include <stdint.h>

#include "vdpp_payloads.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t sequence_number;
    uint64_t device_timestamp_ms;
    union {
        vdpp_smart_pod_sensor_data_t smart_pod;
        vdpp_emg_band_sensor_data_t emg_band;
    } payload;
} vikzar_raw_sample_t;

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_RAW_SAMPLE_H */
