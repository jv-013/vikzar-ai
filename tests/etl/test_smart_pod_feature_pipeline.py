"""Integration tests: Packet Validation -> Synchronization -> Calibration
-> Filtering -> Windowing -> Feature Extraction, composed via
app.etl.smart_pod_feature_pipeline.build_smart_pod_feature_extraction_pipeline
for the real VDPP v1.x protocol.

Uses BLEReceiver and FakeBLETransport exactly as frozen, mirroring
tests/etl/test_smart_pod_receiver.py's pattern one stage further. Every
ETL stage from Synchronization onward is used completely unmodified —
only app.etl.smart_pod_feature_pipeline's composition is under test
here.

The packet stream below is synthetic (sine-wave-varying values, not a
claim of biomechanical realism — no real Smart Pod capture exists to
replay) but structurally realistic: 100Hz spacing matching
etl_config.NOMINAL_SAMPLE_INTERVAL_MS, monotonically increasing
sequence numbers and device timestamps, and non-degenerate (varying,
not constant) channel values so peak/mean/rms/jerk/cadence computations
have real local maxima to find rather than trivially-empty series.
"""

from __future__ import annotations

import asyncio
import math

import pytest

from app.config import etl_config
from app.etl.feature_extraction import ExtractedFeatureSet
from app.etl.receiver import BLEReceiver, FakeBLETransport
from app.etl.smart_pod_feature_pipeline import build_smart_pod_feature_extraction_pipeline

from .validation.vdpp_helpers import encode_heartbeat_packet, encode_smart_pod_packet_v1_1

SMART_POD = etl_config.SMART_POD_DEVICE_ID

_SAMPLE_INTERVAL_MS = int(etl_config.NOMINAL_SAMPLE_INTERVAL_MS)


def _smart_pod_v1_1_stream(count: int, *, start_sequence: int = 0, start_timestamp_ms: int = 0):
    """Synthetic but non-degenerate Smart Pod v1.1 SENSOR_DATA payloads,
    spaced at the nominal 100Hz sample interval."""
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


async def _run_stream(payloads) -> list:
    """Feed a pre-built list of raw packet payloads through
    FakeBLETransport -> BLEReceiver -> the full feature pipeline, and
    return every emitted ExtractedFeatureSet."""
    extracted: list[ExtractedFeatureSet] = []
    validator = build_smart_pod_feature_extraction_pipeline(extracted.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD])
    for payload in payloads:
        transport.emit(SMART_POD, payload)
    return extracted


@pytest.mark.asyncio
async def test_realistic_stream_produces_motion_and_pressure_features() -> None:
    extracted: list[ExtractedFeatureSet] = []
    validator = build_smart_pod_feature_extraction_pipeline(extracted.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD])
    # 150 packets * 10ms = 1500ms, enough to fill and slide past one full
    # 1000ms window (etl_config.WINDOW_DURATION_MS) at least once.
    for payload in _smart_pod_v1_1_stream(150):
        transport.emit(SMART_POD, payload)

    assert len(extracted) >= 1

    first = extracted[0]
    assert first.group_id == "smart_pod_only"
    assert first.window_specification_name == "primary"

    assert "motion" in first.domains
    motion = first.domains["motion"]
    assert set(motion.keys()) == {
        "peak_resultant_acceleration",
        "mean_resultant_acceleration",
        "rms_resultant_acceleration",
        "peak_angular_velocity",
        "mean_jerk",
        "peak_jerk",
        "cadence_per_minute",
    }
    assert motion["cadence_per_minute"] > 0

    assert "pressure" in first.domains
    pressure = first.domains["pressure"]
    assert set(pressure.keys()) == {"peak_load", "mean_load", "rms_load", "loading_rate", "impulse"}

    # No EMG device configured this session (Match Mode shape) -> no
    # "emg" role ever exists on any frame -> muscle domain is never
    # populated, not zero-filled.
    assert "muscle" not in first.domains
    assert first.sample_counts.keys() == first.domains.keys()


@pytest.mark.asyncio
async def test_window_timing_matches_configured_duration_and_stride() -> None:
    extracted: list[ExtractedFeatureSet] = []
    validator = build_smart_pod_feature_extraction_pipeline(extracted.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD])
    for payload in _smart_pod_v1_1_stream(200):
        transport.emit(SMART_POD, payload)

    assert len(extracted) >= 2
    for feature_set in extracted:
        assert feature_set.window_end - feature_set.window_start == etl_config.WINDOW_DURATION_MS

    starts = [fs.window_start for fs in extracted]
    deltas = [b - a for a, b in zip(starts, starts[1:])]
    assert all(delta == etl_config.WINDOW_STRIDE_MS for delta in deltas)


@pytest.mark.asyncio
async def test_interleaved_heartbeats_do_not_alter_or_appear_in_feature_output() -> None:
    """Heartbeat packets share the Smart Pod's device_id, so without
    _drop_heartbeat_packets (see smart_pod_feature_pipeline.py) they'd
    be treated as extra "primary_motion" readings by Synchronizer. This
    verifies the filter actually neutralizes them: interleaving
    heartbeats into an otherwise-identical stream must not change a
    single emitted feature value, and no heartbeat-derived key
    (battery/temperature) may appear anywhere in the output."""
    sensor_payloads = _smart_pod_v1_1_stream(150)

    without_heartbeats = await _run_stream(sensor_payloads)

    interleaved = []
    for i, payload in enumerate(sensor_payloads):
        interleaved.append(payload)
        if i % 20 == 0:
            interleaved.append(
                encode_heartbeat_packet(
                    values=(80, 4000, 25),
                    sequence_number=10_000 + i,
                    device_timestamp_ms=i * _SAMPLE_INTERVAL_MS,
                )
            )
    with_heartbeats = await _run_stream(interleaved)

    assert len(with_heartbeats) == len(without_heartbeats)
    # Absolute window_start/window_end are anchored to each run's own
    # real wall-clock receive time (ReferenceTimestampResolver, first
    # packet only) and so legitimately differ between two separate
    # _run_stream() calls — what must be identical is the feature
    # values themselves (already asserted below) and each window's
    # position/width *relative to its own run's first window*.
    with_heartbeats_offsets = [fs.window_start - with_heartbeats[0].window_start for fs in with_heartbeats]
    without_heartbeats_offsets = [fs.window_start - without_heartbeats[0].window_start for fs in without_heartbeats]
    assert with_heartbeats_offsets == without_heartbeats_offsets
    for a, b in zip(with_heartbeats, without_heartbeats):
        assert a.domains == b.domains
        assert a.sample_counts == b.sample_counts
        assert a.window_end - a.window_start == b.window_end - b.window_start

    for feature_set in with_heartbeats:
        for domain_features in feature_set.domains.values():
            assert not any("battery" in key or "temperature" in key for key in domain_features)


@pytest.mark.asyncio
async def test_corrupted_packet_in_realistic_stream_does_not_alter_feature_output() -> None:
    sensor_payloads = _smart_pod_v1_1_stream(150)

    clean = await _run_stream(sensor_payloads)

    with_garbage = list(sensor_payloads)
    with_garbage.insert(75, b"not a valid vdpp packet")
    corrupted_run = await _run_stream(with_garbage)

    assert len(corrupted_run) == len(clean)
    for a, b in zip(corrupted_run, clean):
        assert a.domains == b.domains


@pytest.mark.asyncio
async def test_adxl372_channels_are_decoded_but_never_reach_feature_extraction() -> None:
    """Documents/verifies the known gap in smart_pod_feature_pipeline.py's
    module docstring: VDPPv1Decoder decodes adxl372_x/y/z, but neither
    Calibration's nor Filtering's existing default registries recognize
    those channel names, so they are silently dropped before Feature
    Extraction ever sees them. Feeding a stream with non-zero,
    non-degenerate ADXL372 values must not produce any adxl372-related
    feature, and must not crash or warn its way into corrupting the
    channels that ARE configured."""
    extracted = await _run_stream(_smart_pod_v1_1_stream(150))

    assert len(extracted) >= 1
    for feature_set in extracted:
        for domain_features in feature_set.domains.values():
            assert not any("adxl" in key.lower() for key in domain_features)

    # The configured channels must still be correct and non-trivial —
    # proof the unconfigured ADXL372 channels were dropped cleanly, not
    # that something broke and silently zeroed everything out.
    assert extracted[0].domains["motion"]["peak_resultant_acceleration"] > 0
