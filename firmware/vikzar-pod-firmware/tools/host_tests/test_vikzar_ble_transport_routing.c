/**
 * Host-side sanity tests for the VDPP-packet-to-GATT-characteristic
 * routing decision (components/vikzar_ble/src/vikzar_ble_transport_routing.c)
 * — the one part of components/vikzar_ble that's genuinely pure ISO C99
 * and host-testable without fabricating any NimBLE/hardware behavior
 * (see that file's header comment). Real vdpp_encoder-built packets are
 * used as fixtures wherever possible, exactly what this router will see
 * in production, rather than hand-rolled byte arrays.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "vdpp_encoder.h"
#include "vikzar_ble_transport_routing.h"

static int g_tests_run = 0;

#define RUN(test_fn)                            \
    do {                                         \
        printf("  RUN  %s\n", #test_fn);         \
        test_fn();                               \
        g_tests_run++;                           \
        printf("  OK   %s\n", #test_fn);         \
    } while (0)

static void test_sensor_data_routes_to_stream_notify(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_SHIN_GUARD);
    bmi270_raw_sample_t imu = {0};
    fsr_reading_t fsr = {0};
    adxl372_raw_sample_t high_g = {0};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_smart_pod_sensor_data(&enc, 0, 0, &imu, &fsr, &high_g,
                                                             packet, sizeof(packet), &status);
    assert(status == VDPP_OK);

    vdpp_header_t header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target =
        vikzar_ble_transport_classify_packet(packet, total, &header, &payload, &payload_len);

    assert(target == VIKZAR_BLE_TRANSPORT_TARGET_STREAM_NOTIFY);
    assert(header.packet_type == VDPP_PACKET_TYPE_SENSOR_DATA);
    assert(payload_len == VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1);
}

static void test_heartbeat_routes_to_heartbeat_notify(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    max17048_battery_state_t battery = {.voltage_v = 3.8f, .percent_soc = 77.0f};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total =
        vdpp_encoder_build_heartbeat(&enc, 0, 0, &battery, 24, packet, sizeof(packet), &status);
    assert(status == VDPP_OK);

    vdpp_header_t header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target =
        vikzar_ble_transport_classify_packet(packet, total, &header, &payload, &payload_len);

    assert(target == VIKZAR_BLE_TRANSPORT_TARGET_HEARTBEAT_NOTIFY);

    /* Confirm the returned payload slice is directly usable for BAS
     * battery_percentage extraction (what vikzar_ble_send_vdpp_packet()
     * relies on), not just correctly classified. */
    vdpp_heartbeat_t hb;
    assert(vdpp_unpack_heartbeat(payload, payload_len, &hb) == VDPP_OK);
    assert(hb.battery_percentage == 77);
}

static void test_device_info_routes_to_device_metadata_set(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    vdpp_device_info_t identity = {.fw_major = 1, .hardware_revision = 0x0100};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total =
        vdpp_encoder_build_device_info(&enc, 0, 0, &identity, packet, sizeof(packet), &status);
    assert(status == VDPP_OK);

    vdpp_header_t header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target =
        vikzar_ble_transport_classify_packet(packet, total, &header, &payload, &payload_len);

    assert(target == VIKZAR_BLE_TRANSPORT_TARGET_DEVICE_METADATA_SET);
}

static void test_command_ack_routes_to_indicate(void) {
    vdpp_header_t header = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_COMMAND_ACK,
        .device_identifier = VDPP_DEVICE_SMART_POD_LEFT,
        .sequence_number = 3,
        .device_timestamp_ms = 0,
    };
    uint8_t ack_payload[1] = {(uint8_t)VDPP_COMMAND_STOP_CAPTURE};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&header, ack_payload, sizeof(ack_payload), packet,
                                      sizeof(packet), &build_status);
    assert(build_status == VDPP_OK);

    vdpp_header_t parsed_header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target = vikzar_ble_transport_classify_packet(
        packet, total, &parsed_header, &payload, &payload_len);

    assert(target == VIKZAR_BLE_TRANSPORT_TARGET_COMMAND_ACK_INDICATE);
}

static void test_command_req_is_unsupported(void) {
    /* COMMAND_REQ is laptop-to-device only — this transport (device-side
     * send) must never claim a route for it, even though it's a
     * perfectly valid, well-formed VDPP packet. */
    vdpp_header_t header = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_COMMAND_REQ,
        .device_identifier = VDPP_DEVICE_SMART_POD_LEFT,
        .sequence_number = 0,
        .device_timestamp_ms = 0,
    };
    uint8_t req_payload[1] = {(uint8_t)VDPP_COMMAND_STOP_CAPTURE};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&header, req_payload, sizeof(req_payload), packet,
                                      sizeof(packet), &build_status);
    assert(build_status == VDPP_OK);

    vdpp_header_t parsed_header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target = vikzar_ble_transport_classify_packet(
        packet, total, &parsed_header, &payload, &payload_len);

    assert(target == VIKZAR_BLE_TRANSPORT_TARGET_UNSUPPORTED);
}

static void test_corrupted_crc_is_invalid(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    bmi270_raw_sample_t imu = {0};
    fsr_reading_t fsr = {0};
    adxl372_raw_sample_t high_g = {0};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_smart_pod_sensor_data(&enc, 0, 0, &imu, &fsr, &high_g,
                                                             packet, sizeof(packet), &status);
    assert(status == VDPP_OK);

    packet[VDPP_HEADER_SIZE] ^= 0xFF; /* corrupt one payload byte */

    vdpp_header_t header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target =
        vikzar_ble_transport_classify_packet(packet, total, &header, &payload, &payload_len);

    assert(target == VIKZAR_BLE_TRANSPORT_TARGET_INVALID);
}

static void test_null_args_are_invalid(void) {
    vdpp_header_t header;
    const uint8_t *payload;
    size_t payload_len;
    uint8_t dummy[10] = {0};

    assert(vikzar_ble_transport_classify_packet(NULL, 10, &header, &payload, &payload_len) ==
           VIKZAR_BLE_TRANSPORT_TARGET_INVALID);
    assert(vikzar_ble_transport_classify_packet(dummy, sizeof(dummy), NULL, &payload,
                                                 &payload_len) == VIKZAR_BLE_TRANSPORT_TARGET_INVALID);
}

int main(void) {
    printf("vikzar_ble transport routing host test suite\n");

    RUN(test_sensor_data_routes_to_stream_notify);
    RUN(test_heartbeat_routes_to_heartbeat_notify);
    RUN(test_device_info_routes_to_device_metadata_set);
    RUN(test_command_ack_routes_to_indicate);
    RUN(test_command_req_is_unsupported);
    RUN(test_corrupted_crc_is_invalid);
    RUN(test_null_args_are_invalid);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
