"""Runs the complete existing production pipeline against real hardware:
discovers whichever subset of the 4 canonical devices (left/right Smart
Pod, left/right EMG Band) is currently advertising, connects to all of
them through one VikzarWearableTransport, streams through the complete
existing ETL flow (app.etl.production_pipeline.create_production_pipeline),
and posts every published RawFeatureVector to a REAL, already-running
backend server (app.api's FastAPI app — start it separately, e.g. with
`uvicorn app.api.server:app`) via ProductionIngestionClient/
IngestionTaskTracker.

This is the one production entry point missing before this phase: every
piece it wires together (create_production_pipeline,
ProductionIngestionClient, IngestionTaskTracker) already exists and is
already tested (tests/etl/test_production_end_to_end.py) against fake
BLE transports and an in-process ASGI app. This script only supplies the
real-hardware/real-HTTP composition — no new pipeline logic.

Automatically supports all 4 production topologies (2 Pods+2 EMGs,
2 Pods+1 EMG, 1 Pod+2 EMGs, 1 Pod+1 EMG): create_production_pipeline
discovers first, then builds exactly the topology the discovered set
supports. There is no topology flag to pass.

Usage:
    # In one terminal, start the real backend (see
    # docs/deployment/PHASE2_HARDWARE_BRINGUP_GUIDE.md for required
    # VIKZAR_* environment variables):
    uvicorn "app.api.server:create_app_from_environment" --factory \\
        --host 0.0.0.0 --port 8000

    # In another terminal:
    python scripts/run_production_pipeline.py \\
        --player-id p1 --age 22 --sex M --dominant-leg right \\
        --position forward --session-id s1 \\
        --backend-url http://localhost:8000 [--scan-timeout 10]
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import sys
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(_REPO_ROOT))

import httpx  # noqa: E402

from app.etl.production_ingestion_client import (  # noqa: E402
    IngestionTaskTracker,
    ProductionIngestionClient,
)
from app.etl.production_pipeline import create_production_pipeline  # noqa: E402
from app.etl.publisher import PlayerSessionContext  # noqa: E402
from app.schemas.player import Player  # noqa: E402
from app.schemas.raw_feature_vector import RawFeatureVector  # noqa: E402
from app.schemas.session import Session  # noqa: E402

logger = logging.getLogger("run_production_pipeline")


def _print_raw_feature_vector(rfv: RawFeatureVector) -> None:
    print(f"[{rfv.feature_vector_id}] published_at={rfv.timestamp.isoformat()}")
    for group_id, group in rfv.groups.items():
        domains = {
            name: dict(domain.biomarkers)
            for name, domain in (
                ("motion", group.motion),
                ("pressure", group.pressure),
                ("muscle", group.muscle),
            )
            if domain is not None
        }
        print(
            f"  group={group_id} window={group.window_start:.1f}-{group.window_end:.1f}ms "
            f"domains={domains}"
        )


async def _run(
    context: PlayerSessionContext,
    scan_timeout_seconds: float,
    backend_url: str,
) -> None:
    async with httpx.AsyncClient(base_url=backend_url, timeout=10.0) as http_client:
        ingestion = ProductionIngestionClient(http_client)
        print(f"Starting session {context.session.session_id!r} on {backend_url}...")
        await ingestion.start_session(player=context.player, session=context.session)

        tracker = IngestionTaskTracker(ingestion, context.session.session_id)

        def on_published(rfv: RawFeatureVector) -> None:
            _print_raw_feature_vector(rfv)
            tracker.on_published(rfv)

        print(f"Scanning for wearables (timeout={scan_timeout_seconds:.0f}s)...")
        handle = await create_production_pipeline(
            context, on_published, scan_timeout_seconds=scan_timeout_seconds
        )
        print(
            f"Connected: {sorted(handle.connected_device_ids)}. "
            "Streaming — press Ctrl+C to stop."
        )

        try:
            while True:
                await asyncio.sleep(1.0)
        except asyncio.CancelledError:
            pass
        finally:
            print("Stopping receiver...")
            await handle.receiver.stop()
            print("Waiting for in-flight ingestion requests...")
            await tracker.wait_for_pending()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player-id", required=True)
    parser.add_argument("--age", type=int, required=True)
    parser.add_argument("--sex", required=True)
    parser.add_argument("--dominant-leg", required=True)
    parser.add_argument("--position", required=True)
    parser.add_argument("--height-cm", type=float, default=None)
    parser.add_argument("--weight-kg", type=float, default=None)
    parser.add_argument("--session-id", required=True)
    parser.add_argument("--drill", default=None)
    parser.add_argument(
        "--backend-url",
        required=True,
        help="Base URL of an already-running backend server, e.g. http://localhost:8000",
    )
    parser.add_argument(
        "--scan-timeout",
        type=float,
        default=10.0,
        help="Maximum seconds to scan for advertising wearables before proceeding "
        "with whatever was found.",
    )
    args = parser.parse_args()

    logging.basicConfig(level=logging.INFO)

    context = PlayerSessionContext(
        player=Player(
            player_id=args.player_id,
            age=args.age,
            sex=args.sex,
            height_cm=args.height_cm,
            weight_kg=args.weight_kg,
            dominant_leg=args.dominant_leg,
            position=args.position,
        ),
        session=Session(session_id=args.session_id, drill=args.drill),
    )

    try:
        asyncio.run(_run(context, args.scan_timeout, args.backend_url))
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
