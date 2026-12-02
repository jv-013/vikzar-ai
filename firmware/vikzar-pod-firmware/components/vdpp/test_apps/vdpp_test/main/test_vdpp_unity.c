/**
 * On-target Unity port of tools/host_tests/test_vdpp.c. Kept intentionally
 * smaller than the host suite (which is the primary, currently-executed
 * regression gate) — this exists to confirm the same codec behaves
 * identically once actually compiled by the ESP-IDF toolchain and run on
 * ESP32-C3 hardware, particularly around struct layout/alignment
 * assumptions that a host compiler on a different architecture could in
 * principle paper over.
 */

#include <string.h>

#include "unity.h"
#include "vdpp.h"
#include "vdpp_payloads.h"

TEST_CASE("CRC-16/CCITT-FALSE matches standard check value", "[vdpp]") {
    const uint8_t input[] = "123456789";
    TEST_ASSERT_EQUAL_HEX16(0x29B1, vdpp_crc16_ccitt_false(input, 9));
}

TEST_CASE("header encode places payload_length at offset 20-21", "[vdpp]") {
    vdpp_header_t hdr = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_SENSOR_DATA,
        .device_identifier = VDPP_DEVICE_SMART_POD_LEFT,
        .mount_location = VDPP_MOUNT_SHIN_GUARD,
        .status_flags = 0,
        .sequence_number = 1,
        .device_timestamp_ms = 1,
        .payload_length = VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA,
    };
    uint8_t buf[VDPP_HEADER_SIZE];
    TEST_ASSERT_EQUAL(VDPP_OK, vdpp_encode_header(&hdr, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_UINT8(18, buf[20]);
    TEST_ASSERT_EQUAL_UINT8(0, buf[21]);
}

TEST_CASE("smart pod packet round trip totals 42 bytes", "[vdpp]") {
    vdpp_smart_pod_sensor_data_t sample = {
        .accel_x = 100, .accel_y = -200, .accel_z = 16384,
        .gyro_x = 1, .gyro_y = 2, .gyro_z = 3,
        .fsr_1 = 111, .fsr_2 = 222, .fsr_3 = 333,
    };
    uint8_t payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA];
    TEST_ASSERT_EQUAL(VDPP_OK,
                       vdpp_pack_smart_pod_sensor_data(&sample, payload, sizeof(payload)));

    vdpp_header_t hdr = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_SENSOR_DATA,
        .device_identifier = VDPP_DEVICE_SMART_POD_LEFT,
        .sequence_number = 1,
        .device_timestamp_ms = 1,
    };
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&hdr, payload, sizeof(payload), packet,
                                      sizeof(packet), &build_status);
    TEST_ASSERT_EQUAL(VDPP_OK, build_status);
    TEST_ASSERT_EQUAL(42, total);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    TEST_ASSERT_EQUAL(VDPP_OK, vdpp_parse_packet(packet, total, &parsed_hdr,
                                                  &parsed_payload, &parsed_payload_len));
    TEST_ASSERT_EQUAL(18, parsed_payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, parsed_payload, parsed_payload_len);
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
