#include "ClientACL.h"

static File openWrite(FILESYSTEM* _fs, const char* filename) {
  #if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    _fs->remove(filename);
    return _fs->open(filename, FILE_O_WRITE);
  #elif defined(RP2040_PLATFORM)
    return _fs->open(filename, "w");
  #else
    return _fs->open(filename, "w", true);
  #endif
}

void ClientACL::load(FILESYSTEM* fs, const mesh::LocalIdentity& self_id) {
  _fs = fs;
  num_clients = 0;
  if (!_fs) return;
  if (!_fs->exists("/s_contacts") && _fs->exists("/s_contacts.tmp")) {
    _fs->rename("/s_contacts.tmp", "/s_contacts");
  }
  if (_fs->exists("/s_contacts")) {
  #if defined(RP2040_PLATFORM)
    File file = _fs->open("/s_contacts", "r");
  #else
    File file = _fs->open("/s_contacts");
  #endif
    if (file) {
      while (num_clients < MAX_CLIENTS) {
        ClientInfo c;
        uint8_t pub_key[32];
        uint8_t unused[2];

        memset(&c, 0, sizeof(c));

        bool success = (file.read(pub_key, 32) == 32);
        success = success && (file.read((uint8_t *) &c.permissions, 1) == 1);
        success = success && (file.read((uint8_t *) &c.extra.room.sync_since, 4) == 4);
        success = success && (file.read(unused, 2) == 2);
        success = success && (file.read((uint8_t *)&c.out_path_len, 1) == 1);
        success = success && (file.read(c.out_path, sizeof(c.out_path)) == sizeof(c.out_path));
        success = success && (file.read(c.shared_secret, PUB_KEY_SIZE) == PUB_KEY_SIZE); // will be recalculated below

        if (!success) break; // EOF

        c.id = mesh::Identity(pub_key);
        self_id.calcSharedSecret(c.shared_secret, pub_key);  // recalculate shared secrets in case our private key changed
        clients[num_clients++] = c;
      }
      file.close();
    }
  }
}

void ClientACL::save(FILESYSTEM* fs, bool (*filter)(ClientInfo*)) {
  _fs = fs;
  if (!_fs) return;
  // 1st try: temp file + rename (a power cut keeps the old file). 2nd try, when the FS has no room
  // for two copies: write over /s_contacts directly, like CommonCLI::savePrefs().
  for (int attempt = 0; attempt < 2; attempt++) {
  const char* wpath = attempt == 0 ? "/s_contacts.tmp" : "/s_contacts";
  _fs->remove("/s_contacts.tmp");
  File file = openWrite(_fs, wpath);
  if (file) {
    uint8_t unused[2];
    memset(unused, 0, sizeof(unused));
    bool success = true;
    uint32_t expected = 0;

    for (int i = 0; i < num_clients; i++) {
      auto c = &clients[i];
      if (c->permissions == 0 || c->shared_login || (filter && !filter(c))) continue;    // skip deleted/transient entries, or by filter function

      bool ok = (file.write(c->id.pub_key, 32) == 32);
      ok = ok && (file.write((uint8_t *) &c->permissions, 1) == 1);
      ok = ok && (file.write((uint8_t *) &c->extra.room.sync_since, 4) == 4);
      ok = ok && (file.write(unused, 2) == 2);
      ok = ok && (file.write((uint8_t *)&c->out_path_len, 1) == 1);
      ok = ok && (file.write(c->out_path, sizeof(c->out_path)) == sizeof(c->out_path));
      ok = ok && (file.write(c->shared_secret, PUB_KEY_SIZE) == PUB_KEY_SIZE);

      if (!ok) {
        success = false;
        break; // write failed
      }
      expected += 32 + 1 + 4 + 2 + 1 + sizeof(c->out_path) + PUB_KEY_SIZE;
    }
    file.close();

    if (success) {
    #if defined(RP2040_PLATFORM)
      File check = _fs->open(wpath, "r");
    #else
      File check = _fs->open(wpath);
    #endif
      success = check && ((uint32_t)check.size() == expected);
      if (check) check.close();
    }
    if (success && attempt == 0) {
    #if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM) || defined(RP2040_PLATFORM)
      success = _fs->rename("/s_contacts.tmp", "/s_contacts");
    #else
      success = _fs->rename("/s_contacts.tmp", "/s_contacts");
      if (!success) {
        _fs->remove("/s_contacts");
        success = _fs->rename("/s_contacts.tmp", "/s_contacts");
      }
    #endif
    }
    if (success) return;
    _fs->remove("/s_contacts.tmp");
  }
  }
}

bool ClientACL::clear() {
  if (!_fs) return false; // no filesystem, nothing to clear
  if (_fs->exists("/s_contacts")) {
    _fs->remove("/s_contacts");
  }
  if (_fs->exists("/s_contacts.tmp")) {
    _fs->remove("/s_contacts.tmp");
  }
  memset(clients, 0, sizeof(clients));
  num_clients = 0;
  return true;
}

ClientInfo* ClientACL::getClient(const uint8_t* pubkey, int key_len) {
  if (pubkey == NULL || key_len <= 0 || key_len > PUB_KEY_SIZE) return NULL;
  for (int i = 0; i < num_clients; i++) {
    if (memcmp(pubkey, clients[i].id.pub_key, key_len) == 0) return &clients[i];  // already known
  }
  return NULL;  // not found
}

ClientInfo* ClientACL::putClient(const mesh::Identity& id, uint8_t init_perms, bool shared_login) {
  uint32_t min_time = 0xFFFFFFFF, min_unsaved_time = 0xFFFFFFFF;
  ClientInfo* oldest = NULL;
  ClientInfo* oldest_unsaved = NULL;
  for (int i = 0; i < num_clients; i++) {
    if (id.matches(clients[i].id)) return &clients[i];  // already known
    if (clients[i].isAdmin()) continue;
    if ((clients[i].permissions == 0 || clients[i].shared_login) &&
        (oldest_unsaved == NULL || clients[i].last_activity < min_unsaved_time)) {
      oldest_unsaved = &clients[i];
      min_unsaved_time = oldest_unsaved->last_activity;
    }
    if (oldest == NULL || clients[i].last_activity < min_time) {
      oldest = &clients[i];
      min_time = oldest->last_activity;
    }
  }

  ClientInfo* c;
  if (num_clients < MAX_CLIENTS) {
    c = &clients[num_clients++];
  } else {
    c = oldest_unsaved ? oldest_unsaved : (shared_login ? NULL : oldest);  // evict unsaved entries first, shared logins never evict saved ones
    if (c == NULL) return NULL; // every entry is an admin (or saved), so don't evict
  }
  memset(c, 0, sizeof(*c));
  c->permissions = init_perms;
  c->shared_login = shared_login;
  c->id = id;
  c->out_path_len = OUT_PATH_UNKNOWN;
  return c;
}

bool ClientACL::applyPermissions(const mesh::LocalIdentity& self_id, const uint8_t* pubkey, int key_len, uint8_t perms) {
  ClientInfo* c;
  if ((perms & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST) {  // guest role is not persisted in contacts
    c = getClient(pubkey, key_len);
    if (c == NULL) return false;   // partial pubkey not found

    num_clients--;   // delete from contacts[]
    int i = c - clients;
    while (i < num_clients) {
      clients[i] = clients[i + 1];
      i++;
    }
  } else {
    if (key_len < PUB_KEY_SIZE) return false;   // need complete pubkey when adding/modifying

    mesh::Identity id(pubkey);
    c = putClient(id, 0);
    if (c == NULL) return false; // couldn't put client

    c->permissions = perms;  // update their permissions
    c->shared_login = false;
    self_id.calcSharedSecret(c->shared_secret, pubkey);
  }
  return true;
}
