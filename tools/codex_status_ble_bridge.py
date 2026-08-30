#!/usr/bin/env python3
"""Push sanitized Codex status directly to AI Passport over Bluetooth LE."""

from __future__ import annotations

import argparse
import asyncio
from pathlib import Path
import time
from typing import Any

from codex_status_bridge import encode_status
from codex_status_hook import default_state_path


DEVICE_NAME = "ARK Codex"
SERVICE_UUID = "7d3a0001-6c6f-4f43-8a52-4b434f444558"
STATUS_UUID = "7d3a0002-6c6f-4f43-8a52-4b434f444558"
HEARTBEAT_SECONDS = 2.0


def device_matches(device: Any, advertisement: Any) -> bool:
    """Match by service UUID first and use the public name as a fallback."""
    services = {
        value.lower() for value in (getattr(advertisement, "service_uuids", None) or [])
    }
    name = getattr(advertisement, "local_name", None) or getattr(device, "name", None)
    return SERVICE_UUID in services or name == DEVICE_NAME


async def find_device(scanner: Any, timeout: float) -> Any:
    return await scanner.find_device_by_filter(device_matches, timeout=timeout)


async def bridge_forever(path: Path, scan_timeout: float = 8.0) -> None:
    # Import lazily so protocol and status tests do not require Windows BLE.
    from bleak import BleakClient, BleakScanner

    print("ARK Codex direct Bluetooth bridge")
    print(f"State file: {path}")
    print("Turn on Bluetooth and open ARK Codex on the AI Passport.")
    while True:
        print("Searching for AI Passport...", flush=True)
        device = await find_device(BleakScanner, scan_timeout)
        if device is None:
            print("Not found; retrying.", flush=True)
            await asyncio.sleep(1.0)
            continue

        try:
            async with BleakClient(device) as client:
                print(f"Connected to {DEVICE_NAME} ({device.address})", flush=True)
                previous: bytes | None = None
                last_write = 0.0
                while client.is_connected:
                    packet = encode_status(path)
                    now = time.monotonic()
                    if packet != previous or now - last_write >= HEARTBEAT_SECONDS:
                        await client.write_gatt_char(STATUS_UUID, packet, response=True)
                        previous = packet
                        last_write = now
                    await asyncio.sleep(0.4)
        except asyncio.CancelledError:
            raise
        except Exception as error:
            print(f"Bluetooth link lost: {error}", flush=True)
        await asyncio.sleep(1.0)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--state-file", type=Path, default=default_state_path())
    parser.add_argument("--scan-timeout", type=float, default=8.0)
    args = parser.parse_args()
    try:
        asyncio.run(bridge_forever(args.state_file, args.scan_timeout))
    except KeyboardInterrupt:
        print("\nBluetooth bridge stopped.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
