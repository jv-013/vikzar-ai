"""
Composed ETL pipeline for a single Vikzar Smart Pod, from Packet
Validation through Publisher — the full ETL -> AI boundary crossing.

Extends app.etl.smart_pod_feature_pipeline (which stops at
ExtractedFeatureSet) the rest of the way — Feature Validation,
Aggregation, and Publisher — using ONLY their existing, unmodified
classes and default registries (FeatureValidator +
default_validation_rules, FeatureSetAggregator, Publisher). This
mirrors the exact composition already demonstrated in
tests/etl/publisher/test_integration_full_pipeline.py ("Synchronizer ->
Calibrator -> Filterer -> Windower -> Extractor -> FeatureValidator ->
FeatureSetAggregator -> Publisher, using every real, frozen upstream
module"); this module is that same wiring pattern, promoted to
production code and specialized for the single-Smart-Pod session shape
already established in smart_pod_feature_pipeline.py
(smart_pod_only_group_configs(): one group, no EMG device).

RawFeatureVector's shape is not redesigned or extended here — every
field this module's Publisher instance populates is exactly what
Publisher already knows how to populate from a caller-supplied
PlayerSessionContext plus whatever ETL produced. What follows is a
precise accounting of what does, and does not, survive from a raw VDPP
packet through to the published RawFeatureVector — several fields a
naive reading of "preserve device identity/sequence numbers/timestamps
through the Publisher" might expect do NOT exist on this contract, by
design, well before this integration phase (verified, not just
asserted, in tests/etl/test_smart_pod_publisher_pipeline.py):

- sequence_number and per-packet device_timestamp_ms: ValidatedPacket
  carries both, but Window/ExtractedFeatureSet only ever carry a
  window's aggregate statistics (peak/mean/rms/...) plus a per-domain
  sample_count (Decision 029) — never a per-packet value or per-packet
  sequence_number. Neither field exists anywhere on ExtractedFeatureSet,
  ValidatedFeatureSet, GroupFeatureSet, or RawFeatureVector. This is a
  fact of the already-frozen ExtractedFeatureSet contract, not
  something this phase introduces, and not something closeable without
  redesigning it upstream (out of scope: "do not redesign the
  FeatureVector contract").
- RawFeatureVector.timestamp: Publisher's own clock() call — the
  wall-clock instant Publisher.handle() ran, not a value derived from
  any sensor timestamp. GroupFeatureSet.window_start/window_end are the
  fields that actually trace back to device time, via
  reference_timestamp (see app/etl/synchronization/timestamp.py).
- device identity: there is no `device_id` field anywhere in
  RawFeatureVector or GroupFeatureSet. The mechanism the architecture
  actually provides is `group_id` (the RawFeatureVector.groups dict
  key), preserved unchanged from Synchronizer's own
  SynchronizationGroupConfig.group_id all the way through every stage
  (Decision 022's group_id preservation contract) to become a
  RawFeatureVector.groups key. In this module's single-Smart-Pod
  session, group_id=SMART_POD_ONLY_GROUP_ID (see
  smart_pod_feature_pipeline.py) IS the device-identity signal the
  architecture carries.
- HardwareProvenance.protocol_version: a caller-supplied STRING on
  PlayerSessionContext, static for the whole session — not read from
  any individual ValidatedPacket.protocol_version (an int, decoded per
  packet by VDPPv1Decoder). Nothing threads the wire-observed protocol
  version number through to this field; the caller must supply a value
  matching what they know their device stream is running.
- player/session metadata (Player, Session): entirely supplied via the
  caller's PlayerSessionContext at construction, not derived from the
  packet stream at all — player and session identity do not exist
  anywhere in VDPP. This module requires the caller to supply a real
  PlayerSessionContext; it never fabricates one (see
  create_smart_pod_publisher_pipeline's required `context` argument —
  there is no default).
"""

from __future__ import annotations

import uuid
from datetime import datetime, timezone
from typing import Callable, Optional

from app.etl.aggregation import FeatureSetAggregator
from app.etl.calibration import Calibrator, default_calibration_functions
from app.etl.feature_extraction import Extractor, default_feature_modules
from app.etl.feature_validation import FeatureValidator, default_validation_rules
from app.etl.filtering import Filterer, default_signal_filter_factories
from app.etl.publisher import PlayerSessionContext, Publisher, RawFeatureVectorConsumer
from app.etl.synchronization import Synchronizer
from app.etl.validation import PacketValidator, ValidatedPacketConsumer
from app.etl.windowing import Windower, default_window_specifications

from .smart_pod_feature_pipeline import drop_heartbeat_packets, smart_pod_only_group_configs
from .smart_pod_receiver import SmartPodReceiverHandle, build_smart_pod_validator, create_smart_pod_receiver


def _build_synchronization_through_publisher(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    id_factory: Callable[[], str] = lambda: str(uuid.uuid4()),
    clock: Callable[[], datetime] = lambda: datetime.now(timezone.utc),
) -> ValidatedPacketConsumer:
    """
    Compose Synchronization through Publisher and return
    Synchronizer.handle (HEARTBEAT-filtered) — a ValidatedPacketConsumer,
    the exact shape both build_smart_pod_validator's on_validated
    parameter and create_smart_pod_receiver's on_validated_packet
    parameter already expect. Shared by both public functions below so
    the stage-chaining logic exists in exactly one place.

    id_factory/clock default to exactly Publisher's own defaults
    (duplicated here, not imported, since they're constructor defaults
    not exported symbols) and are only worth overriding for
    deterministic tests — see tests/etl/test_smart_pod_publisher_pipeline.py.
    """
    groups = smart_pod_only_group_configs()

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


def build_smart_pod_publisher_pipeline(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    *,
    id_factory: Optional[Callable[[], str]] = None,
    clock: Optional[Callable[[], datetime]] = None,
) -> PacketValidator:
    """
    Compose the complete existing ETL flow — Packet Validation through
    Publisher — for a single Smart Pod, no EMG Band.

    No BLE involved: the returned PacketValidator's .handle is a
    RawPacket -> None entry point, the same one
    app.etl.smart_pod_receiver.build_smart_pod_validator already
    produces (reused unmodified) — this function only extends what it's
    wired to. Suitable for feeding a synthetic or FakeBLETransport-
    sourced packet stream directly, without discovering or connecting
    to real hardware; see tests/etl/test_smart_pod_publisher_pipeline.py.

    Args:
        context: This session's static player/session/hardware
            identity. Required — never fabricated by this module. See
            this module's docstring for exactly which RawFeatureVector
            fields come from here versus from the packet stream itself.
        on_published: Called with each RawFeatureVector Publisher
            emits.
        id_factory: Passed straight through to Publisher's own
            constructor parameter of the same name. Overridable for
            deterministic tests; defaults to Publisher's own default
            (a fresh uuid4 per publish) when omitted.
        clock: Passed straight through to Publisher's own constructor
            parameter of the same name. Overridable for deterministic
            tests; defaults to Publisher's own default (wall-clock
            `datetime.now(timezone.utc)`) when omitted.
    """
    kwargs = {}
    if id_factory is not None:
        kwargs["id_factory"] = id_factory
    if clock is not None:
        kwargs["clock"] = clock
    return build_smart_pod_validator(
        _build_synchronization_through_publisher(context, on_published, **kwargs)
    )


async def create_smart_pod_publisher_pipeline(
    context: PlayerSessionContext,
    on_published: RawFeatureVectorConsumer,
    *,
    scan_timeout_seconds: float = 10.0,
    id_factory: Optional[Callable[[], str]] = None,
    clock: Optional[Callable[[], datetime]] = None,
) -> SmartPodReceiverHandle:
    """
    Discover, connect to, and stream a single real Smart Pod's data
    through the complete existing ETL flow — Packet Validation through
    Publisher — emitting each RawFeatureVector to on_published.

    Reuses app.etl.smart_pod_receiver.create_smart_pod_receiver
    unmodified: that function's on_validated_packet parameter is
    exactly the ValidatedPacketConsumer shape
    _build_synchronization_through_publisher already produces, so this
    function only needs to build that chain and hand its entry point
    straight through — the same "discover Smart Pod, subscribe to
    Sensor Data and Heartbeat, connect, validate, decode" behavior
    already built and tested for create_smart_pod_receiver is reused
    as-is, not reimplemented.

    Args, Returns, Raises: see create_smart_pod_receiver — identical,
    except ValidatedPacket now flows all the way through to
    RawFeatureVector before reaching the caller. `context` is required;
    see build_smart_pod_publisher_pipeline's docstring for it and for
    `id_factory`/`clock`.
    """
    kwargs = {}
    if id_factory is not None:
        kwargs["id_factory"] = id_factory
    if clock is not None:
        kwargs["clock"] = clock
    return await create_smart_pod_receiver(
        _build_synchronization_through_publisher(context, on_published, **kwargs),
        scan_timeout_seconds=scan_timeout_seconds,
    )
