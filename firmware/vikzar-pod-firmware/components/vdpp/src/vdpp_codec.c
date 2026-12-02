/**
 * VDPP v1.0 header codec + full packet build/parse.
 *
 * Header wire layout (22 bytes total — see vdpp.h for the derivation):
 *   0-1   magic        (0x56, 0x44)
 *   2     version
 *   3     packet_type
 *   4     device_identifier
 *   5     mount_location
 *   6     status_flags
 *   7     reserved            (always 0x00 on the wire)
 *   8-11  sequence_number     (uint32, LE)
 *   12-19 device_timestamp_ms (uint64, LE)
 *   20-21 payload_length      (uint16, LE)
 *
 * Followed by `payload_length` payload bytes, followed by a 2-byte
 * CRC-16/CCITT-FALSE trailer covering every byte from offset 0 through
 * the last payload byte (i.e. NOT covering the trailer itself).
 */

#include <string.h>

#include "vdpp.h"
#include "vdpp_bytes.h"

#define VDPP_OFFSET_MAGIC0    0
#define VDPP_OFFSET_MAGIC1    1
#define VDPP_OFFSET_VERSION   2
#define VDPP_OFFSET_PKT_TYPE  3
#define VDPP_OFFSET_DEVICE_ID 4
#define VDPP_OFFSET_MOUNT     5
#define VDPP_OFFSET_STATUS    6
#define VDPP_OFFSET_RESERVED  7
#define VDPP_OFFSET_SEQ       8
#define VDPP_OFFSET_TS        12
#define VDPP_OFFSET_PAYLOAD_LEN 20

vdpp_status_t vdpp_encode_header(const vdpp_header_t *header,
                                  uint8_t *out_buf, size_t out_buf_size) {
    if (header == NULL || out_buf == NULL) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }
    if (out_buf_size < VDPP_HEADER_SIZE) {
        return VDPP_ERR_BUFFER_TOO_SMALL;
    }

    out_buf[VDPP_OFFSET_MAGIC0] = VDPP_MAGIC_BYTE_0;
    out_buf[VDPP_OFFSET_MAGIC1] = VDPP_MAGIC_BYTE_1;
    out_buf[VDPP_OFFSET_VERSION] = header->version;
    out_buf[VDPP_OFFSET_PKT_TYPE] = header->packet_type;
    out_buf[VDPP_OFFSET_DEVICE_ID] = header->device_identifier;
    out_buf[VDPP_OFFSET_MOUNT] = header->mount_location;
    out_buf[VDPP_OFFSET_STATUS] = header->status_flags;
    out_buf[VDPP_OFFSET_RESERVED] = 0x00u;
    vdpp_put_u32le(&out_buf[VDPP_OFFSET_SEQ], header->sequence_number);
    vdpp_put_u64le(&out_buf[VDPP_OFFSET_TS], header->device_timestamp_ms);
    vdpp_put_u16le(&out_buf[VDPP_OFFSET_PAYLOAD_LEN], header->payload_length);

    return VDPP_OK;
}

vdpp_status_t vdpp_decode_header(const uint8_t *buf, size_t buf_len,
                                  vdpp_header_t *out_header) {
    if (buf == NULL || out_header == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf_len < VDPP_HEADER_SIZE) {
        return VDPP_ERR_TOO_SHORT;
    }
    if (buf[VDPP_OFFSET_MAGIC0] != VDPP_MAGIC_BYTE_0 ||
        buf[VDPP_OFFSET_MAGIC1] != VDPP_MAGIC_BYTE_1) {
        return VDPP_ERR_INVALID_MAGIC;
    }

    uint8_t version = buf[VDPP_OFFSET_VERSION];
    if (version != VDPP_PROTOCOL_VERSION_1_0) {
        return VDPP_ERR_UNSUPPORTED_VERSION;
    }

    out_header->version = version;
    out_header->packet_type = buf[VDPP_OFFSET_PKT_TYPE];
    out_header->device_identifier = buf[VDPP_OFFSET_DEVICE_ID];
    out_header->mount_location = buf[VDPP_OFFSET_MOUNT];
    out_header->status_flags = buf[VDPP_OFFSET_STATUS];
    /* buf[VDPP_OFFSET_RESERVED] intentionally ignored on decode, per
     * VDPP_v1.0.md section 7 rule 2 ("safely ignore" unrecognized/reserved
     * content rather than rejecting on it). */
    out_header->sequence_number = vdpp_get_u32le(&buf[VDPP_OFFSET_SEQ]);
    out_header->device_timestamp_ms = vdpp_get_u64le(&buf[VDPP_OFFSET_TS]);
    out_header->payload_length = vdpp_get_u16le(&buf[VDPP_OFFSET_PAYLOAD_LEN]);

    return VDPP_OK;
}

size_t vdpp_build_packet(const vdpp_header_t *header,
                          const uint8_t *payload, size_t payload_len,
                          uint8_t *out_buf, size_t out_buf_size,
                          vdpp_status_t *out_status) {
    vdpp_status_t status = VDPP_OK;
    size_t total_len = VDPP_HEADER_SIZE + payload_len + VDPP_TRAILER_SIZE;

    if (header == NULL || out_buf == NULL || (payload_len > 0 && payload == NULL)) {
        status = VDPP_ERR_BUFFER_TOO_SMALL;
        goto done;
    }
    if (payload_len > VDPP_MAX_PAYLOAD_SIZE) {
        status = VDPP_ERR_PAYLOAD_TOO_LARGE;
        goto done;
    }
    if (out_buf_size < total_len) {
        status = VDPP_ERR_BUFFER_TOO_SMALL;
        goto done;
    }

    {
        vdpp_header_t hdr = *header;
        hdr.payload_length = (uint16_t)payload_len;

        status = vdpp_encode_header(&hdr, out_buf, out_buf_size);
        if (status != VDPP_OK) {
            goto done;
        }
    }

    if (payload_len > 0) {
        memcpy(&out_buf[VDPP_HEADER_SIZE], payload, payload_len);
    }

    {
        size_t crc_coverage = VDPP_HEADER_SIZE + payload_len;
        uint16_t crc = vdpp_crc16_ccitt_false(out_buf, crc_coverage);
        vdpp_put_u16le(&out_buf[crc_coverage], crc);
    }

    if (out_status != NULL) {
        *out_status = VDPP_OK;
    }
    return total_len;

done:
    if (out_status != NULL) {
        *out_status = status;
    }
    return 0;
}

vdpp_status_t vdpp_parse_packet(const uint8_t *buf, size_t buf_len,
                                 vdpp_header_t *out_header,
                                 const uint8_t **out_payload,
                                 size_t *out_payload_len) {
    vdpp_status_t status;

    if (buf == NULL || out_header == NULL || out_payload == NULL ||
        out_payload_len == NULL) {
        return VDPP_ERR_TOO_SHORT;
    }

    if (buf_len < VDPP_HEADER_SIZE + VDPP_TRAILER_SIZE) {
        return VDPP_ERR_TOO_SHORT;
    }

    status = vdpp_decode_header(buf, buf_len, out_header);
    if (status != VDPP_OK) {
        return status;
    }

    size_t payload_len = out_header->payload_length;
    size_t expected_total = VDPP_HEADER_SIZE + payload_len + VDPP_TRAILER_SIZE;
    if (payload_len > VDPP_MAX_PAYLOAD_SIZE || buf_len != expected_total) {
        return VDPP_ERR_LENGTH_MISMATCH;
    }

    size_t crc_offset = VDPP_HEADER_SIZE + payload_len;
    uint16_t received_crc = vdpp_get_u16le(&buf[crc_offset]);
    uint16_t computed_crc = vdpp_crc16_ccitt_false(buf, crc_offset);
    if (received_crc != computed_crc) {
        return VDPP_ERR_CRC_MISMATCH;
    }

    *out_payload = &buf[VDPP_HEADER_SIZE];
    *out_payload_len = payload_len;
    return VDPP_OK;
}
