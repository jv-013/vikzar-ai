import asyncio
from bleak import BleakScanner

async def main():
    print("Scanning for 10 seconds...\n")

    devices = await BleakScanner.discover(
        timeout=10,
        return_adv=True,
    )

    if not devices:
        print("No BLE devices found.")
        return

    for address, (device, adv) in devices.items():
        print("=" * 60)
        print("Name        :", device.name)
        print("Address     :", device.address)
        print("RSSI        :", adv.rssi)
        print("Local Name  :", adv.local_name)
        print("Service UUIDs:", adv.service_uuids)
        print()

asyncio.run(main())