"""Tests for VikzarWearableTransport. `bleak.BleakClient` itself is
mocked — no physical Smart Pod or EMG Band exists to test against — but
the dual-characteristic subscription, retry/backoff, notification-
routing/splitting, and disconnect-handling logic around it is exercised
for real. Mirrors test_vikzar_smart_pod_transport.py's established
mocking approach, plus new tests specific to batch-splitting and
multi-device (Smart Pod + EMG Band together) connections.
"""

from __future__ import annotations

from unittest.mock import AsyncMock, MagicMock, patch

import pytest
from bleak.exc import BleakError

from app.etl.receiver.exceptions import BLEConnectionError, BLEDeviceNotFoundError
from app.etl.receiver.vikzar_ble_uuids import (
    VDTS_HEARTBEAT_CHARACTERISTIC_UUID,
    VSDS_STREAM_CHARACTERISTIC_UUID,
)
from app.etl.receiver.vikzar_wearable_transport import VikzarWearableTransport

from ..validation.vdpp_helpers import encode_smart_pod_packet_v1_0


def _transport(**overrides) -> VikzarWearableTransport:
    defaults = dict(
        address_by_device_id={"smart_pod": "AA:BB:CC:DD:EE:FF"},
        max_connect_attempts=2,
        reconnect_backoff_seconds=0.0,
    )
    defaults.update(overrides)
    return VikzarWearableTransport(**defaults)


@pytest.mark.asyncio
async def test_connect_raises_device_not_found_for_an_unmapped_logical_id() -> None:
    transport = _transport()
    with pytest.raises(BLEDeviceNotFoundError):
        await transport.connect("unknown_device", timeout_seconds=1.0)


@pytest.mark.asyncio
async def test_connect_subscribes_to_both_stream_and_heartbeat_characteristics() -> None:
    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.start_notify = AsyncMock()
    fake_client.is_connected = True

    with patch(
        "app.etl.receiver.vikzar_wearable_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport()
        await transport.connect("smart_pod", timeout_seconds=5.0)

    assert transport.is_connected("smart_pod") is True
    subscribed_uuids = [call.args[0] for call in fake_client.start_notify.await_args_list]
    assert subscribed_uuids == [VSDS_STREAM_CHARACTERISTIC_UUID, VDTS_HEARTBEAT_CHARACTERISTIC_UUID]


@pytest.mark.asyncio
async def test_connect_retries_then_raises_ble_connection_error_after_exhausting_attempts() -> None:
    fake_client = MagicMock()
    fake_client.connect = AsyncMock(side_effect=BleakError("no route to device"))
    fake_client.is_connected = False

    with patch(
        "app.etl.receiver.vikzar_wearable_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport(max_connect_attempts=3)
        with pytest.raises(BLEConnectionError):
            await transport.connect("smart_pod", timeout_seconds=1.0)

    assert fake_client.connect.await_count == 3
    assert transport.is_connected("smart_pod") is False


@pytest.mark.asyncio
async def test_failure_on_second_characteristic_disconnects_before_retrying() -> None:
    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.start_notify = AsyncMock(side_effect=[None, BleakError("gatt error")])
    fake_client.is_connected = True
    fake_client.disconnect = AsyncMock()

    with patch(
        "app.etl.receiver.vikzar_wearable_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport(max_connect_attempts=1)
        with pytest.raises(BLEConnectionError):
            await transport.connect("smart_pod", timeout_seconds=1.0)

    fake_client.disconnect.assert_awaited_once()
    assert transport.is_connected("smart_pod") is False


@pytest.mark.asyncio
async def test_unbatched_device_notification_delivered_unchanged() -> None:
    """Default behavior (empty batched_device_ids) must match
    VikzarSmartPodTransport exactly: one notification -> one
    PacketCallback invocation, payload untouched."""
    captured: list[tuple[str, bytes]] = []
    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.is_connected = True

    async def fake_start_notify(uuid, callback):
        if uuid == VSDS_STREAM_CHARACTERISTIC_UUID:
            callback(0, bytearray(b"\x01\x02\x03"))
        else:
            callback(0, bytearray(b"\x04\x05"))

    fake_client.start_notify = AsyncMock(side_effect=fake_start_notify)

    with patch(
        "app.etl.receiver.vikzar_wearable_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport()
        transport.set_notification_handler(lambda device_id, payload: captured.append((device_id, payload)))
        await transport.connect("smart_pod", timeout_seconds=5.0)

    assert captured == [("smart_pod", b"\x01\x02\x03"), ("smart_pod", b"\x04\x05")]


@pytest.mark.asyncio
async def test_batched_device_notification_is_split_into_individual_packets() -> None:
    captured: list[tuple[str, bytes]] = []
    packet_a = encode_smart_pod_packet_v1_0(sequence_number=1)
    packet_b = encode_smart_pod_packet_v1_0(sequence_number=2)
    packet_c = encode_smart_pod_packet_v1_0(sequence_number=3)
    batched_buffer = packet_a + packet_b + packet_c

    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.is_connected = True

    async def fake_start_notify(uuid, callback):
        if uuid == VSDS_STREAM_CHARACTERISTIC_UUID:
            callback(0, bytearray(batched_buffer))

    fake_client.start_notify = AsyncMock(side_effect=fake_start_notify)

    with patch(
        "app.etl.receiver.vikzar_wearable_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport(
            address_by_device_id={"emg_band": "11:22:33:44:55:66"},
            batched_device_ids=frozenset({"emg_band"}),
        )
        transport.set_notification_handler(lambda device_id, payload: captured.append((device_id, payload)))
        await transport.connect("emg_band", timeout_seconds=5.0)

    assert captured == [
        ("emg_band", packet_a),
        ("emg_band", packet_b),
        ("emg_band", packet_c),
    ]


@pytest.mark.asyncio
async def test_non_batched_device_id_not_split_even_with_other_batched_ids_configured() -> None:
    """batched_device_ids is per-device_id — a Smart Pod connected
    alongside a batching EMG Band must still receive unsplit
    notifications."""
    captured: list[tuple[str, bytes]] = []
    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.is_connected = True

    async def fake_start_notify(uuid, callback):
        if uuid == VSDS_STREAM_CHARACTERISTIC_UUID:
            callback(0, bytearray(b"\x01\x02\x03"))

    fake_client.start_notify = AsyncMock(side_effect=fake_start_notify)

    with patch(
        "app.etl.receiver.vikzar_wearable_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport(
            address_by_device_id={"smart_pod": "AA:BB:CC:DD:EE:FF", "emg_band": "11:22:33:44:55:66"},
            batched_device_ids=frozenset({"emg_band"}),
        )
        transport.set_notification_handler(lambda device_id, payload: captured.append((device_id, payload)))
        await transport.connect("smart_pod", timeout_seconds=5.0)

    assert captured == [("smart_pod", b"\x01\x02\x03")]


@pytest.mark.asyncio
async def test_two_devices_connect_independently_through_one_transport() -> None:
    """Both a Smart Pod and an EMG Band device_id connect through the
    same transport instance — the "stream simultaneously from one
    player" requirement's transport-level foundation."""
    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.start_notify = AsyncMock()
    fake_client.is_connected = True

    with patch(
        "app.etl.receiver.vikzar_wearable_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport(
            address_by_device_id={"smart_pod": "AA:BB:CC:DD:EE:FF", "emg_band": "11:22:33:44:55:66"},
            batched_device_ids=frozenset({"emg_band"}),
        )
        await transport.connect("smart_pod", timeout_seconds=5.0)
        await transport.connect("emg_band", timeout_seconds=5.0)

    assert transport.is_connected("smart_pod") is True
    assert transport.is_connected("emg_band") is True


@pytest.mark.asyncio
async def test_unexpected_disconnect_invokes_disconnect_handler_and_clears_state() -> None:
    disconnected: list[str] = []
    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.start_notify = AsyncMock()
    fake_client.is_connected = True

    with patch("app.etl.receiver.vikzar_wearable_transport.BleakClient") as client_cls:
        client_cls.return_value = fake_client
        transport = _transport()
        transport.set_disconnect_handler(lambda device_id: disconnected.append(device_id))
        await transport.connect("smart_pod", timeout_seconds=5.0)

        disconnected_callback = client_cls.call_args.kwargs["disconnected_callback"]
        disconnected_callback(fake_client)

    assert disconnected == ["smart_pod"]
    assert transport.is_connected("smart_pod") is False


@pytest.mark.asyncio
async def test_disconnect_is_a_no_op_for_an_unconnected_device() -> None:
    transport = _transport()
    await transport.disconnect("smart_pod")  # must not raise
    assert transport.is_connected("smart_pod") is False
