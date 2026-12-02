/**
 * VDPP packet -> GATT characteristic routing decision.
 *
 * This is the "integrate vdpp_encoder with BLE transport" logic asked
 * for in this phase, deliberately extracted into its own pure ISO C99
 * file (no ESP-IDF/NimBLE dependency) so it's genuinely host-testable —
 * unlike the rest of components/vikzar_ble, which is deeply coupled to
 * NimBLE's callback-based API and can't be meaningfully mocked without
 * fabricating NimBLE's own internal behavior (which this phase was
 * explicitly told not to do). What CAN be tested honestly, without
 * inventing any hardware/stack behavior, is the DECISION this module
 * makes: given a complete VDPP packet byte buffer (as vdpp_encoder
 * produces), which characteristic does it belong on, and by which
 * mechanism (NOTIFY / INDICATE / cached-value-for-READ)? That's pure
 * data classification, not hardware behavior — see
 * tools/host_tests/test_vikzar_ble_transport_routing.c.
 *
 * The actual NimBLE calls this decision feeds into remain in
 * vikzar_ble.c's vikzar_ble_send_vdpp_packet() — thin, ESP-IDF-only
 * glue, same disclosure as every other NimBLE-facing file in this repo.
 */

#ifndef VIKZAR_BLE_TRANSPORT_ROUTING_H
#define VIKZAR_BLE_TRANSPORT_ROUTING_H

#include <stddef.h>
#include <stdint.h>

#include "vdpp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /* Header decode or CRC validation failed — not a usable packet at
     * all. Distinct from UNSUPPORTED (a structurally valid packet of a
     * type this transport doesn't send). */
    VIKZAR_BLE_TRANSPORT_TARGET_INVALID = 0,

    /* SENSOR_DATA -> Vikzar Sensor Data Service (VSDS) Stream
     * Characteristic (7B9E0002), NOTIFY. */
    VIKZAR_BLE_TRANSPORT_TARGET_STREAM_NOTIFY,

    /* HEARTBEAT -> Vikzar Telemetry Service (VDTS) Heartbeat
     * Characteristic (7B9E0011), NOTIFY — and, per
     * 11_PRODUCTION_BLE_GATT_SPECIFICATION.md section 2.3.B, also
     * updates the standard Battery Service's Battery Level
     * characteristic with just the percentage byte extracted from the
     * HEARTBEAT payload. */
    VIKZAR_BLE_TRANSPORT_TARGET_HEARTBEAT_NOTIFY,

    /* DEVICE_INFO -> VDTS Device Metadata Characteristic (7B9E0012),
     * READ-only per spec — this is a cached-value SET, not a push;
     * there is no NOTIFY/INDICATE involved for this target at all. */
    VIKZAR_BLE_TRANSPORT_TARGET_DEVICE_METADATA_SET,

    /* COMMAND_ACK -> VSDS Command & Sync Characteristic (7B9E0003),
     * INDICATE. (COMMAND_REQ is the opposite direction — laptop to
     * device — and is never something this transport sends; see
     * UNSUPPORTED below.) */
    VIKZAR_BLE_TRANSPORT_TARGET_COMMAND_ACK_INDICATE,

    /* A structurally valid VDPP packet whose packet_type this transport
     * has no send path for (COMMAND_REQ — inbound only — or any
     * currently-undefined type value). Not an error in the packet
     * itself, just not something vikzar_ble_send_vdpp_packet() knows
     * how to route. */
    VIKZAR_BLE_TRANSPORT_TARGET_UNSUPPORTED,
} vikzar_ble_transport_target_t;

/**
 * Validates `vdpp_packet` (header + CRC, via vdpp_parse_packet — full
 * validation, not just a header peek) and classifies it by
 * `packet_type`. On any non-INVALID/non-UNSUPPORTED result, `*out_header`
 * is populated and `*out_payload`/`*out_payload_len` point inside
 * `vdpp_packet` at the payload (no copy, same lifetime rules as
 * vdpp_parse_packet) — callers needing payload fields (e.g. HEARTBEAT's
 * battery_percentage for the BAS characteristic) don't need to re-parse.
 */
vikzar_ble_transport_target_t vikzar_ble_transport_classify_packet(
    const uint8_t *vdpp_packet, size_t len, vdpp_header_t *out_header,
    const uint8_t **out_payload, size_t *out_payload_len);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BLE_TRANSPORT_ROUTING_H */
