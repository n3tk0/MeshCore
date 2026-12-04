# PlatformIO pre-script: our own UI (the Faketec menu, examples/companion_radio/ui-encoder) is the DEFAULT UI of
# every companion build with a 128x64 OLED (SSD1306Display, SH1106Display, AutoDetectDisplay), a joystick
# (UI_HAS_JOYSTICK) and no encoder UI of its own (the rule: tools/ui_eligible.py); one-button boards keep their own UI. Every other env builds exactly as before.
#
# Choose per build with MESHCORE_UI (the "ui" box of the build-boards workflow sets it) or `custom_ui` in the env:
#   encoder (default)          our UI where the env can take it
#   upstream / none / off      the board's own UI (companion-new), as upstream builds it; `custom_ui = upstream` in
#                              an env (flash too small for our UI) wins over MESHCORE_UI=encoder
#   MESHCORE_UI=upstream pio run -e Heltec_v3_companion_radio_ble
# A one-line note is printed when our UI was asked for explicitly but the env cannot use it.
#
# The script swaps src/helpers/ui/companion-new for ui-encoder (include path and sources), adds the sources it
# needs and the flags: DISPLAY_CYRILLIC (where the display driver has the font), UI_ONE_BUTTON (the board's own
# buttons drive the menu: see UI_INPUT in ui-encoder/UITask.cpp) and UI_ASK_ANTENNA.
import os
import re
import sys

Import("env")

want = os.environ.get("MESHCORE_UI", "").strip().lower()
try:
    opt = env.GetProjectOption("custom_ui", "").strip().lower()
except Exception:
    opt = ""
UPSTREAM = ("upstream", "none", "off", "0", "no")
asked = want or opt
want = asked or "encoder"
if opt in UPSTREAM:
    want = opt   # the env says our UI does not fit it (custom_ui = upstream): that wins over MESHCORE_UI
name = env["PIOENV"]

if want not in UPSTREAM:
    flags = []
    for f in env.get("BUILD_FLAGS", []):
        flags += f if isinstance(f, (list, tuple)) else str(f).split()
    flags += os.environ.get("PLATFORMIO_BUILD_FLAGS", "").split()
    text = " ".join(str(f) for f in flags)
    src = env.get("SRC_FILTER", "")
    if isinstance(src, (list, tuple)):
        src = " ".join(src)
    src = str(src)

    reason = ""
    if want != "encoder":
        reason = "MESHCORE_UI=%s is not known (use: encoder or upstream)" % want
    else:
        sys.path.insert(0, os.path.join(env.subst("$PROJECT_DIR"), "tools"))
        from ui_eligible import ui_reason   # the same rule as the release workflow's list
        reason = ui_reason(text, src)

    if reason:
        if asked:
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
