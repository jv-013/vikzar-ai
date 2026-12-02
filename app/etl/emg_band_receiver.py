"""
Composed BLE ingestion for a single Vikzar EMG Band, real hardware.

Wires together the same independently-testable, already-existing pieces
`smart_pod_receiver.py` composes for a Smart Pod — BLE discovery
(receiver/discovery.py), BLEReceiver (receiver/receiver.py, unmodified),
Packet Validation (validation/validator.py + validation/vdpp.py,
unmodified) — but through `VikzarWearableTransport`
(receiver/vikzar_wearable_transport.py) instead of the Smart-Pod-only
`VikzarSmartPodTransport`, since a real EMG Band batches 5 VDPP
SENSOR_DATA packets per BLE NOTIFY and only `VikzarWearableTransport`
knows how to split that back into individual packets
(receiver/vdpp_packet_splitter.py) before handing them to Packet
Validation. Nothing in this module is new logic; it is the same
"discover, connect, and stream validated packets" composition as
smart_pod_receiver.py, applied to the one BLE role that module doesn't
cover.

Single EMG Band only, matching "discover and connect to one EMG Band" —
the same single-device scope smart_pod_receiver.py has for a Smart Pod.
Multi-device discovery (both a left AND a right EMG Band, or an EMG Band
alongside a Smart Pod) is what app.etl.production_pipeline already does;
this module intentionally does not duplicate that, since tonight's
target is exactly one EMG Band in isolation.

*** WHAT THIS MODULE DELIBERATELY DOES NOT REACH, AND WHY ***
It does not construct or call into Synchronization, Calibration,
Filtering, Windowing, Feature Extraction, or Publisher — not because
those don't exist (they do, and are fully wired in
app.etl.production_pipeline), but because none of them can accept a lone
EMG Band's packets under the existing, unmodified architecture:
`SynchronizationGroupConfig` (app/etl/synchronization/config.py)
requires a non-empty `primary_motion_device_id` for every group
("Every group has exactly one [mandatory motion/kinetic sensor]" —
raises ValueError if empty) — there is no group shape where an EMG
Band is the primary device. With no Smart Pod connected, zero valid
groups exist, so `Synchronizer.handle()` (synchronizer.py) would log
`synchronizer.unconfigured_device` and drop every packet — it never
reaches Calibration onward. This is the same, already-documented
"orphaned EMG Band" behavior `production_pipeline.py`'s own docstring
describes for the "1 Smart Pod + 2 EMG Bands" topology, just with zero
Smart Pods instead of one. Relaxing `primary_motion_device_id` to be
optional would be a real change to Synchronization's group contract —
out of scope tonight ("do not redesign any architecture"). Adding a
Smart Pod (tomorrow) resolves this with zero code changes: it becomes
this EMG Band's `primary_motion_device_id`-bearing group partner via
the exact same `production_pipeline.build_production_group_configs`
that already handles every other topology.

Real hardware, real bytes only: nothing here generates or fakes a VDPP
packet. Every ValidatedPacket handed to `on_validated_packet` came from
a real BLE NOTIFY this EMG Band actually sent.
"""

from __future__ import annotations

import logging
from dataclasses import dataclass

from app.config import etl_config
from app.etl.receiver import BLEReceiver
from app.etl.receiver.discovery import discover_emg_band_address
from app.etl.receiver.vikzar_wearable_transport import VikzarWearableTransport
from app.etl.validation import PacketValidator, ValidatedPacketConsumer
from app.etl.validation.vdpp import (
    PACKET_TYPE_HEARTBEAT,
    PACKET_TYPE_SENSOR_DATA,
    PROTOCOL_VERSION,
    VDPPv1Decoder,
)

logger = logging.getLogger(__name__)


@dataclass
class EmgBandReceiverHandle:
    """Everything a caller needs to run and later stop this composed pipeline."""

    receiver: BLEReceiver
    validator: PacketValidator
    address: str


def build_emg_band_validator(on_validated_packet: ValidatedPacketConsumer) -> PacketValidator:
    """
    Construct a PacketValidator wired for the real production VDPP
    protocol only — identical registration to
    smart_pod_receiver.build_smart_pod_validator (same
    protocol_version=0x01 collision avoidance; see vdpp.py's module
    docstring), duplicated here rather than imported so this module has
    no compile-time dependency on smart_pod_receiver.py.
    """
    decoder = VDPPv1Decoder()
    return PacketValidator(
        decoders={
            (PROTOCOL_VERSION, PACKET_TYPE_SENSOR_DATA): decoder,
            (PROTOCOL_VERSION, PACKET_TYPE_HEARTBEAT): decoder,
        },
        on_validated=on_validated_packet,
    )


async def create_emg_band_receiver(
    on_validated_packet: ValidatedPacketConsumer,
    *,
    scan_timeout_seconds: float = 10.0,
) -> EmgBandReceiverHandle:
    """
    Discover one advertising EMG Band, connect to it, and start
    streaming validated packets to on_validated_packet.

    Args:
        on_validated_packet: Called with each ValidatedPacket that
            passes CRC/framing validation and decoding. Rejected
            packets are logged and dropped by PacketValidator, never
            passed here.
        scan_timeout_seconds: Maximum time to spend discovering an EMG
            Band before giving up.

    Returns:
        An EmgBandReceiverHandle. Call `await handle.receiver.stop()`
        for a graceful shutdown.

    Raises:
        BLEDeviceNotFoundError: No EMG Band advertisement seen within
            scan_timeout_seconds.
        BLEConnectionError: Discovery succeeded but connecting (or
            subscribing to both characteristics) failed after
            exhausting all configured retry attempts.
    """
    device_id = etl_config.EMG_BAND_DEVICE_ID

    address = await discover_emg_band_address(
        device_id=device_id, scan_timeout_seconds=scan_timeout_seconds
    )

    transport = VikzarWearableTransport(
        address_by_device_id={device_id: address},
        batched_device_ids=frozenset({device_id}),
    )
    validator = build_emg_band_validator(on_validated_packet)
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([device_id])
    logger.info(
        "emg_band_receiver.streaming", extra={"device_id": device_id, "address": address}
    )

    return EmgBandReceiverHandle(receiver=receiver, validator=validator, address=address)
