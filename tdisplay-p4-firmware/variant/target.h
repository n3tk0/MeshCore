// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#define RADIOLIB_STATIC_ONLY 1
#include <RadioLib.h>
#include <helpers/radiolib/RadioLibWrappers.h>
#include <helpers/radiolib/CustomSX1262Wrapper.h>
#include <helpers/radiolib/CustomLR2021Wrapper.h>
#include <P4Board.h>
#include <helpers/AutoDiscoverRTCClock.h>
#include <helpers/SensorManager.h>
#include <helpers/sensors/EnvironmentSensorManager.h>
#include <helpers/sensors/MicroNMEALocationProvider.h>
#include "../core/Orbits.h"
#include "../core/Saver.h"
#include "../core/Sky.h"   // beside the ui folder, which is on the include path

extern P4Board board;
extern RadioLibWrapper& radio_driver;   // SX1262 or LR2021, whichever answers at the start (radio_init())
bool radioIsLr2021();
extern AutoDiscoverRTCClock rtc_clock;
extern EnvironmentSensorManager sensors;
extern l2::Sky gps_sky;
extern int (*gps_hint)(uint8_t* out);   // the message with the last place and the time for a start, see l2::gpsAid(); returns its length
extern int (*gps_orbit)(int& i, uint8_t* out);   // the next message with where a satellite is, see l2::Orbits::next(); 0 = no more
void gpsFeed();                         // new ones came: give them to the module now
bool gpsFeeding();
void gpsAgain(bool cold);               // power off and on; cold: as if it had never known a place

#ifdef DISPLAY_CLASS
  #include <P4Display.h>
  #include <UITask.h>
  extern DISPLAY_CLASS display;
  extern UITask ui_task;
#endif

bool radio_init();
mesh::LocalIdentity radio_new_identity();
