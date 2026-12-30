#include <Arduino.h>
#include <helpers/FiniteCheck.h>
#include "CommonCLI.h"
#include "radiolib/SideFskConfig.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include "TxtDataHelpers.h"
#include "AdvertDataHelpers.h"
#include <RTClib.h>
#include "I2CHealth.h"
#include "LocalTime.h"
#if defined(NRF52_PLATFORM)
#include "nrf52/BootloaderInfo.h"
#endif

#ifndef BRIDGE_MAX_BAUD
#define BRIDGE_MAX_BAUD 115200
#endif

static bool parseLongStrict(const char* s, long& out) {
  while (*s == ' ') s++;
  if (*s == '\0') return false;
  errno = 0;
  char* end = nullptr;
  long v = strtol(s, &end, 10);
  while (*end == ' ') end++;
  if (end == s || *end != '\0' || errno == ERANGE) return false;
  out = v;
  return true;
}

static bool parseFloatStrict(const char* s, float& out) {
  while (*s == ' ') s++;
  const char* p = s;
  if (*p == '+' || *p == '-') p++;
  if (!isdigit((unsigned char)*p) && *p != '.') return false;  // rejects "nan", "inf" even under -ffast-math
  errno = 0;
  char* end = nullptr;
  float v = strtof(s, &end);
  while (*end == ' ') end++;
  if (end == s || *end != '\0' || (errno == ERANGE && (v > 1.0f || v < -1.0f)) ||
      !isFiniteFloat(v)) {
    return false;
  }
  out = v;
  return true;
}

static bool parseDoubleStrict(const char* s, double& out) {
  while (*s == ' ') s++;
  const char* p = s;
  if (*p == '+' || *p == '-') p++;
  if (!isdigit((unsigned char)*p) && *p != '.') return false;
  errno = 0;
  char* end = nullptr;
  double v = strtod(s, &end);
  while (*end == ' ') end++;
  if (end == s || *end != '\0' || (errno == ERANGE && (v > 1.0 || v < -1.0)) ||
      !isFiniteDouble(v)) {
    return false;
  }
  out = v;
  return true;
}

// strtof()/atoi() would take "abc" as 0, "nan", "0x10" or "5abc": a plain decimal number only, spaces after it
static bool isNumberText(const char* s) {
  while (*s == ' ') s++;
  if (*s == '+' || *s == '-') s++;
  int digits = 0, dots = 0;
  for (; isdigit((unsigned char)*s) || *s == '.'; s++) (*s == '.') ? dots++ : digits++;
  while (*s == ' ') s++;
  return digits > 0 && dots <= 1 && *s == 0;
}

static bool isValidName(const char *n) {
  while (*n) {
    if (*n == '[' || *n == ']' || *n == '\\' || *n == ':' || *n == ',' || *n == '?' || *n == '*') return false;
    n++;
  }
  return true;
}

// "12:30 - 4/12/2026 UTC", or the local time with its offset when tz.offset / tz.dst are set: "14:30 - 4/12/2026 UTC+2"
void CommonCLI::formatClock(char* reply) {
  uint32_t utc = getRTCClock()->getCurrentTime();
  bool dst = _prefs->tz_dst && ui::euSummerTime(utc);
  uint32_t local = ui::localTime(utc, _prefs->tz_offset, _prefs->tz_dst);
  DateTime dt = DateTime(local);
  int n = sprintf(reply, "%02d:%02d - %d/%d/%d UTC", dt.hour(), dt.minute(), dt.day(), dt.month(), dt.year());
  float off = _prefs->tz_offset + (dst ? 1 : 0);
  if (off != 0) {
    int mins = (int)lroundf(off * 60);
    int a = mins < 0 ? -mins : mins;
    if (a % 60) sprintf(&reply[n], "%c%d:%02d", mins < 0 ? '-' : '+', a / 60, a % 60);
    else sprintf(&reply[n], "%+d", mins / 60);
  }
}

void CommonCLI::loadPrefs(FILESYSTEM* fs) {
  if (fs->exists("/prefs.json")) {
#if defined(RP2040_PLATFORM)
    File file = fs->open("/prefs.json", "r");
#else
    File file = fs->open("/prefs.json");
#endif
    if (file) {
      bool ok = _prefs->loadSerial(file);   // new Serial prefs
      file.close();
      if (!ok) {
        MESH_DEBUG_PRINTLN("CommonCLI: failed to load /prefs.json");
      }
      sanitisePrefs();            // a hand-edited or old /prefs.json gets the same limits as /com_prefs
    }
  } else if (fs->exists("/com_prefs")) {
    loadPrefsInt(fs, "/com_prefs");
    if (savePrefs(fs)) {  // save to new Serial prefs
  //    fs->remove("/com_prefs");  // remove old
    }
  }
}

void CommonCLI::loadPrefsInt(FILESYSTEM* fs, const char* filename) {  // Legacy prefs loader
#if defined(RP2040_PLATFORM)
  File file = fs->open(filename, "r");
#else
  File file = fs->open(filename);
#endif
  if (file) {
    uint8_t pad[8];
    bool ok = true;
    auto readField = [&file, &ok](void* dst, size_t len) {
      if (ok) {
        auto n = file.read((uint8_t*)dst, len);
        ok = (n > 0 && (size_t)n == len);
      }
    };

    readField(&_prefs->airtime_factor, sizeof(_prefs->airtime_factor));    // 0
    readField(&_prefs->node_name, sizeof(_prefs->node_name));              // 4
    readField(pad, 4);                                                     // 36
    readField(&_prefs->node_lat, sizeof(_prefs->node_lat));                // 40
    readField(&_prefs->node_lon, sizeof(_prefs->node_lon));                // 48
    readField(&_prefs->password[0], sizeof(_prefs->password));             // 56
    readField(&_prefs->freq, sizeof(_prefs->freq));                        // 72
    readField(&_prefs->tx_power_dbm, sizeof(_prefs->tx_power_dbm));        // 76
    readField(&_prefs->disable_fwd, sizeof(_prefs->disable_fwd));          // 77
    readField(&_prefs->advert_interval, sizeof(_prefs->advert_interval));  // 78
    readField(pad, 1);                                                     // 79 : 1 byte unused (was rx_boosted_gain in v1.14.1, moved to end for upgrade compat)
    readField(&_prefs->rx_delay_base, sizeof(_prefs->rx_delay_base));      // 80
    readField(&_prefs->tx_delay_factor, sizeof(_prefs->tx_delay_factor));  // 84
    readField(&_prefs->guest_password[0], sizeof(_prefs->guest_password)); // 88
    readField(&_prefs->direct_tx_delay_factor, sizeof(_prefs->direct_tx_delay_factor)); // 104
    readField(pad, 4); // 108 : 4 bytes unused
    readField(&_prefs->sf, sizeof(_prefs->sf));                                         // 112
    readField(&_prefs->cr, sizeof(_prefs->cr));                                         // 113
    readField(&_prefs->allow_read_only, sizeof(_prefs->allow_read_only));               // 114
    readField(&_prefs->multi_acks, sizeof(_prefs->multi_acks));                         // 115
    readField(&_prefs->bw, sizeof(_prefs->bw));                                         // 116
    readField(&_prefs->agc_reset_interval, sizeof(_prefs->agc_reset_interval));         // 120
    readField(&_prefs->path_hash_mode, sizeof(_prefs->path_hash_mode));                 // 121
    readField(&_prefs->loop_detect, sizeof(_prefs->loop_detect));                       // 122
    readField(pad, 1);                                                                  // 123
    readField(&_prefs->flood_max, sizeof(_prefs->flood_max));                           // 124
    readField(&_prefs->flood_advert_interval, sizeof(_prefs->flood_advert_interval));   // 125
    readField(&_prefs->interference_threshold, sizeof(_prefs->interference_threshold)); // 126
    readField(&_prefs->bridge_enabled, sizeof(_prefs->bridge_enabled));                 // 127
    readField(&_prefs->bridge_delay, sizeof(_prefs->bridge_delay));                     // 128
    readField(&_prefs->bridge_pkt_src, sizeof(_prefs->bridge_pkt_src));                 // 130
    readField(&_prefs->bridge_baud, sizeof(_prefs->bridge_baud));                       // 131
    readField(&_prefs->bridge_channel, sizeof(_prefs->bridge_channel));                 // 135
    readField(&_prefs->bridge_secret, sizeof(_prefs->bridge_secret));                   // 136
    readField(&_prefs->powersaving_enabled, sizeof(_prefs->powersaving_enabled));       // 152
    readField(pad, 3);                                                                  // 153
    readField(&_prefs->gps_enabled, sizeof(_prefs->gps_enabled));                       // 156
    readField(&_prefs->gps_interval, sizeof(_prefs->gps_interval));                     // 157
    readField(&_prefs->advert_loc_policy, sizeof (_prefs->advert_loc_policy));          // 161
    readField(&_prefs->discovery_mod_timestamp, sizeof(_prefs->discovery_mod_timestamp)); // 162
    readField(&_prefs->adc_multiplier, sizeof(_prefs->adc_multiplier));                 // 166
    readField(_prefs->owner_info, sizeof(_prefs->owner_info));                          // 170
    readField(&_prefs->rx_boosted_gain, sizeof(_prefs->rx_boosted_gain));               // 290
    readField(&_prefs->flood_max_unscoped, sizeof(_prefs->flood_max_unscoped));         // 291
    readField(&_prefs->flood_max_advert, sizeof(_prefs->flood_max_advert));             // 292
    readField(&_prefs->radio_fem_rxgain, sizeof(_prefs->radio_fem_rxgain));             // 293
    readField(&_prefs->cad_enabled, sizeof(_prefs->cad_enabled));                       // 294
    // next: 295

    file.close();
    _prefs->node_name[sizeof(_prefs->node_name) - 1] = 0;
    _prefs->password[sizeof(_prefs->password) - 1] = 0;
    _prefs->guest_password[sizeof(_prefs->guest_password) - 1] = 0;
    _prefs->ro_password[sizeof(_prefs->ro_password) - 1] = 0;
    _prefs->bridge_secret[sizeof(_prefs->bridge_secret) - 1] = 0;
    _prefs->owner_info[sizeof(_prefs->owner_info) - 1] = 0;
    sanitisePrefs();
  }
}

void CommonCLI::sanitisePrefs() {
  _prefs->node_name[sizeof(_prefs->node_name) - 1] = 0;
  _prefs->password[sizeof(_prefs->password) - 1] = 0;
  _prefs->guest_password[sizeof(_prefs->guest_password) - 1] = 0;
  _prefs->ro_password[sizeof(_prefs->ro_password) - 1] = 0;
  _prefs->bridge_secret[sizeof(_prefs->bridge_secret) - 1] = 0;
  _prefs->owner_info[sizeof(_prefs->owner_info) - 1] = 0;

  if (!isFiniteFloat(_prefs->rx_delay_base)) _prefs->rx_delay_base = 0.0f;
  if (!isFiniteFloat(_prefs->tx_delay_factor)) _prefs->tx_delay_factor = 0.0f;
  if (!isFiniteFloat(_prefs->direct_tx_delay_factor)) _prefs->direct_tx_delay_factor = 0.0f;
  if (!isFiniteFloat(_prefs->airtime_factor)) _prefs->airtime_factor = 0.0f;
  if (!isFiniteFloat(_prefs->freq)) _prefs->freq = 0.0f;
  if (!isFiniteFloat(_prefs->bw)) _prefs->bw = 0.0f;
  if (!isFiniteFloat(_prefs->adc_multiplier)) _prefs->adc_multiplier = 0.0f;
  if (!isFiniteFloat(_prefs->tz_offset)) _prefs->tz_offset = 0.0f;
  if (!isFiniteDouble(_prefs->node_lat)) _prefs->node_lat = 0.0;
  if (!isFiniteDouble(_prefs->node_lon)) _prefs->node_lon = 0.0;

  // sanitise bad pref values
  _prefs->rx_delay_base = constrain(_prefs->rx_delay_base, 0, 20.0f);
  _prefs->tx_delay_factor = constrain(_prefs->tx_delay_factor, 0, 2.0f);
  _prefs->direct_tx_delay_factor = constrain(_prefs->direct_tx_delay_factor, 0, 2.0f);
  _prefs->airtime_factor = constrain(_prefs->airtime_factor, 0, 99.0f);
  _prefs->freq = constrain(_prefs->freq, 150.0f, 2500.0f);
  _prefs->bw = constrain(_prefs->bw, 7.8f, 500.0f);
  _prefs->tz_offset = constrain(_prefs->tz_offset, -12.0f, 14.0f);
  _prefs->node_lat = constrain(_prefs->node_lat, -90.0, 90.0);
  _prefs->node_lon = constrain(_prefs->node_lon, -180.0, 180.0);
  _prefs->sf = constrain(_prefs->sf, 5, 12);
  _prefs->cr = constrain(_prefs->cr, 5, 8);
  _prefs->tx_power_dbm = constrain(_prefs->tx_power_dbm, -9, 30);
  _prefs->multi_acks = constrain(_prefs->multi_acks, 0, 1);
  _prefs->adc_multiplier = constrain(_prefs->adc_multiplier, 0.0f, 10.0f);
  _prefs->path_hash_mode = constrain(_prefs->path_hash_mode, 0, 2);   // NOTE: mode 3 reserved for future

  // sanitise bad bridge pref values
  _prefs->bridge_enabled = constrain(_prefs->bridge_enabled, 0, 1);
  _prefs->bridge_delay = constrain(_prefs->bridge_delay, 0, 10000);
  _prefs->bridge_pkt_src = constrain(_prefs->bridge_pkt_src, 0, 1);
  _prefs->bridge_baud = constrain(_prefs->bridge_baud, 9600, BRIDGE_MAX_BAUD);
  _prefs->bridge_channel = constrain(_prefs->bridge_channel, 0, 14);

  _prefs->powersaving_enabled = constrain(_prefs->powersaving_enabled, 0, 1);

  _prefs->gps_enabled = constrain(_prefs->gps_enabled, 0, 1);
  _prefs->advert_loc_policy = constrain(_prefs->advert_loc_policy, 0, 2);

  // sanitise settings
  _prefs->rx_boosted_gain = constrain(_prefs->rx_boosted_gain, 0, 1); // boolean
  _prefs->radio_fem_rxgain = constrain(_prefs->radio_fem_rxgain, 0, 1); // boolean
  _prefs->radio_fem_txgain = constrain(_prefs->radio_fem_txgain, 0, 1); // boolean
  _prefs->cad_enabled = constrain(_prefs->cad_enabled, 0, 1); // boolean
}

bool CommonCLI::savePrefs(FILESYSTEM* fs) {
#if defined(NRF52_PLATFORM)
  // write a temp file and rename it over the old one (atomic in LittleFS), so a reset or
  // brown-out mid-save cannot leave a repeater with truncated settings
  fs->remove("/prefs.json.tmp");
  File tmp = fs->open("/prefs.json.tmp", FILE_O_WRITE);
  if (tmp) {
    bool ok = _prefs->saveSerial(tmp);
    uint32_t expected = tmp.size();
    tmp.close();
    if (ok) {
      File check = fs->open("/prefs.json.tmp", FILE_O_READ);
      ok = check && check.size() == expected;
      if (check) check.close();
    }
    if (ok && fs->rename("/prefs.json.tmp", "/prefs.json")) return true;
    fs->remove("/prefs.json.tmp");
  }
  // No room for a second copy (flash full) or the copy failed: the old file stays as it is. Rewriting it in
  // place would remove it first, and a write that then runs out of room leaves no settings at all (a restart
  // would bring the default password and radio). The caller reports the failure instead.
  if (fs->exists("/prefs.json")) return false;
#endif
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  fs->remove("/prefs.json");
  File file = fs->open("/prefs.json", FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File file = fs->open("/prefs.json", "w");
#else
  File file = fs->open("/prefs.json", "w", true);
#endif
  if (file) {
    bool success = _prefs->saveSerial(file);
    file.close();
    return success;
  }
  return false;
}

#define MIN_LOCAL_ADVERT_INTERVAL   60

void CommonCLI::savePrefs() {
  if (_prefs->advert_interval * 2 < MIN_LOCAL_ADVERT_INTERVAL) {
    _prefs->advert_interval = 0;  // turn it off, now that device has been manually configured
  }
  if (!_callbacks->savePrefsChecked()) _save_failed = true;
  _prefs->clearDirty();
}

uint8_t CommonCLI::buildAdvertData(uint8_t node_type, uint8_t* app_data) {
  if (_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
    AdvertDataBuilder builder(node_type, _prefs->node_name);
    return builder.encodeTo(app_data);
  } else if (_prefs->advert_loc_policy == ADVERT_LOC_SHARE) {
    AdvertDataBuilder builder(node_type, _prefs->node_name, _sensors->node_lat, _sensors->node_lon);
    return builder.encodeTo(app_data);
  } else {
    AdvertDataBuilder builder(node_type, _prefs->node_name, _prefs->node_lat, _prefs->node_lon);
    return builder.encodeTo(app_data);
  }
}

void CommonCLI::handleCommand(uint32_t sender_timestamp, char* command, char* reply) {
  _save_failed = false;
  handleCommandInner(sender_timestamp, command, reply);
  if (_save_failed && strncmp(reply, "Err", 3) != 0) {
    // applied, but /prefs.json was not written (flash full?): it is undone by the next restart
    strcpy(reply, "Err - set until a restart, not saved (flash full? see `fs`)");
  }
  _save_failed = false;
}

void CommonCLI::handleCommandInner(uint32_t sender_timestamp, char* command, char* reply) {
    if (command == nullptr) {
      strcpy(reply, "Unknown command");
      return;
    }
    size_t cmd_len = strlen(command);
    while (cmd_len > 0 && command[cmd_len - 1] == ' ') command[--cmd_len] = '\0';

    if (_prefs->getRadioPrefs()->handleCommand(command, sender_timestamp, reply)) {   // is a radio CLI command?
      if (_prefs->getRadioPrefs()->isDirty()) { savePrefs(); }
      return;
    }
    // hook for variant-specific CLI processing
    if (_board->handleCommand(command, sender_timestamp, reply)) {
      if (_prefs->isDirty()) { savePrefs(); }
      return;
    }

    if (strcmp(command, "poweroff") == 0 || strcmp(command, "shutdown") == 0) {
      _board->powerOff();  // doesn't return
    } else if (strcmp(command, "reboot") == 0) {
      _board->reboot();  // doesn't return
    } else if (strcmp(command, "clkreboot") == 0) {
      // Reset clock
      getRTCClock()->setCurrentTime(1715770351);  // 15 May 2024, 8:50pm
      _board->reboot();  // doesn't return
    } else if (strncmp(command, "advert.zerohop", 14) == 0 && (command[14] == 0 || command[14] == ' ')) {
      // send zerohop advert
      _callbacks->sendSelfAdvertisement(1500, false);  // longer delay, give CLI response time to be sent first
      strcpy(reply, "OK - zerohop advert sent");
    } else if (strcmp(command, "advert") == 0) {
      // send flood advert
      _callbacks->sendSelfAdvertisement(1500, true);  // longer delay, give CLI response time to be sent first
      strcpy(reply, "OK - Advert sent");
    } else if (strcmp(command, "clock sync") == 0) {
      uint32_t curr = getRTCClock()->getCurrentTime();
      if (sender_timestamp > curr) {
        uint32_t next_time = (sender_timestamp < UINT32_MAX) ? (sender_timestamp + 1) : UINT32_MAX;
        getRTCClock()->setCurrentTime(next_time);
        CommonGpsPrefs::onClockSetManually(*_sensors);
        strcpy(reply, "OK - clock set: ");
        formatClock(&reply[16]);
      } else {
        strcpy(reply, "ERR: clock cannot go backwards");
      }
    } else if (strcmp(command, "start ota") == 0) {
      if (!_board->startOTAUpdate(_prefs->node_name, reply)) {
        strcpy(reply, "Error");
      }
    } else if (strcmp(command, "clock") == 0) {
      formatClock(reply);
    } else if (strncmp(command, "time ", 5) == 0) {  // set time (to epoch seconds)
      const char* arg = &command[5];
      while (*arg == ' ') arg++;
      errno = 0;
      char* endp = nullptr;
      unsigned long secs = strtoul(arg, &endp, 10);
      while (*endp == ' ') endp++;
      if (!isdigit((unsigned char)*arg) || endp == arg || *endp != '\0' || errno == ERANGE || secs > UINT32_MAX) {
        strcpy(reply, "(ERR: invalid time)");
      } else {
        uint32_t curr = getRTCClock()->getCurrentTime();
        if ((uint32_t)secs > curr) {
          getRTCClock()->setCurrentTime((uint32_t)secs);
          CommonGpsPrefs::onClockSetManually(*_sensors);
          strcpy(reply, "OK - clock set: ");
          formatClock(&reply[16]);
        } else {
          strcpy(reply, "(ERR: clock cannot go backwards)");
        }
      }
    } else if (strcmp(command, "neighbors") == 0) {
      _callbacks->formatNeighborsReply(reply);
    } else if (strncmp(command, "neighbor.remove ", 16) == 0) {
      const char* hex = &command[16];
      uint8_t pubkey[PUB_KEY_SIZE];
      int hex_len = min((int)strlen(hex), PUB_KEY_SIZE*2);
      int pubkey_len = hex_len / 2;
      if (pubkey_len > 0 && mesh::Utils::fromHex(pubkey, pubkey_len, hex)) {
        _callbacks->removeNeighbor(pubkey, pubkey_len);
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "ERR: bad pubkey");
      }
    } else if (strncmp(command, "tempradio ", 10) == 0) {
      StrHelper::strncpy(tmp, &command[10], sizeof(tmp));
      const char *parts[5];
      int num = mesh::Utils::parseTextParts(tmp, parts, 5);
      float freq  = num > 0 ? strtof(parts[0], nullptr) : 0.0f;
      float bw    = num > 1 ? strtof(parts[1], nullptr) : 0.0f;
      int sf_in   = num > 2 ? atoi(parts[2]) : 0;   // range checked before it is narrowed (263 is not 7)
      int cr_in   = num > 3 ? atoi(parts[3]) : 0;
      uint8_t sf  = (sf_in >= 0 && sf_in <= 12) ? sf_in : 0xFF;
      uint8_t cr  = (cr_in >= 0 && cr_in <= 8) ? cr_in : 0xFF;
      int temp_timeout_mins  = num > 4 ? atoi(parts[4]) : 0;
      bool numeric = num == 5;
      for (int i = 0; i < num; i++) numeric = numeric && isNumberText(parts[i]);
      // sf 0: GFSK, bw = bit rate in kbps (cr unused), e.g. `tempradio 869.525,100,0,0,10`
      bool lora = numeric && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8 && bw >= 7.0f && bw <= 500.0f
                  && _callbacks->tempRadioSupported(freq, bw, sf, cr);
#if SIDE_FSK
      bool fsk = numeric && sf == 0 && temp_timeout_mins <= 60 && bw >= 4.8f && bw <= 250.0f
                 && _callbacks->tempRadioSupported(freq, bw, sf, cr);
#else
      const bool fsk = false;   // no GFSK in this build
#endif
      if (freq >= 150.0f && freq <= 2500.0f && (lora || fsk) && temp_timeout_mins > 0
          && temp_timeout_mins <= 28800) {   // 20 days: minutes * 60000 must fit the signed millis() compare
        _callbacks->applyTempRadioParams(freq, bw, sf, cr, temp_timeout_mins);
        sprintf(reply, "OK - temp params for %d mins", temp_timeout_mins);
      } else {
        strcpy(reply, "Error, invalid params");
      }
    } else if (strcmp(command, "password") == 0 || strncmp(command, "password ", 9) == 0) {
      // change admin password
      char pw[sizeof(_prefs->password)];
      const char* want = command[8] ? &command[9] : "";
      StrHelper::strncpy(pw, want, sizeof(pw));
      if (pw[0] == 0) {
        strcpy(reply, "Error - password cannot be empty");
      } else if (strlen(want) >= sizeof(pw)) {
        // cut to 15 bytes it would no longer match what the admin (and the app) logs in with: no reply at all then
        sprintf(reply, "Error, max %d bytes", (int)sizeof(pw) - 1);
      } else if (strcmp(pw, _prefs->guest_password) == 0 || (_prefs->ro_password[0] && strcmp(pw, _prefs->ro_password) == 0)) {
        strcpy(reply, "Error, must differ from guest and ro passwords");
      } else {
        strcpy(_prefs->password, pw);
        savePrefs();
        sprintf(reply, "password now: ");
        StrHelper::strncpy(&reply[14], _prefs->password, 157-14);   // echo back just to let admin know for sure!!
      }
    } else if (strcmp(command, "clear stats") == 0) {
      _callbacks->clearStats();
      strcpy(reply, "(OK - stats reset)");
    } else if (strncmp(command, "get ", 4) == 0) {
      handleGetCmd(sender_timestamp, command, reply);
    } else if (strncmp(command, "set ", 4) == 0) {
      handleSetCmd(sender_timestamp, command, reply);
    } else if (sender_timestamp == 0 && strcmp(command, "erase") == 0) {
      bool s = _callbacks->formatFileSystem();
      sprintf(reply, "File system erase: %s", s ? "OK" : "Err");
    } else if (strcmp(command, "ver") == 0) {
      sprintf(reply, "%s (Build: %s)", _callbacks->getFirmwareVer(), _callbacks->getBuildDate());
    } else if (strcmp(command, "board") == 0) {
      sprintf(reply, "%s", _board->getManufacturerName());
    } else if (strcmp(command, "bootloader") == 0) {
      // what INFO_UF2.TXT says, without the double reset; "ours" = our OTAFIX with the staged install
#if defined(NRF52_PLATFORM)
      formatBootloaderInfo(reply, 155);
#else
      strcpy(reply, "n/a (no UF2 bootloader)");
#endif
    } else if (strcmp(command, "i2c") == 0) {
      i2cFormatList(reply, 155);  // what was found, and what was turned off and why
    } else if (strcmp(command, "power") == 0) {
      const char* usb_state = _board->hasUsbPowerDetect()
                                  ? (_board->isUsbPowered() ? "yes" : "no")
                                  : "n/a";
      const char* solar_state = _board->hasSolarChargerDetect()
                                    ? (_board->isSolarChargerActive() ? "yes" : "no")
                                    : "n/a";
      uint16_t batt_mv = _sensors->getBatteryMilliVolts();  // an INA219 read: once
      if (batt_mv == 0 && !_sensors->batteryOnlyFromSensor()) batt_mv = _board->getBattMilliVolts();   // else the board has no battery of its own to read
      int ext = _sensors->externalPower();
      bool is_ext = ext >= 0 ? ext > 0 : _board->isExternalPowered();
      snprintf(reply, 155, "batt:%u mV usb:%s solar_chg:%s ext:%s charger:%s",
              (unsigned)batt_mv,
              usb_state,
              solar_state,
              is_ext ? "yes" : "no",
              _board->isChargerActive() ? "yes" : "no");
    } else if (strncmp(command, "sensor get ", 11) == 0) {
      const char* key = command + 11;
      const char* val = _sensors->getSettingByKey(key);
      if (val != NULL) {
        snprintf(reply, 157, "> %s", val);
      } else {
        strcpy(reply, "null");
      }
    } else if (strncmp(command, "sensor set ", 11) == 0) {
      StrHelper::strncpy(tmp, &command[11], sizeof(tmp));
      const char *parts[2];
      int num = mesh::Utils::parseTextParts(tmp, parts, 2, ' ');
      const char *key = (num > 0) ? parts[0] : "";
      const char *value = (num > 1) ? parts[1] : "null";
      if (_sensors->setSettingValue(key, value)) {
        strcpy(reply, "ok");
      } else {
        strcpy(reply, "can't find custom var");
      }
    } else if (strcmp(command, "sensor list") == 0 || strncmp(command, "sensor list ", 12) == 0) {
      char* dp = reply;
      int start = 0;
      int end = _sensors->getNumSettings();
      bool valid = true;
      if (command[11] == ' ') {
        const char* arg = command + 12;
        while (*arg == ' ') arg++;
        if (*arg != '\0') {
          long v = 0;
          if (!parseLongStrict(arg, v) || v < 0 || v > INT_MAX) {
            valid = false;
          } else {
            start = (int)v;
          }
        }
      }
      if (!valid) {
        strcpy(reply, "Error, invalid index");
      } else if (start >= end) {
        strcpy(reply, "no custom var");
      } else {
        const int reply_max = 157;    // callers pass a 160-byte buffer (minus optional 3-byte prefix)
        const int next_reserve = 16;  // room for "... next:NNN"
        sprintf(dp, "%d vars\n", end);
        dp = strchr(dp, 0);
        int i;
        for (i = start; i < end; i++) {
          const char* name = _sensors->getSettingName(i);
          const char* value = _sensors->getSettingValue(i);
          if (name == NULL) name = "?";
          if (value == NULL) value = "";
          int room = reply_max - next_reserve - (int)(dp - reply);
          int need = snprintf(NULL, 0, "%s=%s\n", name, value);
          if (need >= room && i > start) break;   // continue on the next page
          if (room > 0) {
            snprintf(dp, room, "%s=%s\n", name, value);   // a single oversized entry is truncated
            dp = strchr(dp, 0);
          }
          if (need >= room) { i++; break; }
        }
        if (i < end) {
          snprintf(dp, reply_max - (int)(dp - reply), "... next:%d", i);
        } else if (dp > reply && *(dp-1) == '\n') {
          *(dp-1) = 0; // remove last CR
        }
      }
    } else if (_prefs->getGpsPrefs()->handleCommand(command, *_sensors, reply)) {
      if (_prefs->getGpsPrefs()->isDirty()) savePrefs();
    } else if (strcmp(command, "region") == 0 || strncmp(command, "region ", 7) == 0) {
      handleRegionCmd(command, reply);
#if ENV_INCLUDE_GPS == 1
    } else if (strcmp(command, "gps setloc") == 0) {
      _prefs->node_lat = _sensors->node_lat;
      _prefs->node_lon = _sensors->node_lon;
      _prefs->getGpsPrefs()->applyGuardReference(*_sensors);
      savePrefs();
      strcpy(reply, "OK");
    } else if (strcmp(command, "gps advert") == 0 || strncmp(command, "gps advert ", 11) == 0) {
      if (command[10] == '\0') {
        switch (_prefs->advert_loc_policy) {
          case ADVERT_LOC_NONE:
            strcpy(reply, "> none");
            break;
          case ADVERT_LOC_PREFS:
            strcpy(reply, "> prefs");
            break;
          case ADVERT_LOC_SHARE:
            strcpy(reply, "> share");
            break;
          default:
            strcpy(reply, "Error, invalid policy");
        }
      } else if (strcmp(command + 11, "none") == 0) {
        _prefs->advert_loc_policy = ADVERT_LOC_NONE;
        savePrefs();
        strcpy(reply, "OK");
      } else if (strcmp(command + 11, "share") == 0) {
        _prefs->advert_loc_policy = ADVERT_LOC_SHARE;
        savePrefs();
        strcpy(reply, "OK");
      } else if (strcmp(command + 11, "prefs") == 0) {
        _prefs->advert_loc_policy = ADVERT_LOC_PREFS;
        savePrefs();
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "Error, invalid policy");
      }
#endif
    } else if (strcmp(command, "powersaving on") == 0) {
#if defined(NRF52_PLATFORM)
      _prefs->powersaving_enabled = 1;
      savePrefs();
      strcpy(reply, "on - Immediate effect");
#elif defined(ESP32) && !defined(WITH_BRIDGE)
      _prefs->powersaving_enabled = 1;
      savePrefs();
      strcpy(reply, "on - After 2 minutes");
#elif defined(WITH_BRIDGE)
      strcpy(reply, "Bridge not supported");
#else
      strcpy(reply, "Board not supported");
#endif
    } else if (strcmp(command, "powersaving off") == 0) {
      _prefs->powersaving_enabled = 0;
      savePrefs();
      strcpy(reply, "off");
    } else if (strcmp(command, "powersaving") == 0) {
      if (_prefs->powersaving_enabled) {
        strcpy(reply, "on");
      } else {
        strcpy(reply, "off");
      }
    } else if (strcmp(command, "log start") == 0) {
      _callbacks->setLoggingOn(true);
      strcpy(reply, "   logging on");
    } else if (strcmp(command, "log stop") == 0) {
      _callbacks->setLoggingOn(false);
      strcpy(reply, "   logging off");
    } else if (strcmp(command, "log erase") == 0) {
      _callbacks->eraseLogFile();
      strcpy(reply, "   log erased");
    } else if (sender_timestamp == 0 && strcmp(command, "log") == 0) {
      _callbacks->dumpLogFile();
      strcpy(reply, "   EOF");
    } else if (sender_timestamp == 0 && strncmp(command, "stats-packets", 13) == 0 && (command[13] == 0 || command[13] == ' ')) {
      _callbacks->formatPacketStatsReply(reply);
    } else if (sender_timestamp == 0 && strncmp(command, "stats-radio", 11) == 0 && (command[11] == 0 || command[11] == ' ')) {
      _callbacks->formatRadioStatsReply(reply);
    } else if (sender_timestamp == 0 && strncmp(command, "stats-core", 10) == 0 && (command[10] == 0 || command[10] == ' ')) {
      _callbacks->formatStatsReply(reply);
    } else {
      strcpy(reply, "Unknown command");
    }
}

void CommonCLI::handleSetCmd(uint32_t sender_timestamp, char* command, char* reply) {
  const char* config = &command[4];

  if (strncmp(config, "allow.read.only ", 16) == 0) {
    _prefs->allow_read_only = strcmp(&config[16], "on") == 0;
    savePrefs();
    strcpy(reply, "OK");
  } else if (strncmp(config, "flood.advert.interval ", 22) == 0) {
    long hours = 0;
    if (!parseLongStrict(&config[22], hours) || (hours > 0 && hours < 3) || hours < 0 || hours > 168) {
      strcpy(reply, "Error: interval range is 3-168 hours");
    } else {
      _prefs->flood_advert_interval = (uint8_t)hours;
      _callbacks->updateFloodAdvertTimer();
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (strncmp(config, "advert.interval ", 16) == 0) {
    long mins = 0;
    if (!parseLongStrict(&config[16], mins) || (mins > 0 && mins < MIN_LOCAL_ADVERT_INTERVAL) || mins < 0 || mins > 240) {
      sprintf(reply, "Error: interval range is %d-240 minutes", MIN_LOCAL_ADVERT_INTERVAL);
    } else {
      _prefs->advert_interval = (uint8_t)(mins / 2);
      _callbacks->updateAdvertTimer();
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (strncmp(config, "advert.loc ", 11) == 0) {
    if (strcmp(config+11, "none") == 0) {
      _prefs->advert_loc_policy = ADVERT_LOC_NONE;
      savePrefs();
      strcpy(reply, "OK");
    } else if (strcmp(config+11, "share") == 0) {
      _prefs->advert_loc_policy = ADVERT_LOC_SHARE;
      savePrefs();
      strcpy(reply, "OK");
    } else if (strcmp(config+11, "prefs") == 0) {
      _prefs->advert_loc_policy = ADVERT_LOC_PREFS;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, invalid policy");
    }
  } else if (strncmp(config, "guest.password", 14) == 0 && (config[14] == 0 || config[14] == ' ')) {
    char pw[sizeof(_prefs->guest_password)];
    const char* want = config[14] ? &config[15] : "";
    StrHelper::strncpy(pw, want, sizeof(pw));   // no value clears it
    if (strlen(want) >= sizeof(pw)) {
      sprintf(reply, "Error, max %d bytes", (int)sizeof(pw) - 1);
    } else if (pw[0] && (strcmp(pw, _prefs->password) == 0 || strcmp(pw, _prefs->ro_password) == 0)) {
      strcpy(reply, "Error, must differ from admin and ro passwords");
    } else {
      strcpy(_prefs->guest_password, pw);
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (strncmp(config, "ro.password", 11) == 0 && (config[11] == 0 || config[11] == ' ')) {
    char pw[sizeof(_prefs->ro_password)];
    const char* want = config[11] ? &config[12] : "";
    StrHelper::strncpy(pw, want, sizeof(pw));   // no value clears it
    if (strlen(want) >= sizeof(pw)) {
      sprintf(reply, "Error, max %d bytes", (int)sizeof(pw) - 1);
    } else if (pw[0] && (strcmp(pw, _prefs->password) == 0 || strcmp(pw, _prefs->guest_password) == 0)) {
      strcpy(reply, "Error, must differ from admin and guest passwords");
    } else {
      strcpy(_prefs->ro_password, pw);   // blank disables read-only logins
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (strncmp(config, "prv.key ", 8) == 0) {
    uint8_t prv_key[PRV_KEY_SIZE];
    bool success = mesh::Utils::fromHex(prv_key, PRV_KEY_SIZE, &config[8]);
    // only allow rekey if key is valid
    if (success && mesh::LocalIdentity::validatePrivateKey(prv_key)) {
      mesh::LocalIdentity new_id;
      new_id.readFrom(prv_key, PRV_KEY_SIZE);
      _callbacks->saveIdentity(new_id);
      strcpy(reply, "OK, reboot to apply! New pubkey: ");
      mesh::Utils::toHex(&reply[33], new_id.pub_key, PUB_KEY_SIZE);
    } else {
      strcpy(reply, "Error, bad key");
    }
  } else if (strncmp(config, "name ", 5) == 0) {
    if (isValidName(&config[5])) {
      StrHelper::strncpy(_prefs->node_name, &config[5], sizeof(_prefs->node_name));
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, bad chars");
    }
  } else if (strncmp(config, "repeat ", 7) == 0) {
    // only on/off (or 1/0): a typo such as "of" used to switch repeat ON on a remote node
    const char* v = &config[7];
    bool on = strcmp(v, "on") == 0 || strcmp(v, "1") == 0;
    bool off = strcmp(v, "off") == 0 || strcmp(v, "0") == 0;
    if (on || off) {
      _prefs->disable_fwd = off;
      savePrefs();
      strcpy(reply, _prefs->disable_fwd ? "OK - repeat is now OFF" : "OK - repeat is now ON");
    } else {
      strcpy(reply, "Error, use: set repeat on|off");
    }
  } else if (strncmp(config, "lat ", 4) == 0) {
    double lat = 0.0;
    if (!parseDoubleStrict(&config[4], lat) || !(lat >= -90.0 && lat <= 90.0)) {
      strcpy(reply, "Error, lat must be -90..90");
    } else {
      _prefs->node_lat = lat;
      _prefs->getGpsPrefs()->applyGuardReference(*_sensors);
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (strncmp(config, "lon ", 4) == 0) {
    double lon = 0.0;
    if (!parseDoubleStrict(&config[4], lon) || !(lon >= -180.0 && lon <= 180.0)) {
      strcpy(reply, "Error, lon must be -180..180");
    } else {
      _prefs->node_lon = lon;
      _prefs->getGpsPrefs()->applyGuardReference(*_sensors);
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (strncmp(config, "flood.max.unscoped ", 19) == 0) {
    long m = 0;
    if (parseLongStrict(&config[19], m) && m >= 0 && m <= 64) {
      _prefs->flood_max_unscoped = (uint8_t)m;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, max 64");
    }
  } else if (strncmp(config, "flood.max.advert ", 17) == 0) {
    long m = 0;
    if (parseLongStrict(&config[17], m) && m >= 0 && m <= 64) {
      _prefs->flood_max_advert = (uint8_t)m;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, max 64");
    }
  } else if (strncmp(config, "flood.max ", 10) == 0) {
    long m = 0;
    if (parseLongStrict(&config[10], m) && m >= 0 && m <= 64) {
      _prefs->flood_max = (uint8_t)m;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, max 64");
    }
  } else if (strncmp(config, "owner.info", 10) == 0 && (config[10] == 0 || config[10] == ' ')) {
    config = config[10] ? &config[11] : "";
    char *dp = _prefs->owner_info;
    while (*config && dp - _prefs->owner_info < sizeof(_prefs->owner_info)-1) {
      *dp++ = (*config == '|') ? '\n' : *config;    // translate '|' to newline chars
      config++;
    }
    *dp = 0;
    savePrefs();
    strcpy(reply, "OK");
  } else if (strncmp(config, "loop.detect ", 12) == 0) {
    config += 12;
    uint8_t mode;
    if (strcmp(config, "off") == 0) {
      mode = LOOP_DETECT_OFF;
    } else if (strcmp(config, "minimal") == 0) {
      mode = LOOP_DETECT_MINIMAL;
    } else if (strcmp(config, "moderate") == 0) {
      mode = LOOP_DETECT_MODERATE;
    } else if (strcmp(config, "strict") == 0) {
      mode = LOOP_DETECT_STRICT;
    } else {
      mode = 0xFF;
      strcpy(reply, "Error, must be: off, minimal, moderate, or strict");
    }
    if (mode != 0xFF) {
      _prefs->loop_detect = mode;
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (sender_timestamp == 0 && strncmp(config, "freq ", 5) == 0) {
    float freq = 0.0f;
    if (!parseFloatStrict(&config[5], freq) || !(freq >= 150.0f && freq <= 2500.0f)) {
      strcpy(reply, "Error, freq must be 150-2500 MHz");
    } else {
      _prefs->freq = freq;
      savePrefs();
      strcpy(reply, "OK - reboot to apply");
    }
#ifdef WITH_BRIDGE
  } else if (strncmp(config, "bridge.enabled ", 15) == 0) {
    _prefs->bridge_enabled = strcmp(&config[15], "on") == 0;
    _callbacks->setBridgeState(_prefs->bridge_enabled);
    savePrefs();
    strcpy(reply, "OK");
  } else if (strncmp(config, "bridge.delay ", 13) == 0) {
    long delay = 0;
    if (parseLongStrict(&config[13], delay) && delay >= 0 && delay <= 10000) {
      _prefs->bridge_delay = (uint16_t)delay;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: delay must be between 0-10000 ms");
    }
  } else if (strncmp(config, "bridge.source ", 14) == 0) {
    _prefs->bridge_pkt_src = strcmp(&config[14], "rx") == 0;
    savePrefs();
    strcpy(reply, "OK");
#endif
#ifdef WITH_RS232_BRIDGE
  } else if (strncmp(config, "bridge.baud ", 12) == 0) {
    long baud = 0;
    if (parseLongStrict(&config[12], baud) && baud >= 9600 && baud <= BRIDGE_MAX_BAUD) {
      _prefs->bridge_baud = (uint32_t)baud;
      _callbacks->restartBridge();
      savePrefs();
      strcpy(reply, "OK");
    } else {
      sprintf(reply, "Error: baud rate must be between 9600-%d",BRIDGE_MAX_BAUD);
    }
#endif
#ifdef WITH_ESPNOW_BRIDGE
  } else if (strncmp(config, "bridge.channel ", 15) == 0) {
    long ch = 0;
    if (parseLongStrict(&config[15], ch) && ch > 0 && ch < 15) {
      _prefs->bridge_channel = (uint8_t)ch;
      _callbacks->restartBridge();
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: channel must be between 1-14");
    }
  } else if (strncmp(config, "bridge.secret ", 14) == 0) {
    StrHelper::strncpy(_prefs->bridge_secret, &config[14], sizeof(_prefs->bridge_secret));
    _callbacks->restartBridge();
    savePrefs();
    strcpy(reply, "OK");
#endif
  } else if (strncmp(config, "tz.offset ", 10) == 0) {   // the companion's register: hours, -12..+14
    float tz = 0.0f;
    if (!parseFloatStrict(&config[10], tz) || !(tz >= -12.0f && tz <= 14.0f)) {
      strcpy(reply, "Error, must be from -12 to +14");
    } else {
      _prefs->tz_offset = tz;
      savePrefs();
      strcpy(reply, "OK");
    }
  } else if (strncmp(config, "tz.dst ", 7) == 0) {   // EU summer time: on (or eu) / off
    const char* v = &config[7];
    if (strcmp(v, "eu") == 0 || strcmp(v, "on") == 0 || strcmp(v, "1") == 0) _prefs->tz_dst = 1;
    else if (strcmp(v, "off") == 0 || strcmp(v, "0") == 0) _prefs->tz_dst = 0;
    else { strcpy(reply, "Error, use on or off"); return; }
    savePrefs();
    strcpy(reply, "OK");
  } else if (strncmp(config, "adc.multiplier ", 15) == 0) {
    float mult = 0.0f;
    if (!parseFloatStrict(&config[15], mult) || !(mult >= 0.0f && mult <= 10.0f)) {
      strcpy(reply, "Error, must be 0-10");
    } else {
      _prefs->adc_multiplier = mult;
      if (_board->setAdcMultiplier(_prefs->adc_multiplier)) {
        savePrefs();
        if (_prefs->adc_multiplier == 0.0f) {
          strcpy(reply, "OK - using default board multiplier");
        } else {
          sprintf(reply, "OK - multiplier set to %.3f", _prefs->adc_multiplier);
        }
      } else {
        _prefs->adc_multiplier = 0.0f;
        strcpy(reply, "Error: unsupported");
      }
    }
  #if defined(USE_LR2021)
  } else if (strncmp(config, "extra.sf ", 9) == 0) {
    StrHelper::strncpy(tmp, &config[9], sizeof(tmp));
    const char *parts[4];
    uint8_t sideDetSFs[4];
    int num = mesh::Utils::parseTextParts(tmp, parts, 4);
    if (num > 3) {
      sprintf(reply, "Invalid extra SF config");
    } else {
      bool ok = true;
      for (int i = 0; i < num; i++) {
        long sf_val = 0;
        if (!parseLongStrict(parts[i], sf_val) || sf_val < 5 || sf_val > 12) {
          ok = false;
          break;
        }
        sideDetSFs[i] = (uint8_t)sf_val;
      }
      sideDetSFs[num] = 0;
      if (ok && _callbacks->configSideDetectors(sideDetSFs, num, _prefs->bw)) {
        for (int i = 0; i <= num; i++) _prefs->extra_sf[i] = sideDetSFs[i];
        savePrefs();
        sprintf(reply, "OK - extra SFs set");
      } else {
        sprintf(reply, "Invalid extra SF config");
      }
    }
  #endif
  } else {
    strcpy(reply, "unknown config: ");
    StrHelper::strncpy(&reply[16], config, 155-17);
  }
}

void CommonCLI::handleGetCmd(uint32_t sender_timestamp, char* command, char* reply) {
  const char* config = &command[4];
  if (strcmp(config, "allow.read.only") == 0) {
    sprintf(reply, "> %s", _prefs->allow_read_only ? "on" : "off");
  } else if (strcmp(config, "tz.offset") == 0) {   // same format as the companion
    float q = _prefs->tz_offset * 4;
    sprintf(reply, (q == (int)q && ((int)q & 1)) ? "> %.2f" : "> %.1f", _prefs->tz_offset);
  } else if (strcmp(config, "tz.dst") == 0) {
    sprintf(reply, "> %s", _prefs->tz_dst ? "on" : "off");
  } else if (strcmp(config, "flood.advert.interval") == 0) {
    sprintf(reply, "> %d", ((uint32_t) _prefs->flood_advert_interval));
  } else if (strcmp(config, "advert.interval") == 0) {
    sprintf(reply, "> %d", ((uint32_t) _prefs->advert_interval) * 2);
  } else if (strcmp(config, "advert.loc") == 0) {
    switch (_prefs->advert_loc_policy) {
      case ADVERT_LOC_NONE:
        strcpy(reply, "> none");
        break;
      case ADVERT_LOC_PREFS:
        strcpy(reply, "> prefs");
        break;
      case ADVERT_LOC_SHARE:
        strcpy(reply, "> share");
        break;
      default:
        strcpy(reply, "Error, invalid policy");
    }
  } else if (strcmp(config, "guest.password") == 0) {
    sprintf(reply, "> %s", _prefs->guest_password);
  } else if (strcmp(config, "ro.password") == 0) {
    sprintf(reply, "> %s", _prefs->ro_password);
  } else if (sender_timestamp == 0 && strcmp(config, "prv.key") == 0) {  // from serial command line only
    uint8_t prv_key[PRV_KEY_SIZE];
    int len = _callbacks->getSelfId().writeTo(prv_key, PRV_KEY_SIZE);
    mesh::Utils::toHex(tmp, prv_key, len);
    sprintf(reply, "> %s", tmp);
  } else if (strcmp(config, "name") == 0) {
    sprintf(reply, "> %s", _prefs->node_name);
  } else if (strcmp(config, "repeat") == 0) {
    sprintf(reply, "> %s", _prefs->disable_fwd ? "off" : "on");
  } else if (strcmp(config, "lat") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(_prefs->node_lat));
  } else if (strcmp(config, "lon") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(_prefs->node_lon));
  } else if (strcmp(config, "flood.max.advert") == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->flood_max_advert);
  } else if (strcmp(config, "flood.max.unscoped") == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->flood_max_unscoped);
  } else if (strcmp(config, "flood.max") == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->flood_max);
  } else if (strcmp(config, "owner.info") == 0) {
    auto start = reply;
    *reply++ = '>';
    *reply++ = ' ';
    const char* sp = _prefs->owner_info;
    while (*sp && reply - start < 156) {
      *reply++ = (*sp == '\n') ? '|' : *sp;    // translate newline back to orig '|'
      sp++;
    }
    *reply = 0;  // set null terminator
  } else if (strcmp(config, "loop.detect") == 0) {
    if (_prefs->loop_detect == LOOP_DETECT_OFF) {
      strcpy(reply, "> off");
    } else if (_prefs->loop_detect == LOOP_DETECT_MINIMAL) {
      strcpy(reply, "> minimal");
    } else if (_prefs->loop_detect == LOOP_DETECT_MODERATE) {
      strcpy(reply, "> moderate");
    } else {
      strcpy(reply, "> strict");
    }
  } else if (strcmp(config, "public.key") == 0) {
    strcpy(reply, "> ");
    mesh::Utils::toHex(&reply[2], _callbacks->getSelfId().pub_key, PUB_KEY_SIZE);
  } else if (strcmp(config, "role") == 0) {
    sprintf(reply, "> %s", _callbacks->getRole());
  } else if (strcmp(config, "bridge.type") == 0) {
    sprintf(reply, "> %s",
#ifdef WITH_RS232_BRIDGE
            "rs232"
#elif WITH_ESPNOW_BRIDGE
            "espnow"
#else
            "none"
#endif
    );
#ifdef WITH_BRIDGE
  } else if (strcmp(config, "bridge.enabled") == 0) {
    sprintf(reply, "> %s", _prefs->bridge_enabled ? "on" : "off");
  } else if (strcmp(config, "bridge.delay") == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->bridge_delay);
  } else if (strcmp(config, "bridge.source") == 0) {
    sprintf(reply, "> %s", _prefs->bridge_pkt_src ? "logRx" : "logTx");
#endif
#ifdef WITH_RS232_BRIDGE
  } else if (strcmp(config, "bridge.baud") == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->bridge_baud);
#endif
#ifdef WITH_ESPNOW_BRIDGE
  } else if (strcmp(config, "bridge.channel") == 0) {
    sprintf(reply, "> %d", (uint32_t)_prefs->bridge_channel);
  } else if (strcmp(config, "bridge.secret") == 0) {
    sprintf(reply, "> %s", _prefs->bridge_secret);
#endif
  } else if (strcmp(config, "bootloader.ver") == 0) {
  #ifdef NRF52_PLATFORM
      char ver[32];
      if (_board->getBootloaderVersion(ver, sizeof(ver))) {
          sprintf(reply, "> %s", ver);
      } else {
          strcpy(reply, "> unknown");
      }
  #else
      strcpy(reply, "Error: unsupported");
  #endif
  } else if (strcmp(config, "adc.multiplier") == 0) {
    float adc_mult = _board->getAdcMultiplier();
    if (adc_mult == 0.0f) {
      strcpy(reply, "Error: unsupported");
    } else {
      sprintf(reply, "> %.3f", adc_mult);
    }
  // Power management commands
  } else if (strcmp(config, "pwrmgt.support") == 0) {
#ifdef NRF52_POWER_MANAGEMENT
    strcpy(reply, "> supported");
#else
    strcpy(reply, "> unsupported");
#endif
  } else if (strcmp(config, "pwrmgt.source") == 0) {
#ifdef NRF52_POWER_MANAGEMENT
    strcpy(reply, _board->isExternalPowered() ? "> external" : "> battery");
#else
    strcpy(reply, "ERROR: Power management not supported");
#endif
  } else if (strcmp(config, "pwrmgt.bootreason") == 0) {
    sprintf(reply, "> Reset: %s; Shutdown: %s",
      _board->getResetReasonString(_board->getResetReason()),
      _board->getShutdownReasonString(_board->getShutdownReason()));
  } else if (strcmp(config, "pwrmgt.bootmv") == 0) {
#ifdef NRF52_POWER_MANAGEMENT
    sprintf(reply, "> %u mV", _board->getBootVoltage());
#else
    strcpy(reply, "ERROR: Power management not supported");
#endif
  #if defined(USE_LR2021)
  } else if (strcmp(config, "extra.sf") == 0) {
    char* tmp = reply;
    for (int i = 0; i < 3 && _prefs->extra_sf[i] != 0; i++) {
      tmp += sprintf(tmp, "%s%d", (i == 0) ? "" : ",", _prefs->extra_sf[i]);
    }
    if (tmp == reply) {
      sprintf(reply, "No extra SF configured");
    }
  #endif
  } else {
    snprintf(reply, 155, "??: %s", config);
  }
}

static char* skipSpaces(char* s) {
  while (*s == ' ') s++;
  return s;
}

static void rtrimSpaces(char* s) {
  char* e = s + strlen(s);
  while (e > s && e[-1] == ' ') *--e = '\0';
}

static char* takeToken(char** cursor) {
  char* p = skipSpaces(*cursor);
  if (*p == '\0') { *cursor = p; return nullptr; }
  char* tok = p;
  while (*p && *p != ' ') p++;
  if (*p) *p++ = '\0';
  *cursor = p;
  return tok;
}

static char* splitNameJump(char* tok) {
  for (char* q = tok; *q; q++) {
    if (*q == '|' || *q == ',') {
      *q = '\0';
      char* jump = skipSpaces(q + 1);
      rtrimSpaces(jump);
      return jump;
    }
  }
  return nullptr;
}

static bool processRegionDefSegment(RegionMap* map, char* tok, RegionEntry** cursor, char* reply) {
  char* jump = splitNameJump(tok);
  char* name = skipSpaces(tok);
  if (*name == '\0') { snprintf(reply, 155, "Err - empty name"); return false; }
  if (jump && *jump == '\0') { snprintf(reply, 155, "Err - empty jump"); return false; }

  RegionEntry* r = map->putRegion(name, (*cursor)->id);
  if (r == NULL) { snprintf(reply, 155, "Err - put failed: %s", name); return false; }
  r->flags = 0;

  if (jump) {
    RegionEntry* j = map->findByNamePrefix(jump);
    if (j == NULL) { snprintf(reply, 155, "Err - unknown jump: %s", jump); return false; }
    *cursor = j;
  } else {
    *cursor = r;
  }
  return true;
}

void CommonCLI::handleRegionCmd(char* command, char* reply) {
  reply[0] = 0;

  // `region def`: must run before parseTextParts mutates the buffer
  char* cmd = skipSpaces(command);
  if (strncmp(cmd, "region def", 10) == 0 && (cmd[10] == ' ' || cmd[10] == '\0')) {
    char* payload = skipSpaces(cmd + 10);
    rtrimSpaces(payload);
    if (*payload == '\0') { snprintf(reply, 155, "Err - empty def"); return; }

    RegionEntry* cursor = &_region_map->getWildcard();
    for (char* tok; (tok = takeToken(&payload)) != nullptr; ) {
      if (!processRegionDefSegment(_region_map, tok, &cursor, reply)) return;
    }
    _region_map->exportTo(reply, 155);
    return;
  }

  const char* parts[4];
  int n = mesh::Utils::parseTextParts(command, parts, 4, ' ');
  if (n == 1) {
    _region_map->exportTo(reply, 155);
  } else if (n >= 2 && strcmp(parts[1], "load") == 0) {
    _callbacks->startRegionsLoad();
  } else if (n >= 2 && strcmp(parts[1], "save") == 0) {
    _prefs->discovery_mod_timestamp = getRTCClock()->getCurrentTime();   // this node is now 'modified' (for discovery info)
    savePrefs();
    bool success = _callbacks->saveRegions();
    strcpy(reply, success ? "OK" : "Err - save failed");
  } else if (n >= 3 && strcmp(parts[1], "allowf") == 0) {
    auto region = _region_map->findByNamePrefix(parts[2]);
    if (region) {
      region->flags &= ~REGION_DENY_FLOOD;
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n >= 3 && strcmp(parts[1], "denyf") == 0) {
    auto region = _region_map->findByNamePrefix(parts[2]);
    if (region) {
      region->flags |= REGION_DENY_FLOOD;
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n >= 3 && strcmp(parts[1], "get") == 0) {
    auto region = _region_map->findByNamePrefix(parts[2]);
    if (region) {
      auto parent = _region_map->findById(region->parent);
      if (parent && parent->id != 0) {
        sprintf(reply, " %s (%s) %s", region->name, parent->name, (region->flags & REGION_DENY_FLOOD) ? "" : "F");
      } else {
        sprintf(reply, " %s %s", region->name, (region->flags & REGION_DENY_FLOOD) ? "" : "F");
      }
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n >= 3 && strcmp(parts[1], "home") == 0) {
    auto home = _region_map->findByNamePrefix(parts[2]);
    if (home) {
      _region_map->setHomeRegion(home);
      sprintf(reply, " home is now %s", home->name);
    } else {
      strcpy(reply, "Err - unknown region");
    }
  } else if (n == 2 && strcmp(parts[1], "home") == 0) {
    auto home = _region_map->getHomeRegion();
    sprintf(reply, " home is %s", home ? home->name : "*");
  } else if (n >= 3 && strcmp(parts[1], "default") == 0) {
    if (strcmp(parts[2], "<null>") == 0) {
      _region_map->setDefaultRegion(NULL);
      _callbacks->onDefaultRegionChanged(NULL);
      _callbacks->saveRegions();  // persist in one atomic step
      sprintf(reply, " default scope is now <null>");
    } else {
      auto def = _region_map->findByNamePrefix(parts[2]);
      if (def == NULL) {
        def = _region_map->putRegion(parts[2], 0);  // auto-create the default region
      }
      if (def) {
        def->flags = 0;   // make sure allow flood enabled
        _region_map->setDefaultRegion(def);
        _callbacks->onDefaultRegionChanged(def);
        _callbacks->saveRegions();  // persist in one atomic step
        sprintf(reply, " default scope is now %s", def->name);
      } else {
        strcpy(reply, "Err - region table full");
      }
    }
  } else if (n == 2 && strcmp(parts[1], "default") == 0) {
    auto def = _region_map->getDefaultRegion();
    sprintf(reply, " default scope is %s", def ? def->name : "<null>");
  } else if (n >= 3 && strcmp(parts[1], "put") == 0) {
    auto parent = n >= 4 ? _region_map->findByNamePrefix(parts[3]) : &(_region_map->getWildcard());
    if (parent == NULL) {
      strcpy(reply, "Err - unknown parent");
    } else {
      auto region = _region_map->putRegion(parts[2], parent->id);
      if (region == NULL) {
        strcpy(reply, "Err - unable to put");
      } else {
        region->flags = 0;   // New default: enable flood
        strcpy(reply, "OK - (flood allowed)");
      }
    }
  } else if (n >= 3 && strcmp(parts[1], "remove") == 0) {
    auto region = _region_map->findByName(parts[2]);
    if (region) {
      if (_region_map->removeRegion(*region)) {
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "Err - not empty");
      }
    } else {
      strcpy(reply, "Err - not found");
    }
  } else if (n >= 3 && strcmp(parts[1], "list") == 0) {
    uint8_t mask = 0;
    bool invert = false;
    
    if (strcmp(parts[2], "allowed") == 0) {
      mask = REGION_DENY_FLOOD;
      invert = false;  // list regions that DON'T have DENY flag
    } else if (strcmp(parts[2], "denied") == 0) {
      mask = REGION_DENY_FLOOD;
      invert = true;   // list regions that DO have DENY flag
    } else {
      strcpy(reply, "Err - use 'allowed' or 'denied'");
      return;
    }
    
    int len = _region_map->exportNamesTo(reply, 155, mask, invert);
    if (len == 0) {
      strcpy(reply, "-none-");
    }
  } else {
    strcpy(reply, "Err - ??");
  }
}
