"""
A `BLETransport` (see transport.py) implementation for any Vikzar
wearable using the standard VSDS/VDTS GATT profile — Smart Pod or EMG
Band, simultaneously, through one transport instance.

**Untested against physical hardware** — same caveat as
vikzar_smart_pod_transport.py: real `bleak` GATT calls, no simulated
data, but no Smart Pod or EMG Band has been connected to in this
development environment.

Relationship to VikzarSmartPodTransport: this class is functionally a
superset — identical connect/subscribe/notify logic against the same
two characteristics (VSDS Stream, VDTS Heartbeat), for the same reason
(one physical device exposes both on one connection). It exists as a
NEW class, not a modification of VikzarSmartPodTransport, to avoid
touching that already-shipped, already-tested module — matching this
codebase's established precedent (see VikzarSmartPodTransport's own
docstring for why IT was added as a new class rather than modifying
BleakBLETransport). VikzarSmartPodTransport remains the right choice for
a Smart-Pod-only caller; this class is for callers that need a Smart Pod
and an EMG Band streaming through the same BLEReceiver at once.

The one real behavioral difference: `batched_device_ids` marks which
device_ids' notifications may contain more than one concatenated VDPP
packet (the EMG Band firmware batches — see vdpp_packet_splitter.py's
module docstring for the full why). For device_ids in that set, each
notification is split into its individual packets
(split_vdpp_packets()) before the registered PacketCallback is invoked
— once per split-out packet, not once per notification. For every other
device_id (the default — an empty `batched_device_ids` set makes this
class behave identically to VikzarSmartPodTransport), each notification
is delivered as exactly one packet, unchanged. BLEReceiver and
PacketValidator are unaware either way: they only ever see one complete
VDPP packet per PacketCallback invocation, batched or not.
"""

from __future__ import annotations

import asyncio
import logging
from typing import Dict, FrozenSet, Optional

from bleak import BleakClient
from bleak.backends.device import BLEDevice
from bleak.exc import BleakError

from app.config.etl_config import (
    BLE_CONNECTION_TIMEOUT_SECONDS,
    BLE_RECONNECT_BACKOFF_SECONDS,
    BLE_RECONNECT_MAX_ATTEMPTS,
)

from .exceptions import BLEConnectionError, BLEDeviceNotFoundError
from .transport import DisconnectCallback, PacketCallback
from .vdpp_packet_splitter import split_vdpp_packets
from .vikzar_ble_uuids import (
    VDTS_HEARTBEAT_CHARACTERISTIC_UUID,
    VSDS_STREAM_CHARACTERISTIC_UUID,
)

logger = logging.getLogger(__name__)


class VikzarWearableTransport:
    """Satisfies the `BLETransport` protocol using real `bleak` GATT
    connections to one or more Vikzar wearables' Stream and Heartbeat
    characteristics, splitting batched notifications for device_ids
    listed in `batched_device_ids`. Retry/backoff policy matches
    `BleakBLETransport`'s/`VikzarSmartPodTransport`'s, per
    `app.config.etl_config`'s existing constants.
    """

    def __init__(
        self,
        *,
        address_by_device_id: Dict[str, str | BLEDevice],
        batched_device_ids: FrozenSet[str] = frozenset(),
        connection_timeout_seconds: float = BLE_CONNECTION_TIMEOUT_SECONDS,
        max_connect_attempts: int = BLE_RECONNECT_MAX_ATTEMPTS,
        reconnect_backoff_seconds: float = BLE_RECONNECT_BACKOFF_SECONDS,
    ) -> None:
        self._address_by_device_id = dict(address_by_device_id)
        self._batched_device_ids = frozenset(batched_device_ids)
        self._connection_timeout_seconds = connection_timeout_seconds
        self._max_connect_attempts = max_connect_attempts
        self._reconnect_backoff_seconds = reconnect_backoff_seconds

        self._clients: Dict[str, BleakClient] = {}
        self._notification_handler: Optional[PacketCallback] = None
        self._disconnect_handler: Optional[DisconnectCallback] = None

    async def connect(self, device_id: str, timeout_seconds: float) -> None:
        address = self._address_by_device_id.get(device_id)
        if address is None:
            raise BLEDeviceNotFoundError(device_id)

        effective_timeout = min(timeout_seconds, self._connection_timeout_seconds)
        last_error: Exception | None = None
        for attempt in range(1, self._max_connect_attempts + 1):
            client = BleakClient(
                address,
                disconnected_callback=lambda _client, dev_id=device_id: (
                    self._handle_unexpected_disconnect(dev_id)
                ),
                timeout=effective_timeout,
            )
            try:
                await client.connect()
                await client.start_notify(
                    VSDS_STREAM_CHARACTERISTIC_UUID,
                    lambda _handle, data, dev_id=device_id: self._handle_notification(
                        dev_id, bytes(data)
                    ),
                )
                await client.start_notify(
                    VDTS_HEARTBEAT_CHARACTERISTIC_UUID,
                    lambda _handle, data, dev_id=device_id: self._handle_notification(
                        dev_id, bytes(data)
                    ),
                )
                self._clients[device_id] = client
                return
            except (BleakError, asyncio.TimeoutError, OSError) as exc:
                last_error = exc
                logger.warning(
                    "BLE connect attempt %d/%d failed for %s: %s",
                    attempt,
                    self._max_connect_attempts,
                    device_id,
                    exc,
                )
                if client.is_connected:
                    # Subscribing to one of the two characteristics may
                    # have succeeded before the other failed — don't
                    # leave a half-subscribed client connected across
                    # a retry.
                    await client.disconnect()
                if attempt < self._max_connect_attempts:
                    await asyncio.sleep(self._reconnect_backoff_seconds * attempt)

        raise BLEConnectionError(device_id) from last_error

    async def disconnect(self, device_id: str) -> None:
        client = self._clients.pop(device_id, None)
        if client is not None and client.is_connected:
            await client.disconnect()

    def is_connected(self, device_id: str) -> bool:
        client = self._clients.get(device_id)
        return client is not None and client.is_connected

    def set_notification_handler(self, handler: PacketCallback) -> None:
        self._notification_handler = handler

    def set_disconnect_handler(self, handler: DisconnectCallback) -> None:
        self._disconnect_handler = handler

    def _handle_notification(self, device_id: str, data: bytes) -> None:
        if self._notification_handler is None:
            return

        if device_id not in self._batched_device_ids:
            self._notification_handler(device_id, data)
            return

        for packet in split_vdpp_packets(data):
            self._notification_handler(device_id, packet)

    def _handle_unexpected_disconnect(self, device_id: str) -> None:
        self._clients.pop(device_id, None)
        if self._disconnect_handler is not None:
            self._disconnect_handler(device_id)
