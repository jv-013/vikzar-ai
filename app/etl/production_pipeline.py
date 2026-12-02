"""
Production multi-device ETL pipeline: up to 2 Smart Pods (left/right)
and up to 2 EMG Bands (left/right), from Packet Validation through
Publisher, with automatic graceful degradation to however many of the
four devices are actually connected — the target production system per
this integration phase.

Extends the prior single/dual-device pipelines
(smart_pod_feature_pipeline.py, smart_pod_publisher_pipeline.py,
smart_pod_and_emg_band_publisher_pipeline.py — all left completely
unmodified, still usable as-is for their own scopes) to the full
bilateral, multi-device topology, reusing every existing ETL stage
(Synchronizer, Calibrator, Filterer, Windower, Extractor,
FeatureValidator, FeatureSetAggregator, Publisher) unmodified via the
same default_* registries every prior pipeline module in this codebase
uses.

Graceful degradation, without any code change (the actual mechanism):
build_production_group_configs() only ever constructs a
SynchronizationGroupConfig for a laterality whose Smart Pod was
discovered — a side with no Smart Pod simply contributes no group. An
EMG Band is folded into its side's group only if it too was discovered;
otherwise that side's group runs in the Match Mode shape (no EMG),
exactly like the existing single-Smart-Pod pipelines already do. This
single function handles all four target topologies (2 Pods+2 EMGs,
2 Pods+1 EMG, 1 Pod+2 EMGs, 1 Pod+1 EMG) as pure data-driven
consequences of what discover_all_wearables() (receiver/discovery.py)
found — there is no per-topology branch anywhere in this module.

*** GROUP_ID IS A CROSS-SYSTEM CONTRACT, NOT AN ARBITRARY LABEL ***
Every other pipeline module in this codebase treats its group_id as a
purely internal, opaque label (see e.g. SMART_POD_ONLY_GROUP_ID's own
"Synchronizer never branches on its value" framing). LEFT_GROUP_ID/
RIGHT_GROUP_ID below are different: they MUST equal
app.api.configuration.APISettings.left_group_id/right_group_id and
app.risk_engine.configuration.RiskEngineConfig.left_group_id/
right_group_id exactly, because the existing, frozen
PipelineOrchestrator._process_local() hardcodes reading
`vector.groups[settings.left_group_id]`/`[settings.right_group_id]` to
build per-side InferenceRequests (app/api/orchestration.py) — a
RawFeatureVector whose groups dict uses different keys is silently
unprocessable by the existing backend ingestion flow, not an error this
module could catch on its own. "left_lower_limb"/"right_lower_limb" are
literally the default values of both those settings classes (confirmed
in app/api/configuration.py and tests/risk_engine/helpers.py) — chosen
here to match, not invented.

Orphaned EMG Band (documented, not solved): the existing, frozen
SynchronizationGroupConfig requires a non-empty primary_motion_device_id
("every group has exactly one mandatory motion/kinetic sensor role") —
there is no way to route an EMG Band's packets into a valid group when
its side has no Smart Pod (e.g. "1 Pod + 2 EMGs": the un-paired EMG
Band's side has no primary_motion device at all). This module does not
invent an EMG-only group shape (that would be redesigning
Synchronization, out of scope) — an orphaned EMG Band is logged clearly
and simply not connected at all (build_production_group_configs excludes
it from the group list; the caller that discovers it never adds its
device_id to what it connects to). Its packets are never silently
dropped by an already-connected-but-unroutable path — that transport
connection is never made in the first place.
"""

from __future__ import annotations

import asyncio
import logging
from collections.abc import Mapping
from dataclasses import dataclass
from datetime import datetime
from typing import Callable, Dict, FrozenSet, Iterable, List, Optional

from bleak.backends.device import BLEDevice

from app.etl.aggregation import FeatureSetAggregator
from app.etl.calibration import Calibrator, default_calibration_functions
from app.etl.feature_extraction import Extractor, default_feature_modules
from app.etl.feature_validation import FeatureValidator, default_validation_rules
from app.etl.filtering import Filterer, default_signal_filter_factories
from app.etl.publisher import PlayerSessionContext, Publisher, RawFeatureVectorConsumer
from app.etl.receiver import BLEReceiver
from app.etl.receiver.exceptions import BLEDeviceNotFoundError
from app.etl.synchronization import SynchronizationGroupConfig, Synchronizer
from app.etl.validation import PacketValidator, ValidatedPacketConsumer
from app.etl.validation.vdpp import (
    DEVICE_IDENTIFIER_EMG_BAND_LEFT,
    DEVICE_IDENTIFIER_EMG_BAND_RIGHT,
    DEVICE_IDENTIFIER_SMART_POD_LEFT,
    DEVICE_IDENTIFIER_SMART_POD_RIGHT,
    PACKET_TYPE_HEARTBEAT,
    PACKET_TYPE_SENSOR_DATA,
    PROTOCOL_VERSION,
    VDPPv1Decoder,
)
from app.etl.windowing import Windower, default_window_specifications

from .receiver.discovery import (
    LEFT_EMG_BAND_DEVICE_ID,
    LEFT_SMART_POD_DEVICE_ID,
    RIGHT_EMG_BAND_DEVICE_ID,
    RIGHT_SMART_POD_DEVICE_ID,
    discover_all_wearables,
)
from .receiver.vikzar_wearable_transport import VikzarWearableTransport
from .smart_pod_feature_pipeline import drop_heartbeat_packets

logger = logging.getLogger(__name__)

LEFT_GROUP_ID = "left_lower_limb"
RIGHT_GROUP_ID = "right_lower_limb"
"""Must match APISettings/RiskEngineConfig defaults exactly — see module
docstring's "GROUP_ID IS A CROSS-SYSTEM CONTRACT" section."""


def production_device_identifier_mapping() -> Dict[int, str]:
    """
    The laterality-aware VDPP wire device_identifier -> device_id
    mapping for the full 4-device production topology, injected into
    VDPPv1Decoder (see that class's now-configurable constructor,
    app/etl/validation/vdpp.py). Distinct from that module's own
    default (collapsed, laterality-blind) mapping, which every existing
    single-device pipeline in this codebase still relies on unchanged.
    """
    return {
        DEVICE_IDENTIFIER_SMART_POD_LEFT: LEFT_SMART_POD_DEVICE_ID,
        DEVICE_IDENTIFIER_SMART_POD_RIGHT: RIGHT_SMART_POD_DEVICE_ID,
        DEVICE_IDENTIFIER_EMG_BAND_LEFT: LEFT_EMG_BAND_DEVICE_ID,
        DEVICE_IDENTIFIER_EMG_BAND_RIGHT: RIGHT_EMG_BAND_DEVICE_ID,
    }


def build_production_group_configs(
    available_device_ids: Iterable[str],
) -> List[SynchronizationGroupConfig]:
    """
    Build whichever of the two bilateral SynchronizationGroupConfigs
    (left/right) are actually viable given `available_device_ids` — the
    concrete graceful-degradation mechanism; see module docstring.

    Args:
        available_device_ids: The device_ids discovery found and the
            caller intends to connect to (typically
            discover_all_wearables()'s returned dict's keys).

    Returns:
        0, 1, or 2 SynchronizationGroupConfig entries. Empty only when
        neither LEFT_SMART_POD_DEVICE_ID nor RIGHT_SMART_POD_DEVICE_ID
        is present — callers building a real pipeline should treat that
        as fatal (see create_production_pipeline), but this function
        itself never raises; it is a pure, total function of its input.
    """
    available = set(available_device_ids)
    groups: List[SynchronizationGroupConfig] = []

    if LEFT_SMART_POD_DEVICE_ID in available:
        groups.append(
            SynchronizationGroupConfig(
                group_id=LEFT_GROUP_ID,
                primary_motion_device_id=LEFT_SMART_POD_DEVICE_ID,
                emg_device_id=(
                    LEFT_EMG_BAND_DEVICE_ID if LEFT_EMG_BAND_DEVICE_ID in available else None
                ),
            )
        )
    elif LEFT_EMG_BAND_DEVICE_ID in available:
        logger.warning(
            "production_pipeline.orphaned_emg_band",
            extra={"device_id": LEFT_EMG_BAND_DEVICE_ID, "reason": "no left Smart Pod present"},
        )

    if RIGHT_SMART_POD_DEVICE_ID in available:
        groups.append(
            SynchronizationGroupConfig(
                group_id=RIGHT_GROUP_ID,
                primary_motion_device_id=RIGHT_SMART_POD_DEVICE_ID,
                emg_device_id=(
                    RIGHT_EMG_BAND_DEVICE_ID if RIGHT_EMG_BAND_DEVICE_ID in available else None
                ),
            )
        )
    elif RIGHT_EMG_BAND_DEVICE_ID in available:
        logger.warning(
            "production_pipeline.orphaned_emg_band",
            extra={"device_id": RIGHT_EMG_BAND_DEVICE_ID, "reason": "no right Smart Pod present"},
        )

    return groups


def _build_synchronization_through_publisher(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    available_device_ids: Iterable[str],
    id_factory: Optional[Callable[[], str]] = None,
    clock: Optional[Callable[[], datetime]] = None,
) -> ValidatedPacketConsumer:
    groups = build_production_group_configs(available_device_ids)
    if not groups:
        raise ValueError(
            "No usable synchronization groups: at least one Smart Pod "
            "(left or right) must be present. See build_production_group_configs."
        )

    publisher_kwargs = {}
    if id_factory is not None:
        publisher_kwargs["id_factory"] = id_factory
    if clock is not None:
        publisher_kwargs["clock"] = clock
    publisher = Publisher(context=context, on_published=on_published, **publisher_kwargs)

    aggregator = FeatureSetAggregator(
        group_ids=[group.group_id for group in groups],
        on_aggregated=publisher.handle,
    )
    feature_validator = FeatureValidator(
        rules=default_validation_rules(group_configs=groups),
        on_validated=aggregator.handle,
    )
    extractor = Extractor(
        feature_modules=default_feature_modules(),
        on_extracted=feature_validator.handle,
    )
    windower = Windower(
        window_specifications=default_window_specifications(),
        on_window=extractor.handle,
    )
    filterer = Filterer(
        filter_factory=default_signal_filter_factories(),
        on_filtered=windower.handle,
    )
    calibrator = Calibrator(
        calibration_functions=default_calibration_functions(),
        on_calibrated=filterer.handle,
    )
    synchronizer = Synchronizer(groups=groups, on_synchronized=calibrator.handle)
    return drop_heartbeat_packets(synchronizer.handle)


def build_production_validator(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    available_device_ids: Iterable[str],
    *,
    id_factory: Optional[Callable[[], str]] = None,
    clock: Optional[Callable[[], datetime]] = None,
) -> PacketValidator:
    """
    Compose the complete existing ETL flow — Packet Validation through
    Publisher — for whichever of the 4 production devices are present
    in `available_device_ids`.

    No BLE involved: suitable for feeding a synthetic or
    FakeBLETransport-sourced multi-device packet stream directly; see
    tests/etl/test_production_pipeline.py. Uses a laterality-aware
    VDPPv1Decoder (production_device_identifier_mapping()), unlike every
    prior single/dual-device pipeline's default (collapsed) decoder.

    Args:
        context: This session's static player/session/hardware
            identity. Required — never fabricated by this module.
        on_published: Called with each RawFeatureVector Publisher
            emits.
        available_device_ids: Which of the 4 canonical device_ids
            (LEFT_SMART_POD_DEVICE_ID etc., from receiver.discovery)
            this validator should route packets for.
    """
    sync_entry_point = _build_synchronization_through_publisher(
        context, on_published, available_device_ids, id_factory=id_factory, clock=clock
    )
    decoder = VDPPv1Decoder(device_identifier_to_device_id=production_device_identifier_mapping())
    return PacketValidator(
        decoders={
            (PROTOCOL_VERSION, PACKET_TYPE_SENSOR_DATA): decoder,
            (PROTOCOL_VERSION, PACKET_TYPE_HEARTBEAT): decoder,
        },
        on_validated=sync_entry_point,
    )


@dataclass
class ProductionPipelineHandle:
    """Everything a caller needs to run and later stop the production
    multi-device pipeline."""

    receiver: BLEReceiver
    validator: PacketValidator
    connected_device_ids: FrozenSet[str]


async def create_production_pipeline(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    *,
    scan_timeout_seconds: float = 10.0,
    id_factory: Optional[Callable[[], str]] = None,
    clock: Optional[Callable[[], datetime]] = None,
    devices: Mapping[str, str | BLEDevice] | None = None,
) -> ProductionPipelineHandle:
    """
    Discover whatever subset of the 4 production wearables is currently
    advertising, connect to all of them through one VikzarWearableTransport,
    and stream through the complete existing ETL flow to on_published.

    This is the single entry point that makes "the same implementation
    must also work automatically with fewer connected devices" true: it
    always discovers first, then builds exactly the transport/group
    configuration the discovered set supports — there is no
    topology-specific code path to choose between.

    Args:
        context: See build_production_validator.
        on_published: Called with each RawFeatureVector Publisher emits.
        scan_timeout_seconds: How long discover_all_wearables() scans
            before proceeding with whatever it found.
        id_factory: Passed straight through to Publisher's own
            constructor parameter of the same name.
        clock: Passed straight through to Publisher's own constructor
            parameter of the same name.

    Returns:
        A ProductionPipelineHandle. `connected_device_ids` reports
        exactly which devices this call ended up connected to — the
        caller-visible evidence of which degradation topology is
        actually active this session.

    Raises:
        BLEDeviceNotFoundError: Neither a left nor a right Smart Pod was
            found — no viable synchronization group is possible at all
            (see build_production_group_configs).
        BLEConnectionError: A discovered device failed to connect after
            exhausting all configured retry attempts.
    """
    discovered = (
        dict(devices) if devices is not None
        else await discover_all_wearables(scan_timeout_seconds=scan_timeout_seconds)
    )

    if LEFT_SMART_POD_DEVICE_ID not in discovered and RIGHT_SMART_POD_DEVICE_ID not in discovered:
        raise BLEDeviceNotFoundError("left_smart_pod_or_right_smart_pod")

    batched_device_ids = frozenset(
        device_id
        for device_id in discovered
        if device_id in (LEFT_EMG_BAND_DEVICE_ID, RIGHT_EMG_BAND_DEVICE_ID)
    )
    transport = VikzarWearableTransport(
        address_by_device_id=discovered,
        batched_device_ids=batched_device_ids,
    )
    validator = build_production_validator(
        context, on_published, discovered.keys(), id_factory=id_factory, clock=clock
    )
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    try:
        await receiver.start(discovered)
    except (Exception, asyncio.CancelledError):
        await receiver.stop()
        raise
    logger.info(
        "production_pipeline.streaming",
        extra={"connected_device_ids": sorted(discovered.keys())},
    )

    return ProductionPipelineHandle(
        receiver=receiver,
        validator=validator,
        connected_device_ids=frozenset(discovered.keys()),
    )
