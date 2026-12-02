"""
BLE discovery for a Vikzar wearable (Smart Pod or EMG Band).

`BleakBLETransport`/`VikzarSmartPodTransport`/`VikzarWearableTransport`
deliberately have no scanning capability of their own — they connect by
a pre-known address, supplied by the caller (see bleak_transport.py's
docstring: the address is a "hardware-specific unknown"). This module is
what resolves "the one Smart Pod (or EMG Band) that's currently
advertising" to a concrete address, so a caller can then build the
`address_by_device_id` mapping a transport needs.

Filtering strategy: requires BOTH the advertised local name to start
with the target role's known prefix AND the VSDS service UUID to be
present in the advertisement. Requiring both (not just one) is a
deliberate defensive choice — relying on name alone risks matching an
unrelated device that happens to share a naming convention, and relying
on service UUID alone risks matching some other Vikzar-adjacent device
that reuses the same base UUID space in the future (the VSDS service
UUID itself is shared by both the Smart Pod and EMG Band — see
vikzar_ble_uuids.py — so it alone cannot distinguish the two roles; the
name prefix is what does that). Matches either laterality (left or
right) prefix within a role — since resolving a *specific* known device
(e.g. via a MAC allowlist/roster for multi-device disambiguation) is not
implemented here; this is a known gap for future two-Smart-Pod- or
two-EMG-Band-per-player deployments, not solved by this module.
"""

from __future__ import annotations

import logging
from typing import Dict, FrozenSet, Iterable, Optional

from bleak import BleakScanner
from bleak.backends.device import BLEDevice
from bleak.backends.scanner import AdvertisementData

from .exceptions import BLEDeviceNotFoundError
from .vikzar_ble_uuids import (
    EMG_BAND_ADVERTISED_NAME_PREFIX,
    EMG_BAND_LEFT_ADVERTISED_NAME_PREFIX,
    EMG_BAND_PROTOTYPE_ADVERTISED_NAMES,
    EMG_BAND_RIGHT_ADVERTISED_NAME_PREFIX,
    SMART_POD_ADVERTISED_NAME_PREFIX,
    SMART_POD_LEFT_ADVERTISED_NAME_PREFIX,
    SMART_POD_RIGHT_ADVERTISED_NAME_PREFIX,
    VSDS_SERVICE_UUID,
)

logger = logging.getLogger(__name__)

LEFT_SMART_POD_DEVICE_ID = "left_smart_pod"
RIGHT_SMART_POD_DEVICE_ID = "right_smart_pod"
LEFT_EMG_BAND_DEVICE_ID = "left_emg_band"
RIGHT_EMG_BAND_DEVICE_ID = "right_emg_band"
"""Canonical logical device ids for the up-to-four-device production
topology (2 Smart Pods + 2 EMG Bands). discover_all_wearables() resolves
whatever's actually advertising to a subset of these four; every
production-pipeline module downstream (app.etl.production_pipeline)
imports these from here rather than redefining them, so there is exactly
one place a device_id string could ever drift from the name prefix that
produced it."""


def _matches_advertisement(
    name: Optional[str],
    service_uuids: Iterable[str],
    name_prefix: str,
    *,
    extra_exact_names: FrozenSet[str] = frozenset(),
) -> bool:
    """
    Pure predicate, independent of bleak's scanning I/O, so it can be
    unit tested without mocking BleakScanner.

    Args:
        name: The advertisement's local name (may be None if the device
            did not include one in this particular advertising packet).
        service_uuids: The advertisement's advertised service UUIDs.
        name_prefix: The role-specific advertised name prefix to match
            (SMART_POD_ADVERTISED_NAME_PREFIX or
            EMG_BAND_ADVERTISED_NAME_PREFIX).
        extra_exact_names: Additional exact (non-prefix) names accepted
            alongside name_prefix — see
            vikzar_ble_uuids.EMG_BAND_PROTOTYPE_ADVERTISED_NAMES for the
            one real caller of this today. Empty by default, so every
            existing caller that doesn't pass it is completely
            unaffected.
    """
    if name is None:
        return False
    if not (name.startswith(name_prefix) or name in extra_exact_names):
        return False
    normalized_uuids = {uuid.lower() for uuid in service_uuids}
    return VSDS_SERVICE_UUID.lower() in normalized_uuids


def _matches_smart_pod_advertisement(name: Optional[str], service_uuids: Iterable[str]) -> bool:
    """Backwards-compatible alias kept for existing callers/tests — see
    _matches_advertisement."""
    return _matches_advertisement(name, service_uuids, SMART_POD_ADVERTISED_NAME_PREFIX)


def _matches_emg_band_advertisement(name: Optional[str], service_uuids: Iterable[str]) -> bool:
    """Also accepts EMG_BAND_PROTOTYPE_ADVERTISED_NAMES — see that
    constant's docstring (vikzar_ble_uuids.py) for why this is temporary,
    additive, real-hardware-driven compatibility, not a redesign of the
    production naming convention this function still checks first."""
    return _matches_advertisement(
        name,
        service_uuids,
        EMG_BAND_ADVERTISED_NAME_PREFIX,
        extra_exact_names=EMG_BAND_PROTOTYPE_ADVERTISED_NAMES,
    )


async def _discover_address(
    *,
    device_id: str,
    role_label: str,
    name_prefix: str,
    scan_timeout_seconds: float,
    extra_exact_names: FrozenSet[str] = frozenset(),
) -> str:
    def _filter(device: BLEDevice, advertisement_data: AdvertisementData) -> bool:
        name = advertisement_data.local_name or device.name
        normalized_uuids = {uuid.lower() for uuid in advertisement_data.service_uuids}
        name_ok = name is not None and (
            name.startswith(name_prefix) or name in extra_exact_names
        )
        uuid_ok = VSDS_SERVICE_UUID.lower() in normalized_uuids
        # *** TEMPORARY DEBUG LOGGING -- remove once the real EMG Band
        # discovery-rejection root cause is confirmed and fixed. Fires
        # once per advertisement callback Bleak delivers, for every
        # nearby BLE device, not just Vikzar ones -- deliberately
        # verbose, deliberately DEBUG-only (see
        # scripts/run_emg_band_receiver.py's --debug flag) so normal INFO
        # runs are unaffected. Data is embedded directly in the message
        # (not passed via `extra=`) because logging.basicConfig()'s
        # default formatter silently drops `extra` fields -- a dict
        # payload here would print nothing useful. ***
        logger.debug(
            "discovery.candidate address=%s local_name=%r device_name=%r resolved_name=%r "
            "service_uuids=%s manufacturer_data_keys=%s service_data_keys=%s rssi=%s "
            "expected_name_prefix=%r expected_extra_exact_names=%s expected_service_uuid=%r "
            "name_check_passed=%s uuid_check_passed=%s overall_match=%s",
            device.address,
            advertisement_data.local_name,
            device.name,
            name,
            list(advertisement_data.service_uuids),
            list(advertisement_data.manufacturer_data.keys()),
            list(advertisement_data.service_data.keys()),
            advertisement_data.rssi,
            name_prefix,
            sorted(extra_exact_names),
            VSDS_SERVICE_UUID,
            name_ok,
            uuid_ok,
            name_ok and uuid_ok,
        )
        return name_ok and uuid_ok

    logger.info("Scanning for a %s (timeout=%.1fs)...", role_label, scan_timeout_seconds)
    device = await BleakScanner.find_device_by_filter(_filter, timeout=scan_timeout_seconds)
    if device is None:
        raise BLEDeviceNotFoundError(device_id)

    logger.info("Discovered %s %r at %s", role_label, device.name, device.address)
    return device.address


async def discover_smart_pod_address(
    *, device_id: str, scan_timeout_seconds: float = 10.0
) -> str:
    """
    Scan for one advertising Smart Pod and return its platform address.

    Args:
        device_id: The logical device id this discovery is being
            performed for (used only to build a clear error message —
            discovery itself has no notion of logical device ids, only
            what's currently advertising).
        scan_timeout_seconds: Maximum time to scan before giving up.

    Returns:
        The discovered device's platform address (a MAC address on
        Linux/Windows, an opaque platform UUID on macOS — bleak
        abstracts this difference; see BLEDevice.address).

    Raises:
        BLEDeviceNotFoundError: If no matching advertisement is seen
            within scan_timeout_seconds.
    """
    return await _discover_address(
        device_id=device_id,
        role_label="Smart Pod",
        name_prefix=SMART_POD_ADVERTISED_NAME_PREFIX,
        scan_timeout_seconds=scan_timeout_seconds,
    )


async def discover_emg_band_address(
    *, device_id: str, scan_timeout_seconds: float = 10.0
) -> str:
    """
    Scan for one advertising EMG Band and return its platform address.
    Same filtering strategy and caveats as discover_smart_pod_address —
    see this module's docstring.

    Also accepts EMG_BAND_PROTOTYPE_ADVERTISED_NAMES (currently
    "VIKZAR_EMG_STRAP_1") alongside the production
    EMG_BAND_ADVERTISED_NAME_PREFIX ("VKZ-EMG-") — see that constant's
    docstring in vikzar_ble_uuids.py for why: today's real EMG Band
    prototype firmware advertises under the fixed prototype name, not
    yet the production convention, confirmed against real hardware
    (discoverable, connectable, correct VSDS service/characteristic).
    This is additive, temporary hardware compatibility — the production
    naming convention is still matched first and remains the only name
    discover_smart_pod_address()/discover_all_wearables() recognize;
    nothing about Smart Pod discovery or the laterality-aware
    multi-device path changes.

    Args:
        device_id: The logical device id this discovery is being
            performed for (used only to build a clear error message).
        scan_timeout_seconds: Maximum time to scan before giving up.

    Returns:
        The discovered device's platform address.

    Raises:
        BLEDeviceNotFoundError: If no matching advertisement is seen
            within scan_timeout_seconds.
    """
    return await _discover_address(
        device_id=device_id,
        role_label="EMG Band",
        name_prefix=EMG_BAND_ADVERTISED_NAME_PREFIX,
        scan_timeout_seconds=scan_timeout_seconds,
        extra_exact_names=EMG_BAND_PROTOTYPE_ADVERTISED_NAMES,
    )


_LATERALITY_PREFIX_TO_DEVICE_ID: Dict[str, str] = {
    SMART_POD_LEFT_ADVERTISED_NAME_PREFIX: LEFT_SMART_POD_DEVICE_ID,
    SMART_POD_RIGHT_ADVERTISED_NAME_PREFIX: RIGHT_SMART_POD_DEVICE_ID,
    EMG_BAND_LEFT_ADVERTISED_NAME_PREFIX: LEFT_EMG_BAND_DEVICE_ID,
    EMG_BAND_RIGHT_ADVERTISED_NAME_PREFIX: RIGHT_EMG_BAND_DEVICE_ID,
}
"""Deliberately does NOT include EMG_BAND_PROTOTYPE_ADVERTISED_NAMES —
that name carries no laterality segment, so there is no non-fabricated
way to resolve it to left_emg_band vs. right_emg_band here. A prototype
EMG Band is therefore not yet discoverable via discover_all_wearables()
(the laterality-aware, multi-device production path used by
app.etl.production_pipeline); only the single-device
discover_emg_band_address() accepts it, where no laterality decision is
needed. This will resolve on its own once EMG Band firmware ships the
production VKZ-EMG-L-XXXX/VKZ-EMG-R-XXXX naming convention."""


def _resolve_wearable_device_id(name: Optional[str], service_uuids: Iterable[str]) -> Optional[str]:
    """
    Pure predicate, independent of bleak's scanning I/O: classifies one
    advertisement into one of the four canonical production device ids,
    or None if it isn't a recognized Vikzar wearable. Same "require both
    name prefix and VSDS service UUID" defensive strategy as
    _matches_advertisement — see this module's docstring.
    """
    if name is None:
        return None
    normalized_uuids = {uuid.lower() for uuid in service_uuids}
    if VSDS_SERVICE_UUID.lower() not in normalized_uuids:
        return None
    for prefix, device_id in _LATERALITY_PREFIX_TO_DEVICE_ID.items():
        if name.startswith(prefix):
            return device_id
    return None


def assigned_wearable_slot(name: str) -> str | None:
    return _resolve_wearable_device_id(name, [VSDS_SERVICE_UUID])


async def discover_assigned_wearables(
    names: Iterable[str], *, scan_timeout_seconds: float = 10.0
) -> dict[str, BLEDevice]:
    requested = set(names)
    matches: dict[str, BLEDevice] = {}
    devices = await BleakScanner.discover(timeout=scan_timeout_seconds, return_adv=True)
    for device, advertisement in devices.values():
        name = advertisement.local_name or device.name
        if name not in requested or _resolve_wearable_device_id(name, advertisement.service_uuids) is None:
            continue
        if name in matches:
            raise ValueError(f"More than one device advertises as {name}; check the assigned device IDs.")
        matches[name] = device
    missing = requested.difference(matches)
    if missing:
        raise BLEDeviceNotFoundError(", ".join(sorted(missing)))
    return matches


async def discover_all_wearables(*, scan_timeout_seconds: float = 10.0) -> Dict[str, str]:
    """
    Scan for whatever subset of the four production wearables (left/
    right Smart Pod, left/right EMG Band) is currently advertising, and
    return an address for each one found.

    Unlike discover_smart_pod_address/discover_emg_band_address (which
    stop at the FIRST match, since "discover one Smart Pod" has no
    notion of laterality), this scans for the full `scan_timeout_seconds`
    window and collects every distinct matching advertisement seen,
    classified by laterality-specific name prefix — the mechanism that
    makes the graceful-degradation topologies (1-4 devices, any
    combination) possible without any code change: this function simply
    returns fewer entries when fewer devices are present.

    Args:
        scan_timeout_seconds: How long to scan. Unlike the single-device
            discovery functions, this is a fixed window (not "stop as
            soon as found") — every device needs the same PHY-level
            chance to be seen at least once.

    Returns:
        A dict mapping each discovered device's canonical device_id
        (LEFT_SMART_POD_DEVICE_ID etc.) to its platform address. May be
        empty (nothing found) up to all four entries; never raises for
        an incomplete topology — evaluating whether what was found is
        *sufficient* to do anything useful is the caller's job (see
        app.etl.production_pipeline), not discovery's.
    """
    logger.info(
        "Scanning for all advertising Vikzar wearables (timeout=%.1fs)...",
        scan_timeout_seconds,
    )
    found = await BleakScanner.discover(timeout=scan_timeout_seconds, return_adv=True)

    resolved: Dict[str, str] = {}
    for device, advertisement_data in found.values():
        name = advertisement_data.local_name or device.name
        device_id = _resolve_wearable_device_id(name, advertisement_data.service_uuids)
        if device_id is None:
            continue
        if device_id in resolved:
            # "name" is deliberately not used as an `extra` key here —
            # it collides with LogRecord's own reserved `name` attribute
            # (the logger's name) and raises KeyError at log time.
            logger.warning(
                "discovery.duplicate_device_id",
                extra={
                    "device_id": device_id,
                    "advertised_name": name,
                    "address": device.address,
                },
            )
            continue
        resolved[device_id] = device.address
        logger.info("Discovered %s %r at %s", device_id, name, device.address)

    return resolved
