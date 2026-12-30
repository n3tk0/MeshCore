#pragma once
// Phone location characteristic shared by the BLE transports (nRF52, ESP32) and the companion.
//
// Service 6d630100-5048-4f4e-454c-4f4341544e31, characteristic ...0101 (read + write, encrypted, MITM).
// Write (15 bytes, little endian):
//   [0] version = 1
//   [1..4] lat   int32, degrees * 1e6
//   [5..8] lon   int32, degrees * 1e6
//   [9..10] alt  int16, metres
//   [11..12] acc uint16, metres (horizontal accuracy)
//   [13..14] age uint16, seconds since the phone took the fix
// Read (8 bytes): [0] version = 1, [1] state (PHONE_LOC_*), [2..3] age of the last accepted phone fix
//   in seconds (0xFFFF none), [4..7] reserved 0.
#define PHONE_LOC_SERVICE_UUID  "6d630100-5048-4f4e-454c-4f4341544e31"
#define PHONE_LOC_CHAR_UUID     "6d630101-5048-4f4e-454c-4f4341544e31"
#define PHONE_LOC_WRITE_LEN     15
#define PHONE_LOC_STATUS_LEN    8

#define PHONE_LOC_NONE       0   // nothing received since boot
#define PHONE_LOC_USED       1   // the phone's fix is our position
#define PHONE_LOC_OWN_GPS    2   // our own GPS has a fix: the phone's is ignored
#define PHONE_LOC_REJECTED   3   // the last write was not valid (version, range)
