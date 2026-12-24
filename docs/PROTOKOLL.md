# Protokoll Waage ↔ SpoolDesk (Version 1)

Verbindlich für beide Seiten. Waage: `lib/core/src/session.*`, SpoolDesk: `app/services/scale_device.py`.
Wer hier etwas ändert, ändert beide Seiten und die Tests.

## Grundsätze

- **Die Waage verbindet sich zu SpoolDesk**, nicht umgekehrt. Eine neue IP der Waage stört deshalb nicht.
- Verbindung: `ws://<spooldesk>/device/ws` mit `Authorization: Bearer <token>`. Jede Nachricht ist ein JSON-Objekt in
  einem Textframe, `t` ist der Typ. Unbekannte Typen und Felder werden ignoriert.
- **Die Waage weiß nichts über Spulen.** Sie meldet Tag-UID und Gewicht. Zuordnung, Spoolman und Texte macht SpoolDesk.
- **Nichts geht still verloren:** Messungen werden wiederholt, bis SpoolDesk sie quittiert (`ack`). Jeder Befehl (`cmd`)
  bekommt genau eine Antwort (`result`).
- **Doppelte schaden nicht:** Messungen haben eine eindeutige `id`, SpoolDesk verarbeitet jede nur einmal.
- `place` zählt jedes Auflegen eines Tags hoch. Texte zu einem Auflegen, das vorbei ist, verwirft die Waage.

UID-Format: Hex klein, ohne führende Nullen, mit Doppelpunkt (`4:a9:9e:3d:c7:2a:81`). So stehen die UIDs seit
FilaMan in Spoolman (`extra.nfc_id`), deshalb bleibt das Format.

## Koppeln

1. Ohne Verbindung zu SpoolDesk zeigt die Waage ihre IP und einen 6-stelligen Code. Sonst holt ihn `POST /code` für
   2 Minuten aufs Display.
2. SpoolDesk schickt `POST http://<waage>/pair` mit `{"code":"123456","url":"http://<spooldesk>:<port>","token":"<64 hex>"}`.
3. Antwort `200 {"ok":true,"id":"<geräte-id>","fw":"1.0.0"}`, sonst `403` (Code falsch) oder `400` (Adresse/Token ungültig).
   Nach 5 falschen Codes gibt es einen neuen Code.
4. Die Waage speichert Adresse und Token und verbindet sich. SpoolDesk speichert nur den SHA-256 des Tokens.

Nur `http://` wird unterstützt (Heimnetz).

## Waage → SpoolDesk

| Typ | Felder | Wann |
|---|---|---|
| `hello` | `v` (Protokoll), `id`, `fw`, `boot`, `reset`, `ip`, `rssi`, `nfc`, `scale`, `cal`, `auto_zero`, `ota` (`""`/`ok`/`rolled_back`) | erste Nachricht nach dem Verbinden |
| `tag` | `uid`, `place` | Tag aufgelegt; nach dem Verbinden erneut, falls einer aufliegt |
| `tag_gone` | `place` | Tag weg |
| `weight` | `g`, `stable` | bei Änderung, höchstens alle 250 ms |
| `measure` | `id`, `place`, `uid`, `g`, `age` (Sekunden seit der Messung) | stabiles Gewicht ab 5 g mit Tag. Alle 3 s erneut, bis `ack` kommt |
| `result` | `id`, `ok`, `err` | Antwort auf `cmd` |
| `ota` | `pct` | Fortschritt während eines Updates |
| `status` | `up`, `heap`, `rssi`, `nfc`, `nfc_resets`, `scale`, `scale_errors`, `cal`, `auto_zero` | alle 15 s und sofort, wenn sich `nfc`, `scale`, `cal` oder `auto_zero` ändert |

Ändert sich das Gewicht nach einer Messung noch um mindestens 2 g und bleibt dann 2 s stabil, schickt die Waage eine neue
`measure` mit neuer `id`. Es zählt die letzte. Ohne Verbindung hebt sie Messungen bis zu 30 Minuten auf (je Tag die letzte).

## SpoolDesk → Waage

| Typ | Felder | Bedeutung |
|---|---|---|
| `welcome` | `v` | Verbindung angenommen. Erst danach gilt die Waage als verbunden |
| `ack` | `id` | Messung übernommen (SpoolDesk ist ab jetzt verantwortlich) |
| `show` | `place`, `kind` (`spool`/`unknown`/`error`), `title`, `l1`, `l2` | Text zum aufliegenden Tag. Steht bei `kind: spool` in `l2` genau `Rest <ganze Zahl> g`, zeigt die Waage den Rest groß und ihr Gewicht klein darunter |
| `prompt` | `title`, `l1`, `l2`, `ttl` (s) | Aufforderung, z. B. „Tag auflegen“. `ttl: 0` löscht sie |
| `cmd` | `id`, `name`, … | siehe unten |

Befehle:

| `name` | Zusätzliche Felder | Antwort |
|---|---|---|
| `tare` | | `ok`, sobald wirklich tariert ist |
| `cal_zero` | | wie `tare`, Schritt 1 der Kalibrierung (Waage leer) |
| `cal_weight` | `g` | Schritt 2: bekanntes Gewicht liegt auf |
| `auto_zero` | `on` | automatische Nullpunkt-Korrektur ein/aus |
| `measure` | | aktuelles Auflegen noch einmal messen |
| `ota` | `version`, `path`, `size`, `sha256` | `ok` nach geprüftem Download, danach startet die Waage neu |
| `reboot` | | `ok`, dann Neustart |

Fehlertexte in `err` sind fertige deutsche Sätze für die Oberfläche.

## Lebenszeichen

Beide Seiten senden WebSocket-Pings. Die Waage trennt nach 2 ausgebliebenen Antworten (Ping alle 15 s) und verbindet
sich alle 3 s neu. SpoolDesk wertet die Waage nach 40 s ohne Nachricht als getrennt (`status` kommt alle 15 s).
Es gibt höchstens eine Verbindung: Eine neue mit gültigem Token ersetzt die alte.

## Update (OTA)

1. SpoolDesk schickt `cmd ota`. Die Waage lädt `GET <spooldesk><path>` mit demselben Token, `path` beginnt mit
   `/device/firmware/`.
2. Geprüft werden Größe, SHA-256 und die Kennung `SDSCALE1;fw=<version>;` im Image. Passt etwas nicht, bleibt die alte
   Firmware aktiv und `result` meldet den Grund.
3. Nach dem Neustart muss sich die neue Firmware innerhalb von 10 Minuten bei SpoolDesk melden (`welcome`). Sonst, oder
   wenn sie vorher abstürzt (in den ersten 30 Sekunden einmal, danach dreimal), startet die Waage wieder die alte Version
   und meldet `ota: "rolled_back"` im `hello`. Im ersten `hello` nach einem gelungenen Update steht `ota: "ok"`.
4. Notweg ohne SpoolDesk: `http://<waage>/` → Firmware-Datei hochladen (braucht den Code vom Display).

`cmd ota` und `result` bleiben in allen künftigen Protokollversionen gleich, damit auch eine alte Waage aktualisiert
werden kann. Passt `v` nicht, sendet SpoolDesk trotzdem `welcome`, nutzt die Waage aber nur für das Update.
