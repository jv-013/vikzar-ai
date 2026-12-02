import asyncio
from bleak import BleakClient, BleakScanner

DEVICE_NAME = "VIKZAR_EMG_STRAP_1"


async def main():
    print(f"Looking for '{DEVICE_NAME}'...\n")

    device = await BleakScanner.find_device_by_filter(
        lambda d, adv: d.name == DEVICE_NAME,
        timeout=10,
    )

    if device is None:
        print("Device not found.")
        return

    print(f"Found: {device.address}")

    async with BleakClient(device) as client:
        print(f"Connected: {client.is_connected}")

        # Give macOS a moment to complete service discovery
        await asyncio.sleep(1)

        print("\n========== SERVICES ==========\n")

        if not client.services:
            print("No services discovered.")
            return

        for service in client.services:
            print(f"Service UUID: {service.uuid}")

            for characteristic in service.characteristics:
                print(f"  Characteristic: {characteristic.uuid}")
                print(f"    Properties: {characteristic.properties}")

                if characteristic.descriptors:
                    for descriptor in characteristic.descriptors:
                        print(f"      Descriptor: {descriptor.uuid}")

            print()

    print("\nDone.")


if __name__ == "__main__":
    asyncio.run(main())