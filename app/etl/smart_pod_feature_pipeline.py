"""
Composed ETL pipeline for a single Vikzar Smart Pod, from Packet
Validation through Feature Extraction.

Extends app.etl.smart_pod_receiver (which wires BLE discovery/transport
through PacketValidator, stopping at ValidatedPacket) one step further:
composes every remaining existing ETL stage — Synchronization,
Calibration, Filtering, Windowing, Feature Extraction — using ONLY
their existing, unmodified classes and default registries (Synchronizer,
default_calibration_functions, default_signal_filter_factories,
default_window_specifications, default_feature_modules). No stage's own
code is changed; this module only chains their already-documented entry
points (`X.handle` -> next stage's constructor `on_...` callback)
exactly as each stage's own docstring already says it should be wired
(e.g. Calibrator.handle(): "the entry point wired as Synchronizer's
on_synchronized callback"). Feature Validation (stage 8) and Publisher
(stage 9, which crosses into RawFeatureVector/the AI boundary) are not
wired here — see this module's "what remains" notes wherever it is
documented for the caller (e.g. scripts/run_smart_pod_feature_pipeline.py).

Session shape assumed here: a single synchronization group with only a
primary_motion device (one Smart Pod) and no EMG device — the Match Mode
shape, i.e. SynchronizationGroupConfig(emg_device_id=None). This is the
only real, currently-possible session shape: EMG Band firmware does not
exist yet (see vdpp.py's module docstring), so there is no real second
device to configure as this group's emg_device_id. Every stage below
already supports a two-device group without modification — only this
module's own group configuration would need to change once EMG Band
firmware exists.

HEARTBEAT packets are deliberately filtered out before Synchronization
(see drop_heartbeat_packets below) rather than passed through — see
its docstring for why. This means battery/temperature telemetry
currently has no consumer anywhere in this pipeline; it is decoded
correctly by VDPPv1Decoder but then discarded at this boundary. Building
a device-health/monitoring consumption path for it is out of scope here
(this module's job is feeding biomechanical SENSOR_DATA through to
FeatureVectors, not device telemetry) and remains a real, open gap.

Known gap this module does not resolve: VDPPv1Decoder (vdpp.py) emits
adxl372_x/y/z (Smart Pod v1.1) and raw_emg_ref (EMG Band) raw channels
that have no entry in Calibration's default_calibration_functions() or
Filtering's default_signal_filter_factories() — both existing,
unmodified registries, keyed by channel name. Calibrator and Filterer
already degrade gracefully for an unrecognized channel (log a warning,
drop it — see their own docstrings), so the pipeline does not break,
but these channels never reach Feature Extraction; no motion/pressure/
muscle feature is ever computed from them. Extending those two
registries to cover the new channels is a Calibration/Filtering-owned
decision (real scale/offset/alpha values, not invented ones) this
module does not make unilaterally — see FSR402DevelopmentCalibration's
own precedent for how that kind of decision gets made once real
characterization data exists.
"""

from __future__ import annotations

from typing import List

from app.config import etl_config
from app.etl.calibration import Calibrator, default_calibration_functions
from app.etl.feature_extraction import (
    Extractor,
    ExtractedFeatureSetConsumer,
    default_feature_modules,
)
from app.etl.filtering import Filterer, default_signal_filter_factories
from app.etl.synchronization import SynchronizationGroupConfig, Synchronizer
from app.etl.validation import PacketValidator, ValidatedPacket, ValidatedPacketConsumer
from app.etl.validation.vdpp import PACKET_TYPE_HEARTBEAT
from app.etl.windowing import Windower, default_window_specifications

from .smart_pod_receiver import SmartPodReceiverHandle, build_smart_pod_validator, create_smart_pod_receiver

SMART_POD_ONLY_GROUP_ID = "smart_pod_only"
"""Synchronization group_id for the single-Smart-Pod, no-EMG session
shape this module wires up. An opaque, arbitrary label — Synchronizer
never branches on its value (see SynchronizationGroupConfig's own
docstring)."""


def smart_pod_only_group_configs() -> List[SynchronizationGroupConfig]:
    """
    The single-group, no-EMG SynchronizationGroupConfig list this
    module wires Synchronizer with.

    Exposed as its own function (not just inlined into
    _build_synchronization_through_extraction) so
    app.etl.smart_pod_publisher_pipeline can construct
    FeatureValidator's default_validation_rules(group_configs=...) with
    the *exact same* group configuration Synchronizer uses — required
    for ExpectedDomainPresenceRule to correctly treat this session's
    absent "muscle" domain as expected (no EMG configured) rather than
    a concerning absence.
    """
    return [
        SynchronizationGroupConfig(
            group_id=SMART_POD_ONLY_GROUP_ID,
            primary_motion_device_id=etl_config.SMART_POD_DEVICE_ID,
            emg_device_id=None,
        )
    ]


def drop_heartbeat_packets(on_validated_packet: ValidatedPacketConsumer) -> ValidatedPacketConsumer:
    """
    Wrap a ValidatedPacketConsumer to filter out HEARTBEAT packets
    before they reach it.

    Why this exists: Synchronizer "dispatches each ValidatedPacket to
    its synchronization group by device_id" (its own module docstring)
    — it has no notion of packet_type at all. Left unfiltered, a
    HEARTBEAT packet from the Smart Pod would be treated exactly like a
    SENSOR_DATA "primary_motion" reading, because both share
    device_id="smart_pod". Its raw_channels (battery_percentage,
    battery_millivolts, board_temperature_c) have no entry in
    Calibration's or Filtering's existing channel registries, so
    Calibrator/Filterer would already reduce it to an empty reading —
    but the packet would still occupy a synchronization-timeline slot
    and participate in ReferenceTimestampResolver's per-device
    clock-offset tracking (also keyed by device_id, not packet_type;
    see timestamp.py). That resolver's own docstring describes exactly
    one packet stream per device_id — an interleaved Heartbeat/Stream
    arrival order it was not designed to distinguish could, in
    principle, be misread as a device clock reset (the same code path
    that handles a real reboot). Filtering HEARTBEAT out here avoids
    that risk entirely without changing Synchronizer, Calibrator, or
    ReferenceTimestampResolver — none of which need to know packet_type
    exists, and none of which are modified by this module.
    """

    def _handle(packet: ValidatedPacket) -> None:
        if packet.packet_type == PACKET_TYPE_HEARTBEAT:
            return
        on_validated_packet(packet)

    return _handle


def _build_synchronization_through_extraction(
    on_extracted_feature_set: ExtractedFeatureSetConsumer,
) -> ValidatedPacketConsumer:
    """
    Compose Synchronization through Feature Extraction and return
    Synchronizer.handle (HEARTBEAT-filtered) — a ValidatedPacketConsumer,
    the exact shape both build_smart_pod_validator's on_validated
    parameter and create_smart_pod_receiver's on_validated_packet
    parameter already expect. Shared by both public functions below so
    the stage-chaining logic exists in exactly one place.
    """
    extractor = Extractor(
        feature_modules=default_feature_modules(),
        on_extracted=on_extracted_feature_set,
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
    synchronizer = Synchronizer(
        groups=smart_pod_only_group_configs(),
        on_synchronized=calibrator.handle,
    )
    return drop_heartbeat_packets(synchronizer.handle)


def build_smart_pod_feature_extraction_pipeline(
    on_extracted_feature_set: ExtractedFeatureSetConsumer,
) -> PacketValidator:
    """
    Compose the complete existing ETL flow — Packet Validation through
    Feature Extraction — for a single Smart Pod, no EMG Band.

    No BLE involved: the returned PacketValidator's .handle is a
    RawPacket -> None entry point, the same one
    app.etl.smart_pod_receiver.build_smart_pod_validator already
    produces (reused unmodified) — this function only extends what it's
    wired to. Suitable for feeding a synthetic or FakeBLETransport-
    sourced packet stream directly, without discovering or connecting
    to real hardware; see tests/etl/test_smart_pod_feature_pipeline.py.

    Args:
        on_extracted_feature_set: Called with each ExtractedFeatureSet
            Feature Extraction emits. Feature Validation (stage 8) and
            Publisher (stage 9) are not wired here — see this module's
            docstring.
    """
    return build_smart_pod_validator(_build_synchronization_through_extraction(on_extracted_feature_set))


async def create_smart_pod_feature_pipeline(
    on_extracted_feature_set: ExtractedFeatureSetConsumer,
    *,
    scan_timeout_seconds: float = 10.0,
) -> SmartPodReceiverHandle:
    """
    Discover, connect to, and stream a single real Smart Pod's data
    through the complete existing ETL flow — Packet Validation through
    Feature Extraction — emitting each ExtractedFeatureSet to
    on_extracted_feature_set.

    Reuses app.etl.smart_pod_receiver.create_smart_pod_receiver
    unmodified: that function's on_validated_packet parameter is
    exactly the ValidatedPacketConsumer shape
    _build_synchronization_through_extraction already produces, so this
    function only needs to build that chain and hand its entry point
    straight through — the same "discover Smart Pod, subscribe to
    Sensor Data and Heartbeat, connect, validate, decode" behavior
    already built and tested for create_smart_pod_receiver is reused
    as-is, not reimplemented.

    Args, Returns, Raises: see create_smart_pod_receiver — identical,
    except ValidatedPacket now flows all the way through to
    ExtractedFeatureSet before reaching the caller.
    """
    return await create_smart_pod_receiver(
        _build_synchronization_through_extraction(on_extracted_feature_set),
        scan_timeout_seconds=scan_timeout_seconds,
    )
