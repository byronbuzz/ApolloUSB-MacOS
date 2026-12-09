"""Start the staged Twin Mixer Engine with the physical monitor level."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET


def main(stage):
    build = Path(__file__).resolve().parents[1] / "build"
    stage = stage.resolve(strict=True)
    if stage.parent != build:
        raise SystemExit("Expected a private Mixer Engine staging directory")
    app = stage / "UA Mixer Engine.app/Contents/MacOS/UA Mixer Engine"
    home = stage / "home"
    settings = home / "Library/Preferences/Universal Audio/UA Mixer Engine.ini"
    if app.resolve(strict=True) != app or settings.resolve() != settings:
        raise SystemExit("Private app or preferences redirected outside staging")

    # The engine recalls this property and may push it to the board before
    # its readback timer has established a baseline. Read selector 136 before
    # exec so an empty or old session cannot supply the initial gain.
    level = subprocess.check_output(
        [build / "system-inventory", "--twin-monitor-level", build / "physical-0.3.0-twin.ref"],
        text=True,
    ).strip()
    settings.parent.mkdir(parents=True, exist_ok=True)
    tree = ET.parse(settings) if settings.exists() else ET.ElementTree(ET.Element("PROPERTIES"))
    root = tree.getroot()
    if root.tag != "PROPERTIES":
        raise ValueError("Unrecognized private Mixer Engine preferences")
    key = "kPropCRMonitorLevel"
    entries = root.findall(f"./VALUE[@name='{key}']")
    if len(entries) > 1:
        raise ValueError("Duplicate monitor setting")
    entry = entries[0] if entries else ET.SubElement(root, "VALUE", name=key)
    if entry.get("val") != level:
        entry.set("val", level)
        with tempfile.NamedTemporaryFile(dir=settings.parent, delete=False) as output:
            try:
                tree.write(output, encoding="utf-8", xml_declaration=True)
                output.close()
                os.replace(output.name, settings)
            finally:
                Path(output.name).unlink(missing_ok=True)
    print(f"Twin monitor at engine startup: {level} dB", flush=True)
    os.environ["CFFIXED_USER_HOME"] = str(home)
    os.execv(app, [str(app), "-silent"])


if __name__ == "__main__":
    main(Path(sys.argv[1]))
