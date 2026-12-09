#!/bin/sh
# Builds and runs the screen simulator; PNGs and manifest.tsv go to tools/ui-sim/out (or $1).
set -e
cd "$(dirname "$0")"
ROOT=../..
OUT=${1:-out}
mkdir -p "$OUT"
rm -f "$OUT"/*.png "$OUT"/manifest.tsv
c++ -std=c++17 -O1 -funsigned-char -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable \
  -DUI_SIM -DUI_HAS_ROTARY_INPUT -DPIN_ENCODER_BTN=1 -DPIN_USER_BTN=2 \
  -DMAX_CONTACTS=160 -DMAX_GROUP_CHANNELS=40 -DUI_ASK_ANTENNA -DAUTO_SHUTDOWN_MILLIVOLTS=3300 -DTELEMETRY_HISTORY -DBACK_ADVERT \
  -Istubs -I. -I$ROOT/src -I$ROOT/examples/companion_radio/ui-encoder \
  sim_main.cpp \
  $ROOT/examples/companion_radio/ui-encoder/UITask.cpp \
  $ROOT/examples/companion_radio/ui-encoder/WordPredictor.cpp \
  $ROOT/src/helpers/ui/Utf8DisplayText.cpp $ROOT/src/helpers/Diagnose.cpp \
  $ROOT/src/helpers/ConfigSerializer.cpp $ROOT/src/helpers/DynamicConfigSerializer.cpp $ROOT/src/Utils.cpp $ROOT/src/Packet.cpp \
  -o ui-sim
./ui-sim "$OUT"
# the four-way input (joystick): only the keyboard with the double strip, into $OUT-four
mkdir -p "$OUT-four"
rm -f "$OUT-four"/*.png "$OUT-four"/manifest.tsv
c++ -std=c++17 -O1 -funsigned-char -w -DSIM_FOUR \
  -DUI_SIM -DUI_HAS_ROTARY_INPUT -DPIN_ENCODER_BTN=1 -DPIN_USER_BTN=2 \
  -DMAX_CONTACTS=160 -DMAX_GROUP_CHANNELS=40 -DUI_ASK_ANTENNA -DAUTO_SHUTDOWN_MILLIVOLTS=3300 -DTELEMETRY_HISTORY -DBACK_ADVERT \
  -Istubs -I. -I$ROOT/src -I$ROOT/examples/companion_radio/ui-encoder \
  sim_main.cpp \
  $ROOT/examples/companion_radio/ui-encoder/UITask.cpp \
  $ROOT/examples/companion_radio/ui-encoder/WordPredictor.cpp \
  $ROOT/src/helpers/ui/Utf8DisplayText.cpp $ROOT/src/helpers/Diagnose.cpp \
  $ROOT/src/helpers/ConfigSerializer.cpp $ROOT/src/helpers/DynamicConfigSerializer.cpp $ROOT/src/Utils.cpp $ROOT/src/Packet.cpp \
  -o ui-sim-four
./ui-sim-four "$OUT-four"
