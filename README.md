# SpoolDesk-Waage

Firmware für eine ESP32-Filamentwaage mit NFC-Leser, gebaut für [SpoolDesk](https://github.com/tech-kev/spooldesk).
Sie läuft auf der Hardware von [FilaMan](https://github.com/ManuelW77/Filaman) und ersetzt dessen Firmware.

Die Waage meldet nur, **welcher Tag** aufliegt und **wie schwer** es ist. Alles andere (Zuordnung, Spoolman, Texte)
macht SpoolDesk. NFC-Tags werden nur gelesen, nie beschrieben.

![Anzeigen der Waage](screenshots/anzeige.png)

## Hardware

Aufbau und Verdrahtung wie bei FilaMan:

| Teil | Pins (ESP32 DevKit) |
|---|---|
| PN532 (I²C) | SDA 21, SCL 22, IRQ 32, RESET 33 |
| SSD1306 128×64 (I²C, 0x3C) | SDA 21, SCL 22 |
| HX711 | DOUT 16, SCK 17 |
| Touch-Taster TTP223 (optional, tariert) | 25 |

Der RESET-Eingang des PN532 war beim getesteten Aufbau wirkungslos, und IRQ meldete nichts. Bekommt der PN532 einen
Befehl, während noch eine Antwort ungelesen bereitliegt, hält er SCL fest, bis der Strom weg ist. Display und NFC stehen
dann still, auch nach jedem Neustart. Die Firmware lässt deshalb nie eine Antwort liegen (`lib/core/src/pn532_link.h`).

## Umstieg von FilaMan

1. SpoolDesk mit Unterstützung für die neue Waage deployen.
2. Firmware in SpoolDesk unter Einstellungen → Waage herunterladen und auf `http://<waage>/upgrade` bei „Firmware
   Update“ hochladen. FilaMan nimmt nur Dateinamen an, die mit `upgrade_filaman_firmware_` beginnen, SpoolDesk
   benennt den Download deshalb so. WLAN und Kalibrierung bleiben erhalten.
3. Die Waage zeigt IP und Code. In SpoolDesk unter Einstellungen → Waage koppeln.

Klappt etwas nicht, lässt sich jede Firmware per USB einspielen: `pio run -e esp32dev -t upload`.

## Neu einrichten (ohne FilaMan)

1. Mit [PlatformIO](https://platformio.org/) per USB einspielen: `pio run -e esp32dev -t upload`.
2. Mit dem WLAN **SpoolDesk-Waage** verbinden und dort das eigene WLAN eintragen.
3. Die Waage zeigt IP und Code. In SpoolDesk unter Einstellungen → Waage koppeln und danach kalibrieren.

## Updates

Ab dann kommen Updates über SpoolDesk (Einstellungen → Waage). Größe, Prüfsumme und Kennung werden vor dem Aktivieren
geprüft. Meldet sich die neue Version nicht innerhalb von 10 Minuten bei SpoolDesk, startet wieder die alte.

Neue Version veröffentlichen: `version` in `platformio.ini` erhöhen, dann

```
scripts/release.py <pfad-zu-spooldesk>
```

und SpoolDesk committen und deployen.

## Entwickeln

```
pio test -e native      # Wiegelogik, Tag-Erkennung, Protokoll, Anzeige-Entscheidungen
pio run -e esp32dev     # Firmware bauen
sim/build.sh            # Simulator: derselbe Code ohne Hardware, Steuerung über stdin
sim/bilder.py           # Anzeigen nach screenshots/anzeige.png rendern
python sim/vertrag.py <pfad-zu-spooldesk>   # Firmware-Kern gegen echtes SpoolDesk (dessen .venv benutzen)
```

- `lib/core` – alles ohne Hardware, getestet
- `lib/ui` – zeichnet die Anzeige
- `src` – drei Tasks: `scale` (HX711), `front` (NFC und Display, einzige am I²C-Bus), `net` (WLAN, SpoolDesk, Update)
- [docs/PROTOKOLL.md](docs/PROTOKOLL.md) – verbindliche Absprache zwischen Waage und SpoolDesk

Die Notfallseite unter `http://<waage>/` zeigt den Zustand und nimmt eine Firmware-Datei von Hand an (mit Code vom Display).

## Sicherheit

Die Waage ist für das Heimnetz gedacht und spricht unverschlüsselt mit SpoolDesk. Beim Koppeln bekommt sie einen eigenen
Schlüssel, den SpoolDesk nur als Prüfsumme speichert. Koppeln und das Einspielen von Hand gehen nur mit dem Code vom
Display.

## Lizenz

[MIT](LICENSE). Verwendete Bibliotheken: Arduino-Core für ESP32 und arduinoWebSockets (LGPL-2.1), ArduinoJson,
WiFiManager und HX711 (MIT), Adafruit GFX/SSD1306/PN532/BusIO (BSD/MIT), ESP-IDF (Apache-2.0). `partitions.csv` und die
Pinbelegung stammen von FilaMan (MIT).
