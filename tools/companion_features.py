# PlatformIO pre-script: the companion firmware features of the Faketec build on every companion that has a
# screen (nRF52 and ESP32; not STM32 / RP2040, where flash or the file system is too small):
#   OFFLINE_QUEUE_PERSIST=1   messages for the app are kept in flash until the app has fetched them
#   BACK_ADVERT=1             a zero-hop advert after start-up / when a repeater is heard again (mailbox)
#   TELEMETRY_HISTORY=1       battery, temperature, noise and traffic for 24 h / a week (the app reads it)
#   ALLOWED_REPEAT_FREQ_RANGE the frequencies where "Repeat" may be switched on (as on the Faketec)
# A flag the env sets itself is kept as it is; -D NO_COMPANION_FEATURES in an env turns all of this off for it.
# Builds without a screen (DISPLAY_CLASS=NullDisplayDriver, the "display" box of build-boards.yml unticked) stay as they were.
import re

Import("env")

REPEAT_RANGE = "{433000,433000},{869495,869495},{869618,869618},{918000,918000}"

flags = []
for f in env.get("BUILD_FLAGS", []):
    flags += f if isinstance(f, (list, tuple)) else str(f).split()
text = " ".join(str(f) for f in flags)
src = env.get("SRC_FILTER", "")
src = " ".join(src) if isinstance(src, (list, tuple)) else str(src)

m = re.findall(r"-D\s*DISPLAY_CLASS=(\w+)", text)
disp = m[-1] if m else ""
ok = (
    "examples/companion_radio" in src
    and disp not in ("", "NullDisplayDriver")
    and ("NRF52_PLATFORM" in text or "ESP32_PLATFORM" in text)
    and "LITE_NO_DISPLAY" not in text
    and "NO_COMPANION_FEATURES" not in text
)
if ok:
    add = []
    for name, val in (("OFFLINE_QUEUE_PERSIST", "1"), ("BACK_ADVERT", "1"), ("TELEMETRY_HISTORY", "1")):
        if not re.search(r"-D\s*%s\b" % name, text):
            add.append("-D %s=%s" % (name, val))
    if not re.search(r"-D\s*ALLOWED_REPEAT_FREQ_RANGE\b", text):
        add.append("-D ALLOWED_REPEAT_FREQ_RANGE='%s'" % REPEAT_RANGE)
    if add:
        env.Append(BUILD_FLAGS=add)
