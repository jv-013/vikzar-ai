/**
 * Task_CommandProcessor — 12_ESP32_FIRMWARE_ARCHITECTURE.md section 3,
 * row 4: "Processes incoming COMMAND_REQ (Time Sync, Start/Stop) and
 * emits COMMAND_ACK." Drains g_vikzar_command_queue, which vikzar_ble's
 * NimBLE-host-context write callback feeds (see vikzar_tasks_init.c) —
 * this task does the actual (potentially slower, e.g. indicate-and-wait)
 * work off of the host task.
 *
 * VDPP_v1.0.md section 5.4 tables each command's payload as command-id-
 * exclusive (e.g. "TIME_SYNC_REQUEST — Payload (L=8B): laptop_timestamp_ms"),
 * but a command_id byte has to live somewhere for the receiver to know
 * which of the five commands it got — packet_type alone (0x04
 * COMMAND_REQ) doesn't distinguish them, and the header has no dedicated
 * command_id field. Resolved here the same way as the RECORDING/
 * STOP_CAPTURE state-machine ambiguity (see vikzar_state_machine.h):
 * command_id is payload byte 0, and every VDPP_PAYLOAD_LEN_* constant for
 * command sub-payloads (see vdpp.h) describes the bytes *after* it. So a
 * TIME_SYNC_REQUEST COMMAND_REQ's total VDPP payload_length is
 * 1 + VDPP_PAYLOAD_LEN_TIME_SYNC_REQUEST = 9, not the 8 the table shows.
 *
 * COMMAND_ACK payloads are only specified for TIME_SYNC_RESPONSE
 * (command_id 0x02). START_CAPTURE/STOP_CAPTURE/ENTER_DEEP_SLEEP have no
 * documented ACK payload, so this implementation acks them with just the
 * echoed command_id byte (payload length 1) — a minimal, spec-compatible
 * default, not a documented requirement.
 */

#include <string.h>

#include "freertos/task.h"

#include "vdpp.h"
#include "vdpp_payloads.h"
#include "vikzar_config.h"
#include "vikzar_log.h"
#include "vikzar_tasks_internal.h"

static uint32_t s_command_sequence_number;

static uint8_t current_status_flags(void) {
    uint8_t flags = 0;
    if (vikzar_state_machine_current(g_vikzar_state_machine) == VIKZAR_STATE_RECORDING) {
        flags |= VDPP_STATUS_FLAG_RECORDING_ACTIVE;
    }
    return flags;
}

static void send_command_ack(const uint8_t *ack_payload, size_t ack_payload_len) {
    vdpp_header_t header = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_COMMAND_ACK,
        .device_identifier = vikzar_config_vdpp_device_identifier(),
        .mount_location = vikzar_config_default_mount_location(),
        .status_flags = current_status_flags(),
        .sequence_number = s_command_sequence_number++,
        .device_timestamp_ms = vikzar_now_ms(),
    };

    vikzar_vdpp_packet_buffer_t out;
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&header, ack_payload, ack_payload_len, out.data,
                                      sizeof(out.data), &build_status);
    if (build_status != VDPP_OK || total == 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_TASK_COMMAND, "COMMAND_ACK build failed, status=%d",
                    build_status);
        return;
    }

    if (!vikzar_ble_indicate_command_ack(out.data, total)) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "COMMAND_ACK indicate failed/not connected");
    }
}

static void send_simple_ack(vdpp_command_id_t command_id) {
    uint8_t ack_payload[1] = {(uint8_t)command_id};
    send_command_ack(ack_payload, sizeof(ack_payload));
}

static void handle_time_sync_request(const uint8_t *sub_payload, size_t sub_len) {
    uint64_t rx_ts = vikzar_now_ms();

    vdpp_cmd_time_sync_request_t req;
    if (vdpp_unpack_time_sync_request(sub_payload, sub_len, &req) != VDPP_OK) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "malformed TIME_SYNC_REQUEST, dropped");
        return;
    }

    vdpp_cmd_time_sync_response_t resp = {
        .laptop_timestamp_ms = req.laptop_timestamp_ms,
        .device_rx_timestamp_ms = rx_ts,
        .device_tx_timestamp_ms = vikzar_now_ms(),
    };

    uint8_t sub_buf[VDPP_PAYLOAD_LEN_TIME_SYNC_RESPONSE];
    if (vdpp_pack_time_sync_response(&resp, sub_buf, sizeof(sub_buf)) != VDPP_OK) {
        return;
    }

    uint8_t ack_payload[1 + VDPP_PAYLOAD_LEN_TIME_SYNC_RESPONSE];
    ack_payload[0] = (uint8_t)VDPP_COMMAND_TIME_SYNC_RESPONSE;
    memcpy(&ack_payload[1], sub_buf, sizeof(sub_buf));

    send_command_ack(ack_payload, sizeof(ack_payload));
}

static void handle_start_capture(const uint8_t *sub_payload, size_t sub_len) {
    vdpp_cmd_start_capture_t cmd;
    if (vdpp_unpack_start_capture(sub_payload, sub_len, &cmd) != VDPP_OK) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "malformed START_CAPTURE, dropped");
        return;
    }

    if (vikzar_state_machine_handle_event(g_vikzar_state_machine, VIKZAR_EVENT_START_CAPTURE)) {
        VIKZAR_LOGI(VIKZAR_LOG_TAG_TASK_COMMAND, "START_CAPTURE accepted, session_id_hash=0x%08lx",
                    (unsigned long)cmd.session_id_hash);
    } else {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "START_CAPTURE rejected in state %s",
                    vikzar_state_to_string(vikzar_state_machine_current(g_vikzar_state_machine)));
    }

    send_simple_ack(VDPP_COMMAND_START_CAPTURE);
}

static void handle_stop_capture(void) {
    if (!vikzar_state_machine_handle_event(g_vikzar_state_machine, VIKZAR_EVENT_STOP_CAPTURE)) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "STOP_CAPTURE rejected in state %s",
                    vikzar_state_to_string(vikzar_state_machine_current(g_vikzar_state_machine)));
    }
    send_simple_ack(VDPP_COMMAND_STOP_CAPTURE);
}

static void handle_enter_deep_sleep(void) {
    if (!vikzar_state_machine_handle_event(g_vikzar_state_machine,
                                            VIKZAR_EVENT_ENTER_DEEP_SLEEP)) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "ENTER_DEEP_SLEEP rejected in state %s",
                    vikzar_state_to_string(vikzar_state_machine_current(g_vikzar_state_machine)));
        return;
    }
    send_simple_ack(VDPP_COMMAND_ENTER_DEEP_SLEEP);

    /* TODO(hardware): actually enter esp_deep_sleep_start() here once a
     * wake source is a settled product decision (section 5's diagram
     * says "ULP RTC wakeup or Power Switch toggle" but does not name a
     * wake GPIO/timer to configure) — entering real deep sleep on a
     * guessed wake source would be worse than not entering it, since an
     * unrecoverable device is a harder failure than one that just stays
     * awake. The state machine above already reflects DEEP_SLEEP in
     * software so higher layers behave correctly either way. */
}

static void dispatch_command(const uint8_t *payload, size_t payload_len) {
    if (payload_len < 1) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "COMMAND_REQ with empty payload, dropped");
        return;
    }

    uint8_t command_id = payload[0];
    const uint8_t *sub_payload = &payload[1];
    size_t sub_len = payload_len - 1;

    switch ((vdpp_command_id_t)command_id) {
        case VDPP_COMMAND_TIME_SYNC_REQUEST:
            handle_time_sync_request(sub_payload, sub_len);
            break;
        case VDPP_COMMAND_START_CAPTURE:
            handle_start_capture(sub_payload, sub_len);
            break;
        case VDPP_COMMAND_STOP_CAPTURE:
            handle_stop_capture();
            break;
        case VDPP_COMMAND_ENTER_DEEP_SLEEP:
            handle_enter_deep_sleep();
            break;
        case VDPP_COMMAND_TIME_SYNC_RESPONSE:
            /* Device-to-laptop direction only; receiving one is a peer
             * protocol error. */
            VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND,
                        "received TIME_SYNC_RESPONSE on COMMAND_REQ (wrong direction), ignored");
            break;
        default:
            VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_COMMAND, "unrecognized command_id=0x%02x, ignored",
                        command_id);
            break;
    }
}

static void task_command_processor_main(void *arg) {
    (void)arg;
    vikzar_vdpp_packet_buffer_t packet;

    for (;;) {
        if (xQueueReceive(g_vikzar_command_queue, &packet, portMAX_DELAY) == pdTRUE) {
            dispatch_command(packet.data, packet.len);
        }
    }
}

void vikzar_task_command_processor_start(void) {
    BaseType_t ok = xTaskCreatePinnedToCore(
        task_command_processor_main, "Task_CommandProcessor",
        VIKZAR_TASK_COMMAND_PROCESSOR_STACK_BYTES, NULL, VIKZAR_TASK_COMMAND_PROCESSOR_PRIORITY,
        NULL, VIKZAR_TASK_CORE_ID);
    configASSERT(ok == pdPASS);
}
