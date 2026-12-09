"""Stage the model-16 USB admission changes in a private ARM64 Mixer Engine slice."""
import argparse
import hashlib
import plistlib
import tarfile
import struct
import subprocess
import tempfile
from pathlib import Path


program = Path("/Library/Application Support/Universal Audio/Apollo/UA Mixer Engine.app"
               "/Contents/MacOS/UA Mixer Engine")
build = Path(__file__).resolve().parents[1] / "build"
vendor_sha256 = "8452b6066fe8c03592ba088fc08ca07333b88477a419f2fbb9b24bd108f5586a"

# File offsets within __TEXT of this pinned ARM64 slice, based at 0x100000000.
# The connection-mode switch indexes the public model number minus three.
changes = [
    (0xa5260, [0xd293ffb7], [0xd297ffb7]),  # include bit 13 in the model mask
    (0x5d48b8 + 13 * 4, [1], [3]),          # model 16 selects USB
    (0xa55d4,
     [0xd2800008, 0xb8687aa9, 0x91000508, 0xeb16011f,
      0x7a493004, 0x54ffff81, 0x6b09001f, 0x1a9f17e0],
     [0xb84046a9,  # next: ldr w9, [x21], #4  (stock card table)
      0x6b09001f,  # cmp w0, w9
      0x540000a0,  # b.eq result
      0x710006d6,  # subs w22, w22, #1
      0x54ffff81,  # b.ne next
      0xb9400669,  # ldr w9, [x19, #4]        (UAD2DeviceInfo model)
      0x7100413f,  # cmp w9, #16               (genuine USB Twin)
      0x1a9f17e0]),  # result: cset w0, eq
]

# UADeviceManager creates two macOS audio control interfaces. Index zero is
# TCAT PAL and index one is UAD2PcieInterface, which calls the UAD2System SDK.
# The USB provider already serves that same SDK. Keep mode 3 visible to
# Console and select index one for it during both initial setup and rescan.
for offset in (0x8ce10, 0x93edc):
    changes.append((offset,
        [0x7100081f, 0x52800028, 0x5a880508, 0x7100041f, 0x1a8803e1],
        [0x7100041f,  # cmp w0, #1
         0x5a9f03e8,  # csetm w8, ne   (FW -> 0, otherwise -1)
         0x51000809,  # sub w9, w0, #2
         0x7100053f,  # cmp w9, #1     (unsigned range: modes 2 and 3)
         0x5a888501]))  # csneg w1, w8, w8, hi

parser = argparse.ArgumentParser()
parser.add_argument("--bundle", action="store_true", help="also archive a verified private ARM64 research app")
args = parser.parse_args()

if hashlib.sha256(program.read_bytes()).hexdigest() != vendor_sha256:
    raise SystemExit("Installed Mixer Engine differs from the pinned release")
with tempfile.TemporaryDirectory(dir=build) as work:
    thin = Path(work) / "engine"
    subprocess.run(["lipo", program, "-thin", "arm64", "-output", thin], check=True)
    image = bytearray(thin.read_bytes())
    for offset, old, new in changes:
        fmt = f"<{len(old)}I"
        if struct.unpack_from(fmt, image, offset) != tuple(old):
            raise SystemExit(f"Unexpected Mixer Engine bytes at {offset:#x}")
        struct.pack_into(fmt, image, offset, *new)
    # Preserve the data-only slice for comparison with earlier builds.
    candidate = Path(work) / "engine.arm64"
    candidate.write_bytes(image)
    candidate.chmod(0o600)
    candidate.replace(build / "twin-mixer-engine.arm64")
    if args.bundle:
        original = program.parents[2]
        app = Path(work) / original.name
        subprocess.run(["codesign", "--verify", "--deep", "--strict", original], check=True)
        subprocess.run(["ditto", original, app], check=True)
        executable = app / program.relative_to(original)
        executable.write_bytes(image)
        entitlements = Path(work) / "entitlements.plist"
        def read_entitlements(bundle):
            return subprocess.check_output(["codesign", "-d", "--entitlements", "-", "--xml", bundle])
        entitlements.write_bytes(read_entitlements(original))
        subprocess.run(["codesign", "--force", "--sign", "-", "--timestamp=none",
                        "--preserve-metadata=identifier,flags", "--entitlements", entitlements, app], check=True)
        subprocess.run(["codesign", "--verify", "--strict", "--deep", app], check=True)
        if plistlib.loads(read_entitlements(app)) != plistlib.loads(entitlements.read_bytes()):
            raise SystemExit("Private engine entitlements differ")
        verified = executable.read_bytes()
        for offset, _, new in changes:
            if struct.unpack_from(f"<{len(new)}I", verified, offset) != tuple(new):
                raise SystemExit("Signed engine lost a staged instruction")
        archive = Path(work) / "twin-mixer-engine-arm64.tar"
        with tarfile.open(archive, "w") as out:
            out.add(app, arcname=app.name)
        archive.chmod(0o600)
        archive.replace(build / archive.name)
        print("Verified and archived the private Mixer Engine bundle")
print("Staged Twin USB model selection for the pinned ARM64 Mixer Engine")
