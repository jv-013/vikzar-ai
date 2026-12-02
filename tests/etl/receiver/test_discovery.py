"""Tests for Smart Pod and EMG Band BLE discovery.

The pure filter predicates (_matches_smart_pod_advertisement /
_matches_emg_band_advertisement) are tested directly, with no bleak I/O
involved. discover_smart_pod_address/discover_emg_band_address
themselves are tested with BleakScanner.find_device_by_filter mocked —
no physical BLE hardware exists to scan for — mirroring
test_bleak_transport.py's established approach to testing bleak-backed
code.
"""

from __future__ import annotations

from unittest.mock import AsyncMock, MagicMock, patch

import pytest

from app.etl.receiver.discovery import (
    LEFT_EMG_BAND_DEVICE_ID,
    LEFT_SMART_POD_DEVICE_ID,
    RIGHT_EMG_BAND_DEVICE_ID,
    RIGHT_SMART_POD_DEVICE_ID,
    _matches_emg_band_advertisement,
    _matches_smart_pod_advertisement,
    _resolve_wearable_device_id,
    discover_all_wearables,
    discover_emg_band_address,
    discover_smart_pod_address,
)
from app.etl.receiver.exceptions import BLEDeviceNotFoundError
from app.etl.receiver.vikzar_ble_uuids import (
    EMG_BAND_PROTOTYPE_ADVERTISED_NAMES,
    VSDS_SERVICE_UUID,
)

PROTOTYPE_EMG_BAND_NAME = next(iter(EMG_BAND_PROTOTYPE_ADVERTISED_NAMES))

OTHER_UUID = "0000ffe1-0000-1000-8000-00805f9b34fb"


@pytest.mark.parametrize(
    "name,service_uuids,expected",
    [
        ("VKZ-POD-L-4A2F", [VSDS_SERVICE_UUID], True),
        ("VKZ-POD-R-9901", [VSDS_SERVICE_UUID], True),
        # UUID case must not matter (bleak's own casing is inconsistent
        # across platforms).
        ("VKZ-POD-L-4A2F", [VSDS_SERVICE_UUID.upper()], True),
        # Name matches but service UUID doesn't advertise VSDS.
        ("VKZ-POD-L-4A2F", [OTHER_UUID], False),
        # Service UUID matches but name doesn't have the Smart Pod prefix.
        ("SomeOtherDevice", [VSDS_SERVICE_UUID], False),
        # Neither matches.
        ("SomeOtherDevice", [OTHER_UUID], False),
        # No advertised name at all.
        (None, [VSDS_SERVICE_UUID], False),
    ],
)
def test_matches_smart_pod_advertisement(name, service_uuids, expected) -> None:
    assert _matches_smart_pod_advertisement(name, service_uuids) is expected


@pytest.mark.parametrize(
    "name,service_uuids,expected",
    [
        ("VKZ-EMG-L-8B10", [VSDS_SERVICE_UUID], True),
        ("VKZ-EMG-R-0021", [VSDS_SERVICE_UUID], True),
        ("VKZ-EMG-L-8B10", [OTHER_UUID], False),
        ("SomeOtherDevice", [VSDS_SERVICE_UUID], False),
        (None, [VSDS_SERVICE_UUID], False),
        # TEMPORARY prototype hardware compatibility (see
        # vikzar_ble_uuids.EMG_BAND_PROTOTYPE_ADVERTISED_NAMES) —
        # accepted additionally to, never instead of, the production
        # VKZ-EMG- prefix above.
        (PROTOTYPE_EMG_BAND_NAME, [VSDS_SERVICE_UUID], True),
        # The prototype name still requires the real VSDS service UUID —
        # name alone is not sufficient, same defensive requirement as
        # the production convention.
        (PROTOTYPE_EMG_BAND_NAME, [OTHER_UUID], False),
    ],
)
def test_matches_emg_band_advertisement(name, service_uuids, expected) -> None:
    assert _matches_emg_band_advertisement(name, service_uuids) is expected


def test_smart_pod_and_emg_band_predicates_do_not_cross_match() -> None:
    """The name prefix is what distinguishes the two roles — the VSDS
    service UUID is shared/device-agnostic (see vikzar_ble_uuids.py), so
    a Smart Pod's advertisement must never satisfy the EMG Band
    predicate and vice versa."""
    assert _matches_smart_pod_advertisement("VKZ-EMG-L-8B10", [VSDS_SERVICE_UUID]) is False
    assert _matches_emg_band_advertisement("VKZ-POD-L-4A2F", [VSDS_SERVICE_UUID]) is False


def test_prototype_emg_band_name_never_satisfies_the_smart_pod_predicate() -> None:
    """The prototype-name compatibility is scoped to the EMG Band
    predicate only — it must never accidentally make a prototype EMG
    Band discoverable as a Smart Pod."""
    assert _matches_smart_pod_advertisement(PROTOTYPE_EMG_BAND_NAME, [VSDS_SERVICE_UUID]) is False


@pytest.mark.asyncio
async def test_discover_returns_address_of_matching_device() -> None:
    fake_device = MagicMock()
    fake_device.address = "AA:BB:CC:DD:EE:FF"
    fake_device.name = "VKZ-POD-L-4A2F"

    with patch(
        "app.etl.receiver.discovery.BleakScanner.find_device_by_filter",
        new=AsyncMock(return_value=fake_device),
    ):
        address = await discover_smart_pod_address(device_id="smart_pod", scan_timeout_seconds=1.0)

    assert address == "AA:BB:CC:DD:EE:FF"


@pytest.mark.asyncio
async def test_discover_raises_when_nothing_found_before_timeout() -> None:
    with patch(
        "app.etl.receiver.discovery.BleakScanner.find_device_by_filter",
        new=AsyncMock(return_value=None),
    ):
        with pytest.raises(BLEDeviceNotFoundError):
            await discover_smart_pod_address(device_id="smart_pod", scan_timeout_seconds=1.0)


@pytest.mark.asyncio
async def test_discover_emg_band_returns_address_of_matching_device() -> None:
    fake_device = MagicMock()
    fake_device.address = "11:22:33:44:55:66"
    fake_device.name = "VKZ-EMG-L-8B10"

    with patch(
        "app.etl.receiver.discovery.BleakScanner.find_device_by_filter",
        new=AsyncMock(return_value=fake_device),
    ):
        address = await discover_emg_band_address(device_id="emg_band", scan_timeout_seconds=1.0)

    assert address == "11:22:33:44:55:66"


@pytest.mark.asyncio
async def test_discover_emg_band_raises_when_nothing_found_before_timeout() -> None:
    with patch(
        "app.etl.receiver.discovery.BleakScanner.find_device_by_filter",
        new=AsyncMock(return_value=None),
    ):
        with pytest.raises(BLEDeviceNotFoundError):
            await discover_emg_band_address(device_id="emg_band", scan_timeout_seconds=1.0)


@pytest.mark.asyncio
async def test_discover_emg_band_accepts_the_prototype_advertised_name() -> None:
    """TEMPORARY prototype hardware compatibility, proven at the level
    that actually matters: discover_emg_band_address() — used by
    app.etl.emg_band_receiver.create_emg_band_receiver(), the real
    receiver run against real hardware — must resolve a real address for
    a device advertising the prototype name, not just raise
    BLEDeviceNotFoundError before ever attempting a connection."""
    fake_device = MagicMock()
    fake_device.address = "AA:11:BB:22:CC:33"
    fake_device.name = PROTOTYPE_EMG_BAND_NAME

    async def _find_device_by_filter(filter_fn, timeout):
        # Mirrors real BleakScanner.find_device_by_filter's contract:
        # invoke the real predicate this module builds, not a stub, so
        # this test exercises the same filter production code uses.
        advertisement_data = MagicMock()
        advertisement_data.service_uuids = [VSDS_SERVICE_UUID]
        return fake_device if filter_fn(fake_device, advertisement_data) else None

    with patch(
        "app.etl.receiver.discovery.BleakScanner.find_device_by_filter",
        new=AsyncMock(side_effect=_find_device_by_filter),
    ):
        address = await discover_emg_band_address(device_id="emg_band", scan_timeout_seconds=1.0)

    assert address == "AA:11:BB:22:CC:33"


# --------------------------------------------------------------------- #
# discover_all_wearables — multi-device, graceful-degradation discovery #
# --------------------------------------------------------------------- #


@pytest.mark.parametrize(
    "name,service_uuids,expected_device_id",
    [
        ("VKZ-POD-L-4A2F", [VSDS_SERVICE_UUID], LEFT_SMART_POD_DEVICE_ID),
        ("VKZ-POD-R-9901", [VSDS_SERVICE_UUID], RIGHT_SMART_POD_DEVICE_ID),
        ("VKZ-EMG-L-8B10", [VSDS_SERVICE_UUID], LEFT_EMG_BAND_DEVICE_ID),
        ("VKZ-EMG-R-0021", [VSDS_SERVICE_UUID], RIGHT_EMG_BAND_DEVICE_ID),
        ("VKZ-POD-L-4A2F", [OTHER_UUID], None),  # name matches, no VSDS UUID
        ("SomeOtherDevice", [VSDS_SERVICE_UUID], None),
        (None, [VSDS_SERVICE_UUID], None),
    ],
)
def test_resolve_wearable_device_id(name, service_uuids, expected_device_id) -> None:
    assert _resolve_wearable_device_id(name, service_uuids) == expected_device_id


def test_resolve_wearable_device_id_does_not_recognize_the_prototype_name() -> None:
    """Deliberate, documented scope limit (see
    _LATERALITY_PREFIX_TO_DEVICE_ID's own docstring): the prototype EMG
    Band name carries no laterality segment, so
    discover_all_wearables()/_resolve_wearable_device_id() must not
    guess a side for it — only discover_emg_band_address() (which needs
    no laterality) accepts it."""
    assert _resolve_wearable_device_id(PROTOTYPE_EMG_BAND_NAME, [VSDS_SERVICE_UUID]) is None


def _fake_found(entries):
    """entries: list of (address, name) -> {address: (fake_device, fake_adv)}."""
    result = {}
    for address, name in entries:
        device = MagicMock()
        device.address = address
        device.name = name
        adv = MagicMock()
        adv.local_name = name
        adv.service_uuids = [VSDS_SERVICE_UUID]
        result[address] = (device, adv)
    return result


@pytest.mark.asyncio
async def test_discover_all_wearables_finds_all_four_devices() -> None:
    entries = [
        ("AA:AA:AA:AA:AA:AA", "VKZ-POD-L-0001"),
        ("BB:BB:BB:BB:BB:BB", "VKZ-POD-R-0002"),
        ("CC:CC:CC:CC:CC:CC", "VKZ-EMG-L-0003"),
        ("DD:DD:DD:DD:DD:DD", "VKZ-EMG-R-0004"),
    ]
    with patch(
        "app.etl.receiver.discovery.BleakScanner.discover",
        new=AsyncMock(return_value=_fake_found(entries)),
    ):
        result = await discover_all_wearables(scan_timeout_seconds=1.0)

    assert result == {
        LEFT_SMART_POD_DEVICE_ID: "AA:AA:AA:AA:AA:AA",
        RIGHT_SMART_POD_DEVICE_ID: "BB:BB:BB:BB:BB:BB",
        LEFT_EMG_BAND_DEVICE_ID: "CC:CC:CC:CC:CC:CC",
        RIGHT_EMG_BAND_DEVICE_ID: "DD:DD:DD:DD:DD:DD",
    }


@pytest.mark.asyncio
async def test_discover_all_wearables_graceful_degradation_partial_topology() -> None:
    """1 Pod + 1 EMG — the minimum production topology — must resolve
    correctly with only two of the four possible entries present."""
    entries = [
        ("AA:AA:AA:AA:AA:AA", "VKZ-POD-L-0001"),
        ("CC:CC:CC:CC:CC:CC", "VKZ-EMG-L-0003"),
    ]
    with patch(
        "app.etl.receiver.discovery.BleakScanner.discover",
        new=AsyncMock(return_value=_fake_found(entries)),
    ):
        result = await discover_all_wearables(scan_timeout_seconds=1.0)

    assert result == {
        LEFT_SMART_POD_DEVICE_ID: "AA:AA:AA:AA:AA:AA",
        LEFT_EMG_BAND_DEVICE_ID: "CC:CC:CC:CC:CC:CC",
    }


@pytest.mark.asyncio
async def test_discover_all_wearables_returns_empty_dict_when_nothing_found() -> None:
    with patch(
        "app.etl.receiver.discovery.BleakScanner.discover",
        new=AsyncMock(return_value={}),
    ):
        result = await discover_all_wearables(scan_timeout_seconds=1.0)

    assert result == {}


@pytest.mark.asyncio
async def test_discover_all_wearables_ignores_unrecognized_devices() -> None:
    entries = [
        ("AA:AA:AA:AA:AA:AA", "VKZ-POD-L-0001"),
        ("EE:EE:EE:EE:EE:EE", "SomeUnrelatedDevice"),
    ]
    with patch(
        "app.etl.receiver.discovery.BleakScanner.discover",
        new=AsyncMock(return_value=_fake_found(entries)),
    ):
        result = await discover_all_wearables(scan_timeout_seconds=1.0)

    assert result == {LEFT_SMART_POD_DEVICE_ID: "AA:AA:AA:AA:AA:AA"}


@pytest.mark.asyncio
async def test_discover_all_wearables_keeps_first_on_duplicate_device_id() -> None:
    """Two devices both advertising as e.g. VKZ-POD-L- (a misconfigured
    pair, or two left pods) must not crash discovery — the first one
    seen wins and the rest are logged, not silently overwritten
    non-deterministically."""
    entries = [
        ("AA:AA:AA:AA:AA:AA", "VKZ-POD-L-0001"),
        ("FF:FF:FF:FF:FF:FF", "VKZ-POD-L-0002"),
    ]
    with patch(
        "app.etl.receiver.discovery.BleakScanner.discover",
        new=AsyncMock(return_value=_fake_found(entries)),
    ):
        result = await discover_all_wearables(scan_timeout_seconds=1.0)

    assert result == {LEFT_SMART_POD_DEVICE_ID: "AA:AA:AA:AA:AA:AA"}
