"""Runs the real Smart Pod BLE receiver through the complete existing
ETL flow (app.etl.smart_pod_feature_pipeline): discovers one advertising
Smart Pod, connects, subscribes to its Sensor Data and Heartbeat
characteristics, and prints every ExtractedFeatureSet as Feature
Extraction emits it, until interrupted.

Feature Validation (stage 8) and Publisher (stage 9, which crosses into
RawFeatureVector for the AI engine) are not wired up yet as runnable
code, so this script's on_extracted_feature_set is just a print — a
manual way to see the full existing chain (discovery -> connect ->
receive -> validate/decode -> synchronize -> calibrate -> filter ->
window -> extract) working end-to-end against a physical device, not a
replacement for a real downstream consumer.

Usage:
    python scripts/run_smart_pod_feature_pipeline.py [--scan-timeout 10]
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import sys
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(_REPO_ROOT))

from app.etl.feature_extraction import ExtractedFeatureSet  # noqa: E402
from app.etl.smart_pod_feature_pipeline import create_smart_pod_feature_pipeline  # noqa: E402

logger = logging.getLogger("run_smart_pod_feature_pipeline")


def _print_extracted_feature_set(feature_set: ExtractedFeatureSet) -> None:
    print(
        f"[{feature_set.window_specification_name} "
        f"{feature_set.window_start:.0f}-{feature_set.window_end:.0f}ms] "
        f"domains={dict(feature_set.domains)} sample_counts={dict(feature_set.sample_counts)}"
    )


async def _run(scan_timeout_seconds: float) -> None:
    print(f"Scanning for a Smart Pod (timeout={scan_timeout_seconds:.0f}s)...")
    handle = await create_smart_pod_feature_pipeline(
        _print_extracted_feature_set, scan_timeout_seconds=scan_timeout_seconds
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
    parser.add_argument(
        "--scan-timeout",
        type=float,
        default=10.0,
        help="Maximum seconds to scan for an advertising Smart Pod before giving up.",
    )
    args = parser.parse_args()

    logging.basicConfig(level=logging.INFO)

    try:
        asyncio.run(_run(args.scan_timeout))
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
