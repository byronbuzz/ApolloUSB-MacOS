"""The installed launch daemon owns both FX3 boards while running."""
import fcntl
from pathlib import Path

def claim_loader():
    path = Path("/Library/Application Support/ApolloUSBResearch/Startup/loader.lock")
    try:
        lock = path.open("rb")
    except FileNotFoundError:
        return None
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        lock.close()
        raise SystemExit("Automatic FX3 startup owns the devices.")
    return lock
