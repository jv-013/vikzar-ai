/**
 * Top-level BLE module: NimBLE host bring-up + the public notify/indicate
 * API other components use to move VDPP packets over the air. Composes
 * vikzar_ble_gap (connection lifecycle) and vikzar_ble_gatt_svc (service
 * table) — see both for the same "unverified against a real ESP-IDF
 * toolchain" disclosure as the rest of this component.
 *
 * Requires NVS to already be initialized by the caller (main.c) before
 * vikzar_ble_init() runs — NimBLE's host stack uses it internally.
 */

#include "esp_err.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#include "vdpp_payloads.h"
#include "vikzar_ble.h"
#include "vikzar_ble_gap.h"
#include "vikzar_ble_gatt_svc.h"
#include "vikzar_ble_transport_routing.h"
#include "vikzar_log.h"

static void on_reset(int reason) {
    VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE, "NimBLE host reset, reason=%d", reason);
}

static void on_sync(void) { vikzar_ble_gap_on_sync(); }

static void host_task(void *param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void vikzar_ble_init(void) {
    esp_err_t ret = nimble_port_init();
    if (ret != ESP_OK) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_BLE, "nimble_port_init failed: %d", ret);
        return;
    }

    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.gatts_register_cb = vikzar_ble_gatt_svc_register_cb;

    int rc = vikzar_ble_gatt_svc_init();
    if (rc != 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_BLE, "GATT service init failed: %d", rc);
        return;
    }

    nimble_port_freertos_init(host_task);
}

void vikzar_ble_set_command_handler(vikzar_ble_command_handler_t handler, void *user_ctx) {
    vikzar_ble_gatt_svc_set_command_handler(handler, user_ctx);
}

void vikzar_ble_set_connection_handler(vikzar_ble_connection_handler_t handler,
                                        void *user_ctx) {
    vikzar_ble_gap_set_connection_handler(handler, user_ctx);
}

bool vikzar_ble_is_connected(void) { return vikzar_ble_gap_is_connected(); }

static bool notify_or_indicate(uint16_t val_handle, const uint8_t *data, size_t len,
                                bool indicate) {
    if (!vikzar_ble_gap_is_connected()) {
        return false;
    }

    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
    if (om == NULL) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE, "mbuf alloc failed for %u-byte notify/indicate",
                    (unsigned)len);
        return false;
    }

    int rc = indicate ? ble_gatts_indicate_custom(vikzar_ble_gap_conn_handle(), val_handle, om)
                       : ble_gatts_notify_custom(vikzar_ble_gap_conn_handle(), val_handle, om);
    if (rc != 0) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE, "notify/indicate failed, rc=%d", rc);
        return false;
    }
    return true;
}

bool vikzar_ble_notify_stream(const uint8_t *vdpp_packet, size_t len) {
    return notify_or_indicate(vikzar_ble_gatt_stream_val_handle(), vdpp_packet, len, false);
}

bool vikzar_ble_notify_heartbeat(const uint8_t *vdpp_packet, size_t len,
                                  uint8_t battery_percentage) {
    vikzar_ble_gatt_svc_set_heartbeat_snapshot(vdpp_packet, len);
    vikzar_ble_gatt_svc_set_battery_percentage(battery_percentage);

    bool heartbeat_ok =
        notify_or_indicate(vikzar_ble_gatt_heartbeat_val_handle(), vdpp_packet, len, false);
    /* Standard Battery Service characteristic carries just the percentage
     * byte, not the full VDPP HEARTBEAT packet (section 2.3.B). */
    notify_or_indicate(vikzar_ble_gatt_battery_val_handle(), &battery_percentage, 1, false);

    return heartbeat_ok;
}

bool vikzar_ble_indicate_command_ack(const uint8_t *vdpp_packet, size_t len) {
    return notify_or_indicate(vikzar_ble_gatt_cmd_sync_val_handle(), vdpp_packet, len, true);
}

void vikzar_ble_set_device_metadata(const uint8_t *vdpp_packet, size_t len) {
    vikzar_ble_gatt_svc_set_device_metadata(vdpp_packet, len);
}

bool vikzar_ble_send_vdpp_packet(const uint8_t *vdpp_packet, size_t len) {
    vdpp_header_t header;
    const uint8_t *payload = NULL;
    size_t payload_len = 0;

    vikzar_ble_transport_target_t target = vikzar_ble_transport_classify_packet(
        vdpp_packet, len, &header, &payload, &payload_len);

    switch (target) {
        case VIKZAR_BLE_TRANSPORT_TARGET_STREAM_NOTIFY:
            return vikzar_ble_notify_stream(vdpp_packet, len);

        case VIKZAR_BLE_TRANSPORT_TARGET_HEARTBEAT_NOTIFY: {
            vdpp_heartbeat_t hb;
            if (vdpp_unpack_heartbeat(payload, payload_len, &hb) != VDPP_OK) {
                VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE,
                            "HEARTBEAT payload failed to unpack, not sent");
                return false;
            }
            return vikzar_ble_notify_heartbeat(vdpp_packet, len, hb.battery_percentage);
        }

        case VIKZAR_BLE_TRANSPORT_TARGET_DEVICE_METADATA_SET:
            vikzar_ble_set_device_metadata(vdpp_packet, len);
            return true;

        case VIKZAR_BLE_TRANSPORT_TARGET_COMMAND_ACK_INDICATE:
            return vikzar_ble_indicate_command_ack(vdpp_packet, len);

        case VIKZAR_BLE_TRANSPORT_TARGET_INVALID:
            VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE,
                        "vikzar_ble_send_vdpp_packet: header/CRC validation failed");
            return false;

        case VIKZAR_BLE_TRANSPORT_TARGET_UNSUPPORTED:
        default:
            VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE,
                        "vikzar_ble_send_vdpp_packet: no send path for packet_type=0x%02x",
                        header.packet_type);
            return false;
    }
}
