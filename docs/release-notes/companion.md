# Companion firmware of the n3tk0 fork / Companion фърмуер от форка на n3tk0

Пълни (не lite) companion фърмуери за **всички платки** (Bluetooth и USB), без debug логове. Full companion builds for **all boards** (Bluetooth and USB), no debug logs. Every board is the build of its own `platformio.ini` env; the table on the release page lists each one.

Какво е ново във всяко издание: [CHANGELOG.md](../../CHANGELOG.md). / What is new in each release: [CHANGELOG.md](../../CHANGELOG.md).

> Отделна версия на [MeshCore](https://github.com/meshcore-dev/MeshCore) (upstream: meshcore-dev/MeshCore). / A fork of upstream MeshCore.

---

## Български

### Какво добавя този форк към companion-ите

Поправките към upstream (I2C шина, която не блокира, по-здрав BLE, атомарни записи във flash и др.) важат за всички платки. Faketec v5 има собствен интерфейс на кирилица с екран и енкодер (или три бутона), клавиатура с подсказки, бързи отговори, вибрация и мрежови инструменти, за да се ползва без телефон. Подробното описание е на английски, вижте връзките в края на страницата.

### Как се инсталира

| Платформа | Първа инсталация | Обновяване |
|---|---|---|
| **nRF52** | `.uf2` на bootloader устройството: два бързи натиска на RST, копирай файла на появилото се устройство | Bluetooth DFU от приложението "LoRa OTA" (Flash > Издания) с `.zip`, или отново `.uf2` |
| **ESP32** | `...-merged.bin` на адрес **0x0** (напр. с MeshCore Flasher) | `.bin` (app образ) |
| **RP2040** | `.uf2` (или `.bin`) | презаписване |
| **STM32** | `.bin` / `.hex` | презаписване |

**Station G2 / Station G3 / T-Beam 1W (companion):** ползват 16 MB таблица на дяловете (`default_16MB.csv`, програмата вече не се побира в 1,3 MB). Първия път: пълен flash с `...-merged.bin` на 0x0; файловата система започва празна, затова първо архивирайте контактите и ключа (приложението: Backup). След това обновяванията са както обикновено.

`_ble` е за телефон през Bluetooth, `_usb` за кабел/компютър. В `SHA256SUMS` са контролните суми на всички файлове (`sha256sum -c SHA256SUMS`).

### Как да намерите вашата платка

Вижте сгънатата таблица „Платки в това издание“ на страницата на изданието: по име (колона Board) или по env (колона Env). Файловете започват с името на env: `<env>-<версия>-<commit>.uf2` / `.zip` / `.bin` / `-merged.bin`. Приложението чете същото описание от `ota-manifest.json`. Ако платката ви не е в списъка, не е компилирана в тази версия (виж "Not built").

---

## English

### How to install

| Platform | First install | Update |
|---|---|---|
| **nRF52** | the `.uf2` on the bootloader drive: double-tap RST and copy the file to the drive that appears | Bluetooth DFU from the "LoRa OTA" app (Flash > Releases) with the `.zip`, or the `.uf2` again |
| **ESP32** | `...-merged.bin` at address **0x0** (e.g. with the MeshCore Flasher) | the `.bin` (app image) |
| **RP2040** | the `.uf2` (or the `.bin`) | flash again |
| **STM32** | the `.bin` / `.hex` | flash again |

**Station G2 / Station G3 / T-Beam 1W (companion):** every env of these boards uses a 16 MB partition table (`default_16MB.csv`, the program no longer fits the 1.3 MB slot). The first time: full flash of the `...-merged.bin` at 0x0; the filesystem starts empty, so back up contacts and the key first (app: Backup). Later updates work as usual.

`_ble` is for a phone over Bluetooth, `_usb` for a cable / computer. `SHA256SUMS` has the checksums of every file (`sha256sum -c SHA256SUMS`).

### How to find your board

See the folded table "Boards in this release" on the release page: by name (column Board) or env (column Env). The files start with the env name: `<env>-<version>-<commit>.uf2` / `.zip` / `.bin` / `-merged.bin`. The app reads the same description from `ota-manifest.json`. A board that is not in the table was not built in this run (see "Not built").

The fixes to upstream MeshCore listed in the [README](https://github.com/n3tk0/MeshCore#fixes-to-upstream-meshcore) apply to every companion too.

### What this fork adds to companions

- [Faketec v5 companion with encoder UI](../../README.md#faketec-v5-companion-with-encoder-ui)
- [SenseCAP MeshTracker X1 companion](../../README.md#sensecap-meshtracker-x1-companion)
- [Fixes to upstream MeshCore](../../README.md#fixes-to-upstream-meshcore)
