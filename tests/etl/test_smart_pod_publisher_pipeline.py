"""Integration tests: Packet Validation -> ... -> Feature Extraction ->
Feature Validation -> Aggregation -> Publisher, composed via
app.etl.smart_pod_publisher_pipeline.build_smart_pod_publisher_pipeline
for the real VDPP v1.x protocol, producing real RawFeatureVector
instances.

Uses BLEReceiver and FakeBLETransport exactly as frozen, and reuses
tests/etl/publisher/helpers.py's make_player_session_context — the
already-established PlayerSessionContext test fixture — rather than
inventing a new one. Every ETL stage from Synchronization onward is
used completely unmodified; only
app.etl.smart_pod_publisher_pipeline's composition is under test here.

The packet stream is the same synthetic-but-structurally-realistic
generator as tests/etl/test_smart_pod_feature_pipeline.py (100Hz
spacing, monotonic sequence numbers/timestamps, non-degenerate varying
channel values) — duplicated here rather than imported, matching this
test suite's existing precedent (see vdpp_helpers.py's own docstring)
of small, self-contained per-file test fixtures over cross-file
coupling.
"""

from __future__ import annotations

import math
from datetime import datetime, timezone

import pytest

from app.config import etl_config
from app.etl.receiver import BLEReceiver, FakeBLETransport
from app.etl.smart_pod_feature_pipeline import SMART_POD_ONLY_GROUP_ID
from app.etl.smart_pod_publisher_pipeline import build_smart_pod_publisher_pipeline
from app.schemas.domain_biomarkers import DomainBiomarkers
from app.schemas.group_feature_set import GroupFeatureSet
from app.schemas.raw_feature_vector import RawFeatureVector

from .publisher.helpers import make_player_session_context
from .validation.vdpp_helpers import encode_smart_pod_packet_v1_1

SMART_POD = etl_config.SMART_POD_DEVICE_ID
_SAMPLE_INTERVAL_MS = int(etl_config.NOMINAL_SAMPLE_INTERVAL_MS)


def _smart_pod_v1_1_stream(count: int, *, start_sequence: int = 0, start_timestamp_ms: int = 0):
    """Synthetic but non-degenerate Smart Pod v1.1 SENSOR_DATA payloads,
    spaced at the nominal 100Hz sample interval. See module docstring."""
    payloads = []
    for i in range(count):
        accel_x = int(1000 + 800 * math.sin(2 * math.pi * i / 15))
        accel_y = int(50 * math.sin(2 * math.pi * i / 7))
        accel_z = 16384
        gyro_x = int(200 * math.sin(2 * math.pi * i / 11))
        gyro_y = int(100 * math.cos(2 * math.pi * i / 13))
        gyro_z = int(50 * math.sin(2 * math.pi * i / 9))
        fsr_1 = int(2000 + 1500 * max(0.0, math.sin(2 * math.pi * i / 30)))
        fsr_2 = int(1800 + 1200 * max(0.0, math.sin(2 * math.pi * i / 30 + 0.3)))
        fsr_3 = int(1600 + 1000 * max(0.0, math.sin(2 * math.pi * i / 30 + 0.6)))
        adxl_x = int(300 * math.sin(2 * math.pi * i / 5))
        adxl_y = int(200 * math.cos(2 * math.pi * i / 5))
        adxl_z = int(100 * math.sin(2 * math.pi * i / 3))
        payloads.append(
            encode_smart_pod_packet_v1_1(
                values=(
                    accel_x, accel_y, accel_z,
                    gyro_x, gyro_y, gyro_z,
                    fsr_1, fsr_2, fsr_3,
                    adxl_x, adxl_y, adxl_z,
                ),
                sequence_number=start_sequence + i,
                device_timestamp_ms=start_timestamp_ms + i * _SAMPLE_INTERVAL_MS,
            )
        )
    return payloads


async def _run_stream(payloads, **publisher_kwargs) -> list:
    """Feed a pre-built list of raw packet payloads through
    FakeBLETransport -> BLEReceiver -> the full publisher pipeline, and
    return every published RawFeatureVector."""
    published: list[RawFeatureVector] = []
    context = publisher_kwargs.pop("context", None) or make_player_session_context()
    validator = build_smart_pod_publisher_pipeline(context, published.append, **publisher_kwargs)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD])
    for payload in payloads:
        transport.emit(SMART_POD, payload)
    return published


@pytest.mark.asyncio
async def test_realistic_stream_produces_a_valid_raw_feature_vector() -> None:
    published = await _run_stream(_smart_pod_v1_1_stream(150))

    assert len(published) >= 1
    rfv = published[0]
    assert isinstance(rfv, RawFeatureVector)

    group = rfv.groups[SMART_POD_ONLY_GROUP_ID]
    assert isinstance(group, GroupFeatureSet)
    assert isinstance(group.motion, DomainBiomarkers)
    assert group.motion.biomarkers["cadence_per_minute"] > 0
    assert group.motion.quality["cadence_per_minute"].status.value == "valid"

    assert isinstance(group.pressure, DomainBiomarkers)
    # No EMG device configured this session (Match Mode shape).
    assert group.muscle is None


@pytest.mark.asyncio
async def test_group_id_is_the_device_identity_signal_carried_through() -> None:
    """RawFeatureVector/GroupFeatureSet have no device_id field at all —
    group_id (the RawFeatureVector.groups dict key) is the only
    device-identity signal the architecture carries end to end. Verify
    it is exactly the group_id this pipeline configured, not
    "smart_pod" (the logical device id) or anything else."""
    published = await _run_stream(_smart_pod_v1_1_stream(150))

    assert set(published[0].groups.keys()) == {SMART_POD_ONLY_GROUP_ID}


@pytest.mark.asyncio
async def test_window_timing_traces_back_to_device_timestamps() -> None:
    published = await _run_stream(_smart_pod_v1_1_stream(200))

    assert len(published) >= 2
    for rfv in published:
        group = rfv.groups[SMART_POD_ONLY_GROUP_ID]
        assert group.window_end - group.window_start == etl_config.WINDOW_DURATION_MS

    starts = [rfv.groups[SMART_POD_ONLY_GROUP_ID].window_start for rfv in published]
    deltas = [b - a for a, b in zip(starts, starts[1:])]
    assert all(delta == etl_config.WINDOW_STRIDE_MS for delta in deltas)


@pytest.mark.asyncio
async def test_player_session_and_hardware_metadata_preserved_exactly() -> None:
    context = make_player_session_context(
        firmware_revision="fw-smart-pod-1.1.0",
        hardware_revision="hw-smart-pod-v1",
        protocol_version="1",
        schema_version="1.0.0",
        source="vikzar_smart_pod_pipeline",
    )
    published = await _run_stream(_smart_pod_v1_1_stream(150), context=context)

    rfv = published[0]
    assert rfv.player.player_id == context.player.player_id
    assert rfv.player.age == context.player.age
    assert rfv.player.sex == context.player.sex
    assert rfv.player.dominant_leg == context.player.dominant_leg
    assert rfv.player.position == context.player.position
    assert rfv.session.session_id == context.session.session_id
    assert rfv.hardware.firmware_revision == "fw-smart-pod-1.1.0"
    assert rfv.hardware.hardware_revision == "hw-smart-pod-v1"
    assert rfv.hardware.protocol_version == "1"
    assert rfv.schema_version == "1.0.0"
    assert rfv.source == "vikzar_smart_pod_pipeline"


@pytest.mark.asyncio
async def test_feature_vector_id_and_timestamp_use_the_configured_publisher_hooks() -> None:
    """RawFeatureVector.timestamp is Publisher's own clock() call — the
    wall-clock instant Publisher.handle() ran — not a value derived
    from any sensor/device timestamp. Verified directly here by
    injecting a fixed clock and id_factory, the same override mechanism
    Publisher's own unit tests use."""
    fixed_time = datetime(2026, 1, 1, tzinfo=timezone.utc)
    published = await _run_stream(
        _smart_pod_v1_1_stream(150),
        id_factory=lambda: "fixed-feature-vector-id",
        clock=lambda: fixed_time,
    )

    assert published[0].feature_vector_id == "fixed-feature-vector-id"
    assert published[0].timestamp == fixed_time


@pytest.mark.asyncio
async def test_sequence_numbers_and_per_packet_device_timestamps_are_not_carried_through() -> None:
    """Documents/verifies a real, pre-existing architectural fact (not
    introduced by this integration phase): ExtractedFeatureSet only
    ever carries a window's aggregate statistics plus a per-domain
    sample_count (Decision 029) — never a per-packet sequence_number or
    device_timestamp_ms. Neither field exists anywhere on
    RawFeatureVector, GroupFeatureSet, or DomainBiomarkers. Verified two
    ways: structurally (the schemas have no such field at all) and
    behaviorally (two streams differing only in their sequence_number/
    device_timestamp_ms numbering, with identical sensor VALUES and
    identical relative spacing, publish identical biomarkers)."""
    assert "sequence_number" not in RawFeatureVector.model_fields
    assert "sequence_number" not in GroupFeatureSet.model_fields
    assert "sequence_number" not in DomainBiomarkers.model_fields
    assert "device_timestamp_ms" not in RawFeatureVector.model_fields
    assert "device_timestamp_ms" not in GroupFeatureSet.model_fields
    assert "device_timestamp_ms" not in DomainBiomarkers.model_fields

    low_numbering = await _run_stream(
        _smart_pod_v1_1_stream(150, start_sequence=0, start_timestamp_ms=0)
    )
    high_numbering = await _run_stream(
        _smart_pod_v1_1_stream(150, start_sequence=50_000, start_timestamp_ms=9_000_000)
    )

    assert len(low_numbering) == len(high_numbering)
    for a, b in zip(low_numbering, high_numbering):
        group_a = a.groups[SMART_POD_ONLY_GROUP_ID]
        group_b = b.groups[SMART_POD_ONLY_GROUP_ID]
        assert group_a.motion.biomarkers == group_b.motion.biomarkers
        assert group_a.pressure.biomarkers == group_b.pressure.biomarkers
        assert group_a.window_end - group_a.window_start == group_b.window_end - group_b.window_start


@pytest.mark.asyncio
async def test_corrupted_packet_does_not_alter_published_biomarkers() -> None:
    sensor_payloads = _smart_pod_v1_1_stream(150)

    clean = await _run_stream(sensor_payloads)

    with_garbage = list(sensor_payloads)
    with_garbage.insert(75, b"not a valid vdpp packet")
    corrupted_run = await _run_stream(with_garbage)

    assert len(corrupted_run) == len(clean)
    for a, b in zip(corrupted_run, clean):
        group_a = a.groups[SMART_POD_ONLY_GROUP_ID]
        group_b = b.groups[SMART_POD_ONLY_GROUP_ID]
        assert group_a.motion.biomarkers == group_b.motion.biomarkers
        assert group_a.pressure.biomarkers == group_b.pressure.biomarkers
