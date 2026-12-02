/**
 * Internal GAP layer: advertising, connection lifecycle, connection
 * parameter negotiation. Not a public component header.
 */

#ifndef VIKZAR_BLE_GAP_INTERNAL_H
#define VIKZAR_BLE_GAP_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "vikzar_ble.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Called from the NimBLE host's ble_hs_cfg.sync_cb once the host/
 * controller are synchronized: resolves this device's BLE address,
 * builds and sets the advertised device name, and starts advertising. */
void vikzar_ble_gap_on_sync(void);

/** (Re)starts undirected connectable advertising with the VSDS UUID and
 * device name (11_PRODUCTION_BLE_GATT_SPECIFICATION.md section 3.1). Also
 * the resume path after a disconnect or a failed connection attempt. */
void vikzar_ble_gap_start_advertising(void);

bool vikzar_ble_gap_is_connected(void);
uint16_t vikzar_ble_gap_conn_handle(void);

void vikzar_ble_gap_set_connection_handler(vikzar_ble_connection_handler_t handler,
                                            void *user_ctx);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BLE_GAP_INTERNAL_H */
