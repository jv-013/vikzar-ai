"""Unit tests for VDPPv1Decoder (the real, production VDPP protocol).

Uses the independent test encoder in vdpp_helpers.py, never the
production decoder's own internals, to construct fixtures.
"""

from __future__ import annotations

from datetime import datetime, timezone

import pytest

from app.config import etl_config
from app.etl.receiver import RawPacket
from app.etl.validation.exceptions import PacketDecodeError
from app.etl.validation.rejection import RejectionReason
from app.etl.validation.vdpp import VDPPv1Decoder

from .vdpp_helpers import (
    DEVICE_IDENTIFIER_EMG_BAND_LEFT,
    DEVICE_IDENTIFIER_EMG_BAND_RIGHT,
    DEVICE_IDENTIFIER_SMART_POD_LEFT,
    DEVICE_IDENTIFIER_SMART_POD_RIGHT,
    encode_emg_band_packet,
    encode_heartbeat_packet,
    encode_smart_pod_packet_v1_0,
    encode_smart_pod_packet_v1_1,
    encode_vdpp_packet,
)

SMART_POD = etl_config.SMART_POD_DEVICE_ID
EMG_BAND = etl_config.EMG_BAND_DEVICE_ID


def _raw(device_id: str, payload: bytes) -> RawPacket:
    return RawPacket(device_id=device_id, payload=payload, received_at=datetime.now(timezone.utc))


def test_decodes_smart_pod_v1_0_packet_no_adxl372() -> None:
    payload = encode_smart_pod_packet_v1_0(
        values=(100, -50, 300, 10, -20, 30, 500, 600, 700),
        sequence_number=42,
        device_timestamp_ms=1000,
    )
    decoder = VDPPv1Decoder()

    validated = decoder.decode(_raw(SMART_POD, payload))

    assert validated.device_id == SMART_POD
    assert validated.protocol_version == 1
    assert validated.packet_type == 1
    assert validated.sequence_number == 42
    assert validated.device_timestamp_ms == 1000
    assert dict(validated.raw_channels) == {
        "accel_x": 100, "accel_y": -50, "accel_z": 300,
        "gyro_x": 10, "gyro_y": -20, "gyro_z": 30,
        "fsr_1": 500, "fsr_2": 600, "fsr_3": 700,
    }


def test_decodes_smart_pod_v1_1_packet_with_adxl372() -> None:
    payload = encode_smart_pod_packet_v1_1(
        values=(100, -50, 300, 10, -20, 30, 500, 600, 700, 11, -22, 33),
    )
    decoder = VDPPv1Decoder()

    validated = decoder.decode(_raw(SMART_POD, payload))

    assert dict(validated.raw_channels) == {
        "accel_x": 100, "accel_y": -50, "accel_z": 300,
        "gyro_x": 10, "gyro_y": -20, "gyro_z": 30,
        "fsr_1": 500, "fsr_2": 600, "fsr_3": 700,
        "adxl372_x": 11, "adxl372_y": -22, "adxl372_z": 33,
    }


@pytest.mark.parametrize(
    "identifier", [DEVICE_IDENTIFIER_SMART_POD_LEFT, DEVICE_IDENTIFIER_SMART_POD_RIGHT]
)
def test_both_smart_pod_lateralities_decode_to_the_same_logical_device_id(identifier: int) -> None:
    payload = encode_smart_pod_packet_v1_0(device_identifier=identifier)
    decoder = VDPPv1Decoder()

    validated = decoder.decode(_raw(SMART_POD, payload))

    assert validated.device_id == SMART_POD


def test_decodes_emg_band_packet() -> None:
    payload = encode_emg_band_packet(values=(11, 22, 33))
    decoder = VDPPv1Decoder()

    validated = decoder.decode(_raw(EMG_BAND, payload))

    assert dict(validated.raw_channels) == {
        "quadriceps": 11, "hamstring": 22, "raw_emg_ref": 33,
    }


@pytest.mark.parametrize(
    "identifier", [DEVICE_IDENTIFIER_EMG_BAND_LEFT, DEVICE_IDENTIFIER_EMG_BAND_RIGHT]
)
def test_both_emg_band_lateralities_decode_to_the_same_logical_device_id(identifier: int) -> None:
    payload = encode_emg_band_packet(device_identifier=identifier)
    decoder = VDPPv1Decoder()

    validated = decoder.decode(_raw(EMG_BAND, payload))

    assert validated.device_id == EMG_BAND


def test_decodes_heartbeat_packet() -> None:
    payload = encode_heartbeat_packet(values=(85, 4050, 27))
    decoder = VDPPv1Decoder()

    validated = decoder.decode(_raw(SMART_POD, payload))

    assert validated.packet_type == 2
    assert dict(validated.raw_channels) == {
        "battery_percentage": 85,
        "battery_millivolts": 4050,
        "board_temperature_c": 27,
    }


def test_heartbeat_negative_temperature_decodes_as_signed() -> None:
    payload = encode_heartbeat_packet(values=(20, 3600, -5))
    decoder = VDPPv1Decoder()

    validated = decoder.decode(_raw(SMART_POD, payload))

    assert validated.raw_channels["board_temperature_c"] == -5


def test_rejects_too_short_payload() -> None:
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, b"\x00" * 5))

    assert exc_info.value.reason == RejectionReason.TOO_SHORT


def test_rejects_bad_magic() -> None:
    payload = bytearray(encode_smart_pod_packet_v1_0())
    payload[0:2] = b"XX"
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, bytes(payload)))

    assert exc_info.value.reason == RejectionReason.INVALID_MAGIC


def test_rejects_unrecognized_protocol_version() -> None:
    payload = encode_smart_pod_packet_v1_0(protocol_version=0x99)
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, payload))

    assert exc_info.value.reason == RejectionReason.UNRECOGNIZED_PROTOCOL_VERSION


def test_rejects_unrecognized_packet_type() -> None:
    payload = encode_vdpp_packet(
        device_identifier=DEVICE_IDENTIFIER_SMART_POD_LEFT,
        payload_values=(1, 2, 3, 4),
        payload_struct_format="<HHHH",
        packet_type=0x03,  # DEVICE_INFO — framed by the spec, not decoded here
    )
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, payload))

    assert exc_info.value.reason == RejectionReason.UNRECOGNIZED_PACKET_TYPE


def test_rejects_length_mismatch_against_declared_payload_length() -> None:
    payload = bytearray(encode_smart_pod_packet_v1_0())
    payload += b"\x00\x00"  # trailing garbage beyond declared payload_length + CRC
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, bytes(payload)))

    assert exc_info.value.reason == RejectionReason.LENGTH_MISMATCH


def test_rejects_smart_pod_payload_of_an_unknown_length() -> None:
    # Neither 18 (v1.0) nor 24 (v1.1) bytes.
    payload = encode_vdpp_packet(
        device_identifier=DEVICE_IDENTIFIER_SMART_POD_LEFT,
        payload_values=(1, 2, 3, 4, 5),
        payload_struct_format="<hhhhh",
    )
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, payload))

    assert exc_info.value.reason == RejectionReason.LENGTH_MISMATCH


def test_rejects_corrupted_crc() -> None:
    payload = encode_smart_pod_packet_v1_0(corrupt_crc=True)
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, payload))

    assert exc_info.value.reason == RejectionReason.CHECKSUM_FAILURE


def test_rejects_unrecognized_device_identifier() -> None:
    payload = encode_smart_pod_packet_v1_0(device_identifier=0xEE)
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(SMART_POD, payload))

    assert exc_info.value.reason == RejectionReason.UNRECOGNIZED_DEVICE_IDENTIFIER


def test_rejects_device_identity_mismatch() -> None:
    # Wire says Smart Pod, but the RawPacket was tagged EMG Band by BLE Receiver.
    payload = encode_smart_pod_packet_v1_0()
    decoder = VDPPv1Decoder()

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw(EMG_BAND, payload))

    assert exc_info.value.reason == RejectionReason.DEVICE_IDENTITY_MISMATCH


def test_default_constructor_preserves_collapsed_laterality_mapping() -> None:
    """VDPPv1Decoder() with no arguments must behave identically to
    before this override was added — both lateralities of a role still
    collapse onto that role's single etl_config device id."""
    decoder = VDPPv1Decoder()

    left = decoder.decode(_raw(SMART_POD, encode_smart_pod_packet_v1_0(
        device_identifier=DEVICE_IDENTIFIER_SMART_POD_LEFT
    )))
    right = decoder.decode(_raw(SMART_POD, encode_smart_pod_packet_v1_0(
        device_identifier=DEVICE_IDENTIFIER_SMART_POD_RIGHT
    )))

    assert left.device_id == SMART_POD
    assert right.device_id == SMART_POD


def test_custom_mapping_distinguishes_laterality() -> None:
    """A caller-supplied mapping (e.g. a real multi-device production
    session) can resolve each wire device_identifier to its own
    distinct device_id — the capability the default mapping
    deliberately does not provide."""
    custom_mapping = {
        DEVICE_IDENTIFIER_SMART_POD_LEFT: "left_smart_pod",
        DEVICE_IDENTIFIER_SMART_POD_RIGHT: "right_smart_pod",
        DEVICE_IDENTIFIER_EMG_BAND_LEFT: "left_emg_band",
        DEVICE_IDENTIFIER_EMG_BAND_RIGHT: "right_emg_band",
    }
    decoder = VDPPv1Decoder(device_identifier_to_device_id=custom_mapping)

    left_pod = decoder.decode(_raw("left_smart_pod", encode_smart_pod_packet_v1_0(
        device_identifier=DEVICE_IDENTIFIER_SMART_POD_LEFT
    )))
    right_pod = decoder.decode(_raw("right_smart_pod", encode_smart_pod_packet_v1_0(
        device_identifier=DEVICE_IDENTIFIER_SMART_POD_RIGHT
    )))
    left_emg = decoder.decode(_raw("left_emg_band", encode_emg_band_packet(
        device_identifier=DEVICE_IDENTIFIER_EMG_BAND_LEFT
    )))
    right_emg = decoder.decode(_raw("right_emg_band", encode_emg_band_packet(
        device_identifier=DEVICE_IDENTIFIER_EMG_BAND_RIGHT
    )))

    assert {left_pod.device_id, right_pod.device_id, left_emg.device_id, right_emg.device_id} == {
        "left_smart_pod", "right_smart_pod", "left_emg_band", "right_emg_band",
    }


def test_custom_mapping_still_rejects_identity_mismatch() -> None:
    custom_mapping = {DEVICE_IDENTIFIER_SMART_POD_LEFT: "left_smart_pod"}
    decoder = VDPPv1Decoder(device_identifier_to_device_id=custom_mapping)
    payload = encode_smart_pod_packet_v1_0(device_identifier=DEVICE_IDENTIFIER_SMART_POD_LEFT)

    with pytest.raises(PacketDecodeError) as exc_info:
        decoder.decode(_raw("right_smart_pod", payload))  # wrong device_id for this identifier

    assert exc_info.value.reason == RejectionReason.DEVICE_IDENTITY_MISMATCH
