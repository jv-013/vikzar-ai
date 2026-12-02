"""Integration tests: BLE Receiver -> Packet Validation, composed via
app.etl.smart_pod_receiver.build_smart_pod_validator for the real VDPP
v1.x protocol.

Uses BLEReceiver and FakeBLETransport exactly as frozen, mirroring
tests/etl/validation/test_integration_with_receiver.py's pattern for
VDPPv01Decoder. discover_smart_pod_address and VikzarSmartPodTransport
(the two bleak-dependent pieces) are deliberately not exercised here —
they're covered by their own mocked-bleak unit tests
(tests/etl/receiver/test_discovery.py,
tests/etl/receiver/test_vikzar_smart_pod_transport.py). This module only
verifies build_smart_pod_validator's wiring decision (VDPPv1Decoder
registered for both SENSOR_DATA and HEARTBEAT, VDPPv01Decoder never
registered) is correct end-to-end.
"""

from __future__ import annotations

import pytest

from app.config import etl_config
from app.etl.receiver import BLEReceiver, FakeBLETransport
from app.etl.smart_pod_receiver import build_smart_pod_validator
from app.etl.validation.packet import ValidatedPacket

from .validation.vdpp_helpers import encode_heartbeat_packet, encode_smart_pod_packet_v1_1

SMART_POD = etl_config.SMART_POD_DEVICE_ID


@pytest.mark.asyncio
async def test_valid_sensor_data_and_heartbeat_packets_both_flow_through() -> None:
    validated_packets: list[ValidatedPacket] = []
    validator = build_smart_pod_validator(validated_packets.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD])
    transport.emit(SMART_POD, encode_smart_pod_packet_v1_1(sequence_number=1))
    transport.emit(SMART_POD, encode_heartbeat_packet(sequence_number=2))

    assert [p.sequence_number for p in validated_packets] == [1, 2]
    assert [p.packet_type for p in validated_packets] == [1, 2]
    assert all(p.device_id == SMART_POD for p in validated_packets)


@pytest.mark.asyncio
async def test_corrupted_packet_is_dropped_not_forwarded() -> None:
    validated_packets: list[ValidatedPacket] = []
    validator = build_smart_pod_validator(validated_packets.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD])
    transport.emit(SMART_POD, b"not a valid vdpp packet")

    assert validated_packets == []
    assert receiver.is_running()
    assert receiver.is_device_connected(SMART_POD)


@pytest.mark.asyncio
async def test_mixed_valid_and_corrupted_packets_only_valid_ones_forwarded() -> None:
    validated_packets: list[ValidatedPacket] = []
    validator = build_smart_pod_validator(validated_packets.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD])
    transport.emit(SMART_POD, encode_smart_pod_packet_v1_1(sequence_number=1))
    transport.emit(SMART_POD, b"garbage")
    transport.emit(SMART_POD, encode_heartbeat_packet(sequence_number=2))

    assert [p.sequence_number for p in validated_packets] == [1, 2]
