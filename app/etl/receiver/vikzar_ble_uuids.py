"""
Vikzar wearable GATT UUIDs and advertised-name conventions — shared by
the Smart Pod and the EMG Band.

Mirrors firmware/vikzar-pod-firmware/components/vikzar_ble/include/
vikzar_ble_uuids.h (128-bit UUIDs) and vikzar_ble_gap.c/Kconfig.projbuild
(advertised name format) — the only two firmware-side sources of truth
for how a Vikzar wearable identifies itself over BLE. These are frozen,
already-implemented values on real firmware, not assumptions. The VSDS/
VDTS service and characteristic UUIDs are genuinely device-agnostic:
firmware routes packets to them by packet_type (see
vikzar_ble_transport_routing.c), not by which physical device sent the
packet, so both the Smart Pod and EMG Band projects register the exact
same GATT service table — only the advertised name prefix differs per
device role.

This module intentionally only covers what laptop integration currently
needs: discovering a wearable and subscribing to its Sensor Data and
Heartbeat characteristics. The Command & Sync characteristic UUID is
included for completeness (any BLE-aware code referencing "the VSDS
service" should see its full characteristic set) but nothing in this
phase writes to it — time sync and capture control are out of scope
here (see vdpp.py's module docstring).
"""

from __future__ import annotations

# All Vikzar custom UUIDs share the 128-bit base
# 7B9E0000-6F34-4B2B-A1A8-8F0E4D2C0000 and only differ in the third
# byte group's low byte (e.g. 7B9E0001-... for VSDS).

# Vikzar Sensor Data Service (VSDS)
VSDS_SERVICE_UUID = "7b9e0001-6f34-4b2b-a1a8-8f0e4d2c0000"
VSDS_STREAM_CHARACTERISTIC_UUID = "7b9e0002-6f34-4b2b-a1a8-8f0e4d2c0000"  # NOTIFY, SENSOR_DATA
VSDS_CMD_SYNC_CHARACTERISTIC_UUID = "7b9e0003-6f34-4b2b-a1a8-8f0e4d2c0000"  # WRITE/INDICATE, unused this phase

# Vikzar Telemetry Service (VDTS)
VDTS_SERVICE_UUID = "7b9e0010-6f34-4b2b-a1a8-8f0e4d2c0000"
VDTS_HEARTBEAT_CHARACTERISTIC_UUID = "7b9e0011-6f34-4b2b-a1a8-8f0e4d2c0000"  # READ/NOTIFY, HEARTBEAT
VDTS_DEVICE_METADATA_CHARACTERISTIC_UUID = "7b9e0012-6f34-4b2b-a1a8-8f0e4d2c0000"  # READ, unused this phase

# Advertised local name prefixes, per firmware's build_device_name()
# (vikzar_ble_gap.c, shared by both projects) and vikzar_config's
# vikzar_config_ble_device_name_prefix(): "VKZ-POD-L-XXXX" /
# "VKZ-POD-R-XXXX" for the Smart Pod, "VKZ-EMG-L-XXXX" / "VKZ-EMG-R-XXXX"
# for the EMG Band, where XXXX is derived from the device's own BLE MAC
# address (not predictable in advance). Each prefix matches either
# laterality — "discover one Smart Pod" / "discover one EMG Band" (see
# discovery.py) does not need to distinguish left/right to find a single
# device of that role.
SMART_POD_ADVERTISED_NAME_PREFIX = "VKZ-POD-"
EMG_BAND_ADVERTISED_NAME_PREFIX = "VKZ-EMG-"

# Full, laterality-specific prefixes — the exact string
# vikzar_config_ble_device_name_prefix() returns before "-XXXX" is
# appended (confirmed in vikzar_config.c: "VKZ-POD-L"/"VKZ-POD-R" for
# the Smart Pod, "VKZ-EMG-L"/"VKZ-EMG-R" for the EMG Band — the
# laterality letter is part of the prefix itself, not a separate
# segment). Used by discover_all_wearables() (discovery.py) to
# distinguish all four possible production devices from one scan pass,
# where SMART_POD_ADVERTISED_NAME_PREFIX/EMG_BAND_ADVERTISED_NAME_PREFIX
# above (role-only, either laterality) are not precise enough.
SMART_POD_LEFT_ADVERTISED_NAME_PREFIX = "VKZ-POD-L-"
SMART_POD_RIGHT_ADVERTISED_NAME_PREFIX = "VKZ-POD-R-"
EMG_BAND_LEFT_ADVERTISED_NAME_PREFIX = "VKZ-EMG-L-"
EMG_BAND_RIGHT_ADVERTISED_NAME_PREFIX = "VKZ-EMG-R-"

# --------------------------------------------------------------------- #
# TEMPORARY prototype hardware compatibility.                            #
# --------------------------------------------------------------------- #
# The current EMG Band prototype's firmware advertises as the fixed,
# literal name below rather than under EMG_BAND_ADVERTISED_NAME_PREFIX
# yet (confirmed against real hardware: discoverable and connectable via
# Bleak, correct VSDS service/characteristic UUIDs, but rejected by
# discover_emg_band_address() before this constant existed, since the
# name didn't start with "VKZ-EMG-"). This is a real hardware fact about
# today's prototype firmware, not a design decision — it is an EXACT
# name (no laterality segment exists in it yet), never a prefix, and is
# accepted ADDITIONALLY to, never instead of,
# EMG_BAND_ADVERTISED_NAME_PREFIX — see discover_emg_band_address() in
# discovery.py for where it's actually used. Deliberately NOT threaded
# into discover_all_wearables()'s laterality-aware, multi-device
# production path (_resolve_wearable_device_id) — assigning this
# unlateralized name to either left_emg_band or right_emg_band would be
# guessing information the advertisement doesn't carry, not resolving
# it from real data.
#
# Remove this constant, and its one use in discover_emg_band_address(),
# once EMG Band firmware ships the production VKZ-EMG-L-XXXX /
# VKZ-EMG-R-XXXX naming convention (see firmware/vikzar-emg-firmware's
# README/vikzar_config for that firmware-side change) — production
# discovery behavior (this file's other constants, and every Smart Pod
# path) is completely unaffected by this constant's presence or removal.
EMG_BAND_PROTOTYPE_ADVERTISED_NAMES = frozenset({"VIKZAR_EMG_STRAP_1"})
