"""Stream measured Pod telemetry for up to five rostered players."""

from __future__ import annotations

import argparse
import asyncio
import logging
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from app.api.firebase_callable_transport import FirebaseCallableTransport, FirebaseCallableTransportConfig
from app.etl.squad_capture import SquadCapture, run_squad_capture


async def capture_squad(capture: SquadCapture, args: argparse.Namespace) -> None:
    config = FirebaseCallableTransportConfig.from_environment(dict(os.environ))
    if config is None:
        raise SystemExit("Configure the Firebase project, API key and scoped gateway refresh token.")
    transport = FirebaseCallableTransport(config)
    try:
        await run_squad_capture(capture, transport, scan_timeout=args.scan_timeout, duration=args.duration)
    finally:
        await transport.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--scan-timeout", type=float, default=10)
    parser.add_argument("--duration", type=int, help="Capture duration in seconds. Otherwise press Ctrl+C to finish.")
    parser.add_argument("--validate", action="store_true", help="Check the manifest without using BLE or Firebase.")
    args = parser.parse_args()
    if args.scan_timeout <= 0 or args.duration is not None and args.duration <= 0:
        parser.error("The scan timeout and duration must be positive.")
    capture = SquadCapture.model_validate_json(args.manifest.read_text())
    if args.validate:
        print(f"Valid capture manifest for {len(capture.athletes)} athlete(s).")
        return
    logging.basicConfig(level=logging.INFO)
    try:
        asyncio.run(capture_squad(capture, args))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
