# PlatformIO pre-script: our own UI (the Faketec menu, examples/companion_radio/ui-encoder) as an option for
# the companion builds with a 128x64 OLED (SSD1306Display, SH1106Display, AutoDetectDisplay).
#
# Use: set MESHCORE_UI=encoder for the build (the "ui" box of the build-boards workflow does it), e.g.
#   MESHCORE_UI=encoder pio run -e Heltec_v3_companion_radio_ble
# or put `custom_ui = encoder` in the env. Nothing else changes: any other env, and every env without the
# variable, builds exactly as before (a one-line note is printed when the variable is set but the env cannot use it).
#
# The script swaps src/helpers/ui/companion-new for ui-encoder (include path and sources), adds the sources it
# needs and the flags: DISPLAY_CYRILLIC (where the display driver has the font), UI_ONE_BUTTON (the board's own
# buttons drive the menu: see UI_INPUT in ui-encoder/UITask.cpp) and UI_ASK_ANTENNA.
import os
import re

Import("env")

want = os.environ.get("MESHCORE_UI", "").strip().lower()
try:
    opt = env.GetProjectOption("custom_ui", "").strip().lower()
except Exception:
    opt = ""
want = want or opt
name = env["PIOENV"]

if want:
    flags = []
    for f in env.get("BUILD_FLAGS", []):
        flags += f if isinstance(f, (list, tuple)) else str(f).split()
    flags += os.environ.get("PLATFORMIO_BUILD_FLAGS", "").split()
    text = " ".join(str(f) for f in flags)
    src = env.get("SRC_FILTER", "")
    if isinstance(src, (list, tuple)):
        src = " ".join(src)
    src = str(src)

    m = re.findall(r"-D\s*DISPLAY_CLASS=(\w+)", text)
    disp = m[-1] if m else ""
    reason = ""
    if want != "encoder":
        reason = "MESHCORE_UI=%s is not known (use: encoder)" % want
    elif "companion-new" not in src:
        reason = "not a companion-new build"
    elif disp not in ("SSD1306Display", "SH1106Display", "AutoDetectDisplay"):
        reason = "no 128x64 OLED (DISPLAY_CLASS=%s)" % (disp or "none")
    elif "LITE_NO_DISPLAY" in text:
        reason = "built without the display"
    elif re.search(r"-D\s*UI_HAS_ROTARY_INPUT", text):
        reason = "board has an encoder UI of its own"

    if reason:
        print("ui_select: %s: keeps its own UI (%s)" % (name, reason))
    else:
        new_src = []
        for line in re.split(r"(?<=>)\s+|\n", src):
            if "companion-new" in line:
                continue
            new_src.append(line)
        new_src += [
            "+<../examples/companion_radio/ui-encoder/*.cpp>",
            "+<helpers/ui/MomentaryButton.cpp>",
            "+<helpers/ui/Utf8DisplayText.cpp>",
        ]
        if "PIN_VIBRATION" in text:
            new_src.append("+<helpers/ui/GenericVibration.cpp>")
        env.Replace(SRC_FILTER=" ".join(l for l in new_src if l.strip()))

        # the include path: companion-new -> ui-encoder (BUILD_FLAGS entries are strings)
        out = []
        for f in env.get("BUILD_FLAGS", []):
            if isinstance(f, str):
                f = re.sub(r"-I\s*src/helpers/ui/companion-new\b", "-I examples/companion_radio/ui-encoder", f)
            out.append(f)
        env.Replace(BUILD_FLAGS=out)
        extra = ["-D UI_ONE_BUTTON", "-D UI_ASK_ANTENNA"]
        if "-UDISPLAY_CYRILLIC" not in text:
            extra.append("-D DISPLAY_CYRILLIC")
        try:
            mcu = env.BoardConfig().get("build.mcu", "")
        except Exception:
            mcu = ""
        if mcu == "esp32" and "UI_MSG_HISTORY" not in text:
            extra.append("-D UI_MSG_HISTORY=12")   # classic ESP32: static RAM (dram0) is short with the full 24
        env.Append(BUILD_FLAGS=extra)
        print("ui_select: %s: our UI (ui-encoder), %s" % (name, " ".join(extra)))
