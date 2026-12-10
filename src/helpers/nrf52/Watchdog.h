#pragma once

// nRF52 hardware watchdog shared by the companion and repeater main loops. A hang (LittleFS stuck on a
// damaged file, an I2C driver waiting forever) restarts the node instead of leaving it dead until someone
// presses reset (upstream MeshCore #3962; idea from Dutch-MeshCore 012b8af5).
//
// It counts while the CPU sleeps too (SLEEP_Run), so a task blocked forever is caught as well; the main
// loops therefore feed it on every pass, and every pass is far shorter than the timeout. Once started it
// cannot be stopped and it keeps running through a soft reset: our OTAFIX bootloader and NRF52OtaTarget
// feed it. A board may have started it already (Faketec, 30 s): then start() changes nothing and feed()
// reloads every request register that board enabled.

#if defined(NRF52_PLATFORM)
#include <Arduino.h>

namespace NrfWatchdog {
  inline bool running() { return (NRF_WDT->RUNSTATUS & WDT_RUNSTATUS_RUNSTATUS_Msk) != 0; }

  inline void start(uint32_t secs) {
    if (secs == 0 || running()) return;
    NRF_WDT->CONFIG = (WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos) | (WDT_CONFIG_HALT_Pause << WDT_CONFIG_HALT_Pos);
    NRF_WDT->CRV = secs * 32768UL - 1;
    NRF_WDT->RREN = WDT_RREN_RR0_Msk;
    NRF_WDT->TASKS_START = 1;
  }

  inline void feed() {
    if (!running()) return;
    for (uint32_t r = 0; r < 8; r++) {
      if (NRF_WDT->RREN & (1UL << r)) NRF_WDT->RR[r] = WDT_RR_RR_Reload;
    }
  }
}
#endif
