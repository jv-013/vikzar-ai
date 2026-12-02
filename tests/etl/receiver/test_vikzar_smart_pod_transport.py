"""Tests for VikzarSmartPodTransport. `bleak.BleakClient` itself is
mocked — no physical Smart Pod exists to test against — but the
dual-characteristic subscription, retry/backoff, notification-routing,
and disconnect-handling logic around it is exercised for real. Mirrors
test_bleak_transport.py's established mocking approach.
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
from app.etl.receiver.vikzar_smart_pod_transport import VikzarSmartPodTransport


def _transport(**overrides) -> VikzarSmartPodTransport:
    defaults = dict(
        address_by_device_id={"smart_pod": "AA:BB:CC:DD:EE:FF"},
        max_connect_attempts=2,
        reconnect_backoff_seconds=0.0,
    )
    defaults.update(overrides)
    return VikzarSmartPodTransport(**defaults)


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
        "app.etl.receiver.vikzar_smart_pod_transport.BleakClient", return_value=fake_client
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
        "app.etl.receiver.vikzar_smart_pod_transport.BleakClient", return_value=fake_client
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
    # First subscription (Stream) succeeds, second (Heartbeat) fails.
    fake_client.start_notify = AsyncMock(side_effect=[None, BleakError("gatt error")])
    fake_client.is_connected = True
    fake_client.disconnect = AsyncMock()

    with patch(
        "app.etl.receiver.vikzar_smart_pod_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport(max_connect_attempts=1)
        with pytest.raises(BLEConnectionError):
            await transport.connect("smart_pod", timeout_seconds=1.0)

    fake_client.disconnect.assert_awaited_once()
    assert transport.is_connected("smart_pod") is False


@pytest.mark.asyncio
async def test_notification_handler_receives_device_id_and_bytes_payload_from_either_characteristic() -> None:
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
        "app.etl.receiver.vikzar_smart_pod_transport.BleakClient", return_value=fake_client
    ):
        transport = _transport()
        transport.set_notification_handler(lambda device_id, payload: captured.append((device_id, payload)))
        await transport.connect("smart_pod", timeout_seconds=5.0)

    assert captured == [("smart_pod", b"\x01\x02\x03"), ("smart_pod", b"\x04\x05")]


@pytest.mark.asyncio
async def test_unexpected_disconnect_invokes_disconnect_handler_and_clears_state() -> None:
    disconnected: list[str] = []
    fake_client = MagicMock()
    fake_client.connect = AsyncMock()
    fake_client.start_notify = AsyncMock()
    fake_client.is_connected = True

    with patch("app.etl.receiver.vikzar_smart_pod_transport.BleakClient") as client_cls:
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
