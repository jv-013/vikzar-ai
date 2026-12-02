/**
 * Vikzar BLE peripheral — NimBLE GATT server implementing
 * 11_PRODUCTION_BLE_GATT_SPECIFICATION.md.
 *
 * Owns the NimBLE host task, GAP advertising/connection lifecycle, and the
 * GATT service table (VSDS, VDTS, DIS, BAS). Sensor sampling and packet
 * encoding live in vikzar_tasks and are wired to this module only through
 * the notify/indicate functions and the command-received callback below —
 * this module has no knowledge of IMU/FSR/EMG drivers.
 */

#ifndef VIKZAR_BLE_H
#define VIKZAR_BLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Called when a COMMAND_REQ packet (VDPP_PACKET_TYPE_COMMAND_REQ) arrives
 * on the Command & Sync characteristic. `payload`/`payload_len` are the
 * already-envelope-validated VDPP payload bytes (command_id + params);
 * the handler owns interpreting them and, if appropriate, calling
 * vikzar_ble_indicate_command_ack(). Runs on the NimBLE host task's
 * context — handlers must not block. */
typedef void (*vikzar_ble_command_handler_t)(const uint8_t *payload,
                                              size_t payload_len,
                                              void *user_ctx);

/** Called on BLE connect/disconnect so other modules (state machine,
 * command processor) can react without depending on NimBLE headers. */
typedef void (*vikzar_ble_connection_handler_t)(bool connected, void *user_ctx);

/**
 * Starts the NimBLE host task, registers the GATT service table, and
 * begins advertising. Must be called once, after vikzar_config and NVS
 * (NimBLE's host stack requires NVS to be initialized) are ready.
 */
void vikzar_ble_init(void);

void vikzar_ble_set_command_handler(vikzar_ble_command_handler_t handler, void *user_ctx);
void vikzar_ble_set_connection_handler(vikzar_ble_connection_handler_t handler, void *user_ctx);

/** True if a central is currently connected. */
bool vikzar_ble_is_connected(void);

/**
 * Sends a complete, already-built VDPP packet (header+payload+CRC, see
 * components/vdpp) as a NOTIFY on the Stream Characteristic. Returns
 * false if not connected or the underlying NimBLE call fails.
 */
bool vikzar_ble_notify_stream(const uint8_t *vdpp_packet, size_t len);

/**
 * Sends a complete VDPP HEARTBEAT packet as a NOTIFY on the Heartbeat
 * Characteristic, and updates the value returned by subsequent READs of
 * that characteristic and of the standard Battery Level characteristic.
 */
bool vikzar_ble_notify_heartbeat(const uint8_t *vdpp_packet, size_t len,
                                  uint8_t battery_percentage);

/**
 * Sends a complete VDPP COMMAND_ACK packet as an INDICATE on the Command
 * & Sync Characteristic (blocks until the peer confirms receipt or the
 * indication times out, per NimBLE semantics — call from a task, not an
 * ISR).
 */
bool vikzar_ble_indicate_command_ack(const uint8_t *vdpp_packet, size_t len);

/**
 * Updates the payload returned by READs of the Device Metadata
 * characteristic (a VDPP DEVICE_INFO packet). Call once at boot after
 * vikzar_config is available.
 */
void vikzar_ble_set_device_metadata(const uint8_t *vdpp_packet, size_t len);

/**
 * Integration point with components/vdpp_encoder: takes ANY complete
 * VDPP packet byte buffer (as produced by vdpp_encoder_build_smart_pod_
 * sensor_data() / _build_heartbeat() / _build_device_info()) and routes
 * it to the correct characteristic/mechanism automatically, based on the
 * packet's own packet_type — the caller doesn't need to know which of
 * vikzar_ble_notify_stream() / _notify_heartbeat() / _set_device_metadata()
 * applies. Packet contents are never modified — this only decides where
 * the already-finished buffer goes (see
 * vikzar_ble_transport_routing.h for the classification logic this
 * calls into, which is pure and separately host-tested).
 *
 * Returns false if the packet fails CRC validation, if its type has no
 * send path (e.g. COMMAND_REQ — inbound only), or if the underlying
 * NimBLE call fails / no central is connected. Returns true for
 * DEVICE_INFO packets as soon as the cached READ value is updated
 * (there is no NOTIFY/INDICATE for that characteristic to fail).
 */
bool vikzar_ble_send_vdpp_packet(const uint8_t *vdpp_packet, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BLE_H */
