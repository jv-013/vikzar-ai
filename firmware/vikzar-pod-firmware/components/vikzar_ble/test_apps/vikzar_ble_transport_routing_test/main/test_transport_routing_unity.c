/**
 * On-target Unity port of the transport routing classification tests.
 * Deliberately smaller than tools/host_tests/test_vikzar_ble_transport_routing.c
 * (the primary, currently-executed regression suite) — see
 * components/vdpp/test_apps/vdpp_test for why both exist. This app
 * exercises only the classification logic, not actual NimBLE send calls
 * — see the main firmware image (main/vikzar_main.c) for the real
 * end-to-end BLE bring-up, which needs real hardware/a connected central
 * to observe, not something an automated on-target test asserts on.
 */

#include "unity.h"

#include "vdpp_encoder.h"
#include "vikzar_ble_transport_routing.h"

TEST_CASE("SENSOR_DATA classifies to Stream NOTIFY on target", "[vikzar_ble_transport]") {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_SHIN_GUARD);
    bmi270_raw_sample_t imu = {0};
    fsr_reading_t fsr = {0};
    adxl372_raw_sample_t high_g = {0};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_smart_pod_sensor_data(&enc, 0, 0, &imu, &fsr, &high_g,
                                                             packet, sizeof(packet), &status);
    TEST_ASSERT_EQUAL(VDPP_OK, status);

    vdpp_header_t header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target =
        vikzar_ble_transport_classify_packet(packet, total, &header, &payload, &payload_len);
    TEST_ASSERT_EQUAL(VIKZAR_BLE_TRANSPORT_TARGET_STREAM_NOTIFY, target);
}

TEST_CASE("corrupted CRC classifies as invalid on target", "[vikzar_ble_transport]") {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    max17048_battery_state_t battery = {.voltage_v = 3.7f, .percent_soc = 50.0f};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total =
        vdpp_encoder_build_heartbeat(&enc, 0, 0, &battery, 20, packet, sizeof(packet), &status);
    TEST_ASSERT_EQUAL(VDPP_OK, status);

    packet[VDPP_HEADER_SIZE] ^= 0xFF;

    vdpp_header_t header;
    const uint8_t *payload;
    size_t payload_len;
    vikzar_ble_transport_target_t target =
        vikzar_ble_transport_classify_packet(packet, total, &header, &payload, &payload_len);
    TEST_ASSERT_EQUAL(VIKZAR_BLE_TRANSPORT_TARGET_INVALID, target);
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
