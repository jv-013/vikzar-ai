/**
 * GATT service table implementing DIS (0x180A), BAS (0x180F), VSDS
 * (7B9E0001) and VDTS (7B9E0010) per
 * 11_PRODUCTION_BLE_GATT_SPECIFICATION.md sections 2.1-2.3.
 *
 * NOT compiled/verified against the real ESP-IDF NimBLE headers in this
 * environment (no ESP-IDF toolchain installed here — see the top-level
 * firmware README). Written to match the standard ESP-IDF "bleprph"
 * NimBLE peripheral example's GATT registration pattern as closely as
 * possible; treat as a first idf.py build target to shake out any API
 * drift once ESP-IDF is available.
 */

#include <string.h>

#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "vdpp.h"
#include "vikzar_ble_gatt_svc.h"
#include "vikzar_ble_uuids.h"
#include "vikzar_config.h"
#include "vikzar_log.h"

static uint16_t s_stream_val_handle;
static uint16_t s_cmd_sync_val_handle;
static uint16_t s_heartbeat_val_handle;
static uint16_t s_device_metadata_val_handle;
static uint16_t s_battery_val_handle;
static uint16_t s_dis_mfr_val_handle;
static uint16_t s_dis_model_val_handle;
static uint16_t s_dis_fw_val_handle;

static uint8_t s_device_metadata[VDPP_MAX_PACKET_SIZE];
static size_t s_device_metadata_len;

static uint8_t s_heartbeat_snapshot[VDPP_MAX_PACKET_SIZE];
static size_t s_heartbeat_snapshot_len;

static uint8_t s_battery_percentage;

static vikzar_ble_command_handler_t s_command_handler;
static void *s_command_handler_ctx;

/* Device Information Service string values.
 * VIKZAR_DIS_MANUFACTURER is fixed by section 2.3.A; model number and
 * firmware revision are resolved at init time (model from
 * vikzar_config_dis_model_number(), fw revision left as a build-time
 * placeholder until a real version-stamping step exists). */
#define VIKZAR_DIS_MANUFACTURER "Vikzar Inc."
static char s_dis_model_number[32] = "Universal Pod v1";
static char s_dis_fw_revision[16] = "1.0.0+0";

/* --------------------------------------------------------------------- */
/* Access callbacks                                                       */
/* --------------------------------------------------------------------- */

static int read_only_buf_access(struct ble_gatt_access_ctxt *ctxt, const uint8_t *data,
                                 size_t len) {
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
    int rc = os_mbuf_append(ctxt->om, data, len);
    return (rc == 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int dis_mfr_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    return read_only_buf_access(ctxt, (const uint8_t *)VIKZAR_DIS_MANUFACTURER,
                                 strlen(VIKZAR_DIS_MANUFACTURER));
}

static int dis_model_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    return read_only_buf_access(ctxt, (const uint8_t *)s_dis_model_number,
                                 strlen(s_dis_model_number));
}

static int dis_fw_rev_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                 struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    return read_only_buf_access(ctxt, (const uint8_t *)s_dis_fw_revision,
                                 strlen(s_dis_fw_revision));
}

static int battery_level_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                    struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    return read_only_buf_access(ctxt, &s_battery_percentage, 1);
}

static int heartbeat_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    return read_only_buf_access(ctxt, s_heartbeat_snapshot, s_heartbeat_snapshot_len);
}

static int device_metadata_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                      struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    return read_only_buf_access(ctxt, s_device_metadata, s_device_metadata_len);
}

static int stream_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                             struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)ctxt;
    (void)arg;
    /* NOTIFY-only per spec (section 2.1.A) — a peer read/write is not
     * part of the protocol and NimBLE should not normally route one here
     * since BLE_GATT_CHR_F_READ/WRITE are not set, but reject explicitly
     * rather than leaving the callback's behavior on an unreachable path
     * undefined. */
    return BLE_ATT_ERR_READ_NOT_PERMITTED;
}

static int cmd_sync_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }

    uint8_t buf[VDPP_MAX_PACKET_SIZE];
    uint16_t out_len = 0;
    int rc = ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf), &out_len);
    if (rc != 0) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE,
                     "COMMAND_REQ write rejected (too large or malformed), rc=%d", rc);
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    if (s_command_handler != NULL) {
        s_command_handler(buf, out_len, s_command_handler_ctx);
    } else {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_BLE, "COMMAND_REQ received with no handler registered");
    }

    return 0;
}

/* --------------------------------------------------------------------- */
/* Service table                                                          */
/* --------------------------------------------------------------------- */

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        /* Device Information Service (0x180A) — section 2.3.A */
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(VIKZAR_UUID16_SVC_DIS),
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = BLE_UUID16_DECLARE(VIKZAR_UUID16_CHR_DIS_MANUFACTURER),
                    .access_cb = dis_mfr_access_cb,
                    .val_handle = &s_dis_mfr_val_handle,
                    .flags = BLE_GATT_CHR_F_READ,
                },
                {
                    .uuid = BLE_UUID16_DECLARE(VIKZAR_UUID16_CHR_DIS_MODEL_NUMBER),
                    .access_cb = dis_model_access_cb,
                    .val_handle = &s_dis_model_val_handle,
                    .flags = BLE_GATT_CHR_F_READ,
                },
                {
                    .uuid = BLE_UUID16_DECLARE(VIKZAR_UUID16_CHR_DIS_FW_REVISION),
                    .access_cb = dis_fw_rev_access_cb,
                    .val_handle = &s_dis_fw_val_handle,
                    .flags = BLE_GATT_CHR_F_READ,
                },
                {0},
            },
    },
    {
        /* Battery Service (0x180F) — section 2.3.B */
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(VIKZAR_UUID16_SVC_BAS),
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = BLE_UUID16_DECLARE(VIKZAR_UUID16_CHR_BAS_BATTERY_LEVEL),
                    .access_cb = battery_level_access_cb,
                    .val_handle = &s_battery_val_handle,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                },
                {0},
            },
    },
    {
        /* Vikzar Sensor Data Service (VSDS) — section 2.1 */
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &VIKZAR_UUID_VSDS_SVC.u,
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = &VIKZAR_UUID_VSDS_STREAM_CHR.u,
                    .access_cb = stream_access_cb,
                    .val_handle = &s_stream_val_handle,
                    .flags = BLE_GATT_CHR_F_NOTIFY,
                },
                {
                    .uuid = &VIKZAR_UUID_VSDS_CMD_SYNC_CHR.u,
                    .access_cb = cmd_sync_access_cb,
                    .val_handle = &s_cmd_sync_val_handle,
                    .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_INDICATE,
                },
                {0},
            },
    },
    {
        /* Vikzar Telemetry Service (VDTS) — section 2.2 */
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &VIKZAR_UUID_VDTS_SVC.u,
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = &VIKZAR_UUID_VDTS_HEARTBEAT_CHR.u,
                    .access_cb = heartbeat_access_cb,
                    .val_handle = &s_heartbeat_val_handle,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                },
                {
                    .uuid = &VIKZAR_UUID_VDTS_DEVICE_METADATA_CHR.u,
                    .access_cb = device_metadata_access_cb,
                    .val_handle = &s_device_metadata_val_handle,
                    .flags = BLE_GATT_CHR_F_READ,
                },
                {0},
            },
    },
    {0}, /* terminator */
};

/* --------------------------------------------------------------------- */
/* Public (component-internal) API                                        */
/* --------------------------------------------------------------------- */

int vikzar_ble_gatt_svc_init(void) {
    ble_svc_gap_init();
    ble_svc_gatt_init();

    strncpy(s_dis_model_number, vikzar_config_dis_model_number(),
            sizeof(s_dis_model_number) - 1);
    s_dis_model_number[sizeof(s_dis_model_number) - 1] = '\0';

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_BLE, "ble_gatts_count_cfg failed, rc=%d", rc);
        return rc;
    }

    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_BLE, "ble_gatts_add_svcs failed, rc=%d", rc);
        return rc;
    }

    return 0;
}

void vikzar_ble_gatt_svc_register_cb(struct ble_gatt_register_ctxt *ctxt, void *arg) {
    (void)arg;
    switch (ctxt->op) {
        case BLE_GATT_REGISTER_OP_SVC:
            VIKZAR_LOGD(VIKZAR_LOG_TAG_BLE, "registered service, def_handle=%d",
                        ctxt->svc.handle);
            break;
        case BLE_GATT_REGISTER_OP_CHR:
            VIKZAR_LOGD(VIKZAR_LOG_TAG_BLE,
                        "registered characteristic, def_handle=%d val_handle=%d",
                        ctxt->chr.def_handle, ctxt->chr.val_handle);
            break;
        case BLE_GATT_REGISTER_OP_DSC:
            VIKZAR_LOGD(VIKZAR_LOG_TAG_BLE, "registered descriptor, handle=%d",
                        ctxt->dsc.handle);
            break;
        default:
            break;
    }
}

uint16_t vikzar_ble_gatt_stream_val_handle(void) { return s_stream_val_handle; }
uint16_t vikzar_ble_gatt_cmd_sync_val_handle(void) { return s_cmd_sync_val_handle; }
uint16_t vikzar_ble_gatt_heartbeat_val_handle(void) { return s_heartbeat_val_handle; }
uint16_t vikzar_ble_gatt_battery_val_handle(void) { return s_battery_val_handle; }

void vikzar_ble_gatt_svc_set_command_handler(vikzar_ble_command_handler_t handler,
                                              void *user_ctx) {
    s_command_handler = handler;
    s_command_handler_ctx = user_ctx;
}

void vikzar_ble_gatt_svc_set_device_metadata(const uint8_t *data, size_t len) {
    if (len > sizeof(s_device_metadata)) {
        len = sizeof(s_device_metadata);
    }
    memcpy(s_device_metadata, data, len);
    s_device_metadata_len = len;
}

void vikzar_ble_gatt_svc_set_heartbeat_snapshot(const uint8_t *data, size_t len) {
    if (len > sizeof(s_heartbeat_snapshot)) {
        len = sizeof(s_heartbeat_snapshot);
    }
    memcpy(s_heartbeat_snapshot, data, len);
    s_heartbeat_snapshot_len = len;
}

void vikzar_ble_gatt_svc_set_battery_percentage(uint8_t percentage) {
    s_battery_percentage = percentage;
}
