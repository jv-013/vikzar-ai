"""Runs the real Smart Pod BLE receiver through the complete existing
ETL flow, all the way to the ETL -> AI boundary
(app.etl.smart_pod_publisher_pipeline): discovers one advertising Smart
Pod, connects, subscribes to its Sensor Data and Heartbeat
characteristics, and prints every published RawFeatureVector until
interrupted.

Player and session identity (--player-id, --age, --sex, --dominant-leg,
--position, --session-id) are required arguments with no defaults, on
purpose: PlayerSessionContext's own docstring is explicit that this is
"static, session-level identity Publisher needs but cannot derive from
sensor data" — nothing about a real athlete or a real training session
is knowable from a VDPP packet stream, so this script never invents
placeholder values for them. Firmware/hardware/protocol/schema
identifiers default to this project's current known values, since those
are deployment facts rather than per-athlete facts.

Nothing downstream of Publisher exists yet as runnable code (the AI
model is not wired up), so this script's on_published is just a print —
a manual way to see the full existing ETL chain producing real
RawFeatureVector instances against a physical device, not a replacement
for a real AI-facing consumer.

Usage:
    python scripts/run_smart_pod_publisher_pipeline.py \\
        --player-id p1 --age 22 --sex M --dominant-leg right \\
        --position forward --session-id s1 [--scan-timeout 10]
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import sys
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(_REPO_ROOT))

from app.etl.publisher import PlayerSessionContext  # noqa: E402
from app.etl.smart_pod_publisher_pipeline import create_smart_pod_publisher_pipeline  # noqa: E402
from app.schemas.player import Player  # noqa: E402
from app.schemas.raw_feature_vector import RawFeatureVector  # noqa: E402
from app.schemas.session import Session  # noqa: E402

logger = logging.getLogger("run_smart_pod_publisher_pipeline")


def _print_raw_feature_vector(rfv: RawFeatureVector) -> None:
    print(f"[{rfv.feature_vector_id}] published_at={rfv.timestamp.isoformat()}")
    for group_id, group in rfv.groups.items():
        domains = {
            name: dict(domain.biomarkers)
            for name, domain in (("motion", group.motion), ("pressure", group.pressure), ("muscle", group.muscle))
            if domain is not None
        }
        print(f"  group={group_id} window={group.window_start:.0f}-{group.window_end:.0f}ms domains={domains}")


async def _run(context: PlayerSessionContext, scan_timeout_seconds: float) -> None:
    print(f"Scanning for a Smart Pod (timeout={scan_timeout_seconds:.0f}s)...")
    handle = await create_smart_pod_publisher_pipeline(
        context, _print_raw_feature_vector, scan_timeout_seconds=scan_timeout_seconds
    )
    print(f"Connected to Smart Pod at {handle.address}. Streaming — press Ctrl+C to stop.")

    try:
        while True:
            await asyncio.sleep(1.0)
    except asyncio.CancelledError:
        pass
    finally:
        print("Stopping receiver...")
        await handle.receiver.stop()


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
    parser.add_argument("--firmware-revision", default="fw-smart-pod-v1.1")
    parser.add_argument("--hardware-revision", default="hw-smart-pod-v1")
    parser.add_argument("--protocol-version", default="1")
    parser.add_argument("--schema-version", default="1.0.0")
    parser.add_argument("--source", default="vikzar_etl_v1")
    parser.add_argument(
        "--scan-timeout",
        type=float,
        default=10.0,
        help="Maximum seconds to scan for an advertising Smart Pod before giving up.",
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
        firmware_revision=args.firmware_revision,
        hardware_revision=args.hardware_revision,
        protocol_version=args.protocol_version,
        schema_version=args.schema_version,
        source=args.source,
    )

    try:
        asyncio.run(_run(context, args.scan_timeout))
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
