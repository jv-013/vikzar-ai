/**
 * GAP layer — advertising and connection lifecycle per
 * 11_PRODUCTION_BLE_GATT_SPECIFICATION.md section 3.
 *
 * See vikzar_ble_gatt_svc.c for the same disclosure: not compiled against
 * a real ESP-IDF/NimBLE toolchain in this environment, written to match
 * the standard "bleprph" NimBLE peripheral example pattern.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"

#include "vikzar_ble_gap.h"
#include "vikzar_ble_uuids.h"
#include "vikzar_config.h"
#include "vikzar_log.h"

static uint8_t s_own_addr_type;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static char s_device_name[32];

static vikzar_ble_connection_handler_t s_conn_handler;
static void *s_conn_handler_ctx;

static int vikzar_ble_gap_event(struct ble_gap_event *event, void *arg);

static void build_device_name(void) {
    ble_addr_t addr;
    int rc = ble_hs_id_copy_addr(s_own_addr_type, addr.val, NULL);
    const char *prefix = vikzar_config_ble_device_name_prefix();

    if (rc != 0) {
        /* Address not resolvable yet (should not happen post-sync); fall
         * back to a name that is still legal, just not laterality/MAC
         * disambiguated. */
        snprintf(s_device_name, sizeof(s_device_name), "%s-0000", prefix);
    } else {
        /* NimBLE stores the address little-endian (val[0] = least
         * significant octet). The "last 4 hex chars of the MAC" that
         * section 3.1 asks for are conventionally the two
         * most-significant octets, i.e. val[5] then val[4]. */
        snprintf(s_device_name, sizeof(s_device_name), "%s-%02X%02X", prefix, addr.val[5],
                 addr.val[4]);
    }

    ble_svc_gap_device_name_set(s_device_name);
}

void vikzar_ble_gap_on_sync(void) {
    int rc = ble_hs_util_ensure_addr(0);
    assert(rc == 0);

    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    assert(rc == 0);

    build_device_name();

    /* MTU negotiation target 247 bytes, section 3.2. */
    ble_att_set_preferred_mtu(VIKZAR_BLE_TARGET_MTU);

    vikzar_ble_gap_start_advertising();
}

void vikzar_ble_gap_start_advertising(void) {
    struct ble_hs_adv_fields fields;
    struct ble_gap_adv_params adv_params;
    int rc;

    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.tx_pwr_lvl_is_present = 1;
    fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
    fields.name = (const uint8_t *)s_device_name;
    fields.name_len = strlen(s_device_name);
    fields.name_is_complete = 1;
    fields.uuids128 = (ble_uuid128_t *)&VIKZAR_UUID_VSDS_SVC;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_BLE, "ble_gap_adv_set_fields failed, rc=%d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &adv_params,
                            vikzar_ble_gap_event, NULL);
    if (rc != 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_BLE, "ble_gap_adv_start failed, rc=%d", rc);
        return;
    }

    VIKZAR_LOGI(VIKZAR_LOG_TAG_BLE, "advertising as \"%s\"", s_device_name);
}

bool vikzar_ble_gap_is_connected(void) { return s_conn_handle != BLE_HS_CONN_HANDLE_NONE; }

uint16_t vikzar_ble_gap_conn_handle(void) { return s_conn_handle; }

void vikzar_ble_gap_set_connection_handler(vikzar_ble_connection_handler_t handler,
                                            void *user_ctx) {
    s_conn_handler = handler;
    s_conn_handler_ctx = user_ctx;
}

static int vikzar_ble_gap_event(struct ble_gap_event *event, void *arg) {
    (void)arg;

    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_conn_handle = event->connect.conn_handle;
                VIKZAR_LOGI(VIKZAR_LOG_TAG_BLE, "connected, conn_handle=%d", s_conn_handle);

                /* Locked connection parameters, section 3.2: 7.5-15ms
                 * interval, 0 slave latency, 2000ms supervision timeout. */
                struct ble_gap_upd_params conn_params = {
                    .itvl_min = VIKZAR_BLE_CONN_INTERVAL_MIN_UNITS,
                    .itvl_max = VIKZAR_BLE_CONN_INTERVAL_MAX_UNITS,
                    .latency = VIKZAR_BLE_CONN_LATENCY,
                    .supervision_timeout = VIKZAR_BLE_SUPERVISION_TIMEOUT_UNITS,
                    .min_ce_len = 0,
                    .max_ce_len = 0,
                };
                ble_gap_update_params(s_conn_handle, &conn_params);

                /* Peripheral-initiated MTU exchange, section 3.2. */
                ble_gattc_exchange_mtu(s_conn_handle, NULL, NULL);

                if (s_conn_handler != NULL) {
                    s_conn_handler(true, s_conn_handler_ctx);
                }
            } else {
                VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE, "connect attempt failed, status=%d",
                            event->connect.status);
                vikzar_ble_gap_start_advertising();
            }
            return 0;

        case BLE_GAP_EVENT_DISCONNECT:
            VIKZAR_LOGI(VIKZAR_LOG_TAG_BLE, "disconnected, reason=%d",
                        event->disconnect.reason);
            s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            if (s_conn_handler != NULL) {
                s_conn_handler(false, s_conn_handler_ctx);
            }
            /* Resume advertising "within 50ms", section 3.2. */
            vikzar_ble_gap_start_advertising();
            return 0;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            vikzar_ble_gap_start_advertising();
            return 0;

        case BLE_GAP_EVENT_MTU:
            VIKZAR_LOGI(VIKZAR_LOG_TAG_BLE, "MTU negotiated: %d", event->mtu.value);
            return 0;

        case BLE_GAP_EVENT_SUBSCRIBE:
            VIKZAR_LOGD(VIKZAR_LOG_TAG_BLE,
                        "subscribe event, attr_handle=%d notify=%d indicate=%d",
                        event->subscribe.attr_handle, event->subscribe.cur_notify,
                        event->subscribe.cur_indicate);
            return 0;

        default:
            return 0;
    }
}
