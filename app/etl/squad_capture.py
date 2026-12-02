"""Roster-bound measured telemetry for a small squad on one BLE gateway."""

from __future__ import annotations

import asyncio
import logging
import math
import re
from contextlib import AsyncExitStack
from dataclasses import dataclass
from datetime import datetime, timezone
from uuid import NAMESPACE_URL, uuid5

from pydantic import BaseModel, ConfigDict, Field, model_validator

from app.api.firebase_callable_transport import FirebaseCallableTransport
from app.api.ingestion_contracts import (
    CompleteSessionPayload,
    IngestLiveTickPayload,
    MeasuredLiveTickMetrics,
    MeasuredSummaryMetrics,
    StartSessionPayload,
)
from app.config.etl_config import DEV_ACCEL_OFFSET, DEV_ACCEL_SCALE
from app.etl.production_pipeline import create_production_pipeline
from app.etl.publisher import PlayerSessionContext
from app.etl.receiver.discovery import (
    LEFT_SMART_POD_DEVICE_ID,
    RIGHT_SMART_POD_DEVICE_ID,
    assigned_wearable_slot,
    discover_assigned_wearables,
)
from app.schemas.player import Player
from app.schemas.quality_info import QualityStatusInfo
from app.schemas.raw_feature_vector import RawFeatureVector
from app.schemas.session import Session

logger = logging.getLogger(__name__)
# The Pod firmware configures the BMI270 to ±16 g (signed 16-bit values).
_BMI270_COUNTS_PER_G = 2048
_POD_SLOTS = {LEFT_SMART_POD_DEVICE_ID, RIGHT_SMART_POD_DEVICE_ID}


class AthleteAssignment(BaseModel):
    model_config = ConfigDict(extra="forbid")

    player: Player
    wearables: tuple[str, ...] = Field(min_length=1, max_length=4)


class SquadCapture(BaseModel):
    model_config = ConfigDict(extra="forbid")

    team_id: str
    capture_id: str
    athletes: tuple[AthleteAssignment, ...] = Field(min_length=1, max_length=5)

    @model_validator(mode="after")
    def validate_assignments(self) -> SquadCapture:
        players = set()
        devices = set()
        for athlete in self.athletes:
            uid = athlete.player.player_id
            if uid in players:
                raise ValueError("Each athlete must appear once in the capture.")
            players.add(uid)
            slots = {assigned_wearable_slot(name) for name in athlete.wearables}
            if None in slots or not slots.intersection(_POD_SLOTS) or len(slots) != len(athlete.wearables):
                raise ValueError("Assign at least one Pod and at most one wearable per side and type.")
            if devices.intersection(athlete.wearables):
                raise ValueError("Assign each physical wearable to exactly one athlete.")
            devices.update(athlete.wearables)
        if any(not re.fullmatch(r"[A-Za-z0-9_-]{1,128}", value) for value in
               (self.team_id, self.capture_id, *players, *devices)):
            raise ValueError("Team, capture, athlete and wearable IDs must use letters, digits, hyphens or underscores.")
        return self

    def session_id(self, player: Player) -> str:
        return str(uuid5(NAMESPACE_URL, f"vikzar:{self.team_id}:{self.capture_id}:{player.player_id}"))


def peak_acceleration_g(vector: RawFeatureVector) -> float | None:
    # The current production ETL applies its development identity transform
    # to Pod counts. Refuse to infer units if that upstream assumption changes.
    if DEV_ACCEL_SCALE != 1 or DEV_ACCEL_OFFSET != 0:
        raise ValueError("The pilot conversion requires the Pod count input contract.")
    values = []
    key = "peak_resultant_acceleration"
    for group in vector.groups.values():
        motion = group.motion
        if motion is None or key not in motion.biomarkers or motion.quality[key].status != QualityStatusInfo.VALID:
            continue
        value = motion.biomarkers[key] / _BMI270_COUNTS_PER_G
        if math.isfinite(value) and 0 <= value <= 28:
            values.append(value)
    return max(values, default=None)


@dataclass
class AthleteMeasurements:
    pending_peak: float | None = None
    session_peak: float | None = None
    sampled_seconds: int = 0

    def add(self, vector: RawFeatureVector) -> None:
        peak = peak_acceleration_g(vector)
        if peak is not None:
            self.pending_peak = peak if self.pending_peak is None else max(self.pending_peak, peak)

    def take(self) -> float | None:
        peak, self.pending_peak = self.pending_peak, None
        if peak is not None:
            self.sampled_seconds += 1
            self.session_peak = peak if self.session_peak is None else max(self.session_peak, peak)
        return peak


async def run_squad_capture(
    capture: SquadCapture,
    transport: FirebaseCallableTransport,
    *,
    scan_timeout: float = 10,
    duration: int | None = None,
) -> None:
    devices = await discover_assigned_wearables(
        (name for athlete in capture.athletes for name in athlete.wearables),
        scan_timeout_seconds=scan_timeout,
    )
    started: list[StartSessionPayload] = []
    async with AsyncExitStack() as resources:
        streams = []
        for athlete in capture.athletes:
            measurement = AthleteMeasurements()
            assigned = {assigned_wearable_slot(name): devices[name] for name in athlete.wearables}
            session_id = capture.session_id(athlete.player)
            pipeline = await create_production_pipeline(
                PlayerSessionContext(player=athlete.player, session=Session(session_id=session_id)),
                measurement.add,
                devices=assigned,
            )
            resources.push_async_callback(pipeline.receiver.stop)
            streams.append((athlete, session_id, measurement, tuple(sorted(assigned))))

        started_at = datetime.now(timezone.utc)
        clock = asyncio.get_running_loop()
        started_monotonic = clock.time()
        completed = False
        try:
            for athlete, session_id, _, device_ids in streams:
                payload = StartSessionPayload(
                    session_id=session_id,
                    player_id=athlete.player.player_id,
                    team_id=capture.team_id,
                    capture_id=capture.capture_id,
                    type="training",
                    device_ids=device_ids,
                    started_at=started_at,
                )
                # Also try to finalize starts with ambiguous network outcomes.
                started.append(payload)
                await transport.call_start_session(payload)

            for _, _, measurement, _ in streams:
                measurement.pending_peak = None

            logger.info("capture_started players=%d capture=%s", len(streams), capture.capture_id)
            sequence = 0
            try:
                while duration is None or clock.time() - started_monotonic < duration:
                    await asyncio.sleep(1)
                    sequence += 1
                    timestamp = datetime.now(timezone.utc)
                    calls = []
                    for athlete, session_id, measurement, _ in streams:
                        peak = measurement.take()
                        if peak is None:
                            continue
                        calls.append(transport.call_ingest_live_tick(IngestLiveTickPayload(
                            session_id=session_id,
                            player_id=athlete.player.player_id,
                            team_id=capture.team_id,
                            sequence_number=sequence,
                            tick_timestamp=timestamp,
                            connection_status="connected",
                            metrics=MeasuredLiveTickMetrics(peak_acceleration_g=round(peak, 3)),
                        )))
                    results = await asyncio.gather(*calls, return_exceptions=True)
                    failed = sum(isinstance(result, Exception) for result in results)
                    if failed:
                        logger.warning("live_upload_incomplete sequence=%d failed=%d", sequence, failed)
                    logger.info("live_tick sequence=%d athletes=%d uploaded=%d", sequence, len(streams), len(calls) - failed)
                completed = True
            except asyncio.CancelledError:
                completed = True
                raise
        finally:
            ended_at = datetime.now(timezone.utc)
            seconds = max(1, math.ceil(clock.time() - started_monotonic))
            measurements = {session_id: measurement for _, session_id, measurement, _ in streams}
            payloads = []
            for session in started:
                measurement = measurements[session.session_id]
                coverage = min(measurement.sampled_seconds / seconds, 1)
                status = "aborted"
                if completed and measurement.sampled_seconds:
                    status = "completed" if coverage >= 0.9 else "completed_with_gaps"
                payloads.append(CompleteSessionPayload(
                    session_id=session.session_id,
                    ended_at=ended_at,
                    duration_seconds=seconds,
                    status=status,
                    summary_metrics=MeasuredSummaryMetrics(
                        sampled_seconds=measurement.sampled_seconds,
                        peak_acceleration_g=measurement.session_peak,
                    ),
                    data_completeness=coverage,
                    pipeline_version="pod-measurements-v1",
                ))
            results = await asyncio.gather(
                *(transport.call_complete_session(payload) for payload in payloads), return_exceptions=True
            )
            for payload, result in zip(payloads, results):
                if isinstance(result, Exception):
                    logger.error("capture_finalization_failed session=%s error=%s", payload.session_id, type(result).__name__)
                else:
                    logger.info("capture_finalized session=%s status=%s", payload.session_id, payload.status)
            if completed and any(isinstance(result, Exception) for result in results):
                raise RuntimeError("One or more captures still require finalization.")
