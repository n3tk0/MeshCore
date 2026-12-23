#include "CommonRadioPrefs.h"
#include <helpers/FiniteCheck.h>
#include "TxtDataHelpers.h"
#include "Utils.h"
#include "target.h"
#include "radiolib/RxDutyCycle.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace {

// strtof() and atof() also read "nan" and "inf". A NaN cannot be refused by a
// range check: no ordered comparison is true for it, and under -ffast-math,
// which nRF52 builds use, the compiler may assume it never occurs and fold any
// test on the parsed value away. So the text is checked before it is parsed:
// after optional white space and sign, a number starts with a digit or a '.'.
bool looksLikeANumber(const char* s) {
  while (isspace((unsigned char)*s)) s++;
  if (*s == '+' || *s == '-') s++;
  return isdigit((unsigned char)*s) || *s == '.';
}

bool parseFloatStrict(const char* s, float& out) {
  if (!looksLikeANumber(s)) return false;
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

bool parseLongStrict(const char* s, long& out) {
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

bool parseOnOffStrict(const char* s, bool& out) {
  while (*s == ' ') s++;
  size_t len = 0;
  if (strncmp(s, "on", 2) == 0) {
    out = true;
    len = 2;
  } else if (strncmp(s, "off", 3) == 0) {
    out = false;
    len = 3;
  } else {
    return false;
  }
  s += len;
  while (*s == ' ') s++;
  return *s == '\0';
}

#ifndef NO_RX_POWERSAVE
// "<level>, listen 41.5% (rx 46 ms, sleep 65 ms)" for the live radio settings
void formatRxPowerSave(char* dest, uint8_t level) {
  if (level == RXPS_LEVEL_OFF) {
    strcpy(dest, "off");
    return;
  }
  RxDutyTiming t;
  RxDutyResult r = radio_driver.getRxPowerSaveTiming(&t);
  if (r == RXPS_OK) {
    sprintf(dest, "%d, listen %d.%d%% (rx %u ms, sleep %u ms)", (int)level,
            (int)(t.listen_permille / 10), (int)(t.listen_permille % 10),
            (unsigned)((t.rx_us + 500) / 1000), (unsigned)((t.sleep_us + 500) / 1000));
  } else {
    sprintf(dest, "%d, inactive: preamble too short at these radio settings", (int)level);
  }
}

#endif

}  // namespace

bool CommonRadioPrefs::getByKey(const char* key, char* value, size_t max_len) {
  if (strcmp(key, "fem_rxgain") == 0) {
    snprintf(value, max_len, "%d", (uint32_t)getFEMRxGain());
    return true;
  }
  if (strcmp(key, "fem_txgain") == 0) {
    snprintf(value, max_len, "%d", (uint32_t)getFEMTxGain());
    return true;
  }
  return false;
}
bool CommonRadioPrefs::setByKey(const char* key, const char* value) {
  long v = 0;
  if (strcmp(key, "fem_rxgain") == 0) {
    if (!parseLongStrict(value, v) || v < 0 || v > 255) return false;
    setFEMRxGain((uint8_t)v);
    markDirty();
    return true;
  }
  if (strcmp(key, "fem_txgain") == 0) {
    if (!parseLongStrict(value, v) || v < 0 || v > 255) return false;
    setFEMTxGain((uint8_t)v);
    markDirty();
    return true;
  }
  return false;
}

bool CommonRadioPrefs::handleCommand(const char* command, uint32_t sender_timestamp, char* reply) {
  if (strcmp(command, "get radio") == 0) {
    char freq[16], bw[16];
    strcpy(freq, StrHelper::ftoa(getFreq()));
    strcpy(bw, StrHelper::ftoa3(getBandwidth()));
    sprintf(reply, "> %s,%s,%d,%d", freq, bw, (uint32_t)getSpreadFactor(), (uint32_t)getCodingRate());
    return true;
  }
  if (strncmp(command, "set radio ", 10) == 0) {
    char tmp[132];
    strncpy(tmp, &command[10], sizeof(tmp) - 1);   // BLE/serial commands can be longer than tmp
    tmp[sizeof(tmp) - 1] = 0;
    const char *parts[4];
    int num = mesh::Utils::parseTextParts(tmp, parts, 4);
    float freq = 0.0f, bw = 0.0f;
    long sf_l = 0, cr_l = 0;
    if (num == 4 &&
        parseFloatStrict(parts[0], freq) && parseFloatStrict(parts[1], bw) &&
        parseLongStrict(parts[2], sf_l) && parseLongStrict(parts[3], cr_l) &&
        freq >= 150.0f && freq <= 2500.0f && sf_l >= 5 && sf_l <= 12 &&
        cr_l >= 5 && cr_l <= 8 && bw >= 7.8f && bw <= 500.0f) {
      setSpreadFactor((uint8_t)sf_l);
      setCodingRate((uint8_t)cr_l);
      setFreq(freq);
      setBandwidth(bw);
      strcpy(reply, "OK - reboot to apply");
    } else {
      strcpy(reply, "Error, invalid radio params");
    }
    return true;
  }

  if (strcmp(command, "get freq") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getFreq()));
    return true;
  }

  if (strcmp(command, "get af") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getAirtimeFactor()));
    return true;
  }
  if (strncmp(command, "set af ", 7) == 0) {
    float af = 0.0f;
    if (!parseFloatStrict(&command[7], af) || !(af >= 0.0f && af <= 9.0f)) {
      strcpy(reply, "ERROR: af must be 0-9");
    } else {
      setAirtimeFactor(af);
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get dutycycle") == 0) {
    float dc = 100.0f / (getAirtimeFactor() + 1.0f);
    int dc_int = (int)dc;
    int dc_frac = (int)((dc - dc_int) * 10.0f + 0.5f);
    sprintf(reply, "> %d.%d%%", dc_int, dc_frac);
    return true;
  }
  if (strncmp(command, "set dutycycle ", 14) == 0) {
    float dc = 0.0f;
    if (!parseFloatStrict(&command[14], dc) || !(dc >= 1.0f && dc <= 100.0f)) {
      strcpy(reply, "ERROR: dutycycle must be 1-100");
    } else {
      setAirtimeFactor((100.0f / dc) - 1.0f);
      float actual = 100.0f / (getAirtimeFactor() + 1.0f);
      int a_int = (int)actual;
      int a_frac = (int)((actual - a_int) * 10.0f + 0.5f);
      sprintf(reply, "OK - %d.%d%%", a_int, a_frac);
    }
    return true;
  }

  if (strcmp(command, "get int.thresh") == 0) {
    sprintf(reply, "> %d", (uint32_t) getIntThresh());
    return true;
  }
  if (strncmp(command, "set int.thresh ", 15) == 0) {
    long t = 0;
    if (!parseLongStrict(&command[15], t) || t < 0 || t > 255) {
      strcpy(reply, "Error, must be 0-255");
    } else {
      setIntThresh((uint8_t)t);
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get cad") == 0) {
    sprintf(reply, "> %s", isCadEnabled() ? "on" : "off");
    return true;
  }
  if (strncmp(command, "set cad ", 8) == 0) {
    bool enabled = false;
    if (!parseOnOffStrict(&command[8], enabled)) {
      strcpy(reply, "Error, must be on or off");
    } else {
      setCadEnabled(enabled);
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get radio.rxgain") == 0) {
    sprintf(reply, "> %s", getRxGain() != 0 ? "on" : "off");
    return true;
  }
  if (strncmp(command, "set radio.rxgain ", 17) == 0) {
    bool enabled = false;
    if (!parseOnOffStrict(&command[17], enabled)) {
      strcpy(reply, "Error, must be on or off");
    } else {
      setRxGain(enabled);
      if (radio_driver.setRxBoostedGainMode(enabled)) {
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "Error: unsupported");
      }
    }
    return true;
  }

#ifndef NO_RX_POWERSAVE
  if (strcmp(command, "get radio.rxps") == 0) {
    if (!hasRxPowerSave() || !radio_driver.supportsRxPowerSave()) {
      strcpy(reply, "> unsupported");
    } else {
      strcpy(reply, "> ");
      formatRxPowerSave(&reply[2], getRxPowerSave());
    }
    return true;
  }
  if (strncmp(command, "set radio.rxps ", 15) == 0) {
    uint8_t level;
    if (!parseRxDutyLevel(&command[15], &level)) {
      strcpy(reply, "Error, must be off or 1-3");
    } else if (!hasRxPowerSave() || !radio_driver.supportsRxPowerSave()) {   // same check as get
      strcpy(reply, "Error: unsupported");
    } else {
      setRxPowerSave(level);
      radio_driver.setRxPowerSave(level);
      strcpy(reply, "OK - ");
      formatRxPowerSave(&reply[5], level);
    }
    return true;
  }

#endif
  if (strncmp(command, "get tx", 6) == 0 && (command[6] == 0 || command[6] == ' ')) {
    sprintf(reply, "> %d", (int32_t) getTxPower());
    return true;
  }
  if (strncmp(command, "set tx ", 7) == 0) {
    long dbm = 0;   // checked as long: 200 would wrap to -56 in an int8_t
    if (!parseLongStrict(&command[7], dbm) || dbm < -9 || dbm > 30) {
      strcpy(reply, "Error, tx must be -9..30 dBm");
    } else {
      setTxPower((int8_t)dbm);
      radio_driver.setTxPower(getTxPower());
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get rxdelay") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getRxDelay()));
    return true;
  }
  if (strncmp(command, "set rxdelay ", 12) == 0) {
    float db = 0.0f;
    if (!parseFloatStrict(&command[12], db) || !(db >= 0.0f && db <= 20.0f)) {
      strcpy(reply, "Error, must be 0-20");
    } else {
      setRxDelay(db);
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get agc.reset.interval") == 0) {
    sprintf(reply, "> %d", (uint32_t) getAgcResetInt());
    return true;
  }
  if (strncmp(command, "set agc.reset.interval ", 23) == 0) {
    long secs = 0;
    if (!parseLongStrict(&command[23], secs) || secs < 0) {
      strcpy(reply, "Error, invalid interval");
    } else {
      secs = constrain(secs, 0L, 255L * 4);
      setAgcResetInt((uint16_t) secs);
      sprintf(reply, "OK - interval rounded to %d", (uint32_t) getAgcResetInt());
    }
    return true;
  }

  if (strcmp(command, "get path.hash.mode") == 0) {
    sprintf(reply, "> %d", (uint32_t)getHashMode());
    return true;
  }
  if (strncmp(command, "set path.hash.mode ", 19) == 0) {
    long mode = 0;
    if (!parseLongStrict(command + 19, mode) || mode < 0 || mode >= 3) {
      strcpy(reply, "Error, must be 0,1, or 2");
    } else {
      setHashMode((uint8_t)mode);
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get multi.acks") == 0) {
    sprintf(reply, "> %d", (uint32_t) getMultiAcks());
    return true;
  }
  if (strncmp(command, "set multi.acks ", 15) == 0) {
    long acks = 0;
    if (!parseLongStrict(&command[15], acks) || acks < 0 || acks > 1) {
      strcpy(reply, "Error, must be 0 or 1");
    } else {
      setMultiAcks((uint8_t)acks);
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get txdelay") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getFloodTxDelay()));
    return true;
  }
  if (strncmp(command, "set txdelay ", 12) == 0) {
    float f = 0.0f;
    if (!parseFloatStrict(&command[12], f) || !(f >= 0.0f && f <= 2.0f)) {
      strcpy(reply, "Error, must be 0-2");
    } else {
      setFloodTxDelay(f);
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get direct.txdelay") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getDirectTxDelay()));
    return true;
  }
  if (strncmp(command, "set direct.txdelay ", 19) == 0) {
    float f = 0.0f;
    if (!parseFloatStrict(&command[19], f) || !(f >= 0.0f && f <= 2.0f)) {
      strcpy(reply, "Error, must be 0-2");
    } else {
      setDirectTxDelay(f);
      strcpy(reply, "OK");
    }
    return true;
  }

  return false; // not handled
}
