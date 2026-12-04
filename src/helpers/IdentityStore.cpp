#include "IdentityStore.h"

bool IdentityStore::load(const char *name, mesh::LocalIdentity& id) {
  bool loaded = false;
  char filename[40];
  sprintf(filename, "%s/%s.id", _dir, name);
  if (_fs->exists(filename)) {
#if defined(RP2040_PLATFORM)
    File file = _fs->open(filename, "r");
#else
    File file = _fs->open(filename);
#endif
    if (file) {
      loaded = id.readFrom(file);
      file.close();
    }
  }
  return loaded;
}

bool IdentityStore::load(const char *name, mesh::LocalIdentity& id, char display_name[], int max_name_sz) {
  bool loaded = false;
  char filename[40];
  sprintf(filename, "%s/%s.id", _dir, name);
  if (_fs->exists(filename)) {
#if defined(RP2040_PLATFORM)
    File file = _fs->open(filename, "r");
#else
    File file = _fs->open(filename);
#endif
    if (file) {
      loaded = id.readFrom(file);

      int n = max_name_sz;   // up to 32 bytes
      if (n > 32) n = 32;
      file.read((uint8_t *) display_name, n);
      display_name[n - 1] = 0;  // ensure null terminator

      file.close();
    }
  }
  return loaded;
}

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
// Write to <file>.tmp and rename over the old file (atomic in LittleFS), so a full flash or power
// loss mid-save cannot destroy the existing private key. Returns false if the tmp path can't be used.
static bool saveViaTmp(FILESYSTEM* fs, const char* filename, const mesh::LocalIdentity& id, const char* display_name) {
  char tmpname[48];
  snprintf(tmpname, sizeof(tmpname), "%s.tmp", filename);
  fs->remove(tmpname);
  File f = fs->open(tmpname, FILE_O_WRITE);
  if (!f) return false;
  bool ok = id.writeTo(f);
  if (ok && display_name) {
    uint8_t tmp[32];
    memset(tmp, 0, sizeof(tmp));
    size_t n = strlen(display_name);
    if (n > sizeof(tmp)-1) n = sizeof(tmp)-1;
    memcpy(tmp, display_name, n);
    ok = f.write(tmp, sizeof(tmp)) == sizeof(tmp);
  }
  f.close();
  if (ok) {
    if (fs->rename(tmpname, filename)) return true;
  }
  fs->remove(tmpname);   // no room for a second copy: caller rewrites in place
  return false;
}
#endif

bool IdentityStore::save(const char *name, const mesh::LocalIdentity& id) {
  char filename[40];
  sprintf(filename, "%s/%s.id", _dir, name);

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  if (saveViaTmp(_fs, filename, id, nullptr)) return true;
  _fs->remove(filename);
  File file = _fs->open(filename, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File file = _fs->open(filename, "w");
#else
  File file = _fs->open(filename, "w", true);
#endif
  if (file) {
    bool success = id.writeTo(file);
    file.close();
    MESH_DEBUG_PRINTLN("IdentityStore::save() write - %s", success ? "OK" : "Err");
    return success;
  }
  MESH_DEBUG_PRINTLN("IdentityStore::save() failed");
  return false;
}

bool IdentityStore::save(const char *name, const mesh::LocalIdentity& id, const char display_name[]) {
  char filename[40];
  sprintf(filename, "%s/%s.id", _dir, name);

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  if (saveViaTmp(_fs, filename, id, display_name)) return true;
  _fs->remove(filename);
  File file = _fs->open(filename, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File file = _fs->open(filename, "w");
#else
  File file = _fs->open(filename, "w", true);
#endif
  if (file) {
    bool success = id.writeTo(file);

    uint8_t tmp[32];
    memset(tmp, 0, sizeof(tmp));
    int n = strlen(display_name);
    if (n > sizeof(tmp)-1) n = sizeof(tmp)-1;
    memcpy(tmp, display_name, n);
    success = success && file.write(tmp, sizeof(tmp)) == sizeof(tmp);

    file.close();
    return success;
  }
  return false;
}
