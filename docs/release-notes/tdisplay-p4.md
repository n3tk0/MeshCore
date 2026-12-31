**Beta** firmware for the LILYGO T-Display P4 (V1.0, ESP32-P4 with an ESP32-C6). It passes the tests in the simulator, but it has not run on a real device yet. Do not rely on it in an emergency. The T-Display P4 V2 is a different board and is not supported.

| File | When | Address |
|---|---|---|
| `tdisplay-p4-merged.bin` | the first time, **erases everything** (ESP32-P4 revision 1.x) | `0x0` |
| `tdisplay-p4.bin` | an update, messages and settings stay | `0x10000`, or put it on the microSD card |
| `tdisplay-p4-r3-merged.bin`, `tdisplay-p4-r3.bin` | the same for ESP32-P4 revision 3 and later | |

`esptool.py --chip esp32p4 chip_id` shows the revision. Back up the factory firmware first: `esptool.py --chip esp32p4 read_flash 0 0x1000000 factory.bin`. Fit the antenna before the first start.

Maps are in the release [`l2pro-maps`](https://github.com/n3tk0/MeshCore/releases/tag/l2pro-maps). Source, building and all functions: [`tdisplay-p4-firmware/`](https://github.com/n3tk0/MeshCore/tree/main/tdisplay-p4-firmware). Licence: GPL-3.0, the panel start-up values AGPL-3.0; third-party parts in [`THIRD-PARTY.md`](https://github.com/n3tk0/MeshCore/blob/main/tdisplay-p4-firmware/THIRD-PARTY.md).

---

**Бета** фърмуер за LILYGO T-Display P4 (V1.0). Минава тестовете в симулатора, но още не е пускан на истинско устройство. Не разчитай на него при спешен случай. T-Display P4 V2 е друга платка и не се поддържа.

- Първи път: `tdisplay-p4-merged.bin` (или `-r3-merged` за ревизия 3) на адрес `0x0`, **изтрива всичко**. Преди това запази фабричния фърмуер с командата по-горе и завий антената.
- Обновяване: `tdisplay-p4.bin` на microSD картата (за ревизия 3 преименувай `-r3`), после Настройки → Система → Версия. Съобщенията и настройките остават.
- Проблем? Отвори issue с `tdisplay-p4-crash.txt` (Меню → Инструменти → Сривове → Запиши ги на картата).
