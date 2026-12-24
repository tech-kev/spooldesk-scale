"""Vertragstest: echter Firmware-Kern gegen echtes SpoolDesk (mit nachgebautem Spoolman aus dessen Tests).

    ~/projekte/spooldesk/.venv/bin/python sim/vertrag.py ~/projekte/spooldesk
"""
import asyncio
import json
import sys
import tempfile
import time
from pathlib import Path

SPOOLDESK = Path(sys.argv[1]).expanduser().resolve()
sys.path[:0] = [str(SPOOLDESK), str(Path(__file__).parent)]

import httpx  # noqa: E402
import uvicorn  # noqa: E402
from app.main import build_context, create_app  # noqa: E402
from app.scale_firmware import bundled  # noqa: E402
from app.spoolman import SpoolmanClient  # noqa: E402
from tests.fakes import FakeSpoolman  # noqa: E402
from waage import SimScale  # noqa: E402

UID, UID2 = "4:a9:9e:3d:c7:2a:81", "4:1:2:3:4:5:6"


async def wait(what, condition, timeout=12.0):
    start = time.monotonic()
    while not condition():
        if time.monotonic() - start > timeout:
            raise SystemExit(f"FEHLER: {what}")
        await asyncio.sleep(0.02)
    print(f"ok   {what} ({time.monotonic() - start:.1f} s)", flush=True)


def check(what, value):
    if not value:
        raise SystemExit(f"FEHLER: {what}")
    print("ok  ", what, flush=True)


async def main():
    fake = FakeSpoolman()
    fake.add_filament(name="Schwarz matt", material="PETG")
    old = fake.add_spool(location="42", extra={"nfc_id": json.dumps(UID)}, remaining=700.0)
    new = fake.add_spool(location="43")
    box = {}

    async def factory():
        client = SpoolmanClient(lambda: "http://spoolman.test", transport=fake.transport())
        ctx = box["ctx"] = await build_context(Path(tempfile.mkdtemp()) / "app.db", start_services=False, spoolman=client)
        await client.ensure_verpackt_field()
        fake.listeners.append(lambda e: asyncio.ensure_future(ctx.watcher.handle_message(json.dumps(e))))
        await ctx.watcher.resync()
        ctx.watcher.online = True
        await ctx.scale.device.start()
        return ctx

    server = uvicorn.Server(uvicorn.Config(create_app(factory), port=0, log_level="error", timeout_graceful_shutdown=1))
    serving = asyncio.create_task(server.serve())
    while not server.started:
        await asyncio.sleep(0.01)
    port = server.servers[0].sockets[0].getsockname()[1]
    device = box["ctx"].scale.device
    measures = lambda: [(p, b["weight"]) for m, p, b in fake.requests if p.endswith("/measure")]  # noqa: E731

    scale = SimScale(fw="0.9.0")
    await scale.start()
    async with httpx.AsyncClient(base_url=f"http://127.0.0.1:{port}", timeout=60) as http:
        await http.post("/setup", data={"password": "geheim123", "password2": "geheim123"})
        ip = f"127.0.0.1:{scale.port}"
        check("Koppeln vorbereiten", (await http.post("/api/scale/pair/start", json={"ip": ip})).status_code == 200)
        # Der Schutz vor „localhost“ ist hier im Weg: Ein Alias zeigt auf denselben Rechner
        url = f"http://127.0.0.1:{port}"
        r = await http.post("/api/scale/pair", json={"ip": ip, "code": scale.code, "url": url})
        check("localhost wird abgelehnt", r.status_code == 409)
        import socket
        url = f"http://{socket.gethostname()}:{port}"
        r = await http.post("/api/scale/pair", json={"ip": ip, "code": scale.code, "url": url})
        check("Koppeln", r.status_code == 200)
        scale.url = f"http://127.0.0.1:{port}"
        await wait("Waage online", lambda: device.online)
        await wait("Waage hat genullt", lambda: device.weight and device.weight["stable"])

        scale.say("load 862")
        scale.say(f"tag {UID}")
        await wait("Messung in Spoolman", lambda: len(measures()) == 1)
        check("richtiges Gewicht", abs(measures()[0][1] - 862) <= 1 and abs(old["remaining_weight"] - 612) <= 1)
        await asyncio.sleep(4)
        check("genau eine Buchung, quittiert", len(measures()) == 1)
        await scale.shot(Path(tempfile.gettempdir()) / "vertrag.pbm")
        scale.say("gone")
        scale.say("load 0")
        await wait("Abnehmen erkannt", lambda: device.tag["state"] == "none")

        task = asyncio.create_task(http.post(f"/api/spools/{new['id']}/write-tag", json={}))
        await asyncio.sleep(0.5)
        scale.say("load 1100")
        scale.say(f"tag {UID2}")
        r = await task
        check("Neuer Tag zugeordnet", r.status_code == 200 and r.json()["nfc_id"] == UID2)
        await wait("Gewicht danach gebucht", lambda: len(measures()) == 2)
        check("bei der neuen Spule", measures()[1][0] == f"/spool/{new['id']}/measure")

        scale.say("gone")
        scale.say("load 0")
        await asyncio.sleep(1.5)
        drop = asyncio.create_task(scale.drop(5))
        await asyncio.sleep(0.3)
        scale.say("load 700")
        scale.say(f"tag {UID}")
        await asyncio.sleep(3)
        scale.say("gone")
        scale.say("load 0")
        check("ohne Verbindung nichts gebucht", len(measures()) == 2)
        await drop
        await wait("Messung nach Ausfall nachgeholt", lambda: len(measures()) == 3)

        scale.say("load 3")
        await asyncio.sleep(1.5)
        r = await http.post("/api/scale/tare")
        check("Tarieren", r.status_code == 200)
        await wait("danach 0 g", lambda: device.weight["g"] == 0)
        check("Kalibrieren Schritt 1", (await http.post("/api/scale/calibrate", json={"step": "zero"})).status_code == 200)
        r = await http.post("/api/scale/calibrate", json={"step": "weight", "grams": 500})
        check("Kalibrieren ohne Gewicht meldet Fehler", r.status_code == 409 and r.json()["detail"])
        scale.say("load 503")
        r = await http.post("/api/scale/calibrate", json={"step": "weight", "grams": 500})
        check("Kalibrieren Schritt 2", r.status_code == 200)
        await wait("zeigt 500 g", lambda: device.weight and abs(device.weight["g"] - 500) <= 1)

        r = await http.post("/api/scale/update")
        check("Update gestartet", r.status_code == 200)
        await wait("Update fertig", lambda: device.update["state"] in ("done", "error"))
        check(f"läuft mit {bundled().version}", device.update["state"] == "done" and device.info["fw"] == bundled().version)
    await scale.stop()
    server.should_exit = True
    await serving
    print("Alles in Ordnung")


asyncio.run(main())
