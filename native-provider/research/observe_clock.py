"""Observe the current native Twin clock and HAL timeline without starting a stream."""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import select
import socket
import subprocess
import time

PATHS = {"/ClockLocked/value", "/ClockSource/value", "/SampleRate/value"}


def record(kind, **fields):
    print(json.dumps(dict(utc=datetime.now(timezone.utc).isoformat(), mono_ns=time.monotonic_ns(),
                          kind=kind, **fields), separators=(",", ":")), flush=True)


def sample(directory, tool, option="--clock-sample"):
    start = time.monotonic_ns()
    try:
        result = subprocess.run([directory / tool, option], capture_output=True,
                                text=True, timeout=4)
        record(tool, start_ns=start, status=result.returncode, values=result.stdout.strip(),
               diagnostic=result.stderr.strip())
    except (OSError, subprocess.TimeoutExpired) as error:
        record(tool, start_ns=start, error=str(error))


def system_clock_events(start, end):
    # Keep only the OS events that distinguish client overload, an IO clock
    # reset, a reported synchronization failure and a provider control error.
    predicate = ('(process == "coreaudiod" AND (eventMessage CONTAINS "Re-anchoring IO timeline" '
                 'OR eventMessage CONTAINS "TimeStampOutOfLine" OR eventMessage CONTAINS "Overload possibly")) '
                 'OR (process == "Logic Pro" AND (eventMessage CONTAINS "trying to synchronize Audio" '
                 'OR eventMessage CONTAINS "skipping cycle due to overload")) '
                 'OR (process == "kernel" AND eventMessage CONTAINS "UAD USB Twin")')
    fmt = "%Y-%m-%d %H:%M:%S"
    # log show interprets an unqualified date in the Mac's local timezone.
    cmd = ["/usr/bin/log", "show", "--start", start.astimezone().strftime(fmt),
           "--end", end.astimezone().strftime(fmt), "--style", "ndjson", "--predicate", predicate]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True) as proc:
        for line in proc.stdout:
            if not line.startswith("{"):
                continue
            event = json.loads(line)
            if "eventMessage" in event:
                record("system-log", event_time=event.get("timestamp"), message=event["eventMessage"])
        if proc.wait():
            record("system-log", status=proc.returncode)


def observe(directory, seconds, clock_probe="physical"):
    end = time.monotonic() + seconds
    sock = None
    try:
        sock = socket.create_connection(("127.0.0.1", 4710), timeout=1)
        for path in sorted(PATHS):
            sock.sendall(("subscribe " + path).encode() + b"\0")
    except OSError as error:
        record("Console", error=str(error))
        if sock:
            sock.close()
        sock = None
    buffer = b""
    next_sample = time.monotonic()
    try:
        while time.monotonic() < end:
            now = time.monotonic()
            if now >= next_sample:
                sample(directory, "twin-native-duplex")
                if clock_probe != "none":
                    option = "--physical-clock-sample" if clock_probe == "physical" else "--clock-sample"
                    sample(directory, "twin-audio-inventory", option)
                next_sample = now + 5
            delay = max(0, min(end, next_sample) - time.monotonic())
            if sock is None:
                time.sleep(delay)
                continue
            if not select.select([sock], [], [], delay)[0]:
                continue
            try:
                data = sock.recv(16384)
            except OSError as error:
                record("Console", error=str(error))
                data = b""
            if not data:
                record("Console", disconnected=True)
                sock.close()
                sock = None
                continue
            buffer += data
            while b"\0" in buffer:
                message, buffer = buffer.split(b"\0", 1)
                try:
                    event = json.loads(message)
                except (ValueError, UnicodeError):
                    continue
                if isinstance(event, dict) and event.get("path") in PATHS:
                    record("Console", event=event)
            if len(buffer) > 1048576:
                record("Console", error="unterminated message")
                sock.close()
                sock = None
    finally:
        if sock:
            sock.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path(__file__).resolve().parents[1] / "build")
    parser.add_argument("--seconds", type=int, default=600)
    parser.add_argument("--clock-probe", choices=("physical", "full", "none"), default="physical",
                        help="physical reads the Twin clock; full also calls UA selector 158; none uses HAL and Console")
    args = parser.parse_args()
    if not 1 <= args.seconds <= 7200:
        parser.error("duration must be 1 to 7200 seconds")
    start = datetime.now(timezone.utc)
    observe(args.build.resolve(), args.seconds, args.clock_probe)
    system_clock_events(start, datetime.now(timezone.utc))
