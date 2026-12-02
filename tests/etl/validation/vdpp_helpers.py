"""
Test-only VDPP v1.x packet encoder.

Builds byte payloads matching firmware/vikzar-pod-firmware/components/vdpp
(vdpp.h / vdpp_payloads.h), used only to construct RawPacket fixtures for
VDPPv1Decoder tests. Not shipped production code — mirrors the role
vdpp_v01_helpers.py plays for VDPPv01Decoder tests.

The CRC implementation here is written independently from
app.etl.validation.vdpp's decoder rather than imported, so that
golden-path tests provide real cross-validation of the production CRC
logic instead of the decoder silently validating against its own bugs.
"""

from __future__ import annotations

import struct
from typing import Sequence

MAGIC = b"VD"
PROTOCOL_VERSION = 0x01
PACKET_TYPE_SENSOR_DATA = 0x01
PACKET_TYPE_HEARTBEAT = 0x02
DEVICE_IDENTIFIER_SMART_POD_LEFT = 0x01
DEVICE_IDENTIFIER_SMART_POD_RIGHT = 0x02
DEVICE_IDENTIFIER_EMG_BAND_LEFT = 0x03
DEVICE_IDENTIFIER_EMG_BAND_RIGHT = 0x04

_HEADER_STRUCT = struct.Struct("<2sBBBBBBIQH")


def crc16_ccitt_false(data: bytes) -> int:
    """Independent CRC-16/CCITT-FALSE implementation for test fixtures."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_vdpp_packet(
    *,
    device_identifier: int,
    payload_values: Sequence[int],
    payload_struct_format: str,
    sequence_number: int = 0,
    device_timestamp_ms: int = 0,
    protocol_version: int = PROTOCOL_VERSION,
    packet_type: int = PACKET_TYPE_SENSOR_DATA,
    mount_location: int = 0,
    status_flags: int = 0,
    reserved: int = 0,
    corrupt_crc: bool = False,
) -> bytes:
    """Encode a VDPP v1.x packet from explicit field values."""
    payload = struct.pack(payload_struct_format, *payload_values)
    header = _HEADER_STRUCT.pack(
        MAGIC,
        protocol_version,
        packet_type,
        device_identifier,
        mount_location,
        status_flags,
        reserved,
        sequence_number,
        device_timestamp_ms,
        len(payload),
    )
    body = header + payload
    crc = crc16_ccitt_false(body)
    if corrupt_crc:
        crc ^= 0xFFFF
    return body + struct.pack("<H", crc)


def encode_smart_pod_packet_v1_0(
    values: Sequence[int] = (100, -50, 300, 10, -20, 30, 500, 600, 700),
    *,
    device_identifier: int = DEVICE_IDENTIFIER_SMART_POD_LEFT,
    **kwargs,
) -> bytes:
    """Encode a v1.0-shape (18-byte, no ADXL372) Smart Pod SENSOR_DATA packet."""
    return encode_vdpp_packet(
        device_identifier=device_identifier,
        payload_values=values,
        payload_struct_format="<hhhhhhHHH",
        **kwargs,
    )


def encode_smart_pod_packet_v1_1(
    values: Sequence[int] = (100, -50, 300, 10, -20, 30, 500, 600, 700, 11, -22, 33),
    *,
    device_identifier: int = DEVICE_IDENTIFIER_SMART_POD_LEFT,
    **kwargs,
) -> bytes:
    """Encode a v1.1-shape (24-byte, +ADXL372) Smart Pod SENSOR_DATA packet."""
    return encode_vdpp_packet(
        device_identifier=device_identifier,
        payload_values=values,
        payload_struct_format="<hhhhhhHHHhhh",
        **kwargs,
    )


def encode_emg_band_packet(
    values: Sequence[int] = (111, 222, 333),
    *,
    device_identifier: int = DEVICE_IDENTIFIER_EMG_BAND_LEFT,
    **kwargs,
) -> bytes:
    """Encode an EMG Band SENSOR_DATA packet (quadriceps, hamstring, raw_emg_ref)."""
    return encode_vdpp_packet(
        device_identifier=device_identifier,
        payload_values=values,
        payload_struct_format="<HHH",
        **kwargs,
    )


def encode_heartbeat_packet(
    values: Sequence[int] = (85, 4050, 27),
    *,
    device_identifier: int = DEVICE_IDENTIFIER_SMART_POD_LEFT,
    **kwargs,
) -> bytes:
    """Encode a HEARTBEAT packet (battery_percentage, battery_millivolts, board_temperature_c)."""
    return encode_vdpp_packet(
        device_identifier=device_identifier,
        payload_values=values,
        payload_struct_format="<BHb",
        packet_type=PACKET_TYPE_HEARTBEAT,
        **kwargs,
    )
