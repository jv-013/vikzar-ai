"""Integration tests: Packet Validation -> ... -> Publisher for a
bilateral session — one Smart Pod AND one EMG Band, same player — via
app.etl.smart_pod_and_emg_band_publisher_pipeline.
build_smart_pod_and_emg_band_publisher_pipeline.

Uses BLEReceiver and FakeBLETransport exactly as frozen, reusing
tests/etl/publisher/helpers.py's make_player_session_context. This is
the first integration test in this suite to exercise
GroupSynchronizer's requires_emg=True (bilateral) matching path against
realistic Smart Pod + EMG Band streams together, and the first to
produce a RawFeatureVector with a populated "muscle" domain.

Rate note: the real EMG Band samples at 500 Hz — 5x the Smart Pod's
100 Hz — but GroupSynchronizer pairs primary_motion and emg packets 1:1
by closest timestamp within SYNC_TOLERANCE_MS, not by downsampling. This
test emits one EMG reading per Smart Pod reading, at matching
timestamps — a simplified fixture that exercises the MATCHED pairing
path correctly, not a simulation of the real 5x rate mismatch. What
actually happens to the other ~4/5 of a real 500 Hz EMG stream (matched
against a later/earlier Smart Pod packet, or swept as
emg_orphan_dropped after SYNC_TIMEOUT_MS) is a real open question for
real-hardware testing, not verified here — see this session's final
report.
"""

from __future__ import annotations

import asyncio
import math

import pytest

from app.config import etl_config
from app.etl.receiver import BLEReceiver, FakeBLETransport
from app.etl.smart_pod_and_emg_band_publisher_pipeline import (
    SMART_POD_AND_EMG_BAND_GROUP_ID,
    build_smart_pod_and_emg_band_publisher_pipeline,
)
from app.schemas.domain_biomarkers import DomainBiomarkers
from app.schemas.raw_feature_vector import RawFeatureVector

from .publisher.helpers import make_player_session_context
from .validation.vdpp_helpers import encode_emg_band_packet, encode_smart_pod_packet_v1_1

SMART_POD = etl_config.SMART_POD_DEVICE_ID
EMG_BAND = etl_config.EMG_BAND_DEVICE_ID
_SAMPLE_INTERVAL_MS = int(etl_config.NOMINAL_SAMPLE_INTERVAL_MS)


def _bilateral_stream(count: int):
    """Interleaved (Smart Pod payload, EMG Band payload) pairs at
    matching device_timestamp_ms — see module docstring for the rate
    caveat. Both non-degenerate/varying, mirroring
    test_smart_pod_publisher_pipeline.py's synthetic stream style."""
    pairs = []
    for i in range(count):
        t = i * _SAMPLE_INTERVAL_MS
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
        smart_pod_payload = encode_smart_pod_packet_v1_1(
            values=(
                accel_x, accel_y, accel_z,
                gyro_x, gyro_y, gyro_z,
                fsr_1, fsr_2, fsr_3,
                adxl_x, adxl_y, adxl_z,
            ),
            sequence_number=i,
            device_timestamp_ms=t,
        )

        quadriceps = int(2000 + 1500 * max(0.0, math.sin(2 * math.pi * i / 8)))
        hamstring = int(1800 + 1300 * max(0.0, math.sin(2 * math.pi * i / 8 + 1.0)))
        emg_payload = encode_emg_band_packet(
            values=(quadriceps, hamstring, 0),
            sequence_number=i,
            device_timestamp_ms=t,
        )

        pairs.append((smart_pod_payload, emg_payload))
    return pairs


@pytest.mark.asyncio
async def test_bilateral_stream_produces_raw_feature_vector_with_all_three_domains() -> None:
    published: list[RawFeatureVector] = []
    context = make_player_session_context()
    validator = build_smart_pod_and_emg_band_publisher_pipeline(context, published.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD, EMG_BAND}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD, EMG_BAND])
    for smart_pod_payload, emg_payload in _bilateral_stream(150):
        transport.emit(SMART_POD, smart_pod_payload)
        transport.emit(EMG_BAND, emg_payload)

    assert len(published) >= 1
    rfv = published[0]
    group = rfv.groups[SMART_POD_AND_EMG_BAND_GROUP_ID]

    assert isinstance(group.motion, DomainBiomarkers)
    assert group.motion.biomarkers["cadence_per_minute"] > 0

    assert isinstance(group.pressure, DomainBiomarkers)

    # The bilateral group — unlike the Smart-Pod-only pipeline's Match
    # Mode shape — has an EMG device configured, so muscle features are
    # actually computed from real matched EMG readings.
    assert isinstance(group.muscle, DomainBiomarkers)
    assert "quadriceps_rms" in group.muscle.biomarkers
    assert "hamstring_rms" in group.muscle.biomarkers
    assert group.muscle.biomarkers["quadriceps_rms"] > 0
    assert group.muscle.biomarkers["hamstring_rms"] > 0


@pytest.mark.asyncio
async def test_group_id_is_the_bilateral_group() -> None:
    published: list[RawFeatureVector] = []
    context = make_player_session_context()
    validator = build_smart_pod_and_emg_band_publisher_pipeline(context, published.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD, EMG_BAND}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD, EMG_BAND])
    for smart_pod_payload, emg_payload in _bilateral_stream(150):
        transport.emit(SMART_POD, smart_pod_payload)
        transport.emit(EMG_BAND, emg_payload)

    assert set(published[0].groups.keys()) == {SMART_POD_AND_EMG_BAND_GROUP_ID}


@pytest.mark.asyncio
async def test_smart_pod_alone_without_emg_times_out_but_still_publishes_motion_pressure() -> None:
    """A real, expected degraded scenario: the EMG Band never sends
    anything (powered off, out of range, etc). Smart Pod data must
    still flow through and publish — SyncStatus.TIMED_OUT, not a stall
    — with muscle absent (not zero-filled), matching GroupSynchronizer's
    own documented behavior ("primary_motion data is never discarded").

    GroupSynchronizer's timeout sweep is driven by real monotonic time
    (SYNC_TIMEOUT_MS=100, checked at the start of every handle() call),
    not simulated time, and no test hook overrides that in this
    pipeline's public API — so this test genuinely waits past the
    timeout, then emits one more packet to trigger the sweep that
    flushes everything buffered so far as TIMED_OUT.
    """
    published: list[RawFeatureVector] = []
    context = make_player_session_context()
    validator = build_smart_pod_and_emg_band_publisher_pipeline(context, published.append)
    transport = FakeBLETransport(known_device_ids=frozenset({SMART_POD, EMG_BAND}))
    receiver = BLEReceiver(transport=transport, on_packet=validator.handle)

    await receiver.start([SMART_POD, EMG_BAND])
    stream = _bilateral_stream(150)
    for smart_pod_payload, _emg_payload in stream:
        transport.emit(SMART_POD, smart_pod_payload)
        # EMG Band never emits.

    assert published == []  # still buffered, waiting for a match or a timeout sweep

    await asyncio.sleep(0.15)  # past SYNC_TIMEOUT_MS=100ms
    trailing_payload = encode_smart_pod_packet_v1_1(
        sequence_number=150, device_timestamp_ms=150 * _SAMPLE_INTERVAL_MS
    )
    transport.emit(SMART_POD, trailing_payload)

    assert len(published) >= 1
    group = published[0].groups[SMART_POD_AND_EMG_BAND_GROUP_ID]
    assert group.motion is not None
    assert group.pressure is not None
    assert group.muscle is None
