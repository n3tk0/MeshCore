# PlatformIO pre-script: the rescue firmware (examples/rescue_repeater) of an nRF52 repeater env.
# Active only with RESCUE_FIRMWARE=1 in the environment (tools/build-rescue.sh sets it): the repeater's
# sources are swapped for the rescue firmware's, it links at 0xCD000 (boards/nrf52840_rescue.ld), and the
# screen code goes (-UDISPLAY_CLASS). The board's variant code (target.cpp: board, radio) stays as it is.
import os
import re

Import("env")

if os.environ.get("RESCUE_FIRMWARE") == "1":
    src = env.get("SRC_FILTER", "")
    src = " ".join(src) if isinstance(src, (list, tuple)) else str(src)
    flags = []
    for f in env.get("BUILD_FLAGS", []):
        flags += f if isinstance(f, (list, tuple)) else str(f).split()
    text = " ".join(str(f) for f in flags)
    if "examples/simple_repeater" not in src or "NRF52_PLATFORM" not in text:
        raise SystemExit("rescue_select.py: %s is not an nRF52 repeater env" % env["PIOENV"])
    if "QSPI_STORAGE" in text:
        raise SystemExit("rescue_select.py: %s has QSPI flash (rollback and self-heal there, no rescue firmware)"
                         % env["PIOENV"])
    src = src.replace("+<../examples/simple_repeater>", "+<../examples/rescue_repeater>")
    src = src.replace("+<helpers/ui/server>", "")
    # no screen: a display driver in the filter still pulls its library in (TFT_eSPI on the Heltec T096 / T1, 23 KB)
    src = re.sub(r"\+<helpers/ui/[A-Za-z0-9_]*Display\.cpp>", "", src)
    env.Replace(SRC_FILTER=src)
    env.Append(BUILD_FLAGS=["-UDISPLAY_CLASS", "-DRESCUE_FIRMWARE=1", "-UUSE_CC310_HW_CRYPTO", "-UUSE_TINYUSB",
                            "-DRADIOLIB_EXCLUDE_DIRECT_RECEIVE=1"])
    # no USB serial port: `Serial` is a stream that drops everything (see the header)
    env.Append(CCFLAGS=[("-include", os.path.join(env.subst("$PROJECT_DIR"), "src", "helpers", "nrf52",
                                                  "RescueNullSerial.h"))])
    ld = os.path.join(env.subst("$PROJECT_DIR"), "boards", "nrf52840_rescue.ld")
    env.BoardConfig().update("build.ldscript", ld)   # the framework then keeps it
    env.Replace(LDSCRIPT_PATH=ld)
    fw = env.PioPlatform().get_package_dir("framework-arduinoadafruitnrf52")
    env.Append(LIBPATH=[os.path.join(fw, "cores", "nRF5", "linker")])   # nrf52_common.ld
    env.Append(LINKFLAGS=["-Wl,-Map," + os.path.join(env.subst("$BUILD_DIR"), "rescue.map")])   # what takes the room
