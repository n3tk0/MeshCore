// The parts of the room server that only the web build has (docs/room_server_web.md): posts in
// flash, invited members, the extra CLI commands and the data behind the web page. Everything here
// runs in loop(); RoomWeb brings the web server's requests over to it.
#include "MyMesh.h"

#if ROOM_WEB

#include <WiFi.h>
#include <helpers/UTF8Helpers.h>
#include <ctype.h>

#include "RoomJson.h"
#include "RoomWeb.h"

#define MEMBERS_FILE      "/room_members"
#define MEMBERS_TMP       "/room_members.tmp"
#define CLOCK_VALID_FROM  1750000000UL     // before this the clock was never set (no NTP yet)
#define BACKLOG_MAX       32               // posts a member who never synced is sent
#define POSTS_PER_PAGE    30

const RoomMembers* MyMesh::_saved_members = NULL;

/* ------------------------------ post files ------------------------------ */

int SpiffsPostIO::list(uint32_t* out, int max) {
  int n = 0;
  File root = SPIFFS.open("/");
  if (!root) return 0;
  for (File f = root.openNextFile(); f && n < max; f = root.openNextFile()) {
    const char* name = f.name();
    if (*name == '/') name++;
    if (name[0] != 'p' || name[1] != '_' || !isdigit((unsigned char)name[2])) continue;
    out[n++] = strtoul(&name[2], NULL, 10);
  }
  return n;
}

size_t SpiffsPostIO::size(uint32_t seg) {
  close();
  char p[20];
  path(seg, p);
  if (!SPIFFS.exists(p)) return 0;
  File f = SPIFFS.open(p, "r");
  return f ? f.size() : 0;
}

bool SpiffsPostIO::read(uint32_t seg, size_t offset, void* buf, size_t len) {
  if (!_rd || _rd_seg != seg) {
    close();
    char p[20];
    path(seg, p);
    if (!SPIFFS.exists(p)) return false;
    _rd = SPIFFS.open(p, "r");
    _rd_seg = seg;
    if (!_rd) return false;
  }
  return _rd.seek(offset) && _rd.read((uint8_t*)buf, len) == len;
}

bool SpiffsPostIO::append(uint32_t seg, const void* buf, size_t len) {
  close();
  char p[20];
  path(seg, p);
  File f = SPIFFS.open(p, "a", true);
  if (!f) return false;
  bool ok = f.write((const uint8_t*)buf, len) == len;
  f.close();
  return ok;
}

void SpiffsPostIO::remove(uint32_t seg) {
  close();
  char p[20];
  path(seg, p);
  if (SPIFFS.exists(p)) SPIFFS.remove(p);
}

/* -------------------------------- members ------------------------------- */

void MyMesh::saveMembers() {
  File f = SPIFFS.open(MEMBERS_TMP, "w", true);
  if (!f) return;
  uint8_t hdr[6] = { 'R', 'W', 'M', '1', _members.invite, _members.count };
  size_t len = (size_t)_members.count * sizeof(RoomMember);
  bool ok = f.write(hdr, sizeof(hdr)) == sizeof(hdr) && f.write((const uint8_t*)_members.list, len) == len
            // after the records, where an older firmware does not read: who reads packed text
            && f.write((const uint8_t*)&_members.packs, sizeof(_members.packs)) == sizeof(_members.packs);
  f.close();
  if (!ok) {
    SPIFFS.remove(MEMBERS_TMP);   // keep the old list
    return;
  }
  SPIFFS.remove(MEMBERS_FILE);
  SPIFFS.rename(MEMBERS_TMP, MEMBERS_FILE);
}

static void loadMembers(RoomMembers& m) {
  if (!SPIFFS.exists(MEMBERS_FILE) && SPIFFS.exists(MEMBERS_TMP)) SPIFFS.rename(MEMBERS_TMP, MEMBERS_FILE);
  if (!SPIFFS.exists(MEMBERS_FILE)) return;
  File f = SPIFFS.open(MEMBERS_FILE, "r");
  if (!f) return;
  uint8_t hdr[6];
  if (f.read(hdr, sizeof(hdr)) != sizeof(hdr) || memcmp(hdr, "RWM1", 4) != 0) return;
  m.invite = hdr[4] != 0;
  for (int i = 0; i < hdr[5] && i < ROOM_MAX_MEMBERS; i++) {
    RoomMember e;
    if (f.read((uint8_t*)&e, sizeof(e)) != sizeof(e)) break;
    e.name[ROOM_NAME_SIZE - 1] = 0;
    m.list[m.count++] = e;
  }
  uint32_t packs;   // a file of an older firmware ends before it
  if (m.count == hdr[5] && f.read((uint8_t*)&packs, sizeof(packs)) == sizeof(packs)) m.packs = packs;
}

uint32_t MyMesh::backlogFloor() const {
  int n = _store.count();
  return n > BACKLOG_MAX ? _store.timestampAt(n - BACKLOG_MAX - 1) : 0;
}

// A member has an ACL entry from the start: after a restart their keep-alives and posts are
// understood without logging in again.
void MyMesh::addMemberClient(const uint8_t* key) {
  ClientInfo* c = acl.getClient(key, PUB_KEY_SIZE);
  if (c && (c->permissions & PERM_ACL_ROLE_MASK) != PERM_ACL_GUEST) return;
  bool fresh = c == NULL;
  if (!acl.applyPermissions(self_id, key, PUB_KEY_SIZE, PERM_ACL_READ_WRITE)) return;
  if (fresh) {
    c = acl.getClient(key, PUB_KEY_SIZE);
    if (c) c->extra.room.sync_since = backlogFloor();
  }
  // logged in before being invited: keep what that login said
  int m = _members.find(key);
  if (m >= 0 && c && c->extra.room.text_pack) _members.setPacksText(m, true);
  dirty_contacts_expiry = futureMillis(5000);
}

void MyMesh::removeMemberClient(const uint8_t* key) {
  ClientInfo* c = acl.getClient(key, PUB_KEY_SIZE);
  if (c == NULL || c->isAdmin()) return;   // the admin password still lets an admin in
  acl.applyPermissions(self_id, key, PUB_KEY_SIZE, PERM_ACL_GUEST);
  dirty_contacts_expiry = futureMillis(5000);
}

void MyMesh::reconcileMembers() {
  for (int i = 0; i < _members.count; i++) {
    if (_members.list[i].blocked) {
      removeMemberClient(_members.list[i].key);
    } else {
      addMemberClient(_members.list[i].key);
    }
  }
}

bool MyMesh::roomAllows(const ClientInfo* client) const {
  int m = _members.find(client->id.pub_key);
  if (m >= 0 && _members.list[m].blocked) return false;
  return m >= 0 || client->isAdmin() || !_members.invite;
}

void MyMesh::noteHeard(const uint8_t* key, const char* name, uint8_t type, bool tried) {
  RoomHeard& h = _heard.put(key, millis());
  if (name && name[0]) StrHelper::strncpy(h.name, name, sizeof(h.name));
  if (type) h.type = type;
  if (tried) h.tried = 1;

  int m = _members.find(key);
  if (m >= 0 && !_members.list[m].name[0] && name && name[0]) {   // added by key only: now we know the name
    _members.add(key, name);
    saveMembers();
  }
}

// Did this login say (after the password) that it reads packed text?
void MyMesh::noteTextPack(ClientInfo* client, const uint8_t* data, size_t len) {
  size_t end = 8 + strnlen((const char*)&data[8], len - 8);   // timestamp, sync_since, password
  bool reads = end + TEXT_PACK_CAP_LEN <= len && memcmp(&data[end], TEXT_PACK_CAP, TEXT_PACK_CAP_LEN) == 0;
  client->extra.room.text_pack = reads;
  int m = _members.find(client->id.pub_key);
  if (m >= 0 && _members.setPacksText(m, reads)) saveMembers();
}

bool MyMesh::readsPacked(const ClientInfo* client) const {
  int m = _members.find(client->id.pub_key);
  return client->extra.room.text_pack || (m >= 0 && _members.packsText(m));
}

const char* MyMesh::authorName(const uint8_t* key) const {
  int m = _members.find(key);
  if (m >= 0 && _members.list[m].name[0]) return _members.list[m].name;
  const RoomHeard* h = _heard.find(key);
  return h ? h->name : "";
}

// a line of a combined message
void MyMesh::appendPost(char* out, size_t& len, const RoomPostRec& r, bool& fits) const {
  char hex[9];
  const char* name;
  if (self_id.matches(r.author)) {
    // a web post says who already ("name: text"); one without a name is the room's
    name = strstr(r.text, ": ") ? NULL : _prefs.node_name;
  } else {
    name = authorName(r.author);
    if (!name[0]) {
      mesh::Utils::toHex(hex, r.author, 4);
      name = hex;
    }
  }
  fits = roomAppendLine(out, len, MAX_POST_TEXT_LEN, name, r.text);
}

// What to push to this client next: one post as it is, or, when it is behind by more, as many of the
// following ones as fit, as lines of one message from the room. The timestamp is the last one included,
// so that its ACK covers them all.
bool MyMesh::nextUnsynced(ClientInfo* client, uint32_t now, PostInfo& post) {
  uint32_t since = client->extra.room.sync_since;
  if (now > CLOCK_VALID_FROM && since < now - ROOM_POST_MAX_AGE) since = now - ROOM_POST_MAX_AGE;
  char lines[MAX_POST_TEXT_LEN + 1];
  size_t len = 0;
  int num = 0;
  for (int i = _store.firstAfter(since); i < _store.count(); i++) {
    if (_store.authorIs(i, client->id.pub_key)) continue;   // don't push posts to the author
    uint32_t ts = _store.timestampAt(i);
    // too new: wait (a post far ahead of our clock is due, the clock went back)
    if (now < ts + POST_SYNC_DELAY_SECS && ts <= now + 60) break;
    RoomPostRec r;
    if (!_store.read(i, r)) continue;
    bool fits;
    appendPost(lines, len, r, fits);
    if (num == 0) {   // sent like this if nothing joins it
      post.author = mesh::Identity(r.author);
      StrHelper::strncpy(post.text, r.text, sizeof(post.text));
    } else if (!fits) {
      break;
    }
    post.post_timestamp = r.ts;
    num++;
    if (!fits) break;   // too long to share a message
  }
  if (num > 1) {
    post.author = self_id;
    StrHelper::strncpy(post.text, lines, sizeof(post.text));
  }
  return num > 0;
}

/* -------------------------------- life ---------------------------------- */

void MyMesh::roomBegin() {
  _store.begin(&_post_io);
  _post_io.close();
  loadMembers(_members);
  _saved_members = &_members;
  // without NTP the clock starts in the past after a power cut: new posts and logins come after the old ones
  if (getRTCClock()->getCurrentTime() <= _store.lastTimestamp()) {
    getRTCClock()->setCurrentTime(_store.lastTimestamp() + 1);
  }
  reconcileMembers();
  _next_expire = futureMillis(60 * 1000);
  room_web.begin(this);
}

void MyMesh::roomLoop() {
  if (millisHasNowPassed(_next_expire)) {
    uint32_t now = getRTCClock()->getCurrentTime();
    if (now > CLOCK_VALID_FROM) _store.expire(now);
    _next_expire = futureMillis(60 * 60 * 1000);
  }
  room_web.loop();
}

void MyMesh::webFlush() {
  if (dirty_contacts_expiry) {
    acl.save(_fs, MyMesh::saveFilter);
    dirty_contacts_expiry = 0;
  }
}

/* --------------------------------- CLI ---------------------------------- */

bool MyMesh::handleRoomCommand(uint32_t sender_timestamp, char* command, char* reply) {
  if (strcmp(command, "get room.invite") == 0) {
    sprintf(reply, "> %s", _members.invite ? "on" : "off");
  } else if (strncmp(command, "set room.invite ", 16) == 0) {
    const char* v = &command[16];
    if (strcmp(v, "on") == 0 || strcmp(v, "off") == 0) {
      webSetInvite(v[1] == 'n');
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, use on or off");
    }
  } else if (strcmp(command, "wifi") == 0) {
    room_web.formatStatus(reply, 150);
  } else if (strcmp(command, "wifi reset") == 0) {
    room_web.forgetWifi();
    strcpy(reply, "OK - restarting into the setup access point");
  } else if (strncmp(command, "set web.password ", 17) == 0) {
    const char* err = room_web.setPassword(&command[17]);
    if (!err) room_web.endSessions();
    strcpy(reply, err ? "Error, password must be 6-64 characters" : "OK");
  } else if (strcmp(command, "start ota") == 0) {
    room_web.stop();   // the OTA page takes port 80 over, until a restart
    return false;
  } else if (strncmp(command, "setperm ", 8) == 0) {
    // an admin giving a key permissions invites it, taking them away removes it
    const char* sp = strchr(&command[8], ' ');
    int hex_len = sp ? sp - &command[8] : 0;
    uint8_t key[PUB_KEY_SIZE];
    char hex[PUB_KEY_SIZE * 2 + 1];
    if (hex_len >= 8 && hex_len <= PUB_KEY_SIZE * 2 && (hex_len & 1) == 0) {
      memcpy(hex, &command[8], hex_len);
      hex[hex_len] = 0;
      if (mesh::Utils::fromHex(key, hex_len / 2, hex)) {
        uint8_t role = atoi(sp + 1) & PERM_ACL_ROLE_MASK;
        if (role == PERM_ACL_GUEST) {
          ClientInfo* c = acl.getClient(key, hex_len / 2);
          if (c && _members.remove(c->id.pub_key)) saveMembers();
        } else if (role != PERM_ACL_ADMIN && hex_len == PUB_KEY_SIZE * 2) {
          if (_members.add(key, NULL) >= 0) saveMembers();
        }
      }
    }
    return false;   // the usual handling follows
  } else {
    return false;
  }
  return true;
}

/* -------------------------------- web page ------------------------------ */

static void jsonHex(String& out, const uint8_t* key, int len) {
  char hex[PUB_KEY_SIZE * 2 + 1];
  mesh::Utils::toHex(hex, key, len);
  out += '"';
  out += hex;
  out += '"';
}

void MyMesh::webPosts(String& out, uint32_t since, uint32_t before) {
  int n = _store.count();
  int from, to;
  bool more;
  if (since) {
    from = _store.firstAfter(since);
    to = min(n, from + POSTS_PER_PAGE);
    more = to < n;
  } else {
    to = before ? _store.firstAfter(before - 1) : n;
    from = max(0, to - POSTS_PER_PAGE);
    more = from > 0;
  }

  out.reserve((to - from) * 200 + 64);
  out = "{\"posts\":[";
  bool first = true;
  for (int i = from; i < to; i++) {
    RoomPostRec r;
    if (!_store.read(i, r)) continue;
    bool own = self_id.matches(r.author);
    const char* name = "";
    if (!own) {
      int m = _members.find(r.author);
      if (m >= 0 && _members.list[m].name[0]) {
        name = _members.list[m].name;
      } else {
        const RoomHeard* h = _heard.find(r.author);
        if (h) name = h->name;
      }
    }
    if (!first) out += ',';
    first = false;
    out += "{\"t\":";
    out += r.ts;
    out += ",\"w\":";
    out += own ? "true" : "false";
    out += ",\"n\":";
    jsonStr(out, name);
    out += ",\"k\":";
    jsonHex(out, r.author, 4);
    out += ",\"x\":";
    jsonStr(out, r.text);
    out += '}';
  }
  _post_io.close();
  out += "],\"more\":";
  out += more ? "true" : "false";
  out += ",\"max\":";
  out += MAX_POST_TEXT_LEN;
  out += ",\"room\":";
  jsonStr(out, _prefs.node_name);
  out += '}';
}

void MyMesh::webMembers(String& out) {
  uint32_t now = getRTCClock()->getCurrentTime();
  out.reserve(8000);
  out = "{\"invite\":";
  out += _members.invite ? "true" : "false";
  out += ",\"max\":";
  out += ROOM_MAX_MEMBERS;
  out += ",\"members\":[";
  for (int i = 0; i < _members.count; i++) {
    const RoomMember& m = _members.list[i];
    ClientInfo* c = acl.getClient(m.key, PUB_KEY_SIZE);
    if (i) out += ',';
    out += "{\"k\":";
    jsonHex(out, m.key, PUB_KEY_SIZE);
    out += ",\"n\":";
    jsonStr(out, m.name);
    out += ",\"b\":";
    out += m.blocked ? "true" : "false";
    out += ",\"a\":";
    out += (c && c->isAdmin()) ? "true" : "false";
    out += ",\"seen\":";
    if (c && c->last_activity) {
      out += now > c->last_activity ? now - c->last_activity : 0;
    } else {
      out += -1;
    }
    out += ",\"un\":";
    out += c ? getUnsyncedCount(c) : 0;
    out += '}';
  }
  out += "],\"heard\":[";
  bool first = true;
  for (int i = 0; i < ROOM_HEARD_MAX; i++) {
    const RoomHeard& h = _heard.items[i];
    if (!h.at || _members.find(h.key) >= 0) continue;
    if (!first) out += ',';
    first = false;
    out += "{\"k\":";
    jsonHex(out, h.key, PUB_KEY_SIZE);
    out += ",\"n\":";
    jsonStr(out, h.name);
    out += ",\"type\":";
    out += h.type;
    out += ",\"tried\":";
    out += h.tried ? "true" : "false";
    out += ",\"age\":";
    out += (millis() - h.at) / 1000;
    out += '}';
  }
  out += "]}";
}

void MyMesh::webStatus(String& out) {
  out.reserve(900);
  out = "{\"room\":";
  jsonStr(out, _prefs.node_name);
  out += ",\"key\":";
  jsonHex(out, self_id.pub_key, PUB_KEY_SIZE);
  out += ",\"ver\":";
  jsonStr(out, FIRMWARE_VERSION " (" FIRMWARE_BUILD_DATE ")");

  char buf[440];
  snprintf(buf, sizeof(buf),
           ",\"uptime\":%lu,\"batt\":%u,\"freq\":%.3f,\"bw\":%.2f,\"sf\":%u,\"cr\":%u,\"tx\":%d,\"noise\":%d,"
           "\"posts\":%d,\"posts_max\":%d,\"fs_used\":%u,\"fs_total\":%u,\"rx\":%lu,\"sent\":%lu,"
           "\"clock\":%lu,\"clock_ok\":%s,\"heap\":%u,\"invite\":%s,\"default_pw\":%s",
           (unsigned long)(uptime_millis / 1000), (unsigned)board.getBattMilliVolts(), (double)_prefs.freq,
           (double)_prefs.bw, (unsigned)_prefs.sf, (unsigned)_prefs.cr, (int)_prefs.tx_power_dbm,
           (int)_radio->getNoiseFloor(), _store.count(), ROOM_POSTS_MAX, (unsigned)SPIFFS.usedBytes(),
           (unsigned)SPIFFS.totalBytes(), (unsigned long)radio_driver.getPacketsRecv(),
           (unsigned long)radio_driver.getPacketsSent(), (unsigned long)getRTCClock()->getCurrentTime(),
           getRTCClock()->getCurrentTime() > CLOCK_VALID_FROM ? "true" : "false", (unsigned)ESP.getFreeHeap(),
           _members.invite ? "true" : "false", room_web.usingDefaultPassword() ? "true" : "false");
  out += buf;

  out += ",\"ssid\":";
  jsonStr(out, WiFi.SSID().c_str());
  out += ",\"ip\":";
  jsonStr(out, WiFi.localIP().toString().c_str());
  out += ",\"rssi\":";
  out += WiFi.RSSI();
  out += '}';
}

// Valid UTF-8 without control characters (a new line is allowed in a text).
static bool cleanText(const char* s, bool newlines) {
  for (const char* p = s; *p; p++) {
    uint8_t c = (uint8_t)*p;
    if (c == '\n' && newlines) continue;
    if (c < 0x20 || c == 0x7F) return false;
  }
  return mesh::isValidUtf8TextAndPadding((const uint8_t*)s, strlen(s));
}

const char* MyMesh::webPost(const char* name, const char* text) {
  if (!text[0]) return "Празно съобщение";
  if (strlen(name) > 24) return "Името е твърде дълго";
  if (!cleanText(name, false) || !cleanText(text, true)) return "Непозволени знаци";
  char full[MAX_POST_TEXT_LEN + 1];
  int len = name[0] ? snprintf(full, sizeof(full), "%s: %s", name, text) : snprintf(full, sizeof(full), "%s", text);
  if (len >= (int)sizeof(full)) return "Съобщението е твърде дълго";
  uint32_t last = _store.lastTimestamp();
  storePost(self_id, full);   // the room's own identity: pushed to every member
  return _store.lastTimestamp() != last ? NULL : "Записът във флаш паметта не успя";
}

const char* MyMesh::webMember(const char* action, const char* key_hex, const char* name) {
  uint8_t key[PUB_KEY_SIZE];
  if (strlen(key_hex) != PUB_KEY_SIZE * 2 || !mesh::Utils::fromHex(key, PUB_KEY_SIZE, key_hex)) {
    return "Ключът трябва да е 64 hex знака";
  }
  if (self_id.matches(key)) return "Това е ключът на самата стая";
  if (strlen(name) >= ROOM_NAME_SIZE || !cleanText(name, false)) return "Невалидно или твърде дълго име";

  if (strcmp(action, "add") == 0) {
    if (!name[0]) {
      const RoomHeard* h = _heard.find(key);
      if (h) name = h->name;
    }
    int m = _members.add(key, name);
    if (m < 0) return "Списъкът е пълен";
    if (!_members.list[m].blocked) addMemberClient(key);
  } else if (strcmp(action, "remove") == 0) {
    if (!_members.remove(key)) return "Няма такъв член";
    removeMemberClient(key);
  } else if (strcmp(action, "block") == 0 || strcmp(action, "unblock") == 0) {
    int m = _members.find(key);
    if (m < 0) return "Няма такъв член";
    _members.list[m].blocked = action[0] == 'b';
    if (_members.list[m].blocked) {
      removeMemberClient(key);
    } else {
      addMemberClient(key);
    }
  } else {
    return "Непознато действие";
  }
  saveMembers();
  return NULL;
}

const char* MyMesh::webSetInvite(bool on) {
  _members.invite = on ? 1 : 0;
  saveMembers();
  return NULL;
}

#endif  // ROOM_WEB
