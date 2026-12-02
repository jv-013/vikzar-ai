/**
 * Internal GATT service table + accessors. Shared between
 * vikzar_ble_gatt_svc.c (definition) and vikzar_ble.c / vikzar_ble_gap.c
 * (registration, notify/indicate). Not a public component header.
 */

#ifndef VIKZAR_BLE_GATT_SVC_INTERNAL_H
#define VIKZAR_BLE_GATT_SVC_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "host/ble_gatt.h"

#include "vikzar_ble.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Builds the ble_gatt_svc_def table and registers it with the NimBLE
 * host (ble_gatts_count_cfg + ble_gatts_add_svcs). Call after
 * ble_svc_gap_init()/ble_svc_gatt_init() and before advertising starts.
 * Returns 0 on success, a NimBLE error code otherwise. */
int vikzar_ble_gatt_svc_init(void);

/** Logs the resolved attribute handles once GATT registration completes;
 * wired as the `cb` argument to ble_gatts_count_cfg/ble_gatts_add_svcs'
 * implicit registration callback path (see .c for exact wiring). */
void vikzar_ble_gatt_svc_register_cb(struct ble_gatt_register_ctxt *ctxt, void *arg);

uint16_t vikzar_ble_gatt_stream_val_handle(void);
uint16_t vikzar_ble_gatt_cmd_sync_val_handle(void);
uint16_t vikzar_ble_gatt_heartbeat_val_handle(void);
uint16_t vikzar_ble_gatt_battery_val_handle(void);

/** Registers the callback vikzar_ble_set_command_handler() was given, so
 * the WRITE access callback on the Command & Sync characteristic can
 * invoke it. */
void vikzar_ble_gatt_svc_set_command_handler(vikzar_ble_command_handler_t handler,
                                              void *user_ctx);

/** Snapshot setters — the corresponding READ access callback serves
 * whatever was last set here. */
void vikzar_ble_gatt_svc_set_device_metadata(const uint8_t *data, size_t len);
void vikzar_ble_gatt_svc_set_heartbeat_snapshot(const uint8_t *data, size_t len);
void vikzar_ble_gatt_svc_set_battery_percentage(uint8_t percentage);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BLE_GATT_SVC_INTERNAL_H */
