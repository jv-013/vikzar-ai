"""
A `BLETransport` (see transport.py) implementation for the real Vikzar
Smart Pod GATT profile.

**Untested against physical hardware** — same caveat as
bleak_transport.py: real `bleak` GATT calls, no simulated data, but no
Smart Pod has been connected to in this development environment.

Why this exists as a separate class rather than reusing
`BleakBLETransport`: that class is deliberately hardware-agnostic and
subscribes to exactly one `notify_characteristic_uuid` per device. A
Smart Pod, however, exposes sensor data and heartbeat on two distinct
GATT characteristics (VSDS Stream, VDTS Heartbeat — see
vikzar_ble_uuids.py) that both need to be subscribed to for a single
logical connection. Rather than changing `BleakBLETransport`'s
single-characteristic interface (which would be a change to already-
frozen, generically-reusable ETL code), this module adds a new,
Vikzar-specific transport that knows about that fixed two-characteristic
GATT profile directly. Both characteristics' notifications are routed
through the same single `PacketCallback` — `BLEReceiver` and
`PacketValidator` already handle disambiguating packet type from each
packet's own header bytes (see validator.py's dispatch-by-header
design), so nothing about the notification-handling contract needs to
change for this to work.

Shares `BleakBLETransport`'s `address_by_device_id` shape (rather than a
single hardcoded address) for the same reason: to stay usable for more
than one device without changing this class later, per the "multiple
devices can be added later" requirement this module was built for. All
devices connected through one instance use the same fixed Smart Pod
characteristic UUIDs — there is currently no per-device characteristic
variation to account for.
"""

from __future__ import annotations

import asyncio
import logging
from typing import Dict, Optional

from bleak import BleakClient
from bleak.exc import BleakError

from app.config.etl_config import (
    BLE_CONNECTION_TIMEOUT_SECONDS,
    BLE_RECONNECT_BACKOFF_SECONDS,
    BLE_RECONNECT_MAX_ATTEMPTS,
)

from .exceptions import BLEConnectionError, BLEDeviceNotFoundError
from .transport import DisconnectCallback, PacketCallback
from .vikzar_ble_uuids import (
    VDTS_HEARTBEAT_CHARACTERISTIC_UUID,
    VSDS_STREAM_CHARACTERISTIC_UUID,
)

logger = logging.getLogger(__name__)


class VikzarSmartPodTransport:
    """Satisfies the `BLETransport` protocol using real `bleak` GATT
    connections to a Smart Pod's Stream and Heartbeat characteristics.
    Retry/backoff policy matches `BleakBLETransport`'s, per
    `app.config.etl_config`'s existing constants.
    """

    def __init__(
        self,
        *,
        address_by_device_id: Dict[str, str],
        connection_timeout_seconds: float = BLE_CONNECTION_TIMEOUT_SECONDS,
        max_connect_attempts: int = BLE_RECONNECT_MAX_ATTEMPTS,
        reconnect_backoff_seconds: float = BLE_RECONNECT_BACKOFF_SECONDS,
    ) -> None:
        self._address_by_device_id = dict(address_by_device_id)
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
        if self._notification_handler is not None:
            self._notification_handler(device_id, data)

    def _handle_unexpected_disconnect(self, device_id: str) -> None:
        self._clients.pop(device_id, None)
        if self._disconnect_handler is not None:
            self._disconnect_handler(device_id)
