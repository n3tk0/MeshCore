#pragma once

// Signal / Economy / Deep sleep for the companion UIs without the encoder menu (companion-new,
// companion-tiny): one home page each, the page's press steps the value (prefs ui_sig / ui_ps1 /
// ui_ps2, 4 steps each; the same values as Settings on the Faketec UI).

#include <helpers/CompanionNodePrefs.h>
#include <helpers/ui/DisplayDriver.h>

enum PowerPage { POWER_PAGE_SIGNAL, POWER_PAGE_ECONOMY, POWER_PAGE_SLEEP };

inline uint8_t* powerPagePref(NodePrefs* p, int which) {
  return which == POWER_PAGE_SIGNAL ? &p->ui_sig : which == POWER_PAGE_ECONOMY ? &p->ui_ps1 : &p->ui_ps2;
}

inline const char* powerPageTitle(int which) {
  static const char* const T[] = { "Signal every", "Economy", "Deep sleep" };
  return T[which % 3];
}

inline const char* powerPageValue(NodePrefs* p, int which) {
  static const char* const V[3][4] = {
    { "15 min", "5 min", "30 min", "off" },             // ui_sig
    { "after 1h", "after 2h", "after 4h", "off" },      // ui_ps1: no signal trace
    { "after 6h", "after 12h", "after 24h", "off" },    // ui_ps2: radio + Bluetooth off, a button wakes
  };
  return V[which % 3][*powerPagePref(p, which) % 4];
}

inline void powerPageStep(NodePrefs* p, int which) {
  uint8_t* v = powerPagePref(p, which);
  *v = (uint8_t)((*v % 4 + 1) % 4);
}

// title at y=top, value (large when it fits, else compact on 72 px displays) below it, hint at y=hint_y
inline void drawPowerPage(DisplayDriver& d, NodePrefs* p, int which, int top, int hint_y, const char* hint) {
  int mid = d.width() / 2;
  const char* val = powerPageValue(p, which);
  d.setColor(UIColor::primary_txt);
  d.setTextSize(1);
  d.drawTextCentered(mid, top, powerPageTitle(which));
  d.setTextSize((int)strlen(val) * 6 <= d.width() ? 2 : 1);
  d.drawTextCentered(mid, top + 11, val);
  d.setTextSize(1);
  if (hint) d.drawTextCentered(mid, hint_y, hint);
}
