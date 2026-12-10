#pragma once

// SIDE_FSK: 1 = built in. On by default only where LoRa OTA runs (nRF52, ESP32); -D SIDE_FSK=0 leaves it out
// (boards with full flash): the radio then refuses sf 0 and the app stays on LoRa.
#ifndef SIDE_FSK
  #if !defined(NO_LORA_OTA) && (defined(NRF52_PLATFORM) || defined(ESP32))
    #define SIDE_FSK 1
  #else
    #define SIDE_FSK 0
  #endif
#endif
