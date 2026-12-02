"""Integration tests: BLE Receiver -> Packet Validation, composed via
app.etl.emg_band_receiver.build_emg_band_validator for the real VDPP
v1.x protocol.

Mirrors tests/etl/test_smart_pod_receiver.py's pattern exactly. Uses
BLEReceiver and FakeBLETransport as frozen; discover_emg_band_address
and VikzarWearableTransport (the bleak-dependent pieces) are covered by
their own mocked-bleak unit tests
(tests/etl/receiver/test_discovery.py,
tests/etl/receiver/test_vikzar_wearable_transport.py). This module only
verifies build_emg_band_validator's wiring decision (VDPPv1Decoder
registered for both SENSOR_DATA and HEARTBEAT) is correct end-to-end.
"""

from __future__ import annotations

import pytest

from app.config import etl_config
from app.etl.emg_band_receiver import build_emg_band_validator
from app.etl.receiver import BLEReceiver, FakeBLETransport
from app.etl.validation.packet import ValidatedPacket

from app.etl.validation.vdpp import DEVICE_IDENTIFIER_EMG_BAND_LEFT

from .validation.vdpp_helpers import encode_emg_band_packet, encode_heartbeat_packet

EMG_BAND = etl_config.EMG_BAND_DEVICE_ID


def _emg_heartbeat(sequence_number: int) -> bytes:
    # encode_heartbeat_packet's shared helper defaults to a Smart Pod
    # device_identifier (heartbeat payload shape is device-agnostic, so
    # the helper just picked one default) -- override it here so the
    # decoder's device-identity check resolves to emg_band, matching
    # which device this test emits on.
    return encode_heartbeat_packet(
        sequence_number=sequence_number, device_identifier=DEVICE_IDENTIFIER_EMG_BAND_LEFT
    )


@pytest.mark.asyncio
async def test_valid_sensor_data_and_heartbeat_packets_both_flow_through() -> None:
    validated_packets: list[ValidatedPacket] = []
    validator = build_emg_band_validator(validated_packets.append)
    transport = FakeBLETransport(known_device_ids=frozenset({EMG_BAND}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([EMG_BAND])
    transport.emit(EMG_BAND, encode_emg_band_packet(sequence_number=1))
    transport.emit(EMG_BAND, _emg_heartbeat(sequence_number=2))

    assert [p.sequence_number for p in validated_packets] == [1, 2]
    assert [p.packet_type for p in validated_packets] == [1, 2]
    assert all(p.device_id == EMG_BAND for p in validated_packets)


@pytest.mark.asyncio
async def test_corrupted_packet_is_dropped_not_forwarded() -> None:
    validated_packets: list[ValidatedPacket] = []
    validator = build_emg_band_validator(validated_packets.append)
    transport = FakeBLETransport(known_device_ids=frozenset({EMG_BAND}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([EMG_BAND])
    transport.emit(EMG_BAND, b"not a valid vdpp packet")

    assert validated_packets == []
    assert receiver.is_running()
    assert receiver.is_device_connected(EMG_BAND)


@pytest.mark.asyncio
async def test_mixed_valid_and_corrupted_packets_only_valid_ones_forwarded() -> None:
    validated_packets: list[ValidatedPacket] = []
    validator = build_emg_band_validator(validated_packets.append)
    transport = FakeBLETransport(known_device_ids=frozenset({EMG_BAND}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([EMG_BAND])
    transport.emit(EMG_BAND, encode_emg_band_packet(sequence_number=1))
    transport.emit(EMG_BAND, b"garbage")
    transport.emit(EMG_BAND, _emg_heartbeat(sequence_number=2))

    assert [p.sequence_number for p in validated_packets] == [1, 2]
