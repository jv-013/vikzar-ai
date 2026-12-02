/**
 * VDPP v1.0 — Vikzar Device Data Protocol.
 *
 * Wire-format envelope per docs/development/VDPP_v1.0.md.
 *
 * Envelope byte layout (authoritative — derived from the spec's own field
 * offset table, trailer-position formula, and CRC-coverage description,
 * all three of which agree on a 22-byte header even though the spec's
 * prose/diagram titles say "20-byte Header"; see firmware/vikzar-pod-firmware
 * top-level README for the full trace):
 *
 *   [ HEADER: 22 bytes ][ PAYLOAD: L bytes ][ TRAILER: 2 bytes (CRC-16) ]
 *
 * This header is pure ISO C99 with no ESP-IDF or FreeRTOS dependency, so it
 * can be built and unit-tested on the host as well as on-target.
 */

#ifndef VIKZAR_VDPP_H
#define VIKZAR_VDPP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Envelope framing constants                                            */
/* --------------------------------------------------------------------- */

#define VDPP_MAGIC_BYTE_0 ((uint8_t)0x56) /* 'V' */
#define VDPP_MAGIC_BYTE_1 ((uint8_t)0x44) /* 'D' */

#define VDPP_PROTOCOL_VERSION_1_0 ((uint8_t)0x01)

#define VDPP_HEADER_SIZE  ((size_t)22)
#define VDPP_TRAILER_SIZE ((size_t)2)

/* Largest payload defined by VDPP v1.0 is DEVICE_INFO at 32 bytes. */
#define VDPP_MAX_PAYLOAD_SIZE ((size_t)32)
#define VDPP_MAX_PACKET_SIZE \
    (VDPP_HEADER_SIZE + VDPP_MAX_PAYLOAD_SIZE + VDPP_TRAILER_SIZE) /* 56 */

/* --------------------------------------------------------------------- */
/* Enumerations (VDPP_v1.0.md sections 4-6)                              */
/* --------------------------------------------------------------------- */

typedef enum {
    VDPP_PACKET_TYPE_SENSOR_DATA = 0x01,
    VDPP_PACKET_TYPE_HEARTBEAT   = 0x02,
    VDPP_PACKET_TYPE_DEVICE_INFO = 0x03,
    VDPP_PACKET_TYPE_COMMAND_REQ = 0x04,
    VDPP_PACKET_TYPE_COMMAND_ACK = 0x05,
} vdpp_packet_type_t;

typedef enum {
    VDPP_DEVICE_SMART_POD_LEFT  = 0x01,
    VDPP_DEVICE_SMART_POD_RIGHT = 0x02,
    VDPP_DEVICE_EMG_BAND_LEFT   = 0x03,
    VDPP_DEVICE_EMG_BAND_RIGHT  = 0x04,
} vdpp_device_identifier_t;

typedef enum {
    VDPP_MOUNT_UNSPECIFIED         = 0x00,
    VDPP_MOUNT_SHIN_GUARD           = 0x01,
    VDPP_MOUNT_COMPRESSION_SLEEVE   = 0x02,
    VDPP_MOUNT_THIGH_BAND           = 0x03,
    VDPP_MOUNT_COMPRESSION_SHORTS   = 0x04,
} vdpp_mount_location_t;

/* status_flags bitmask (Byte 6) */
#define VDPP_STATUS_FLAG_LOW_BATTERY       (1u << 0)
/* Threshold defining VDPP_STATUS_FLAG_LOW_BATTERY per the header field's
 * own spec text ("Low Battery Warning (< 15%)") — a wire-protocol-level
 * constant, distinct from and not to be confused with
 * vikzar_config.h's VIKZAR_LOW_BATTERY_MILLIVOLTS (3300 mV), which is
 * the firmware's separate hard-shutdown threshold
 * (12_ESP32_FIRMWARE_ARCHITECTURE.md section 6.4), not this flag's
 * threshold. The two are independent by design: this flag can and
 * should assert well before the firmware actually shuts down. */
#define VDPP_LOW_BATTERY_SOC_THRESHOLD_PERCENT 15.0
#define VDPP_STATUS_FLAG_CHARGING          (1u << 1)
#define VDPP_STATUS_FLAG_SENSOR_FAULT      (1u << 2)
#define VDPP_STATUS_FLAG_TIME_SYNCHRONIZED (1u << 3)
#define VDPP_STATUS_FLAG_RECORDING_ACTIVE  (1u << 4)

typedef enum {
    VDPP_COMMAND_TIME_SYNC_REQUEST  = 0x01,
    VDPP_COMMAND_TIME_SYNC_RESPONSE = 0x02,
    VDPP_COMMAND_START_CAPTURE      = 0x03,
    VDPP_COMMAND_STOP_CAPTURE       = 0x04,
    VDPP_COMMAND_ENTER_DEEP_SLEEP   = 0x05,
} vdpp_command_id_t;

/* Fixed payload sizes for each (packet_type, device/command) combination. */
#define VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA ((size_t)18)

/* VDPP v1.1 — the smallest possible evolution of the Smart Pod
 * SENSOR_DATA payload to carry ADXL372 high-g data, which the locked
 * v1.0 payload had no field for. Bytes 0-17 are byte-identical to the
 * v1.0 payload above (see vdpp_pack_smart_pod_sensor_data_v1_1() in
 * vdpp_payloads.c, which literally calls the v1.0 pack function for
 * that prefix rather than merely aiming to match it) — 6 bytes
 * (ADXL372 x/y/z, int16 LE) are appended at offset 18-23. This is
 * exactly the "future 1.x revisions may append fields... increasing
 * payload_length" mechanism VDPP_v1.0.md section 7 already specifies;
 * the wire `version` byte stays 0x01 (see vdpp_header_t.version) — this
 * is not a new protocol version, it's the kind of payload growth v1.0
 * already designed for. A decoder that only knows the 18-byte v1.0
 * shape can still correctly read its 9 fields out of a 24-byte v1.1
 * packet by reading just the first 18 bytes and ignoring the rest.
 * Applies to the Smart Pod only — the EMG Band payload is completely
 * unaffected (EMG Band has no ADXL372). */
#define VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1 ((size_t)24)

#define VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA  ((size_t)6)
#define VDPP_PAYLOAD_LEN_HEARTBEAT             ((size_t)4)
#define VDPP_PAYLOAD_LEN_DEVICE_INFO           ((size_t)32)
#define VDPP_PAYLOAD_LEN_TIME_SYNC_REQUEST     ((size_t)8)
#define VDPP_PAYLOAD_LEN_TIME_SYNC_RESPONSE    ((size_t)24)
#define VDPP_PAYLOAD_LEN_START_CAPTURE         ((size_t)4)
#define VDPP_PAYLOAD_LEN_STOP_CAPTURE          ((size_t)0)
#define VDPP_PAYLOAD_LEN_ENTER_DEEP_SLEEP      ((size_t)0)

/* --------------------------------------------------------------------- */
/* Header (in-memory representation, not the wire layout)                */
/* --------------------------------------------------------------------- */

typedef struct {
    uint8_t  version;             /* Byte 2 */
    uint8_t  packet_type;         /* Byte 3, see vdpp_packet_type_t */
    uint8_t  device_identifier;   /* Byte 4, see vdpp_device_identifier_t */
    uint8_t  mount_location;      /* Byte 5, see vdpp_mount_location_t */
    uint8_t  status_flags;        /* Byte 6, VDPP_STATUS_FLAG_* bitmask */
    uint32_t sequence_number;     /* Bytes 8-11 */
    uint64_t device_timestamp_ms; /* Bytes 12-19 */
    uint16_t payload_length;      /* Bytes 20-21, filled in by encoder */
} vdpp_header_t;

/* --------------------------------------------------------------------- */
/* Status codes                                                          */
/* --------------------------------------------------------------------- */

typedef enum {
    VDPP_OK = 0,
    VDPP_ERR_BUFFER_TOO_SMALL,
    VDPP_ERR_TOO_SHORT,
    VDPP_ERR_INVALID_MAGIC,
    VDPP_ERR_UNSUPPORTED_VERSION,
    VDPP_ERR_LENGTH_MISMATCH,
    VDPP_ERR_CRC_MISMATCH,
    VDPP_ERR_PAYLOAD_TOO_LARGE,
} vdpp_status_t;

/* --------------------------------------------------------------------- */
/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflect, no xorout)   */
/* --------------------------------------------------------------------- */

uint16_t vdpp_crc16_ccitt_false(const uint8_t *data, size_t len);

/* --------------------------------------------------------------------- */
/* Header codec                                                          */
/* --------------------------------------------------------------------- */

/**
 * Encode `header` into the first VDPP_HEADER_SIZE bytes of `out_buf`.
 * `out_buf_size` must be >= VDPP_HEADER_SIZE.
 * Magic bytes are written automatically; `header->payload_length` is
 * written verbatim (the caller — normally vdpp_build_packet — is
 * responsible for setting it correctly).
 */
vdpp_status_t vdpp_encode_header(const vdpp_header_t *header,
                                  uint8_t *out_buf, size_t out_buf_size);

/**
 * Decode the first VDPP_HEADER_SIZE bytes of `buf` into `out_header`.
 * Validates magic and protocol version. Does NOT validate payload length
 * against a specific device/packet type — callers with more context (the
 * decoder in vdpp_parse_packet, or the ETL) do that.
 */
vdpp_status_t vdpp_decode_header(const uint8_t *buf, size_t buf_len,
                                  vdpp_header_t *out_header);

/* --------------------------------------------------------------------- */
/* Full packet build / parse                                             */
/* --------------------------------------------------------------------- */

/**
 * Build a complete VDPP packet: header + payload + CRC-16 trailer.
 *
 * `header->payload_length` is overwritten with `payload_len` before
 * encoding — callers only need to fill in the other header fields.
 *
 * Returns the total number of bytes written to `out_buf`
 * (VDPP_HEADER_SIZE + payload_len + VDPP_TRAILER_SIZE), or 0 on error
 * (check errno-style via vdpp_build_packet_status for the reason).
 */
size_t vdpp_build_packet(const vdpp_header_t *header,
                          const uint8_t *payload, size_t payload_len,
                          uint8_t *out_buf, size_t out_buf_size,
                          vdpp_status_t *out_status);

/**
 * Parse and validate a complete VDPP packet: checks magic, version,
 * declared payload_length against actual buffer length, and CRC-16.
 *
 * On VDPP_OK, `out_header` is populated and `*out_payload` points inside
 * `buf` (no copy) at the start of the payload, with `*out_payload_len`
 * set to its length. The pointer is only valid as long as `buf` is.
 */
vdpp_status_t vdpp_parse_packet(const uint8_t *buf, size_t buf_len,
                                 vdpp_header_t *out_header,
                                 const uint8_t **out_payload,
                                 size_t *out_payload_len);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_VDPP_H */
