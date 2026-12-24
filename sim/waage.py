"""Simulierte Waage im Netz: der echte Firmware-Kern (sim/build/waage-sim) plus das, was sonst src/net_task.cpp macht.

    python sim/waage.py --port 4157        # braucht das Paket "websockets", z. B. aus der .venv von SpoolDesk

Danach in SpoolDesk mit 127.0.0.1:4157 koppeln. Der Code steht in der Ausgabe. Befehle über die Eingabe, siehe
sim/sim.cpp: „load 843“, „tag 4:a9:9e:3d:c7:2a:81“, „gone“, „shot bild.pbm“ …
"""
from __future__ import annotations

import argparse
import asyncio
import hashlib
import json
import secrets
import sys
import urllib.request
from pathlib import Path

from websockets.asyncio.client import connect

BINARY = Path(__file__).parent / "build" / "waage-sim"


class SimScale:
    def __init__(self, port: int = 0, fw: str = "1.0.0", calibrated: bool = True) -> None:
        self.port, self.fw, self.calibrated = port, fw, calibrated
        self.code = f"{secrets.randbelow(10**6):06d}"
        self.url = self.token = ""
        self.sent: list[dict] = []
        self.blocked = False  # True = WLAN weg
        self._ws = None
        self._proc = None
        self._tasks: list[asyncio.Task] = []
        self._shots: asyncio.Queue = asyncio.Queue()

    async def start(self) -> None:
        self._server = await asyncio.start_server(self._http, "127.0.0.1", self.port)
        self.port = self._server.sockets[0].getsockname()[1]
        await self._spawn("")
        self._tasks.append(asyncio.create_task(self._net()))

    async def _spawn(self, report: str) -> None:
        self._proc = await asyncio.create_subprocess_exec(
            str(BINARY), self.fw, "" if self.calibrated else "uncalibrated",
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
        if report:
            self.say(f"otareport {report}")
        self._reader = asyncio.create_task(self._read(self._proc))

    def say(self, line: str) -> None:
        self._proc.stdin.write((line + "\n").encode())

    async def shot(self, file: Path) -> None:
        self.say(f"shot {file}")
        await asyncio.wait_for(self._shots.get(), 5)

    async def stop(self) -> None:
        for task in [*self._tasks, self._reader]:
            task.cancel()
        self._server.close()
        self._proc.kill()
        await self._proc.wait()

    async def drop(self, seconds: float) -> None:
        """WLAN-Ausfall"""
        self.blocked = True
        if self._ws:
            await self._ws.close()
        await asyncio.sleep(seconds)
        self.blocked = False

    async def _restart(self, fw: str, report: str) -> None:
        if self._ws:
            await self._ws.close()
        self._proc.kill()
        await self._proc.wait()
        self.fw = fw
        await self._spawn(report)

    async def _net(self) -> None:
        while True:
            if self.token and not self.blocked:
                try:
                    async with connect(self.url.replace("http", "ws", 1) + "/device/ws", ping_interval=15,
                                       additional_headers={"Authorization": f"Bearer {self.token}"}) as ws:
                        self._ws = ws
                        self.say("up")
                        async for raw in ws:
                            self.say("rx " + raw.replace("\n", " "))
                except Exception as exc:  # noqa: BLE001
                    print("Verbindung:", exc, file=sys.stderr)
                finally:
                    if self._ws:
                        self._ws = None
                        self.say("down")
            await asyncio.sleep(0.5)

    async def _read(self, proc) -> None:
        async for line in proc.stdout:
            kind, _, rest = line.decode().rstrip("\n").partition(" ")
            if kind == "tx":
                self.sent.append(json.loads(rest))
                if self._ws:
                    try:
                        await self._ws.send(rest)
                    except Exception:  # noqa: BLE001
                        pass
            elif kind == "ota":
                self._tasks.append(asyncio.create_task(self._ota(json.loads(rest))))
            elif kind == "reboot":
                self._tasks.append(asyncio.create_task(self._restart(self.fw, "")))
            elif kind == "shot":
                self._shots.put_nowait(rest)

    async def _ota(self, job: dict) -> None:
        """Dieselben Prüfungen wie src/ota.cpp"""
        def load() -> bytes:
            request = urllib.request.Request(self.url + job["path"], headers={"Authorization": f"Bearer {self.token}"})
            return urllib.request.urlopen(request, timeout=10).read()
        error = ""
        try:
            data = await asyncio.to_thread(load)
            for pct in (0, 50, 100):
                self.say(f"otapct {pct}")
                await asyncio.sleep(0.05)
            if len(data) != job["size"]:
                error = "Die Dateigröße stimmt nicht."
            elif hashlib.sha256(data).hexdigest() != job["sha256"]:
                error = "Die Prüfsumme stimmt nicht, das Update wurde verworfen."
            elif f"SDSCALE1;fw={job['version']};".encode() not in data:
                error = "Die Datei ist keine passende Waagen-Firmware."
        except Exception as exc:  # noqa: BLE001
            error = f"Der Download ist fehlgeschlagen ({exc})."
        self.say("otapct -1")
        self.say(f"otaresult {job['id']} {0 if error else 1} {error or 'ok'}")
        if not error:
            await asyncio.sleep(0.3)
            await self._restart(job["version"], "ok")

    async def _http(self, reader, writer) -> None:
        head = (await reader.readuntil(b"\r\n\r\n")).decode()
        method, path = head.split(" ")[:2]
        length = next((int(h.split(":")[1]) for h in head.split("\r\n") if h.lower().startswith("content-length")), 0)
        body = json.loads(await reader.readexactly(length)) if length else {}
        status, answer = 200, {"ok": True, "id": "51de00000001", "fw": self.fw, "paired": bool(self.token)}
        if (method, path) == ("POST", "/code"):
            print("Code:", self.code, flush=True)
        elif (method, path) == ("POST", "/pair"):
            if body.get("code") != self.code:
                status, answer = 403, {"ok": False, "err": "Der Code stimmt nicht."}
            else:
                self.url, self.token = body["url"], body["token"]
        elif path != "/info":
            status, answer = 404, {"ok": False, "err": "Nicht gefunden."}
        data = json.dumps(answer).encode()
        writer.write(f"HTTP/1.1 {status} X\r\nContent-Type: application/json\r\nContent-Length: {len(data)}\r\n"
                     "Connection: close\r\n\r\n".encode() + data)
        await writer.drain()
        writer.close()


async def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=4157)
    parser.add_argument("--fw", default="1.0.0")
    args = parser.parse_args()
    scale = SimScale(args.port, args.fw)
    await scale.start()
    print(f"Simulierte Waage auf 127.0.0.1:{scale.port}, Code {scale.code}", flush=True)
    while line := await asyncio.to_thread(sys.stdin.readline):
        if line.strip():
            scale.say(line.strip())
    await asyncio.Event().wait()


if __name__ == "__main__":
    asyncio.run(main())
