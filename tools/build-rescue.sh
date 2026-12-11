#!/usr/bin/env bash
# Builds the rescue firmware (examples/rescue_repeater) of an nRF52 repeater env without QSPI flash.
#   tools/build-rescue.sh <repeater env> [out dir] [manifest entry]     from the repo root
# Output: <out>/<env>_rescue.bin, what the app sends over LoRa OTA (the repeater writes it to its place and adds
# the info block). With a manifest entry (out/<name>.ota.json of tools/ota-manifest-entry.sh) the file goes in as
# <name>-rescue.bin and the entry gets "rescue", "rescue_size", "rescue_sha256".
# Fails when the env is not an nRF52 repeater without QSPI flash, or the image does not fit.
# FIRMWARE_VERSION (as for build.sh) goes into its ident when set.
set -euo pipefail
envname=$1
out=${2:-out}
entry=${3:-}
mkdir -p "$out"

# exit 3: not for this env (not an nRF52 repeater, or it has QSPI flash: rollback and self-heal there instead)
opts=$(pio project config --json-output 2>/dev/null | python3 -c '
import json, sys
def strs(o):
    if isinstance(o, str): yield o
    elif isinstance(o, (list, tuple)):
        for x in o: yield from strs(x)
    elif isinstance(o, dict):
        for x in o.values(): yield from strs(x)
for name, o in json.load(sys.stdin):
    if name == "env:" + sys.argv[1]: print(" ".join(strs(o)))
' "$envname") || { echo "$envname: pio project config failed"; exit 1; }
case "$opts" in *simple_repeater*) ;; *) echo "$envname: not a repeater env"; exit 3 ;; esac
case "$opts" in *QSPI_STORAGE*) echo "$envname: has QSPI flash, no rescue firmware"; exit 3 ;; esac
case "$opts" in *extrafs*) echo "$envname: extra file system, no room for rescue"; exit 3 ;; esac
case "$opts" in *nrf52*|*NRF52*) ;; *) echo "$envname: not nRF52"; exit 3 ;; esac

# a lite build: no sensors, screen, GPS, debug (nothing of that runs in the rescue firmware)
export LITE_ENV=$envname
set +u
# shellcheck source=/dev/null
source tools/lite-flags.sh
set -u
if [ -n "${FIRMWARE_VERSION:-}" ]; then
  commit=$(git rev-parse --short HEAD)
  PLATFORMIO_BUILD_FLAGS="$PLATFORMIO_BUILD_FLAGS -DFIRMWARE_BUILD_DATE='\"$(date '+%d-%b-%Y')\"'"
  PLATFORMIO_BUILD_FLAGS="$PLATFORMIO_BUILD_FLAGS -DFIRMWARE_VERSION='\"${FIRMWARE_VERSION}-${commit}\"'"
  PLATFORMIO_BUILD_FLAGS="$PLATFORMIO_BUILD_FLAGS -DFIRMWARE_COMMIT='\"${commit}\"' -DFIRMWARE_ENV='\"${envname}\"'"
  export PLATFORMIO_BUILD_FLAGS
fi
export RESCUE_FIRMWARE=1
export PLATFORMIO_BUILD_DIR=${PLATFORMIO_BUILD_DIR:-.pio/rescue}
pio run -e "$envname"

dir="$PLATFORMIO_BUILD_DIR/$envname"
objcopy=$(command -v arm-none-eabi-objcopy || find ~/.platformio/packages -name arm-none-eabi-objcopy -type f | head -1)
"$objcopy" -O binary "$dir/firmware.elf" "$dir/firmware.bin"
python3 tools/rescue-image.py "$dir/firmware.bin" "$out/${envname}_rescue"

if [ -n "$entry" ]; then
  name=$(basename "$entry" .ota.json)
  file="$out/${name}-rescue.bin"
  mv "$out/${envname}_rescue.bin" "$file"
  jq --arg f "$(basename "$file")" --arg s "$(sha256sum "$file" | cut -d' ' -f1)" --argjson n "$(stat -c %s "$file")" \
     '. + {rescue: $f, rescue_size: $n, rescue_sha256: $s}' "$entry" > "$entry.tmp"
  mv "$entry.tmp" "$entry"
fi
