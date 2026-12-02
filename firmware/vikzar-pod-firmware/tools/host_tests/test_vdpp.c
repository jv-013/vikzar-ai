/**
 * Host-side sanity tests for the VDPP v1.0 codec.
 *
 * These compile and run natively (no ESP-IDF, no target hardware) because
 * components/vdpp is pure ISO C99. This is a supplementary check, run via
 * `tools/host_tests/run.sh`, that actually executes today in this
 * environment. The on-target/idiomatic ESP-IDF Unity tests live in
 * components/vdpp/test_apps/vdpp_test and require `idf.py` to build,
 * which was not available in this environment (see project README).
 *
 * No test framework dependency — plain assert() + a pass/fail tally, exit
 * code 0 iff every assertion in the process succeeded (assert() itself
 * aborts on first failure, which is enough for a pre-flight sanity gate).
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "vdpp.h"
#include "vdpp_payloads.h"

static int g_tests_run = 0;

#define RUN(test_fn)                            \
    do {                                         \
        printf("  RUN  %s\n", #test_fn);         \
        test_fn();                               \
        g_tests_run++;                           \
        printf("  OK   %s\n", #test_fn);         \
    } while (0)

/* ----------------------------------------------------------------- */
/* CRC-16/CCITT-FALSE known-answer test.                              */
/* Reference check value for poly 0x1021 / init 0xFFFF / no reflect / */
/* no xorout, per the standard CRC catalogue: CRC("123456789")=0x29B1 */
/* ----------------------------------------------------------------- */

static void test_crc16_known_vector(void) {
    const uint8_t input[] = "123456789";
    uint16_t crc = vdpp_crc16_ccitt_false(input, 9);
    assert(crc == 0x29B1);
}

static void test_crc16_empty(void) {
    uint16_t crc = vdpp_crc16_ccitt_false(NULL, 0);
    assert(crc == 0xFFFF); /* untouched initial value */
}

/* ----------------------------------------------------------------- */
/* Header encode/decode round trip.                                   */
/* ----------------------------------------------------------------- */

static void test_header_round_trip(void) {
    vdpp_header_t hdr = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_SENSOR_DATA,
        .device_identifier = VDPP_DEVICE_SMART_POD_LEFT,
        .mount_location = VDPP_MOUNT_SHIN_GUARD,
        .status_flags = VDPP_STATUS_FLAG_TIME_SYNCHRONIZED | VDPP_STATUS_FLAG_RECORDING_ACTIVE,
        .sequence_number = 0xDEADBEEFu,
        .device_timestamp_ms = 0x0102030405060708ULL,
        .payload_length = VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA,
    };

    uint8_t buf[VDPP_HEADER_SIZE];
    vdpp_status_t st = vdpp_encode_header(&hdr, buf, sizeof(buf));
    assert(st == VDPP_OK);

    /* Exact offsets from VDPP_v1.0.md section 4, cross-checked against the
     * 22-byte header decision (see components/vdpp/include/vdpp.h). */
    assert(buf[0] == VDPP_MAGIC_BYTE_0);
    assert(buf[1] == VDPP_MAGIC_BYTE_1);
    assert(buf[2] == VDPP_PROTOCOL_VERSION_1_0);
    assert(buf[3] == VDPP_PACKET_TYPE_SENSOR_DATA);
    assert(buf[4] == VDPP_DEVICE_SMART_POD_LEFT);
    assert(buf[5] == VDPP_MOUNT_SHIN_GUARD);
    assert(buf[7] == 0x00); /* reserved */
    /* sequence_number at 8-11, LE */
    assert(buf[8] == 0xEF && buf[9] == 0xBE && buf[10] == 0xAD && buf[11] == 0xDE);
    /* payload_length at 20-21, LE: 18 = 0x0012 */
    assert(buf[20] == 18 && buf[21] == 0);

    vdpp_header_t decoded;
    st = vdpp_decode_header(buf, sizeof(buf), &decoded);
    assert(st == VDPP_OK);
    assert(decoded.version == hdr.version);
    assert(decoded.packet_type == hdr.packet_type);
    assert(decoded.device_identifier == hdr.device_identifier);
    assert(decoded.mount_location == hdr.mount_location);
    assert(decoded.status_flags == hdr.status_flags);
    assert(decoded.sequence_number == hdr.sequence_number);
    assert(decoded.device_timestamp_ms == hdr.device_timestamp_ms);
    assert(decoded.payload_length == hdr.payload_length);
}

static void test_header_rejects_bad_magic(void) {
    uint8_t buf[VDPP_HEADER_SIZE] = {0};
    buf[0] = 0x00; /* wrong magic */
    buf[1] = VDPP_MAGIC_BYTE_1;
    vdpp_header_t decoded;
    vdpp_status_t st = vdpp_decode_header(buf, sizeof(buf), &decoded);
    assert(st == VDPP_ERR_INVALID_MAGIC);
}

static void test_header_rejects_too_short(void) {
    uint8_t buf[VDPP_HEADER_SIZE - 1] = {0};
    vdpp_header_t decoded;
    vdpp_status_t st = vdpp_decode_header(buf, sizeof(buf), &decoded);
    assert(st == VDPP_ERR_TOO_SHORT);
}

/* ----------------------------------------------------------------- */
/* Full packet build/parse — Smart Pod SENSOR_DATA (L=18, total=42).  */
/* ----------------------------------------------------------------- */

static void test_smart_pod_packet_round_trip(void) {
    vdpp_smart_pod_sensor_data_t sample = {
        .accel_x = -1200, .accel_y = 300, .accel_z = 16000,
        .gyro_x = -500, .gyro_y = 0, .gyro_z = 12345,
        .fsr_1 = 4095, .fsr_2 = 2048, .fsr_3 = 0,
    };
    uint8_t payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA];
    vdpp_status_t st = vdpp_pack_smart_pod_sensor_data(&sample, payload, sizeof(payload));
    assert(st == VDPP_OK);

    vdpp_header_t hdr = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_SENSOR_DATA,
        .device_identifier = VDPP_DEVICE_SMART_POD_RIGHT,
        .mount_location = VDPP_MOUNT_COMPRESSION_SLEEVE,
        .status_flags = VDPP_STATUS_FLAG_RECORDING_ACTIVE,
        .sequence_number = 42,
        .device_timestamp_ms = 1234567890ULL,
        .payload_length = 0, /* overwritten by vdpp_build_packet */
    };

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&hdr, payload, sizeof(payload), packet,
                                      sizeof(packet), &build_status);
    assert(build_status == VDPP_OK);
    assert(total == VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA + VDPP_TRAILER_SIZE);
    assert(total == 42);

    /* Parse it back. */
    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    vdpp_status_t parse_status = vdpp_parse_packet(
        packet, total, &parsed_hdr, &parsed_payload, &parsed_payload_len);
    assert(parse_status == VDPP_OK);
    assert(parsed_payload_len == VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA);
    assert(parsed_hdr.sequence_number == 42);
    assert(memcmp(parsed_payload, payload, parsed_payload_len) == 0);

    vdpp_smart_pod_sensor_data_t decoded_sample;
    vdpp_status_t unpack_status = vdpp_unpack_smart_pod_sensor_data(
        parsed_payload, parsed_payload_len, &decoded_sample);
    assert(unpack_status == VDPP_OK);
    assert(decoded_sample.accel_x == sample.accel_x);
    assert(decoded_sample.accel_y == sample.accel_y);
    assert(decoded_sample.accel_z == sample.accel_z);
    assert(decoded_sample.gyro_x == sample.gyro_x);
    assert(decoded_sample.gyro_z == sample.gyro_z);
    assert(decoded_sample.fsr_1 == sample.fsr_1);
    assert(decoded_sample.fsr_2 == sample.fsr_2);
    assert(decoded_sample.fsr_3 == sample.fsr_3);

    /* Corrupt one payload byte -> CRC must fail. */
    packet[VDPP_HEADER_SIZE] ^= 0xFF;
    parse_status = vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload,
                                      &parsed_payload_len);
    assert(parse_status == VDPP_ERR_CRC_MISMATCH);
}

/* ----------------------------------------------------------------- */
/* VDPP v1.1 — Smart Pod SENSOR_DATA + ADXL372 (L=24, total=48).      */
/* ----------------------------------------------------------------- */

static void test_smart_pod_v1_1_packet_round_trip(void) {
    vdpp_smart_pod_sensor_data_v1_1_t sample = {
        .accel_x = -1200, .accel_y = 300, .accel_z = 16000,
        .gyro_x = -500, .gyro_y = 0, .gyro_z = 12345,
        .fsr_1 = 4095, .fsr_2 = 2048, .fsr_3 = 0,
        .adxl372_x = -2000, .adxl372_y = 2047, .adxl372_z = 0,
    };
    uint8_t payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1];
    vdpp_status_t st =
        vdpp_pack_smart_pod_sensor_data_v1_1(&sample, payload, sizeof(payload));
    assert(st == VDPP_OK);

    vdpp_header_t hdr = {
        .version = VDPP_PROTOCOL_VERSION_1_0, /* v1.1 does NOT bump the wire version */
        .packet_type = VDPP_PACKET_TYPE_SENSOR_DATA,
        .device_identifier = VDPP_DEVICE_SMART_POD_LEFT,
        .mount_location = VDPP_MOUNT_SHIN_GUARD,
        .status_flags = VDPP_STATUS_FLAG_RECORDING_ACTIVE,
        .sequence_number = 7,
        .device_timestamp_ms = 987654321ULL,
    };

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&hdr, payload, sizeof(payload), packet,
                                      sizeof(packet), &build_status);
    assert(build_status == VDPP_OK);
    assert(total ==
           VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1 + VDPP_TRAILER_SIZE);
    assert(total == 48);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    assert(vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload,
                              &parsed_payload_len) == VDPP_OK);
    assert(parsed_payload_len == VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1);

    vdpp_smart_pod_sensor_data_v1_1_t decoded;
    assert(vdpp_unpack_smart_pod_sensor_data_v1_1(parsed_payload, parsed_payload_len,
                                                   &decoded) == VDPP_OK);
    assert(decoded.accel_x == sample.accel_x);
    assert(decoded.accel_y == sample.accel_y);
    assert(decoded.accel_z == sample.accel_z);
    assert(decoded.gyro_x == sample.gyro_x);
    assert(decoded.gyro_y == sample.gyro_y);
    assert(decoded.gyro_z == sample.gyro_z);
    assert(decoded.fsr_1 == sample.fsr_1);
    assert(decoded.fsr_2 == sample.fsr_2);
    assert(decoded.fsr_3 == sample.fsr_3);
    assert(decoded.adxl372_x == sample.adxl372_x);
    assert(decoded.adxl372_y == sample.adxl372_y);
    assert(decoded.adxl372_z == sample.adxl372_z);
}

/**
 * The core backward-compatibility claim, verified byte-for-byte rather
 * than asserted in comments: packing the same 9 shared fields through
 * the v1.0 function and through the v1.1 function must produce an
 * identical first 18 bytes.
 */
static void test_smart_pod_v1_1_prefix_byte_identical_to_v1_0(void) {
    vdpp_smart_pod_sensor_data_t v1_0_fields = {
        .accel_x = 111, .accel_y = -222, .accel_z = 333,
        .gyro_x = -444, .gyro_y = 555, .gyro_z = -666,
        .fsr_1 = 100, .fsr_2 = 200, .fsr_3 = 300,
    };
    uint8_t v1_0_payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA];
    assert(vdpp_pack_smart_pod_sensor_data(&v1_0_fields, v1_0_payload,
                                            sizeof(v1_0_payload)) == VDPP_OK);

    vdpp_smart_pod_sensor_data_v1_1_t v1_1_fields = {
        .accel_x = 111, .accel_y = -222, .accel_z = 333,
        .gyro_x = -444, .gyro_y = 555, .gyro_z = -666,
        .fsr_1 = 100, .fsr_2 = 200, .fsr_3 = 300,
        .adxl372_x = 9999, .adxl372_y = -9999, .adxl372_z = 1,
    };
    uint8_t v1_1_payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1];
    assert(vdpp_pack_smart_pod_sensor_data_v1_1(&v1_1_fields, v1_1_payload,
                                                 sizeof(v1_1_payload)) == VDPP_OK);

    assert(memcmp(v1_0_payload, v1_1_payload, VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA) == 0);
}

/**
 * Proves the claim from the other direction: an "old" decoder that only
 * knows about the 18-byte v1.0 shape can still correctly extract its 9
 * fields out of a 24-byte v1.1 packet, by reading just the first 18
 * bytes and ignoring the appended 6 — exactly the scenario a real v1.0-
 * only Python decoder would face against v1.1 firmware.
 */
static void test_v1_0_decoder_reads_v1_1_packet_prefix_correctly(void) {
    vdpp_smart_pod_sensor_data_v1_1_t v1_1_fields = {
        .accel_x = -1, .accel_y = -2, .accel_z = -3,
        .gyro_x = 4, .gyro_y = 5, .gyro_z = 6,
        .fsr_1 = 7, .fsr_2 = 8, .fsr_3 = 9,
        .adxl372_x = 1234, .adxl372_y = -1234, .adxl372_z = 0,
    };
    uint8_t v1_1_payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1];
    assert(vdpp_pack_smart_pod_sensor_data_v1_1(&v1_1_fields, v1_1_payload,
                                                 sizeof(v1_1_payload)) == VDPP_OK);

    /* "Old" decoder: only reads the first 18 bytes, never sees the
     * appended ADXL372 tail. */
    vdpp_smart_pod_sensor_data_t decoded_by_old_decoder;
    assert(vdpp_unpack_smart_pod_sensor_data(
               v1_1_payload, VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA,
               &decoded_by_old_decoder) == VDPP_OK);

    assert(decoded_by_old_decoder.accel_x == v1_1_fields.accel_x);
    assert(decoded_by_old_decoder.accel_y == v1_1_fields.accel_y);
    assert(decoded_by_old_decoder.accel_z == v1_1_fields.accel_z);
    assert(decoded_by_old_decoder.gyro_x == v1_1_fields.gyro_x);
    assert(decoded_by_old_decoder.gyro_y == v1_1_fields.gyro_y);
    assert(decoded_by_old_decoder.gyro_z == v1_1_fields.gyro_z);
    assert(decoded_by_old_decoder.fsr_1 == v1_1_fields.fsr_1);
    assert(decoded_by_old_decoder.fsr_2 == v1_1_fields.fsr_2);
    assert(decoded_by_old_decoder.fsr_3 == v1_1_fields.fsr_3);
}

static void test_smart_pod_v1_1_unpack_rejects_wrong_length(void) {
    uint8_t buf[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1] = {0};
    vdpp_smart_pod_sensor_data_v1_1_t decoded;

    assert(vdpp_unpack_smart_pod_sensor_data_v1_1(buf, sizeof(buf) - 1, &decoded) ==
           VDPP_ERR_LENGTH_MISMATCH);
    assert(vdpp_unpack_smart_pod_sensor_data_v1_1(buf, sizeof(buf) + 1, &decoded) ==
           VDPP_ERR_LENGTH_MISMATCH);
    /* In particular, the plain v1.0 length (18) must NOT be accepted by
     * the v1.1 unpack function — dispatch between shapes is the
     * caller's job (device_identifier + payload_length), not something
     * either function guesses at. */
    assert(vdpp_unpack_smart_pod_sensor_data_v1_1(
               buf, VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA, &decoded) ==
           VDPP_ERR_LENGTH_MISMATCH);
}

static void test_smart_pod_v1_1_negative_adxl372_values_round_trip(void) {
    vdpp_smart_pod_sensor_data_v1_1_t sample = {0};
    sample.adxl372_x = -2048; /* ADXL372's minimum 12-bit signed value */
    sample.adxl372_y = 2047;  /* maximum */
    sample.adxl372_z = -1;

    uint8_t payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1];
    assert(vdpp_pack_smart_pod_sensor_data_v1_1(&sample, payload, sizeof(payload)) ==
           VDPP_OK);

    vdpp_smart_pod_sensor_data_v1_1_t decoded;
    assert(vdpp_unpack_smart_pod_sensor_data_v1_1(payload, sizeof(payload), &decoded) ==
           VDPP_OK);
    assert(decoded.adxl372_x == -2048);
    assert(decoded.adxl372_y == 2047);
    assert(decoded.adxl372_z == -1);
}

/* ----------------------------------------------------------------- */
/* Full packet build/parse — EMG Band SENSOR_DATA (L=6, total=30).    */
/* ----------------------------------------------------------------- */

static void test_emg_band_packet_round_trip(void) {
    vdpp_emg_band_sensor_data_t sample = {
        .quadriceps = 3000, .hamstring = 1500, .raw_emg_ref = 2048,
    };
    uint8_t payload[VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA];
    assert(vdpp_pack_emg_band_sensor_data(&sample, payload, sizeof(payload)) == VDPP_OK);

    vdpp_header_t hdr = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_SENSOR_DATA,
        .device_identifier = VDPP_DEVICE_EMG_BAND_LEFT,
        .mount_location = VDPP_MOUNT_THIGH_BAND,
        .status_flags = 0,
        .sequence_number = 7,
        .device_timestamp_ms = 999,
    };

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&hdr, payload, sizeof(payload), packet,
                                      sizeof(packet), &build_status);
    assert(build_status == VDPP_OK);
    assert(total == 30);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    assert(vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload,
                              &parsed_payload_len) == VDPP_OK);
    assert(parsed_payload_len == 6);

    vdpp_emg_band_sensor_data_t decoded;
    assert(vdpp_unpack_emg_band_sensor_data(parsed_payload, parsed_payload_len,
                                             &decoded) == VDPP_OK);
    assert(decoded.quadriceps == sample.quadriceps);
    assert(decoded.hamstring == sample.hamstring);
    assert(decoded.raw_emg_ref == sample.raw_emg_ref);
}

/* ----------------------------------------------------------------- */
/* Declared payload_length that doesn't match the actual buffer size  */
/* must be rejected, never silently truncated/over-read.              */
/* ----------------------------------------------------------------- */

static void test_parse_rejects_length_mismatch(void) {
    vdpp_header_t hdr = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_HEARTBEAT,
        .device_identifier = VDPP_DEVICE_SMART_POD_LEFT,
        .sequence_number = 1,
        .device_timestamp_ms = 1,
    };
    uint8_t heartbeat_payload[VDPP_PAYLOAD_LEN_HEARTBEAT] = {50, 0x00, 0x0E, 25};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t build_status;
    size_t total = vdpp_build_packet(&hdr, heartbeat_payload, sizeof(heartbeat_payload),
                                      packet, sizeof(packet), &build_status);
    assert(build_status == VDPP_OK);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;

    /* Feed one byte fewer than the real total -> must reject, not under-read. */
    vdpp_status_t st = vdpp_parse_packet(packet, total - 1, &parsed_hdr,
                                          &parsed_payload, &parsed_payload_len);
    assert(st == VDPP_ERR_LENGTH_MISMATCH);
}

/* ----------------------------------------------------------------- */
/* Heartbeat / DeviceInfo / Command payload pack-unpack round trips.  */
/* ----------------------------------------------------------------- */

static void test_heartbeat_round_trip(void) {
    vdpp_heartbeat_t hb = {.battery_percentage = 87, .battery_millivolts = 3720,
                            .board_temperature_c = -5};
    uint8_t buf[VDPP_PAYLOAD_LEN_HEARTBEAT];
    assert(vdpp_pack_heartbeat(&hb, buf, sizeof(buf)) == VDPP_OK);
    /* battery_millivolts = 3720 = 0x0E88 -> LE bytes 0x88, 0x0E at offset 1 */
    assert(buf[1] == 0x88 && buf[2] == 0x0E);

    vdpp_heartbeat_t decoded;
    assert(vdpp_unpack_heartbeat(buf, sizeof(buf), &decoded) == VDPP_OK);
    assert(decoded.battery_percentage == 87);
    assert(decoded.battery_millivolts == 3720);
    assert(decoded.board_temperature_c == -5);
}

static void test_device_info_round_trip(void) {
    vdpp_device_info_t info = {
        .fw_major = 1, .fw_minor = 2, .fw_patch = 3, .fw_build = 42,
        .hardware_revision = 0x0100,
        .serial_number = "VKZ0001TEST",
        .mac_address = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF},
    };
    uint8_t buf[VDPP_PAYLOAD_LEN_DEVICE_INFO];
    assert(vdpp_pack_device_info(&info, buf, sizeof(buf)) == VDPP_OK);

    vdpp_device_info_t decoded;
    assert(vdpp_unpack_device_info(buf, sizeof(buf), &decoded) == VDPP_OK);
    assert(decoded.fw_major == 1 && decoded.fw_build == 42);
    assert(decoded.hardware_revision == 0x0100);
    assert(memcmp(decoded.serial_number, "VKZ0001TEST", strlen("VKZ0001TEST")) == 0);
    assert(memcmp(decoded.mac_address, info.mac_address, 6) == 0);
}

static void test_time_sync_round_trip(void) {
    vdpp_cmd_time_sync_request_t req = {.laptop_timestamp_ms = 1700000000123ULL};
    uint8_t req_buf[VDPP_PAYLOAD_LEN_TIME_SYNC_REQUEST];
    assert(vdpp_pack_time_sync_request(&req, req_buf, sizeof(req_buf)) == VDPP_OK);
    vdpp_cmd_time_sync_request_t decoded_req;
    assert(vdpp_unpack_time_sync_request(req_buf, sizeof(req_buf), &decoded_req) == VDPP_OK);
    assert(decoded_req.laptop_timestamp_ms == req.laptop_timestamp_ms);

    vdpp_cmd_time_sync_response_t resp = {
        .laptop_timestamp_ms = 1700000000123ULL,
        .device_rx_timestamp_ms = 555,
        .device_tx_timestamp_ms = 560,
    };
    uint8_t resp_buf[VDPP_PAYLOAD_LEN_TIME_SYNC_RESPONSE];
    assert(vdpp_pack_time_sync_response(&resp, resp_buf, sizeof(resp_buf)) == VDPP_OK);
    vdpp_cmd_time_sync_response_t decoded_resp;
    assert(vdpp_unpack_time_sync_response(resp_buf, sizeof(resp_buf), &decoded_resp) == VDPP_OK);
    assert(decoded_resp.device_rx_timestamp_ms == 555);
    assert(decoded_resp.device_tx_timestamp_ms == 560);
}

static void test_start_capture_round_trip(void) {
    vdpp_cmd_start_capture_t cmd = {.session_id_hash = 0xCAFEBABEu};
    uint8_t buf[VDPP_PAYLOAD_LEN_START_CAPTURE];
    assert(vdpp_pack_start_capture(&cmd, buf, sizeof(buf)) == VDPP_OK);
    vdpp_cmd_start_capture_t decoded;
    assert(vdpp_unpack_start_capture(buf, sizeof(buf), &decoded) == VDPP_OK);
    assert(decoded.session_id_hash == 0xCAFEBABEu);
}

int main(void) {
    printf("VDPP host test suite\n");

    RUN(test_crc16_known_vector);
    RUN(test_crc16_empty);
    RUN(test_header_round_trip);
    RUN(test_header_rejects_bad_magic);
    RUN(test_header_rejects_too_short);
    RUN(test_smart_pod_packet_round_trip);
    RUN(test_smart_pod_v1_1_packet_round_trip);
    RUN(test_smart_pod_v1_1_prefix_byte_identical_to_v1_0);
    RUN(test_v1_0_decoder_reads_v1_1_packet_prefix_correctly);
    RUN(test_smart_pod_v1_1_unpack_rejects_wrong_length);
    RUN(test_smart_pod_v1_1_negative_adxl372_values_round_trip);
    RUN(test_emg_band_packet_round_trip);
    RUN(test_parse_rejects_length_mismatch);
    RUN(test_heartbeat_round_trip);
    RUN(test_device_info_round_trip);
    RUN(test_time_sync_round_trip);
    RUN(test_start_capture_round_trip);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
