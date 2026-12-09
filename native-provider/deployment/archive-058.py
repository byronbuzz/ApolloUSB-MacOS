"""Produce the provider-only Mac-mini-M4 preflight archive from a verified clean build."""
from pathlib import Path
import argparse
import hashlib
import plistlib
import subprocess
import tarfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("bundle", type=Path)
parser.add_argument("archive", type=Path)
args = parser.parse_args()
bundle = args.bundle
binary = Path("Contents/MacOS/UADUSBProvider")
files = {binary, Path("Contents/Info.plist"), Path("Contents/_CodeSignature/CodeResources")}
if bundle.name != "UADUSBProvider.kext" or bundle.is_symlink():
    raise SystemExit("Expected the staged USB provider bundle")
if hashlib.sha256((bundle / binary).read_bytes()).hexdigest() != "6e7b60fb3bb7d095a4f0beb14d5cf9e3bb1f8427c4db5366e49767f0330e628c":
    raise SystemExit("Provider executable differs from the 0.5.8 candidate")
info = plistlib.loads((bundle / "Contents/Info.plist").read_bytes())
if (info["CFBundleIdentifier"], info["CFBundleVersion"]) != ("local.research.UADUSBProvider", "0.5.8"):
    raise SystemExit("Incorrect provider identity")
subprocess.run(["/usr/bin/codesign", "--verify", "--deep", "--strict", bundle], check=True)
entries = [bundle, *sorted(bundle.rglob("*"))]
if any(p.is_symlink() for p in entries) or {p.relative_to(bundle) for p in entries if not p.is_dir()} != files:
    raise SystemExit("Unexpected provider bundle content")
with tarfile.open(args.archive, "x", format=tarfile.USTAR_FORMAT) as tar:
    for path in entries:
        name = path.relative_to(bundle.parent)
        member = tarfile.TarInfo(str(name))
        member.uname, member.gname = "root", "wheel"
        if path.is_dir():
            member.type, member.mode = tarfile.DIRTYPE, 0o755
            tar.addfile(member)
        else:
            member.mode = 0o755 if path == bundle / binary else 0o644
            member.size = path.stat().st_size
            with path.open("rb") as data:
                tar.addfile(member, data)
print(hashlib.sha256(args.archive.read_bytes()).hexdigest(), args.archive)
