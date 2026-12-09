"""Emit offsets, addresses and pinned identities from the verified private loader."""
from pathlib import Path
import sys
import argparse

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "prototypes"))
import fx3_boot_usb as fx3

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("firmware_dir", type=Path)
firmware_dir = parser.parse_args().firmware_dir
print(f"static const unsigned repetitions = {fx3.REPEAT_WRITES};")
print(f"static const int vendor = {fx3.VID};")
for key in fx3.MODELS:
    spec, sections, chunks, _ = fx3.image_plan(key, firmware_dir)
    raw = (firmware_dir / spec["image"]).read_bytes()
    offset = 4
    i = 0
    print(f"static const Chunk {key}Chunks[] = {{")
    for address, size in sections:
        offset += 8
        for pos in range(0, size, fx3.BLOCK_SIZE):
            dest, block = chunks[i]
            if dest != address + pos or block != raw[offset + pos:offset + pos + len(block)]:
                raise ValueError("Transfer plan disagrees with original loader")
            print(f"    {{0x{dest:08x}, {offset+pos}, {len(block)}}},")
            i += 1
        offset += size
    assert i == len(chunks)
    print("};")
print("static const Model models[] = {")
for key, spec in fx3.MODELS.items():
    digest = ", ".join(hex(x) for x in bytes.fromhex(spec["sha"]))
    print('    {"%s", %d, %d, %d, 0x%x, {%s}, %sChunks, %d},' % (
        spec["image"], spec["boot_pid"], spec["live_pid"], spec["size"],
        spec["entry"], digest, key, spec["chunks"]))
print("};")
