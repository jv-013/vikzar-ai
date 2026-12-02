"""Runs the real, existing Vikzar EMG Band BLE receiver
(app.etl.emg_band_receiver) against actual hardware: discovers one
advertising EMG Band, connects, subscribes to its Sensor Data and
Heartbeat characteristics, splits its batched notifications back into
individual VDPP packets, validates/decodes them (CRC, framing, payload),
and prints every real ValidatedPacket as it streams in until interrupted.

Replaces a temporary, standalone notification-printing script with the
actual production receiver/validation pipeline
(app.etl.receiver + app.etl.validation, both unmodified) — the same
components app.etl.production_pipeline uses for every topology, just
composed here for exactly one EMG Band in isolation.

Does not, and cannot yet, reach Synchronization/Calibration/Filtering/
Windowing/Feature Extraction/Publisher: see
app.etl.emg_band_receiver's module docstring for the precise reason
(SynchronizationGroupConfig requires a primary Smart Pod for every
group; there is no valid group shape for an EMG Band alone under the
existing, unmodified architecture). Adding a Smart Pod resolves this
with no code changes — see scripts/run_production_pipeline.py.

No synthetic packets: on_validated_packet only ever fires for a
ValidatedPacket decoded from bytes this EMG Band actually sent over BLE.

Usage:
    python scripts/run_emg_band_receiver.py [--scan-timeout 10] [--debug]

--debug enables app.etl.receiver.discovery's TEMPORARY per-advertisement
debug logging (see that module's _discover_address) — prints every BLE
device Bleak sees during the scan, not just Vikzar ones, along with
exactly which name/service-UUID check passed or failed for each. Use
this to diagnose a BLEDeviceNotFoundError when a device is confirmed
visible to Bleak (e.g. via tests/scan_ble.py) but still rejected here.
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import sys
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(_REPO_ROOT))

from app.etl.emg_band_receiver import create_emg_band_receiver  # noqa: E402
from app.etl.validation import ValidatedPacket  # noqa: E402

logger = logging.getLogger("run_emg_band_receiver")


def _print_validated_packet(packet: ValidatedPacket) -> None:
    print(
        f"[seq={packet.sequence_number}] packet_type={packet.packet_type} "
        f"device_timestamp_ms={packet.device_timestamp_ms} "
        f"channels={dict(packet.raw_channels)}"
    )


async def _run(scan_timeout_seconds: float) -> None:
    print(f"Scanning for an EMG Band (timeout={scan_timeout_seconds:.0f}s)...")
    handle = await create_emg_band_receiver(
        _print_validated_packet, scan_timeout_seconds=scan_timeout_seconds
    )
    print(f"Connected to EMG Band at {handle.address}. Streaming — press Ctrl+C to stop.")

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
        help="Maximum seconds to scan for an advertising EMG Band before giving up.",
    )
    parser.add_argument(
        "--debug",
        action="store_true",
        help="Enable discovery's temporary per-advertisement debug logging (see module docstring).",
    )
    args = parser.parse_args()

    logging.basicConfig(
        level=logging.DEBUG if args.debug else logging.INFO,
        format="%(asctime)s %(levelname)-7s %(name)s: %(message)s",
    )

    try:
        asyncio.run(_run(args.scan_timeout))
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
