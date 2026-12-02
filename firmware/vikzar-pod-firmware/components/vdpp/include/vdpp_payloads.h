/**
 * VDPP v1.0 payload structs and pack/unpack helpers.
 *
 * One in-memory struct + a pair of pack()/unpack() functions per payload
 * defined in docs/development/VDPP_v1.0.md section 5. Each pack() writes
 * exactly the fixed VDPP_PAYLOAD_LEN_* bytes for that payload (see vdpp.h)
 * in little-endian order; each unpack() is the inverse and validates the
 * input buffer is at least that long.
 *
 * Pure ISO C99, no ESP-IDF/FreeRTOS dependency.
 */

#ifndef VIKZAR_VDPP_PAYLOADS_H
#define VIKZAR_VDPP_PAYLOADS_H

#include <stddef.h>
#include <stdint.h>

#include "vdpp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* 5.1.A — Smart Pod SENSOR_DATA (L = 18 bytes, struct "<hhhhhhHHH")     */
/* --------------------------------------------------------------------- */

typedef struct {
    int16_t  accel_x; /* +-16g,      1 LSB = 0.000488 g */
    int16_t  accel_y;
    int16_t  accel_z;
    int16_t  gyro_x;   /* +-2000 deg/s, 1 LSB = 0.061 deg/s */
    int16_t  gyro_y;
    int16_t  gyro_z;
    uint16_t fsr_1;    /* 0-4095, 12-bit ADC, heel / primary */
    uint16_t fsr_2;    /* 0-4095, midfoot */
    uint16_t fsr_3;    /* 0-4095, forefoot */
} vdpp_smart_pod_sensor_data_t;

vdpp_status_t vdpp_pack_smart_pod_sensor_data(
    const vdpp_smart_pod_sensor_data_t *in, uint8_t *out_buf, size_t out_buf_size);

vdpp_status_t vdpp_unpack_smart_pod_sensor_data(
    const uint8_t *buf, size_t buf_len, vdpp_smart_pod_sensor_data_t *out);

/* --------------------------------------------------------------------- */
/* VDPP v1.1 — Smart Pod SENSOR_DATA + ADXL372 (L = 24 bytes)            */
/*                                                                       */
/* See vdpp.h's VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1 comment for  */
/* the full backward-compatibility rationale. Fields 1-9 below are       */
/* identical in name, type, and wire order to                            */
/* vdpp_smart_pod_sensor_data_t above — this is deliberate duplication,  */
/* not composition (no nested struct), matching this codebase's existing */
/* flat-struct style for payload types. adxl372_x/y/z are raw 12-bit-    */
/* sign-extended counts from components/adxl372's                       */
/* adxl372_raw_sample_t — not scaled to g, same "raw counts on the wire" */
/* convention as every other channel in this protocol.                  */
/* --------------------------------------------------------------------- */

typedef struct {
    int16_t  accel_x; /* +-16g,      1 LSB = 0.000488 g */
    int16_t  accel_y;
    int16_t  accel_z;
    int16_t  gyro_x;   /* +-2000 deg/s, 1 LSB = 0.061 deg/s */
    int16_t  gyro_y;
    int16_t  gyro_z;
    uint16_t fsr_1;    /* 0-4095, 12-bit ADC, heel / primary */
    uint16_t fsr_2;    /* 0-4095, midfoot */
    uint16_t fsr_3;    /* 0-4095, forefoot */
    int16_t  adxl372_x; /* +-200g, ~100 mg/LSB, raw 12-bit sign-extended */
    int16_t  adxl372_y;
    int16_t  adxl372_z;
} vdpp_smart_pod_sensor_data_v1_1_t;

/**
 * Writes the 24-byte v1.1 payload. Bytes 0-17 are produced by literally
 * calling vdpp_pack_smart_pod_sensor_data() on the first 9 fields — the
 * byte-identical-prefix property is mechanically guaranteed by sharing
 * the code path, not just aimed for.
 */
vdpp_status_t vdpp_pack_smart_pod_sensor_data_v1_1(
    const vdpp_smart_pod_sensor_data_v1_1_t *in, uint8_t *out_buf, size_t out_buf_size);

/**
 * Reads the 24-byte v1.1 payload. Requires buf_len to be exactly
 * VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1 (24) — a caller holding a
 * packet whose declared payload_length is 18 (a v1.0 device) should call
 * vdpp_unpack_smart_pod_sensor_data() instead, not this function; the
 * dispatch between the two belongs to the caller (device_identifier +
 * payload_length), not to this function guessing.
 */
vdpp_status_t vdpp_unpack_smart_pod_sensor_data_v1_1(
    const uint8_t *buf, size_t buf_len, vdpp_smart_pod_sensor_data_v1_1_t *out);

/* --------------------------------------------------------------------- */
/* 5.1.B — EMG Band SENSOR_DATA (L = 6 bytes, struct "<HHH")             */
/* --------------------------------------------------------------------- */

typedef struct {
    uint16_t quadriceps;   /* 0-4095, 12-bit ADC */
    uint16_t hamstring;    /* 0-4095, 12-bit ADC */
    uint16_t raw_emg_ref;  /* 0-4095, 12-bit ADC, reference electrode */
} vdpp_emg_band_sensor_data_t;

vdpp_status_t vdpp_pack_emg_band_sensor_data(
    const vdpp_emg_band_sensor_data_t *in, uint8_t *out_buf, size_t out_buf_size);

vdpp_status_t vdpp_unpack_emg_band_sensor_data(
    const uint8_t *buf, size_t buf_len, vdpp_emg_band_sensor_data_t *out);

/* --------------------------------------------------------------------- */
/* 5.2 — HEARTBEAT (L = 4 bytes, struct "<BHb")                          */
/* --------------------------------------------------------------------- */

typedef struct {
    uint8_t battery_percentage; /* 0-100 */
    uint16_t battery_millivolts;
    int8_t  board_temperature_c;
} vdpp_heartbeat_t;

vdpp_status_t vdpp_pack_heartbeat(
    const vdpp_heartbeat_t *in, uint8_t *out_buf, size_t out_buf_size);

vdpp_status_t vdpp_unpack_heartbeat(
    const uint8_t *buf, size_t buf_len, vdpp_heartbeat_t *out);

/* --------------------------------------------------------------------- */
/* 5.3 — DEVICE_INFO (L = 32 bytes, struct "<BBBBH16s6s4x")              */
/* --------------------------------------------------------------------- */

typedef struct {
    uint8_t fw_major;
    uint8_t fw_minor;
    uint8_t fw_patch;
    uint8_t fw_build;
    uint16_t hardware_revision;   /* e.g. 0x0100 = v1.0 */
    char    serial_number[16];    /* ASCII, NUL-padded; not guaranteed NUL-terminated if all 16 used */
    uint8_t mac_address[6];
    /* 4 reserved bytes for alignment/future build info, written as 0 */
} vdpp_device_info_t;

vdpp_status_t vdpp_pack_device_info(
    const vdpp_device_info_t *in, uint8_t *out_buf, size_t out_buf_size);

vdpp_status_t vdpp_unpack_device_info(
    const uint8_t *buf, size_t buf_len, vdpp_device_info_t *out);

/* --------------------------------------------------------------------- */
/* 5.4 — COMMAND_REQ / COMMAND_ACK sub-payloads                          */
/* --------------------------------------------------------------------- */

typedef struct {
    uint64_t laptop_timestamp_ms;
} vdpp_cmd_time_sync_request_t;

vdpp_status_t vdpp_pack_time_sync_request(
    const vdpp_cmd_time_sync_request_t *in, uint8_t *out_buf, size_t out_buf_size);
vdpp_status_t vdpp_unpack_time_sync_request(
    const uint8_t *buf, size_t buf_len, vdpp_cmd_time_sync_request_t *out);

typedef struct {
    uint64_t laptop_timestamp_ms;
    uint64_t device_rx_timestamp_ms;
    uint64_t device_tx_timestamp_ms;
} vdpp_cmd_time_sync_response_t;

vdpp_status_t vdpp_pack_time_sync_response(
    const vdpp_cmd_time_sync_response_t *in, uint8_t *out_buf, size_t out_buf_size);
vdpp_status_t vdpp_unpack_time_sync_response(
    const uint8_t *buf, size_t buf_len, vdpp_cmd_time_sync_response_t *out);

typedef struct {
    uint32_t session_id_hash;
} vdpp_cmd_start_capture_t;

vdpp_status_t vdpp_pack_start_capture(
    const vdpp_cmd_start_capture_t *in, uint8_t *out_buf, size_t out_buf_size);
vdpp_status_t vdpp_unpack_start_capture(
    const uint8_t *buf, size_t buf_len, vdpp_cmd_start_capture_t *out);

/* STOP_CAPTURE and ENTER_DEEP_SLEEP carry no payload (L = 0); there is
 * nothing to pack/unpack for them beyond the envelope's payload_length
 * being 0, which callers check directly. */

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_VDPP_PAYLOADS_H */
