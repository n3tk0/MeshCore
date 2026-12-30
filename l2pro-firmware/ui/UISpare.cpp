// SPDX-License-Identifier: GPL-3.0-only
// The spare copy on this device (core/Spare.h): what was lost comes back before MeshCore reads its files; and what is said when something could not be saved.
#include <target.h>
#include "UITask.h"
#include <SPIFFS.h>
#include <esp_task_wdt.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <esp_partition.h>
#include "../../MyMesh.h"
#include "../core/Spare.h"

extern MyMesh the_mesh;
using namespace l2;
bool messageFsBegin();      // UITask.cpp

static bool goodKey(const uint8_t* k) {      // public, private: the one must follow from the other
  mesh::LocalIdentity id; id.readFrom(k + PUB_KEY_SIZE, PRV_KEY_SIZE);
  return !memcmp(id.pub_key, k, PUB_KEY_SIZE);
}
static Spare spare("/spiffs", "/msgs/l2s", goodKey);
static uint8_t spare_news = 0;

// In the settings partition, which "erase" of the serial port and of the phone app empties as well: then nothing is put back.
static uint8_t mark(int put = -1) {
  nvs_handle_t h; uint8_t v = SM_NEW;
  if (nvs_open("l2pro", NVS_READWRITE, &h) != ESP_OK) return SM_USED;
  nvs_get_u8(h, "used", &v);
  if (put >= 0 && put != v) { nvs_set_u8(h, "used", put); nvs_commit(h); }
  nvs_close(h);
  return v;
}

// Erasing the device from its own menu. The flash itself is erased, not only the lists of the files: nobody reads the chats out of it later.
enum : uint8_t { WIPE_ALL = 16, WIPE_KEEP = 17 };         // the mark while it goes on; the chats stay with the second
bool wipeMark(bool chats) { const uint8_t m = chats ? WIPE_ALL : WIPE_KEEP; mark(m); return mark() == m; }
bool wipe(bool chats, void (*step)(void*, int), void* of) {
  static const char* const NAMES[] = {"spiffs", "coredump", "msgs"};
  const esp_partition_t* p[3]; uint32_t all = 0, done = 0; bool ok = true; const int n = chats ? 3 : 2;
  for (int i = 0; i < n; i++) { p[i] = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, NAMES[i]); if (p[i]) all += p[i]->size; }
  for (int i = 0; i < n; i++) for (uint32_t at = 0; p[i] && at < p[i]->size; at += 65536) {
    uint32_t k = std::min<uint32_t>(65536, p[i]->size - at);
    ok = esp_partition_erase_range(p[i], at, k) == ESP_OK && ok; done += k;
    esp_task_wdt_reset();
    if (step) step(of, (uint64_t)done * 1000 / all);
  }
  return nvs_flash_erase() == ESP_OK && ok;               // last, the mark is there
}

void spareStart() {
  uint8_t w = mark();
  if (w == WIPE_ALL || w == WIPE_KEEP) { Serial.println("erasing goes on"); wipe(w == WIPE_ALL, nullptr, nullptr); nvs_flash_init(); }
  messageFsBegin();
  if (!SPIFFS.begin(false)) {
    delay(100);
    if (!SPIFFS.begin(false)) { Serial.println("file system: damaged, made anew"); SPIFFS.begin(true); }
  }
  uint8_t m = mark();
  spare_news = spare.start(m);
  mark(m);
  if (spare_news) Serial.printf("spare copy: news %02x\n", spare_news);
}
void spareFinish() { if (!(spare_news & SN_ASK)) spare.finish([] { esp_task_wdt_reset(); }); }
void spareClear() { spare.clear(); }

uint8_t UITask::startNews() {
  if (spare_news & SN_ASK) the_mesh.setTxAllowed(false);
  return spare_news;
}
void UITask::newKey() {
  if (!(spare_news & SN_ASK)) return;
  spare_news = 0; mark(SM_USED);
  if (!_restored) the_mesh.setTxAllowed(true);
}
void UITask::loopSpare(uint32_t ms) {
  if (_full && _screen_on && !_app.locked() && !_app.talking()) { _full = false; _app.say(ms, "Паметта е пълна, не всичко се записа"); }
  if (_restored || _job >= 0 || _usb || _touching || _call_in || _talk_to.kind || _app.sliding() || _app.mapBusy() || ms < 20000 || spare_news & SN_ASK) return;
  spare.step(ms);
}
void UITask::onStorageFull() { _full = true; }

// what did not fit is tried again, later each time
void UITask::saveSettingsNow(uint32_t ms) {
  bool ok = the_mesh.saveUIFile("/l2ui", (const uint8_t*)&_app.set, sizeof(Settings));
  _settings_dirty = !ok;
  if (ok) { _save_bad = 0; return; }
  if (!_save_bad++) _app.say(ms, "Настройките не се записаха, опитвам пак");
  _settings_at = ms + 30000u * std::min(_save_bad, 20);
}
