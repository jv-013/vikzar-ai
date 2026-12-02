/**
 * VDPP packet -> GATT characteristic routing decision — see
 * vikzar_ble_transport_routing.h. Pure ISO C99, depends only on
 * components/vdpp.
 */

#include "vikzar_ble_transport_routing.h"

vikzar_ble_transport_target_t vikzar_ble_transport_classify_packet(
    const uint8_t *vdpp_packet, size_t len, vdpp_header_t *out_header,
    const uint8_t **out_payload, size_t *out_payload_len) {
    if (vdpp_packet == NULL || out_header == NULL || out_payload == NULL ||
        out_payload_len == NULL) {
        return VIKZAR_BLE_TRANSPORT_TARGET_INVALID;
    }

    vdpp_status_t status =
        vdpp_parse_packet(vdpp_packet, len, out_header, out_payload, out_payload_len);
    if (status != VDPP_OK) {
        return VIKZAR_BLE_TRANSPORT_TARGET_INVALID;
    }

    switch ((vdpp_packet_type_t)out_header->packet_type) {
        case VDPP_PACKET_TYPE_SENSOR_DATA:
            return VIKZAR_BLE_TRANSPORT_TARGET_STREAM_NOTIFY;
        case VDPP_PACKET_TYPE_HEARTBEAT:
            return VIKZAR_BLE_TRANSPORT_TARGET_HEARTBEAT_NOTIFY;
        case VDPP_PACKET_TYPE_DEVICE_INFO:
            return VIKZAR_BLE_TRANSPORT_TARGET_DEVICE_METADATA_SET;
        case VDPP_PACKET_TYPE_COMMAND_ACK:
            return VIKZAR_BLE_TRANSPORT_TARGET_COMMAND_ACK_INDICATE;
        case VDPP_PACKET_TYPE_COMMAND_REQ:
        default:
            /* COMMAND_REQ is laptop-to-device only; anything else is an
             * undefined type value. Either way, not something this
             * transport sends — a valid packet, just not routable. */
            return VIKZAR_BLE_TRANSPORT_TARGET_UNSUPPORTED;
    }
}
