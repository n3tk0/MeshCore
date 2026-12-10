#!/usr/bin/env bash
# Builds the rescue firmware (examples/rescue_repeater) of nRF52 repeater envs without QSPI flash.
#   tools/build-rescue.sh <repeater env> [out dir]     from the repo root
# Output: <out>/<env>_rescue.bin, what the app sends over LoRa OTA (the repeater writes it to its place and adds
# the info block). Fails when the env is not a repeater or the image does not fit.
set -euo pipefail
envname=$1
out=${2:-out}
mkdir -p "$out"

# a lite build: no sensors, screen, GPS, debug (nothing of that runs in the rescue firmware)
export LITE_ENV=$envname
# shellcheck source=/dev/null
set +u
source tools/lite-flags.sh
set -u
export RESCUE_FIRMWARE=1
export PLATFORMIO_BUILD_DIR=${PLATFORMIO_BUILD_DIR:-.pio/rescue}
pio run -e "$envname"

dir="$PLATFORMIO_BUILD_DIR/$envname"
objcopy=$(command -v arm-none-eabi-objcopy || echo "$HOME/.platformio/packages/toolchain-gccarmnoneeabi/bin/arm-none-eabi-objcopy")
"$objcopy" -O binary "$dir/firmware.elf" "$dir/firmware.bin"
python3 tools/rescue-image.py "$dir/firmware.bin" "$out/${envname}_rescue"
