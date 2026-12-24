#!/bin/sh
# Baut den Simulator nach sim/build/waage-sim. Braucht einmal vorher: pio pkg install
set -eu
cd "$(dirname "$0")/.."
D=.pio/libdeps/esp32dev
mkdir -p sim/build
# Der Kern wird ohne Arduino-Ersatz übersetzt, sonst sucht ArduinoJson nach echten Arduino-Klassen
for f in lib/core/src/*.cpp; do
  g++ -std=gnu++17 -O1 -Wall -Ilib/core/src -I"$D/ArduinoJson/src" -c "$f" -o "sim/build/$(basename "$f").o"
done
g++ -std=gnu++17 -O1 -Wall -Isim/shim -Ilib/core/src -Ilib/ui/src -isystem "$D/Adafruit GFX Library" \
  -DARDUINO=200 sim/sim.cpp lib/ui/src/*.cpp "$D/Adafruit GFX Library/Adafruit_GFX.cpp" sim/build/*.o \
  -o sim/build/waage-sim
