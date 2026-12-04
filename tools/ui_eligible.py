# Which companion envs take our UI (examples/companion_radio/ui-encoder), used by tools/ui_select.py:
#   ui_reason(build_flags_text, src_filter_text) -> "" when the env can, else why not
import re

OLEDS = ("SSD1306Display", "SH1106Display", "AutoDetectDisplay")


def ui_reason(flags, src):
    m = re.findall(r"-D\s*DISPLAY_CLASS=(\w+)", flags)
    disp = m[-1] if m else ""
    if "companion-new" not in src:
        return "not a companion-new build"
    if disp not in OLEDS:
        return "no 128x64 OLED (DISPLAY_CLASS=%s)" % (disp or "none")
    if "LITE_NO_DISPLAY" in flags:
        return "built without the display"
    if re.search(r"-D\s*UI_HAS_ROTARY_INPUT", flags):
        return "board has an encoder UI of its own"
    # one button is too little for the menu (yes/no, values, the keyboard): only boards with a joystick (Petko 2026-12-04)
    if not re.search(r"-D\s*UI_HAS_JOYSTICK(=1)?\b", flags):
        return "one button only (no joystick)"
    return ""

