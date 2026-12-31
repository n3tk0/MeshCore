// The parts of the room server that only the web build has (docs/room_server_web.md): posts in
// flash, invited members, the extra CLI commands and the data behind the web page. Everything here
// runs in loop(); RoomWeb brings the web server's requests over to it.
#include "MyMesh.h"

#if ROOM_WEB

#include <WiFi.h>
#include <helpers/UTF8Helpers.h>
#include <ctype.h>

#include <helpers/AutoDiscoverRTCClock.h>

#include "RoomJson.h"
#include "RoomUpdate.h"
#include "RoomWeb.h"

#define MEMBERS_FILE      "/room_members"
#define MEMBERS_TMP       "/room_members.tmp"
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
            && f.write((const uint8_t*)&_members.packs, sizeof(_members.packs)) == sizeof(_members.packs)
            // and who may only read
            && f.write((const uint8_t*)&_members.readonly, sizeof(_members.readonly)) == sizeof(_members.readonly)
            // and who reads several posts in one message
            && f.write((const uint8_t*)&_members.multis, sizeof(_members.multis)) == sizeof(_members.multis);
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
  uint32_t bits;   // a file of an older firmware ends before these
  if (m.count == hdr[5] && f.read((uint8_t*)&bits, sizeof(bits)) == sizeof(bits)) {
    m.packs = bits;
    if (f.read((uint8_t*)&bits, sizeof(bits)) == sizeof(bits)) {
      m.readonly = bits;
      if (f.read((uint8_t*)&bits, sizeof(bits)) == sizeof(bits)) m.multis = bits;
    }
  }
}

uint32_t MyMesh::backlogFloor() const {
  int n = _store.count();
  return n > BACKLOG_MAX ? _store.timestampAt(n - BACKLOG_MAX - 1) : 0;
}

// A member has an ACL entry from the start: after a restart their keep-alives and posts are
// understood without logging in again.
void MyMesh::addMemberClient(const uint8_t* key) {
  int m = _members.find(key);
  uint8_t role = (m >= 0 && _members.isReadOnly(m)) ? PERM_ACL_READ_ONLY : PERM_ACL_READ_WRITE;
  ClientInfo* c = acl.getClient(key, PUB_KEY_SIZE);
  if (c && c->isAdmin()) {
    c->shared_login = false;
    return;
  }
  if (c && !c->shared_login && (c->permissions & PERM_ACL_ROLE_MASK) == role) return;
  bool fresh = c == NULL;
  if (!acl.applyPermissions(self_id, key, PUB_KEY_SIZE, role)) return;
  c = acl.getClient(key, PUB_KEY_SIZE);
  if (c && fresh) c->extra.room.sync_since = backlogFloor();
  // logged in before being invited: keep what that login said
  if (m >= 0 && c && c->extra.room.text_cap >= TEXT_CAP_PACKED) _members.setPacksText(m, true);
  if (m >= 0 && c && c->extra.room.text_cap >= TEXT_CAP_MULTI) _members.setReadsMulti(m, true);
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
  // the list is short and only people log in: in a big mesh the repeaters would push them all out
  if (type != ADV_TYPE_NONE && type != ADV_TYPE_CHAT) return;
  char clean[ROOM_NAME_SIZE];
  if (name) {   // a Cyrillic name is often cut inside a letter by its own advert
    StrHelper::strncpy(clean, name, sizeof(clean));
    clean[mesh::validUtf8PrefixLength(clean, strlen(clean))] = 0;
    name = clean;
  }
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

// What did this login say (after the password) that it reads? `lower_only`: it may be an old one replayed.
void MyMesh::noteTextCap(ClientInfo* client, const uint8_t* data, size_t len, bool lower_only) {
  size_t end = 8 + strnlen((const char*)&data[8], len - 8);   // timestamp, sync_since, password
  int cap = end < len ? textPackCapLevel(&data[end], len - end) : TEXT_CAP_NONE;
  if (lower_only) cap = min(cap, textCap(client));
  client->extra.room.text_cap = cap;
  int m = _members.find(client->id.pub_key);
  if (m < 0) return;
  bool changed = _members.setPacksText(m, cap >= TEXT_CAP_PACKED);
  if (_members.setReadsMulti(m, cap >= TEXT_CAP_MULTI)) changed = true;
  if (changed) saveMembers();
}

int MyMesh::textCap(const ClientInfo* client) const {
  int cap = client->extra.room.text_cap;
  int m = _members.find(client->id.pub_key);
  if (m >= 0 && _members.readsMulti(m)) return TEXT_CAP_MULTI;
  if (m >= 0 && _members.packsText(m)) return max(cap, TEXT_CAP_PACKED);
  return cap;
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
// following ones as fit: each as its own post in one datagram (post.multi) for a member whose firmware
// splits them, else as lines of one message from the room. The timestamp is the last one included, so
// that its ACK covers them all.
bool MyMesh::nextUnsynced(ClientInfo* client, uint32_t now, PostInfo& post) {
  uint32_t since = client->extra.room.sync_since;
  int first = _store.firstAfter(since);
  if (_clock_synced) first = max(first, _store.staleCount(now));   // over 30 days old, not expired yet
  char lines[MAX_POST_TEXT_LEN + 1];
  size_t len = 0;
  int num = 0;
  // the third try goes the old way, in case the member has other firmware now
  bool split = textCap(client) >= TEXT_CAP_MULTI && client->extra.room.push_failures != 2;
  RoomMultiWriter multi;
  multi.begin(self_id.pub_key);
  post.multi_len = 0;
  for (int i = first; i < _store.count(); i++) {
    if (_store.authorIs(i, client->id.pub_key)) continue;   // don't push posts to the author
    uint32_t ts = _store.timestampAt(i);
    // too new: wait (a post far ahead of our clock is due, the clock went back)
    if (now < ts + POST_SYNC_DELAY_SECS && ts <= now + 60) break;
    RoomPostRec r;
    if (!_store.read(i, r)) continue;
    bool fits;
    if (split) {
      fits = multi.add(r.author, r.ts, r.text);
    } else {
      appendPost(lines, len, r, fits);
    }
    if (num == 0) {   // sent like this if nothing joins it
      post.author = mesh::Identity(r.author);
      StrHelper::strncpy(post.text, r.text, sizeof(post.text));
      post.text[mesh::validUtf8PrefixLength(post.text, strlen(post.text))] = 0;   // cut inside a letter
    } else if (!fits) {
      break;
    }
    post.post_timestamp = r.ts;
    num++;
    if (!fits) break;   // too long to share a message
  }
  if (split && num > 1) {
    post.multi_len = multi.len;
    memcpy(post.multi, multi.data, multi.len);
  } else if (num > 1) {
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
  // a hardware clock that runs on its own battery; asked before the line below moves it
  uint32_t rtc_now = getRTCClock()->getCurrentTime();
  // (a minute of slack: restarted right after a post, whose unique timestamp may run a little ahead)
  _clock_synced = autoRtcFound() && rtc_now > RTC_TIME_MIN && rtc_now + 60 >= _store.lastTimestamp();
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
    if (_clock_synced) _store.expire(getRTCClock()->getCurrentTime());
    _next_expire = futureMillis(60 * 60 * 1000);
  }
  room_web.loop();   // web requests run here
  _store.trim();     // at most one file deleted per turn, never inside a web request
}

void MyMesh::clockSynced() {
  _clock_synced = true;
  _next_expire = futureMillis(1000);
}

/* ------------------------------ member paths ---------------------------- */

void MyMesh::pathChanged(ClientInfo* client) {
  client->extra.room.flood_push_at = 0;   // no need to flood
  if (!dirty_contacts_expiry) dirty_contacts_expiry = futureMillis(10 * 60 * 1000);
}

// A post is flooded to a member only here: once per login, when there is still no path to them (a login
// sent direct, whose reciprocal PATH got lost). Their ACK to it brings the path back.
void MyMesh::oweFloodPush(ClientInfo* client) {
  if (!ROOM_LOGIN_FLOOD_PUSH || client->out_path_len != OUT_PATH_UNKNOWN) return;
  unsigned long at = futureMillis(ROOM_LOGIN_FLOOD_WAIT_MILLIS);
  client->extra.room.flood_push_at = at ? at : 1;
}

bool MyMesh::floodPushDue(const ClientInfo* client) const {
  return client->out_path_len == OUT_PATH_UNKNOWN && client->extra.room.flood_push_at
         && millisHasNowPassed(client->extra.room.flood_push_at);
}

// A member heard by a flood packet while we have no path to them: the same hops back will do.
void MyMesh::learnFloodPath(ClientInfo* client, const mesh::Packet* packet) {
  if (!packet->isRouteFlood() || client->out_path_len != OUT_PATH_UNKNOWN) return;
  client->out_path_len = roomReversePath(client->out_path, packet->path, packet->path_len);
  pathChanged(client);
}

// A member's own advert (the signature was checked by Mesh): they are on the air, so pushes resume.
void MyMesh::wakeOnAdvert(const mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp) {
#ifdef WITH_PACKET_FILTER
  if (filter.isBlocked(id.pub_key, false)) return;
#endif
  ClientInfo* c = acl.getClient(id.pub_key, PUB_KEY_SIZE);
  if (c == NULL || !roomAllows(c)) return;
  // a contact 'Share' is somebody else passing on an old advert
  if (packet->hasTransportCodes() && packet->transport_codes[0] == 0 && packet->transport_codes[1] == 0) return;
  if (timestamp <= c->extra.room.advert_timestamp) return;   // replayed
  c->extra.room.advert_timestamp = timestamp;

  if (packet->getPathHashCount() == 0) {   // heard directly: a neighbour
    // heard directly just once may be luck: a route that works is kept
    if (c->out_path_len != 0 && (c->out_path_len == OUT_PATH_UNKNOWN || c->extra.room.push_failures > 0)) {
      c->out_path_len = 0;
      pathChanged(c);
    }
  } else {
    // the path is not signed, so a working one is never replaced by the way an advert came; one that
    // does not work is
    if (c->extra.room.push_failures > 0 && packet->isRouteFlood()) c->out_path_len = OUT_PATH_UNKNOWN;
    learnFloodPath(c, packet);
  }
  c->extra.room.push_failures = 0;
  c->last_activity = getRTCClock()->getCurrentTime();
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
    size_t n = strlen(&command[17]);
    strcpy(reply, !err ? "OK" : (n < 6 || n > 64) ? "Error, password must be 6-64 characters" : "Error, could not save");
  } else if (strcmp(command, "reboot") == 0) {
    webFlush();   // who has read what
    return false;
  } else if (strcmp(command, "start ota") == 0) {
    if (!room_update.close()) {   // it writes the same app slot
      strcpy(reply, "Error, the web page is updating the firmware: try again later");
      return true;
    }
    webFlush();
    room_web.stop();   // the OTA page takes port 80 over, until a restart
    return false;
  } else if (strcmp(command, "room") == 0) {
    int blocked = 0;
    for (int i = 0; i < _members.count; i++) blocked += _members.list[i].blocked != 0;
    snprintf(reply, 150, "> members %d (%d blocked), posts %d, clock %s, push airtime %.1f%% of max %d%% (last hour)",
             _members.count, blocked, _store.count(), _clock_synced ? "set" : "not set",
             (double)_push_air.percent(uptimeMinute()), ROOM_PUSH_AIRTIME_PCT);
  } else if (strncmp(command, "password ", 9) == 0) {
    // with no web password of its own the page uses the admin one: everybody logs in again
    if (!room_web.hasOwnPassword()) room_web.endSessions();
    return false;
  } else if (strncmp(command, "setperm ", 8) == 0) {
    return roomSetPerm(&command[8], reply);
  } else {
    return false;
  }
  return true;
}

// `setperm <key> <perms>`: giving a key permissions invites it (1: it may only read) and unblocks it,
// taking them away removes it. False: the usual ACL handling follows.
bool MyMesh::roomSetPerm(const char* args, char* reply) {
  const char* sp = strchr(args, ' ');
  int hex_len = sp ? sp - args : 0;
  if (hex_len < 2 || hex_len > PUB_KEY_SIZE * 2 || (hex_len & 1)) return false;
  uint8_t key[PUB_KEY_SIZE];
  char hex[PUB_KEY_SIZE * 2 + 1];
  memcpy(hex, args, hex_len);
  hex[hex_len] = 0;
  if (!mesh::Utils::fromHex(key, hex_len / 2, hex)) return false;
  uint8_t role = atoi(sp + 1) & PERM_ACL_ROLE_MASK;

  if (role == PERM_ACL_GUEST) {
    int found = -1, matches = 0;
    for (int i = 0; i < _members.count; i++) {
      if (memcmp(_members.list[i].key, key, hex_len / 2) == 0) { found = i; matches++; }
    }
    if (matches == 0) return false;
    if (matches > 1) {
      strcpy(reply, "Err - several members start with that");
      return true;
    }
    memcpy(key, _members.list[found].key, PUB_KEY_SIZE);
    _members.remove(key);   // a blocked one too: it has no ACL entry
    saveMembers();
    if (acl.applyPermissions(self_id, key, PUB_KEY_SIZE, PERM_ACL_GUEST)) dirty_contacts_expiry = futureMillis(5000);
    strcpy(reply, "OK");
    return true;
  }

  if (hex_len != PUB_KEY_SIZE * 2 || self_id.matches(key)) return false;
  int m = _members.find(key);
  if (m < 0 && role != PERM_ACL_ADMIN) {
    m = _members.add(key, NULL);
    if (m < 0) {
      strcpy(reply, "Err - member list is full");
      return true;
    }
  }
  if (m >= 0) {
    _members.list[m].blocked = 0;
    _members.setReadOnly(m, role == PERM_ACL_READ_ONLY);
  }
  addMemberClient(key);   // a new ACL entry starts at the last few posts, not at all of them
  if (m >= 0) saveMembers();   // after it: it may note what an earlier login said it reads
  return false;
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
    if (r.flags & ROOM_POST_UNSYNCED) out += ",\"u\":true";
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
    out += ",\"ro\":";
    out += _members.isReadOnly(i) ? "true" : "false";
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
           _clock_synced ? "true" : "false", (unsigned)ESP.getFreeHeap(),
           _members.invite ? "true" : "false", room_web.usingDefaultPassword() ? "true" : "false");
  out += buf;
  snprintf(buf, sizeof(buf), ",\"air\":%.1f,\"air_max\":%d", (double)_push_air.percent(uptimeMinute()),
           ROOM_PUSH_AIRTIME_PCT);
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
  // the room's own identity: pushed to every member
  return storePost(self_id, full) ? NULL : "Записът във флаш паметта не успя";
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
