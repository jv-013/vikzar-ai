/**
 * VDPP/BLE GATT UUIDs per 11_PRODUCTION_BLE_GATT_SPECIFICATION.md.
 *
 * All Vikzar custom UUIDs share the 128-bit base
 * `7B9E0000-6F34-4B2B-A1A8-8F0E4D2C0000` and only differ in the last two
 * bytes of the first 32-bit group (0x0001, 0x0002, 0x0003, 0x0010, 0x0011,
 * 0x0012). Every one of those values fits in a single byte, so
 * VIKZAR_UUID128() below only takes that one varying byte and reuses the
 * rest of the (reversed, little-endian-on-the-wire) 16-byte layout that
 * BLE_UUID128_INIT expects.
 *
 * Byte-reversal check (VSDS = 7B9E0001-6F34-4B2B-A1A8-8F0E4D2C0000):
 *   string, big-endian order:  7B 9E 00 01 6F 34 4B 2B A1 A8 8F 0E 4D 2C 00 00
 *   BLE_UUID128_INIT argument order (reversed):
 *                               00 00 2C 4D 0E 8F A8 A1 2B 4B 34 6F 01 00 9E 7B
 */

#ifndef VIKZAR_BLE_UUIDS_H
#define VIKZAR_BLE_UUIDS_H

#include "host/ble_uuid.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VIKZAR_UUID128(last_group_low_byte)                                    \
    BLE_UUID128_INIT(0x00, 0x00, 0x2C, 0x4D, 0x0E, 0x8F, 0xA8, 0xA1, 0x2B, 0x4B, \
                      0x34, 0x6F, (last_group_low_byte), 0x00, 0x9E, 0x7B)

/* Vikzar Sensor Data Service (VSDS) — 7B9E0001-... */
static const ble_uuid128_t VIKZAR_UUID_VSDS_SVC = VIKZAR_UUID128(0x01);
/* Stream Characteristic (NOTIFY) — 7B9E0002-... */
static const ble_uuid128_t VIKZAR_UUID_VSDS_STREAM_CHR = VIKZAR_UUID128(0x02);
/* Command & Sync Characteristic (WRITE, INDICATE) — 7B9E0003-... */
static const ble_uuid128_t VIKZAR_UUID_VSDS_CMD_SYNC_CHR = VIKZAR_UUID128(0x03);

/* Vikzar Telemetry Service (VDTS) — 7B9E0010-... */
static const ble_uuid128_t VIKZAR_UUID_VDTS_SVC = VIKZAR_UUID128(0x10);
/* Heartbeat Characteristic (READ, NOTIFY) — 7B9E0011-... */
static const ble_uuid128_t VIKZAR_UUID_VDTS_HEARTBEAT_CHR = VIKZAR_UUID128(0x11);
/* Device Metadata Characteristic (READ) — 7B9E0012-... */
static const ble_uuid128_t VIKZAR_UUID_VDTS_DEVICE_METADATA_CHR = VIKZAR_UUID128(0x12);

/* Standard 16-bit service/characteristic UUIDs, section 2.3. */
#define VIKZAR_UUID16_SVC_DIS               0x180A
#define VIKZAR_UUID16_CHR_DIS_MANUFACTURER  0x2A29
#define VIKZAR_UUID16_CHR_DIS_MODEL_NUMBER  0x2A24
#define VIKZAR_UUID16_CHR_DIS_FW_REVISION   0x2A26

#define VIKZAR_UUID16_SVC_BAS                0x180F
#define VIKZAR_UUID16_CHR_BAS_BATTERY_LEVEL  0x2A19

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BLE_UUIDS_H */
