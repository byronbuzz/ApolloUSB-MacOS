"""Compare the concrete dispatch tables and callback ABI to UAD 12.0 build 464."""
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

stock, assembly, callback_assembly, provider, audio, mixer, duplex = sys.argv[1:]
generated = pathlib.Path(assembly).read_text()
with tempfile.TemporaryDirectory() as temp:
    thin = pathlib.Path(temp) / "stock.arm64e"
    subprocess.run(["lipo", stock, "-thin", "arm64e", "-output", thin], check=True)
    symbols = subprocess.check_output(["nm", "-n", thin], text=True)
    data = thin.read_bytes()

def table(symbol, count):
    address = int(re.search(r"^([0-9a-f]+) S " + symbol + "$", symbols, re.M)[1], 16) + 16
    offset = 32
    for _ in range(struct.unpack_from("<I", data, 16)[0]):
        cmd, size = struct.unpack_from("<II", data, offset)
        if cmd == 25:
            vm, length, fileoff, filesize = struct.unpack_from("<4Q", data, offset + 24)
            if vm <= address and address + count*8 <= vm + min(length, filesize):
                pointers = struct.unpack_from(f"<{count}Q", data, fileoff + address - vm)
                return [(pointer >> 32) & 0xffff for pointer in pointers]
        offset += size
    raise SystemExit(f"Stock {symbol} is outside file-backed segments")

for source, derived, base, count in (
    (assembly,"7OctoDSP","8CPcieDSP",14),
    (assembly,"10NativeOcto","11CPcieDevice",41),
    (audio,"12UsbTwinAudio","19CPcieAudioExtension",36),
    (mixer,"12UsbTwinMixer","16CPcieDeviceMixer",15)):
    generated = pathlib.Path(source).read_text()
    emitted = generated.split(f"__ZTV{derived}:", 1)[1].splitlines()
    slots = [line for line in emitted if "@AUTH(ia," in line][:count]
    actual = [int(re.search(r"@AUTH\(ia,(\d+),addr\)", line)[1]) for line in slots]
    if actual != table("__ZTV" + base, count) or any("pure_virtual" in line for line in slots):
        raise SystemExit(f"{derived} differs from the stock {count}-slot dispatch prefix")
dma_discriminator = table("__ZTV13CMacDMABuffer",5)[4]
duplex_code = pathlib.Path(duplex).read_text()
if not re.search(rf'movk\s+x\d+, #{dma_discriminator}, lsl #48.*?blraa',duplex_code,re.S):
    raise SystemExit("Native sample ring VirtualAddr dispatch differs from CMacDMABuffer")
if not re.search(r'mov\s+x\d+, #54535\s.*\n\s*blraa\s', pathlib.Path(callback_assembly).read_text()):
    raise SystemExit("Callback dispatch differs from CPcieDSP::_completeDescriptors at 0x11b44")
imports = subprocess.check_output(["nm", "-u", provider], text=True).splitlines()
ua = [name for name in imports if re.match(
    r"__ZN\d+(CUAOS|CUAD2DeviceMixer|CAllocator|CUAD2Object|CUAD2Device|CDeviceBus|CDeviceManager|CDMADescriptor|CMacSpinLock|com_uaudio_driver_)", name)]
exported = {line.split()[-1] for line in symbols.splitlines() if re.match(r"^\w+ [TSD] ", line)}
missing = set(ua) - exported
if missing or not ua:
    raise SystemExit(f"Missing stock exports {missing}")
print(f"Matched 41 board slots, 14 DSP slots, 36 audio slots, 15 mixer slots, native ring dispatch, descriptor callback ABI and {len(ua)} UA imports")
