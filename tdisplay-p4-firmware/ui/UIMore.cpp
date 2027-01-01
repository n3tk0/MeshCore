// SPDX-License-Identifier: GPL-3.0-only
// The third part of UITask: the group, TAK, rooms, repeaters that tell by themselves, files of the App.
#include <target.h>
#include "UITask.h"
#include "../../MyMesh.h"
#include "../../ui-encoder/UIHelpers.h"

extern MyMesh the_mesh;
using namespace l2;

static constexpr uint16_t WHERE_DATA_TYPE = 0xFF57;                  // a place told in the group's channel; beside VOICE_DATA_TYPE
static constexpr uint32_t ROOM_FIRST_MS = 45000, ROOM_AGAIN_MS = 1800000, ROOM_WAIT_MS = 15000, ROOM_GAP_MS = 20000;
static constexpr uint32_t ROOM_RETRY_MS[] = {120000, 300000, 900000, 1800000};
static constexpr char GUEST[] = "\x01";                              // kept where a password is: none is needed

std::string UITask::contactName(const ConvKey& k) { ContactInfo* c = k.kind == 'd' ? the_mesh.lookupContactByPubKey(k.id, 6) : nullptr; return c ? std::string(c->name, strnlen(c->name, 32)) : std::string(); }

// ---------------------------------------------------------------- the group

bool UITask::sendWhere(const ConvKey& channel, const uint8_t* d, int n) {
  ChannelDetails ch;
  if (!the_mesh.isTxAllowed() || the_mesh.radioOnSideChannel() || channelOf(channel, ch) < 0) return false;
  uint8_t none = 0;
  return the_mesh.sendGroupData(ch.channel, &none, OUT_PATH_UNKNOWN, WHERE_DATA_TYPE, d, n);
}
bool UITask::whereRecv(const mesh::GroupChannel& ch, uint16_t type, const uint8_t* d, size_t n) {
  if (type != WHERE_DATA_TYPE) return false;
  _app.groupData(millis(), channelKey(ch), d, n);
  return true;
}

// ---------------------------------------------------------------- repeaters that tell by themselves (REQ_TYPE_SUBSCRIBE of our repeaters)

const char* UITask::repSubscribe(const ConvKey& k) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  if (!_push_tag) _push_tag = esp_random() | 1;
  uint8_t d[17]; uint16_t secs = 3600; uint32_t est = 0;
  d[0] = 0x08; memcpy(d + 1, &_push_tag, 4); memcpy(d + 5, &secs, 2); d[7] = 0; d[8] = 8;
  const uint8_t least[8] = {TELEM_CHANNEL_SELF, LPP_VOLTAGE, 0, 5, TELEM_CHANNEL_SELF, LPP_TEMPERATURE, 0, 30};      // told anew after 0.05 V or 3 degrees
  memcpy(d + 9, least, 8);
  if (!c || the_mesh.uiSendRequest(*c, d, sizeof(d), _rep_tag, est) == MSG_SEND_FAILED) return "Не може да се изпрати";
  _rep = k; _rep_wait = RW_SUBSCRIBE; _rep_until = answerBy(est);
  return nullptr;
}
bool UITask::pushed(const ConvKey& k, uint32_t tag, const uint8_t* d, uint8_t len) {
  if (_push_tag && tag == _push_tag && len >= 4) {
    uint16_t mv = 0; int16_t t = 0; uint8_t hum = 0; bool hb, ht, hh;
    ui::parseLppTelemetry(d + 4, len - 4, mv, t, hum, hb, ht, hh);
    _app.boardPushed(millis(), k, hb ? mv : 0, ht ? t : -32768);
    return true;
  }
  if (_rep_wait != RW_SUBSCRIBE || tag != _rep_tag || !(k == _rep)) return false;
  uint16_t secs = 0; if (len >= 2) memcpy(&secs, d, 2);
  _rep_wait = RW_NONE;
  _app.subscribed(millis(), true, secs);
  return true;
}

// ---------------------------------------------------------------- rooms: they send what was missed after a login, and stop when nobody answers for long

UITask::Room* UITask::roomOf(const ConvKey& k, bool make) {
  Room* old = &_rooms[0];
  for (auto& r : _rooms) { if (r.key == k) return &r; if (!r.key.kind) { old = &r; break; } if (!password(r.key)) old = &r; }     // full: one we no longer enter goes
  if (!make) return nullptr;
  *old = Room(); old->key = k; old->next = millis();
  return old;
}
int UITask::room(const ConvKey& k) {
  ContactInfo* c = k.kind == 'd' ? the_mesh.lookupContactByPubKey(k.id, 6) : nullptr;
  if (!c || c->type != ADV_TYPE_ROOM) return 0;
  if (!password(k)) return 1;
  Room* r = roomOf(k, false);
  return r && r->in ? 3 : 2;
}
const char* UITask::roomLogin(const ConvKey& k, const char* pw) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  Password* known = password(k);
  if (_room_until && !(_room_wait == k)) return "Опитай след малко";
  if (!c || (!pw && !known)) return "Не може да се изпрати";
  snprintf(_room_try, sizeof(_room_try), "%s", pw ? pw[0] ? pw : GUEST : known->pw);
  uint32_t est = 0;
  if (_up.onSide() || the_mesh.uiSendLogin(*c, _room_try[0] == GUEST[0] ? "" : _room_try, est) == MSG_SEND_FAILED) return "Не може да се изпрати";
  _room_wait = k; _room_until = std::max(answerBy(est), (uint32_t)millis() + ROOM_WAIT_MS) | 1;
  roomOf(k, true)->next = millis() + ROOM_AGAIN_MS;
  return nullptr;
}
bool UITask::roomAnswer(const ConvKey& k, const uint8_t* d, uint8_t len) {
  if (!_room_until || !(k == _room_wait) || !((len >= 2 && !memcmp(d, "OK", 2)) || (len >= 9 && d[0] == 0))) return false;
  _room_until = 0;
  keepPassword(k, _room_try);
  Room* r = roomOf(k, true); r->in = true; r->fails = 0; r->next = millis() + ROOM_AGAIN_MS;
  _app.roomNews(millis(), k, true);
  return true;
}
void UITask::loopRooms(uint32_t ms) {
  if (_room_until && (int32_t)(ms - _room_until) >= 0) {
    _room_until = 0;
    Room* r = roomOf(_room_wait, true); r->in = false; r->next = ms + ROOM_RETRY_MS[std::min<int>(r->fails, 3)]; if (r->fails < 200) r->fails++;
    _app.roomNews(ms, _room_wait, false);
  }
  if (_app.set.rooms_off || ms < ROOM_FIRST_MS || _room_until || (int32_t)(ms - _room_look) < 0 || _rep_wait != RW_NONE || _up.runs() || _up.onSide() || _talk_to.kind || _call_in || !the_mesh.isTxAllowed()) return;
  _room_look = ms + ROOM_GAP_MS;
  for (auto& p : _pw) {
    if (!p.pw[0]) continue;
    ConvKey k = contactKey(p.key); ContactInfo* c = the_mesh.lookupContactByPubKey(p.key, 6);
    if (!c || c->type != ADV_TYPE_ROOM) continue;
    Room* r = roomOf(k, true);
    if ((int32_t)(ms - r->next) >= 0) { if (roomLogin(k, nullptr)) r->next = ms + 60000; return; }
  }
}

// ---------------------------------------------------------------- files

bool UITask::saveFile(const char* name, const void* p, size_t n) { return the_mesh.saveUIFile(name, (const uint8_t*)p, n); }
int UITask::loadFile(const char* name, void* p, size_t max) { return the_mesh.loadUIFile(name, (uint8_t*)p, max); }
bool UITask::covAppend(const std::string& lines) {
  char n[24]; uint32_t t = now(); time_t l = t + tzOffset(t); struct tm g; gmtime_r(&l, &g);
  strftime(n, sizeof(n), "%Y-%m-%d.csv", &g);
  return _card.append("coverage", n, "lat,lon,status,date,repeater,rssi,snr\n", lines);
}
