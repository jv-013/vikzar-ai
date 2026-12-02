/**
 * VDPP v1.0 payload pack/unpack — see vdpp_payloads.h for field docs.
 */

#include <string.h>

#include "vdpp_payloads.h"
#include "vdpp_bytes.h"

/* --------------------------------------------------------------------- */
/* Smart Pod SENSOR_DATA — struct "<hhhhhhHHH", 18 bytes                 */
/* --------------------------------------------------------------------- */

vdpp_status_t vdpp_pack_smart_pod_sensor_data(
    const vdpp_smart_pod_sensor_data_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }

    vdpp_put_i16le(&out_buf[0], in->accel_x);
    vdpp_put_i16le(&out_buf[2], in->accel_y);
    vdpp_put_i16le(&out_buf[4], in->accel_z);
    vdpp_put_i16le(&out_buf[6], in->gyro_x);
    vdpp_put_i16le(&out_buf[8], in->gyro_y);
    vdpp_put_i16le(&out_buf[10], in->gyro_z);
    vdpp_put_u16le(&out_buf[12], in->fsr_1);
    vdpp_put_u16le(&out_buf[14], in->fsr_2);
    vdpp_put_u16le(&out_buf[16], in->fsr_3);

    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_smart_pod_sensor_data(
    const uint8_t *buf, size_t buf_len, vdpp_smart_pod_sensor_data_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }

    out->accel_x = vdpp_get_i16le(&buf[0]);
    out->accel_y = vdpp_get_i16le(&buf[2]);
    out->accel_z = vdpp_get_i16le(&buf[4]);
    out->gyro_x = vdpp_get_i16le(&buf[6]);
    out->gyro_y = vdpp_get_i16le(&buf[8]);
    out->gyro_z = vdpp_get_i16le(&buf[10]);
    out->fsr_1 = vdpp_get_u16le(&buf[12]);
    out->fsr_2 = vdpp_get_u16le(&buf[14]);
    out->fsr_3 = vdpp_get_u16le(&buf[16]);

    return VDPP_OK;
}

/* --------------------------------------------------------------------- */
/* VDPP v1.1 — Smart Pod SENSOR_DATA + ADXL372, 24 bytes                 */
/* --------------------------------------------------------------------- */

vdpp_status_t vdpp_pack_smart_pod_sensor_data_v1_1(
    const vdpp_smart_pod_sensor_data_v1_1_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }

    /* Bytes 0-17: literally the v1.0 pack function, not a re-implemented
     * copy of it — this is what makes the byte-identical-prefix property
     * mechanically guaranteed rather than merely intended. */
    vdpp_smart_pod_sensor_data_t v1_0_prefix;
    v1_0_prefix.accel_x = in->accel_x;
    v1_0_prefix.accel_y = in->accel_y;
    v1_0_prefix.accel_z = in->accel_z;
    v1_0_prefix.gyro_x = in->gyro_x;
    v1_0_prefix.gyro_y = in->gyro_y;
    v1_0_prefix.gyro_z = in->gyro_z;
    v1_0_prefix.fsr_1 = in->fsr_1;
    v1_0_prefix.fsr_2 = in->fsr_2;
    v1_0_prefix.fsr_3 = in->fsr_3;

    vdpp_status_t status = vdpp_pack_smart_pod_sensor_data(
        &v1_0_prefix, out_buf, VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA);
    if (status != VDPP_OK) {
        return status;
    }

    /* Bytes 18-23: appended ADXL372 data. */
    vdpp_put_i16le(&out_buf[18], in->adxl372_x);
    vdpp_put_i16le(&out_buf[20], in->adxl372_y);
    vdpp_put_i16le(&out_buf[22], in->adxl372_z);

    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_smart_pod_sensor_data_v1_1(
    const uint8_t *buf, size_t buf_len, vdpp_smart_pod_sensor_data_v1_1_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }

    /* Bytes 0-17: literally the v1.0 unpack function, same rationale as
     * the pack side above. */
    vdpp_smart_pod_sensor_data_t v1_0_prefix;
    vdpp_status_t status = vdpp_unpack_smart_pod_sensor_data(
        buf, VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA, &v1_0_prefix);
    if (status != VDPP_OK) {
        return status;
    }

    out->accel_x = v1_0_prefix.accel_x;
    out->accel_y = v1_0_prefix.accel_y;
    out->accel_z = v1_0_prefix.accel_z;
    out->gyro_x = v1_0_prefix.gyro_x;
    out->gyro_y = v1_0_prefix.gyro_y;
    out->gyro_z = v1_0_prefix.gyro_z;
    out->fsr_1 = v1_0_prefix.fsr_1;
    out->fsr_2 = v1_0_prefix.fsr_2;
    out->fsr_3 = v1_0_prefix.fsr_3;

    out->adxl372_x = vdpp_get_i16le(&buf[18]);
    out->adxl372_y = vdpp_get_i16le(&buf[20]);
    out->adxl372_z = vdpp_get_i16le(&buf[22]);

    return VDPP_OK;
}

/* --------------------------------------------------------------------- */
/* EMG Band SENSOR_DATA — struct "<HHH", 6 bytes                         */
/* --------------------------------------------------------------------- */

vdpp_status_t vdpp_pack_emg_band_sensor_data(
    const vdpp_emg_band_sensor_data_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }

    vdpp_put_u16le(&out_buf[0], in->quadriceps);
    vdpp_put_u16le(&out_buf[2], in->hamstring);
    vdpp_put_u16le(&out_buf[4], in->raw_emg_ref);

    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_emg_band_sensor_data(
    const uint8_t *buf, size_t buf_len, vdpp_emg_band_sensor_data_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }

    out->quadriceps = vdpp_get_u16le(&buf[0]);
    out->hamstring = vdpp_get_u16le(&buf[2]);
    out->raw_emg_ref = vdpp_get_u16le(&buf[4]);

    return VDPP_OK;
}

/* --------------------------------------------------------------------- */
/* HEARTBEAT — struct "<BHb", 4 bytes                                    */
/* --------------------------------------------------------------------- */

vdpp_status_t vdpp_pack_heartbeat(
    const vdpp_heartbeat_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_HEARTBEAT) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }

    out_buf[0] = in->battery_percentage;
    vdpp_put_u16le(&out_buf[1], in->battery_millivolts);
    out_buf[3] = (uint8_t)in->board_temperature_c;

    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_heartbeat(
    const uint8_t *buf, size_t buf_len, vdpp_heartbeat_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_HEARTBEAT) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }

    out->battery_percentage = buf[0];
    out->battery_millivolts = vdpp_get_u16le(&buf[1]);
    out->board_temperature_c = (int8_t)buf[3];

    return VDPP_OK;
}

/* --------------------------------------------------------------------- */
/* DEVICE_INFO — struct "<BBBBH16s6s4x", 32 bytes                        */
/* --------------------------------------------------------------------- */

vdpp_status_t vdpp_pack_device_info(
    const vdpp_device_info_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_DEVICE_INFO) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }

    out_buf[0] = in->fw_major;
    out_buf[1] = in->fw_minor;
    out_buf[2] = in->fw_patch;
    out_buf[3] = in->fw_build;
    vdpp_put_u16le(&out_buf[4], in->hardware_revision);

    memset(&out_buf[6], 0, 16);
    memcpy(&out_buf[6], in->serial_number,
           strnlen(in->serial_number, sizeof(in->serial_number)));

    memcpy(&out_buf[22], in->mac_address, 6);

    memset(&out_buf[28], 0, 4); /* reserved */

    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_device_info(
    const uint8_t *buf, size_t buf_len, vdpp_device_info_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_DEVICE_INFO) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }

    out->fw_major = buf[0];
    out->fw_minor = buf[1];
    out->fw_patch = buf[2];
    out->fw_build = buf[3];
    out->hardware_revision = vdpp_get_u16le(&buf[4]);

    memcpy(out->serial_number, &buf[6], 16);
    memcpy(out->mac_address, &buf[22], 6);
    /* buf[28..31] reserved, intentionally not surfaced */

    return VDPP_OK;
}

/* --------------------------------------------------------------------- */
/* COMMAND_REQ / COMMAND_ACK sub-payloads                                */
/* --------------------------------------------------------------------- */

vdpp_status_t vdpp_pack_time_sync_request(
    const vdpp_cmd_time_sync_request_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_TIME_SYNC_REQUEST) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    vdpp_put_u64le(&out_buf[0], in->laptop_timestamp_ms);
    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_time_sync_request(
    const uint8_t *buf, size_t buf_len, vdpp_cmd_time_sync_request_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_TIME_SYNC_REQUEST) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }
    out->laptop_timestamp_ms = vdpp_get_u64le(&buf[0]);
    return VDPP_OK;
}

vdpp_status_t vdpp_pack_time_sync_response(
    const vdpp_cmd_time_sync_response_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_TIME_SYNC_RESPONSE) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    vdpp_put_u64le(&out_buf[0], in->laptop_timestamp_ms);
    vdpp_put_u64le(&out_buf[8], in->device_rx_timestamp_ms);
    vdpp_put_u64le(&out_buf[16], in->device_tx_timestamp_ms);
    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_time_sync_response(
    const uint8_t *buf, size_t buf_len, vdpp_cmd_time_sync_response_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_TIME_SYNC_RESPONSE) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }
    out->laptop_timestamp_ms = vdpp_get_u64le(&buf[0]);
    out->device_rx_timestamp_ms = vdpp_get_u64le(&buf[8]);
    out->device_tx_timestamp_ms = vdpp_get_u64le(&buf[16]);
    return VDPP_OK;
}

vdpp_status_t vdpp_pack_start_capture(
    const vdpp_cmd_start_capture_t *in, uint8_t *out_buf, size_t out_buf_size) {
    if (in == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_PAYLOAD_LEN_START_CAPTURE) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    vdpp_put_u32le(&out_buf[0], in->session_id_hash);
    return VDPP_OK;
}

vdpp_status_t vdpp_unpack_start_capture(
    const uint8_t *buf, size_t buf_len, vdpp_cmd_start_capture_t *out) {
    if (buf == NULL || out == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len != VDPP_PAYLOAD_LEN_START_CAPTURE) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }
    out->session_id_hash = vdpp_get_u32le(&buf[0]);
    return VDPP_OK;
}
