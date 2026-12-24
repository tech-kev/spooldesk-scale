# SpoolDesk-Waage

ESP32-Firmware (PlatformIO, Arduino-Core 2.0.17). Gegenstück: [SpoolDesk](https://github.com/tech-kev/spooldesk) (`~/projekte/spooldesk`), `app/services/scale_device.py`.
Das Repo ist öffentlich: keine Zugangsdaten, keine Flash-Backups (enthalten das WLAN-Passwort).

- Protokolländerungen immer in `docs/PROTOKOLL.md`, `lib/core/src/session.*`, SpoolDesk und beiden Testsuiten zugleich.
  `cmd ota`/`result` dürfen sich nie ändern, sonst lässt sich eine alte Waage nicht mehr aktualisieren.
- Nur die Task `front` spricht I²C, nur `scale` den HX711. Tasks tauschen Kopien über `Guarded<T>` und Queues aus.
- NVS-Namespace `scale` (`cal_value`) und `partitions.csv` stammen von FilaMan und bleiben so, damit Umstieg und Update klappen.
- Logik gehört nach `lib/core` und bekommt einen Test (`pio test -e native`).
- Pro Build läuft nur ein `pio`-Prozess je Environment. `pio` liegt in `~/.local/bin`.
- Veröffentlichen: siehe README „Updates“. Die Waage selbst flasht Kevin bzw. SpoolDesk, nie eine Session ungefragt.
