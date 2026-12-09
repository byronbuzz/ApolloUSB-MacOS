"""Login entry point. Console can quit independently of its mixer."""
import ctypes
import os
import plistlib
import signal
import subprocess
import sys
import time
from pathlib import Path

# On a cold boot the two FX3 boards may still need their volatile images.
# Wait on registry state, without opening either USB device or setting its clock.
def twin_registered():
    data = subprocess.check_output(["/usr/sbin/ioreg", "-a", "-r", "-c", "UADResearchOcto"])
    if not data.strip():
        return False
    return any(board.get("idVendor") == 0x2B5A and board.get("idProduct") == 2
               and board.get("UADUSBRegistrationStatus") == 0
               and board.get("UADUSBAudioInitStatus") == 0
               for board in plistlib.loads(data))

VENDOR = "/Library/Application Support/Universal Audio/Apollo/UA Mixer Engine.app/Contents/MacOS/UA Mixer Engine"
CONSOLE = "/Applications/Universal Audio/UAD Console.app"


proc_pidpath = ctypes.CDLL("/usr/lib/libproc.dylib").proc_pidpath
proc_pidpath.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32]


def listener():
    result = subprocess.run(["/usr/sbin/lsof", "-nP", "-Fpu", "-iTCP:4710", "-sTCP:LISTEN"],
                            stdout=subprocess.PIPE, text=True)
    rows = [line for line in result.stdout.splitlines() if line.startswith(("p", "u"))]
    if len(rows) != 2 or not rows[0].startswith("p"):
        return None, None
    pid = int(rows[0][1:])
    if rows[1] != f"u{os.getuid()}":
        return pid, None
    buf = ctypes.create_string_buffer(4096)
    if proc_pidpath(pid, buf, len(buf)) <= 0:
        return pid, None
    return pid, os.fsdecode(buf.value)


def running(name):
    return subprocess.run(["/usr/bin/pgrep", "-u", str(os.getuid()), "-x", name],
                          stdout=subprocess.DEVNULL).returncode == 0


def start(stage):
    while not twin_registered():
        time.sleep(1)
    launcher = Path(__file__).with_name("start_private_twin_mixer.py")
    engine = None
    reopen = False
    while True:
        owner, path = listener()
        if path == VENDOR:
            # Console can start the installed engine explicitly during login.
            # Hand off only this user's stock listener, while Logic is closed.
            if running("Logic Pro"):
                time.sleep(2)
                continue
            reopen |= running("UAD Console")
            if engine and engine.poll() is None:
                engine.terminate()
                engine.wait()
            engine = None
            if listener() == (owner, VENDOR):
                print(f"Releasing stock Console listener {owner}", flush=True)
                try:
                    os.kill(owner, signal.SIGTERM)
                except ProcessLookupError:
                    pass
                while listener() == (owner, VENDOR):
                    time.sleep(0.2)
            continue
        if engine is None and owner is None:
            engine = subprocess.Popen([sys.executable, str(launcher), stage])
        if engine is not None:
            if owner == engine.pid and path == str(Path(stage)/"UA Mixer Engine.app/Contents/MacOS/UA Mixer Engine"):
                print(f"Twin Mixer Engine owns Console listener {owner}", flush=True)
                if reopen:
                    subprocess.run(["/usr/bin/open", "-a", CONSOLE], check=True)
                return engine.wait()
            if engine.poll() is not None:
                return engine.returncode
        time.sleep(0.2)


if __name__ == "__main__":
    raise SystemExit(start(sys.argv[1]))
