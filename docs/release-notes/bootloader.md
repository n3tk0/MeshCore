# nRF52 bootloader of the n3tk0 fork (mcota5) / nRF52 bootloader от форка на n3tk0 (mcota5)

OTAFIX 0.9.2 (OTAFIX2.3-BP1.4) с нашите добавки за LoRa OTA. / OTAFIX 0.9.2 with our LoRa OTA additions.
Подробно / Details: [bootloader/README.md](https://github.com/n3tk0/MeshCore/blob/main/bootloader/README.md).

---

## Български

### Какво прави

| Функция | Версия | Платки |
|---|---|---|
| **Безопасна (staged) инсталация** на LoRa OTA: спиране на тока по време на копирането не чупи repeater-а | mcota1 | всички 17 платки по-долу |
| **Rollback**: новият фърмуер тръгва "на проба"; ако не се потвърди след 3 старта, се връща старият | mcota1 | платки с QSPI флаш (Xiao, Ikoka, SenseCAP P1, T-Echo, M1, M6, Wio L1) |
| **Bluetooth DFU след двоен RST без USB**: ако за 10 s няма USB компютър, отваря `<ПЛАТКА>_DFU` (напр. `XIAO_DFU`) за 5 мин | mcota2 | всички |
| **Self-heal**: след 3 срива подред (до 10 мин след старт) проверява фърмуера (CRC-32): повреден → същият образ от QSPI; цял и още на проба → връща предишния; цял и потвърден (mcota4) → не го пипа | mcota3 / mcota4 | платки с QSPI |
| **Rescue фърмуер**: малък резервен фърмуер (радио + LoRa OTA + admin вход, 128 KB) тръгва при невалиден фърмуер или 3 срива; през него приложението качва цял фърмуер по LoRa. Опитва основния първо след 30 мин, после на всеки 6 ч (mcota3: само на 6 ч); пази батерията (спи под прага на `battsave` off) | mcota3 / mcota4 | repeater-и без QSPI (Pro Micro/Faketec, RAK, T114, T1000-E, M3, WisMesh Tag, ...) |
| **Rescue остава след спиране на тока / RST** (sticky): bootloader-ът помни във флаша, че rescue е нужен, до нов образ, DFU или 10 мин работа на основния след опит | mcota4 | repeater-и без QSPI |
| **Умишлен рестарт не е срив**: фърмуерът пише `0xBD` преди рестарт, който прави нарочно; DFU по заявка на приложението чисти брояча | mcota4 | всички |
| **Rollback и след Bluetooth/USB DFU**: преди DFU bootloader-ът копира работещия фърмуер в QSPI; новият тръгва на проба и 3 срива подред го връщат; ръчно: `ota rollback` или „Върни предишния firmware“ в приложението | mcota4 | платки с QSPI |
| **Бърз двоен RST**: прозорецът за второто натискане се отваря веднага след първото (преди проверките на фърмуера), както в стоковия bootloader; второто натискане влиза направо в DFU, без да харчи пробен старт; по време на копиране (инсталация, rollback, self-heal) RST не се брои за двоен; диодът мига бързо, докато копира фърмуера преди DFU | mcota5 | всички |
| **Надписи на OLED**: „ENTERING DFU...“, „USB-DFU / COPY UF2 FILE“, „BLE-DFU“ с оставащото време на Bluetooth прозореца, „CONNECTED“ | mcota5 | Pro Micro / Faketec v5 (OLED на SDA P1.04, SCL P0.11), Wio Tracker L1 |

Приложението LoRa OTA само инсталира rescue фърмуера преди първия ъпдейт, но само когато вижда, че bootloader-ът е mcota3 или по-нов. CLI: `bootloader` (трябва да показва `ours ver=...-mcota<N> feat=...`; mcota4 добавя `sticky`, а на QSPI платки и `dfubak`), `rescue info`, `rescue`, `ota status`.

### Как се инсталира (веднъж за всяка платка, с USB кабел)

1. Два бързи натиска на RST. Появява се USB устройство. Отворете `INFO_UF2.TXT` и вижте `Board-ID`.
2. Изтеглете `update-<платка>_bootloader-<версия>_nosd.uf2` (`<версия>` = `0.9.2-OTAFIX2.3-BP1.4-mcota<N>`, номерът на това издание) за **същата** платка (таблицата по-долу). При XIAO: `xiao_nrf52840_ble_sense` **само** ако `INFO_UF2.TXT` казва `SeeedXiaoSense`, иначе `xiao_nrf52840_ble`.
3. Копирайте файла на USB устройството. Платката се рестартира сама. Фърмуерът (repeater/companion) не се трие.
4. Проверка: командата `bootloader` в конзолата или картата Bootloader в Health на приложението.

> Не слагайте файл за друга платка: тогава платката може да не влиза повече в UF2/DFU режим и се спасява само със SWD програматор. Ако `INFO_UF2.TXT` казва платка, която я няма тук, оставете фабричния bootloader.
>
> На companion с ExtraFS направете изтриването, което описва OTAFIX README.

---

## English

### What it does

| Feature | Since | Boards |
|---|---|---|
| **Staged LoRa OTA install**: a power cut during the final copy does not brick the repeater | mcota1 | all 17 boards below |
| **Rollback**: a new image runs on trial; not confirmed after 3 starts → the old one comes back | mcota1 | QSPI boards (Xiao, Ikoka, SenseCAP P1, T-Echo, M1, M6, Wio L1) |
| **Bluetooth DFU after a double RST with no USB**: no USB host in 10 s → `<BOARD>_DFU` (e.g. `XIAO_DFU`) for 5 min | mcota2 | all |
| **Self-heal**: after 3 crashes in a row (within 10 min of start) the app is checked (CRC-32): damaged → the same image again from QSPI; whole and still on trial → the previous image; whole and confirmed (mcota4) → left alone | mcota3 / mcota4 | QSPI boards |
| **Rescue firmware**: a small fallback firmware (radio + LoRa OTA + admin login, 128 KB) starts on an invalid app or 3 crashes; the app sends a whole image over LoRa through it. It tries the main firmware first after 30 min, then every 6 h (mcota3: only every 6 h); it guards the battery (sleeps below the `battsave` off limit) | mcota3 / mcota4 | repeaters without QSPI (Pro Micro/Faketec, RAK, T114, T1000-E, M3, WisMesh Tag, ...) |
| **Sticky rescue**: the bootloader remembers in flash that the rescue firmware is wanted, over a power cut or the reset pin, until a new image, a DFU, or 10 min of the main firmware after a try | mcota4 | repeaters without QSPI |
| **A deliberate reset is not a crash**: the firmware writes `0xBD` before a reset it means to do; a DFU the app asks for clears the crash counter | mcota4 | all |
| **Rollback after a Bluetooth/USB DFU too**: before the DFU the bootloader copies the running app to QSPI; the new one runs on trial and 3 crashes in a row bring the old one back; by hand: `ota rollback` or "Restore previous firmware" in the app | mcota4 | QSPI boards |
| **Quick double RST**: the window for the second press opens right after the first (before the firmware checks), as in the stock bootloader; the second press goes straight to DFU without using up a trial start; during a copy (install, rollback, self-heal) RST is no double reset; the LED blinks fast while the app is copied before a DFU | mcota5 | all |
| **Words on the OLED**: "ENTERING DFU...", "USB-DFU / COPY UF2 FILE", "BLE-DFU" with the time left in the Bluetooth window, "CONNECTED" | mcota5 | Pro Micro / Faketec v5 (OLED on SDA P1.04, SCL P0.11), Wio Tracker L1 |

The LoRa OTA app installs the rescue firmware before the first update, only when it sees an mcota3 or newer bootloader. CLI: `bootloader` (should say `ours ver=...-mcota<N> feat=...`; mcota4 adds `sticky`, and `dfubak` on QSPI boards), `rescue info`, `rescue`, `ota status`.

### Install (once per board, USB cable)

1. Double-tap RST; a USB drive appears. Open `INFO_UF2.TXT` and read `Board-ID`.
2. Download `update-<board>_bootloader-<version>_nosd.uf2` (`<version>` = `0.9.2-OTAFIX2.3-BP1.4-mcota<N>`, this release's number) for the **same** board (table below). XIAO: `xiao_nrf52840_ble_sense` **only** if `INFO_UF2.TXT` says `SeeedXiaoSense`, else `xiao_nrf52840_ble`.
3. Copy it to the drive. The board restarts by itself; the firmware is kept.
4. Check: `bootloader` in the console, or the Bootloader card in the app's Health page.

> Never use a file for another board: the board may no longer enter UF2/DFU mode and only an SWD programmer brings it back. If `INFO_UF2.TXT` names a board not listed here, keep the stock bootloader.

---

## Files / Файлове

| Board / Платка | File / Файл (`update-<file>_bootloader-…`) | Rollback, self-heal, DFU rollback | Rescue |
|---|---|---|---|
| Seeed XIAO nRF52840 + Wio-SX1262 (also xiao-solar / xiao-solar-lite) | `xiao_nrf52840_ble` (`_sense` only for SeeedXiaoSense) | ✓ | – |
| Ikoka Stick / Nano / Handheld nRF | `xiao_nrf52840_ble` | ✓ | – |
| Seeed SenseCAP Solar P1 | `sensecap_solar_p1` | ✓ | – |
| LilyGo T-Echo | `lilygo_techo` | ✓ | – |
| Elecrow ThinkNode M1 / M6 | `thinknode_m1` / `thinknode_m6` | ✓ | – |
| Seeed Wio Tracker L1 / L1 1W | `wio_tracker_l1` | ✓ | – |
| Pro Micro nRF52840 / Faketec | `promicro_nrf52840` | – | ✓ |
| Seeed SenseCAP T1000-E | `t1000_e` | – | ✓ |
| Elecrow ThinkNode M3 | `thinknode_m3` | – | ✓ |
| RAK WisMesh Tag | `wismesh_tag` | – | ✓ |
| Minewsemi ME25LS01 | `minewsemi_mx25le01` | – | ✓ |
| Heltec T114 / T096 / T1 | `heltec_t114` / `heltec_t096` / `heltec_t1` | – | ✓ |
| RAK4631 / RAK3401 | `wiscore_rak4631_board` / `wiscore_rak3401` | – | ✓ |
| Seeed SenseCAP MeshTracker X1 (UF2 drive: hold the button 3 s while it starts / Задръж бутона 3 s при старт) | `meshtracker_x1` | DFU rollback | – |

ESP32 has its own A/B rollback (nothing to install); RP2040/STM32 have no LoRa OTA. `SHA256SUMS`: `sha256sum -c SHA256SUMS`.
