# SpoolDesk-Waage

Eigene Firmware für die ESP32-Filamentwaage (früher FilaMan), gebaut für [SpoolDesk](https://github.com/tech-kev/spooldesk).
Die Waage meldet nur noch, **welcher Tag** aufliegt und **wie schwer** es ist. Alles andere (Zuordnung, Spoolman, Texte)
macht SpoolDesk. NFC-Tags werden nur gelesen, nie beschrieben.

![Anzeigen der Waage](screenshots/anzeige.png)

## Hardware

Unverändert gegenüber FilaMan:

| Teil | Pins (ESP32 DevKit) |
|---|---|
| PN532 (I²C) | SDA 21, SCL 22, IRQ 32, RESET 33 |
| SSD1306 128×64 (I²C, 0x3C) | SDA 21, SCL 22 |
| HX711 | DOUT 16, SCK 17 |
| Touch-Taster TTP223 (optional, tariert) | 25 |

Der RESET-Eingang des PN532 ist bei der vorhandenen Waage wirkungslos, und IRQ meldet nichts. Bekommt der PN532 einen
Befehl, während noch eine Antwort ungelesen bereitliegt, hält er SCL fest, bis der Strom weg ist. Display und NFC stehen
dann still, auch nach jedem Neustart. Die Firmware lässt deshalb nie eine Antwort liegen (`lib/core/src/pn532_link.h`).

## Umstieg von FilaMan

1. SpoolDesk mit Unterstützung für die neue Waage deployen.
2. Firmware in SpoolDesk unter Einstellungen → Waage herunterladen und auf `http://<waage>/upgrade` bei „Firmware
   Update“ hochladen. FilaMan nimmt nur Dateinamen an, die mit `upgrade_filaman_firmware_` beginnen, SpoolDesk
   benennt den Download deshalb so. WLAN und Kalibrierung bleiben erhalten.
3. Die Waage zeigt IP und Code. In SpoolDesk unter Einstellungen → Waage koppeln.

Klappt etwas nicht, lässt sich jede Firmware per USB einspielen: `pio run -e esp32dev -t upload`.

## Updates

Ab dann kommen Updates über SpoolDesk (Einstellungen → Waage). Größe, Prüfsumme und Kennung werden vor dem Aktivieren
geprüft. Meldet sich die neue Version nicht innerhalb von 10 Minuten bei SpoolDesk, startet wieder die alte.

Neue Version veröffentlichen: `version` in `platformio.ini` erhöhen, dann

```
scripts/release.py ~/projekte/spooldesk
```

und SpoolDesk committen und deployen.

## Entwickeln

```
pio test -e native      # Wiegelogik, Tag-Erkennung, Protokoll, Anzeige-Entscheidungen
pio run -e esp32dev     # Firmware bauen
sim/build.sh            # Simulator: derselbe Code ohne Hardware, Steuerung über stdin
sim/bilder.py           # Anzeigen nach screenshots/anzeige.png rendern
python sim/vertrag.py ~/projekte/spooldesk   # Firmware-Kern gegen echtes SpoolDesk (dessen .venv benutzen)
```

- `lib/core` – alles ohne Hardware, getestet
- `lib/ui` – zeichnet die Anzeige
- `src` – drei Tasks: `scale` (HX711), `front` (NFC und Display, einzige am I²C-Bus), `net` (WLAN, SpoolDesk, Update)
- [docs/PROTOKOLL.md](docs/PROTOKOLL.md) – verbindliche Absprache zwischen Waage und SpoolDesk

Die Notfallseite unter `http://<waage>/` zeigt den Zustand und nimmt eine Firmware-Datei von Hand an (mit Code vom Display).
