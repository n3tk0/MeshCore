// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Everything the menu opens. Any of these can stand in the bottom bar and on top of the menu, so the numbers are saved: only add at the end.
#include "App.h"
#include "icons.h"

namespace l2 {
enum FnId : uint8_t { FN_CHATS, FN_PEOPLE, FN_MAP, FN_TEAM, FN_SHARE, FN_BACK, FN_SOS, FN_BOARD, FN_NEAR, FN_AIR, FN_COVER, FN_MOUNT, FN_TALK, FN_TORCH, FN_BATTERY, FN_QR, FN_TRACKS, FN_TEST, FN_REPS, FN_MAPS, FN_WEB, FN_USB, FN_COPY, FN_CRASH, FN_FORMAT, FN_ERASE, FN_COUNT };
struct Fn { const char *t, *brief; Icon i; Screen scr; };   // brief: for the bar and the tiles
extern const Fn FNS[FN_COUNT];
}  // namespace l2
