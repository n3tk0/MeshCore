# CLI Commands

This document provides an overview of CLI commands that can be sent to MeshCore Repeaters, Room Servers and Sensors.

## Navigation

- [Operational](#operational)
- [Neighbors](#neighbors-repeater-only)
- [Posts](#posts-room-server-only)
- [Statistics](#statistics)
  - [Diagnose](#diagnose-repeater-room-server-companion)
- [Logging](#logging)
- [Information](#info)
- [Packet filter](#packet-filter-filter)
- [Configuration](#configuration)
  - [Radio](#radio)
  - [System](#system)
  - [Routing](#routing)
  - [ACL](#acl)
  - [Region Management](#region-management-v110)
    - [Region Examples](#region-examples)
  - [GPS](#gps-when-gps-support-is-compiled-in)
  - [Sensors](#sensors-when-sensor-support-is-compiled-in)
  - [Bridge](#bridge-when-bridge-support-is-compiled-in)
  - [Ethernet](#ethernet-when-ethernet-support-is-compiled-in)

---

## Operational

### Reboot the node
**Usage:** 
- `reboot`

**Note:** No reply is sent.

---

### Power-off the node
**Usage:**
- `poweroff`, or
- `shutdown`

**Note:** No reply is sent.

---

### Reset the clock and reboot
**Usage:**
- `clkreboot`

**Note:** No reply is sent.

---

### Sync the clock with the remote device
**Usage:** 
- `clock sync`

---

### Mesh clock: set an unset clock from the adverts it hears (repeater, this fork)
**Usage:**
- `clock mesh` (state)
- `clock mesh on|off`
- `clock mesh quorum <3-16>` (default 5), `clock mesh window <10-3600 secs>` (default 300), `clock mesh timeout <10-1440 mins>` (default 360)

**Example reply:** `> on, waiting, src 3/5 w300s t360m, last never, now 20:50 15/5/2024 UTC, skip stamp 0 hop 41 new 6`

**Notes:**
- Off by default. For a repeater with no RTC, GPS or app that sets its clock: until then `filter age`, the malformed-time check and time-based limits stay inactive (the clock boots at 2024).
- Each verified advert (signature checked) heard with no hop between, from a repeater already in the neighbour table before that advert, is one sample per node. Flood adverts, adverts from a node heard for the first time, and shared contacts are not used. Stamps before the firmware build date or more than 1 year after it are refused (Dutch: 5 years). Once `quorum` nodes agree within `window` seconds of the median, and they are a majority, the clock is set to their median. Without a neighbour table (`MAX_NEIGHBOURS` 0) every zero-hop advert counts.
- The state line ends with `skip stamp S hop H new N` once something was skipped: S = bad stamp (before build / too far ahead), H = heard over a hop, N = direct but origin not yet a known neighbour.
- Only an unset clock is set. A clock set by `time`, `clock sync` (also by the app at login) or GPS is never touched (`standby`). After its own sync it corrects 30 s-10 min of drift every 6 h. While the clock is mesh clock's, `time` and `clock sync` may also set it back (forged adverts could have pushed it ahead); that hands the clock to the admin. A reboot that keeps the clock (RTC chip, ESP32 time backup) goes on with drift correction instead of `standby` (`own` in `/prefs.json`).
- Advert stamps are not a root of trust (identities cost nothing): this gives a plausible time, not an authoritative one. Ported from Dutch-MeshCore. Kept in `/prefs.json` (`clock`).

---

### Display current time
**Usage:**
- `clock`

Shows UTC, or the local time with its offset (`14:30 - 4/12/2026 UTC+2`) when `tz.offset` / `tz.dst` are set (this fork).

---

### Time zone (this fork; the same register as the companion's)
**Usage:**
- `get tz.offset` / `set tz.offset <hours>`: -12..+14, half hours allowed (`5.5`)
- `get tz.dst` / `set tz.dst <on|off>`: EU summer time on top of the offset

Only the shown time changes (`clock`, the replies of `clock sync` and `time`); the clock itself stays UTC. The LoRa OTA
app shows both on the repeater's Settings page.

---

### Set the time to a specific timestamp
**Usage:** 
- `time <epoch_seconds>`

**Parameters:**
- `epoch_seconds`: Unix epoch time

---

### Send a flood advert
**Usage:** 
- `advert`

---

### Send a zero-hop advert
**Usage:**
- `advert.zerohop`

---

### Start an Over-The-Air (OTA) firmware update
**Usage:**
- `start ota`

On an nRF52 repeater of this fork: also opens the Bluetooth link for the app (as `start ble`) and adds the Bluetooth DFU service; the reply is `OK - mac: <address> code: <one-time code> ble: 10 min`.

---

### Bluetooth link for the app (nRF52 repeaters of this fork)
**Usage:**
- `start ble`
- `stop ble`

**Notes:**
- `start ble` advertises for 10 minutes after the last frame and replies `OK - mac: <address> code: <16 hex> ble: 10 min`. The app sends the code first; then the console, the admin requests (status, telemetry, history) and the LoRa OTA packets go over Bluetooth. A new code every time; 5 wrong codes close the window.
- `stop ble` closes it at once.
- Build without it: `-D NO_REPEATER_BLE`.

---

### LoRa OTA: status, switch, running image (repeaters with LoRa OTA)
**Usage:**
- `ota status`
- `set ota on` / `set ota off`
- `ota sha`
- `ota rollback`

**Parameters:**
- `ota sha`: SHA-256 of the running firmware image (64 hex characters) and its size in bytes, e.g. `> 9f86...0a08 412345 bytes`. It is the value the LoRa OTA app compares with the SHA-256 of the `.bin` files in the GitHub releases (`ota-manifest.json`, `SHA256SUMS`) to find the exact firmware to make the delta from. It is kept in the file `/ota_sha` (valid for this build only), so only the first call after a new firmware hashes the image (a few seconds). `Err - not now` while an update is running.
- `ota status` also shows the ident: `<version> <date> <commit>|<board> <build>`.
- `ota status` also says when the bootloader went back to the firmware that ran before the last update: `rolled back (trial)` (the new one was never confirmed), `rolled back after crashes` (bootloader mcota3, QSPI boards: it crashed 3 times in a row within 10 minutes of its start; mcota4 does this only for a new firmware still on trial, or when a confirmed one was damaged and its copy too), `rolled back by hand` (`ota rollback`).

### Rescue firmware (nRF52 repeaters without QSPI flash, bootloader mcota3 or newer)
**Usage:**
- `rescue info`
- `rescue`

**Parameters:**
- `rescue info`: whether this repeater can have a rescue firmware (bootloader and layout) and whether it is installed and whole (its CRC is read again here; at start it is read once and cached for the LoRa OTA INFO and for `rescue`). The LoRa OTA app installs it before the first update.
- `rescue`: restarts into the rescue firmware in 3 s (to test it); `Err - rescue firmware damaged (see rescue info)` when its CRC is wrong. The bootloader also starts it by itself when the firmware is not valid or crashed 3 times in a row within 10 minutes of its start; with bootloader mcota4 (`feat=...,sticky`) it then stays the rescue firmware over a power cut or the reset pin, until it has been asked for the firmware again (`start main`, its own retry) and that ran 10 minutes, or a new image or a DFU came. `rescue` by hand is not sticky.

In the rescue firmware (it answers the admin login with the same password; no Bluetooth, no USB serial) the console has only:
- `ver`: its ident (`rescue-<version> ...`).
- `ota status`: the LoRa OTA state.
- `start main` / `reboot`: start the normal firmware again (it also tries that by itself: first 30 minutes after it started, then every 6 hours; mcota3: every 6 hours). One more crash and it is back.

The rescue firmware also guards the battery: with the repeater's `battsave` `off` step (else a little under `critical`), the radio goes off below that voltage and it sleeps until the battery is back (+150 mV) or there is external power. The limit is written by the repeater (at start and when `battsave` changes); none written: no protection.

Send a firmware with the LoRa OTA app: it is sent whole (no delta), so it takes longer.

---

### Erase/Factory Reset
**Usage:**
- `erase`

**Serial Only:** Yes

**Warning:** _**This is destructive!**_

---

## Neighbors (Repeater Only)

### List nearby neighbors
**Usage:** 
- `neighbors`

**Note:** The output of this command is limited to the 8 most recent adverts.

**Note:** Each line is encoded as `{pubkey-prefix}:{timestamp}:{snr*4}`

---

### List nearby neighbors with names
**Usage:**
- `neighbors.names`
- `neighbors.names <offset>`

**Parameters:**
- `offset` (optional): Zero-based starting index into the newest-first neighbor list.

**Note:** Each line is encoded as `{pubkey-prefix}:{secs_ago}:{snr*4}:{name}`. When more neighbors remain after a page, a trailing `+` line is appended so the caller can request the next page using the updated offset.

---

### Remove a neighbor
**Usage:** 
- `neighbor.remove <pubkey_prefix>`

**Parameters:** 
- `pubkey_prefix`: The public key of the node to remove from the neighbors list. This can be a short prefix or the full key. All neighbors matching the provided prefix will be removed.

**Note:** You can remove all neighbors by sending a space character as the prefix. The space indicates an empty prefix, which matches all existing neighbors.

---

### Discover zero hop neighbors

**Usage:** 
- `discover.neighbors`

---

## Posts (Room Server Only)

### Post a message as the room server
**Usage:**
- `room.post <message>`

**Parameters:**
- `message`: The text of the post

**Note:** The post is stored and pushed to logged-in clients like a client's post, with the room server as its author.

---

## Statistics

### Clear Stats
**Usage:** `clear stats`

---

### System Stats - Battery, Uptime, Queue Length and Debug Flags
**Usage:** 
- `stats-core`

**Serial Only:** Yes

**Note:** Output format: `{"battery_mv":<mV>,"uptime_secs":<secs>,"errors":<flags>,"queue_len":<count>}`

**Note:** `errors` is a bitmask shown as "Debug flags" in the app's repeater status.

| Value | Flag | Meaning |
|-------|------|---------|
| 1 | `ERR_EVENT_FULL` | A packet failed to send because the memory pool was full. |
| 2 | `ERR_EVENT_CAD_TIMEOUT` | After waiting 4 seconds for a gap, a packet was transmitted into a busy network. |
| 4 | `ERR_EVENT_STARTRX_TIMEOUT` | The radio was out of receive mode for more than 8 seconds. |

Flags stay set until the node reboots or `clear stats` is run.

---

### Power - Battery and power sources
**Usage:** `power`

**Example reply:** `batt:4012 mV usb:no solar_chg:n/a ext:no charger:no`

**Notes:**
- With an INA219 in the battery line (battery on Vin+), `batt` comes from it (bus voltage plus the shunt drop), otherwise from the board's ADC. The battery current and the IBAT / IBUS calibration are described under `charger`.
- `n/a`: the board cannot tell.

---

### Battery - charge, time left, mAh in and out (Repeater Only)
**Usage:**
- `battery`
- `battery capacity` (show) / `battery capacity <mAh>` (set; 0 = learn it, the estimate counts meanwhile)
- `battery test start` / `battery test stop` / `battery test` (measure the capacity with charging held off; progress or the last result)
- `battery estimate` (the capacity estimate from rest points) / `battery estimate reset` (forget it, e.g. other cells)

**Example reply:** `3987 mV, 72%, left 41h, now 35 mA, today +420/-310 mAh, yesterday +510/-640, cap ~2400 est, no sun 5.8d`

**Example reply (estimate):** `est 2400 mAh from 3 (w 96%), last 2310, from 3828mV/80% 14h ago, rest, night 12.4 mA, no sun 5.8d`

**Notes:**
- Needs an INA219 in the battery line for the counted %, time left and mAh; without one only the voltage and a rough % `(by voltage)`.
- The capacity is learnt from a full charge (4.15 V and only a trickle going in for 2 minutes) down to 3.3 V, or set by hand; kept in `/batt_cap`.
- `battery test` (BQ25798 boards only) measures the capacity of a battery the sun fills every day, where the estimate below never sees a 20 % drop. `start` waits for a full charge, then holds charging off. The panel still feeds the node in the sun, so the battery goes down at night only. At a 20 % drop by the resting voltage, at 3.80 V, or after 7 days (then 10 % is enough) charging comes back by itself and the battery fills up; the mAh that went in / the drop = the capacity. It takes about 4 days with 1500 mAh, a week or more from 3400 mAh up, at a night load of 7 mA; less with a higher load. The result becomes the estimate (`/batt_est`), and `real load = shown x0.56` tells how far off the discharge reading is (then `charger ibat cal`). `stop`, a restart, 10 min without readings or LiFePO4 end the test and charging goes on as usual. The status shows `btest=fill|drain|refill` and `charger` says `held: battery test` meanwhile. The drop comes from the voltage curve of a typical Li-ion cell: enough to tell one cell from two, not a lab value; do not run it in a frosty week, a cold cell reads low.
- Estimate without waiting for full to empty: at night, 2 h after the last charge current or external power (charging, or 3 readings in a row under 1 mA out: a full cell on a power-path charger whose panel feeds the node, USB), the cell carries only the node's few mA, so its voltage gives a percentage from the voltage curve. Every 30 min of such rest a point is taken (mean voltage, readings over 60 mA left out). Points on the flat ends of the curve (above 99.5 % or under 0.5 %, e.g. a cell resting at 4.17 V) are not taken. When two points differ by 20 % or more (usually last night and tonight with sun in between, or a long night on the steep low end), the net mAh counted between them / the percent difference is one capacity sample. Samples are averaged weighted by their percent difference, older ones fading (the last ~200 percent points count), so it adjusts as days come in; a sample with the wrong sign or over 3x away from the estimate (after 3 samples) is left out, but the third far one in a row starts the estimate again from it (other cells without `battery estimate reset`). Two points at temperatures 10 °C or more apart (the chip's own sensor, only the difference counts) give no sample: the first point waits up to 3 days for one like it, then the newest takes its place (`last left out (temperature)`). A gap in the readings (over 10 min) or a first point older than 10 days starts a new pair. Kept in `/batt_est`.
- While no capacity is set or learnt (`battery capacity 0`) the estimate is used for %, time left and days without sun (`cap ~2400 est`). With one set by hand that one counts and the estimate is shown next to it; under 70 % of it (from 2 samples) the reply says `CHECK CELLS` (e.g. one of two parallel cells lost contact). `battery capacity <mAh>` does not clear the estimate.
- `no sun 5.8d`: the counted charge above empty (3.3 V) / the mean current at rest x 24 h, i.e. how long it runs with no charging at all. The status line shows it as `nosun=5.8d`.
- LiFePO4 (`charger chem lifepo4`): no points (the curve is ~10 mV per 10 % in the middle), only the night current; set the capacity by hand.
- Only in repeater builds; not on companions or STM32 (flash).
- Accuracy: the voltage curve is a generic Li-ion one; expect about +-15 %, worse when the current sensor has an offset at the node's few mA (calibrate with `charger ibat` / an INA219).

---

### Battery saving steps (Repeater Only)
**Usage:**
- `battsave` (state)
- `battsave on|off`
- `battsave <low> <crit> <off>` (mV; 0 leaves a step out)
- `battsave norelay <mV>|0` (this fork; 3000-4500, between `crit` and `off`; 0 = not used, the default)

**Example reply:** `on, step normal, 3987 mV; low 3600 crit 3450 off 0 norelay 0 held 0`

**Notes:**
- Not the same as upstream's `powersaving` (the MCU sleeps between packets and the radio keeps listening); both can be on.
- `low`: adverts half as often, the mailbox stops writing to flash. `critical`: no LoRa OTA and no mailbox. `norelay` (only when set): as `critical`, and other nodes' traffic (flood and direct) is no longer relayed, while the repeater stays reachable (adverts, admin login, CLI, status, telemetry); `held` counts the packet copies it did not relay since boot (a packet heard from several neighbours counts once per copy) (idea from Dutch-MeshCore's battery gate). `off`: radio off, the node only checks the battery and restarts when it is 150 mV above `off` or on external power.
- Default: `low` 3600 and `critical` 3450 on, `off` not used (0). Turn it on by hand with `battsave 3600 3450 3300` once the battery reading is checked: a wrong reading would take the radio away and only a battery 150 mV above `off` brings it back. On ESP32 the node wakes every 30 min and, if the battery is still low, sleeps again before starting the radio.
- A step down needs 3 readings in a row below it, a step up 100 mV above. External power is always `normal`. Kept in `/psave`.

---

### Charger - BQ25798 (Repeater Only)

Per board (xiao-solar-lite, xiao-solar v0.4/v0.5, solar-smart-mppt): what each has, the `charger` / `smppt` commands and how the MSPM0 is flashed, in Bulgarian: [solar-boards.bg.md](solar-boards.bg.md).

One command for every board with a BQ25798. With the chip on the node's own I2C bus (xiao-solar-lite, xiao-solar v0.4; env `Xiao_nrf52_solar_lite_repeater`) it talks to the chip. When no BQ25798 is on the bus but a solar-smart-mppt / xiao-solar v0.5 MSPM0 answers on 0x42 (envs with `ENV_INCLUDE_INA260`), the same words go to the MSPM0 and every change is saved in the board's flash (see `smppt` for the rest of its settings).

**Usage:**
- `charger` (state and settings)
- `charger chem liion|lifepo4` (VREG 4.20 V / 3.60 V)
- `charger ichg <mA>` (charge current, 100..2000; default 1000)
- `charger vin mppt|<mV>` (MPPT, the default, or a fixed input voltage limit 3600..22000)
- `charger vin mppt <pct>` (MPPT with the VOC_PCT share of the open-circuit voltage: `63`, `69`, `75`, `81` (default) or `88` = 62.5 / 68.75 / 75 / 81.25 / 87.5 %, REG15 bits 7:5; other values are refused; `charger vin mppt` keeps the current share and leaves auto ("auto" only with `charger vin mppt auto`); direct BQ25798 only, saved in `/charger`, a file without it reads as 81, also an 11-byte one)
- `charger vin mppt auto` (MPPT scan mode, direct BQ25798 only, saved in `/charger`; an older file reads as not auto): in fast charge with MPPT running the firmware scans by itself and sets VOC_PCT to the code nearest to the best share found. Scan (~30 s): Voc is measured with EN_HIZ (~1.2 s), EN_MPPT goes off and a fixed VINDPM = share x Voc is held for 62.5, 65 ... 90 % (2.5 % steps, 100 mV), ~2 s a step; steps whose VINDPM would be under 3.9 V (VPOORSRC region: HIZ / PG loss on small 5-6 V panels) are skipped, and with fewer than 3 steps left there is no scan (`scan failed: panel too low`, next try in an hour); at each step one-shot ADC, P = VBUS x IBUS. The first step is measured again at the end: if the power moved by more than 20 % (clouds) the scan is thrown away and tried again after 10 min. Then VOC_PCT (62.5 / 68.75 / 75 / 81.25 / 87.5 %) nearest to the best share, EN_MPPT back on. First scan ~2 min after the conditions are met in a sun session (VBUS, PG, no HIZ, CHG_STAT = fast, MPPT on), then once an hour while they hold; not in CV / taper / done (the load limits the input then). The 10 s poll waits during a scan. `charger vin mppt auto` always starts from the default share 81 (81.25 %), whatever share was set before, and writes it to REG15 at once (reply `OK, mppt auto from 81%`); the scan then moves it. The chosen share is kept in RAM only: after a restart with auto on it starts from 81 again (a share saved earlier is ignored) and the first scan corrects it. `charger` shows `mppt auto 75%`, and `scan 5/13` while scanning. `charger vin mppt` (bare) / `charger vin mppt <pct>` / `charger vin <mV>` leave auto.
- `charger scan` (start a scan now, in any MPPT mode, also outside fast charge; `OK - scan started`; with `vin mppt <pct>` it only measures, the share is not changed) and `charger scan last` (the last result: `scan 12m ago: best 75.0% 1234mW, 81% 1200mW | 62:870 65:900 ...`, share % : mW, or `scan failed: clouds 3m ago`; when a later scan failed after a good one, the good table comes first and a short note ends it: `...| 62:870 ... 90:600; last try: clouds 3m` (the note is dropped when it does not fit the 155 bytes; skipped steps are not listed); while running: `scan running 5/13`)
- `charger ntc on|off` (an NTC on J3; off = `TS_IGNORE`, the default). With `on` the cell temperature is read from the NTC (`cell 23C` in the reply, temperature in the battery telemetry channel) every 10 s while the panel gives power; on battery alone once every 10 min and only above 3.3 V (the TS channel keeps REGN on and stops the ADC under 3.2 V; a conversion that hangs is started again without TS). A value is shown up to 15 min after it was measured. `NTC open?`: `ntc on` but no NTC found on J3.
- `charger cold <mA>|off` (with `ntc on`, direct BQ25798 only; saved in `/charger`, default 100 mA, range 50..250): the chip stops charging under its own T1 (0 °C by its TS comparator, which reads about 3 °C colder than the firmware's NTC value). Under +5 °C (our reading; or when the chip reports TS_COLD under +7 °C) the firmware sets `TS_IGNORE` and limits the charge current to this value (~C/50..C/70 for 5000-6800 mAh cells), so a cold morning still charges, as a BQ25606 without NTC does. Under -10 °C it stops charging (`EN_CHG` off) until -8 °C; back to the chip's own TS (JEITA) from +7 °C. A cold cell with no reading (TS_IGNORE can hide the NTC from the ADC) stays cold for 5 min, so TS_IGNORE does not swing on and off; then the firmware clears TS_IGNORE for about 35 s and the next reading decides (no reading either: the NTC is gone, the chip's TS is used). Without a cell reading and not cold (NTC open, TS not converted for 15 min) the chip's TS is used. `charger` shows `cold 100mA` or `cold stop`; `charger cold` shows the setting and the state. `off`: the chip's 0 °C stop as before.
- `charger shipfet on|off` (Q2 fitted, the default; `off` when JP3 is closed)
- `charger cutoff <mV>|off` (Li-ion 2900..3800, default 3300; LiFePO4 2900..3300, default 3000)
- `charger ship` (cut the battery off for transport or storage)
- `charger ibat` (battery current of the BQ25798: raw ADC > corrected, the INA219's when one is in the battery line; then, per direction, the source of its curve and the number of points that count, and the line used outside the curve as build flags: `bq -24>-12 ina -12 | chg default 0p | dis auto 3p | CHG_OFFSET_X10=0 CHG_GAIN_X1000=1000 DIS_OFFSET_X10=120 DIS_GAIN_X1000=1000`; source `default` (the build's offset / gain, no points), `auto` (learnt from the INA219), `manual` (at least one point by hand) or `build` (only points from `BQ25798_IBAT_*_CURVE`); `BAD2` = 2 points are ignored as nonsense or out of order)
- `charger ibat curve [chg|dis] [2]` (the points of one direction, default `dis`, five per page, `2` = the rest: `dis 3:-5>-3a24 5:-8>-5a14 12:-24>-12m 20:-31>-20a12*`; nominal mA : raw > true (mA), then `a<n>` auto with n samples (`*` = not used yet), `m` manual, `d` build default, `!` ignored (nonsense or out of order); ` ..2` at the end = there are points on page 2)
- `charger ibat export chg|dis [2]` (page 1 = points 0..4, page 2 = the rest as `BQ25798_IBAT_<dir>_CURVE2`; paste both lines into `build_flags`, the two are joined at boot; the points that count as a line to paste into `build_flags` in platformio.ini: `-D BQ25798_IBAT_DIS_CURVE='"-24:-12,-60:-48,-230:-200"'`; raw:true pairs in mA, one decimal allowed)
- `charger ibat cal <mA>` (this raw IBAT reading is really `<mA>` by a multimeter; `+` charging, `-` discharging, the sign must match the raw reading; the point nearest to `<mA>` of that direction is set (replaces an auto one; auto learning leaves a manual point alone); refused when the point is nonsense (true differs from raw by over max(50 mA, 15 % of true), or true/raw outside 0.5..1.5 from 50 mA) or out of order with another manual point; saved at once in `/ibatcal`)
- `charger ibat clear [auto]` (drops all calibration points, auto and manual; `auto` drops only the learnt ones; auto learning starts again when an INA219 is present)
- `charger ina [bat|sun]` (where the INA219 is, saved in `/charger`; default `bat`. `bat`: in the battery line, as before. `sun`: on the solar input (panel on Vin+, charger on Vin-, so that the panel current reads positive): the INA219 then calibrates the BQ25798 IBUS ADC, IBAT learning is paused (no INA219 override of the battery current, which is the BQ's own IBAT with its calibration), and the INA219 is not taken as the battery gauge or battery voltage source; it is still a telemetry channel. Without an argument: the position. The status line adds `, ina sun` when it is on the panel; `charger ibat` starts with `paused: ina on sun`, `charger ibus` with `paused: ina on bat` while the other one learns)
- `charger ibus` (panel current of the BQ25798: raw IBUS > corrected, and the INA219's when it is on the solar input; then the source of the curve (`none`, `auto`, `manual`, `build`) and the number of points that count: `bq 330>300 ina +300 | auto 4p`)
- `charger ibus curve [2]` / `charger ibus export [2]` (as `charger ibat ... chg`, points at 5, 10, 20, 50, 100, 200, 500, 1000, 2000 mA: `ibus 5:6>5a14 10:11>10a12 ..2`; the export lines are `-D BQ25798_IBUS_CURVE='"raw:true,..."'` and `BQ25798_IBUS_CURVE2` for the points from index 5, in mA, to paste into `build_flags`)
- `charger ibus cal <mA>` (the current raw IBUS reading is really `<mA>`, 1..3000, by a multimeter; works with the INA219 on either position; the same limits as `charger ibat cal`; saved at once in `/ibuscal`)
- `charger ibus clear [auto]` (drops all IBUS calibration points; `auto` only the learnt ones)
- IBUS curve: the same kind as the IBAT charge side (piecewise linear, same sanity limits, stable pairs, running mean of 24, 12 samples to be used / 6 from 500 mA), learnt only with `charger ina sun` and the panel present (VBUS), a reading of 0 or less is not corrected and the corrected value is never negative. Own file `/ibuscal` (header `IBU` + version, same layout as `/ibatcal`; atomic write; at most hourly), so an older `/ibatcal` is unaffected. The correction applies to the panel current in the status line (`sun 17.9V 310mA`), the telemetry (panel channel: current and power) and the MPPT scan's power comparison. Build defaults: `-D BQ25798_IBUS_CURVE='"raw:true,..."'` and `BQ25798_IBUS_CURVE2`
- With an INA219 in the battery line, the battery current everywhere (status, telemetry, `battery` counters, `charger`) is the INA219's; the BQ25798 IBAT, corrected by the calibration curve, is used without one. The curve is piecewise linear per direction (the sign of the raw reading): charge points at 5, 10, 20, 50, 100, 200, 500, 1000, 2000 mA, discharge points at 3, 5, 8, 12, 20, 35, 60, 120 mA (the node discharges a few tens of mA; TX bursts are too short to pass the stability filter). A sample belongs to the point nearest to its TRUE current (bucket edges = geometric midpoints; the first point takes everything under, the last everything over); a point keeps the mean raw and mean true value. A raw reading is interpolated linearly between the two neighbouring points; beyond the end points the line goes on from the end point with the gain of the two-point fit (low point under 60 mA, high point from 150 mA, discharge from 60 mA; one point = gain 1, offset only), with no point at all the build offset + gain applies. Empty points are normal. A point is ignored when true differs from raw by over max(50 mA, 15 % of true), when true/raw is outside 0.5..1.5 (from 50 mA), or when the raw values do not grow with the true ones (a manual point wins over an auto one, else the lower stays). Auto learning: pairs of (BQ, INA219) readings where both held still for two samples in a row (within 3 mA or 4 %) go into a running mean (last 24) per point; a point is used from 12 samples, from 6 for the rare high currents (charge 500 mA and up, discharge 60 and 120 mA). The curve is in its own file `/ibatcal` (header `IBC` + version, 18 points, CRC16; written through a temp file and rename; a missing or damaged file = no curve): written when a point first becomes usable or moves by more than 4 mA (3 % at high current), at most once an hour (the first one 10 minutes after boot). A `/charger` file of the previous build (with two points per direction) is imported into the curve when there is no valid `/ibatcal`. Build defaults: `-D BQ25798_IBAT_CHG_OFFSET_X10=` / `BQ25798_IBAT_CHG_GAIN_X1000=` / `BQ25798_IBAT_DIS_OFFSET_X10=` / `BQ25798_IBAT_DIS_GAIN_X1000=` (0.1 mA, 0.001; default 0 / 1000) for a direction without points, and `-D BQ25798_IBAT_CHG_CURVE='"raw:true,..."'` / `BQ25798_IBAT_DIS_CURVE` and `..._CURVE2` (mA, signed; `charger ibat export` prints them): points used where nothing is stored for their bucket
- `charger reg 0xNN [value]` (read or write one BQ25798 register, 0x00..0x48. Direct: the bits the firmware manages come back within 10 s. MSPM0 boards: the read is the board's copy (1 s old); a write becomes an expert setting, only 0x03..0x18 without 0x0A and 0x11, at most 8; `charger reg 0xNN auto` removes it)
- MSPM0 boards: `chem liion|lifepo4|lto|auto` (auto = by the jumper), `ichg` 50..3000, `ntc on|off|auto`, `cutoff <mV>` = the discharge FET off level (no `off`), no `shipfet`.

**Example reply:** (with a share other than 81 the reply says `mppt on 75%`) `sun 17.95V 450mA, batt 3.952V +1050mA fast, mppt on, die 41C, liion 4.20V 1000mA, ntc off, shipfet on, cut 3300mV`

**Notes:**
- `batt` current: `+` charges the battery, `-` the battery feeds the node. States: `idle trickle pre fast taper topoff done`; `CE-off` while the firmware still holds charging off (VREG not confirmed yet); `HELD: JP2 lifepo4` when JP2 is at 2-3 (read on D0 at the first start) but the chemistry is still Li-ion: nothing charges until `charger chem lifepo4`. `JP2 1-2!`: chemistry LiFePO4 but JP2 at 1-2, so the charger aims at 4.2 V until the XIAO has started. `FAULT xx/yy`: REG20/REG21. `reset xN`: the charger lost its setup N times (a power-on reset) and got it back.
- Why there is no charging with the panel there (in the reply after `mppt off`, only while the panel voltage is present): `vin 3.6V` = the input voltage limit the chip holds (REG05) while MPPT is off; `poor src x3 2m` = the chip found a poor source 3 times (REG22 POORSRC_FLAG, counted since boot) and the last one was 2 min ago (shown for 30 min); `hiz` = EN_HIZ was set by the chip at the last poll (the firmware clears it); `no PG` = power good is 0. When the reply would not fit the 154 characters of the CLI reply, `ntc/shipfet/cut`, then `die`, then `cell` are left out.
- Small panels (test build, as a BQ25606 works): the VINDPM set from Voc is never under 4.3 V; while a poor source keeps the chip in HIZ the firmware polls (and clears EN_HIZ) every 2 s instead of 10 s; the chip measures Voc every 10 min (VOC_RATE), not every 2 min. `charger hybrid [on|off]` (RAM only; on by default in `Xiao_nrf52_solar_lite_repeater`, only with `charger vin mppt`): each sun session starts weak = fixed VINDPM 4.4 V with MPPT off (no Voc stops); MPPT once IBUS >= 150 mA with PG for 1 min; back to weak at once after a poor source, or after 5 min under 100 mA / MPPT not running, and then MPPT is not tried for 10 min. `charger` shows `, weak 4.4V`; `charger hybrid` shows the mode and how many times it fell back (`falls`).
- Auto VINDPM (MPPT mode, `charger vin mppt`): at dawn the chip sets VINDPM = VBUS0 - 0.7 V (3.6 V at its lower clamp), which pulls a weak panel (5 V / 5 W) under VPOORSRC: poor source, EN_HIZ = 1, PG = 0 and, since MPPT is switched on only with PG, MPPT never starts (`poor src`, `hiz`, `no PG`, `vin 3.6V` over and over). While MPPT is not running and the converter does not load the panel (EN_HIZ, no PG or poor source) the VBUS ADC reads the panel's open-circuit voltage; the firmware then writes VINDPM = the selected VOC_PCT share of it (81.25 % by default, see `charger vin mppt <pct>`) (rounded down to 100 mV, 3.6..22 V) before it clears EN_HIZ, at every drop-out, until PG = 1 and the chip's MPPT takes over. EN_HIZ is kept for one poll (10 s) to get that reading. `charger vin <mV>` (fixed) is not changed by this.
- The firmware turns the charger's I2C watchdog off, so the setup stays when the XIAO hangs or restarts, reads it back every 10 s and writes again what is back at its reset value. MPPT is switched on again each morning (the chip clears it when the panel voltage goes).
- `cutoff`: with no sun and the battery under it for 5 min the charger goes into shutdown mode: the ship FET cuts the battery off and only panel voltage brings it back (needs the ship FET). An ADC that stops (it does under 2.9 V on battery alone) counts as under the cut-off.
- `ship`: refused while the panel gives voltage. Wakes with sun, or TP2 (QON) to GND for 1 s.
- `chem lifepo4`: put JP2 at 2-3 first, so the charger stays off until the firmware has set 3.6 V (with JP2 at 2-3 the firmware also keeps charging off while the chemistry is still `liion`, so a LiFePO4 cell can go in before this command). LiFePO4 also sets VSYSMIN to 3.0 V (the chip runs no MPPT while the battery is under VSYSMIN, 3.5 V at power-on). The LoRa OTA install waits on battery under 3.25 V instead of 3.7 V. The cut-off and, when they are still at the other cell's defaults, the `battsave` steps (Li-ion 3600/3450, LiFePO4 3200/3100) follow. Kept in `/charger`.
- The battery for status, telemetry, `battery`, `battsave` and the OTA check comes from the charger's ADC (the XIAO's own battery pad is not connected on this board). External power = the charger sees the panel (also in the 'off' step of `battsave`, which keeps reading the charger and restarts the node when the sun is back). Telemetry: one channel for the battery (V, A, signed A, %), one for the panel (V, A, W).

---

### Solar board - solar (Repeater, Xiao_nrf52_solar_repeater)

`Xiao_nrf52_solar_repeater` (and the same build as `Xiao_nrf52_solar_lite_repeater`) runs on every XIAO solar board and finds it at boot (`-D SOLAR_BOARD_AUTO=1`): a BQ25798 on 0x6B = xiao-solar-lite v0.5 (D0 = the charger's ~CE, `charger`); else INA226 on both 0x44 and 0x45 = xiao-solar-lite v0.6.4 (CN3791, D0 = MPPT PWM, `mppt`, the 0x44 INA226 is the battery); else the MSPM0 ID on 0x42 = xiao-solar / solar-smart-mppt (`smppt`, `charger`). D0 stays an input (hi-Z) until the board is known; on the CN3791 board it is then driven (PWM, or low). The first board found is kept in `/board`; at a later boot a different find is reported, and the PWM on D0 runs only when the kept board is the CN3791 one (a BQ25798 board whose charger did not answer must never get PWM on its ~CE). The chips found always run. An INA219 or extra sensors work as before on any of them. On these boards the XIAO's battery pad is not connected: with a BQ25798 or the battery INA226 the board's own ADC is never used for the battery.
- `solar`: `solar cn3791 (mppt on)`, `solar bq25798`, `solar mspm0`, `solar none`; with a mismatch `solar bq25798, kept cn3791: check, then `solar auto``.
- `solar auto`: keep what was found at this boot (none: forget the kept board); the PWM follows at once.
- `charger` on the CN3791 board (xiao-solar-lite v0.6): the same words as on a BQ25798, done with the panel set-point (PWM on D0) and `battsave`; 4.20 V and the most current (600 mA: 120 mV / 2 x 100 mOhm, `-D SOLAR_MPPT_ICHG_HW_MA`) are set by the parts.
  - `charger`: `sun 5.62V 210mA, batt 3.950V +180mA charging, vin mppt 5.40V tracking, ichg 400/600mA limiting, 4.20V liion, cutoff 3000mV`
  - `charger vin mppt|off|<mV>`: automatic scans + P&O on the panel power (default) / D0 low (4.82 V) / a fixed set-point 4850..6600. `mppt` is the short form (`mppt auto`, `mppt off`, `mppt 5500` or `mppt 5.5`).
  - `charger ichg <mA>`: 100..600 (600 = no limit, the default). Under 600, while the battery INA226 (0x44) reads more than the limit the set-point goes up (off the power peak: less power, less current), 0.10 V a step when more than 50 mA over, else 0.05 V, every 10 s; P&O again once the current is 30 mA under the limit (accuracy about +-20 mA). Only with `vin mppt`; at 6.60 V and still over: `stuck`. Kept in `/mppt` (5 bytes now; the old 3-byte file reads as no limit).
  - `charger scan [last]`: a scan now (it also runs by itself, see `mppt`): 6.6 V down to 4.85 V in 0.2 V steps, 2 s each, then the start again (~22 s), then P&O from the best point. Needs `vin mppt` and sun (tracking). `charger ichg` does not act during a scan (the curve could not be measured otherwise): the battery current may reach the CN3791's own 600 mA for a few seconds, then the limit works again; an automatic scan does not start while the limit is acting. `charger scan last`: `scan 12m ago: best 5.60V 1.23W; 6.6:0.00 6.4:0.41 ... 4.85:1.02` (V:W), `scan failed: clouds 3m ago` or `scan failed: too dark 3m ago` (after a good one the table stays, `; then failed: clouds` at the end), `scan: none yet`; while running `scan 5/11, ~14s left ...`.
  - `charger chem liion` (the only one; `lifepo4`/`lto`: `Err - CN3791 charges to 4.20V: Li-ion/LiPo only`).
  - `charger cutoff <mV>|off`: the `battsave` off step (System OFF; 3000..4500, under the crit step, or low when crit is 0); there is no ship FET.
  - `hybrid`, `ntc`, `shipfet`, `ship`, `ibat`, `ibus`, `ina`, `reg`: `Err - charger <x>: n/a on CN3791`.
- `mppt <x>` on the BQ25798 / MSPM0 boards: the same as `charger vin <x>` (`mppt auto` = `charger vin mppt`; volts are taken as `5.5`); bare `mppt` = `charger`.

### Solar panel set-point - mppt (Repeater, xiao-solar-lite v0.6)

For the xiao-solar-lite **v0.6.4** (CN3791) board in `Xiao_nrf52_solar_repeater` (`-D SOLAR_MPPT_PWM_PIN=D0`, only when `solar` says cn3791; the never-built earlier v0.6 boards are not supported). The charger is a CN3791 buck MPPT. Its set-point, the voltage at the charger input (VIN, what the panel INA226 reads; the panel itself sits 0.05..0.2 V higher), comes from a 300k/100k divider on its MPPT pin; D0 drives a MOSFET which shifts it through 100k + 1 uF + 100k: `Vset = 4.82 + 3.615 * D / (1 + D)`, D = share of time D0 is high. D0 low is 4.82 V, **a higher duty is a higher set-point**, 100 % is 6.63 V. The PWM is 1 kHz with 1000 steps (a HwPWM module of its own, stopped when not used). The set-point is kept between 4.85 and 6.60 V (`-D SOLAR_MPPT_V_MIN / SOLAR_MPPT_V_MAX`; resistors: `SOLAR_MPPT_R_TOP / R_BOT / R_SER / R_SW`). "Released" means D0 driven low (4.82 V), never a floating pin: some Wio boards pull D0 up.

**Usage:**
- `mppt` (mode, duty, computed set-point, last panel voltage / current / power, the `ichg` limit when set)
- `mppt auto` (the default: automatic scans and perturb & observe on the panel power) = `charger vin mppt`
- `mppt off` (D0 low: the lowest point, 4.82 V) = `charger vin off`
- `mppt <mV>|<volts>` (a fixed set-point 4.85..6.60 V, out of range is refused) = `charger vin <mV>`

**Example reply:** `tracking, duty 23%, set 5.50V, panel 5.50V 214mA 1.17W, ichg 400 (limiting)`; released: `released (no sun), pin low, set 4.82V, ...`

**Notes:**
- Auto measures the panel (the INA226 on 0x45: bus voltage x current) every 10 s and moves the set-point by 0.10 V in the direction that gave more power. A change under 0.5 % (or 3 mW) counts as none and turns it round, so on a flat curve the point rocks in place. While VIN is more than 0.4 V over the set-point the charger takes less than the panel gives (constant voltage, full, its current limit): the point is held.
- **Automatic scan** (5 V or 6 V panel, found by itself): at the first real sun (0.2 W or more) after a boot, after `vin mppt`, or after 30 min without sun; then about once an hour; and once more when the power has grown to 4 x the best of the last scan. 6.6 V down to 4.85 V in 0.2 V steps, 2 s each, then the starting point again (~22 s). More than 20 % difference there (clouds) or less than 50 mW everywhere throws the scan away: tried again after 10 min, at most 3 times, then hourly. P&O goes on from the best point; among points within 3 % of the best, when they spread over more than 1 V or VIN was not on the set-point (the charger limits), the lowest. No automatic scan while `ichg` is limiting or the charger takes less than there is.
- No sun (panel power under 0.05 W, or the panel voltage under the battery plus 0.1 V) or the charge is done (panel current under 10 mA): D0 goes low and the panel is looked at again every 60 s; tracking starts again at 0.10 W and 20 mA. The same when the panel INA226 cannot be read or is turned off.
- The mode and the `charger ichg` limit are kept in `/mppt` (default auto, no limit). `off` does not look at the sun. A fixed set-point releases D0 (low) without sun, with the same limits and hysteresis as `auto`, and drives the fixed value again when the sun is back (checked every minute); without a panel reading (no INA226 on 0x45) it keeps driving it. A fixed value saved outside 4.85..6.60 V is loaded as the nearest end. For the limit and the scan see `charger` on the CN3791 board.
- D0 during a reset, in the bootloader and before the board is known is an input. With a 10k pull-up on the Wio's D0 the set-point is then 6.63 V for those seconds. With such a pull-up, holding D0 low (also after `poweroff`) takes about 330 uA.
- Only the solar repeater firmware drives D0 for this board.

---

### Self test
**Usage:** `selftest`

**Example reply:** `ok radio=ok rx=120 tx=40 nf=-112 i2c=ok qspi=ok fs=16K ota=on ps=normal up=3d04h batt=3987mV/72% left=41h day=+420/-310 mail=3`

**Notes:**
- `ok`, or `WARN` with what is wrong first (`radio`, `busy`, `i2c`, `qspi`, `fs`, `batt`).
- `fs=16K`: free KB in the internal flash. `fs=bad`: its file system is damaged (littlefs cannot walk it, every save fails): `fs repair`, or a restart (the start repairs it, see `fs`). `fs=ram`: the internal flash can be neither mounted nor formatted; the repeater runs on a file system in RAM filled from the safe copy (changes reach the safe copy, nothing else survives a restart). `,fixed`: it was damaged and the start repaired it. `,err`: a flash page write failed since the start. `WARN fs` also under 3 KB free.
- `radio=bad`: the noise floor is not between -140 and -60 dBm. `busy=bad` (only shown then): the BUSY line between an SX126x radio and the processor does not work, usually a bad solder joint; the firmware waits by the clock instead and keeps `radio.rxps` off. Checked at the start and at each AGC reset. `i2c=off:N` / `i2c=stuck`. `qspi` only on boards with QSPI storage. `left=chg`: charging. `ota=on,new`: new firmware not confirmed yet; `ota=on,fresh`: it was confirmed in the last hour (a login or a console command does it, so a self test over the air shows `fresh`). `ps`: the power step.
- The LoRa OTA app reads it for its Health page and keeps every result on the phone.
- The app also reads `battsave` and, when `day=` shows an INA219, `battery capacity` for its battery card.
- `qspi=bad` adds `qe=` with where the boot probe failed: `init:N` (nrfx error of the init, 5 = timeout), `xfer:N` (the ID read failed), `id:XXXXXX` (wrong or no JEDEC ID), `qe:XXXXXX` (the chip answered with this ID but its Quad Enable bit could not be set; Puya, Zetta and Macronix get QE set once at boot so WP#/HOLD# cannot put the flash on hold).

---

### File system (repeater)
**Usage:** `fs`, `fs clean`, `fs repair`, `fs repair confirm`

**Example reply:** `fs 16.8/28.0 KB free, safe 1432 B; prefs.json 634, prefs/ 572, s_contacts 136, _main.id 96, charger 38, ..`

**Notes:**
- `fs`: free space and the files (biggest first). `free ?`: the file system is damaged. Then, if any: `fixed at start (N from safe)`, `damaged (low batt: fs repair)`, `N put back from safe`, the size of the safe copy (`safe none`: none yet), and page writes that failed or were retried since the start.
- `fs clean`: removes left over `.tmp` copies, the packet log and the last diagnose result.
- `fs repair [confirm]` (nRF52): every file that still reads goes to RAM, the flash is formatted, the identity and the settings are written from RAM, then the files; a file that did not read comes from the safe copy. Refused during an OTA and under 3500 mV without sun.
- **Safe copy** (boards with QSPI storage, e.g. Xiao nRF52840): the identity and every small settings file (not the history, the mailbox, logs) in the external flash, 2 slots of 8 KB. Written ~20 s after a setting is saved and checked every 10 min (only when it changed, and never from a damaged file system).
- **At the start** (nRF52): a damaged file system is repaired on its own (what reads + the safe copy for the rest); with no safe copy only at 3300 mV or more. A whole one without `/_main.id` or `/prefs.json` (formatted after a failed mount) gets the safe copy's missing files back. `erase` (serial) also clears the safe copy.
- On QSPI boards the telemetry history is kept in the external flash (6 slots of 8 KB), not in `/tele_hist`.
- The internal flash is written by our copy of the framework's InternalFS (`arch/nrf52/libs/nrf52_internalfs`): each 4 KB page write is read back and tried up to 3 times, and a page that still does not write is an error for the file system instead of a silent loss. This is in every nRF52 firmware (repeater, room server, companion).

---

### Diagnose (repeater, room server, companion)
**Usage:**
- `diagnose start quick|full|trace`; `full` needs `diagnose start full confirm`
- `diagnose` (progress or last result)
- `diagnose result [page]`
- `diagnose stop`

A measuring run that tells why a node hears or reaches badly. It never blocks the radio, keeps everything in RAM until the end and then saves the result in `/diag_last` (a power cut leaves the old result or none). The same engine runs on repeaters, room servers and companions (Faketec UI: Settings > Input > Hardware > Diagnose; `Full` there asks "Full run?" first).

- `quick` (about 80 s): reset reason, clock, free flash; battery before and during one zero-hop advert (the sag); chip state (`de`, `txr`, tx power, rxgain, agc, int.thresh); 60 s of idle RSSI once a second with the receive, CRC-error and duplicate counts of that minute; the repeaters heard directly in the last hour; the repeater's self test pieces.
- `trace` (about 2 min) is `quick` plus only the trace step below (no A/B tests, nothing is changed): the way to check a weak median SNR, which `quick` alone cannot tell from neighbours that are just far away.
- `full` (about 15 min) is `quick` plus a zero-hop trace to up to 3 of the best neighbours (10 s each, skipped when the duty-cycle budget is nearly used up) and two A/B tests of 3 min per arm: `agc.reset.interval` (arm A = the current value, arm B = 8 s if it is 0, else 0) and `radio.rxgain` (only on SX126x radios: arm B = the other value). The test value is only in RAM (never saved) and is put back when the test ends, on `diagnose stop`, on any abort and by a restart.
- While a run is under way **any `set ...` command, `tempradio`, an OTA that starts, a power step that switches the radio off and a save of the settings by anything else first stops the run** and puts the settings back, so a test value can never be written by another command.

**Replies:**
- `diagnose start quick` / `full confirm` / `trace`: `OK - quick ~80 s`, `OK - full ~15 min`, `OK - trace ~2 min`, `Err - usage: diagnose start quick|full|trace`, `Err - running (progress 42%)`, `Err - not now` (an OTA or a temporary radio setting is active). Plain `diagnose start full` starts nothing and answers `Warn - full run degrades receive for ~6 min (A/B arms); send `diagnose start full confirm``; only the `confirm` form starts it (the Android app sends that)
- `diagnose`: `run quick 4/6 noise 25s 42%` (step number / steps, step name, seconds left in it, how far the whole run is: 0-99% while running; the steps are snap, power, chip, noise, nbr, extra, and for `trace` also trace as step 7 of 7, for `full` trace and agcA, agcB, gainA, gainB as step 8), `done quick 2w 1h` (`done trace ...` after a trace run) (2 warnings, run started 1 h ago; no age without a valid clock), `idle` (nothing stored), `stopped`
- `diagnose result [page]`: `d<page>/<pages>|k=v k=v ...`, every reply at most 150 characters, whole `k=v` words only; page 1 by default. `Err - no result`, `Err - running (progress 42%)` (a run is under way; the percent is how far it is), `Err - bad page`
- `diagnose stop`: `OK - stopped`

**Example:** `diagnose result` gives `d1/3|v=1 m=f t=1799990000 up=86400 rr=power-on_reset clk=1 fs=84 bm=4012 btx=3880 sag=132 de=0 txr=0 txp=22 busy=1 rxg=1 agc=0 it=0 nfn=-117 nfa=-113 nfx=-99`, then pages 2 and 3.

**Result keys** (`v=1`, a key that is unknown or not available on the device is left out):

| Key | Meaning |
|---|---|
| `m` `t` `up` | `q`/`f`/`t`; start of the run (unix, 0 = no clock); uptime in s |
| `rr` `clk` `fs` | reset reason (short); clock valid; free flash in KB |
| `bm` `btx` `sag` | battery idle, lowest during the advert, difference (mV) |
| `de` `txr` `txp` | radio device errors (hex), TX repairs, tx power (dBm) |
| `busy` | the radio's BUSY line: 1 works, 0 does not (SX126x radios only) |
| `rxg` `agc` `it` | rxgain (0/1, only where the radio has it), agc interval (s), int.thresh |
| `nfn` `nfa` `nfx` | idle RSSI of the minute: lowest, average, highest (dBm) |
| `rx` `ce` `dup` `win` | received, CRC errors, duplicates in the window; window (s) |
| `rxT` `ceT` | totals since start |
| `nb` `sb` `sm` | repeaters heard directly in the last hour; best and median SNR (x 4) |
| `tr` | `hh:there:back,...` SNR x 4 (there = how the neighbour heard us, back = how we heard it, `-:-` = no answer), `skip`, `none` |
| `abA` `abB` | agc test: `agc:rx:ce:nfa` of arm A and B |
| `gA` `gB` | rxgain test: `0/1:rx:ce:nfa` |
| `x` | the self test pieces without spaces: `i2c:ok,qspi:ok,mail:3,ota:on,ps:normal` (repeater only) |
| `w` | the firmware's own short flags, or `-` |

**Flags in `w`:** `noise` (nfa above -95 dBm), `power` (sag over 300 mV, or a brownout reset), `tx` (txr over 0 or de not 0), `txlink` (on most traces we are heard 10 dB or more worse there than we hear back), `antenna` (1 neighbour or none, or a median SNR under -5 dB with both directions of most traces under -5 dB), `agc` / `rxgain` (the arm with the feature on got 20 % and at least 10 packets more than the arm with it off), `clock` (no valid clock), `i2c`, `qspi`, `batt` (from `x`), `busy` (the BUSY line between the radio and the processor does not work, usually a bad solder joint: the firmware then waits by the clock and keeps `radio.rxps` off). The app has its own thresholds and texts.

**Notes:**
- Needs `neighbors` data: a repeater or room server hears neighbours from their zero-hop adverts; a companion from adverts and flood traffic. Without a battery reading (`bm` missing) no advert is sent for the sag.
- Radio counters, noise samples and the A/B tests only see what the radio hears while the test runs; a quiet band gives few packets per arm. Under 10 packets per arm do not draw a conclusion.
- The remote reply has to fit one packet: use `diagnose result 2`, `3`... for the rest.
- Build flag `NO_DIAGNOSE` compiles `diagnose` out completely (engine, CLI command, host code, the Faketec menu row, the room server's neighbour table); the command is then unknown, as before. The lite builds of repeaters and room servers (`tools/lite-flags.sh`) use it.

---

### QSPI flash diagnostics (nRF52 repeaters with QSPI storage)
**Usage:** `qspi`

Probes the external flash again: first by hand on the pins (IO1 with pull up/down, 0xAB, 0xFF 0xFF, reset 0x66 0x99, then 0xAB, 0x9F and 0x90 IDs), then with the QSPI peripheral. Diagnostics only: the mailbox and LoRa OTA keep what was found at boot (a flash found now is used after a restart). Refused during an OTA; a flash in use is not touched.

**Example reply:** `qspi id:000000 | pu=1 pd=0 ab=00 9f=000000 90=0000`

---

### Radio Stats - Noise floor, Last RSSI/SNR, Airtime, Receive errors
**Usage:** `stats-radio`

**Serial Only:** Yes

---

### Packet stats - Packet counters: Received, Sent
**Usage:** `stats-packets`

**Serial Only:** Yes

---

## Logging

### Begin capture of rx log to node storage
**Usage:** `log start`

---

### End capture of rx log to node storage
**Usage:** `log stop`

---

### Erase captured log
**Usage:** `log erase`

---

### Print the captured log to the serial terminal
**Usage:** `log`

**Serial Only:** Yes

---

## Info

### Get the Version
**Usage:** `ver`

---

### Show the hardware name
**Usage:** `board`

---

### Show the I2C devices and the ones turned off
**Usage:** `i2c`

**Example reply:** `40 INA219 ok; 76 BMP280 off: 3 errors at 125m`

**Notes:**
- Lists the RTC and the sensors found at boot, with `ok` or why each was turned off: `timeout at boot` (its probe or start hung the bus), `init failed` (it answered, its driver did not start) or `3 errors at <uptime>m` (3 reads in a row failed).
- A device turned off for read errors is tried again after 10 minutes, 1 hour, then every 6 hours (`off: 3 errors at 125m, retrying`); one that came back shows how often it dropped out (`ok (off 2x)`). One that hung at boot stays off until a reboot. A device keeps its telemetry channel while off. When an INA219 used for the battery is turned off, the board's own battery reading is used; when the battery INA226 (`-D INA226_BATTERY=1`) is turned off or a read fails, its last good value stays (see below).
- `bus STUCK` in front: a line stayed low after the bus was freed, so no device can be reached. The bus is freed again every 10 s while it is used; `bus was stuck` once it came back (the devices turned off meanwhile stay off until a reboot).
- `?` for the name: none of the drivers for that address started (several share 0x76/0x77 and 0x44).
- On nRF52, every I2C wait has a 50 ms timeout, so a bad module cannot hang the node. On other platforms the devices are only listed.
- `N probe timeouts at boot (first XX)` in front: probes that timed out where nothing is known, often a flaky bus.

**INA226 (0x44 and 0x45):**
- The INA226 at 0x44 is a telemetry channel (voltage, current, power, signed current) on every board. It is the battery (voltage for status, telemetry, `power`, `battsave` and the OTA check, and the charge gauge for the % / time left / mAh) only in a build with `-D INA226_BATTERY=1` (battery on Vin+, load and charger on Vin-, 100 mOhm shunt). The battery percentage (`addPercentage` in telemetry) is carried only by the sensor that feeds the gauge. With an INA219 in the battery line as well, the INA219 is the battery and the INA226 stays telemetry; the voltage always comes from the same sensor as the gauge.
- With `INA226_BATTERY` the board's own ADC is never used (on the xiao-solar-lite v0.6 the XIAO BAT pad is not connected): if the battery INA226 cannot be read or is turned off, the last good reading is used; before the first good one the battery is unknown (0 mV): `battsave`, the OTA battery check and the status take that as "no reading" (no power step, no refusal).
- A second INA226 at 0x45 (found by its manufacturer ID) is another telemetry channel: the solar input of the xiao-solar-lite v0.6 (panel on Vin+, charger on Vin-). It is also what `mppt` measures.
- `-D INA226_LOW_POWER=1`: both are read in triggered mode with 16 averages (about 35 ms a reading, the chip rests at ~2 uA in between instead of ~330 uA). A reading that does not finish within 80 ms counts as a failed read, like an I2C error (3 in a row turn the sensor off).

---

## Packet filter (`filter`)

Optional traffic filter and public-key block list (repeater, room server; the companion has a subset).
Everything is off by default. Full description, limits and what is not possible:
[packet_filter.md](packet_filter.md).

### Show state, switch, reset
**Usage:**
- `filter`
- `filter on` / `filter off`
- `filter reset`
- `filter dryrun [on|off]`

`dryrun` counts what the filter would do and lets everything through.

**Serial Only:** No

---

### Path hash size, advert window
**Usage:**
- `filter hash <1-3>`: drop flood packets whose path hash is smaller than this (1 = off)
- `filter advert <hours>`: one flood advert per origin and window, 0-720 (0 = off); held for the window plus at most window/7 (full 32-byte key, about 2048 nodes per window in 4 KB)
- `filter advert clear`
- `filter snr <dB>|off`: do not relay floods heard below this SNR (-30..20, quarter-dB steps); `filter stats snr`

---

### Blocked paths and channels
**Usage:**
- `filter path [list|add|remove] <hex prefix, 2-8 digits>`: drop flood packets that went through this repeater
- `filter channel [list|add|remove] <#name>`: drop group texts of this channel
- `filter watch [list|add|remove] <#name>`: decrypt this channel (besides Public) for the content checks

---

### Content checks
**Usage:**
- `filter malformed [on|off]`
- `filter age <minutes|off>`: 1-10080
- `filter sender [list|add|remove] <name> [secs] [prob]`
- `filter text [list|add|remove] <text> [secs] [prob]`

`secs` 0 = block, otherwise one message per `secs`; `prob` 1-100 is the share of matches the rule decides.
A sender ending in `*` is a prefix; a text starting with `^` must start the message.

---

### Block list
**Usage:** `filter block [list [page] [full]|add|remove|clear] <hex key>`

- `hex key`: 8-64 hex digits (a public key prefix, 4-32 bytes), 32 entries. Short entries block a family of keys.
- `list` shows 6 entries a page, 8 bytes each (`+` = the entry is longer), ending in ` [6/10 p0]`; `list <page> full` shows whole keys, 2 a page. `remove` also takes the printed 8-byte prefix when only one entry starts with it.
- A blocked key gets no forwarding of its ADVERT / ANON_REQ, no login, no neighbour or ACL entry, no posts (room server) and no mailbox store or delivery.

---

### Ingress limit, new-key quota
**Usage:**
- `filter ingress <n> [secs] [soft]` / `filter ingress off`: flood packets per entry repeater (key = first path entry, or "direct")
- `filter newkey <hours> [mins]` / `filter newkey off` / `filter newkey clear`: a key first seen less than `hours` ago gets one flood advert per `mins` (default 60) and one anonymous request a minute

---

### Statistics
**Usage:** `filter stats <hash|path|advert|channel|malformed|age|sender|text|block|ingress|newkey|snr|air|top|reset>`

The companion has `malformed`, `age`, `path`, `sender`, `text` and `block`.

---

## Configuration

### Radio

#### View or change this node's radio parameters
**Usage:**
- `get radio`
- `set radio <freq>,<bw>,<sf>,<cr>`

**Parameters:**
- `freq`: Frequency in MHz
- `bw`: Bandwidth in kHz
- `sf`: Spreading factor (5-12)
- `cr`: Coding rate (5-8)

**Set by build flag:** `LORA_FREQ`, `LORA_BW`, `LORA_SF`, `LORA_CR`

**Default:** `869.618,62.5,8,5`

**Note:** Requires reboot to apply

**Notes:** These settings control the setup of the radio parameters.
Refer to the node's manual for the correct settings to use.
**Setting a value too high or too low may violate the laws in your country.**

---

#### View or change this node's transmit power
**Usage:**
- `get tx`
- `set tx <dbm>`

**Parameters:**
- `dbm`: Power level in dBm (1-22)

**Set by build flag:** `LORA_TX_POWER`

**Default:** Varies by board

**Notes:** This setting only controls the power level of the LoRa chip. Some nodes have an additional power amplifier stage which increases the total output.
Refer to the node's manual for the correct setting to use.
**Setting a value too high may violate the laws in your country.**

---

#### Turn transmit on or off (our companion, from the app only)
**Usage:**
- `tx`
- `tx on`
- `tx off`

**Notes:** A companion with our screen UI starts receive-only after a battery is put in, until "Antenna fitted?" is answered Yes on its screen; every send from the app gets error 4 (BAD_STATE) meanwhile. `tx` shows the state, `tx on` / `tx off` set it as that answer would (the screen's question goes away). Only over Bluetooth/USB from the app, never over the mesh. **Transmitting without an antenna can damage the radio.**

---

#### Change the radio parameters for a set duration
**Usage:** 
- `tempradio <freq>,<bw>,<sf>,<cr>,<timeout_mins>`

**Parameters:**
- `freq`: Frequency in MHz (300-2500)
- `bw`: Bandwidth in kHz (7.8-500)
- `sf`: Spreading factor (5-12)
- `cr`: Coding rate (5-8)
- `timeout_mins`: Duration in minutes (must be > 0)

**Notes:** These settings control the setup of the radio parameters.
Refer to the node's manual for the correct settings to use.
**Setting a value too high or too low may violate the laws in your country.**

**Note:** This is not saved to preferences and will clear on reboot

**GFSK (our fork, LoRa OTA side channel):** `sf` 0 switches the radio to GFSK, with `bw` the bit rate in kbps (4.8-250) and `cr` unused, e.g. `tempradio 869.525,100,0,0,10`. Only SX126x-family radios (SX1262, SX1268, LLCC68, STM32WL) on nRF52 and ESP32 builds (where LoRa OTA runs); others answer `Error, invalid params`. Build flag `-D SIDE_FSK=0` leaves it out (for a board with full flash). Both ends must use the same settings (BT 0.5, deviation 0.35 x bit rate, 64-bit preamble, 32-bit sync word `MCOT`, CRC-16). GFSK 100 kbps is ~10x faster than LoRa SF7/125 but needs ~20 dB more signal: for a repeater in sight, not across the valley. In 869.40-869.65 MHz use 869.525 and at most 100 kbps (it takes ~170 kHz of the 250). On a companion, `tempradio caps` answers `OK lora fsk` when the radio can do it. The app picks the setting from the measured link (Firmware > Advanced > side channel).

`get gfsk` (repeater, companion) shows the last stay on GFSK, or the one going on: `> 50k 7s, tx 4/0, rx 12/1, pre 13, sync 12, rxfail 0, nf -110, rssi -84`, i.e. bit rate and time there, packets sent/failed, received/damaged, preambles and sync words heard, receives that did not start, noise floor and the last packet's level in dBm. `REFUSED` in front: the radio did not take the settings. A send that never ended adds the chip's mode, interrupt flags and errors (`m.. i.. e..`). `> not used since the start`: no GFSK yet. After a failed update the app writes both ends' lines in its log.

`gfsk test` (companion, only the Faketec v5 build; `-D SIDE_FSK_TEST=1`) sends four short packets on 869.525 MHz, at SF5 and GFSK 50, 10 and 100 kbps, needs no repeater, and answers how long the BUSY line stays high for a calibration (`busy 0us`: it does not work) and, per packet, the ms until the send started / ended.

---

#### View or change this node's frequency
**Usage:**
- `get freq`
- `set freq <frequency>`

**Parameters:**
- `frequency`: Frequency in MHz

**Default:** `869.618`

**Note:** Requires reboot to apply
**Serial Only:** `set freq <frequency>`

---

#### Receive power save: listen in short windows (repeater, room server and companion, SX1262/SX1268/LLCC68/LR2021, this fork)
**Usage:**
- `get radio.rxps`
- `set radio.rxps off|1|2|3`

**Example reply:** `> 2, listen 42.0% (rx 47 ms, sleep 66 ms)`

**Notes:** Off by default. The radio listens in windows timed so that a MeshCore preamble (32 symbols at SF5-8, 16 at SF9-12) is always caught; level 1 keeps the most margin. At SF9 and above there is hardly any room to sleep (`inactive`). Nodes older than v1.16 send a 16-symbol preamble at SF7/8 too and can be missed. The noise floor is then measured in a short burst every 60 s. Takes effect at once, kept in `/prefs.json` (`radio.rxps`). A companion takes it over its CLI (the app's console or USB); it listens all the time while on the LoRa OTA side channel (`tempradio`). Details: [rx_power_save.md](rx_power_save.md). Ported from Dutch-MeshCore.

---

#### View or change this node's rx boosted gain mode (SX12xx and LR1110, v1.14.1+)
**Usage:**
- `get radio.rxgain`
- `set radio.rxgain <state>`

**Parameters:**
  - `state`: `on`|`off`

**Default:** `on`

**Temporary Note:** If you upgraded from an older version to 1.14.1 without erasing flash, this setting is `off` because of [#2118](https://github.com/meshcore-dev/MeshCore/issues/2118)

---

#### View or change the LoRa FEM receive-path gain state on supported boards
**Usage:**
- `get radio.fem.rxgain`
- `set radio.fem.rxgain <state>`

**Parameters:**
- `state`: `on`|`off`

**Notes:**
- This controls the external LoRa FEM receive-path LNA where the board supports it.
- This is separate from `radio.rxgain`, which controls the radio chip receive gain mode.

---

#### View or change the LoRa FEM transmit-path gain state on supported boards
**Usage:**
- `get radio.fem.txgain`
- `set radio.fem.txgain <state>`

**Parameters:**
- `state`: `on`|`off`

**Notes:**
- This controls a software-selectable external LoRa FEM transmit gain where the board supports it.
- On Station G3, remove the PA PL1 jumper to allow software control. `on` selects PA PL1 high/short and `off` selects PA PL1 low/open. The PA PL2 hardware jumper determines whether this switches between power levels 1/3 or 2/4.
- Select an operating level and SX1262 transmit power that comply with local RF limits and the Station G3 power-supply requirements.
- The setting is saved immediately, but on Station G3 the level is applied to the hardware at the start of the next transmit, so that the PA supply rail is never re-targeted while the PA is being driven. `get` reports the configured state, which may lead the hardware until the node next transmits.

---

### System

#### View or change this node's name
**Usage:**
- `get name`
- `set name <name>`

**Parameters:**
- `name`: Node name

**Set by build flag:** `ADVERT_NAME`

**Default:** Varies by board

**Note:** Advertised names can use up to 23 bytes when location is included and 31 bytes otherwise. Emoji and Unicode characters may take more than one byte. Names that exceed the available advert space are truncated at a valid UTF-8 code point boundary.

---

#### View or change this node's latitude
**Usage:**
- `get lat`
- `set lat <degrees>`

**Set by build flag:** `ADVERT_LAT`

**Default:** `0`

**Parameters:**
- `degrees`: Latitude in degrees

---

#### View or change this node's longitude
**Usage:**
- `get lon`
- `set lon <degrees>`

**Set by build flag:** `ADVERT_LON`

**Default:** `0`

**Parameters:**
- `degrees`: Longitude in degrees

---

#### View or change this node's identity (Private Key)
**Usage:**
- `get prv.key`
- `set prv.key <private_key>`

**Parameters:**
- `private_key`: Private key in hex format (64 hex characters)

**Serial Only:**
- `get prv.key`: Yes
- `set prv.key`: No

**Note:** Requires reboot to take effect after setting

---

#### Change this node's admin password
**Usage:**
- `password <new_password>`

**Parameters:**
- `new_password`: New admin password

**Set by build flag:** `ADMIN_PASSWORD`

**Default:** `password`

**Note:** Command reply echoes the updated password for confirmation.

**Note:** Any node using this password will be added to the admin ACL list.

---

#### View or change this node's guest password
**Usage:**
- `get guest.password`
- `set guest.password <password>`

**Parameters:**
- `password`: Guest password

**Set by build flag:** `ROOM_PASSWORD` (Room Server only)

**Default:** `<blank>`

---

#### View or change this node's read-only password
**Usage:**
- `get ro.password`
- `set ro.password <password>`
- `set ro.password` (clears it)

**Parameters:**
- `password`: Read-only password, must differ from the admin and guest passwords

**Default:** `<blank>` (read-only logins disabled)

**Note:** Repeater and Sensor only. Logins with this password get the read-only role (full telemetry, subscriptions) but are not saved to the ACL, so changing it revokes access after the next reboot. On a sensor, location is withheld from these logins.

**Note:** On a sensor, a blank guest password disables guest logins.

---

#### View or change this node's owner info
**Usage:**
- `get owner.info`
- `set owner.info <text>`

**Parameters:**
- `text`: Owner information text

**Default:** `<blank>`

**Note:** `|` characters are translated to newlines

**Note:** Requires firmware 1.12+

---

#### Fine-tune the battery reading
**Usage:**
- `get adc.multiplier`
- `set adc.multiplier <value>`

**Parameters:**
- `value`: ADC multiplier (0.0-10.0)

**Default:** `0.0` (value defined by board)

**Note:** Returns "Error: unsupported by this board" if hardware doesn't support it

---

#### View this node's public key
**Usage:** `get public.key`

---

#### View this node's firmware version
**Usage:** `ver`

---

#### View this node's configured role
**Usage:** `get role`

---

#### View or change this node's power saving flag (Repeater Only)
**Usage:**
- `powersaving`
- `powersaving on`
- `powersaving off`

**Parameters:** 
- `on`: enable power saving
- `off`: disable power saving

**Default:** `off`

**Note:** When enabled, device enters sleep mode between radio transmissions

---

### Routing

#### View or change this node's repeat flag
**Usage:**
- `get repeat`
- `set repeat <state>`

**Parameters:**
  - `state`: `on`|`off`

**Default:** `on`

---

#### View or change this node's advert path hash size
**Usage:**
- `get path.hash.mode`
- `set path.hash.mode <value>`

**Parameters:**
- `value`: Path hash size (0-2)
  - `0`: 1 Byte hash size (256 unique ids)[64 max flood]
  - `1`: 2 Byte hash size (65,536 unique ids)[32 max flood]
  - `2`: 3 Byte hash size (16,777,216 unique ids)[21 max flood]
  - `3`: DO NOT USE (Reserved) 

**Default:** `0`

**Note:** the 'path.hash.mode' sets the low-level ID/hash encoding size used when the repeater adverts. This setting has no impact on what packet ID/hash size this repeater forwards, all sizes should be forwarded on firmware >= 1.14. This feature was added in firmware 1.14

**Temporary Note:** adverts with ID/hash sizes of 2 or 3 bytes may have limited flood propagation in your network while this feature is new as v1.13.0 firmware and older will drop packets with multibyte path ID/hashes as only 1-byte hashes are supported. Consider your install base of firmware >=1.14 has reached a criticality for effective network flooding before implementing higher ID/hash sizes. 

---

#### View or change this node's loop detection
**Usage:**
- `get loop.detect`
- `set loop.detect <state>`

**Parameters:**
- `state`: 
  - `off`: no loop detection is performed
  - `minimal`: packets are dropped if repeater's ID/hash appears 4 or more times (1-byte), 2 or more (2-byte), 1 or more (3-byte)
  - `moderate`: packets are dropped if repeater's ID/hash appears 2 or more times (1-byte), 1 or more (2-byte), 1 or more (3-byte)
  - `strict`: packets are dropped if repeater's ID/hash appears 1 or more times (1-byte), 1 or more (2-byte), 1 or more (3-byte)
  
**Default:** `off`

**Note:** When it is enabled, repeaters will now reject flood packets which look like they are in a loop. This has been happening recently in some meshes when there is just a single 'bad' repeater firmware out there (probably some forked or custom firmware). If the payload is messed with, then forwarded, the same packet ends up causing a packet storm, repeated up to the max 64 hops. This feature was added in firmware 1.14

**Example:** If preference is `loop.detect minimal`, and a 1-byte path size packet is received, the repeater will see if its own ID/hash is already in the path. If it's already encoded 4 times, it will reject the packet.  If the packet uses 2-byte path size, and repeater's own ID/hash is already encoded 2 times, it rejects. If the packet uses 3-byte path size, and the repeater's own ID/hash is already encoded 1 time, it rejects. 

---

#### View or change the retransmit delay factor for flood traffic
**Usage:**
- `get txdelay`
- `set txdelay <value>`

**Parameters:**
- `value`: Transmit delay factor (0-2)

**Default:** `0.5`

**Note:** When multiple nearby repeaters all hear the same flood packet, each waits a random amount of time before retransmitting to avoid simultaneous collisions. This factor scales the size of that random window. Higher values reduce collision risk at the cost of added latency. `0` disables the window entirely.

---

#### View or change the retransmit delay factor for direct traffic
**Usage:**
- `get direct.txdelay`
- `set direct.txdelay <value>`

**Parameters:**
- `value`: Direct transmit delay factor (0-2)

**Default:** `0.3` (Repeater) - `0.2` (Room Server, Sensor)

**Note:** Same collision-avoidance random window as `txdelay`, but applied to direct (non-flood, routed) traffic. The default is lower because direct packets are addressed to a specific next hop, so far fewer nodes compete to retransmit them.

---

#### [Experimental] View or change the processing delay for received traffic
**Usage:**
- `get rxdelay`
- `set rxdelay <value>`

**Parameters:**
- `value`: Receive delay base (0-20)

**Default:** `0.0`

**Note:** When enabled, repeaters that received a flood packet with a weak signal are held in a delay queue before processing, while those that received it with a strong signal process it immediately. This gives strong-signal paths forwarding priority. By the time weak-signal nodes process their copy, the packet may have already propagated and will be suppressed as a duplicate, reducing redundant retransmissions.

---

#### View or change the duty cycle limit
**Usage:**
- `get dutycycle`
- `set dutycycle <value>`

**Parameters:**
- `value`: Duty cycle percentage (1-100)

**Default:** `50%` (equivalent to airtime factor 1.0)

**Examples:**
- `set dutycycle 100` — no duty cycle limit
- `set dutycycle 50` — 50% duty cycle (default)
- `set dutycycle 10` — 10% duty cycle
- `set dutycycle 1` — 1% duty cycle (strictest EU requirement)

> **Note:** Added in firmware v1.15.0

**Notes:** Refer to the node's manual for the correct settings to use.
**Setting a value too high may violate the laws in your country.**

---

#### View or change the airtime factor (duty cycle limit)
> **Deprecated** as of firmware v1.15.0. Use [`get/set dutycycle`](#view-or-change-the-duty-cycle-limit) instead.

**Usage:**
- `get af`
- `set af <value>`

**Parameters:**
- `value`: Airtime factor (0-9). After each transmission, the repeater enforces a silent period of approximately the on-air transmission time multiplied by the value. This results in a long-term duty cycle of roughly 1 divided by (1 plus the value). For example:
  - `af = 1` → ~50% duty
  - `af = 2` → ~33% duty
  - `af = 3` → ~25% duty
  - `af = 9` → ~10% duty
  You are responsible for choosing a value that is appropriate for your jurisdiction and channel plan (for example EU 868 Mhz 10% duty cycle regulation).

**Default:** `1.0`

---

#### View or change the local interference threshold
**Usage:**
- `get int.thresh`
- `set int.thresh <value>`

**Parameters:**
- `value`: Interference threshold value

**Default:** `0.0`

---

#### Enable or disable hardware Channel Activity Detection (CAD)
**Usage:**
- `get cad`
- `set cad <on|off>`

**Description:** When enabled, the radio performs a hardware Channel Activity Detection scan before transmitting and defers if the channel is busy. Runs independently of `int.thresh` — either, both, or none may be active.

**Parameters:**
- `on|off`: Enable or disable hardware CAD

**Default:** `off`

---

#### View or change the AGC Reset Interval
**Usage:**
- `get agc.reset.interval`
- `set agc.reset.interval <value>`

**Parameters:**
- `value`: Interval in seconds, 0-1020, rounded down to a multiple of 4 (17 becomes 16). 0 to disable.

**Default:** `0.0`

---

#### Enable or disable Multi-Acks support
**Usage:**
- `get multi.acks`
- `set multi.acks <state>`

**Parameters:**
- `state`: `0` (disable) or `1` (enable)

**Default:** `0`

---

#### View or change the flood advert interval
**Usage:**
- `get flood.advert.interval`
- `set flood.advert.interval <hours>`

**Parameters:**
- `hours`: Interval in hours (3-168)

**Default:** `47` (Repeater, Room Server) - `0`, disabled (Sensor)

---

#### View or change the zero-hop advert interval
**Usage:**
- `get advert.interval`
- `set advert.interval <minutes>`

**Parameters:**
- `minutes`: Interval in minutes rounded down to the nearest multiple of 2 (61 becomes 60) (60-240)

**Default:** `2` on a factory-fresh node, then `0` (disabled) once configured.

**Note:** A new install ships with a 2 minute zero-hop advert interval. Saving
any setting resets an interval below the 60 minute minimum to `0`, on the
assumption that the node has now been deliberately configured. To keep zero-hop
adverts running, set an explicit value in the 60-240 range.

---

#### Limit the number of hops for a flood message
**Usage:**
- `get flood.max`
- `set flood.max <value>`

**Parameters:**
- `value`: Maximum flood hop count (0-64)

**Default:** `64`

---

#### Limit the number of hops for an unscoped flood message
**Usage:**
- `get flood.max.unscoped`
- `set flood.max.unscoped <value>`

**Parameters:**
- `value`: Maximum flood hop count (0-64) for a packet without a scope (no region set)

**Default:** `64` - (`0xFF` indicates it hasn't been set, will track flood.max until it is.)

**Note:** An alternative to `region denyf *`, setting `flood.max.unscoped` to a lower value such as `3` would allow for local unscoped messages to propagate, while preventing noisy neighbors from flooding a local region.

---

#### Limit the number of hops for an advert flood message
**Usage:**
- `get flood.max.advert`
- `set flood.max.advert <value>`

**Parameters:**
- `value`: Maximum flood hop count (0-64) for an advert packet

**Default:** `8`

---

### ACL

#### Add, update or remove permissions for a companion
**Usage:** 
- `setperm <pubkey> <permissions>`

**Parameters:**
- `pubkey`: Companion public key
- `permissions`: 
  - `0`: Guest
  - `1`: Read-only
  - `2`: Read-write
  - `3`: Admin

**Note:** Removes the entry when `permissions` is omitted

---

#### View the current ACL
**Usage:** 
- `get acl`

**Serial Only:** Yes

---

#### View or change this room server's 'read-only' flag
**Usage:**
- `get allow.read.only`
- `set allow.read.only <state>`

**Parameters:**
- `state`: `on` (enable) or `off` (disable)

**Default:** `off`

---

### Region Management (v1.10.+)

#### Bulk-load region lists
**Usage:** 
- `region load`
- `region load <name> [flood_flag]`

**Parameters:**
- `name`: A name of a region. `*` represents the wildcard region

**Note:** `flood_flag`: Optional `F` to allow flooding

**Note:** Indentation creates parent-child relationships (max 8 levels)

**Note:** `region load` with an empty name will not work remotely (it's interactive)

---

#### Save any changes to regions made since reboot
**Usage:** 
- `region save`

---

#### Allow a region
**Usage:** 
- `region allowf <name>`

**Parameters:** 
- `name`: Region name (or `*` for wildcard)

**Note:** Setting on wildcard `*` allows packets without region transport codes

---

#### Block a region
**Usage:** 
- `region denyf <name>`

**Parameters:** 
- `name`: Region name (or `*` for wildcard)

**Note:** Setting on wildcard `*` drops packets without region transport codes

---

#### Show information for a region
**Usage:** 
- `region get <name>`

**Parameters:**
- `name`: Region name (or `*` for wildcard)

---

#### View or change the home region for this node
**Usage:** 
- `region home`
- `region home <name>`

**Parameters:**
- `name`: Region name

---

#### View or change the default scope region for this node
**Usage:** 
- `region default`
- `region default {name|<null>}`

**Parameters:**
- `name`: Region name,  or <null> to reset/clear

---

#### Create a new region
**Usage:** 
- `region put <name> [parent_name]`

**Parameters:**
- `name`: Region name
- `parent_name`: Parent region name (optional, defaults to wildcard)

---

#### Define region hierarchy (single line)
**Usage:**
- `region def <token> [<token> ...]`

**Parameters (tokens):** Space-separated. A logical **cursor** starts at the wildcard `*`.

- **`name`** — Create `name` as a child of the current cursor (equivalent to `region put name` with the cursor as parent). Cursor moves to `name`.
- **`name|jump`** *(or `name,jump`)* — Create `name` as a child of the current cursor, then move the cursor to `jump` (must already exist on the node, or have been created earlier in this command). `jump` is **not** the parent of `name`; use this form to pop back up and start another branch.

**Behavior:** Each created region defaults to flood-allowed (same as `region put`). The reply is the resulting region tree (same format as bare `region`); review it before running `region save` to persist. On error, the reply is `Err - ...` and any regions placed before the failure remain on the node, just like a partial chain of `region put`.

**Existing regions:** `region def` does not clear the existing tree — if a name already exists, its parent is updated to the current cursor; otherwise a new region is created. To start from scratch, `region remove` the unwanted regions first.

**Limits:** Repeater serial accepts one line up to **160 characters**. For larger trees, split across multiple `region def` commands; the cursor resets to `*` between commands, so lead the next command with `child|ancestor` to reposition. Each token splits at most once on `|` — `region def a|b|c|d` is not a flat-list shorthand; see the flat-list example below.

**Example — linear chain** (each token becomes a child of the previous):
```
region def a b c d e
region save
```

**Example — branched tree** (equivalent to `region put a`, `region put b a`, `region put c b`, `region put d c`, `region put e b`, `region put f e`):
```
region def a b c d|b e f
region save
```

**Example — error and partial state:**
```
region def a b c|nope d
```
The reply is `Err - unknown jump: nope`. `a`, `b`, and `c` were placed before the failure; `d` was not. Run `region` to inspect, then re-run with a corrected jump or repair with `region remove` / `region put`.

**Example — flat list** (each region a child of `*`). Use `|*` after each token to pop the cursor back to the root before the next token:
```
region def a|* b|* c|* d|* e|* f
region save
```

---

#### Remove a region
**Usage:** 
- `region remove <name>`

**Parameters:**
- `name`: Region name

**Note:** Must remove all child regions before the region can be removed 

---

#### View all regions
**Usage:** 
- `region list <filter>`

**Serial Only:** Yes

**Parameters:**
- `filter`: `allowed`|`denied`

**Note:** Requires firmware 1.12+

---

#### Dump all defined regions and flood permissions
**Usage:** 
- `region`

**Serial Only:** For firmware older than 1.12.0

---

### Region Examples

**Example 1: Using F Flag with Named Public Region**
```
region load
#Europe F
<blank line to end region load>
region save
```

**Explanation:**
- Creates a region named `#Europe` with flooding enabled
- Packets from this region will be flooded to other nodes

---

**Example 2: Using Wildcard with F Flag**
```
region load 
* F
<blank line to end region load>
region save
```

**Explanation:**
- Creates a wildcard region `*` with flooding enabled
- Enables flooding for all regions automatically
- Applies only to packets without transport codes

---

**Example 3: Using Wildcard Without F Flag**
```
region load 
*
<blank line to end region load>
region save
```
**Explanation:**
- Creates a wildcard region `*` without flooding
- This region exists but doesn't affect packet distribution
- Used as a default/empty region

---

**Example 4: Nested Public Region with F Flag**
```
region load 
#Europe F
  #UK
    #London
    #Manchester
  #France
    #Paris
    #Lyon
<blank line to end region load>
region save
```

**Explanation:**
- Creates `#Europe` region with flooding enabled
- Adds nested child regions (`#UK`, `#France`)
- All nested regions inherit the flooding flag from parent

---

**Example 5: Wildcard with Nested Public Regions**
```
region load 
* F
  #NorthAmerica
    #USA
      #NewYork
      #California
    #Canada
      #Ontario
      #Quebec
<blank line to end region load>
region save
```

**Explanation:**
- Creates wildcard region `*` with flooding enabled
- Adds nested `#NorthAmerica` hierarchy
- Enables flooding for all child regions automatically
- Useful for global networks with specific regional rules

---
### GPS (When GPS support is compiled in)

#### View GPS state
**Usage:**
- `gps`

**Note:** Reports the requested state, receiver activity, last-fix status (last fix gives number of sats and how long ago was the fix), and mode. In periodic mode, `waiting` means the receiver is off between acquisitions; the last fix remains available. `off(hw)` means a hardware GPS switch is off.

---

#### Change GPS state
**Usage:**
- `gps <state>`

**Parameters:**
- `state`: `on`|`off`

**Default:** `off`

---

#### View or change the GPS acquisition period
**Usage:**
- `gps period`
- `gps period <value>`

**Parameters:**
- `value`: `0` for continuous tracking, or a period. The value can be postfixed with `s`, `m`, `h` or `d` to specify the unit (seconds by default).

**Note:** A periodic acquisition stops after receiving a valid fix, then resumes after the configured period. Without a fix it stops after 5 minutes (`GPS_PERIODIC_ACQUISITION_TIMEOUT_MS`), or, until the first fix since boot, after the first fix timeout (see `gps firstfix`).

---

#### View or change the first fix timeout
**Usage:**
- `gps firstfix`
- `gps firstfix <value>`

**Parameters:**
- `value`: `0` for no limit, or a duration up to `1d`. The value can be postfixed with `s`, `m`, `h` or `d` to specify the unit (seconds by default).

**Default:** `1h` (`GPS_FIRST_FIX_TIMEOUT_MS`)

**Note:** In periodic mode, limits an acquisition until the first valid fix since boot. A cold start can take much longer than the usual 5 minutes with a weak sky view; after the limit the GPS sleeps for the period and tries again. Saved with the other GPS settings.

---

#### View the last GPS fix
**Usage:**
- `gps fix`

**Output:**
- `> Fix (n sat): <lat>, <lon>`: the GPS currently has a fix.
- `> Last fix <age> ago (n sat)[, acq <time>]: <lat>, <lon>`: position of the last valid fix; `acq` is shown only while the receiver is running and shows how for how long the gps has been trying to get a fix.
- `> No fix[, acq <time>]`: no valid fix since the node started.

**Note:** Ages and durations are given in `s`, `m` or `h`.

---

#### Sync this node's clock with GPS time
**Usage:** 
- `gps sync`

---

#### On demand GPS fix
**Usage:**
- `gps once`
- `gps once -s`

**Parameters:**
- `-s`: also sync this node's clock with GPS time (as `gps sync`)

**Note:** Starts an acquisition now. If the GPS is off, it is switched and kept on until a valid fix and then turned off.

**Reply:** `OK - turning on and acquiring` (GPS was off), `OK - waking gps` (periodic mode, receiver off between acquisitions) or `OK - gps already on`. `Error, gps hw switch off` if a hardware GPS switch is off, `Error, gps once not supported`.

---

#### View GPS time to first fix statistics
**Usage:**
- `gps fix_stats`

**Output:** `> ttf:<last>/<max> ok:<n> miss:<n>`: last and maximum time between a start of the GPS and its first valid fix, then the last count of consecutive starts with a fix (`ok`) or without one (`miss`).

---

#### View GPS diagnostics
**Usage:**
- `gps diag`

---

#### GPS anti-spoofing guard (When built with `GPS_GUARD`)
With `GPS_GUARD`, a fix becomes the node's last fix (position, telemetry, adverts) only after it passes plausibility checks: at least `GPS_GUARD_MIN_SATS` satellites, HDOP ≤ `GPS_GUARD_MAX_HDOP10`/10, inside the optional build-time region (`GPS_GUARD_LAT_MIN/MAX`, `GPS_GUARD_LON_MIN/MAX`), within the fence around the node's configured `lat`/`lon` (if set), no jump faster than `GPS_GUARD_MAX_SPEED_KMH`, and `GPS_GUARD_STABLE_FIXES` consistent fixes in a row. An unverified position is never reported.

GPS time is written to the clock only while such a fix is current, never earlier than the firmware build date, and, once the clock holds a plausible time (from the build date to 10 years after it), only within `GPS_GUARD_TIME_MAX_STEP` seconds for the first sync and within clock drift (`GPS_GUARD_TIME_DRIFT_BASE` s + `GPS_GUARD_TIME_DRIFT_PPM`) afterwards. Setting the clock manually (`time`, `clock sync`) resets that anchor. A clock outside that window (e.g. a bogus date in 2080) is corrected by the first trusted fix.

Covers serial NMEA receivers (`MicroNMEALocationProvider`).

**Usage:**
- `gps guard`: status, e.g. `> ok 7sat time ok +1s`, `> rej region time rej nofix`, `> ok 7sat time wait` (last check passed, no current trusted fix to check again, e.g. GPS asleep between periodic fixes), or `... ALERT gps-clk +3600s 75m` when a trusted fix has disagreed with the clock by the same offset for `GPS_GUARD_ALERT_MIN` minutes.
- `gps guard on`, `gps guard off`: turn the guard on or off (saved, default on). While off, every fix and GPS time is accepted and `gps guard` shows `off`.
- `gps guard accept`: while an alert is active, confirm that the GPS time is right and apply it to the clock.
- `gps fence`, `gps fence <metres>`: fence radius around the configured `lat`/`lon` (`0` = off). Default `GPS_GUARD_FENCE_M` (1000); a value set here is saved.
- `gps ref`: the reference position; follows `set lat`, `set lon` and `gps setloc`.

---

#### Set this node's location based on the GPS coordinates
**Usage:** 
- `gps setloc`

---

#### View or change the GPS advert policy
**Usage:**
- `get advert.loc`
- `set advert.loc <policy>`
- `gps advert`
- `gps advert <policy>`

**Parameters:** 
- `policy`: `none`|`share`|`prefs` 
  - `none`: don't include location in adverts
  - `share`: share gps location (from SensorManager)
  - `prefs`: location stored in node's lat and lon settings (can be different from gps value)

**Default:** `prefs`

**Note:** `gps advert` command is the old format but is only accessible when a gps is attached to the unit. It has been kept for compatibility but one should prefer using `get/set` commands instead.

---

### Sensors (When sensor support is compiled in)

#### View the list of sensors on this node
**Usage:** `sensor list [start]`

**Parameters:**
- `start`: Optional starting index (defaults to 0)

**Note:** Output format: `<var_name>=<value>\n`

---

#### View or change the value of a sensor
**Usage:** 
- `sensor get <key>`
- `sensor set <key> <value>`

**Parameters:**
- `key`: Sensor setting name
- `value`: The value to set the sensor to

---

### Bridge (When bridge support is compiled in)

#### View the compiled bridge type
**Usage:** `get bridge.type`

---

#### View or change the bridge enabled flag
**Usage:**
- `get bridge.enabled`
- `set bridge.enabled <state>`

**Parameters:**
- `state`: `on`|`off`

**Default:** `off`

---

#### Add a delay to packets routed through this bridge
**Usage:**
- `get bridge.delay`
- `set bridge.delay <ms>`

**Parameters:**
- `ms`: Delay in milliseconds (0-10000)

**Default:** `500`

---

#### View or change the source of packets bridged to the external interface
**Usage:**
- `get bridge.source`
- `set bridge.source <source>`

**Parameters:**
- `source`: 
  - `logRx`: bridges received packets
  - `logTx`: bridges transmitted packets

**Default:** `logTx`

---

#### View or change the speed of the bridge (RS-232 only)
**Usage:**
- `get bridge.baud`
- `set bridge.baud <rate>`

**Parameters:**
- `rate`: Baud rate (`9600`, `19200`, `38400`, `57600`, or `115200`)

**Default:** `115200`

---

#### View or change the channel used for bridging (ESPNow only)
**Usage:**
- `get bridge.channel`
- `set bridge.channel <channel>`

**Parameters:**
- `channel`: Channel number (1-14)

---

#### Set the ESP-Now secret
**Usage:** 
- `get bridge.secret`
- `set bridge.secret <secret>`

**Parameters:**
- `secret`: ESP-NOW bridge secret, up to 15 characters

**Default:** Varies by board

---

#### View the bootloader version (nRF52 only)
**Usage:** `get bootloader.ver`

---

#### Show which bootloader is installed (nRF52 only)
**Usage:** `bootloader`

What `INFO_UF2.TXT` says (version, board, date), read from the bootloader's flash, so no double reset is needed. Works on repeaters, room servers, sensors and companions (their console). The first word is the kind:
- `ours`: our OTAFIX with the staged LoRa OTA install (`bootloader/` in this repo, MOT1 marker); `feat=staged,rollback` when it can also roll back from the QSPI flash; `,dblble` (mcota2) when a double reset with no USB host opens Bluetooth DFU for 5 minutes; `,rescue` and `,heal` (mcota3); `,sticky` (mcota4: deliberate resets are not crashes, the rescue firmware stays over a power cut, a DFU clears the crash counter); `,dfubak` (mcota4, QSPI boards: a copy of the running firmware before a Bluetooth/USB DFU, so the new one runs on trial and can be rolled back)
- `otafix`: stock OTAFIX (LoRa OTA works, but no power-cut protection or rollback)
- `gdfu`: GDFU (jbrazio/gdfu-bootloader): firmware over SX1262 GFSK with the GDFU app and proxy, no Bluetooth DFU. `start ota` reboots straight into it (upstream 25f9f38); LoRa OTA (delta) still works
- `adafruit`: Adafruit UF2 bootloader without OTAFIX
- `other`: a bootloader without the UF2 info text (`at=` its start address); `none`: no bootloader

**Example:** `ours ver=0.9.2-OTAFIX2.3-BP1.4-mcota1 board=nRF52840-SeeedXiaoSense-v1 date=2026-10-22 sd=S140/6.1.1 feat=staged,rollback`

The Android app shows it in Health; the Faketec companion on its Settings > System > About ("Инфо") screen.

---

#### View power management support
**Usage:** `get pwrmgt.support`

---

#### View the current power source
**Usage:** `get pwrmgt.source`

**Note:** Returns an error on boards without power management support.

---

#### View the boot reset and shutdown reasons
**Usage:** `get pwrmgt.bootreason`

**Note:** Returns an error on boards without power management support.

---

#### View the boot voltage
**Usage:** `get pwrmgt.bootmv`

**Note:** Returns an error on boards without power management support.

---

### Ethernet (when Ethernet support is compiled in)

Ethernet support is available on RAK4631 boards with a RAK13800 (W5100S) Ethernet module. Use the `_ethernet` firmware variants (e.g. `RAK_4631_repeater_ethernet`) to enable this feature.

---

#### View Ethernet connection status
**Usage:**
- `eth.status`

**Output:**
- `ETH: <ip>:<port>` when connected (e.g. `ETH: 192.168.1.50:23`)
- `ETH: not connected` when Ethernet is not active

**Notes:**
- Available on repeater and room server firmware only. Companion radio ethernet firmware does not expose a CLI.
- The Ethernet interface obtains an IP address via DHCP automatically on boot.
- A TCP server listens on port 23 (default) for CLI connections.
- Connect with any TCP client (e.g. `nc`, PuTTY) to access the same CLI available over serial.

---
