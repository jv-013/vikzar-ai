"""Runs the REAL backend server (app.api.server.create_app, the real
FastAPI ingestion route, the real PipelineOrchestrator, the real
ACLRiskEngine, the real FirebaseSynchronizer) with ONE substitution:
InferenceEngine/ApprovedProductionModelLoader is replaced by
DemoInferenceGateway, a small, clearly-labeled fixed-value predictor
defined in this file.

*** WHY THIS SCRIPT EXISTS -- READ BEFORE USING IT FOR ANYTHING BUT A DEMO ***
The real, trained model in this repo was trained against a placeholder
Phase 3 dataset schema that real ETL Feature Extraction does not produce
(see tests/etl/test_production_end_to_end.py::
test_real_etl_output_is_not_yet_accepted_by_the_currently_trained_model
for the full, cited finding -- a genuine, unresolved gap, not fixed here
and not something this script works around). Any real backend started via
`uvicorn "app.api.server:create_app_from_environment" --factory` will
reject every real ETL-produced RawFeatureVector at the AI inference step
with HTTP 422 -- meaning Firestore and the Flutter app can never be
reached from a real hardware run through that entrypoint today. This
script exists SOLELY so a real hardware demonstration can still exercise
every OTHER real, unmodified stage (ETL, Publisher, backend ingestion
route, PipelineOrchestrator, the real ACLRiskEngine -- including this
phase's real bilateral window-skew fix -- FirebaseSynchronizer,
Firestore, Flutter) end-to-end, with the one already-documented,
already-out-of-scope gap swapped for the SAME fixed-value substitute
tests/api/helpers.py::ContractInferenceGateway already establishes as
legitimate for isolating this exact chain from inference concerns
(tests/api/test_pipeline.py, tests/etl/test_production_end_to_end.py).

DemoInferenceGateway's predictions are clinically-plausible constants,
not derived from any sensor data -- do not present a risk score or
Live Team Monitoring card produced this way as a genuine AI inference
result. This script prints a loud warning banner on startup for exactly
this reason.

Usage:
    python scripts/run_demo_backend.py

Reads the same VIKZAR_* environment variables as
app.api.server.create_app_from_environment (VIKZAR_RISK_POLICY_FILE,
VIKZAR_BASELINES_FILE, VIKZAR_AUTH_REQUIRED, VIKZAR_FIREBASE_ENABLED,
VIKZAR_FIREBASE_*, VIKZAR_HOST, VIKZAR_PORT, etc.) EXCEPT it does not
require VIKZAR_ARTIFACT_ROOT / VIKZAR_MODEL_REFERENCES_FILE (no real
model is loaded).

*** SECOND SUBSTITUTION, ALSO STATED PLAINLY -- read before using ***
vikzar-app's `fanOutLiveMonitoring` Cloud Function trigger (functions/src/
triggers/fanOutLiveMonitoring.ts) is a documented no-op whenever the
incoming live-tick document's `teamId` is absent ("a no-op for individual
(non-team) sessions ... there is no coach-facing surface to fan out to").
`FirebaseSynchronizer._build_live_tick_payload` (app/api/firebase.py)
always omits `team_id`, by an existing, deliberate design comment:
"vikzar-ai has no team concept anywhere in its schemas today -- always
omitted, not fabricated." That comment is correct as a description of
today's schemas, but its consequence is real and was not previously
verified end-to-end: `teams/{teamId}/liveMonitoring` -- the ENTIRE
document collection the Flutter Live Team Monitoring screen reads --
can never be written by the current, unmodified, real pipeline, for any
session, regardless of hardware. This blocks the Flutter stage of any
hardware demonstration outright, not just this repo's own tests.

Closing this by adding a real `team_id` concept to `app.schemas.player`
or to vikzar-app's Cloud Function would be a genuine architecture change
to a shared schema or a deployed trigger -- correctly out of scope for a
demo-prep script to decide unilaterally. Instead, TeamIdInjectingTransport
below wraps the REAL FirebaseCallableTransport (the real network call to
the real, deployed `ingestLiveTick`/`submitAlert` Callable Functions is
unchanged) and sets exactly one already-optional, already-wire-tested
field (`team_id`, present on IngestLiveTickPayload/SubmitAlertPayload
since before this phase) to a single, explicitly-configured demo team ID
before forwarding. Nothing about ETL, the backend route, the
orchestrator, the risk engine, the Cloud Functions, or Firestore's schema
is modified -- only which team a demo session's live ticks fan out to,
which today's real code has no way to determine on its own at all. This
must equal a real team's real Firestore `teams/{teamId}` document ID
that the demo player is a real roster member of -- never fabricated
here, only threaded through.
"""

from __future__ import annotations

import json
import os
import sys
from datetime import datetime, timezone
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(_REPO_ROOT))

import uvicorn  # noqa: E402

from app.api.configuration import APISettings  # noqa: E402
from app.api.dependencies import ApplicationDependencies, InMemoryBaselineRepository  # noqa: E402
from app.api.exceptions import APIConfigurationError  # noqa: E402
from app.api.firebase_callable_transport import (  # noqa: E402
    FirebaseCallableTransport,
    FirebaseCallableTransportConfig,
)
from app.api.server import create_app  # noqa: E402
from app.api.session import LocalSessionCheckpointStore  # noqa: E402
from app.inference import InferenceMetadata, InferencePrediction, PredictionValue  # noqa: E402
from app.risk_engine import ACLRiskEngine, RiskEngineConfig  # noqa: E402


class DemoInferenceGateway:
    """Fixed-value InferenceGateway substitute -- see module docstring.
    Reads target names from the REAL loaded RiskEngineConfig rather than
    hardcoding them, so it stays correct against whichever risk_policy
    file this run actually uses."""

    def __init__(self, config: RiskEngineConfig) -> None:
        self._config = config
        self.calls = 0

    def predict_batch(self, requests):
        self.calls += 1
        results = []
        for request in requests:
            vector = request.feature_vector
            group = vector.groups[request.group_id]
            is_left = request.group_id == self._config.left_group_id
            quadriceps, hamstring = (52.0, 31.0) if is_left else (51.0, 30.5)
            metadata = InferenceMetadata(
                model_id="demo-fixed-value-gateway",
                model_version="1.0.0",
                model_checksum="a" * 64,
                model_configuration_hash="b" * 64,
                registration_id="demo-registration",
                selection_id="demo-selection",
                inference_configuration_hash="c" * 64,
                source_feature_vector_id=vector.feature_vector_id,
                source_schema_version=vector.schema_version,
                source_timestamp=vector.timestamp,
                player_id=vector.player.player_id,
                session_id=vector.session.session_id,
                group_id=request.group_id,
                window_start=group.window_start,
                window_end=group.window_end,
                feature_schema=(
                    "feature__motion__mean_angular_velocity",
                    "feature__motion__peak_resultant_acceleration",
                ),
                target_schema=(
                    self._config.quadriceps_target_name,
                    self._config.hamstring_target_name,
                ),
            )
            results.append(
                InferencePrediction.create(
                    predictions=(
                        PredictionValue(
                            target_name=self._config.quadriceps_target_name, value=quadriceps
                        ),
                        PredictionValue(
                            target_name=self._config.hamstring_target_name, value=hamstring
                        ),
                    ),
                    metadata=metadata,
                )
            )
        return tuple(results)


class TeamIdInjectingTransport:
    """Wraps a real FirebaseTransport (real network calls, real deployed
    Callable Functions, unchanged) and sets `team_id` on every outgoing
    payload to a single, explicitly-configured demo team ID -- see this
    module's docstring for exactly why this exists and what it does not
    change. `payload.model_copy(update=...)` on frozen pydantic payloads,
    not a new payload type."""

    def __init__(self, inner, team_id: str) -> None:
        self._inner = inner
        self._team_id = team_id

    async def call_ingest_live_tick(self, payload) -> None:
        await self._inner.call_ingest_live_tick(payload.model_copy(update={"team_id": self._team_id}))

    async def call_submit_alert(self, payload) -> None:
        await self._inner.call_submit_alert(payload.model_copy(update={"team_id": self._team_id}))

    async def health(self) -> bool:
        return await self._inner.health()

    async def close(self) -> None:
        await self._inner.close()


def _read_json(path: Path | None, *, label: str) -> object:
    if path is None:
        raise APIConfigurationError(f"Demo backend is missing required configuration: {label}.")
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise APIConfigurationError(f"Unable to read {label}: {path.name}.") from exc


def build_demo_dependencies(settings: APISettings) -> ApplicationDependencies:
    risk_config = RiskEngineConfig.model_validate(
        _read_json(settings.risk_policy_file, label="VIKZAR_RISK_POLICY_FILE")
    )
    if (
        risk_config.left_group_id != settings.left_group_id
        or risk_config.right_group_id != settings.right_group_id
    ):
        raise APIConfigurationError(
            "API and Risk Engine bilateral group configuration disagree."
        )
    if settings.baselines_file is None:
        raise APIConfigurationError("Demo backend is missing required configuration: VIKZAR_BASELINES_FILE.")
    baselines = InMemoryBaselineRepository.from_json_file(settings.baselines_file)

    transport_config = FirebaseCallableTransportConfig.from_environment(dict(os.environ))
    firebase_transport = (
        FirebaseCallableTransport(transport_config) if transport_config is not None else None
    )
    demo_team_id = os.environ.get("VIKZAR_DEMO_TEAM_ID")
    if firebase_transport is not None and demo_team_id:
        firebase_transport = TeamIdInjectingTransport(firebase_transport, demo_team_id)

    return ApplicationDependencies(
        settings=settings,
        inference_engine=DemoInferenceGateway(risk_config),
        risk_engine=ACLRiskEngine(risk_config),
        baseline_repository=baselines,
        checkpoint_store=LocalSessionCheckpointStore(settings.checkpoint_directory),
        clock=lambda: datetime.now(timezone.utc),
        firebase_transport=firebase_transport,
    )


def main() -> int:
    settings = APISettings.from_environment()
    dependencies = build_demo_dependencies(settings)
    app = create_app(dependencies)

    demo_team_id = os.environ.get("VIKZAR_DEMO_TEAM_ID")
    print("=" * 78)
    print("DEMO BACKEND -- AI inference is a FIXED-VALUE SUBSTITUTE, not a real model.")
    if isinstance(dependencies.firebase_transport, TeamIdInjectingTransport):
        print(f"Live ticks are tagged with VIKZAR_DEMO_TEAM_ID={demo_team_id!r} -- a")
        print("real Cloud Function call to a real team, injected because vikzar-ai has")
        print("no team concept of its own yet (see module docstring).")
    print("Every other stage (ETL ingestion, PipelineOrchestrator, ACLRiskEngine,")
    print("FirebaseSynchronizer, Firestore) is the real, unmodified production code.")
    print("Never present this run's predictions as genuine AI inference results.")
    print("=" * 78)

    uvicorn.run(app, host=settings.host, port=settings.port)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
