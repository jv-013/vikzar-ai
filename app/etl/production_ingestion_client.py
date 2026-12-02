"""
Backend ingestion client: posts published RawFeatureVectors to the
existing, frozen FastAPI ingestion route
(POST /api/v1/sessions/{session_id}/feature-vectors), which is itself
already the real `PipelineOrchestrator.process()` entry point — see
app/api/routes.py and app/api/orchestration.py. This module invents no
new backend logic; its entire job is bridging Publisher's synchronous
`on_published(RawFeatureVector)` callback contract to that existing
async HTTP route, over a real (or, for tests, in-process ASGI) HTTP
connection.

Why HTTP, not an in-process PipelineOrchestrator call: the real
deployment topology is a laptop ETL process (this repo) connecting to
BLE hardware, separate from the backend compute process that serves
`main.py`'s FastAPI app — the REST route is what already exists for
exactly that boundary. An `httpx.AsyncClient` pointed at a real running
server's base_url is the production configuration; the exact same
client class pointed at `httpx.ASGITransport(app=app)` (no real socket)
is how tests exercise the identical route/orchestrator/inference/risk
chain without a live server — see
tests/etl/test_production_ingestion_client.py.

Graceful degradation for the ingestion step specifically: the existing,
frozen `PipelineOrchestrator._process_local()` requires BOTH
configured bilateral groups (`settings.left_group_id`/`right_group_id`)
to be present in a RawFeatureVector, and raises `PipelineOrchestrationError`
(translated to HTTP 422, code "PIPELINE_INPUT_REJECTED") otherwise —
see app/api/orchestration.py and app/api/server.py's exception handler
registration. That is not a bug this module works around; it is the
existing, correct expression of a real constraint of the (not-to-be-
redesigned) ACL Risk Engine, which itself requires at least 2 predictions
(`RiskAssessmentRequest.predictions` has `min_length=2` — one per side)
to compute a bilateral asymmetry-aware assessment at all. Concretely:
with fewer than both Smart Pods connected (any topology other than
"2 Pods + (0, 1, or 2) EMGs"), the ETL pipeline still produces valid
RawFeatureVectors (see app.etl.production_pipeline), but this module's
`ingest()` call for them will always receive a 422 — expected, logged
at INFO, and never raised as an error. AI inference/risk assessment/
Firestore sync are only reachable once a second Smart Pod is present.
"""

from __future__ import annotations

import asyncio
import logging
from typing import Optional, Set

import httpx

from app.schemas.player import Player
from app.schemas.raw_feature_vector import RawFeatureVector
from app.schemas.session import Session

logger = logging.getLogger(__name__)

_EXPECTED_DEGRADATION_CODE = "PIPELINE_INPUT_REJECTED"


class ProductionIngestionClient:
    """
    Thin wrapper around an already-configured `httpx.AsyncClient`
    (production: a real base_url; tests: `httpx.ASGITransport`) — see
    module docstring. Owns no session/auth/retry policy of its own;
    whatever the injected client is configured with (headers, base_url,
    timeouts) is used as-is, matching this codebase's consistent
    "inject configuration, don't invent it here" pattern.
    """

    def __init__(self, client: httpx.AsyncClient) -> None:
        self._client = client

    async def start_session(self, *, player: Player, session: Session) -> httpx.Response:
        """
        Calls the existing POST /api/v1/sessions/start route once, before
        any RawFeatureVector is ingested for this session_id — required
        by PipelineOrchestrator._process_local()'s "session must be
        active" check.

        Returns the raw httpx.Response (201 on success) — callers that
        need the parsed CorrelationResponse can do
        `response.json()`; kept as a thin passthrough rather than a
        second schema this module would need to keep in sync with
        app.api.contracts.CorrelationResponse.

        Raises:
            httpx.HTTPStatusError: On any non-2xx response — starting a
                session is not a "graceful degradation" scenario the way
                ingest() has one; a failure here is always worth
                surfacing to the caller immediately.
        """
        response = await self._client.post(
            "/api/v1/sessions/start",
            json={
                "player": player.model_dump(mode="json"),
                "session": session.model_dump(mode="json"),
            },
        )
        response.raise_for_status()
        return response

    async def ingest(
        self, session_id: str, feature_vector: RawFeatureVector
    ) -> Optional[dict]:
        """
        POSTs one RawFeatureVector to the existing feature-vector
        ingestion route for `session_id`.

        Returns:
            The parsed PipelineResponse JSON (predictions, risk
            assessment, Firebase sync status) on success (HTTP 200).
            None if the backend rejected this specific feature vector
            for an EXPECTED reason (HTTP 422, code
            "PIPELINE_INPUT_REJECTED" — see module docstring's
            "Graceful degradation" section) — logged at INFO, not an
            error. None also on any OTHER failure (connection error,
            5xx, unexpected 4xx) — logged at WARNING/ERROR — because a
            single failed ingestion must never crash the ETL stream
            producing RawFeatureVectors, matching every other ETL
            stage's "log and continue" resilience discipline already
            established throughout this pipeline (PacketValidator,
            Synchronizer, Calibrator, Filterer, Windower, Extractor,
            FeatureValidator, FeatureSetAggregator, Publisher all share
            this same "never let one bad item stop the stream" design).
        """
        try:
            response = await self._client.post(
                f"/api/v1/sessions/{session_id}/feature-vectors",
                json={"feature_vector": feature_vector.model_dump(mode="json")},
            )
        except httpx.HTTPError as exc:
            logger.warning(
                "production_ingestion.request_failed",
                extra={"session_id": session_id, "error": str(exc)},
            )
            return None

        if response.status_code == 200:
            return response.json()

        if response.status_code == 422:
            body = _safe_json(response)
            code = (body or {}).get("error", {}).get("code")
            if code == _EXPECTED_DEGRADATION_CODE:
                logger.info(
                    "production_ingestion.expected_degradation",
                    extra={
                        "session_id": session_id,
                        "feature_vector_id": feature_vector.feature_vector_id,
                        "reason": (body or {}).get("error", {}).get("message"),
                    },
                )
                return None

        logger.error(
            "production_ingestion.unexpected_response",
            extra={
                "session_id": session_id,
                "feature_vector_id": feature_vector.feature_vector_id,
                "status_code": response.status_code,
            },
        )
        return None


def _safe_json(response: httpx.Response) -> Optional[dict]:
    try:
        return response.json()
    except ValueError:
        return None


class IngestionTaskTracker:
    """
    Bridges Publisher's synchronous `on_published(RawFeatureVector)`
    callback contract (app.etl.publisher.RawFeatureVectorConsumer —
    plain `Callable[[RawFeatureVector], None]`, never awaited by
    Publisher) to ProductionIngestionClient's async `ingest()`, via
    `asyncio.create_task`. Tracks every created task so it isn't
    garbage-collected mid-flight (a well-known asyncio pitfall for
    fire-and-forget tasks) and so a caller can await them all at
    shutdown (`wait_for_pending`) rather than dropping in-flight
    ingestion requests when the ETL session ends.
    """

    def __init__(self, client: ProductionIngestionClient, session_id: str) -> None:
        self._client = client
        self._session_id = session_id
        self._pending: Set[asyncio.Task] = set()

    def on_published(self, feature_vector: RawFeatureVector) -> None:
        """The RawFeatureVectorConsumer to pass as Publisher's on_published."""
        task = asyncio.ensure_future(self._client.ingest(self._session_id, feature_vector))
        self._pending.add(task)
        task.add_done_callback(self._pending.discard)

    async def wait_for_pending(self) -> None:
        """Await every ingestion request still in flight. Call during
        graceful shutdown so the last few published RawFeatureVectors
        aren't silently dropped when the process/session ends."""
        if not self._pending:
            return
        pending = tuple(self._pending)
        await asyncio.gather(*pending, return_exceptions=True)
