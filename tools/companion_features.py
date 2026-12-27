# PlatformIO pre-script: the companion firmware features of the Faketec build on every nRF52 and ESP32
# companion (not STM32 / RP2040, and not ESP32 builds on min_spiffs.csv where flash is already tight):
#   OFFLINE_QUEUE_PERSIST=1   messages for the app are kept in flash until the app has fetched them
#   BACK_ADVERT=1             a zero-hop advert after start-up / when a repeater is heard again (mailbox)
#   TELEMETRY_HISTORY=1       battery, temperature, noise and traffic for 24 h / a week (the app reads it)
#   ALLOWED_REPEAT_FREQ_RANGE the frequencies where "Repeat" may be switched on (as on the Faketec)
# A flag the env sets itself is kept as it is; -D NO_COMPANION_FEATURES (or LITE_NO_DISPLAY) turns this off.
#
# On every companion, whatever the above, unless the env has -D COMPANION_FULL (the Faketec):
#   CFILTER_LITE              the lite packet filter: block list, hidden channels and muted senders
#                             (src/helpers/filter/CompanionFilter.h)
#   UI_DICT_SMALL             our UI's word list with the 3000 BG + 2000 EN most frequent words (34 KB, not 71)
#                             (the Faketec sets UI_DICT_SMALL itself since 2026-12-27: its flash was full)
import re

Import("env")

REPEAT_RANGE = "{433000,433000},{869495,869495},{869618,869618},{918000,918000}"

flags = []
for f in env.get("BUILD_FLAGS", []):
    flags += f if isinstance(f, (list, tuple)) else str(f).split()
text = " ".join(str(f) for f in flags)
src = env.get("SRC_FILTER", "")
src = " ".join(src) if isinstance(src, (list, tuple)) else str(src)
try:
    parts = env.GetProjectOption("board_build.partitions", "")
except Exception:
    parts = ""

companion = "examples/companion_radio" in src
if companion and "COMPANION_FULL" not in text:
    lean = [n for n in ("CFILTER_LITE", "UI_DICT_SMALL") if not re.search(r"-D\s*%s\b" % n, text)]
    env.Append(BUILD_FLAGS=["-D %s" % n for n in lean])

ok = (
    companion
    and ("NRF52_PLATFORM" in text or "ESP32_PLATFORM" in text)
    and "min_spiffs" not in str(parts)
    and "LITE_NO_DISPLAY" not in text
    and "NO_COMPANION_FEATURES" not in text
)
if ok:
    add = []
    for name, val in (("OFFLINE_QUEUE_PERSIST", "1"), ("BACK_ADVERT", "1"), ("TELEMETRY_HISTORY", "1")):
        if not re.search(r"-D\s*%s\b" % name, text):
            add.append("-D %s=%s" % (name, val))
    if not re.search(r"-D\s*ALLOWED_REPEAT_FREQ_RANGE\b" % (), text):
        add.append("-D ALLOWED_REPEAT_FREQ_RANGE='%s'" % REPEAT_RANGE)
    if add:
        env.Append(BUILD_FLAGS=add)
