"""Tests for split_vdpp_packets — the pure batched-notification splitter
used by VikzarWearableTransport for EMG Band's batched BLE notifications.

Uses the independent test encoder in
tests/etl/validation/vdpp_helpers.py to construct fixtures, matching the
same "never validate against the production module's own internals"
precedent as every other VDPP-adjacent test in this suite.
"""

from __future__ import annotations

from app.etl.receiver.vdpp_packet_splitter import split_vdpp_packets

from ..validation.vdpp_helpers import (
    encode_heartbeat_packet,
    encode_smart_pod_packet_v1_0,
    encode_smart_pod_packet_v1_1,
)


def test_single_unbatched_packet_returned_unchanged() -> None:
    packet = encode_smart_pod_packet_v1_0()

    result = split_vdpp_packets(packet)

    assert result == [packet]


def test_two_concatenated_packets_split_into_two() -> None:
    first = encode_smart_pod_packet_v1_0(sequence_number=1)
    second = encode_smart_pod_packet_v1_0(sequence_number=2)

    result = split_vdpp_packets(first + second)

    assert result == [first, second]


def test_five_concatenated_packets_split_into_five_matching_the_emg_batch_size() -> None:
    packets = [encode_smart_pod_packet_v1_0(sequence_number=i) for i in range(5)]
    buffer = b"".join(packets)

    result = split_vdpp_packets(buffer)

    assert result == packets


def test_mixed_packet_shapes_and_types_split_correctly() -> None:
    # payload_length varies per packet (v1.0 SENSOR_DATA=18B payload,
    # v1.1=24B, HEARTBEAT=4B) — the splitter must re-read
    # payload_length fresh for each packet, not assume a fixed size.
    sensor_v1_0 = encode_smart_pod_packet_v1_0(sequence_number=1)
    sensor_v1_1 = encode_smart_pod_packet_v1_1(sequence_number=2)
    heartbeat = encode_heartbeat_packet(sequence_number=3)

    result = split_vdpp_packets(sensor_v1_0 + sensor_v1_1 + heartbeat)

    assert result == [sensor_v1_0, sensor_v1_1, heartbeat]


def test_empty_buffer_returns_empty_list() -> None:
    assert split_vdpp_packets(b"") == []


def test_buffer_shorter_than_one_header_returns_empty_list() -> None:
    assert split_vdpp_packets(b"\x00" * 10) == []


def test_truncated_trailing_fragment_is_dropped_not_returned() -> None:
    complete = encode_smart_pod_packet_v1_0(sequence_number=1)
    truncated_second = encode_smart_pod_packet_v1_0(sequence_number=2)[:20]  # header-only, no CRC

    result = split_vdpp_packets(complete + truncated_second)

    assert result == [complete]


def test_corrupted_packet_is_still_returned_for_downstream_rejection() -> None:
    """The splitter only counts bytes by declared payload_length — it
    does not validate magic/CRC. A corrupted-but-correctly-sized packet
    is still sliced out and handed onward; PacketValidator/VDPPv1Decoder
    are the ones that reject it, exactly as for an unbatched packet."""
    good = encode_smart_pod_packet_v1_0(sequence_number=1)
    corrupted = bytearray(encode_smart_pod_packet_v1_0(sequence_number=2, corrupt_crc=True))

    result = split_vdpp_packets(good + bytes(corrupted))

    assert result == [good, bytes(corrupted)]
