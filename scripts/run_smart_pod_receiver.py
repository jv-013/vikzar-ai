"""Runs the real Smart Pod BLE receiver (app.etl.smart_pod_receiver)
against actual hardware: discovers one advertising Smart Pod, connects,
subscribes to its Sensor Data and Heartbeat characteristics, and prints
every ValidatedPacket as it streams in until interrupted.

There is no later ETL stage wired up yet to hand ValidatedPacket to
(Synchronization etc. don't exist as runnable code), so this script's
on_validated_packet is just a print — a manual way to see the real
pipeline (discovery -> connect -> receive -> CRC/framing validate ->
decode) working end-to-end against a physical device, not a
replacement for a real downstream consumer.

Usage:
    python scripts/run_smart_pod_receiver.py [--scan-timeout 10]
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import sys
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(_REPO_ROOT))

from app.etl.smart_pod_receiver import create_smart_pod_receiver  # noqa: E402
from app.etl.validation import ValidatedPacket  # noqa: E402

logger = logging.getLogger("run_smart_pod_receiver")


def _print_validated_packet(packet: ValidatedPacket) -> None:
    print(
        f"[seq={packet.sequence_number}] packet_type={packet.packet_type} "
        f"device_timestamp_ms={packet.device_timestamp_ms} "
        f"channels={dict(packet.raw_channels)}"
    )


async def _run(scan_timeout_seconds: float) -> None:
    print(f"Scanning for a Smart Pod (timeout={scan_timeout_seconds:.0f}s)...")
    handle = await create_smart_pod_receiver(
        _print_validated_packet, scan_timeout_seconds=scan_timeout_seconds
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
