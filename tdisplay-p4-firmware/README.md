# Фърмуер за LILYGO T-Display P4 (бета)

> **In English:** an open companion firmware for the LILYGO T-Display P4 (V1.0, ESP32-P4 with an ESP32-C6), built on MeshCore: the interface of our L2 Pro firmware at twice the pixels. Chats on the device itself, push-to-talk voice, offline maps with routing and navigation, control and updates of repeaters, a group on the map, SOS. Both screens (AMOLED and TFT) and both radios (SX1262 and LR2021) are found by the firmware. The interface is in Bulgarian and English (Settings → System → Language). **Beta:** it builds and passes the tests in the simulator, but it has not run on a real device yet. Keep a copy of the factory firmware before you install it, and do not rely on it in an emergency. The T-Display P4 V2 is a different board and is not supported. Reports from real devices are what helps most: open an issue in this repository. The rest of this page is in Bulgarian.

Интерфейсът на нашия L2 Pro фърмуер (MeshCore companion с чатове на самото устройство, клавиатура, говор, рипитъри, група, стаи, офлайн карта с път и навигация), пренесен на LILYGO T-Display P4 (ESP32-P4). Копие на `l2pro-firmware/` от същото хранилище, което живее отделно: промените тук не стигат до L2 Pro и обратно.

**Състояние: бета.** Компилира се и минава тестовете на компютър. На истинско устройство още не е пускан. Не разчитай на него при спешен случай. Най-много помагат съобщения от истински устройства: отвори issue в това хранилище.

## Какво е различно от L2 Pro

| | L2 Pro | T-Display P4 |
|---|---|---|
| Процесор | ESP32-S3 | ESP32-P4, Bluetooth и Wi-Fi през ESP32-C6 (ESP-Hosted по SDIO) |
| Екран | 320x240 | AMOLED 568x1232 (RM69A10, допир GT9895) или TFT 540x1168 (HI8561), разпознава се сам |
| Рисуване | 1 пиксел на точка | същите екрани в 284x616 точки, всяка точка е 2x2 пиксела; буквите, иконите и емоджитата са направени в двойна резолюция, за да са остри |
| Радио | LR2021 | SX1262 или LR2021, разпознава се само; говорът работи и с двете |
| Бутони | User и Wake | само BOOT: кратко = гаси екрана, задържане = заключва и отключва. Говор само от екрана, SOS само от менюто |
| Завъртане | плочка | от жироскопа (ICM20948 или QMI8658), плочката „Завъртане“ и „Настройки → Екран и меню → Завъртане“ го заключват |
| Вибрация | няма | AW86224: „Звук и съобщения → Вибрация“ (не / при съобщения / и при докосване) |
| Звук | ES8311 + ES7243E | само ES8311 (и за микрофона), захранването на звука е на IO6 на разширителя |
| microSD | 1 линия | 4 линии, слот 0 на P4 (захранван от LDO4); няма контакт за поставена карта, затова картата се търси при старт, при светване на екрана и при отваряне на екран, който я ползва |
| Батерия | процент от напрежението | процентът на иконата е пак от напрежението; в екрана „Батерия“ до волтовете стои и процентът на чипа BQ27220, за сравнение |
| Сън | лек сън само без Bluetooth | лек сън за до 1 s и с включен Bluetooth (до 100 ms, 30 ms със свързан телефон) и с USB; събуждат го пакет, допир (през INT на разширителя) и BOOT |
| USB диск | превключва на друг USB блок | устройството се рестартира като диск (бързият USB на P4, който иначе е спрян), второ рестартиране го връща |

## Качване

| Файл | Кога | Адрес |
|---|---|---|
| `out/tdisplay-p4-merged.bin` | първия път (изтрива всичко) | `0x0` |
| `out/tdisplay-p4.bin` | нова версия, съобщенията остават | `0x10000`, или `tdisplay-p4.bin` на microSD (за ревизия 3 преименувай `-r3` на `tdisplay-p4.bin`; файл за другата ревизия се отказва) |
| `out/tdisplay-p4-r3*.bin` | същото за ESP32-P4 ревизия 3 и по-нова | |

Кой файл: `esptool.py --chip esp32p4 chip_id` показва ревизията (`v1.x` = обикновените файлове, `v3.x` = `-r3`). Ако не е ясно, пробвай обикновения: на ревизия 3 той не тръгва, а `-r3` не тръгва на по-старите.

`esptool.py --chip esp32p4 write_flash 0x0 tdisplay-p4-merged.bin`. Преди първото качване запази фабричния фърмуер: `esptool.py --chip esp32p4 read_flash 0 0x1000000 factory.bin`. ESP32-C6 трябва да има фърмуера на LILYGO за мрежов адаптер (идва с платката).

## Компилиране

- `./build.sh` прави копие на MeshCore от това хранилище в `.build/`, слага файловете оттук и прави файловете в `out/`. Иска PlatformIO. Платформата е pioarduino 55.03.313 (Arduino-ESP32 3.3.13, ESP-IDF 5.5): по-старите нямат Bluetooth на P4.
- `sim/run.sh` рисува всички екрани в 284x616 и 616x284, а с обикновения текст и в 270x584 на TFT (`sim/out/`) и пуска тестовете. Иска g++, libssl-dev, python3-pil.
- След промяна в `tools/gen_assets.py` или `tools/gen_emoji.py` пусни ги отново: правят `core/assets.h` и `core/emoji.h` в двойна резолюция (`PX = 2`).

Поправките на L2 Pro до 0.29b (резервно копие вътре в устройството, изтриване от менюто, грешни записи, „Прибрах се“, профил на терена и други) са пренесени и тук.

## Папки

| Папка | Какво има |
|---|---|
| `core/` | Преносимото, както в L2 Pro; `Canvas` рисува всяка точка като K x K пиксела (`K = PX` от `icons.h`) |
| `ui/` | Връзката с MeshCore, както в L2 Pro; `Motion` е вибрацията и жироскопът |
| `variant/` | Платката: `P4Board` (разширител XL9535, батерия BQ27220, BOOT, изключване), `P4Display` (MIPI-DSI, двата екрана и двата допира), `panels.h` (началните команди на екраните), `target.cpp` (двете радиа, DIO1 и RESET през разширителя) |
| `lib/codec2/` | Codec2, **LGPL 2.1**: прочети `lib/codec2/README.md`, преди да се продава |
| `map/`, `sim/`, `tools/` | Карта, симулатор и тестове, шрифтове и икони |

## Лицензи

Нашият код тук е GPL-3.0-only (`LICENSE`), с допълнително разрешение за библиотеките на Espressif; чуждите части са в `THIRD-PARTY.md`. Драйверите са наши, върху `esp_lcd` на ESP-IDF (Apache 2.0). От LILYGO са взети пинове, адреси и стойности на регистри. Само началните команди на двата екрана (`variant/panels.h`) са от техния `cpp_bus_driver` и затова този файл остава под AGPL-3.0 (`variant/LICENSE-AGPL-3.0.txt`); GPL-3.0 позволява да се свърже с него (раздел 13).

## Да се провери на първото устройство

- Предаване със SX1262 (TCXO 1,6 V, DIO2 управлява ключа за предаване) и с LR2021.
- Допир: GT9895 (адрес на данните 0x10308, мащаб 1060x2400) и HI8561.
- Посоката на жироскопа (`TILT_X`, `TILT_Y` в `ui/Motion.cpp`) и коя страна е „изправен“.
- Вибрацията (непрекъснат режим на AW86224, без заредени форми).
- Връзката с ESP32-C6: Bluetooth и Wi-Fi с фърмуера, който идва с платката.
- Изключване (лек сън до задържане на BOOT 1 с) и тока в него.
- microSD на 4 линии и USB диск.
- Лекият сън с включен Bluetooth и USB: стигат ли съобщенията от телефона, не се ли разпада USB.
- Вътрешното резервно копие (`core/Spare.*`, `ui/UISpare.cpp`, същото като на L2 Pro 0.27b): развали `/identity/_main.id` и виж връщането.
