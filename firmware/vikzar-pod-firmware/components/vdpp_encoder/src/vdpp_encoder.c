/**
 * VDPP packet encoder implementation — see vdpp_encoder.h.
 */

#include <string.h>

#include "vdpp_encoder.h"

void vdpp_encoder_init(vdpp_encoder_t *enc, vdpp_device_identifier_t device_identifier,
                        vdpp_mount_location_t mount_location) {
    if (enc == NULL) {
        return;
    }
    enc->device_identifier = device_identifier;
    enc->mount_location = mount_location;
    enc->sequence_number = 0;
}

void vdpp_encoder_reset_sequence(vdpp_encoder_t *enc) {
    if (enc == NULL) {
        return;
    }
    enc->sequence_number = 0;
}

uint8_t vdpp_encoder_compute_status_flags(const max17048_battery_state_t *battery,
                                           uint8_t extra_flags) {
    uint8_t flags = extra_flags;

    if (battery != NULL) {
        if (battery->percent_soc < (float)VDPP_LOW_BATTERY_SOC_THRESHOLD_PERCENT) {
            flags |= VDPP_STATUS_FLAG_LOW_BATTERY;
        }
        if (battery->charge_state == MAX17048_CHARGE_STATE_CHARGING) {
            flags |= VDPP_STATUS_FLAG_CHARGING;
        }
    }

    return flags;
}

static vdpp_header_t build_header(const vdpp_encoder_t *enc, uint8_t status_flags,
                                   uint64_t device_timestamp_ms) {
    vdpp_header_t header;
    header.version = VDPP_PROTOCOL_VERSION_1_0; /* VDPP v1.1 does not bump the wire version */
    header.packet_type = VDPP_PACKET_TYPE_SENSOR_DATA; /* overwritten by each caller below */
    header.device_identifier = (uint8_t)enc->device_identifier;
    header.mount_location = (uint8_t)enc->mount_location;
    header.status_flags = status_flags;
    header.sequence_number = enc->sequence_number;
    header.device_timestamp_ms = device_timestamp_ms;
    header.payload_length = 0; /* overwritten by vdpp_build_packet */
    return header;
}

size_t vdpp_encoder_build_smart_pod_sensor_data(
    vdpp_encoder_t *enc, uint8_t status_flags, uint64_t device_timestamp_ms,
    const bmi270_raw_sample_t *imu, const fsr_reading_t *fsr,
    const adxl372_raw_sample_t *high_g, uint8_t *out_buf, size_t out_buf_size,
    vdpp_status_t *out_status) {
    vdpp_status_t status;

    if (enc == NULL || imu == NULL || fsr == NULL || high_g == NULL || out_buf == NULL) {
        status = VDPP_ERR_BUFFER_TOO_SMALL;
        goto done;
    }

    vdpp_smart_pod_sensor_data_v1_1_t combined;
    combined.accel_x = imu->accel_x;
    combined.accel_y = imu->accel_y;
    combined.accel_z = imu->accel_z;
    combined.gyro_x = imu->gyro_x;
    combined.gyro_y = imu->gyro_y;
    combined.gyro_z = imu->gyro_z;
    combined.fsr_1 = fsr->fsr_1;
    combined.fsr_2 = fsr->fsr_2;
    combined.fsr_3 = fsr->fsr_3;
    combined.adxl372_x = high_g->x;
    combined.adxl372_y = high_g->y;
    combined.adxl372_z = high_g->z;

    uint8_t payload[VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1];
    status = vdpp_pack_smart_pod_sensor_data_v1_1(&combined, payload, sizeof(payload));
    if (status != VDPP_OK) {
        goto done;
    }

    vdpp_header_t header = build_header(enc, status_flags, device_timestamp_ms);
    header.packet_type = VDPP_PACKET_TYPE_SENSOR_DATA;
    header.device_identifier = (uint8_t)enc->device_identifier;

    size_t total = vdpp_build_packet(&header, payload, sizeof(payload), out_buf, out_buf_size,
                                      &status);
    if (status == VDPP_OK && total > 0) {
        enc->sequence_number++;
        if (out_status != NULL) {
            *out_status = VDPP_OK;
        }
        return total;
    }

done:
    if (out_status != NULL) {
        *out_status = status;
    }
    return 0;
}

size_t vdpp_encoder_build_emg_band_sensor_data(vdpp_encoder_t *enc, uint8_t status_flags,
                                                uint64_t device_timestamp_ms,
                                                const bioamp_candy_reading_t *emg,
                                                uint8_t *out_buf, size_t out_buf_size,
                                                vdpp_status_t *out_status) {
    vdpp_status_t status;

    if (enc == NULL || emg == NULL || out_buf == NULL) {
        status = VDPP_ERR_BUFFER_TOO_SMALL;
        goto done;
    }

    vdpp_emg_band_sensor_data_t payload_struct;
    payload_struct.quadriceps = emg->quadriceps;
    payload_struct.hamstring = emg->hamstring;
    /* No third physical channel on this hardware — see this function's
     * header comment in vdpp_encoder.h. */
    payload_struct.raw_emg_ref = 0;

    uint8_t payload[VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA];
    status = vdpp_pack_emg_band_sensor_data(&payload_struct, payload, sizeof(payload));
    if (status != VDPP_OK) {
        goto done;
    }

    vdpp_header_t header = build_header(enc, status_flags, device_timestamp_ms);
    header.packet_type = VDPP_PACKET_TYPE_SENSOR_DATA;
    header.device_identifier = (uint8_t)enc->device_identifier;

    size_t total = vdpp_build_packet(&header, payload, sizeof(payload), out_buf, out_buf_size,
                                      &status);
    if (status == VDPP_OK && total > 0) {
        enc->sequence_number++;
        if (out_status != NULL) {
            *out_status = VDPP_OK;
        }
        return total;
    }

done:
    if (out_status != NULL) {
        *out_status = status;
    }
    return 0;
}

static uint8_t clamp_percent_to_u8(float percent_soc) {
    if (percent_soc < 0.0f) {
        percent_soc = 0.0f;
    } else if (percent_soc > 100.0f) {
        percent_soc = 100.0f;
    }
    return (uint8_t)(percent_soc + 0.5f); /* round to nearest */
}

static uint16_t volts_to_millivolts(float voltage_v) {
    float millivolts = voltage_v * 1000.0f;
    if (millivolts < 0.0f) {
        millivolts = 0.0f;
    } else if (millivolts > 65535.0f) {
        millivolts = 65535.0f;
    }
    return (uint16_t)(millivolts + 0.5f);
}

size_t vdpp_encoder_build_heartbeat(vdpp_encoder_t *enc, uint8_t status_flags,
                                     uint64_t device_timestamp_ms,
                                     const max17048_battery_state_t *battery,
                                     int8_t board_temperature_c, uint8_t *out_buf,
                                     size_t out_buf_size, vdpp_status_t *out_status) {
    vdpp_status_t status;

    if (enc == NULL || battery == NULL || out_buf == NULL) {
        status = VDPP_ERR_BUFFER_TOO_SMALL;
        goto done;
    }

    vdpp_heartbeat_t hb;
    hb.battery_percentage = clamp_percent_to_u8(battery->percent_soc);
    hb.battery_millivolts = volts_to_millivolts(battery->voltage_v);
    hb.board_temperature_c = board_temperature_c;

    uint8_t payload[VDPP_PAYLOAD_LEN_HEARTBEAT];
    status = vdpp_pack_heartbeat(&hb, payload, sizeof(payload));
    if (status != VDPP_OK) {
        goto done;
    }

    vdpp_header_t header = build_header(enc, status_flags, device_timestamp_ms);
    header.packet_type = VDPP_PACKET_TYPE_HEARTBEAT;

    size_t total = vdpp_build_packet(&header, payload, sizeof(payload), out_buf, out_buf_size,
                                      &status);
    if (status == VDPP_OK && total > 0) {
        enc->sequence_number++;
        if (out_status != NULL) {
            *out_status = VDPP_OK;
        }
        return total;
    }

done:
    if (out_status != NULL) {
        *out_status = status;
    }
    return 0;
}

size_t vdpp_encoder_build_device_info(vdpp_encoder_t *enc, uint8_t status_flags,
                                       uint64_t device_timestamp_ms,
                                       const vdpp_device_info_t *identity, uint8_t *out_buf,
                                       size_t out_buf_size, vdpp_status_t *out_status) {
    vdpp_status_t status;

    if (enc == NULL || identity == NULL || out_buf == NULL) {
        status = VDPP_ERR_BUFFER_TOO_SMALL;
        goto done;
    }

    uint8_t payload[VDPP_PAYLOAD_LEN_DEVICE_INFO];
    status = vdpp_pack_device_info(identity, payload, sizeof(payload));
    if (status != VDPP_OK) {
        goto done;
    }

    vdpp_header_t header = build_header(enc, status_flags, device_timestamp_ms);
    header.packet_type = VDPP_PACKET_TYPE_DEVICE_INFO;

    size_t total = vdpp_build_packet(&header, payload, sizeof(payload), out_buf, out_buf_size,
                                      &status);
    if (status == VDPP_OK && total > 0) {
        enc->sequence_number++;
        if (out_status != NULL) {
            *out_status = VDPP_OK;
        }
        return total;
    }

done:
    if (out_status != NULL) {
        *out_status = status;
    }
    return 0;
}
