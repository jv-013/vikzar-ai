"""
Composed BLE ingestion for a single Vikzar Smart Pod.

Wires together the independently-testable pieces built for this phase —
BLE discovery (receiver/discovery.py), the Smart Pod-specific transport
(receiver/vikzar_smart_pod_transport.py), BLEReceiver
(receiver/receiver.py, unmodified), and Packet Validation
(validation/validator.py + validation/vdpp.py, unmodified) — into a
single "discover, connect, and stream validated packets" flow for
exactly one Smart Pod.

This module is intentionally the only place that imports from both
app.etl.receiver and app.etl.validation to assemble a runnable
pipeline; every module it composes remains independently reusable and
untouched by this one. See vdpp.py's module docstring for the
protocol_version=0x01 collision with VDPPv01Decoder — this module's
build_smart_pod_validator() is the concrete resolution of that
documented ambiguity for this specific composed pipeline (it registers
only VDPPv1Decoder), a decision scoped to this module rather than to
PacketValidator or vdpp_v01.py themselves.

Single-device only, matching "discover and connect to one Smart Pod."
Extending this to multiple simultaneous devices (e.g. a left AND a
right Smart Pod on the same player) is future work this module does not
attempt — see vdpp.py's device-identifier-collapsing gap and
discovery.py's single-match strategy, both of which this module
inherits as-is.

What this does NOT do (out of scope for this phase): it does not
construct or call into any later ETL stage (Synchronization, Filtering,
Feature Extraction, ...) — those do not exist yet in runnable form, so
on_validated_packet is the caller's own responsibility to supply.
"""

from __future__ import annotations

import logging
from dataclasses import dataclass

from app.config import etl_config
from app.etl.receiver import BLEReceiver
from app.etl.receiver.discovery import discover_smart_pod_address
from app.etl.receiver.vikzar_smart_pod_transport import VikzarSmartPodTransport
from app.etl.validation import PacketValidator, ValidatedPacketConsumer
from app.etl.validation.vdpp import (
    PACKET_TYPE_HEARTBEAT,
    PACKET_TYPE_SENSOR_DATA,
    PROTOCOL_VERSION,
    VDPPv1Decoder,
)

logger = logging.getLogger(__name__)


@dataclass
class SmartPodReceiverHandle:
    """Everything a caller needs to run and later stop this composed pipeline."""

    receiver: BLEReceiver
    validator: PacketValidator
    address: str


def build_smart_pod_validator(on_validated_packet: ValidatedPacketConsumer) -> PacketValidator:
    """
    Construct a PacketValidator wired for the real production VDPP
    protocol only.

    Deliberately does not register VDPPv01Decoder alongside it — see
    vdpp.py's module docstring for the protocol_version=0x01 dict-key
    collision this avoids. Exposed as its own function (rather than
    inlined into create_smart_pod_receiver) so it can be reused or unit
    tested without also performing BLE discovery/connection.
    """
    decoder = VDPPv1Decoder()
    return PacketValidator(
        decoders={
            (PROTOCOL_VERSION, PACKET_TYPE_SENSOR_DATA): decoder,
            (PROTOCOL_VERSION, PACKET_TYPE_HEARTBEAT): decoder,
        },
        on_validated=on_validated_packet,
    )


async def create_smart_pod_receiver(
    on_validated_packet: ValidatedPacketConsumer,
    *,
    scan_timeout_seconds: float = 10.0,
) -> SmartPodReceiverHandle:
    """
    Discover one advertising Smart Pod, connect to it, and start
    streaming validated packets to on_validated_packet.

    This is the production Python BLE receiver's entry point: it
    performs discovery (discovery.py), connects via
    VikzarSmartPodTransport (subscribing to both the Sensor Data and
    Heartbeat characteristics), and feeds every successfully validated
    packet into on_validated_packet through PacketValidator.handle —
    "the entry point wired as BLEReceiver's on_packet callback" per
    validator.py's own docstring.

    Args:
        on_validated_packet: Called with each ValidatedPacket that
            passes CRC/framing validation and decoding. Rejected
            packets are logged and dropped by PacketValidator, never
            passed here.
        scan_timeout_seconds: Maximum time to spend discovering a
            Smart Pod before giving up.

    Returns:
        A SmartPodReceiverHandle. Call `await handle.receiver.stop()`
        for a graceful shutdown.

    Raises:
        BLEDeviceNotFoundError: No Smart Pod advertisement seen within
            scan_timeout_seconds.
        BLEConnectionError: Discovery succeeded but connecting (or
            subscribing to both characteristics) failed after
            exhausting all configured retry attempts.
    """
    device_id = etl_config.SMART_POD_DEVICE_ID

    address = await discover_smart_pod_address(
        device_id=device_id, scan_timeout_seconds=scan_timeout_seconds
    )

    transport = VikzarSmartPodTransport(address_by_device_id={device_id: address})
    validator = build_smart_pod_validator(on_validated_packet)
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([device_id])
    logger.info(
        "smart_pod_receiver.streaming", extra={"device_id": device_id, "address": address}
    )

    return SmartPodReceiverHandle(receiver=receiver, validator=validator, address=address)
