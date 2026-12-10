#!/usr/bin/env python3
# Checks a rescue firmware build (tools/build-rescue.sh) and copies it out as <out>.bin.
#   rescue-image.py <firmware.bin> <out without .bin>
# It must start at 0xCD000 (its vector table's reset handler lies there) and fit before its info block.
import shutil
import struct
import sys

START = 0xCD000
MAX = 0xEBFF0 - START   # OTA_RESCUE_MAX (src/helpers/nrf52/OtaStage.h)

binp, out = sys.argv[1], sys.argv[2]
data = open(binp, "rb").read()
sp, reset = struct.unpack_from("<II", data, 0)
if not (0x20000000 < sp <= 0x20040000 and reset & 1 and START < reset < START + len(data)):
    sys.exit("%s: not linked at 0x%X (reset handler 0x%X)" % (binp, START, reset))
if len(data) > MAX:
    sys.exit("%s: %d bytes, the rescue firmware may have %d" % (binp, len(data), MAX))
shutil.copyfile(binp, out + ".bin")
print("%s.bin: %d bytes of %d (%.1f%%)" % (out, len(data), MAX, 100.0 * len(data) / MAX))
