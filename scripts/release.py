#!/usr/bin/env python3
"""Baut die Firmware und legt sie samt manifest.json in SpoolDesk ab.

    scripts/release.py ~/projekte/spooldesk

SpoolDesk bietet die Version danach in den Einstellungen als Update an.
"""
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAX_SIZE = 0x1E0000


def main() -> None:
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    target = Path(sys.argv[1]).expanduser() / "app" / "firmware"
    version = re.search(r"^version = (\S+)$", (ROOT / "platformio.ini").read_text(), re.M).group(1)
    subprocess.run(["pio", "run", "-e", "esp32dev"], cwd=ROOT, check=True)
    data = (ROOT / ".pio/build/esp32dev/firmware.bin").read_bytes()
    if data.count(f"SDSCALE1;fw={version};".encode()) != 1:
        sys.exit("Kennung fehlt im Image oder passt nicht zur Version")
    if len(data) > MAX_SIZE:
        sys.exit("Image ist zu groß für die Partition")
    target.mkdir(parents=True, exist_ok=True)
    name = f"spooldesk-scale-{version}.bin"
    for old in target.glob("spooldesk-scale-*.bin"):
        if old.name != name:
            old.unlink()
    (target / name).write_bytes(data)
    (target / "manifest.json").write_text(json.dumps(
        {"version": version, "file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}, indent=2) + "\n")
    print(f"{target / name}: {len(data)} Byte")


if __name__ == "__main__":
    main()
