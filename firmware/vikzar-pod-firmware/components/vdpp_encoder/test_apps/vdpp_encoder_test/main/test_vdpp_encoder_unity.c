/**
 * On-target Unity port of the vdpp_encoder happy-path tests. Deliberately
 * smaller than tools/host_tests/test_vdpp_encoder.c (the primary,
 * currently-executed regression suite) — see components/vdpp/test_apps/
 * vdpp_test for why both exist. Unlike the driver test apps, this
 * component has no hardware dependency at all, so this on-target run
 * mainly guards against struct layout/alignment differences between the
 * host compiler and the real embedded target, not anything wiring-
 * related.
 */

#include "unity.h"

#include "vdpp_encoder.h"

TEST_CASE("smart pod SENSOR_DATA packet builds and round-trips on target", "[vdpp_encoder]") {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_SHIN_GUARD);

    bmi270_raw_sample_t imu = {.accel_x = 100, .accel_y = -100, .accel_z = 16000,
                                .gyro_x = 0, .gyro_y = 0, .gyro_z = 0};
    fsr_reading_t fsr = {.fsr_1 = 1000, .fsr_2 = 2000, .fsr_3 = 3000};
    adxl372_raw_sample_t high_g = {.x = 10, .y = -10, .z = 0};

    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total = vdpp_encoder_build_smart_pod_sensor_data(
        &enc, 0, 12345ULL, &imu, &fsr, &high_g, packet, sizeof(packet), &status);

    TEST_ASSERT_EQUAL(VDPP_OK, status);
    TEST_ASSERT_EQUAL(48, total);

    vdpp_header_t hdr;
    const uint8_t *payload;
    size_t payload_len;
    TEST_ASSERT_EQUAL(VDPP_OK, vdpp_parse_packet(packet, total, &hdr, &payload, &payload_len));

    vdpp_smart_pod_sensor_data_v1_1_t decoded;
    TEST_ASSERT_EQUAL(VDPP_OK,
                       vdpp_unpack_smart_pod_sensor_data_v1_1(payload, payload_len, &decoded));
    TEST_ASSERT_EQUAL_INT16(imu.accel_z, decoded.accel_z);
    TEST_ASSERT_EQUAL_UINT16(fsr.fsr_2, decoded.fsr_2);
    TEST_ASSERT_EQUAL_INT16(high_g.x, decoded.adxl372_x);
}

TEST_CASE("HEARTBEAT and DEVICE_INFO packets build on target", "[vdpp_encoder]") {
    vdpp_encoder_t enc;
    vdpp_encoder_init(&enc, VDPP_DEVICE_SMART_POD_LEFT, VDPP_MOUNT_SHIN_GUARD);

    max17048_battery_state_t battery = {.voltage_v = 3.9f, .percent_soc = 60.0f,
                                         .charge_state = MAX17048_CHARGE_STATE_IDLE_OR_FULL};
    uint8_t packet[VDPP_MAX_PACKET_SIZE];
    vdpp_status_t status;
    size_t total =
        vdpp_encoder_build_heartbeat(&enc, 0, 0, &battery, 22, packet, sizeof(packet), &status);
    TEST_ASSERT_EQUAL(VDPP_OK, status);
    TEST_ASSERT_EQUAL(28, total);

    vdpp_device_info_t identity = {.fw_major = 1, .hardware_revision = 0x0100};
    total = vdpp_encoder_build_device_info(&enc, 0, 0, &identity, packet, sizeof(packet),
                                            &status);
    TEST_ASSERT_EQUAL(VDPP_OK, status);
    TEST_ASSERT_EQUAL(56, total);
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
