from pathlib import Path
import hashlib,plistlib,subprocess
d=Path('/private/var/db/KernelExtensionManagement/AuxKC/CurrentAuxKC')
bundle='local.research.UADUSBProvider'
approved='21b1794292e144c610471ee3c76c9dd1ecdb6805'
expected='6e7b60fb3bb7d095a4f0beb14d5cf9e3bb1f8427c4db5366e49767f0330e628c'
uuid='94C5F6BF-7664-3D49-BCC7-38601A66531E'
def read(p):
    return plistlib.loads(p.read_bytes())
record=read(d/'com.apple.kcgen.instructions.plist')['kextsToBuild'][bundle]
if record['cdHash']!=approved or approved not in read(d/'com.apple.kcgen.uakl.plist')['UnsignedKernelExtensions']:
    raise SystemExit('0.5.8 approval not yet present in the next-boot records')
stashed=[k for k in d.glob('StashedExtensions/*/UADUSBProvider.kext') if read(k/'Contents/Info.plist').get('CFBundleVersion')=='0.5.8']
if len(stashed)!=1:raise SystemExit('Waiting for the 0.5.8 stashed bundle')
k=stashed[0]
subprocess.run(['codesign','--verify','--strict',str(k)],check=True)
f=k/'Contents/MacOS/UADUSBProvider'
assert hashlib.sha256(f.read_bytes()).hexdigest()==expected
assert subprocess.check_output(['xcrun','dwarfdump','--uuid',f],text=True).split()[1]==uuid
print('0.5.8 approved for next boot',uuid,expected,approved,sep='\n')
