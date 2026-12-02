"""
Composed ETL pipeline for one Smart Pod AND one EMG Band streaming
simultaneously from the same player, from Packet Validation through
Publisher.

Extends the single-device pipelines (smart_pod_feature_pipeline.py,
smart_pod_publisher_pipeline.py) to the bilateral-shape synchronization
group those modules deliberately did NOT configure (SynchronizationGroupConfig
with emg_device_id set) — this is the first module in this codebase's
laptop-integration layer to actually exercise GroupSynchronizer's
`requires_emg=True` path against a real EMG device, since EMG Band
firmware did not exist until this phase. Every ETL stage used here
(Synchronizer, Calibrator, Filterer, Windower, Extractor,
FeatureValidator, FeatureSetAggregator, Publisher) is reused completely
unmodified, via the same default_* registries every other pipeline
module in this codebase uses — see smart_pod_publisher_pipeline.py's
module docstring for the precedent this mirrors
(tests/etl/publisher/test_integration_full_pipeline.py's bilateral
composition, promoted to production code, here specialized for one real
Smart Pod + one real EMG Band rather than two Smart Pods).

Transport: VikzarWearableTransport (not VikzarSmartPodTransport, which
only supports one non-batching profile) connects to both device_ids
through one instance, with EMG_BAND_DEVICE_ID marked as batched — see
vikzar_wearable_transport.py and vdpp_packet_splitter.py for why the EMG
Band's firmware-side packet batching needs transport-layer splitting
before Packet Validation ever sees a packet.

HEARTBEAT packets from EITHER device are filtered out before
Synchronization by the same drop_heartbeat_packets() helper
smart_pod_feature_pipeline.py already defines and documents — it
filters by packet_type alone, so it applies uniformly regardless of
which device_id a HEARTBEAT came from; reused unmodified here.

Known gaps this module does not resolve (inherited from the modules it
composes, restated here since this is the first pipeline where they can
actually both fire in the same session):
- adxl372_x/y/z (Smart Pod) and raw_emg_ref (EMG Band, always 0 — no
  third physical channel on this hardware, see
  vdpp_encoder_build_emg_band_sensor_data()'s firmware-side comment)
  still have no entry in Calibration's/Filtering's default registries —
  see smart_pod_feature_pipeline.py's module docstring for the full
  explanation, unchanged here.
- Player/session identity (PlayerSessionContext) is still entirely
  caller-supplied, never derived from either device's packet stream —
  see smart_pod_publisher_pipeline.py's module docstring.
"""

from __future__ import annotations

import uuid
from datetime import datetime, timezone
from typing import Callable, Dict, List, Optional

from app.config import etl_config
from app.etl.aggregation import FeatureSetAggregator
from app.etl.calibration import Calibrator, default_calibration_functions
from app.etl.feature_extraction import Extractor, default_feature_modules
from app.etl.feature_validation import FeatureValidator, default_validation_rules
from app.etl.filtering import Filterer, default_signal_filter_factories
from app.etl.publisher import PlayerSessionContext, Publisher, RawFeatureVectorConsumer
from app.etl.receiver import BLEReceiver
from app.etl.synchronization import SynchronizationGroupConfig, Synchronizer
from app.etl.validation import PacketValidator, ValidatedPacketConsumer
from app.etl.windowing import Windower, default_window_specifications

from .receiver.discovery import discover_emg_band_address, discover_smart_pod_address
from .receiver.vikzar_wearable_transport import VikzarWearableTransport
from .smart_pod_feature_pipeline import drop_heartbeat_packets
from .smart_pod_receiver import SmartPodReceiverHandle, build_smart_pod_validator

SMART_POD_AND_EMG_BAND_GROUP_ID = "smart_pod_and_emg_band"
"""Synchronization group_id for the bilateral (one Smart Pod + one EMG
Band, same player) session shape this module wires up. An opaque,
arbitrary label — Synchronizer never branches on its value (see
SynchronizationGroupConfig's own docstring)."""


def smart_pod_and_emg_band_group_configs() -> List[SynchronizationGroupConfig]:
    """
    The single-group, WITH-EMG SynchronizationGroupConfig list this
    module wires Synchronizer with — the bilateral counterpart to
    smart_pod_feature_pipeline.smart_pod_only_group_configs().
    """
    return [
        SynchronizationGroupConfig(
            group_id=SMART_POD_AND_EMG_BAND_GROUP_ID,
            primary_motion_device_id=etl_config.SMART_POD_DEVICE_ID,
            emg_device_id=etl_config.EMG_BAND_DEVICE_ID,
        )
    ]


def _build_synchronization_through_publisher(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    id_factory: Callable[[], str] = lambda: str(uuid.uuid4()),
    clock: Callable[[], datetime] = lambda: datetime.now(timezone.utc),
) -> ValidatedPacketConsumer:
    """
    id_factory/clock default to exactly Publisher's own defaults
    (duplicated here, not imported, since they're constructor defaults
    not exported symbols — same approach as
    smart_pod_publisher_pipeline.py's identical helper) and are only
    worth overriding for deterministic tests.
    """
    groups = smart_pod_and_emg_band_group_configs()

    publisher = Publisher(
        context=context, on_published=on_published, id_factory=id_factory, clock=clock
    )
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


def build_smart_pod_and_emg_band_publisher_pipeline(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    *,
    id_factory: Optional[Callable[[], str]] = None,
    clock: Optional[Callable[[], datetime]] = None,
) -> PacketValidator:
    """
    Compose the complete existing ETL flow — Packet Validation through
    Publisher — for one Smart Pod and one EMG Band, same player, bilateral
    (requires_emg=True) synchronization group.

    No BLE involved: the returned PacketValidator's .handle is a
    RawPacket -> None entry point, the same shape
    app.etl.smart_pod_receiver.build_smart_pod_validator already
    produces (reused unmodified). Suitable for feeding a synthetic or
    FakeBLETransport-sourced packet stream from both device_ids
    directly, without discovering or connecting to real hardware; see
    tests/etl/test_smart_pod_and_emg_band_publisher_pipeline.py.

    Args:
        context: This session's static player/session/hardware
            identity. Required — never fabricated by this module.
        on_published: Called with each RawFeatureVector Publisher
            emits.
        id_factory: Passed straight through to Publisher's own
            constructor parameter of the same name. Overridable for
            deterministic tests.
        clock: Passed straight through to Publisher's own constructor
            parameter of the same name. Overridable for deterministic
            tests.
    """
    kwargs = {}
    if id_factory is not None:
        kwargs["id_factory"] = id_factory
    if clock is not None:
        kwargs["clock"] = clock
    return build_smart_pod_validator(
        _build_synchronization_through_publisher(context, on_published, **kwargs)
    )


async def create_smart_pod_and_emg_band_publisher_pipeline(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    *,
    scan_timeout_seconds: float = 10.0,
    id_factory: Optional[Callable[[], str]] = None,
    clock: Optional[Callable[[], datetime]] = None,
) -> SmartPodReceiverHandle:
    """
    Discover, connect to, and stream one real Smart Pod AND one real EMG
    Band through the complete existing ETL flow — Packet Validation
    through Publisher — emitting each RawFeatureVector to on_published.

    Unlike create_smart_pod_publisher_pipeline (which reuses
    create_smart_pod_receiver, itself built around a single-device
    VikzarSmartPodTransport), this function builds its own
    VikzarWearableTransport directly: it needs to connect to TWO
    device_ids through one transport instance, with only the EMG Band's
    device_id marked as batched (see vikzar_wearable_transport.py) — a
    shape create_smart_pod_receiver's single-device signature doesn't
    have room for. The discover -> construct transport -> BLEReceiver
    -> start() sequence below is otherwise the same pattern
    create_smart_pod_receiver already established, just for two devices
    instead of one.

    Args:
        context: See build_smart_pod_and_emg_band_publisher_pipeline.
        on_published: Called with each RawFeatureVector Publisher emits.
        scan_timeout_seconds: Maximum time to spend discovering EACH
            device before giving up (applied independently per device,
            not as one combined budget).
        id_factory: Passed straight through to Publisher's own
            constructor parameter of the same name.
        clock: Passed straight through to Publisher's own constructor
            parameter of the same name.

    Returns:
        A SmartPodReceiverHandle (same shape used by the single-device
        pipelines — `address` here is the Smart Pod's address; the EMG
        Band's address is only reachable via the receiver's own
        internal state, not a separate return field, since neither
        single-device pipeline needed more than one address either).

    Raises:
        BLEDeviceNotFoundError: Either device's advertisement was not
            seen within scan_timeout_seconds.
        BLEConnectionError: Either device failed to connect after
            exhausting all configured retry attempts.
    """
    smart_pod_device_id = etl_config.SMART_POD_DEVICE_ID
    emg_band_device_id = etl_config.EMG_BAND_DEVICE_ID

    smart_pod_address = await discover_smart_pod_address(
        device_id=smart_pod_device_id, scan_timeout_seconds=scan_timeout_seconds
    )
    emg_band_address = await discover_emg_band_address(
        device_id=emg_band_device_id, scan_timeout_seconds=scan_timeout_seconds
    )

    address_by_device_id: Dict[str, str] = {
        smart_pod_device_id: smart_pod_address,
        emg_band_device_id: emg_band_address,
    }
    transport = VikzarWearableTransport(
        address_by_device_id=address_by_device_id,
        batched_device_ids=frozenset({emg_band_device_id}),
    )

    validator = build_smart_pod_and_emg_band_publisher_pipeline(
        context, on_published, id_factory=id_factory, clock=clock
    )
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([smart_pod_device_id, emg_band_device_id])
    return SmartPodReceiverHandle(receiver=receiver, validator=validator, address=smart_pod_address)
