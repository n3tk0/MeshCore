#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Builds the T-Display P4 firmware: a copy of the MeshCore around this folder, with this folder's files put into it.
#   ./build.sh [folder for the copy]      the result is in out/
set -e
cd "$(dirname "$0")"
HERE=$PWD
ROOT=$(git rev-parse --show-toplevel)
SRC=${1:-$HERE/.build/MeshCore}
ENVS="TDisplayP4_companion_radio_ble TDisplayP4_r3_companion_radio_ble"
mkdir -p "$SRC"; SRC=$(cd "$SRC" && pwd)
[ "$SRC" != "$ROOT" ] || { echo "the copy needs a folder of its own"; exit 1; }
# all but the app and the pictures; tar keeps the times, so a second build is short
git -C "$ROOT" ls-files -z -- . ':!l2pro-firmware' ':!tdisplay-p4-firmware' ':!android' ':!docs' ':!logo' | tar -C "$ROOT" --null -T - -cf - | tar -xf - -C "$SRC"
mkdir -p "$SRC/variants/t_display_p4" "$SRC/examples/companion_radio/l2pro"
cp -p variant/*.h variant/*.cpp variant/*.ini variant/*.csv "$SRC/variants/t_display_p4/"
cp -p variant/t_display_p4.json variant/t_display_p4_r3.json "$SRC/boards/"
rm -rf "$SRC/examples/companion_radio/l2pro/core" "$SRC/examples/companion_radio/l2pro/ui"
rm -rf "$SRC/lib/codec2"; cp -Rp lib/codec2 "$SRC/lib/"
cp -Rp core ui "$SRC/examples/companion_radio/l2pro/"
cd "$SRC"
mkdir -p "$HERE/out"
for ENV in $ENVS; do
  pio run -e $ENV
  pio run -e $ENV -t mergebin
  N=tdisplay-p4; case $ENV in *_r3_*) N=tdisplay-p4-r3;; esac        # ESP32-P4 revision 3 and later
  cp ".pio/build/$ENV/firmware.bin" "$HERE/out/$N.bin"                  # over an installed one, at 0x10000
  cp ".pio/build/$ENV/firmware-merged.bin" "$HERE/out/$N-merged.bin"    # the whole flash from 0x0, the first time
  # the chip's ROM cannot start a bootloader marked QIO: the mode byte must say DIO (2)
  [ "$(od -An -tu1 -j8194 -N1 "$HERE/out/$N-merged.bin" | tr -d ' ')" = 2 ] || { echo "$N-merged.bin: wrong flash mode in the bootloader header"; exit 1; }
done
ls -l "$HERE/out"
