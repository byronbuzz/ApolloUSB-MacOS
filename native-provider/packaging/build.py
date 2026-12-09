"""Build native packages from pinned offline artifacts. Run with system tools on the reference Mac."""
import argparse
import ast
import hashlib
import json
import os
import plistlib
import re
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
NATIVE = HERE.parent
OUT = NATIVE.parent / "releases/0.5.8"
SUPPORT = Path("Library/Application Support/ApolloUSBResearch")
SYSTEM = Path("Library/Extensions/UAD2System.kext")
PROVIDER = Path("Library/Extensions/UADUSBProvider.kext")
ENGINE = Path("Library/Application Support/Universal Audio/Apollo/UA Mixer Engine.app")
DAEMON = Path("Library/LaunchDaemons/local.research.ApolloUSBBoot.plist")
AGENT = Path("Library/LaunchAgents/local.research.UADTwinMixer.plist")
LIVE = Path("/")
ORIGINAL = NATIVE / "originals/UAD2System.kext"
PRIVATE_APP = Path.home() / "Library/Application Support/ApolloUSBResearch/build/mixer-live-049/UA Mixer Engine.app"
IDENTITY = "c4b3315a98d0384997fc0974b6f69053b40abf6c"
TAR_SHA = "dc67a8edf1e4a19fc488e110c4c5456692cbd0d9e39a6327c73fff6d5fdea2f8"
FIRMWARE = {"ApolloTwin.bin":"80ad9882af817d574a9fb5df2ac27f70e2d3b4e6947d738e08f8446367614da1",
            "Satellite.bin":"49a8ff175e9e4bafbc29dfd84fe0b7dbbdcac4c4d8d06687ae0f29f1f0e7bf3a"}
TARGETS = (SYSTEM, PROVIDER, SUPPORT, DAEMON, AGENT)

def run(*args):
    subprocess.run(args,check=True)

def output(*args):
    return subprocess.check_output(args,text=True).strip()

def sha(path):
    with path.open("rb") as src:
        h = hashlib.sha256()
        while block := src.read(1048576):
            h.update(block)
        return h.hexdigest()

def check(p, expected):
    if sha(p) != expected:
        raise ValueError(f"Unpinned input at {p}")

def copy(src,dest):
    dest.parent.mkdir(parents=True,exist_ok=True)
    run("/usr/bin/ditto","--noextattr","--noacl","--norsrc",src,dest)

def inventory(p):
    entries, modes = {}, {}
    for f in [p,*sorted(p.rglob("*"))]:
        rel = str(f.relative_to(p))
        if f.is_symlink():
            entries[rel] = ["l",os.readlink(f)]
        elif f.is_dir():
            entries[rel], modes[rel] = ["d"], 0o755
        else:
            entries[rel] = ["f",sha(f)]
            modes[rel] = 0o755 if f.stat().st_mode & 0o111 else 0o644
    return entries,modes

def patch_spec():
    # Execute only the data declarations in the existing, version-pinned recipe.
    recipe = NATIVE/"research/stage_twin_mixer.py"
    spec = subprocess.check_output(["git","show",IDENTITY+":native-provider/research/stage_twin_mixer.py"],cwd=NATIVE)
    if recipe.read_bytes() != spec:
        raise ValueError("Mixer patch recipe has changed")
    tree = ast.parse(spec)
    start = next(i for i,n in enumerate(tree.body) if isinstance(n,ast.Assign) and n.targets[0].id == "changes")
    data = {}
    exec(compile(ast.Module(tree.body[start:start+2],type_ignores=[]),str(recipe),"exec"),data)
    return data["changes"]

def external():
    apps = [Path("/Applications/Universal Audio")/f"{name}.app" for name in ("UAD Console","UAD Meter & Control Panel")]
    folders = apps + sorted(Path("/Library/Frameworks").glob("UAD-2 *.framework"))
    hashes = {}
    for folder in folders:
        exe = folder/"Contents/MacOS"/folder.stem if folder in apps else folder/"Versions/A"/folder.stem
        hashes[str(exe)] = sha(exe)
    loader = Path("/Library/Application Support/Universal Audio/boot/UAD2KextLoader.app")
    folders.append(loader)
    extra = [Path("/Library/LaunchAgents/com.uaudio.ua_mixer_engine.plist"),Path("/Library/LaunchDaemons/com.uaudio.UAD2KextLoader.plist"),
             Path("/Library/LaunchAgents/com.uaudio.uad-meter.plist"),
             loader/"Contents/MacOS/UAD2KextLoader",
             apps[0]/"Contents/Helpers/UA Mixer Helper.app/Contents/MacOS/UA Mixer Helper"]
    hashes.update({str(p):sha(p) for p in extra})
    return hashes, [str(x) for x in folders]

def common(root):
    archive = NATIVE/"build/candidate-0.5.8/provider.tar"
    check(archive,TAR_SHA)
    (root/PROVIDER.parent).mkdir(parents=True)
    run("/usr/bin/tar","-xf",archive,"-C",root/PROVIDER.parent)
    boot = NATIVE/"build/startup/apollo-usb-boot"
    check(boot,"434dc724a63facbc974d4a2bcf60cc487920e174df7012a46a21583caf40c8aa")
    copy(boot, root/SUPPORT/"Startup/apollo-usb-boot")
    (root/SUPPORT/"Startup/loader.lock").touch()
    copy(HERE/"mixer.rb", root/SUPPORT/"mixer.rb")
    run("xcrun","clang","-arch","arm64","-mmacosx-version-min=15.5","-O2","-std=c11","-Wall","-Wextra","-Werror",
        "system_inventory.c","usb_registry.c","usb_device.c","-framework","IOKit","-framework","CoreFoundation",
        "-o",root/SUPPORT/"system-inventory")
    copy(NATIVE/"startup"/DAEMON.name,root/DAEMON)
    (root/AGENT).parent.mkdir(parents=True)
    (root/AGENT).write_bytes(plistlib.dumps(dict(Label=AGENT.stem,LimitLoadToSessionType="Aqua",RunAtLoad=True,
        KeepAlive=dict(SuccessfulExit=False), ProgramArguments=["/usr/bin/ruby","--disable-gems","/"+str(SUPPORT/"mixer.rb")])))

def private(root, fw, app, driver):
    copy(driver,root/"UAD2System.kext")
    copy(app,root/"UA Mixer Engine.app")
    for name,digest in FIRMWARE.items():
        check(fw/name,digest)
        copy(fw/name,root/"Firmware"/name)

def manifest(com,priv,ref,record):
    copy(com,ref)
    copy(priv/"UAD2System.kext",ref/SYSTEM)
    copy(priv/"UA Mixer Engine.app",ref/SUPPORT/"UA Mixer Engine.app")
    copy(priv/"Firmware",ref/SUPPORT/"Startup/Firmware")
    engine = LIVE/ENGINE
    exe = engine/"Contents/MacOS/UA Mixer Engine"
    check(exe,"8452b6066fe8c03592ba088fc08ca07333b88477a419f2fbb9b24bd108f5586a")
    check(ref/SUPPORT/"UA Mixer Engine.app/Contents/MacOS/UA Mixer Engine","e6b704b8712f9643fb1f54ab3cb6cb99ab9cfe978ee39f1c36e25ed5fa8c4301")
    check(ref/PROVIDER/"Contents/MacOS/UADUSBProvider","6e7b60fb3bb7d095a4f0beb14d5cf9e3bb1f8427c4db5366e49767f0330e628c")
    check(ORIGINAL/"Contents/MacOS/UAD2System","6119924181ced4febd32ef93c724951e4000386e52ac54ddc3564be0339b7864")
    if record and inventory(ref/PROVIDER)[0] != inventory(LIVE/PROVIDER)[0]:
        raise ValueError("Archive and live provider differ")
    installed,modes = {},{}
    for t in TARGETS:
        installed["/"+str(t)], modes["/"+str(t)] = inventory(ref/t)
    modes["/"+str(SUPPORT)]["login.uid"] = 0o644
    for name in FIRMWARE:
        modes["/"+str(SUPPORT)]["Startup/Firmware/"+name] = 0o600
    image = exe.read_bytes()
    magic,count = struct.unpack_from(">II",image)
    if magic != 0xcafebabe:
        raise ValueError("Unrecognized universal binary")
    arm, = [(off,size) for cpu,sub,off,size,align in struct.iter_unpack(">IIIII",image[8:8+20*count]) if cpu == 0x100000c and sub == 0]
    prereq, signed = external()
    anchor = "\t\t</dict>\n\t</dict>\n\t<key>LSMinimumSystemVersion"
    sign_paths = [SYSTEM,PROVIDER,SUPPORT/"UA Mixer Engine.app",SUPPORT/"system-inventory",SUPPORT/"Startup/apollo-usb-boot"]
    cdhashes = {}
    for path in sign_paths:
        run("/usr/bin/codesign","--verify","--deep","--strict",ref/path)
        md = subprocess.run(["/usr/bin/codesign","-dvvv",ref/path],capture_output=True,check=True).stderr.decode()
        cdhashes["/"+str(path)] = re.search(r"^CDHash=(\w+)",md,re.M)[1]
    inputs = [HERE/name for name in ("build.py","validate.py","release.rb","mixer.rb","postinstall","INSTALL.txt")]
    inputs += [NATIVE/name for name in ("system_inventory.c","usb_device.c","usb_device.h","usb_registry.c","usb_registry.h",
                                         "startup/boot.c","startup/plan.py","startup/local.research.ApolloUSBBoot.plist",
                                         "research/stage_twin_mixer.py")]
    sources = {str(f.relative_to(NATIVE)):sha(f) for f in inputs}
    return dict(packaging_source_sha256=sources, helper_build_toolchain=output("xcrun","clang","--version").splitlines()[0],
        helper_build_sdk=output("xcrun","--show-sdk-version"), version="0.5.8", provider_source=IDENTITY,provider_archive_sha256=TAR_SHA,
        provider_uuid="94C5F6BF-7664-3D49-BCC7-38601A66531E", compatibility=dict(model="Mac16,10",
        architecture="arm64",macOS="26.3",build="25D125",kext="12.0.0 build 464 (arm64e)",
        mixer="11.9.0", meter="11.9.0", console="1.3.2 (1173)", FX3_origin="installed Windows UAD 12.0",
        devices=["2b5a:0001 -> 0002 Apollo Twin USB DUO", "2b5a:0004 -> 0006 Satellite USB OCTO"]),
        startup_sha256=sha(ref/SUPPORT/"Startup/apollo-usb-boot"),manager_sha256=sha(HERE/"release.rb"),
        postinstall_sha256=sha(HERE/"postinstall"),firmware=FIRMWARE, prerequisites=prereq, signed_prerequisites=signed,
        sources=dict(driver=inventory(ORIGINAL)[0], engine=inventory(engine)[0]), installed=installed, permissions=modes,
        ownership="root:wheel; login.uid is decimal target console uid followed by LF; symlink modes are OS-managed",
        signed_results=list(cdhashes),cdhashes=cdhashes,
        mixer_patch=dict(arm64_offset=arm[0],arm64_size=arm[1],arm64_sha256=hashlib.sha256(image[arm[0]:sum(arm)]).hexdigest(),edits=patch_spec()),
        kext_plist_insertions=[[anchor,"\t\t\t<key>UADUSBResearchBuild</key>\n\t\t\t<string>4C2F2CCF-453F-3CA2-B9A7-37826E42D202</string>\n"],
        ["</dict>\n</plist>","\t<key>OSBundleCompatibleVersion</key>\n\t<string>12.0.0</string>\n"]])

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--firmware",type=Path,default=NATIVE.parent/"private/firmware")
    parser.add_argument("--private-engine",type=Path,default=PRIVATE_APP)
    parser.add_argument("--private-driver",type=Path,default=LIVE/SYSTEM)
    parser.add_argument("--record-reference",action="store_true",help="maintainer operation: record reviewed release pins")
    args=parser.parse_args()
    os.chdir(NATIVE)
    os.umask(0o022)
    OUT.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        com=work/"common"
        priv=work/"private"
        common(com)
        private(priv,args.firmware,args.private_engine,args.private_driver)
        pins=manifest(com,priv,work/"reference",args.record_reference)
        encoded=json.dumps(pins,indent=1,sort_keys=True)+"\n"
        pinfile=HERE/"manifest.json"
        if args.record_reference:
            pinfile.write_text(encoded)
        if encoded != pinfile.read_text():
            raise ValueError("Release inputs or build outputs changed. Check identities before packaging.")
        resources=work/"Resources"
        copy(HERE/"INSTALL.txt",resources/"en.lproj/Installation.txt")
        (resources/"en.lproj/Activation.txt").write_text(
            "The verified driver files are on disk. To request macOS approval, open Terminal and run:\n\n"
            "sudo kmutil load -p /Library/Extensions/UAD2System.kext -p /Library/Extensions/UADUSBProvider.kext\n\n"
            "Approve the request in System Settings and restart through its prompt. After login, run:\n\n"
            'sudo /usr/bin/ruby --disable-gems "/Library/Application Support/ApolloUSB-0.5.8/release.rb" verify\n')
        for key in ("B-Patching","A-Private"):
            scripts=work/key
            copy(com,scripts/"kit/common")
            if key.startswith("A"):
                copy(priv,scripts/"kit/private")
            for f in ("manifest.json","release.rb","postinstall"):
                copy(HERE/f,scripts/f)
            name=f"ApolloUSB-0.5.8-{key}.pkg"
            folder=work/("product-"+key)
            folder.mkdir()
            identifier="local.research.apollousb."+key[0].lower()
            component=folder/"Deployment.pkg"
            run("/usr/bin/pkgbuild","--nopayload","--scripts",scripts,"--identifier",
                identifier,"--version","0.5.8","--install-location","/",component)
            dist=folder/"Distribution.xml"
            dist.write_text(f'''<?xml version="1.0"?>
<installer-gui-script minSpecVersion="2">
<title>ApolloUSB 0.5.8 — {key}</title>
<options customize="never" require-scripts="false" hostArchitectures="arm64"/>
<domains enable_localSystem="true" enable_currentUserHome="false" enable_anywhere="false"/>
<readme file="Installation.txt" mime-type="text/plain"/>
<conclusion file="Activation.txt" mime-type="text/plain"/>
<choices-outline><line choice="deploy"/></choices-outline>
<choice id="deploy" visible="false"><pkg-ref id="{identifier}"/></choice>
<pkg-ref id="{identifier}" version="0.5.8">Deployment.pkg</pkg-ref>
</installer-gui-script>\n''')
            run("/usr/bin/productbuild","--distribution",dist,"--resources",resources,"--package-path",folder,work/name)
            shutil.copyfile(work/name,OUT/name)
            (OUT/name).chmod(0o600 if key.startswith("A") else 0o644)
        shutil.copyfile(pinfile,OUT/"manifest.json")
        shutil.copyfile(HERE/"INSTALL.txt",OUT/"INSTALL.txt")

if __name__ == "__main__":
    main()
