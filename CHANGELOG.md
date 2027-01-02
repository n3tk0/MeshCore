# Промени / Changelog

Какво е ново във версиите на този форк. Всеки PR добавя тук свой ред, най-новите са най-отгоре. При издание [`tools/changelog.py`](./tools/changelog.py) взема редовете, които ги е нямало в предишното издание от същия вид, и ги показва в GitHub и в приложението.

What is new in this fork. Every PR adds its line here, newest first. A release takes the lines that the previous release of the same kind did not have ([`tools/changelog.py`](./tools/changelog.py)) and shows them on GitHub and in the app.

Един ред за потребителя: какво се променя за него, не как е направено. / One line for the user: what changes for them, not how it is made.

```
- [repeater] [app] #N Текст на български.
  EN: Text in English.
```

- **Етикети / Parts:** `[repeater]`, `[companion]`, `[room]`, `[app]`, `[bootloader]`, `[l2pro]`, `[tdisplay]`, `[windows]`, `[mppt]`. Един PR може да има няколко реда. / One PR may have several lines.
- **#N** е номерът на PR-а / is the PR's number.
- **Поправки:** описва се само сериозна поправка. За дребни бъгове и крайни случаи редът е само `Bugfixes`, на двата езика; няколко такива в едно издание излизат като един. / **Fixes:** only a serious one is described. For small bugs and edge cases the line is just `Bugfixes`, in both languages; several in one release show as one.
- Няма нищо за потребителя? Напиши `Changelog: няма` в описанието на PR-а. / Nothing for the user? Write `Changelog: none` in the PR's description.

---

- [repeater] #150 `battery test start` измерва истинския капацитет на батерията: спира зареждането до спад от 20 % (най-много 7 дни), после се зарежда и смята сам. За платки с BQ25798.
  EN: `battery test start` measures the real battery capacity: charging is held off until a 20 % drop (7 days at most), then it charges and works it out by itself. For BQ25798 boards.
- [repeater] #150 Нощният ток в `battery estimate` и дните без слънце вече са верни: едно предаване точно при първото измерване ги изкривяваше с дни.
  EN: The night current in `battery estimate` and the days without sun are right now: one transmission during the first reading threw them off for days.
- [windows] #112 Първо издание на програмата за Windows 10/11: обновява repeater-и по LoRa през companion, свързан с лаптопа по Bluetooth. Праща само разликата, пази настройките с backup и възстановяване и слага rescue firmware. Има и опашка за няколко repeater-а.
  EN: First release of the program for Windows 10/11: it updates repeaters over LoRa through a companion connected to the laptop over Bluetooth. It sends only the difference, keeps the settings with backup and restore, and installs the rescue firmware. There is a queue for several repeaters too.
- [windows] #112 Целият firmware на nRF52 платка до теб се записва по Bluetooth DFU или по USB (UF2).
  EN: The whole firmware of an nRF52 board next to you is written over Bluetooth DFU or USB (UF2).
- [windows] #112 CLI конзола, Health с диагностика и история, маршрути, филтър, mailbox и един профил с настройки за няколко repeater-а.
  EN: CLI console, Health with diagnostics and history, routes, the filter, the mailbox, and one settings profile for several repeaters.
- [windows] #112 Бързият ъпдейт от Android приложението: по-големи парчета, повторно пращане само на изгубените и backup на страничния канал. Показва „Какво е ново“ и предупреждава за друга платка или прекъсната линия BUSY.
  EN: The faster update of the Android app: larger pieces, only the lost ones are sent again, and the backup goes over the side channel. It shows "What's new" and warns about another board or a broken BUSY line.
- [app] #148 LoRa OTA вече тръгва и при рипитър до теб, който отговаря по стар път през друг възел (случва се при заключен път): приложението пита, влиза веднъж с flood и връща твоя път. При изгубен отговор пита втори път и не нарича нашия firmware стандартен.
  EN: LoRa OTA now also works with a repeater next to you that answers along an old path through another node (it happens with a locked path): the app asks, logs in once with flood and puts your path back. When an answer gets lost it asks a second time and does not call our firmware a stock one.
- [repeater] [companion] [room] [app] #145 Радиото се проверява за прекъсната линия BUSY (лоша спойка). Ако не работи, фърмуерът изчаква по часовник: GFSK каналът работи и на такава платка, а companion-ът не остава глух след него. `diagnose`, `selftest` и приложението предупреждават. Новата команда `get gfsk` и логът на приложението показват какво е пратила и чула всяка страна по GFSK.
  EN: The radio is checked for a broken BUSY line (a bad solder joint). When it does not work, the firmware waits by the clock: the GFSK channel works on such a board too and the companion no longer stays deaf after it. `diagnose`, `selftest` and the app warn about it. The new `get gfsk` command and the app's log show what each end sent and heard over GFSK.
- [companion] #145 ThinkNode M5 (Bluetooth): отпада позицията от телефона (има свой GPS), за да се събере новият firmware.
  EN: ThinkNode M5 (Bluetooth): the phone's location (it has its own GPS) is left out to make room for the new firmware.
- [app] #144 Картата и разстоянията вече наистина ползват GPS-а на телефона: приложението иска разрешение за местоположение и само търси позиция, докато е на екрана. На общата карта има „Аз“ и разстояние до всеки репийтър, а в Настройки пише откъде е взета позицията.
  EN: The map and the distances now really use the phone's GPS: the app asks for the location permission and looks for a position while it is on screen. The network map shows "Me" and the distance to each repeater, and Settings says where the position comes from.
- [repeater] [companion] #143 Поправен е бързият канал GFSK за обновяване по LoRa: настройките се подаваха непълни и радиото можеше да откаже тихо. Обнови и companion-а, и repeater-а. След GFSK нормалният канал вече не губи чувствителност.
  EN: Fixed the fast GFSK channel for updates over LoRa: its settings were sent incomplete and the radio could refuse them silently. Update both the companion and the repeater. The normal channel no longer loses sensitivity after GFSK.
- [app] #143 Предупреждение, когато избраният firmware е за друга платка, и ясен текст, докато repeater-ът се връща от GFSK.
  EN: A warning when the picked firmware is for another board, and a clear text while the repeater comes back from GFSK.
- [companion] #142 Отново има firmware за GAT562 30S, GAT562 Tracker Pro, Wio Tracker L1 1W и LilyGo T-LoRa V2.1 (Bluetooth): беше станал по-голям от паметта им. За да се събере, отпада лазерният сензор VL53L0X, при GAT562 30S и външен I2C GPS (RAK12500), при Wio L1 1W (Bluetooth) позицията от телефона (има свой GPS), а при T-LoRa V2.1 командата `diagnose`.
  EN: Firmware for the GAT562 30S, GAT562 Tracker Pro, Wio Tracker L1 1W and LilyGo T-LoRa V2.1 (Bluetooth) is back: it had outgrown their flash. To make it fit, the VL53L0X laser sensor is left out, on the GAT562 30S also an external I2C GPS (RAK12500), on the Wio L1 1W (Bluetooth) the phone's location (it has its own GPS), and on the T-LoRa V2.1 the `diagnose` command.
- [l2pro] #141 Bugfixes
  EN: Bugfixes
- [l2pro] [tdisplay] #140 По-бърз ъпдейт на repeater от устройството: по-големи парчета, повече наведнъж при добра връзка и повторно пращане само на изгубените.
  EN: Faster repeater updates from the device: larger pieces, more at a time on a good link, and only the lost ones are sent again.
- [room] #137 Нова стая с уеб страница за домашния Wi-Fi (XIAO ESP32-C3 + Wio-SX1262): чат, членове само с покана, до 1000 съобщения за 30 дни и обновяване на firmware от GitHub или от файл.
  EN: A new room server with a web page on the home Wi-Fi (XIAO ESP32-C3 + Wio-SX1262): chat, invited members only, up to 1000 posts for 30 days, and firmware updates from GitHub or from a file.
- [companion] #137 Няколко пропуснати съобщения от такава стая идват в един пакет и се показват поотделно, а кирилицата в тях заема почти наполовина по-малко ефир.
  EN: Several missed posts from such a room come in one packet and show one by one, and Cyrillic in them takes almost half the airtime.
- [app] #139 „Какво е ново“ преди всяко обновяване: виждаш всички промени от версията на устройството до новата.
  EN: "What's new" before every update: you see all the changes from the device's version to the new one.
- [repeater] #138 По-надеждно запазване на настройките при износена или повредена памет, и по-точна оценка на батерията: студени нощи и случайни ниски показания вече не я объркват.
  EN: Settings are saved more reliably on worn or damaged flash, and the battery estimate is more accurate: cold nights and stray low readings no longer mislead it.
- [companion] #138 По-стабилна Bluetooth връзка с телефона и поправки в изпращането на позицията му.
  EN: A steadier Bluetooth link to the phone, and fixes in how its position is sent.
- [l2pro] [tdisplay] #138 Член на група с върнат назад часовник вече не изчезва, а повредена Garmin карта не пречи на старта.
  EN: A group member whose clock was set back no longer disappears, and a damaged Garmin map does not get in the way of the start.
- [tdisplay] #138 Изключването спира и Wi-Fi, Bluetooth и сензора за наклон.
  EN: Power off also stops Wi-Fi, Bluetooth and the tilt sensor.
- [mppt] #138 Температурата от преди изгрев вече не се приема за текуща.
  EN: The temperature from before sunrise is no longer taken for the current one.
- [app] #138 Изпращането на позицията на телефона вече не зависи от часовника му.
  EN: Sending the phone's position no longer depends on the phone's clock.
- [companion] [l2pro] [app] #136 Companion без GPS може да ползва позицията на телефона: приложението я изпраща по Bluetooth, автоматично или с бутон.
  EN: A companion without GPS can use the phone's position: the app sends it over Bluetooth, automatically or with a button.
- [repeater] [app] #135 LoRa OTA: ако на бързия GFSK канал не се чува нищо, връщането към LoRa става за около минута вместо за 3 минути. Приложението предлага GFSK и при малко по-слаб сигнал.
  EN: LoRa OTA: when nothing is heard on the fast GFSK channel, it goes back to LoRa in about a minute instead of 3. The app also suggests GFSK at a slightly weaker signal.
- [l2pro] #133 Първото пускане пита за език, часова зона и мрежа. Настройките с много стойности се избират от списък, часовите зони са 40, а кодът за сдвояване и други дълги текстове вече не се режат.
  EN: The first start asks for the language, time zone and network. Settings with many values open a list, there are 40 time zones, and the pairing code and other long texts are no longer cut.
- [repeater] #134 Repeater-ът сам оценява капацитета на батерията през нощта и показва колко дни ще издържи без слънце (команди `battery` и `battery estimate`).
  EN: The repeater estimates its battery capacity at night by itself and shows how many days it can last without sun (`battery` and `battery estimate`).
- [tdisplay] #131 Първи отворен бета фърмуер за LILYGO T-Display P4.
  EN: First open beta firmware for the LILYGO T-Display P4.
- [l2pro] #130 Фърмуерът за Wio Tracker L2 Pro е с отворен код (бета 0.29b).
  EN: The Wio Tracker L2 Pro firmware is open source (beta 0.29b).
- [repeater] [companion] [app] #129 По-бърз ъпдейт по LoRa: по-големи парчета, без повторно пращане на вече получените, и по-бързо четене на настройките на repeater-а. Непроменените настройки не се архивират отново.
  EN: Faster updates over LoRa: larger pieces, pieces already received are not sent again, and the repeater's settings are read faster. Unchanged settings are not backed up again.
- [repeater] #128 Зарядното на соларните платки се пробва отново всяка минута след I2C грешка, вместо да спре до рестарт.
  EN: The charger of the solar boards is tried again every minute after an I2C error instead of staying off until a restart.
- [repeater] [app] #128 Повредена вътрешна памет се поправя сама при старт, а настройките имат резервно копие на платките с QSPI. Нови команди `fs`, `fs clean` и `fs repair`, а неуспешен запис вече се съобщава.
  EN: A damaged internal flash is repaired at start, and boards with QSPI keep a spare copy of the settings. New commands `fs`, `fs clean` and `fs repair`, and a failed save is now reported.
- [app] #126 Историята в „Здраве“ показва приблизителна дата и час, когато часовникът на repeater-а не е бил сверен, и има бутон за сверяване.
  EN: Health history shows an approximate date and time when the repeater's clock was not set, with a button to set it.
- [companion] #125 Companion с QSPI памет, който увисва 3 пъти подред при старт, изчиства повредената памет и тръгва. Ключът и настройките остават, контактите и каналите се губят.
  EN: A companion with QSPI flash that hangs 3 times in a row at start clears the damaged storage and starts. The key and settings stay, contacts and channels are lost.
- [app] #124 Карта за L2 Pro от приложението: избираш квадрат от 10, 25 или 50 км и го пращаш на устройството по Wi-Fi.
  EN: A map for the L2 Pro from the app: pick a square of 10, 25 or 50 km and send it to the device over Wi-Fi.
- [repeater] #123 Mailbox пази всяко съобщение: кратки съобщения, пратени едно след друго, вече не се губят.
  EN: The mailbox keeps every message: short messages sent one after another are no longer lost.
- [repeater] #123 `set repeat` приема само `on` и `off`, така че правописна грешка вече не включва препредаването.
  EN: `set repeat` takes only `on` and `off`, so a typo no longer turns repeating on.
- [repeater] [companion] [room] #123 Поправки в радиото, захранването и I2C шината след пълен преглед на кода.
  EN: Radio, power and I2C fixes after a full code review.
- [companion] #123 OLED екран, който е изгаснал заради смущение в захранването, се включва сам отново (nRF52).
  EN: An OLED screen that went blank after a power glitch comes back by itself (nRF52).
- [mppt] #123 По-стабилен фърмуер: рестартира се сам при увисване, освобождава блокирана I2C шина и не зарежда, докато подгряването на батерията работи.
  EN: A steadier firmware: it restarts itself after a hang, frees a stuck I2C bus and does not charge while the battery heater runs.
- [companion] #123 Faketec v5: по-малък речник за подсказките (3000 български и 2000 английски думи), за да има място за нови функции.
  EN: Faketec v5: a smaller dictionary for the suggestions (3000 Bulgarian and 2000 English words), to leave room for new features.
- [app] #122 Приложението подготвя файлове за ъпдейт на repeater-и и ги праща на L2 Pro, който после ги обновява сам, без интернет.
  EN: The app prepares repeater update files and sends them to the L2 Pro, which then updates the repeaters itself, with no internet.
- [repeater] #121 xiao-solar-lite v0.6.4 (CN3791): автоматично търсене на най-добрата работна точка на панела, за 5 V и 6 V панели.
  EN: xiao-solar-lite v0.6.4 (CN3791): automatic search for the panel's best operating point, for 5 V and 6 V panels.
- [repeater] [app] #120 `diagnose` показва напредъка в проценти, докато върви.
  EN: `diagnose` shows its progress in percent while it runs.
- [repeater] [companion] #119 Настройките, контактите и филтърът се записват по-безопасно при спиране на тока или пълна памет.
  EN: Settings, contacts and the filter are saved more safely on a power cut or a full flash.
- [repeater] #119 Инсталирането на резервния (rescue) фърмуер е поправено.
  EN: Installing the rescue firmware is fixed.
