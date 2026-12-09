"""Prepare research bundles under build only. Never install or load a kext."""
from pathlib import Path
import hashlib
import os
import plistlib
import shutil
import subprocess
import tempfile
import tarfile

root = Path(__file__).resolve().parents[1]
out = root / "build"
stage = out / "stage"
original = root / "originals/UAD2System.kext"
stock_program = Path("Contents/MacOS/UAD2System")
pin = "4C2F2CCF-453F-3CA2-B9A7-37826E42D202"
provider_id = "local.research.UADUSBProvider"
identity = os.environ.get("UA_KEXT_SIGN_IDENTITY", "-")
def run(*args):
    subprocess.run(args, check=True)

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def store(path, obj):
    path.write_bytes(plistlib.dumps(obj, sort_keys=False))

if digest(original / stock_program) != "6119924181ced4febd32ef93c724951e4000386e52ac54ddc3564be0339b7864":
    raise SystemExit("Stock executable hash mismatch")
run("codesign", "--verify", "--deep", "--strict", original)
with tempfile.TemporaryDirectory(dir=out) as tmp:
    bundle_root = Path(tmp)
    stock = bundle_root / original.name
    run("ditto", original, stock)
    plist = stock / "Contents/Info.plist"
    info = plistlib.loads(plist.read_bytes())
    if info["CFBundleVersion"] != "12.0.0":
        raise SystemExit("Stock bundle version mismatch")
    info["OSBundleCompatibleVersion"] = "12.0.0"
    info["IOKitPersonalities"]["UAD2System"]["UADUSBResearchBuild"] = pin
    store(plist, info)
    provider = bundle_root / "UADUSBProvider.kext"
    macos = provider / "Contents/MacOS"
    macos.mkdir(parents=True)
    shutil.copy2(out / "UADUSBProvider", macos / "UADUSBProvider")
    symbols = subprocess.check_output(["nm", "-arch", "arm64e", macos / "UADUSBProvider"], text=True)
    required = {"__start", "__stop", "_kmod_info", "__ZN15UADResearchOcto10gMetaClassE",
                "__ZN18UADResearchManager10gMetaClassE"}
    if required - {line.split()[-1] for line in symbols.splitlines() if len(line.split()) == 3}:
        raise SystemExit("Missing SDK module entry points or IOKit metaclasses")
    dependencies = plistlib.loads((root / "link-test/Info.plist").read_bytes())["OSBundleLibraries"]
    def personality(name, parent):
        return dict(CFBundleIdentifier=provider_id, IOClass=name, IOProviderClass=parent,
                    IOMatchCategory=name)
    usb = personality("UADResearchOcto", "IOUSBHostInterface")
    usb.update(idVendor=0x2b5a, idProduct=6, bConfigurationValue=1, bInterfaceNumber=0)
    owner = personality("UADResearchManager", "com_uaudio_driver_UAD2System")
    owner["IOPropertyMatch"] = {"UADUSBResearchBuild": pin}
    store(provider / "Contents/Info.plist", dict(CFBundleIdentifier=provider_id,
          CFBundleName="UADUSBProvider", CFBundleExecutable="UADUSBProvider", CFBundlePackageType="KEXT",
          CFBundleVersion="0.5.8", CFBundleShortVersionString="0.5.8",
          CFBundleSupportedPlatforms=["MacOSX"], OSBundleLibraries=dependencies,
          IOKitPersonalities={"Research device manager": owner, "Satellite USB OCTO": usb,
                              "Apollo Twin USB DUO": dict(usb, idProduct=2)}))
    # Sign the top-level research copies only. The vendor's nested bundle and
    # every firmware/licence asset are kept byte-exact.
    for bundle in (stock, provider):
        run("codesign", "--force", "--sign", identity, "--timestamp=none", bundle)
        run("codesign", "--verify", "--strict", "--deep", bundle)
    for source in (original / "Contents/__Pace_Eden.bundle").rglob("*"):
        if source.is_file() and digest(source) != digest(stock / source.relative_to(original)):
            raise SystemExit("Nested vendor bundle differs")
    run("lipo", stock / stock_program, "-thin", "arm64e", "-output", out / "research-system.arm64e")
    collection = bundle_root / "research.kc"
    run(out / "check-collection", out / "board-boot.kc", collection, stock,
        out / "research-system.arm64e", provider, macos / "UADUSBProvider")
    entries = subprocess.check_output(["xcrun", "otool", "-l", collection], text=True)
    for bundle_id in (provider_id, info["CFBundleIdentifier"]):
        if f"entry_id {bundle_id} " not in entries:
            raise SystemExit(f"Missing fileset entry {bundle_id}")
    for arch in subprocess.check_output(["lipo", "-archs", original / stock_program], text=True).split():
        # Drop otool's path banner. Signing can change LINKEDIT and the load commands.
        # Compare the actual code section in every architecture.
        native_segment = "__TEXT_EXEC" if arch.startswith("arm") else "__TEXT"
        def instructions(program):
            lines = subprocess.check_output(["otool", "-arch", arch, "-s", native_segment, "__text",
                                            program], text=True).splitlines()[2:]
            if len(lines) < 32:
                raise SystemExit(f"Missing code section for {arch}")
            return lines
        if instructions(original / stock_program) != instructions(stock / stock_program):
            raise SystemExit(f"Staged {arch} instruction bytes differ from original")
    # Set deployment ownership in the archive without elevated privileges.
    # The standalone KC is a verification artifact and is deliberately outside it.
    archive = bundle_root / "install-bundles.tar"
    def deployment_owner(member):
        member.uid = member.gid = 0
        member.uname, member.gname = "root", "wheel"
        member.mode &= ~0o022
        return member
    with tarfile.open(archive, "w") as tar:
        for bundle in (stock, provider):
            tar.add(bundle, arcname=bundle.name, filter=deployment_owner)
    with tarfile.open(archive, "r") as tar:
        for item in tar:
            if item.uid or item.gid or item.mode & 0o022:
                raise SystemExit(f"Unexpected deployment ownership for {item.name}")
            if item.isfile() and hashlib.sha256(tar.extractfile(item).read()).hexdigest() != digest(bundle_root / item.name):
                raise SystemExit(f"Archive contents differ for {item.name}")
    files = sorted(p for p in bundle_root.rglob("*") if p.is_file())
    (bundle_root / "SHA256SUMS").write_text("".join(
        f"{digest(p)}  {p.relative_to(bundle_root)}\n" for p in files))
    # Only replace the designated reproducible build products.
    stage.mkdir(exist_ok=True)
    for source in (stock, provider, collection, archive, bundle_root / "SHA256SUMS"):
        dest = stage / source.name
        if dest.is_dir(): shutil.rmtree(dest)
        source.replace(dest)
print("Staged both research kexts, linked fileset and SHA256SUMS")
