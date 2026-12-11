#pragma once

// The crash counter our bootloader (mcota3) keeps in GPREGRET2 (see OtaStage.h): after OTA_BOOT_CRASHES
// crashes in a row it starts the rescue firmware, where there is one. The firmware "arms" it at start and
// says when it has run well; before a reset it means to do, it writes OTA_BOOT_DELIBERATE (mcota4 then arms
// the new image itself; mcota3 ignores the value). Without our bootloader nothing reads it.
// Defined in NRF52Board.cpp.

#include <stdint.h>

namespace BootGuard {
  uint8_t atStart();     // GPREGRET2 as it was at start (before anything cleared it)
  uint8_t crashes();     // crashes in a row before this start (0 when it was not armed)
  void arm();            // at start: armed, the count kept
  void armEarly();       // the same from a constructor (constructor(102)): a crash in setup() counts too
  bool armed();          // this firmware armed it
  void good();           // the firmware ran well (OTA_BOOT_GOOD_MS): the counter is off (disarmed) until the next start
  void deliberate();     // before a reset the firmware means to do (also into a DFU: the bootloader clears it there)
  void tryMain();        // rescue firmware: start the app once more at the next reset
  void rescueNow();      // start the rescue firmware at the next reset
}
