# Phone position for companions without GPS

Our Android app (MeshCore Сервиз) can send the phone's position to a companion that has no GPS, has
its GPS switched off, or has no fix. Settings > "Phone position for the companion": a switch for
automatic sending every 2, 5 or 15 minutes (foreground service with a notification) and a "Send now"
button.

## How it travels

The position goes to a GATT characteristic of its own, not through the UART service the messaging
app uses, so no frame appears in that app's stream:

- service `6d630100-5048-4f4e-454c-4f4341544e31` (nRF52; on ESP32 the characteristic sits in the UART
  service), characteristic `6d630101-5048-4f4e-454c-4f4341544e31`, read + write, encrypted with MITM
  (the phone must be paired with the companion's PIN).
- write, 15 bytes little endian: version 1, lat int32 (deg x 1e6), lon int32, alt int16 (m),
  accuracy uint16 (m), age uint16 (s). See `src/helpers/PhoneLocation.h`.
- read, 8 bytes: version 1, state (0 none, 1 used, 2 own GPS has a fix, 3 rejected), age of the last
  accepted fix in seconds (0xFFFF none), count of writes handled (mod 256). A write is handled in the
  main loop after its reply, so the app reads the count before writing and again until it changes.

When the messaging app runs on the same phone, Android carries the write over that app's Bluetooth
link. From another device, nRF52 companions accept a second link (`BLE_MAX_LINKS`, default 2; falls
back to 1 when the SoftDevice RAM does not fit). The second link is dropped 20 s after its last
location write. If the second link sends a UART frame while the first never did (a phone's idle
background reconnect), the two swap. While one link is up the companion advertises once a second so
the second can connect.

## What the companion does with it

- It becomes our position (adverts, self info, the UI's distances) unless our own GPS has a fix.
  Telemetry carries a position only from a GPS, as before. A place set by hand in the messaging app
  (CMD_SET_ADVERT_LATLON) replaces it until the next phone write.
- Flash is written only after moving more than 100 m, or 30 minutes after the last write when we
  moved at least 10 m (`PHONE_LOC_SAVE_METRES`, `PHONE_LOC_SAVE_MINS`).
- No advert is sent for it; the next normal advert carries it.
- The encoder UI shows "phone 5m" under a contact's distance when it was measured from the phone's
  position, and (PHONE) on the GPS page of boards that have one.
- A phone already paired before this firmware may keep the old service list cached; the app refreshes
  it once when the characteristic is missing. If it is still missing, turn Bluetooth off and on.

`-D NO_PHONE_LOCATION` leaves all of it out (3-4 KB of flash); the Wio Tracker L1 companion uses it
because its flash is full and it has its own GPS. It is also set by itself for builds without
`BLE_PIN_CODE` (USB, Wi-Fi) and for platforms other than nRF52 and ESP32 (RP2040, STM32).
