#!/usr/bin/env python3
"""Volatile Cypress FX3 RAM loader for Apollo Twin USB and Satellite USB OCTO.
Dry-run by default. --execute requires hardware at the expected bootloader PID.
Images stay private and must originate from the user's legally installed UAD software.
"""
from __future__ import annotations
import argparse
import hashlib
import struct
import time
from pathlib import Path
import usb.core
import usb.backend.libusb1
import usb.util

ROOT = Path.home() / "Documents/ApolloUSB-macOS/private/firmware"
VID = 0x2B5A
BLOCK_SIZE = 2048
REPEAT_WRITES = 3
MODELS = {
    "twin": {
        "name": "Apollo Twin USB DUO",
        "image": "ApolloTwin.bin",
        "sha": "80ad9882af817d574a9fb5df2ac27f70e2d3b4e6947d738e08f8446367614da1",
        "size": 147448, "chunks": 74, "entry": 0x400118A0,
        "boot_pid": 0x0001, "live_pid": 0x0002,
    },
    "octo": {
        "name": "UAD-2 Satellite USB OCTO",
        "image": "Satellite.bin",
        "sha": "49a8ff175e9e4bafbc29dfd84fe0b7dbbdcac4c4d8d06687ae0f29f1f0e7bf3a",
        "size": 128404, "chunks": 65, "entry": 0x4000DF28,
        "boot_pid": 0x0004, "live_pid": 0x0006,
    },
}


def image_plan(model, image_dir=ROOT):
    spec = MODELS[model]
    raw = (image_dir / spec["image"]).read_bytes()
    if len(raw) != spec["size"] or hashlib.sha256(raw).hexdigest() != spec["sha"]:
        raise ValueError(f"{spec['name']} private firmware checksum/size mismatch")
    if raw[:2] != b"CY" or raw[3] != 0xB0:
        raise ValueError("Unrecognised Cypress FX3 image format")
    sections = []
    chunks = []
    offset = 4
    checksum = 0
    entry = None
    while offset + 8 <= len(raw):
        count, address = struct.unpack_from("<II", raw, offset)
        offset += 8
        if count == 0:
            entry = address
            break
        n = count * 4
        if offset + n > len(raw):
            raise ValueError("Truncated FX3 image section")
        segment = raw[offset:offset + n]
        offset += n
        checksum = (checksum + sum(struct.unpack("<" + str(count) + "I", segment))) & 0xFFFFFFFF
        sections.append((address, n))
        chunks.extend((address + i, segment[i:i + BLOCK_SIZE]) for i in range(0, n, BLOCK_SIZE))
    if offset + 4 != len(raw) or entry != spec["entry"]:
        raise ValueError("FX3 section layout or entry point differs from verified Windows image")
    if checksum != struct.unpack_from("<I", raw, offset)[0]:
        raise ValueError("Cypress FX3 trailing checksum mismatch")
    if len(chunks) != spec["chunks"]:
        raise ValueError("Unexpected FX3 firmware upload chunk count")
    return spec, sections, chunks, entry


def write_ram(device, address, data):
    n = device.ctrl_transfer(
        0x40, 0xA0, address & 0xFFFF, (address >> 16) & 0xFFFF, data, timeout=4000
    )
    if n != len(data):
        raise IOError(f"Short Cypress RAM write at {address:#x}: {n} / {len(data)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", choices=tuple(MODELS))
    parser.add_argument("--execute", action="store_true",
                        help="Explicitly upload firmware to volatile FX3 RAM")
    args = parser.parse_args()
    if args.execute:
        from fx3_loader_lock import claim_loader
        owner = claim_loader()  # Keep the descriptor until this invocation returns.
    spec, sections, chunks, entry = image_plan(args.model)
    print("Verified model:", spec["name"])
    print("Firmware:", spec["image"], "bytes:", spec["size"])
    print("Sections:", [(hex(a), n) for a, n in sections])
    print("Upload chunks:", len(chunks), "×", REPEAT_WRITES, "write repetitions; entry:", hex(entry))

    backend = usb.backend.libusb1.get_backend()
    if backend is None:
        raise RuntimeError("libusb 1.0 unavailable")
    loaders = list(usb.core.find(find_all=True, idVendor=VID, idProduct=spec["boot_pid"], backend=backend))
    live = list(usb.core.find(find_all=True, idVendor=VID, idProduct=spec["live_pid"], backend=backend))
    print(f"USB bootloaders: {len(loaders)}, operational units: {len(live)}")
    if not args.execute:
        print("DRY RUN PASSED: firmware validated; no USB writes.")
        return 0
    if len(loaders) != 1 or live:
        print("Refusing to send firmware: device is absent, ambiguous or already operational.")
        return 2

    dev = loaders[0]
    start = time.monotonic()
    try:
        for idx, (addr, block) in enumerate(chunks):
            for _ in range(REPEAT_WRITES):
                write_ram(dev, addr, block)
            if (idx + 1) % 16 == 0 or idx + 1 == len(chunks):
                print("RAM chunks uploaded:", idx + 1, "of", len(chunks), flush=True)
        print("Requesting FX3 RAM entry-point execution.", flush=True)
        try:
            write_ram(dev, entry, b"")
        except usb.core.USBError as exc:
            print("Execution-request response:", str(exc),
                  "(will verify actual device re-enumeration)", flush=True)
    finally:
        usb.util.dispose_resources(dev)

    for attempt in range(80):
        found = usb.core.find(idVendor=VID, idProduct=spec["live_pid"], backend=backend)
        if found:
            print(f"SUCCESS: {spec['name']} operational PID {spec['live_pid']:#06x}, "
                  f"USB bcd {found.bcdUSB:#06x} after {time.monotonic()-start:.2f}s")
            usb.util.dispose_resources(found)
            return 0
        time.sleep(0.5)
    print("FAILED: expected operational USB PID did not appear.")
    return 3


if __name__ == "__main__":
    raise SystemExit(main())
