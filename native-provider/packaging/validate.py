"""Exercise the actual expanded packages without target privileges or device activation."""
import argparse
import json
import os
import plistlib
import stat
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path
from build import (AGENT, DAEMON, ENGINE, FIRMWARE, HERE, LIVE, NATIVE, ORIGINAL, OUT,
                   PROVIDER, SUPPORT, SYSTEM, TARGETS, copy, inventory, sha)

STATE = Path("Library/Application Support/ApolloUSB-0.5.8")
INPUT = Path("Library/Application Support/ApolloUSB-Firmware")
RESULT = []

def passed(message):
    print("PASS",message,flush=True)
    RESULT.append(message)

def call(*args, fail=None, env=None):
    p = subprocess.run(args,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,env=env)
    if fail is None and p.returncode or fail is not None and (p.returncode == 0 or fail not in p.stdout):
        raise ValueError(f"{args}: {p.returncode}\n{p.stdout}")
    return p.stdout

def configure(root,m):
    for t in TARGETS:
        (root/t.parent).mkdir(parents=True,exist_ok=True)
    copy(ORIGINAL,root/SYSTEM)
    copy(LIVE/ENGINE,root/ENGINE)
    for p in m["signed_prerequisites"]:
        copy(p,root/p[1:])
    for p in m["prerequisites"]:
        if not (root/p[1:]).exists():
            copy(p, root/p[1:])

def snapshot(root):
    result = {}
    for t in TARGETS:
        path = root/t
        entries = []
        for p in (path,*sorted(path.rglob("*"))):
            s = p.lstat()
            v = os.readlink(p) if p.is_symlink() else sha(p) if p.is_file() else None
            entries.append((str(p.relative_to(root)),stat.S_IMODE(s.st_mode),s.st_uid,s.st_gid,v))
        result[str(t)] = entries
    return result

def audit_b(scripts,m):
    allowed = {"manifest.json", "release.rb","postinstall"}
    for t in (PROVIDER,AGENT,DAEMON,SUPPORT):
        for rel,entry in m['installed']['/'+str(t)].items():
            if t == SUPPORT and (rel.startswith("UA Mixer Engine.app") or rel.startswith("Startup/Firmware")):
                continue
            if entry[0] != 'd':
                p = Path('kit/common')/t
                allowed.add(str(p if rel == '.' else p/rel))
    actual = {str(p.relative_to(scripts)) for p in scripts.rglob('*') if not p.is_dir() or p.is_symlink()}
    assert actual == allowed,actual ^ allowed
    for p in scripts.rglob("*"):
        if not p.is_file():
            continue
        data=p.read_bytes()
        for bad in (b'/Users/',b'/Library/Developer/',b'/Applications/Xcode',b'physical-0.3.0',b'/opt/homebrew',b'/usr/bin/python'):
            assert bad not in data,(p,bad)
        for ref in (NATIVE/"build").glob('*.ref'):
            marker=ref.read_bytes()[8:16]
            if len(marker)==8 and any(marker):
                assert marker not in data and marker[::-1] not in data,p
    passed("Package B contains only the explicit project file allowlist. No UA asset, saved board identity, Python or development path was found.")

def main():
    if not __debug__ or os.geteuid() == 0:
        raise RuntimeError("Run unprivileged with Python assertions enabled")
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-host',action='store_true',help='also compare read-only native monitor lookup with the running reference')
    args=parser.parse_args()
    m = json.loads((OUT/'manifest.json').read_text())
    with tempfile.TemporaryDirectory(prefix="apollo-release-") as temp:
        tmp = Path(temp).resolve()
        profiles = '(version 1)(allow default)(deny file-read* (subpath "/Users") (subpath "/opt/homebrew") (subpath "/Library/Developer") (subpath "/Applications/Xcode.app"))(deny file-write* (subpath "/Library") (subpath "/Applications") (subpath "/Users"))'
        env = {'PATH':'/usr/bin:/bin:/usr/sbin:/sbin', 'LC_ALL':'C','HOME':str(tmp),
               'DEVELOPER_DIR':'/nonexistent-developer','CODESIGN_ALLOCATE':'/nonexistent-allocator',
               'TMPDIR':str(tmp)}
        snapshots=[]
        packs={}
        for variant in ['B-Patching','A-Private']:
            pkg=OUT/f'ApolloUSB-0.5.8-{variant}.pkg'
            dst=tmp/variant
            call('/usr/sbin/pkgutil','--expand-full',pkg,dst)
            dist=ET.parse(dst/'Distribution').getroot()
            assert dist.find('options').get('hostArchitectures')=='arm64'
            assert set(p.name for p in dst.iterdir())=={'Deployment.pkg','Distribution','Resources'}
            assert sha(next((dst/'Resources').rglob('Installation.txt'))) == sha(OUT/'INSTALL.txt')
            assert set(p.name for p in (dst/'Resources').rglob('*') if p.is_file()) == {'Installation.txt','Activation.txt'}
            component=dst/'Deployment.pkg'
            info=ET.parse(component/'PackageInfo').getroot()
            assert info.get('auth')=='root' and info.get('version')=='0.5.8' and info.get('install-location')=='/'
            assert info.find('scripts/postinstall').get('file')=='./postinstall'
            assert set(p.name for p in component.iterdir())=={'Scripts','PackageInfo'}
            scripts=component/'Scripts'
            assert sha(scripts/'manifest.json') == sha(OUT/'manifest.json')
            assert sha(scripts/'release.rb') == m['manager_sha256']
            assert sha(scripts/'postinstall') == m['postinstall_sha256']
            assert os.access(scripts/'postinstall',os.X_OK)
            call(scripts/'postinstall',pkg,'/',str(tmp),fail='Select the running startup volume')
            call(scripts/'postinstall',pkg,'/','/',fail='Administrator privileges required')
            unsigned=subprocess.run(['/usr/sbin/pkgutil','--check-signature',pkg],stdout=subprocess.PIPE,text=True)
            assert 'no signature' in unsigned.stdout
            plistlib.loads(call('/usr/sbin/installer','-showChoicesXML','-pkg',pkg,'-target','/').encode())
            passed(f"{variant} is a native Installer package with a root postinstall and the shared pinned manifest. Installer parsed its choices.")
            if variant.startswith('B'):
                audit_b(scripts,m)
            packs[variant]=scripts
        assert inventory(packs['B-Patching']/'kit/common')[0]==inventory(packs['A-Private']/'kit/common')[0]
        for variant,scripts in packs.items():
            root=tmp/('target-'+variant)
            configure(root,m)
            old=inventory(root/SYSTEM)
            def deploy(action,fail=None,source=scripts):
                return call('/usr/bin/sandbox-exec','-p',profiles,'/usr/bin/ruby','--disable-gems',
                            source/'release.rb',action,'--offline-root',root,fail=fail,env=env)
            if variant.startswith('B'):
                probe=tmp/'incompatible-host'
                probe.mkdir()
                copy(scripts/'release.rb',probe/'release.rb')
                incompatible=json.loads((scripts/'manifest.json').read_text())
                incompatible['compatibility']['build']='another-build'
                (probe/'manifest.json').write_text(json.dumps(incompatible))
                deploy('install',source=probe,fail='Unverified macOS build')
                passed("An incompatible macOS build was rejected during preflight.")
                driver=root/SYSTEM/'Contents/Info.plist'
                original=driver.read_bytes()
                driver.write_bytes(original+b' ')
                deploy('install',fail='Component differs')
                driver.write_bytes(original)
                engine=root/ENGINE/'Contents/MacOS/UA Mixer Engine'
                with engine.open('r+b') as f:
                    f.seek(100); before=f.read(1); f.seek(100); f.write(bytes([before[0]^1]))
                deploy('install',fail='Component differs')
                with engine.open('r+b') as f:
                    f.seek(100);f.write(before)
                deploy('install',fail='Supply verified')
                (root/INPUT).mkdir()
                for name in FIRMWARE:
                    copy(NATIVE.parent/'private/firmware'/name,root/INPUT/name)
                image=root/INPUT/'Satellite.bin'
                raw=image.read_bytes()
                image.write_bytes(raw[:-1])
                deploy('install',fail='Unknown or missing file')
                image.write_bytes(raw)
                assert not (root/STATE).exists() and not (root/PROVIDER).exists()
                passed("Modified stock kext, modified stock engine, missing FX3 input and wrong firmware each failed before deployment.")
            if variant.startswith('A'):
                (root/'disabled-for-test').touch()
            deploy('install')
            deploy('verify',source=root/STATE)
            deploy('install')
            alternate=next(v for k,v in packs.items() if k!=variant)
            deploy('install',source=alternate)
            assert (root/'disabled-for-test').exists()
            snap=snapshot(root)
            snapshots.append(snap)
            for t in TARGETS:
                for path,mode,uid,gid,_ in snap[str(t)]:
                    assert uid==os.getuid() and gid==os.getgid()
                    p=root/path
                    if not p.is_symlink():
                        assert mode==m['permissions']['/'+str(t)][str(p.relative_to(root/t))]
            for p in m['signed_results']:
                call('/usr/bin/codesign','--verify','--deep','--strict',root/p[1:])
                result=call('/usr/bin/codesign','-dvvv',root/p[1:])
                assert 'CDHash='+m['cdhashes'][p]+'\n' in result
            for p in (AGENT,DAEMON):
                call('/usr/bin/plutil','-lint',root/p)
            passed(f"{variant} installed, verified all files/signatures/Unix modes, and repeated installation against its own rollback state.")
            # Simulate interruption after a subset of atomic target moves.
            if variant.startswith('A'):
                (root/STATE/'complete').unlink()
                for t in (AGENT,DAEMON):
                    (root/t).rename(root/STATE/'new'/t)
            else:
                guard=root/AGENT
                raw=guard.read_bytes()
                guard.write_bytes(raw+b' ')
                deploy('rollback',fail='Component differs',source=root/STATE)
                assert (root/PROVIDER).exists()
                guard.write_bytes(raw)
            deploy('rollback',source=root/STATE)
            assert inventory(root/SYSTEM)==old and not (root/STATE).exists() and (root/'disabled-for-test').exists() == variant.startswith('A')
            assert all(not (root/t).exists() for t in TARGETS if t!=SYSTEM)
            passed(f"{variant} restored the original signed UA bundle and login policy in the offline target.")
        assert snapshots[0]==snapshots[1]
        count=sum(len(entries) for entries in snapshots[0].values())
        passed(f"Independent whole-installation comparison matched all {count} directories, links and files, including content, modes and fixture ownership.")
        # Run the ported monitor preference writer using temporary homes, always without starting an engine.
        launcher = packs['B-Patching']/'kit/common'/SUPPORT/'mixer.rb'
        smoke = """
require ARGV.shift
home = ARGV.shift
seed_gain(home, '-52.0')
ini = home + '/Library/Preferences/Universal Audio/UA Mixer Engine.ini'
read = -> { REXML::Document.new(File.binread(ini)).root }
raise unless read.call.elements['VALUE'].attributes['val'] == '-52.0'
seed_gain(home, '-37.5')
raise unless read.call.get_elements("VALUE[@name='kPropCRMonitorLevel']").length == 1
raise unless read.call.elements['VALUE'].attributes['val'] == '-37.5'
"""
        call('/usr/bin/sandbox-exec','-p',profiles,'/usr/bin/ruby','--disable-gems','-e',smoke,launcher,tmp/'Mixer Home',env=env)
        boards = {
            "twin":dict(idVendor=11098,idProduct=2,UADUSBRegistrationStatus=0,UADUSBAudioInitStatus=0),
            "octo":dict(idVendor=11098,idProduct=6,UADUSBRegistrationStatus=0)}
        for devices,ready in [([],False),([boards["octo"]],False),([boards["twin"]],True),
                              ([boards["twin"],boards["octo"]],True),([dict(boards["twin"],UADUSBAudioInitStatus=1)],False)]:
            fixture=tmp/'registration.plist'
            fixture.write_bytes(plistlib.dumps(devices))
            call('/usr/bin/ruby','--disable-gems','-e',
                 "require ARGV.shift; abort unless registered_xml?(File.read(ARGV.shift)).to_s == ARGV.shift",
                 launcher,fixture,str(ready).lower(),env=env)
        passed("Mixer admission fixtures passed for an empty bus, OCTO alone, Twin alone, both boards, and a Twin awaiting audio initialization.")
        if args.reference_host:
            native=packs['B-Patching']/'kit/common'/SUPPORT/'system-inventory'
            legacy=Path.home()/'Library/Application Support/ApolloUSBResearch/build'
            level=call(native,'--twin-monitor-level').strip()
            reference=call(legacy/'system-inventory','--twin-monitor-level',legacy/'physical-0.3.0-twin.ref').strip()
            assert level==reference
            passed(f"Read-only reference host check: dynamic Twin lookup and the existing saved-reference reader both returned {level} dB. No engine was started and no gain was written.")
        passed("Packaged monitor preference writer correctly seeded an empty private home and updated an existing gain without a duplicate.")
    report = '# Offline verification of ApolloUSB 0.5.8\n\n'+'\n'.join('- '+item for item in RESULT)
    report += ('\n\nDeployment ran with system Ruby under a sandbox denying access to user homes, Homebrew, Xcode and developer tools. '
               'The two target roots were disposable and unprivileged. macOS Installer parsed each outer package. '
               'The installed ownership policy is root:wheel. Actual privileged chown, launchctl mutation, kernel approval, restart, '
               'login and audio on a fresh Mac require a coordinated installation. The offline launchd policy adapter used a fixture file.\n')
    report += '\n## Reference identities\n\n| Installed component | SHA-256 of executable | Native CDHash |\n|---|---|---|\n'
    for t,exe in [(SYSTEM,'UAD2System'),(PROVIDER,'UADUSBProvider'),(SUPPORT/'UA Mixer Engine.app','UA Mixer Engine'),
                  (SUPPORT/'Startup/apollo-usb-boot',None),(SUPPORT/'system-inventory',None)]:
        group = SUPPORT if str(t).startswith(str(SUPPORT)) else t
        rel = (t/'Contents/MacOS'/exe if exe else t).relative_to(group)
        h = m['installed']['/'+str(group)][str(rel)][1]
        report += f"| {t.name} | `{h}` | `{m['cdhashes']['/'+str(t)]}` |\n"
    report += ('\nBoth routes use the retained 0.5.8 provider and boot helper. Package B applies five verified edits to the pinned ARM64 Mixer Engine slice, '
               'adds two keys to the stock driver plist and ad-hoc signs the two bundles. The signed driver and engine match the reference copies in Package A. '
               'The installed stock engine remains at its official location. The nested PACE bundle and firmware bytes compare to their originals.\n\n'
               'The shell entry point, system Ruby and its standard libraries, codesign, ditto, launchctl, IOKit and CoreFoundation come from macOS. '
               'The engine links the installed UA SDK, logging, plugin and crash-reporting frameworks. The SDK also links the GUI framework. '
               'The installer checks all five plus Console, its Mixer Helper, Meter, the UA kext loader and the stock launch plists. '
               'The Aqua job uses sandbox-exec, ioreg, lsof, pgrep, libproc and open. It selects the login account recorded on the target. '
               'The provider reads board identity at attachment. The monitor guard selects the registered model-16 DUO and cross-checks its mixer GUID. '
               'Fresh private session files are generated on the destination. No user session or authorization data is distributed.\n\n'
               'The outer packages have distinct identifiers and receipts, and are unsigned. Apple packaging tools include build-time archive metadata. '
               'The release pins the installed bytes and the checksums of these two delivered containers.\n')
    (OUT/'VERIFICATION.md').write_text(report)
    outputs=sorted([*OUT.glob('*.pkg'),OUT/'manifest.json',OUT/'INSTALL.txt',OUT/'VERIFICATION.md'])
    (OUT/'SHA256SUMS').write_text(''.join(f'{sha(f)}  {f.name}\n' for f in outputs))

if __name__=='__main__':
    main()
