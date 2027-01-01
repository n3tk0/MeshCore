#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Builds the L2 Pro firmware: a copy of the MeshCore around this folder, with this folder's files put into it.
#   ./build.sh [folder for the copy]      the result is in out/
set -e
cd "$(dirname "$0")"
HERE=$PWD
ROOT=$(git rev-parse --show-toplevel)
SRC=${1:-$HERE/.build/MeshCore}
ENV=Wio_Tracker_L2Pro_companion_radio_ble
mkdir -p "$SRC"; SRC=$(cd "$SRC" && pwd)
[ "$SRC" != "$ROOT" ] || { echo "the copy needs a folder of its own"; exit 1; }
# all but the app and the pictures; tar keeps the times, so a second build is short
git -C "$ROOT" ls-files -z -- . ':!l2pro-firmware' ':!tdisplay-p4-firmware' ':!android' ':!docs' ':!logo' | tar -C "$ROOT" --null -T - -cf - | tar -xf - -C "$SRC"
mkdir -p "$SRC/variants/wio_tracker_l2pro" "$SRC/examples/companion_radio/l2pro"
cp -p variant/*.h variant/*.cpp variant/*.ini variant/*.csv "$SRC/variants/wio_tracker_l2pro/"
cp -p variant/wio_tracker_l2pro.json "$SRC/boards/"
rm -rf "$SRC/examples/companion_radio/l2pro/core" "$SRC/examples/companion_radio/l2pro/ui"
rm -rf "$SRC/lib/codec2"; cp -Rp lib/codec2 "$SRC/lib/"
cp -Rp core ui "$SRC/examples/companion_radio/l2pro/"
cd "$SRC"
pio run -e $ENV
pio run -e $ENV -t mergebin
mkdir -p "$HERE/out"
cp ".pio/build/$ENV/firmware.bin" "$HERE/out/l2pro.bin"                  # over an installed one, at 0x10000
cp ".pio/build/$ENV/firmware-merged.bin" "$HERE/out/l2pro-merged.bin"    # the whole flash from 0x0, the first time
ls -l "$HERE/out"
