**Beta** firmware for the Seeed Wio Tracker L2 Pro. It passes the tests in the simulator, but much of it has not been tried on a real device yet. Do not rely on it in an emergency.

| File | When | Address |
|---|---|---|
| `l2pro-merged.bin` | the first time, **erases everything** | `0x0` |
| `l2pro.bin` | an update, messages and settings stay | `0x10000`, or put it on the microSD card |

Back up the factory firmware first: `esptool.py --chip esp32s3 read_flash 0 0x1000000 factory.bin`. Fit the antenna before the first start.

Maps are in the release [`l2pro-maps`](https://github.com/n3tk0/MeshCore/releases/tag/l2pro-maps). Source, building and all functions: [`l2pro-firmware/`](https://github.com/n3tk0/MeshCore/tree/main/l2pro-firmware). Licence: GPL-3.0, third-party parts in [`THIRD-PARTY.md`](https://github.com/n3tk0/MeshCore/blob/main/l2pro-firmware/THIRD-PARTY.md).

---

**Бета** фърмуер за Seeed Wio Tracker L2 Pro. Минава тестовете в симулатора, но голяма част още не е пробвана на истинско устройство. Не разчитай на него при спешен случай.

- Първи път: `l2pro-merged.bin` на адрес `0x0`, **изтрива всичко**. Преди това запази фабричния фърмуер с командата по-горе и завий антената.
- Обновяване: `l2pro.bin` на microSD картата, после Настройки → Система → Версия. Съобщенията и настройките остават.
- Проблем? Отвори issue с `l2pro-crash.txt` (Меню → Инструменти → Сривове → Запиши ги на картата).
