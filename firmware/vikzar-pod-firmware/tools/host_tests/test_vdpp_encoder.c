/**
 * Host-side sanity tests for the VDPP packet encoder
 * (components/vdpp_encoder/src/vdpp_encoder.c). Pure ISO C99, no mock
 * bus needed here (unlike the driver *_core.c tests) — this component
 * has no hardware/bus dependency at all, only combines already-in-memory
 * driver output structs into VDPP packets, so real driver output types
 * are constructed directly as plain structs.
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "vdpp_encoder.h"

static int g_tests_run = 0;

#define RUN(test_fn)                            \
    do {                                         \
        printf("  RUN  %s\n", #test_fn);         \
        test_fn();                               \
        g_tests_run++;                           \
        printf("  OK   %s\n", #test_fn);         \
    } while (0)

/* --------------------------------------------------------------------- */
/* Smart Pod SENSOR_DATA                                                  */
/* --------------------------------------------------------------------- */

static void test_smart_pod_build_round_trip(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_SHIN_GUARD);

    bmi270_raw_sample_t imu = {
        .accel_x = -1200, .accel_y = 300, .accel_z = 16000,
        .gyro_x = -500, .gyro_y = 0, .gyro_z = 12345,
    };
    fsr_reading_t fsr = {.fsr_1 = 4095, .fsr_2 = 2048, .fsr_3 = 0};
    adxl372_raw_sample_t high_g = {.x = -2000, .y = 2047, .z = 0};

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_smart_pod_sensor_data(
        &enc, VDPP_STATUS_FLAG_RECORDING_ACTIVE, 1234567890ULL, &imu, &fsr, &high_g, packet,
        sizeof(packet), &status);

    assert(status == VDPP_OK);
    assert(total == VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1 +
                         VDPP_TRAILER_SIZE);
    assert(total == 48);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    assert(vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload,
                              &parsed_payload_len) == VDPP_OK); /* CRC valid */
    assert(parsed_hdr.version == VDPP_PROTOCOL_VERSION_1_0);
    assert(parsed_hdr.packet_type == VDPP_PACKET_TYPE_SENSOR_DATA);
    assert(parsed_hdr.device_identifier == VDPP_DEVICE_SMART_POD_LEFT);
    assert(parsed_hdr.mount_location == VDPP_MOUNT_SHIN_GUARD);
    assert(parsed_hdr.status_flags == VDPP_STATUS_FLAG_RECORDING_ACTIVE);
    assert(parsed_hdr.sequence_number == 0); /* first packet from a fresh encoder */
    assert(parsed_hdr.device_timestamp_ms == 1234567890ULL);
    assert(parsed_payload_len == VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1);

    vdpp_smart_pod_sensor_data_v1_1_t decoded;
    assert(vdpp_unpack_smart_pod_sensor_data_v1_1(parsed_payload, parsed_payload_len,
                                                   &decoded) == VDPP_OK);
    assert(decoded.accel_x == imu.accel_x && decoded.accel_y == imu.accel_y &&
           decoded.accel_z == imu.accel_z);
    assert(decoded.gyro_x == imu.gyro_x && decoded.gyro_y == imu.gyro_y &&
           decoded.gyro_z == imu.gyro_z);
    assert(decoded.fsr_1 == fsr.fsr_1 && decoded.fsr_2 == fsr.fsr_2 &&
           decoded.fsr_3 == fsr.fsr_3);
    assert(decoded.adxl372_x == high_g.x && decoded.adxl372_y == high_g.y &&
           decoded.adxl372_z == high_g.z);

    /* Sequence number advanced exactly once, on success. */
    assert(enc.sequence_number == 1);
}

static void test_smart_pod_build_rejects_null_args(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    bmi270_raw_sample_t imu = {0};
    fsr_reading_t fsr = {0};
    adxl372_raw_sample_t high_g = {0};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;

    assert(vdpp_encoder_build_smart_pod_sensor_data(NULL, 0, 0, &imu, &fsr, &high_g, packet,
                                                     sizeof(packet), &status) == 0);
    assert(vdpp_encoder_build_smart_pod_sensor_data(&enc, 0, 0, NULL, &fsr, &high_g, packet,
                                                     sizeof(packet), &status) == 0);
    assert(vdpp_encoder_build_smart_pod_sensor_data(&enc, 0, 0, &imu, NULL, &high_g, packet,
                                                     sizeof(packet), &status) == 0);
    assert(vdpp_encoder_build_smart_pod_sensor_data(&enc, 0, 0, &imu, &fsr, NULL, packet,
                                                     sizeof(packet), &status) == 0);
    /* Sequence must NOT advance on any rejected call. */
    assert(enc.sequence_number == 0);
}

static void test_smart_pod_build_rejects_buffer_too_small(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    bmi270_raw_sample_t imu = {0};
    fsr_reading_t fsr = {0};
    adxl372_raw_sample_t high_g = {0};
    uint8_t too_small[10];
    vdpp_status_t status;

    size_t total = vdpp_encoder_build_smart_pod_sensor_data(
        &enc, 0, 0, &imu, &fsr, &high_g, too_small, sizeof(too_small), &status);
    assert(total == 0);
    assert(status == VDPP_ERR_BUFFER_TOO_SMALL);
    assert(enc.sequence_number == 0);
}

/* --------------------------------------------------------------------- */
/* EMG Band SENSOR_DATA                                                   */
/* --------------------------------------------------------------------- */

static void test_emg_band_build_round_trip(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_EMG_BAND_LEFT, VDPP_MOUNT_THIGH_BAND);

    bioamp_candy_reading_t emg = {.quadriceps = 2731, .hamstring = 1904};

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_emg_band_sensor_data(&enc, VDPP_STATUS_FLAG_RECORDING_ACTIVE,
                                                             987654321ULL, &emg, packet,
                                                             sizeof(packet), &status);

    assert(status == VDPP_OK);
    assert(total == VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA + VDPP_TRAILER_SIZE);
    assert(total == 30);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    assert(vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload,
                              &parsed_payload_len) == VDPP_OK); /* CRC valid */
    assert(parsed_hdr.version == VDPP_PROTOCOL_VERSION_1_0);
    assert(parsed_hdr.packet_type == VDPP_PACKET_TYPE_SENSOR_DATA);
    assert(parsed_hdr.device_identifier == VDPP_DEVICE_EMG_BAND_LEFT);
    assert(parsed_hdr.mount_location == VDPP_MOUNT_THIGH_BAND);
    assert(parsed_hdr.status_flags == VDPP_STATUS_FLAG_RECORDING_ACTIVE);
    assert(parsed_hdr.sequence_number == 0); /* first packet from a fresh encoder */
    assert(parsed_hdr.device_timestamp_ms == 987654321ULL);
    assert(parsed_payload_len == VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA);

    vdpp_emg_band_sensor_data_t decoded;
    assert(vdpp_unpack_emg_band_sensor_data(parsed_payload, parsed_payload_len, &decoded) ==
           VDPP_OK);
    assert(decoded.quadriceps == emg.quadriceps);
    assert(decoded.hamstring == emg.hamstring);
    /* No third physical channel on this hardware — see
     * vdpp_encoder_build_emg_band_sensor_data()'s header comment. */
    assert(decoded.raw_emg_ref == 0);

    assert(enc.sequence_number == 1);
}

static void test_emg_band_build_rejects_null_args(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_EMG_BAND_LEFT, VDPP_MOUNT_UNSPECIFIED);
    bioamp_candy_reading_t emg = {0};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;

    assert(vdpp_encoder_build_emg_band_sensor_data(NULL, 0, 0, &emg, packet, sizeof(packet),
                                                    &status) == 0);
    assert(vdpp_encoder_build_emg_band_sensor_data(&enc, 0, 0, NULL, packet, sizeof(packet),
                                                    &status) == 0);
    assert(enc.sequence_number == 0);
}

static void test_emg_band_build_rejects_buffer_too_small(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_EMG_BAND_LEFT, VDPP_MOUNT_UNSPECIFIED);
    bioamp_candy_reading_t emg = {0};
    uint8_t too_small[10];
    vdpp_status_t status;

    size_t total = vdpp_encoder_build_emg_band_sensor_data(&enc, 0, 0, &emg, too_small,
                                                             sizeof(too_small), &status);
    assert(total == 0);
    assert(status == VDPP_ERR_BUFFER_TOO_SMALL);
    assert(enc.sequence_number == 0);
}

/* --------------------------------------------------------------------- */
/* HEARTBEAT                                                              */
/* --------------------------------------------------------------------- */

static void test_heartbeat_build_round_trip(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_RIGHT, VDPP_MOUNT_COMPRESSION_SLEEVE);

    max17048_battery_state_t battery = {
        .voltage_v = 3.842f,
        .percent_soc = 87.3f,
        .charge_rate_percent_per_hr = 0.1f,
        .charge_state = MAX17048_CHARGE_STATE_IDLE_OR_FULL,
    };

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_heartbeat(&enc, 0, 42ULL, &battery, 25, packet,
                                                 sizeof(packet), &status);

    assert(status == VDPP_OK);
    assert(total == VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_HEARTBEAT + VDPP_TRAILER_SIZE);
    assert(total == 28);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    assert(vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload,
                              &parsed_payload_len) == VDPP_OK);
    assert(parsed_hdr.packet_type == VDPP_PACKET_TYPE_HEARTBEAT);

    vdpp_heartbeat_t decoded;
    assert(vdpp_unpack_heartbeat(parsed_payload, parsed_payload_len, &decoded) == VDPP_OK);
    assert(decoded.battery_percentage == 87); /* 87.3 rounds to 87 */
    assert(decoded.battery_millivolts == 3842); /* 3.842V -> 3842mV */
    assert(decoded.board_temperature_c == 25);

    assert(enc.sequence_number == 1);
}

static void test_heartbeat_clamps_soc_above_100(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    max17048_battery_state_t battery = {
        .voltage_v = 4.2f, .percent_soc = 102.5f, /* MAX17048 near-full overshoot */
        .charge_rate_percent_per_hr = 0.0f, .charge_state = MAX17048_CHARGE_STATE_IDLE_OR_FULL,
    };
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total =
        vdpp_encoder_build_heartbeat(&enc, 0, 0, &battery, 20, packet, sizeof(packet), &status);
    assert(status == VDPP_OK);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload, &parsed_payload_len);
    vdpp_heartbeat_t decoded;
    vdpp_unpack_heartbeat(parsed_payload, parsed_payload_len, &decoded);
    assert(decoded.battery_percentage == 100); /* clamped, not wrapped/truncated */
}

static void test_heartbeat_build_rejects_null_args(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;

    assert(vdpp_encoder_build_heartbeat(NULL, 0, 0, NULL, 0, packet, sizeof(packet), &status) ==
           0);
    assert(enc.sequence_number == 0);
}

/* --------------------------------------------------------------------- */
/* DEVICE_INFO                                                            */
/* --------------------------------------------------------------------- */

static void test_device_info_build_round_trip(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_SHIN_GUARD);

    vdpp_device_info_t identity = {
        .fw_major = 1, .fw_minor = 1, .fw_patch = 0, .fw_build = 7,
        .hardware_revision = 0x0100,
        .serial_number = "SP-00A1F23C",
        .mac_address = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF},
    };

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_device_info(&enc, VDPP_STATUS_FLAG_TIME_SYNCHRONIZED,
                                                   999ULL, &identity, packet, sizeof(packet),
                                                   &status);

    assert(status == VDPP_OK);
    assert(total == VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_DEVICE_INFO + VDPP_TRAILER_SIZE);
    assert(total == 56);

    vdpp_header_t parsed_hdr;
    const uint8_t *parsed_payload = NULL;
    size_t parsed_payload_len = 0;
    assert(vdpp_parse_packet(packet, total, &parsed_hdr, &parsed_payload,
                              &parsed_payload_len) == VDPP_OK);
    assert(parsed_hdr.packet_type == VDPP_PACKET_TYPE_DEVICE_INFO);
    assert(parsed_hdr.status_flags == VDPP_STATUS_FLAG_TIME_SYNCHRONIZED);

    vdpp_device_info_t decoded;
    assert(vdpp_unpack_device_info(parsed_payload, parsed_payload_len, &decoded) == VDPP_OK);
    assert(decoded.fw_major == 1 && decoded.fw_build == 7);
    assert(decoded.hardware_revision == 0x0100);
    assert(memcmp(decoded.mac_address, identity.mac_address, 6) == 0);

    assert(enc.sequence_number == 1);
}

/* --------------------------------------------------------------------- */
/* Sequence number progression — shared across ALL packet types          */
/* (see vdpp_encoder.h's documented judgment call on this).              */
/* --------------------------------------------------------------------- */

static void test_sequence_number_shared_across_packet_types(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);

    bmi270_raw_sample_t imu = {0};
    fsr_reading_t fsr = {0};
    adxl372_raw_sample_t high_g = {0};
    max17048_battery_state_t battery = {.voltage_v = 3.7f, .percent_soc = 50.0f};
    vdpp_device_info_t identity = {0};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    vdpp_header_t hdr;
    const uint8_t *payload;
    size_t payload_len;

    assert(enc.sequence_number == 0);

    vdpp_encoder_build_smart_pod_sensor_data(&enc, 0, 0, &imu, &fsr, &high_g, packet,
                                              sizeof(packet), &status);
    vdpp_parse_packet(packet, VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1 +
                                   VDPP_TRAILER_SIZE,
                       &hdr, &payload, &payload_len);
    assert(hdr.sequence_number == 0);

    vdpp_encoder_build_heartbeat(&enc, 0, 0, &battery, 20, packet, sizeof(packet), &status);
    vdpp_parse_packet(packet, VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_HEARTBEAT + VDPP_TRAILER_SIZE,
                       &hdr, &payload, &payload_len);
    assert(hdr.sequence_number == 1); /* continues from the SENSOR_DATA packet above */

    vdpp_encoder_build_device_info(&enc, 0, 0, &identity, packet, sizeof(packet), &status);
    vdpp_parse_packet(packet, VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_DEVICE_INFO + VDPP_TRAILER_SIZE,
                       &hdr, &payload, &payload_len);
    assert(hdr.sequence_number == 2); /* continues again, one shared counter */

    assert(enc.sequence_number == 3);

    vdpp_encoder_reset_sequence(&enc);
    assert(enc.sequence_number == 0);

    vdpp_encoder_build_heartbeat(&enc, 0, 0, &battery, 20, packet, sizeof(packet), &status);
    vdpp_parse_packet(packet, VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_HEARTBEAT + VDPP_TRAILER_SIZE,
                       &hdr, &payload, &payload_len);
    assert(hdr.sequence_number == 0); /* restarted */
}

/* --------------------------------------------------------------------- */
/* Timestamp propagation                                                 */
/* --------------------------------------------------------------------- */

static void test_timestamp_propagates_exactly(void) {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_UNSPECIFIED);
    bmi270_raw_sample_t imu = {0};
    fsr_reading_t fsr = {0};
    adxl372_raw_sample_t high_g = {0};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;

    /* Exercise a large 64-bit value near the field's range, not just a
     * small convenient number, to catch any accidental truncation. */
    uint64_t big_timestamp = 0xFFFFFFFFFFULL; /* ~1.1e12, well beyond 32 bits */
    size_t total = vdpp_encoder_build_smart_pod_sensor_data(
        &enc, 0, big_timestamp, &imu, &fsr, &high_g, packet, sizeof(packet), &status);
    assert(status == VDPP_OK);

    vdpp_header_t hdr;
    const uint8_t *payload;
    size_t payload_len;
    vdpp_parse_packet(packet, total, &hdr, &payload, &payload_len);
    assert(hdr.device_timestamp_ms == big_timestamp);
}

/* --------------------------------------------------------------------- */
/* Status flags derivation                                                */
/* --------------------------------------------------------------------- */

static void test_status_flags_low_battery_threshold_boundary(void) {
    max17048_battery_state_t just_below = {.percent_soc = 14.99f,
                                            .charge_state = MAX17048_CHARGE_STATE_DISCHARGING};
    uint8_t flags = vdpp_encoder_compute_status_flags(&just_below, 0);
    assert((flags & VDPP_STATUS_FLAG_LOW_BATTERY) != 0);

    max17048_battery_state_t exactly_at = {.percent_soc = 15.0f,
                                            .charge_state = MAX17048_CHARGE_STATE_DISCHARGING};
    flags = vdpp_encoder_compute_status_flags(&exactly_at, 0);
    assert((flags & VDPP_STATUS_FLAG_LOW_BATTERY) == 0); /* spec: "< 15%", not "<=" */
}

static void test_status_flags_charging_bit(void) {
    max17048_battery_state_t charging = {.percent_soc = 50.0f,
                                          .charge_state = MAX17048_CHARGE_STATE_CHARGING};
    uint8_t flags = vdpp_encoder_compute_status_flags(&charging, 0);
    assert((flags & VDPP_STATUS_FLAG_CHARGING) != 0);
    assert((flags & VDPP_STATUS_FLAG_LOW_BATTERY) == 0);
}

static void test_status_flags_extra_flags_preserved(void) {
    uint8_t flags = vdpp_encoder_compute_status_flags(NULL, VDPP_STATUS_FLAG_RECORDING_ACTIVE |
                                                                 VDPP_STATUS_FLAG_TIME_SYNCHRONIZED);
    assert(flags == (VDPP_STATUS_FLAG_RECORDING_ACTIVE | VDPP_STATUS_FLAG_TIME_SYNCHRONIZED));

    max17048_battery_state_t low = {.percent_soc = 5.0f,
                                     .charge_state = MAX17048_CHARGE_STATE_DISCHARGING};
    flags = vdpp_encoder_compute_status_flags(&low, VDPP_STATUS_FLAG_RECORDING_ACTIVE);
    assert(flags == (VDPP_STATUS_FLAG_RECORDING_ACTIVE | VDPP_STATUS_FLAG_LOW_BATTERY));
}

int main(void) {
    printf("VDPP encoder host test suite\n");

    RUN(test_smart_pod_build_round_trip);
    RUN(test_smart_pod_build_rejects_null_args);
    RUN(test_smart_pod_build_rejects_buffer_too_small);
    RUN(test_emg_band_build_round_trip);
    RUN(test_emg_band_build_rejects_null_args);
    RUN(test_emg_band_build_rejects_buffer_too_small);
    RUN(test_heartbeat_build_round_trip);
    RUN(test_heartbeat_clamps_soc_above_100);
    RUN(test_heartbeat_build_rejects_null_args);
    RUN(test_device_info_build_round_trip);
    RUN(test_sequence_number_shared_across_packet_types);
    RUN(test_timestamp_propagates_exactly);
    RUN(test_status_flags_low_battery_threshold_boundary);
    RUN(test_status_flags_charging_bit);
    RUN(test_status_flags_extra_flags_preserved);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
