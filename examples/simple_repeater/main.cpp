#include <Arduino.h>   // needed for PlatformIO
#include <Mesh.h>

#include "MyMesh.h"

#ifdef ETHERNET_ENABLED
  #define ETHERNET_CLI_BANNER "MeshCore Repeater CLI"
  #include <helpers/nrf52/EthernetCLI.h>
#endif

StdRNG fast_rng;
SimpleMeshTables tables;

MyMesh the_mesh(board, radio_driver, *new ArduinoMillis(), fast_rng, rtc_clock, tables);

void halt() {
  while (1) ;
}

static char command[160];
#ifdef ETHERNET_ENABLED
static char ethernet_command[160];
#endif

// For power saving
unsigned long POWERSAVING_FIRSTSLEEP_SECS = 120; // The first sleep (if enabled) from boot

#if defined(PIN_USER_BTN) && defined(_SEEED_SENSECAP_SOLAR_H_)
static unsigned long userBtnDownAt = 0;
#define USER_BTN_HOLD_OFF_MILLIS 1500
#endif

// nRF52 hardware watchdog: a hang restarts the repeater. Once started it cannot be stopped and it keeps
// running through a reset (the bootloader feeds it). Together with our bootloader it also undoes an OTA
// update that hangs: the new image restarts until the bootloader puts the old one back.
#if defined(NRF52_PLATFORM) && !defined(REPEATER_WATCHDOG_SECS)
  #define REPEATER_WATCHDOG_SECS 60
#endif

#if defined(NRF52_PLATFORM)
  #include <helpers/nrf52/Watchdog.h>
  #include <helpers/nrf52/BootGuard.h>
  #include <helpers/nrf52/OtaStage.h>
  #ifdef OTA_RESCUE
    #include <helpers/nrf52/RescueSlot.h>
  #endif
  static bool boot_good = false;   // ran OTA_BOOT_GOOD_MS: the bootloader's crash count starts again
  // armed before the board, the radio and the static objects start: a new firmware that crashes that early
  // (after an update the old one wrote the deliberate-reset token for its own reset) still counts
  static void __attribute__((constructor(102))) boot_guard_early() { BootGuard::armEarly(); }
#endif

static void watchdogStart() {
#if defined(NRF52_PLATFORM)
  NrfWatchdog::start(REPEATER_WATCHDOG_SECS);
#endif
}

static void watchdogFeed() {
#if defined(NRF52_PLATFORM)
  NrfWatchdog::feed();
#endif
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  board.begin();
#if defined(NRF52_PLATFORM)
  BootGuard::arm();   // our bootloader counts crashes in a row from now on (the rescue firmware after 3)
#endif
  MyMesh::powerOffAtBoot(false);

#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.begin();
#endif

#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  // give some extra time for serial to settle so
  // boot debug messages can be seen on terminal
  delay(5000);
#endif

#ifdef DISPLAY_CLASS
  if (display.begin()) {
    display.startFrame();
    display.setCursor(0, 0);
    display.print("Please wait...");
    display.endFrame();
  }
#endif

  watchdogStart();

  if (!radio_init()) {
    MESH_DEBUG_PRINTLN("Radio init failed!");
    halt();
  }

  fast_rng.begin(radio_driver.getRngSeed());

  FILESYSTEM* fs;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  if (!InternalFS.begin()) {
    Serial.println("InternalFS mount failed, formatting");
    if (!InternalFS.format() || !InternalFS.begin()) {
      Serial.println("InternalFS format/mount failed!");
    }
  }
  fs = &InternalFS;
  #if defined(NRF52_PLATFORM)
  // a damaged one repaired, lost settings put back; 0 = battery not known (the XIAO's BAT pad is open on the
  // solar boards: it reads noise)
  MyMesh::fsCheckAtBoot(fs, sensors.batteryOnlyFromSensor() ? 0 : board.getBattMilliVolts());
  #endif
  IdentityStore store(InternalFS, "");
#elif defined(ESP32)
  if (!SPIFFS.begin(true)) {
    Serial.println("SPIFFS mount failed!");
  }
  fs = &SPIFFS;
  IdentityStore store(SPIFFS, "/identity");
#elif defined(RP2040_PLATFORM)
  if (!LittleFS.begin()) {
    Serial.println("LittleFS mount failed, formatting");
    if (!LittleFS.format() || !LittleFS.begin()) {
      Serial.println("LittleFS format/mount failed!");
    }
  }
  fs = &LittleFS;
  IdentityStore store(LittleFS, "/identity");
  store.begin();
#else
  #error "need to define filesystem"
#endif
  if (!store.load("_main", the_mesh.self_id)) {
    MESH_DEBUG_PRINTLN("Generating new keypair");
    the_mesh.self_id = radio_new_identity();   // create new random identity
    int count = 0;
    while (count < 10 && (the_mesh.self_id.pub_key[0] == 0x00 || the_mesh.self_id.pub_key[0] == 0xFF)) {  // reserved id hashes
      the_mesh.self_id = radio_new_identity(); count++;
    }
    store.save("_main", the_mesh.self_id);
  }

  Serial.print("Repeater ID: ");
  mesh::Utils::printHex(Serial, the_mesh.self_id.pub_key, PUB_KEY_SIZE); Serial.println();

  command[0] = 0;
#ifdef ETHERNET_ENABLED
  ethernet_command[0] = 0;
#endif

#if ENV_INCLUDE_BQ25798
  MyMesh::loadChargerEarly(fs);   // where the INA219 is, before the battery is read from it
#endif
  sensors.begin();
  MyMesh::powerOffAtBoot(true);

  the_mesh.begin(fs);

#ifdef DISPLAY_CLASS
  ui_task.begin(the_mesh.getNodePrefs(), FIRMWARE_BUILD_DATE, FIRMWARE_VERSION, "< Repeater >");
#endif

#ifdef ETHERNET_ENABLED
  ethernet_start_task();
#endif

  // send out initial zero hop Advertisement to the mesh
#if ENABLE_ADVERT_ON_BOOT == 1
  the_mesh.sendSelfAdvertisement(16000, false);
#endif

  board.onBootComplete();
  watchdogFeed();
}

void loop() {
  watchdogFeed();
#if defined(NRF52_PLATFORM)
  if (!boot_good && millis() > OTA_BOOT_GOOD_MS) {
    BootGuard::good();
  #ifdef OTA_RESCUE
    rescueWantErase();   // after a try from the rescue firmware: the app is the one to start again (OtaStage.h)
  #endif
    boot_good = true;
  }
#endif

  if (the_mesh.isPowerOff()) {   // battery empty (see `battsave`): only a sleep and a battery check now and then
    board.loop();
#ifdef HAS_EXTERNAL_WATCHDOG
    external_watchdog.loop();
#endif
    the_mesh.powerOffLoop();
    return;
  }

  // Handle Serial CLI
  int len = strlen(command);
  // `command` must stay NUL-terminated within its bounds. If it ever isn't,
  // strlen() above can return >= sizeof(command) and the loop below would then
  // index past the buffer, so clamp defensively.
  if (len >= (int)sizeof(command)) {
    command[0] = 0;
    len = 0;
  }
  while (Serial.available() && len < sizeof(command)-1) {
    char c = Serial.read();
    if (c != '\n') {
      command[len++] = c;
      command[len] = 0;
      Serial.print(c);
    }
    if (c == '\r') break;
  }
  if (len == sizeof(command)-1) {  // buffer full: treat as a completed line
    command[sizeof(command)-2] = '\r';  // place end-of-line marker inside the buffer
    command[sizeof(command)-1] = 0;     // keep the buffer NUL-terminated
  }

  if (len > 0 && command[len - 1] == '\r') {  // received complete line
    Serial.print('\n');
    command[len - 1] = 0;  // replace newline with C string null terminator
    char reply[164];
    reply[0] = 0;
#ifdef ETHERNET_ENABLED
    if (!ethernet_handle_command(command, reply)) {
      the_mesh.handleCommand(0, command, reply);
    }
#else
    the_mesh.handleCommand(0, command, reply);  // NOTE: there is no sender_timestamp via serial!
#endif
    if (reply[0]) {
      Serial.print("  -> "); Serial.println(reply);
    }

    command[0] = 0;  // reset command buffer
  }

  board.loop();   // let the board feed its watchdog, run periodic housekeeping

#ifdef WITH_REPEATER_BLE
  repeater_ble.loop(the_mesh);   // console / requests / OTA from the app over Bluetooth
#endif

#ifdef ETHERNET_ENABLED
  ethernet_loop_maintain();
  if (ethernet_read_line(ethernet_command, sizeof(ethernet_command))) {
    char reply[164];
    reply[0] = 0;
    if (!ethernet_handle_command(ethernet_command, reply)) {
      the_mesh.handleCommand(0, ethernet_command, reply);
    }
    ethernet_send_reply(reply);
    ethernet_command[0] = 0;
  }
#endif

#if defined(PIN_USER_BTN) && defined(_SEEED_SENSECAP_SOLAR_H_) && !defined(DISPLAY_CLASS)
  // Hold the user button to power off the SenseCAP Solar repeater.
  int btnState = digitalRead(PIN_USER_BTN);
  if (btnState == LOW) {
    if (userBtnDownAt == 0) {
      userBtnDownAt = millis();
    } else if ((unsigned long)(millis() - userBtnDownAt) >= USER_BTN_HOLD_OFF_MILLIS) {
      Serial.println("Powering off...");
      board.powerOff();  // does not return
    }
  } else {
    userBtnDownAt = 0;
  }
#endif

  the_mesh.loop();
  sensors.loop();
#ifdef DISPLAY_CLASS
  ui_task.loop();
#endif
  rtc_clock.tick();

#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.loop();
#endif
  if (the_mesh.getNodePrefs()->powersaving_enabled && !the_mesh.hasPendingWork()) {
#if defined(NRF52_PLATFORM)
    board.sleep(0); // nrf ignores seconds param, sleeps whenever possible
#else
    static bool first_sleep_ready = false;
    if (!first_sleep_ready && millis() >= POWERSAVING_FIRSTSLEEP_SECS * 1000UL) first_sleep_ready = true;
    if (first_sleep_ready) { // To check if it is time to sleep
      board.sleep(30); // Sleep. Wake up after a while or when receiving a LoRa packet
    }
#endif
  }
}
