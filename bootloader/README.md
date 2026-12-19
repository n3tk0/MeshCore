# nRF52 bootloader for LoRa OTA

The [OTAFIX bootloader](https://github.com/oltaco/Adafruit_nRF52_Bootloader_OTAFIX) with one addition:
a **staged install** for LoRa OTA updates of our repeaters. Only our changes live here; `build.sh`
fetches OTAFIX at a fixed commit, applies them and builds.

| file | what |
| --- | --- |
| `ota_stage.c` | the staged install, run at every start before the DFU checks |
| `../src/helpers/nrf52/OtaStage.h` | the record format, shared with the firmware (copied in as `src/ota_stage.h`) |
| `otafix.patch` | the hook in `main.c`, the build, the feature marker in the linker script, QSPI pins per board |
| `test/` | host test of `ota_stage.c`: install, rollback, heal, crash counter, sticky rescue, power cuts at every step |

## What it changes

Without it, the repeater copies the new image over itself from RAM (~20 s). A power cut then leaves
no app: the node waits in BLE DFU until someone goes there.

With it, the repeater puts the whole new image where the copy does not touch it, writes a small record
in the bootloader settings page and resets. The bootloader checks the image (CRC-32), copies it, checks
the result and marks the record. The source is never written, so after a power cut the copy just
starts again.

On boards with a QSPI flash (see below) the new image comes from there, and the running image is kept
there too (0x130000; both get 832 KB, more than the app area). The new image then runs **on trial**: the firmware confirms it when an admin logs in, the
LoRa OTA app asks for INFO, or after 10 minutes. If it restarts 3 times without that (a crash, or a hang
with the 60 s watchdog), the bootloader copies the old image back. `ota rollback` on the repeater does
the same by hand.

### Bluetooth DFU after a double reset with no USB (mcota2)

Stock OTAFIX goes to the USB/UF2 drive on a double reset, and stays there with no timeout. On a node
with no USB host (battery, solar, a phone charger) that is a dead end when its firmware hangs. Ours waits
10 s for a USB host: if one enumerates it, it stays the UF2 drive as before; if not, it restarts into
**Bluetooth DFU** (`<BOARD>_DFU`, e.g. `XIAO_DFU`) for 5 minutes, then goes back to the app. A connected
DFU client keeps the window open; a cut link gets a new one. Bit 2 of the features word (`feat=...,dblble`
in the `bootloader` command) says a board has it. The LoRa OTA app's ⋮ > Bluetooth DFU update lists such
devices. A firmware that is not valid (a broken write) still waits in Bluetooth DFU with no timeout, as before.

### Rescue firmware and self-heal (mcota3, refined in mcota4)

**Rescue firmware** (repeaters without QSPI flash). A small second firmware (`examples/rescue_repeater`,
~105-120 KB, built by `tools/build-rescue.sh`) lives in its own 128 KB at `0xCD000-0xED000`, between the
app and LittleFS. It has the radio, the LoRa OTA receiver and the admin login (same identity, admin
password and radio settings as the repeater: the firmware writes them to the config page at `0xEC000`);
no Bluetooth, no USB serial, no advert, no forwarding. The bootloader starts it instead of the app when:

- the app is not valid (a broken copy, an erased app), or
- the app crashed 3 times in a row: a watchdog, lockup or software reset within 10 minutes of its start
  (the counter is kept in `GPREGRET2`, `0xC0`+n; the app clears it after 10 minutes, and before any reset
  it makes on purpose), or
- the admin typed `rescue` (for a test).

**Sticky (mcota4).** When the rescue firmware is started because of crashes or an invalid app, the bootloader
remembers it in flash (`OTA_RESCUE_WANT`, one of 8 words at `0xECFE0`, written once), so a power cut or the
reset pin does not start the broken app again. `rescue` by hand is not sticky. It ends when:

- the rescue firmware asks for the app (`start main`, its own retry) and the app then runs 10 minutes (the
  firmware erases the words), or
- a new image is installed: a staged install, a LoRa OTA through the rescue firmware, or any DFU (USB/UF2,
  serial, 1200 baud, double reset; not a Bluetooth DFU started from the running app: after one of those during
  a try, type `start main` or wait for the retry).

A word is cleared by writing 0 over it (no erase, nWRITE stays 2) and the app erases all 8 when it has run well,
so the bootloader never erases the page (it holds the rescue config). All 8 used and not yet erased: no
stickiness until the app has run 10 minutes (as in mcota3). Flashing a new app with SWD does not clear it: use `start main`.

In the rescue firmware the LoRa OTA app sees `FLAG_RESCUE` in INFO and sends a whole firmware image (a
delta from no bytes). The rescue firmware writes it over the app, marks it valid and restarts. It tries the
app again on its own (`start main`): the first time 30 minutes after it started, then every 6 hours (mcota4 notes
the first try in a second word, `OTA_RESCUE_RETRY`; with mcota3 it is always 6 hours). One more crash of the app after
a try and the rescue firmware is back. It also guards the battery: the repeater writes the voltage of its `battsave`
off step (else 150 mV under `critical`, or 300 mV under `low`) in the config page; below it, with no external
power, the radio goes off and the MCU idles until the battery is 150 mV above it, then it restarts. No limit
written (an old repeater, `battsave off`, a battery only an INA226 / BQ25798 can measure): no protection, as before. The app is limited to end at `0xCD000` (684 KB on
S140 v6 boards) when the bootloader has this feature; the app installs the rescue firmware (`BEGIN` with
`OTA_BEGIN_RESCUE`, to its place, no restart) before the first update of such a repeater.

**Self-heal** (QSPI boards). Not at every start: only after the same 3 crashes in a row, or when the app is not
valid. The bootloader then checks the app against the last finished record (CRC-32):

- damaged: the same image again from the QSPI flash (`0x000000`); if that is damaged too, the older one (`0x130000`);
- whole and still on trial (not confirmed): a bug in it, so the image that ran before goes back; `ota status`
  then says `rolled back (trial)`;
- whole and **confirmed** (mcota4): left alone, never rolled back (it ran well once; the cause may be data or
  hardware). The app is just started, nothing is written and the crash counter keeps its value (the next crash
  counts on, up to 15; the app resets it after 10 minutes up). mcota3 rolled such an image back too;
- already the older one: only put back when damaged.

The app gets 3 new tries after that. The copy erases the vector table first and writes it last, so a power cut half
way leaves an app that does not look bootable, and the next start copies again. A normal DFU (UF2, Bluetooth)
erases the old records (with mcota4 on QSPI boards it then starts a new trial, see below). Boards without QSPI start the rescue firmware instead.

**Rollback after a Bluetooth/USB DFU (mcota4, QSPI boards).** A stock DFU erases the app first, so there is nothing to
go back to. Ours copies the running app to the QSPI backup (`0x130000`, header `MBK1` at `0x1FF000`, erased first and
written last) when it enters a Bluetooth or USB/UF2 DFU, before the old app is erased (not for a serial DFU: a host tool looks for the port at once); the same app already there is not copied again, and an
older backup is kept while the app is still on trial. The next start after the DFU writes a record (`OTA_STAGE_FROM_DFU`):
the new image runs on trial and 3 crashes roll it back as after a LoRa OTA; it is confirmed by the firmware (a repeater
as after an OTA, a companion when the app connects or after 10 minutes) and at once when it is the same app or one that
does not read the records (no `OTA_STAGE_MAGIC` in it). After a DFU only crash resets count as trial starts (a companion may
be switched off and on before it is confirmed). The app must carry the marker `MQF1` (QSPI free for us) or `MQ1M` plus its signature (file
system only in the first MB of the QSPI flash): without one the bootloader leaves the QSPI flash alone. `ota rollback`
(repeater CLI, companion CLI from the app) and the app's "Restore previous firmware" use it by hand.

Bits 8 (rescue), 16 (self-heal, QSPI boards only), 32 (mcota4: the items below) and 64 (mcota4, QSPI boards: rollback
after a DFU) of the features word say a bootloader has them (`feat=...,rescue,heal,sticky,dfubak`).

### Crash counter, deliberate resets and DFU (mcota4)

The counter in `GPREGRET2` (`0xC0`+n, armed) counts a start as a crash only after a watchdog, lockup or soft reset.
Before a reset it means to do, the firmware writes `0xBD` (`OTA_BOOT_DELIBERATE`) instead of 0 (`BootGuard::deliberate()`:
`reboot`, OTA commit, rescue install, Bluetooth DFU, UF2 DFU). The bootloader turns `0xBD` into armed with count 0 at
once, so the new image is guarded from its first instruction and not only from the app's early constructor. mcota3 does
not know `0xBD` (it is no value of `0xC0`-`0xCF`) and leaves it alone: the app arms the counter itself, as before.

When the app asks for a DFU (the GPREGRET magics: USB, serial, the 1200 baud touch, Bluetooth), the bootloader does not
count anything; it clears an armed counter or `0xBD`, so the start after the DFU is not counted as a crash. Any other DFU
entry (double reset, buttons) also ends the sticky rescue (above).

### Double reset (mcota5)

A first press on RST writes the double reset magic at the start of `main()`, before `ota_stage_run()` and the rescue
check, as the stock bootloader does (mcota4 wrote it only after them, up to a CRC of the whole app later, so a quick
second press only restarted the app). `check_dfu_mode()` does not take that magic for a second press and still waits
its 500 ms. The second press skips the staged work and the rescue check and goes straight to DFU (no LoRa OTA trial
start used up, no rollback started). Before a long flash copy (install, rollback, heal) `ota_stage_busy()` clears the
magic: a reset during it is no double reset, so DFU never starts over a half-copied app. While the running app is
copied to QSPI before a DFU, the LED blinks fast (`STATE_WRITING_STARTED`).

### Words on an OLED (mcota5, Pro Micro / Faketec, Wio Tracker L1)

`src/oled.c` (copied from `bootloader/oled.c`) draws on an I2C SSD1306/SH1106 at 0x3C or 0x3D, bit-banged, on boards that
set `OTA_OLED_SDA`/`OTA_OLED_SCL` in board.h: "ENTERING DFU..." (also while the app is copied to QSPI), "USB-DFU / COPY
UF2 FILE", "BLE-DFU" with the minutes:seconds left in the timed Bluetooth window after a double reset ("CONNECTED" while a
DFU app is connected). Boards: `promicro_nrf52840` on the Faketec v5 pins (SDA P1.04, SCL P0.11; nothing answers there on
other Pro Micro boards, and the pins are released after a short probe) and `wio_tracker_l1` (SH1106 at 0x3D, SDA P0.06, SCL
P0.05; not wired on the E-Ink L1, so the probe gets no answer). The screen goes off before the app starts.

Room for it on the L1 (about 1.3 KB) came from two changes on every board: the startup code calls `main` directly and
clears .bss itself (`-D__STARTUP_CLEAR_BSS -D__START=main -nostartfiles`: newlib's crt0, atexit and exit were dead code,
nothing uses constructors), and the timed DFU timer counts ticks in 32 bits instead of `APP_TIMER_TICKS` (which pulled
in 700 B of 64-bit division). The L1 then has about 0.7 KB free.

Firmware with an old bootloader still updates the old way (and now also stores the image's CRC16, which
the stock bootloader checks at every start).

## Boards

### Why only some boards get our bootloader

A bootloader is not one file for every nRF52 board: it knows the board's USB, LEDs, buttons and the
name it shows in `INFO_UF2.TXT`. A wrong one can leave a board that no longer enters its UF2 / DFU
mode, and then only a SWD programmer brings it back. So we build ours only for the boards that
OTAFIX itself has a board for, and only change what the LoRa OTA needs. Every other board keeps the
bootloader it came with. What decides what a board gets:

1. **An OTAFIX board for it.** OTAFIX has 17 nRF52840 boards (`src/boards/` at the pinned commit), and
   `bootloader/boards/` adds ours (SenseCAP MeshTracker X1, below). A
   board without one (Heltec Mesh Solar, Tower V2, Mesh Pocket, ThinkNode M4 / M8, T-Echo Card / Lite,
   GAT562, R1 Neo, ...) stays on its stock bootloader, even when it is close to a supported one.
2. **Room for the new image.** The bootloader copies the new image from a place the copy does not
   touch. Without a QSPI flash that is the internal flash after the running image, so the image may
   be at most 396 KB (half the app area). A bigger full build still updates over LoRa, the old way;
   a light build (`build-boards.yml`, about 310-336 KB) fits.
3. **A QSPI flash for rollback.** Keeping the old image as well needs an external flash of at least
   2 MB whose pins are known (`-D QSPI_STORAGE` in the repeater env). RAK boards have at most 1 MB;
   on the T114 and T1000-E the pins (and on the T1000-E its power pin) are not confirmed yet.
4. **Not needed on ESP32.** The ESP32 already has two app partitions: a new image goes into the other
   one and runs on trial, and its own bootloader goes back if it is not confirmed. Nothing to install.
5. **No LoRa OTA on RP2040 and STM32.** Those repeaters are updated by cable, so a bootloader would
   change nothing.

Installing our bootloader takes a USB cable once per node (or the board's own DFU). After that every
update can go over LoRa. A node that stays on its stock bootloader still updates over LoRa, but the
old way: a power cut in the ~20 s of the final copy leaves it in the bootloader (not broken, but it
needs a visit with USB or Bluetooth DFU).

### Every repeater board

"Ours" means `update-<file>_bootloader-0.9.2-OTAFIX2.3-BP1.4-mcota5_nosd.uf2` from a `bootloader-v*`
release (or the Build Bootloader artifacts). Use it only when `INFO_UF2.TXT` on the board's drive names
the same board; if it names another, keep the stock one.

**nRF52 with our bootloader**

| Board | Repeater env(s) | Bootloader file | LoRa OTA gets |
| --- | --- | --- | --- |
| Seeed XIAO nRF52840 + Wio-SX1262 | `Xiao_nrf52_repeater`, `Xiao_nrf52_solar_repeater`, `Xiao_nrf52_solar_lite_repeater` | `xiao_nrf52840_ble` (`xiao_nrf52840_ble_sense` only if `INFO_UF2.TXT` says `SeeedXiaoSense`) | staged + rollback |
| Ikoka Stick / Nano / Handheld nRF | `ikoka_stick_nrf_*`, `ikoka_nano_nrf_*`, `ikoka_handheld_nrf_e22_30dbm_repeater` | `xiao_nrf52840_ble` (XIAO inside) | staged + rollback |
| Seeed SenseCAP Solar P1 | `SenseCap_Solar_repeater` | `sensecap_solar_p1` | staged + rollback |
| LilyGo T-Echo | `LilyGo_T-Echo_repeater` | `lilygo_techo` | staged + rollback |
| Elecrow ThinkNode M1 | `ThinkNode_M1_repeater` | `thinknode_m1` | staged + rollback |
| Elecrow ThinkNode M6 | `ThinkNode_M6_repeater` | `thinknode_m6` | staged + rollback |
| Seeed Wio Tracker L1 / L1 1W | `WioTrackerL1_repeater`, `WioTrackerL1-1W_repeater` | `wio_tracker_l1` | staged + rollback |
| Pro Micro nRF52840 / Faketec | `ProMicro_repeater` | `promicro_nrf52840` | staged |
| Seeed SenseCAP T1000-E | `t1000e_repeater` | `t1000_e` | staged |
| Elecrow ThinkNode M3 | `ThinkNode_M3_repeater` | `thinknode_m3` | staged |
| RAK WisMesh Tag | `RAK_WisMesh_Tag_repeater` | `wismesh_tag` | staged (387 KB, close to the limit) |
| Minewsemi ME25LS01 | `Minewsemi_me25ls01_repeater` | `minewsemi_mx25le01` | staged |
| Heltec Mesh Node T114 | `Heltec_t114_without_display_repeater`, `Heltec_t114_repeater` | `heltec_t114` | staged; with display only as a light build |
| RAKwireless RAK4631 | `RAK_4631_repeater` | `wiscore_rak4631_board` | staged only as a light build (full: 459 KB) |
| RAKwireless RAK3401 | `RAK_3401_repeater` | `wiscore_rak3401` | staged only as a light build (full: 429 KB) |
| Heltec Mesh Node T096 | `Heltec_t096_repeater` | `heltec_t096` | staged only as a light build (full: 432 KB) |
| Heltec Mesh Node T1 | `Heltec_t1_repeater` | `heltec_t1` | staged only as a light build (full: 431 KB) |
| Seeed SenseCAP MeshTracker X1 | `MeshTracker_X1_repeater` (mostly a companion: `MeshTracker_X1_companion_radio_*`) | `meshtracker_x1` (our own board, see below) | staged only as a light build (full: 430 KB); companion: Bluetooth DFU of the full 427 KB build + DFU rollback |

"staged": the final copy survives a power cut. "rollback": also goes back to the old image if the new
one does not come up. A full build over 396 KB on a board without rollback updates the old way even
with our bootloader. Sizes are of the 2026-10-21 builds; CI's size check (`tools/check-size.sh`) has the
current ones.

**nRF52 on the stock bootloader** (no OTAFIX board): LoRa OTA the old way, a power cut in the final
copy leaves the node in the bootloader.

| Board | Repeater env(s) | Note |
| --- | --- | --- |
| GAT562 30S Mesh Kit / Mesh EVB Pro / Mesh Tracker Pro | `GAT562_*_repeater` | RAK4631 clone; the RAK4631 file is not checked on it |
| Muzi Works R1 Neo | `R1Neo_repeater` | RAK4631 layout; not checked |
| Muzi Works Base Duo / Uno | `muzi_base_duo_repeater`, `muzi_base_uno_repeater` | |
| Heltec Mesh Solar | `Heltec_mesh_solar_repeater` | |
| Heltec Mesh Tower V2 | `Heltec_tower_v2_repeater` | |
| Heltec Mesh Pocket | `Mesh_pocket_repeater` | |
| LilyGo T-Echo Card | `LilyGo_T-Echo_Card_repeater` | has a 4 MB QSPI flash, but no OTAFIX board |
| LilyGo T-Echo Lite | `LilyGo_T-Echo-Lite_repeater` | |
| LilyGo T-Impulse Plus | `LilyGo_T_Impulse_Plus_repeater` | |
| Elecrow ThinkNode M4 | `ThinkNode_M4_repeater` | |
| Elecrow ThinkNode M8 | `ThinkNode_M8_repeater` | |
| Keepteen LT1 | `KeepteenLT1_repeater` | |
| Seeed Wio-WM1110 | `wio_wm1110_repeater` | |
| B&Q Nano G2 Ultra | `Nano_G2_Ultra_repeater` | |

**ESP32 (stock, nothing to install):** LoRa OTA into the other app partition, on trial, with rollback.
Ebyte EoRa-S3, Generic E22 (SX1262 / SX1268), Heltec CT62, Vision Master E213 / E290, RC32 (with and
without display), Wireless Tracker (V1, V2), WiFi LoRa 32 V2 / V3 / V4 (all V4 variants), Wireless Paper,
Wireless Stick Lite V3, LilyGo T3-S3 (SX1262 / SX1276), T-Beam (SX1262 / SX1276), T-Beam 1W, T-Beam S3
Supreme, T-Deck, T-ETH Elite, T-LoRa V2.1-1.6, M5Stack Unit C6L, Meshadventurer (SX1262 / SX1268),
Meshnology W12, RAK3112, B&Q Station G2 / G3 (also logging), Tenstar C3 (SX1262 / SX1268), ThinkNode M2 /
M5 / M7, Waveshare S3 LR1121, Seeed XIAO ESP32-C3 / S3 / S3 + Wio.

**RP2040 and STM32 (stock, no LoRa OTA, update by cable):** Raspberry Pi Pico W, RAK11310, Waveshare
RP2040-LoRa, Seeed XIAO RP2040; RAK3172 (RAK_3x72), Tiny Relay, Seeed Wio-E5 mini and dev board.

### SenseCAP MeshTracker X1 (`meshtracker_x1`)

OTAFIX has no X1 board, so `bootloader/boards/meshtracker_x1/` is ours (`build.sh` copies it into
`src/boards/`): pins from `variants/meshtracker_x1/variant.h`, USB ids, UF2 board id and the button scheme as
Seeed's factory bootloader (`UF2 Bootloader 0.10.0-18`, VID/PID 2886:0057, `nRF52840-MeshTracker-X1-v1`) and
the Meshtastic bootloader's `mesh_tracker_x1`. Why: Seeed's bootloader is a stock Adafruit one, whose
Bluetooth DFU is dual-bank only, so an app may be at most ~405 KB (half the app area); the X1 companion
is 427 KB, and the bootloader turns it down right after the image size (the app stays, the X1 restarts
into it). Ours writes single-bank, as on every other board.

- The X1 has no RESET button (P0.18 has none), so no double reset. **Hold the button for 3 s while it starts**
  (wake from off, or plug USB in while holding): after 3 s it goes on at once, as Seeed's does, and the LED is
  white (red + blue next to the blinking green, `BUTTON_DFU_HOLD_LEDS`) for the whole DFU; you may let go. Then UF2
  on the `X1` drive when a USB host is there within 10 s, else Bluetooth DFU (`MTX1_DFU`) for 5 minutes. The hold is measured before the staged work, which it
  skips, as a double reset does. A short press only wakes the X1, as before.
- QSPI GD25Q64C (8 MB), supply on P0.15 (`OTA_STAGE_QSPI_PWR_1`). The 2 MB layout above sits in the **last**
  2 MB (`OTA_STAGE_QSPI_BASE` 0x600000, the same in `board.h` and in the X1 envs): the companion's file system
  keeps the first 7 MB (one-time move of its files, `QspiFsSplit.h`), the DFU backup and rollback the last 1 MB.
- Install once: hold the button and plug USB in, keep holding until the LED is white (Seeed's bootloader), copy
  `update-meshtracker_x1_bootloader-…_nosd.uf2` to the `X1` drive. Seeed's bootloader takes it because the
  VID/PID in it are the same; the firmware is kept. Back to Seeed's: its
  [Bootloader.zip](https://files.seeedstudio.com/wiki/SenseCAP/Meshcore/MeshTrackerX1/Bootloader.zip) over USB serial
  (`adafruit-nrfutil --verbose dfu serial --package Bootloader.zip -p <port> -b 115200 --singlebank --touch 1200`).
- Risk: with no RESET and no SWD header, a bootloader that does not start needs a SWD programmer on the
  board's test pads. Not hardware-tested yet.

### Adding a board

A board needs its own folder in OTAFIX `src/boards/`, or in `bootloader/boards/` when OTAFIX has none
(then `build.sh` builds it with no change; `BUTTON_DFU_HOLD` / `_MS` for a board with one button and no
RESET button). To
give it rollback: its QSPI pins (`OTA_STAGE_QSPI_*`, nRF pin numbers) in its `board.h` in
`otafix.patch`, and `-D QSPI_STORAGE=1` in its repeater env. The flash must be at least 2 MB. If the
app switches the flash's supply on (a power-enable pin), name that pin as `OTA_STAGE_QSPI_PWR_1` (and
`_2`): after a reset the pins float, so the bootloader drives them high itself (ThinkNode M6: P0.27
and P0.21; T-Echo, ThinkNode M1: P0.12).

## Build

```
bootloader/build.sh                      # every board
bootloader/build.sh xiao_nrf52840_ble    # or the boards you name
```

Needs `arm-none-eabi-gcc` and `pip install intelhex`. Output: `bootloader/_out/<board>/`. CI:
`.github/workflows/build-bootloader.yml` (tag `bootloader-v*` makes a release).

## Install

Double-tap RST, copy `update-<board>_bootloader-…-mcota5_nosd.uf2` to the drive. Use the file for your
board (`INFO_UF2.TXT` on the drive names the board the bootloader was built for; on a Xiao use Sense
only if it says `SeeedXiaoSense`).

The update writes the new bootloader into the top of the app area first (as stock OTAFIX does). That is
free on a repeater; on a companion with ExtraFS do the erase that the OTAFIX README asks for.

## Layout (nRF52840)

| where | what |
| --- | --- |
| `0xCD000` | the rescue firmware (up to `0xEBFF0`), its info block at `0xEBFF0` (`RSQ1`, size, CRC-32) (mcota3, no QSPI) |
| `0xEC000` | the rescue firmware's config page (identity, admin password, radio at `+0`; battery limit at `+0x100`), written by the app firmware; the sticky-rescue words at `+0xFE0` (8 words, mcota4) are the bootloader's |
| `0xFD7F8` | `"MOT1"` + features (1 staged install, 2 QSPI + rollback, 4 double reset without USB -> Bluetooth DFU, 8 rescue firmware, 16 self-heal, 32 sticky rescue / deliberate resets, 64 rollback after a DFU): the firmware reads it |
| `0xFF000` | bootloader settings (28 bytes), then from `0x400` 24 record slots of 128 bytes |
| QSPI `0x000000` | the new image (repeaters with `QSPI_STORAGE`) |
| QSPI `0x0D0000` | the repeater's mailbox (24 slots of 16 KB) |
| QSPI `0x130000` | the image that ran before (rollback) |

A normal DFU (UF2, BLE) erases the settings page and with it every record.
