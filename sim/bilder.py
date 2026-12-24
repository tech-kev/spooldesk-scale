#!/usr/bin/env python3
"""Rendert typische Anzeigen der Waage mit dem echten Anzeige-Code nach screenshots/anzeige.png."""
import json
import struct
import subprocess
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "sim" / "build"
SCALE, GAP, COLS = 3, 24, 3


def main() -> None:
    p = subprocess.Popen([OUT / "waage-sim"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    shots = []

    def say(line: str) -> None:
        p.stdin.write(line + "\n")
        p.stdin.flush()

    def shot(name: str) -> None:
        file = OUT / f"{name}.pbm"
        say(f"shot {file}")
        while not p.stdout.readline().startswith("shot"):
            pass
        shots.append(file)

    def show(**kw) -> None:
        say("rx " + json.dumps({"t": "show", **kw}, ensure_ascii=False))

    say("jitter 0")
    time.sleep(3)
    say("paired 0")
    shot("koppeln")
    say("paired 1")
    say("up")
    say('rx {"t":"welcome","v":1}')
    time.sleep(.1)
    shot("bereit")
    say("tag 4:a9:9e:3d:c7:2a:81")
    say("load 843")
    time.sleep(2.5)
    show(place=1, kind="spool", title="#42", l1="PETG Schwarz matt", l2="Rest 612 g")
    shot("spule")
    show(place=1, kind="unknown", title="Neuer Tag", l1="Spule in SpoolDesk", l2="auswählen")
    shot("neu")
    say("gone")
    say('rx {"t":"prompt","title":"Tag auflegen","l1":"für #42","l2":"PETG Schwarz matt","ttl":60}')
    shot("auflegen")
    say("otapct 64")
    shot("update")
    say("quit")
    p.wait()

    w, h = 128 * SCALE, 64 * SCALE
    rows = (len(shots) + COLS - 1) // COLS
    W, H = COLS * w + (COLS + 1) * GAP, rows * h + (rows + 1) * GAP
    img = bytearray(b"\x2a\x2d\x33" * (W * H))
    for i, file in enumerate(shots):
        bits = file.read_bytes().split(b"\n", 2)[2]
        ox, oy = GAP + (i % COLS) * (w + GAP), GAP + (i // COLS) * (h + GAP)
        for y in range(h):
            for x in range(w):
                sx, sy = x // SCALE, y // SCALE
                on = bits[sy * 16 + sx // 8] >> (7 - sx % 8) & 1
                color = (b"\xff\xd8\x3a" if sy < 16 else b"\x6f\xd3\xff") if on else b"\x05\x07\x0a"
                o = ((oy + y) * W + ox + x) * 3
                img[o:o + 3] = color
    raw = b"".join(b"\0" + bytes(img[y * W * 3:(y + 1) * W * 3]) for y in range(H))

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    (ROOT / "screenshots" / "anzeige.png").write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    main()
