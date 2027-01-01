# MeshCore Сервиз за Windows

Програма за Windows 10/11, която обновява repeater-и през companion, свързан с лаптопа по **Bluetooth LE**.
Ползва същата логика като Android приложението (модул `:core`): LoRa OTA с делта, проверка по SHA-256,
backup преди всеки ъпдейт, GFSK/LoRa странични профили. Има и **Bluetooth DFU** директно към nRF52 repeater или companion.

## Инсталиране

От [Releases](https://github.com/n3tk0/MeshCore/releases) (tag `windows-app-v*`):
- `MeshCoreService-<версия>.msi`: инсталатор за текущия потребител, без администратор;
- `MeshCoreService-<версия>-portable.zip`: разархивирайте и пуснете `MeshCoreService.exe`.

Инсталаторът не е подписан. Windows SmartScreen пита веднъж: "Още информация" > "Изпълни въпреки това".

## Употреба

1. **Repeater-и > Търси**: изберете companion-а. Първия път програмата пита за PIN-а му (без екран: обикновено `123456`)
   и го сдвоява. Companion-ът не трябва да е свързан с телефона по същото време.
2. Изберете repeater и влезте с админ паролата (може да се запомни, шифрирана с Windows DPAPI).
3. **Ъпдейт по LoRa**: програмата намира работещия firmware в изданията по SHA-256, предлага най-новия за същия борд,
   избира страничния канал по сигнала, прави backup, после праща делтата. Компютърът не заспива, докато трае.
4. **Bluetooth DFU**: целият firmware по Bluetooth, когато лаптопът е до платката. От екрана на repeater-а
   ("Към Bluetooth DFU") програмата праща `start ota` по LoRa и го намира; от раздел Bluetooth DFU може да се избере
   устройство, което вече чака в DFU режим, или собственият companion. На Windows 11 се иска бърза Bluetooth връзка.
5. **USB (UF2)**: в раздел DFU, за nRF52840 платка на кабел. След два бързи натиска на RESET тя се показва като
   USB диск с `INFO_UF2.TXT`; програмата проверява, че `.uf2` файлът е за nRF52840, и го копира на диска.
6. **Трей и известия**: известие, когато опашката или DFU приключат; в настройките (⚙) прозорецът може при
   затваряне да се скрива в трея, докато работата продължава.
7. **Нова версия**: при старт (и от ⚙) се пита GitHub за издание `windows-app-v*`. Сваля и инсталира се само с
   натискане на бутон; portable копието само отваря страницата на изданието.
8. **Backup**: пазят се в `%LOCALAPPDATA%\MeshCoreService\backups`, шифрирани за потребителя.
   "Изнеси" дава файл с парола във формата на телефона; "Внеси" чете такъв файл.

## Как е направена

- `src/main/kotlin/.../desktop`: Compose Desktop прозорец (`Main.kt`), състояние и действия (`Model.kt`),
  Bluetooth през помощника (`HelperCentral.kt`), файлове/DPAPI (`Storage.kt`).
- `ble-helper/`: `MeshCoreBle.exe` на C# (.NET 8) върху Windows Bluetooth API (WinRT). Kotlin програмата го пуска и
  говори с него с по един JSON обект на ред (описание в началото на `Program.cs`). Услугите се четат без кеш, PIN
  сдвояването е през `DeviceInformationCustomPairing`, бързата връзка през `RequestPreferredConnectionParameters`.
- Bluetooth DFU: `core/.../flash/LegacyDfu.kt` (Nordic legacy DFU, като Adafruit/OTAFIX bootloader-ите), с тестове.

Билд (на Windows, както в `.github/workflows/build-windows-app.yml`):

```
cd android
dotnet publish desktop/ble-helper -c Release -o desktop/build/helper
./gradlew :desktop:packageReleaseMsi :desktop:createReleaseDistributable
```

За разработка на друга система: `MESHCORE_BLE_HELPER=<път до помощник> ./gradlew :desktop:run`.
