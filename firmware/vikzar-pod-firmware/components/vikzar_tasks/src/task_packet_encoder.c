/**
 * Task_PacketEncoder — 12_ESP32_FIRMWARE_ARCHITECTURE.md section 3, row 2:
 * "Pops RawSample, formats VDPP v1.0 packet, computes CRC-16, pushes byte
 * array to xBLETxQueue."
 */

#include "freertos/task.h"

#include "vdpp.h"
#include "vdpp_payloads.h"
#include "vikzar_config.h"
#include "vikzar_log.h"
#include "vikzar_tasks_internal.h"

static void build_and_enqueue(const vikzar_raw_sample_t *sample) {
    uint8_t payload[VDPP_MAX_PAYLOAD_SIZE];
    size_t payload_len;
    vdpp_status_t pack_status;

    if (vikzar_config_device_role() == VIKZAR_ROLE_SMART_POD) {
        payload_len = VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA;
        pack_status = vdpp_pack_smart_pod_sensor_data(&sample->payload.smart_pod, payload,
                                                        sizeof(payload));
    } else {
        payload_len = VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA;
        pack_status = vdpp_pack_emg_band_sensor_data(&sample->payload.emg_band, payload,
                                                       sizeof(payload));
    }

    if (pack_status != VDPP_OK) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_TASK_ENCODER, "payload pack failed, status=%d", pack_status);
        return;
    }

    uint8_t status_flags = 0;
    if (vikzar_state_machine_current(g_vikzar_state_machine) == VIKZAR_STATE_RECORDING) {
        status_flags |= VDPP_STATUS_FLAG_RECORDING_ACTIVE;
    }
    /* TODO(hardware): OR in VDPP_STATUS_FLAG_LOW_BATTERY / _CHARGING /
     * _SENSOR_FAULT / _TIME_SYNCHRONIZED once battery/fault/time-sync
     * state is tracked by real drivers instead of stubs. */

    vdpp_header_t header = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_SENSOR_DATA,
        .device_identifier = vikzar_config_vdpp_device_identifier(),
        .mount_location = vikzar_config_default_mount_location(),
        .status_flags = status_flags,
        .sequence_number = sample->sequence_number,
        .device_timestamp_ms = sample->device_timestamp_ms,
    };

    vikzar_vdpp_packet_buffer_t out;
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&header, payload, payload_len, out.data, sizeof(out.data),
                                      &build_status);
    if (build_status != VDPP_OK || total == 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_TASK_ENCODER, "packet build failed, status=%d", build_status);
        return;
    }
    out.len = total;

    if (xQueueSend(g_vikzar_ble_tx_queue, &out, 0) != pdTRUE) {
        /* Peer not consuming fast enough (disconnected, congested link).
         * Drop rather than block the encoder on a stalled BLE link. */
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_ENCODER, "xBLETxQueue full, dropped seq=%lu",
                    (unsigned long)sample->sequence_number);
    }
}

static void task_packet_encoder_main(void *arg) {
    (void)arg;
    vikzar_raw_sample_t sample;

    for (;;) {
        if (xQueueReceive(g_vikzar_sensor_queue, &sample, portMAX_DELAY) == pdTRUE) {
            build_and_enqueue(&sample);
        }
    }
}

void vikzar_task_packet_encoder_start(void) {
    BaseType_t ok = xTaskCreatePinnedToCore(
        task_packet_encoder_main, "Task_PacketEncoder", VIKZAR_TASK_PACKET_ENCODER_STACK_BYTES,
        NULL, VIKZAR_TASK_PACKET_ENCODER_PRIORITY, NULL, VIKZAR_TASK_CORE_ID);
    configASSERT(ok == pdPASS);
}
