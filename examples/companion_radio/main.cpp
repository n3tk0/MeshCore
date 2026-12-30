#include <Arduino.h>   // needed for PlatformIO
#include <Mesh.h>
#include "MyMesh.h"

#if defined(ENABLE_WIFI_INTERFACE) && defined(ENABLE_ESP_MDNS)
#define HAS_ESP_MDNS
#include <ESPmDNS.h>
#endif

// interface manager
#include <helpers/MultiSerialInterface.h>
MultiSerialInterface interface_manager;

// include bluetooth interface
#if defined(BLE_PIN_CODE)
  #ifdef ESP32
    // include esp32 bluetooth interface
    #include <helpers/esp32/SerialBLEInterface.h>
    SerialBLEInterface bluetooth_interface;
  #elif defined(NRF52_PLATFORM)
    // include nrf52 bluetooth interface
    #include <helpers/nrf52/SerialBLEInterface.h>
    SerialBLEInterface bluetooth_interface;
  #elif defined(RP2040_PLATFORM)
    // include rp2040 (Pico W / CYW43) bluetooth interface
    #include <helpers/rp2040/SerialBLEInterface.h>
    SerialBLEInterface bluetooth_interface;
  #else
    #error "SerialBLEInterface is not defined for this platform"
  #endif
#endif

// include wifi interface
#ifdef ENABLE_WIFI_INTERFACE
  #ifndef WIFI_SSID
    #define WIFI_SSID ""
  #endif
  #ifndef WIFI_PWD
    #define WIFI_PWD ""
  #endif
  #ifndef TCP_PORT
    #define TCP_PORT 5000
  #endif
  #ifndef WIFI_RETRY_INTERVAL
    #if defined(RP2040_PLATFORM)
      #define WIFI_RETRY_INTERVAL 30000   // each attempt blocks loop(), so retry less often
    #else
      #define WIFI_RETRY_INTERVAL 10000   // millis between reconnect attempts
    #endif
  #endif
  #ifndef WIFI_RETRY_TIMEOUT
    #define WIFI_RETRY_TIMEOUT 5000     // RP2040: cap on how long one join may block loop()
  #endif
  #if defined(ESP32) || defined(RP2040_PLATFORM)
    #include <helpers/wifi/SerialWifiInterface.h>
    SerialWifiInterface wifi_interface;
  #else
    #error "SerialWifiInterface is not defined for this platform"
  #endif
#endif

// include usb interface
#if defined(ENABLE_USB_INTERFACE)
  #include <helpers/ArduinoSerialInterface.h>
  ArduinoSerialInterface usb_serial_interface;
#endif

// include ethernet interface
#if defined(ETHERNET_ENABLED)
  #include <helpers/ethernet/EthernetInterface.h>
  ETHERNET_CLASS ethernet_interface;
#endif

// include hardware serial interface
#if defined(SERIAL_RX)
  #include <helpers/ArduinoSerialInterface.h>
  ArduinoSerialInterface hardware_serial_interface;
  HardwareSerial companion_serial(1);
#endif

// platform file system
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  #include <InternalFileSystem.h>
  #if defined(QSPIFLASH)
    #include <CustomLFS_QSPIFlash.h>
    #include <helpers/nrf52/QspiFsSplit.h>   // QSPI_FS: the file system in the first MB of the flash (QSPI_FS_1MB)
    DataStore store(InternalFS, QSPI_FS, rtc_clock);
  #else
    #if defined(EXTRAFS)
      #include <CustomLFS.h>
      CustomLFS ExtraFS(0xD4000, 0x19000, 128);
      DataStore store(InternalFS, ExtraFS, rtc_clock);
    #else
      DataStore store(InternalFS, rtc_clock);
    #endif
  #endif
#elif defined(RP2040_PLATFORM)
  #include <LittleFS.h>
  DataStore store(LittleFS, rtc_clock);
#elif defined(ESP32)
  #include <SPIFFS.h>
  DataStore store(SPIFFS, rtc_clock);
#endif

/* GLOBAL OBJECTS */
StdRNG fast_rng;
SimpleMeshTables tables;
MyMesh the_mesh(radio_driver, fast_rng, rtc_clock, tables, store);

/* END GLOBAL OBJECTS */

// nRF52 hardware watchdog (see Watchdog.h): a hang, e.g. LittleFS stuck on a damaged /adv_blobs, restarts
// the companion instead of leaving USB and Bluetooth dead. 0 leaves it off. A board that starts its own
// (Faketec, 30 s) keeps it.
#if defined(NRF52_PLATFORM)
  #include <helpers/nrf52/Watchdog.h>
  #ifndef COMPANION_WATCHDOG_SECS
    #define COMPANION_WATCHDOG_SECS 60
  #endif
#endif

#if defined(NRF52_PLATFORM) && defined(QSPIFLASH)
// A damaged file system in the QSPI flash can hang the start before Bluetooth comes up (a Wio Tracker L1
// after other firmware had used the flash; Erase Flash leaves the QSPI chip as it is). The watchdog restarts
// it, and it hangs again. A flag in .noinit RAM (kept across a watchdog or soft reset, lost at power off)
// marks the file steps of setup(); after QSPI_FS_RESCUE_HANGS resets in a row inside them the QSPI file
// system is formatted: contacts, channels and stored adverts are lost, the identity and the settings
// (internal flash) stay. Any reset inside the window counts, so three presses of RESET during a slow start
// (the one-time 2 MB -> 1 MB move) do it too: on purpose, it is also a way to clear the flash by hand.
  #ifndef QSPI_FS_RESCUE_HANGS
    #define QSPI_FS_RESCUE_HANGS 3
  #endif
  #define QSPI_GUARD_MAGIC 0x51535047UL   // "GPSQ"
struct QspiStartGuard {
  uint32_t magic;
  uint8_t busy;    // set from the QSPI start to the end of the_mesh.begin()
  uint8_t hangs;   // resets inside that window in a row
};
static QspiStartGuard _qspi_guard __attribute__((section(".noinit")));

// true: format the QSPI file system at this start
static bool qspiGuardStart() {
  bool wipe = false;
  if (_qspi_guard.magic != QSPI_GUARD_MAGIC) {   // power-up: random RAM
    _qspi_guard.magic = QSPI_GUARD_MAGIC;
    _qspi_guard.hangs = 0;
  } else if (_qspi_guard.busy) {
    if (_qspi_guard.hangs < 0xFF) _qspi_guard.hangs++;
    wipe = _qspi_guard.hangs >= QSPI_FS_RESCUE_HANGS;
  }
  if (wipe) _qspi_guard.hangs = 0;   // a new count after the format
  _qspi_guard.busy = 1;
  return wipe;
}
static void qspiGuardDone() { _qspi_guard.busy = 0; _qspi_guard.hangs = 0; }
#endif

#ifdef BLOB_GUARD_TEST
const char* g_blob_guard_test = nullptr;   // DataStore.cpp: the test result
#endif

static inline void watchdogFeed() {
#if defined(NRF52_PLATFORM)
  NrfWatchdog::feed();
#endif
}

// fatal start-up error: say so, then power off instead of spinning (a stuck CPU drains a battery
// with no protection circuit). The board starts again on reset or USB power.
void halt(const char* reason) {
  Serial.println(reason);
#ifdef DISPLAY_CLASS
  if (display.isOn() || display.begin()) {
    display.startFrame();
    display.setTextSize(1);
    display.drawTextCentered(display.width() / 2, 20, reason);
    display.drawTextCentered(display.width() / 2, 36, "Power off in 1 min");
    display.endFrame();
  }
#endif
  // a watchdog left running by a soft reset keeps counting: feed it while the message shows
  for (int i = 0; i < 600; i++) { board.loop(); watchdogFeed(); delay(100); }
  board.powerOff();
  while (1) ;
}

/* WIFI RECONNECT TRACKERS */
#ifdef ENABLE_WIFI_INTERFACE
  volatile bool wifi_needs_reconnect = false;
  unsigned long last_wifi_reconnect_attempt = 0;
  char wifi_ssid[33] = WIFI_SSID;   // replaced by stored prefs at boot, if set
  char wifi_pwd[64] = WIFI_PWD;
  bool wifi_was_connected = false;
  bool wifi_enabled = false;   // set at boot from prefs; false also when the effective SSID is blank
#endif

#if defined(DISPLAY_CLASS) && defined(EINK_REFRESH_LOOP)
static void loopDuringDisplayRefresh();
#endif

void setup() {
  watchdogFeed();   // still running after a soft reset (a watchdog, pin or power-on reset stops it); a stopped one is not fed
  Serial.begin(115200);
  board.begin();

#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.begin();
#endif

#ifdef DISPLAY_CLASS
  DisplayDriver* disp = NULL;
  if (display.begin()) {
    disp = &display;
    disp->startFrame();
  #ifdef ST7789
    disp->setTextSize(2);
  #endif
    disp->drawTextCentered(disp->width() / 2, 28, "Loading...");
    disp->endFrame();
  }
  the_mesh.setHasScreen(disp != NULL);   // headless builds and an undetected screen: no signal bars, no traces
#endif

  if (!radio_init()) { halt("Radio init failed"); }

  fast_rng.begin(radio_driver.getRngSeed());

#if defined(NRF52_PLATFORM) && defined(QSPIFLASH)
  // before the file steps: a hang there must restart the companion. A watchdog reset stops the watchdog, so
  // without this the start after the first hang would wait forever (and the QSPI guard never count to 3).
  // Every step is fed and short (a format writes two blocks; the QSPI move feeds as it goes). QSPI builds
  // only: others keep starting it after setup (a board's own, e.g. Faketec 30 s; RAK4631 Ethernet's DHCP
  // can wait 60 s in setup).
  NrfWatchdog::start(COMPANION_WATCHDOG_SECS);
#endif
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  if (!InternalFS.begin()) {
    InternalFS.format();
    if (!InternalFS.begin()) {
      MESH_DEBUG_PRINTLN("InternalFS: failed to initialize");
    }
  }
  #if defined(QSPIFLASH)
    bool qspi_ok;
    if (qspiGuardStart()) {
      MESH_DEBUG_PRINTLN("QSPI FS: the start hung %d times in a row: formatting it", QSPI_FS_RESCUE_HANGS);
    #ifdef DISPLAY_CLASS
      if (disp) {
        disp->startFrame();
        disp->setTextSize(1);
        disp->drawTextCentered(disp->width() / 2, 12, "Storage reset:");
        disp->drawTextCentered(disp->width() / 2, 28, "start kept hanging,");
        disp->drawTextCentered(disp->width() / 2, 44, "contacts erased");
        disp->endFrame();
        for (int i = 0; i < 40; i++) { watchdogFeed(); delay(100); }   // 4 s, readable before the UI starts
      }
    #endif
      qspi_ok = qspiFsWipe(watchdogFeed);
    } else {
      qspi_ok = qspiFsBegin(watchdogFeed);
    }
    if (!qspi_ok) {
      MESH_DEBUG_PRINTLN("CustomLFS_QSPIFlash: failed to initialize, falling back to InternalFS");
      store.disableSecondaryFS();
    } else {
      MESH_DEBUG_PRINTLN("CustomLFS_QSPIFlash: initialized successfully");
    }
  #elif defined(EXTRAFS)
    if (!ExtraFS.begin()) {
      MESH_DEBUG_PRINTLN("CustomLFS ExtraFS: failed to initialize, falling back to InternalFS");
      store.disableSecondaryFS();
    }
  #endif
  watchdogFeed();   // slow file steps get a full timeout each
  store.begin();
  #if defined(BLOB_GUARD_TEST) && defined(DISPLAY_CLASS)
  if (disp && g_blob_guard_test) {   // test build: the result on screen (Faketec has no USB data)
    disp->startFrame();
    disp->drawTextCentered(disp->width() / 2, 28, g_blob_guard_test);
    disp->endFrame();
    delay(10000);
  }
  #endif
  watchdogFeed();
  the_mesh.begin();
  #if defined(QSPIFLASH)
  qspiGuardDone();   // the file steps are through: Bluetooth starts next
  #endif
  watchdogFeed();
#elif defined(RP2040_PLATFORM)
  LittleFS.begin();
  store.begin();
  the_mesh.begin();
#elif defined(ESP32)
  SPIFFS.begin(true);
  store.begin();
  the_mesh.begin();
#else
  #error "need to define filesystem"
#endif

#ifdef BLE_PIN_CODE // 123456 by default
  if (the_mesh.getNodePrefs()->ble_pin == 0) {
#ifdef DISPLAY_CLASS
    if (disp != NULL && BLE_PIN_CODE == 123456) {
      StdRNG rng;
      the_mesh.setBLEPin(rng.nextInt(100000, 999999)); // random pin each session
    } else {
      the_mesh.setBLEPin(BLE_PIN_CODE); // otherwise static pin
    }
#else
    the_mesh.setBLEPin(BLE_PIN_CODE); // otherwise static pin
#endif
  } else {
    the_mesh.setBLEPin(the_mesh.getNodePrefs()->ble_pin);
  }
#else
  the_mesh.setBLEPin(0);
#endif

// add bluetooth interface
#if defined(BLE_PIN_CODE)
  char *prefix = BLE_NAME_PREFIX;
  char *ble_name = the_mesh.getNodePrefs()->node_name;
  if (the_mesh.getNodePrefs()->ble_name[0]) {
    prefix = "";
    ble_name = the_mesh.getNodePrefs()->ble_name;
  }
  bluetooth_interface.begin((const char *) prefix, ble_name, the_mesh.getBLEPin());
  interface_manager.addInterface(InterfaceType::Bluetooth, &bluetooth_interface);
#endif

// add wifi interface
#ifdef ENABLE_WIFI_INTERFACE
  // use wifi ssid and password from prefs if ssid is not empty, otherwise use the build flag defaults
  if (the_mesh.getNodePrefs()->wifi_ssid[0]) {
    strcpy(wifi_ssid, the_mesh.getNodePrefs()->wifi_ssid);
    strcpy(wifi_pwd, the_mesh.getNodePrefs()->wifi_pwd);
  }
  // only start wifi if enabled and ssid is not empty
  wifi_enabled = the_mesh.getNodePrefs()->wifi_enabled;
  if (wifi_enabled && wifi_ssid[0]) {
#if defined(ESP32)
    board.setInhibitSleep(true);   // prevent sleep when WiFi is active
    WiFi.setAutoReconnect(true);

    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info){
        if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
            WIFI_DEBUG_PRINTLN("WiFi disconnected (reason=%s). Flagging for reconnect...",
              WiFi.disconnectReasonName((wifi_err_reason_t)info.wifi_sta_disconnected.reason));
            wifi_needs_reconnect = true;
        } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
            WIFI_DEBUG_PRINTLN("WiFi connected successfully!");
            wifi_needs_reconnect = false;
        }
    });
#endif

    WIFI_DEBUG_PRINTLN("connecting to %s", wifi_ssid);

#if defined(RP2040_PLATFORM)
    // the join itself blocks inside the core (CYW43::begin busy-waits for the
    // association), so every attempt stalls the mesh loop. beginNoBlock() only skips the
    // extra DHCP wait. Give the first connect a full window, then bound the retries below.
    WiFi.beginNoBlock(wifi_ssid, wifi_pwd);
    last_wifi_reconnect_attempt = millis();   // let DHCP finish before the poll can retry
#else
    WiFi.begin(wifi_ssid, wifi_pwd);
#endif
    wifi_interface.begin(TCP_PORT);
    interface_manager.addInterface(InterfaceType::WiFi, &wifi_interface);
  } else {
    WIFI_DEBUG_PRINTLN("wifi disabled");
  }
#endif

// add usb interface
#if defined(ENABLE_USB_INTERFACE)
  usb_serial_interface.begin(Serial);
  interface_manager.addInterface(InterfaceType::USB, &usb_serial_interface);
#endif

// add ethernet interface
#if defined(ETHERNET_ENABLED)
  ethernet_interface.begin();
  interface_manager.addInterface(InterfaceType::Ethernet, &ethernet_interface);
#endif

#ifdef HAS_ESP_MDNS
  if (wifi_enabled && wifi_ssid[0]) {
    const char* nodeName = the_mesh.getNodeName();

    // "meshcore_" prefix + sanitized node name, capped at 63 chars (max DNS label length)
    char mdnsName[64];
    const size_t prefixLen = snprintf(mdnsName, sizeof(mdnsName), "meshcore_");
    size_t pos = prefixLen;
    for (size_t i = 0; nodeName[i] != '\0' && pos < sizeof(mdnsName) - 1; ++i) {
      const char c = nodeName[i];
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '_') {
        mdnsName[pos++] = c;
      }
    }
    mdnsName[pos] = '\0';

    if (!MDNS.begin(mdnsName)) {
      WIFI_DEBUG_PRINTLN("mDNS failed to start!");
    } else {
      MDNS.addService("meshcore", "tcp", TCP_PORT);
      MDNS.addServiceTxt("meshcore", "tcp", "node-name", nodeName);
      MDNS.addServiceTxt("meshcore", "tcp", "firmware-version", FIRMWARE_VERSION);
      char protocol[12];
      snprintf(protocol, sizeof(protocol), "%d", (int)FIRMWARE_VER_CODE);
      MDNS.addServiceTxt("meshcore", "tcp", "protocol-version", (const char*)protocol);
      MDNS.addServiceTxt("meshcore", "tcp", "build-date", __DATE__);
      MDNS.addServiceTxt("meshcore", "tcp", "build-time", __TIME__);
    }
  }
#endif

// add hardware serial interface
#if defined(SERIAL_RX)
  companion_serial.setPins(SERIAL_RX, SERIAL_TX);
  companion_serial.begin(115200);
  hardware_serial_interface.begin(companion_serial);
  interface_manager.addInterface(InterfaceType::HardwareSerial, &hardware_serial_interface);
#endif

  the_mesh.startInterface(interface_manager);
  sensors.begin();

#if ENV_INCLUDE_GPS == 1
  the_mesh.applyGpsPrefs();
#endif

#ifdef DISPLAY_CLASS
  ui_task.begin(disp, &sensors, the_mesh.getNodePrefs(), &interface_manager, &the_mesh, the_mesh.getBLEPin(), FIRMWARE_VERSION, FIRMWARE_BUILD_DATE);
  the_mesh.setListener(&ui_task);
#ifdef EINK_REFRESH_LOOP
  if (disp != NULL) disp->setBusyHook(loopDuringDisplayRefresh);
#endif
#endif

  board.onBootComplete();
#if defined(NRF52_PLATFORM)
  NrfWatchdog::start(COMPANION_WATCHDOG_SECS);   // after setup (QSPI builds: running since the file steps, no change)
#endif
}

// Work that must keep running even while the UI is blocked (e.g. by an e-ink refresh).
// Called from loop() and from the display busy hook, so both always run the same set.
static void loopCore() {
  watchdogFeed();
  the_mesh.loop();
  interface_manager.loop();
  sensors.loop();
}

#if defined(DISPLAY_CLASS) && defined(EINK_REFRESH_LOOP)
// Runs from inside the e-ink busy wait, so radio/BLE/sensors keep going during a panel refresh.
// Must not touch the display: UI listener callbacks only update state and schedule the next frame.
static void loopDuringDisplayRefresh() {
  static bool active = false;
  if (active) return;
  active = true;
  loopCore();
  active = false;
}
#endif

#ifdef DISPLAY_CLASS
// power save step 2 (Settings or prefs ui_ps2): radio and Bluetooth off, the display off; the UI still
// reads its buttons, and a press (or external power) wakes everything again
static bool sleep_ble_was_on = false;

static void enterDeepSleep() {
  the_mesh.setDeepSleep(true);
  radio_driver.sleepRadio();
  sleep_ble_was_on = interface_manager.isBluetoothEnabled();
  if (sleep_ble_was_on) interface_manager.disableBluetooth();
  ui_task.onDeepSleep(true);
}

static void leaveDeepSleep() {
  radio_driver.wakeRadio();
  if (sleep_ble_was_on) interface_manager.enableBluetooth();
  the_mesh.setDeepSleep(false);
  ui_task.onDeepSleep(false);
}

static void deepSleepLoop() {
  watchdogFeed();
  ui_task.loop();
  the_mesh.pollUserActivity();
  rtc_clock.tick();
  board.loop();
#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.loop();
#endif
  if (the_mesh.wakeRequested()) { leaveDeepSleep(); return; }
#if defined(ESP32) && !defined(ENABLE_WIFI_INTERFACE)
  esp_sleep_enable_timer_wakeup(50 * 1000);   // light sleep between button reads
  if (esp_light_sleep_start() != ESP_OK) delay(50);   // refused (e.g. Bluetooth controller still on)
#else
  delay(50);   // nRF52: the idle task sleeps (tickless) until the next read
#endif
}
#endif

void loop() {
#ifdef DISPLAY_CLASS
  if (the_mesh.inDeepSleep()) { deepSleepLoop(); return; }
#endif
  loopCore();
#ifdef DISPLAY_CLASS
  ui_task.loop();
  if (the_mesh.deepSleepDue()) enterDeepSleep();
#endif
  rtc_clock.tick();
  board.loop();
#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.loop();
#endif

  if (!the_mesh.hasPendingWork()) {
#if defined(NRF52_PLATFORM)
    board.sleep(0); // nrf ignores seconds param, sleeps whenever possible
#endif
  }

#ifdef ENABLE_WIFI_INTERFACE
  if (wifi_enabled) {
    // RP2040 has no WiFi event callbacks, so poll the link state instead
  #if defined(RP2040_PLATFORM)
      wifi_needs_reconnect = (WiFi.status() != WL_CONNECTED);
      if (wifi_was_connected == wifi_needs_reconnect) {   // link state changed
        wifi_was_connected = !wifi_needs_reconnect;
        if (wifi_was_connected) {
          WIFI_DEBUG_PRINTLN("connected, listening on %s:%d", WiFi.localIP().toString().c_str(), TCP_PORT);
        } else {
          WIFI_DEBUG_PRINTLN("link lost");
        }
      }
  #endif

    // Safely attempt to reconnect if flagged. On RP2040 each attempt blocks the mesh loop
    // for up to WIFI_RETRY_TIMEOUT, so retry less often and cap how long a join may stall.
    if (wifi_needs_reconnect && (millis() - last_wifi_reconnect_attempt > WIFI_RETRY_INTERVAL)) {
      WIFI_DEBUG_PRINTLN("Attempting manual WiFi reconnect to %s (status %d)...", wifi_ssid, WiFi.status());
    #if defined(RP2040_PLATFORM)
        WiFi.setTimeout(WIFI_RETRY_TIMEOUT);
        WiFi.beginNoBlock(wifi_ssid, wifi_pwd);   // no reconnect() on this platform
    #else
        WiFi.disconnect();
        WiFi.reconnect();
    #endif
      last_wifi_reconnect_attempt = millis();
    }
  }
#endif
}
