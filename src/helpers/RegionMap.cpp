#include "RegionMap.h"
#include <helpers/TxtDataHelpers.h>
#include <SHA256.h>

// helper class for region map exporter, we emulate Stream with a safe buffer writer.

class BufStream : public Stream {
public:
  BufStream(char *buf, size_t max_len)
    : _buf(buf), _max_len(max_len), _pos(0) {
    if (_max_len > 0) _buf[0] = 0;
  }

  size_t write(uint8_t c) override {
    if (_pos + 1 >= _max_len) return 0;
    _buf[_pos++] = c;
    _buf[_pos] = 0;
    return 1;
  }

  size_t write(const uint8_t *buffer, size_t size) override {
    size_t written = 0;
    while (written < size) {
      if (!write(buffer[written])) break;
      written++;
    }
    return written;
  }

  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}

  size_t length() const { return _pos; }

private:
  char *_buf;
  size_t _max_len;
  size_t _pos;
};


RegionMap::RegionMap(TransportKeyStore& store) : _store(&store) {
  next_id = 1; num_regions = 0;
  default_id = home_id = 0;
  wildcard.id = wildcard.parent = 0;
  wildcard.flags = 0;  // default behaviour, allow flood and direct
  strcpy(wildcard.name, "*");
}

bool RegionMap::is_name_char(uint8_t c) {
  // accept all alpha-num or accented characters, but exclude most punctuation chars
  return c == '-' || c == '$' || c == '#' || (c >= '0' && c <= '9') || c >= 'A';
}

static const char* skip_hash(const char* name) {
  return *name == '#' ? name + 1 : name;
}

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

bool RegionMap::load(FILESYSTEM* _fs, const char* path) {
  if (!_fs) return false;
  const char* target = path ? path : "/regions2";
  char tmp_path[96];
  int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", target);
  if (tn > 0 && (size_t)tn < sizeof(tmp_path)) {
    if (!_fs->exists(target) && _fs->exists(tmp_path)) {
      _fs->rename(tmp_path, target);
    }
  }

  if (_fs->exists(target)) {
  #if defined(RP2040_PLATFORM)
    File file = _fs->open(target, "r");
  #else
    File file = _fs->open(target);
  #endif

    if (file) {
      uint8_t pad[128];

      num_regions = 0; next_id = 1;
      default_id = home_id = 0;

      bool success = file.read(pad, 3) == 3;  // reserved header
      success = success && file.read((uint8_t *) &default_id, sizeof(default_id)) == sizeof(default_id);
      success = success && file.read((uint8_t *) &home_id, sizeof(home_id)) == sizeof(home_id);
      uint8_t wildcard_flags = 0;
      static_assert(sizeof(wildcard_flags) == sizeof(wildcard.flags), "wildcard flags size");
      success = success && file.read((uint8_t *) &wildcard_flags, sizeof(wildcard_flags)) == sizeof(wildcard_flags);
      success = success && file.read((uint8_t *) &next_id, sizeof(next_id)) == sizeof(next_id);

      if (success) {
        // header read: these flags stay even if a region entry below is damaged (do not open up flooding)
        wildcard.flags = wildcard_flags;
        while (num_regions < MAX_REGION_ENTRIES) {
          auto r = &regions[num_regions];

          int n = file.read((uint8_t *) &r->id, sizeof(r->id));
          if (n == 0) break;  // clean EOF
          success = (n == sizeof(r->id));
          success = success && file.read((uint8_t *) &r->parent, sizeof(r->parent)) == sizeof(r->parent);
          success = success && file.read((uint8_t *) r->name, sizeof(r->name)) == sizeof(r->name);
          success = success && file.read((uint8_t *) &r->flags, sizeof(r->flags)) == sizeof(r->flags);
          success = success && file.read(pad, sizeof(pad)) == sizeof(pad);

          if (!success) break;  // partial read or corruption

          r->name[sizeof(r->name) - 1] = '\0';
          if (r->id == 0) continue;  // skip invalid id
          if (r->id >= next_id) {    // make sure next_id is valid
            next_id = r->id == 0xFFFF ? 0xFFFF : r->id + 1;
          }
          num_regions++;
        }
      }
      file.close();
      if (!success) {
        num_regions = 0;
        next_id = 1;
        home_id = 0;
        default_id = 0;
      }
      return success;
    }
  }
  return false;  // failed
}

bool RegionMap::save(FILESYSTEM* _fs, const char* path) {
  if (!_fs) return false;
  const char* target = path ? path : "/regions2";
  char tmp_path[96];
  int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", target);
  if (tn < 0 || (size_t)tn >= sizeof(tmp_path)) return false;

  // 1st try: temp file + rename (a power cut keeps the old file). 2nd try, when the FS has no room
  // for two copies: write over the target directly, like CommonCLI::savePrefs().
  for (int attempt = 0; attempt < 2; attempt++) {
  const char* wpath = attempt == 0 ? tmp_path : target;
  _fs->remove(tmp_path);
  File file = openWrite(_fs, wpath);
  if (file) {
    uint8_t pad[128];
    memset(pad, 0, sizeof(pad));

    bool success = file.write(pad, 3) == 3;  // reserved header
    success = success && file.write((uint8_t *) &default_id, sizeof(default_id)) == sizeof(default_id);
    success = success && file.write((uint8_t *) &home_id, sizeof(home_id)) == sizeof(home_id);
    success = success && file.write((uint8_t *) &wildcard.flags, sizeof(wildcard.flags)) == sizeof(wildcard.flags);
    success = success && file.write((uint8_t *) &next_id, sizeof(next_id)) == sizeof(next_id);
    uint32_t expected = 3 + sizeof(default_id) + sizeof(home_id) + sizeof(wildcard.flags) + sizeof(next_id);

    if (success) {
      for (int i = 0; i < num_regions; i++) {
        auto r = &regions[i];

        success = file.write((uint8_t *) &r->id, sizeof(r->id)) == sizeof(r->id);
        success = success && file.write((uint8_t *) &r->parent, sizeof(r->parent)) == sizeof(r->parent);
        success = success && file.write((uint8_t *) r->name, sizeof(r->name)) == sizeof(r->name);
        success = success && file.write((uint8_t *) &r->flags, sizeof(r->flags)) == sizeof(r->flags);
        success = success && file.write(pad, sizeof(pad)) == sizeof(pad);
        if (!success) break; // write failed
        expected += sizeof(r->id) + sizeof(r->parent) + sizeof(r->name) + sizeof(r->flags) + sizeof(pad);
      }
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
      success = _fs->rename(tmp_path, target);
    #else
      success = _fs->rename(tmp_path, target);
      if (!success) {
        _fs->remove(target);
        success = _fs->rename(tmp_path, target);
      }
    #endif
    }
    if (success) return true;
    _fs->remove(tmp_path);
  }
  }
  return false;  // failed
}

RegionEntry* RegionMap::putRegion(const char* name, uint16_t parent_id, uint16_t id) {
  if (!name || !name[0]) return NULL;

  const char* sp = name;  // check for illegal name chars
  while (*sp) {
    if (!is_name_char(*sp)) return NULL;   // error
    sp++;
  }

  char norm[sizeof(regions[0].name)];
  StrHelper::strncpy(norm, name, sizeof(norm));

  auto region = findByName(norm);
  if (region) {
    if (region->id == parent_id) return NULL;   // ERROR: invalid parent!

    // prevent multi-node parent cycles
    uint16_t anc_id = parent_id;
    for (int steps = 0; anc_id != 0 && steps < num_regions; steps++) {
      if (anc_id == region->id) return NULL;
      RegionEntry* anc = findById(anc_id);
      if (anc == NULL) break;
      anc_id = anc->parent;
    }

    region->parent = parent_id;   // re-parent / move this region in the hierarchy
  } else {
    if (num_regions >= MAX_REGION_ENTRIES) return NULL;  // full! (also when a specific id is given, else regions[] overflows)

    uint16_t new_id = id;
    if (new_id == 0) {
      if (next_id == 0 || findById(next_id) != NULL) return NULL;
      new_id = next_id;
      next_id = (next_id == 0xFFFF) ? 0 : next_id + 1;
    } else {
      if (findById(new_id) != NULL) return NULL;
      if (new_id >= next_id) {
        next_id = (new_id == 0xFFFF) ? 0xFFFF : new_id + 1;
      }
    }

    region = &regions[num_regions++];   // alloc new RegionEntry
    region->flags = REGION_DENY_FLOOD;     // DENY by default
    region->id = new_id;
    StrHelper::strncpy(region->name, norm, sizeof(region->name));
    region->parent = parent_id;
  }
  return region;
}

int RegionMap::getTransportKeysFor(const RegionEntry& src, TransportKey dest[], int max_num) {
  if (max_num <= 0) return 0;
  int num;
  if (src.name[0] == '$') {   // private region
    num = _store->loadKeysFor(src.id, dest, max_num);
  } else if (src.name[0] == '#') {   // auto hashtag region
    _store->getAutoKeyFor(src.id, src.name, dest[0]);
    num = 1;
  } else {   // new: implicit auto hashtag region
    char tmp[sizeof(src.name)+1];
    tmp[0] = '#';
    StrHelper::strncpy(&tmp[1], src.name, sizeof(tmp) - 1);
    _store->getAutoKeyFor(src.id, tmp, dest[0]);
    num = 1;
  }
  return num;
}

RegionEntry* RegionMap::findMatch(mesh::Packet* packet, uint8_t mask) {
  if (packet->transport_codes[0] == 0) return (wildcard.flags & mask) == 0 ? &wildcard : NULL;
  for (int i = 0; i < num_regions; i++) {
    auto region = &regions[i];
    if ((region->flags & mask) == 0) {   // does region allow this? (per 'mask' param)
      TransportKey keys[4];
      int num = getTransportKeysFor(*region, keys, 4);
      for (int j = 0; j < num; j++) {
        uint16_t code = keys[j].calcTransportCode(packet);
        if (packet->transport_codes[0] == code) {   // a match!!
          return region;
        }
      }
    }
  }
  return NULL;  // no matches
}

RegionEntry* RegionMap::findByName(const char* name) {
  if (strcmp(name, "*") == 0) return &wildcard;

  if (*name == '#') { name++; }  // ignore the '#' when matching by name
  for (int i = 0; i < num_regions; i++) {
    auto region = &regions[i];
    if (strcmp(name, skip_hash(region->name)) == 0) return region;
  }
  return NULL;  // not found
}

RegionEntry* RegionMap::findByNamePrefix(const char* prefix) {
  if (strcmp(prefix, "*") == 0) return &wildcard;

  if (*prefix == '#') { prefix++; }  // ignore the '#' when matching by name
  RegionEntry* partial = NULL;
  for (int i = 0; i < num_regions; i++) {
    auto region = &regions[i];
    if (strcmp(prefix, skip_hash(region->name)) == 0) return region;  // is a complete match, preference this one
    if (strncmp(prefix, skip_hash(region->name), strlen(prefix)) == 0) {   // (strncmp: stop at the name's terminator)
      partial = region;
    }
  }
  return partial;
}

RegionEntry* RegionMap::findById(uint16_t id) {
  if (id == 0) return &wildcard;   // special root Region

  for (int i = 0; i < num_regions; i++) {
    auto region = &regions[i];
    if (region->id == id) return region;
  }
  return NULL;  // not found
}

RegionEntry* RegionMap::getHomeRegion() {
  return findById(home_id);
}

void RegionMap::setHomeRegion(const RegionEntry* home) {
  home_id = home ? home->id : 0;
}

RegionEntry* RegionMap::getDefaultRegion() {
  return default_id == 0 ? NULL : findById(default_id);
}

void RegionMap::setDefaultRegion(const RegionEntry* def) {
  default_id = def ? def->id : 0;
}

bool RegionMap::removeRegion(const RegionEntry& region) {
  if (region.id == 0) return false;  // failed (cannot remove the wildcard Region)

  int i;     // first check region has no child regions
  for (i = 0; i < num_regions; i++) {
    if (regions[i].parent == region.id) return false;   // failed (must remove child Regions first)
  }

  i = 0;
  while (i < num_regions) {
    if (region.id == regions[i].id) break;
    i++;
  }
  if (i >= num_regions) return false;  // failed (not found)

  num_regions--;    // remove from regions array
  while (i < num_regions) {
    regions[i] = regions[i + 1];
    i++;
  }
  return true;  // success
}

bool RegionMap::clear() {
  num_regions = 0;
  return true;  // success
}

void RegionMap::printChildRegions(int indent, const RegionEntry* parent, Stream& out) const {
  if (indent > MAX_REGION_ENTRIES) return;

  for (int i = 0; i < indent; i++) {
    out.print(' ');
  }

  if (parent->flags & REGION_DENY_FLOOD) {
    out.printf("%s%s\n", skip_hash(parent->name), parent->id == home_id ? "^" : "");
  } else {
    out.printf("%s%s F\n", skip_hash(parent->name), parent->id == home_id ? "^" : "");
  }

  for (int i = 0; i < num_regions; i++) {
    auto r = &regions[i];
    if (r->id == 0) continue;
    if (r->parent == parent->id) {
      printChildRegions(indent + 1, r, out);
    }
  }
}

void RegionMap::exportTo(Stream& out) const {
  printChildRegions(0, &wildcard, out);   // recursive
}

size_t RegionMap::exportTo(char *dest, size_t max_len) const {
  if (!dest || max_len == 0) return 0;

  BufStream bs(dest, max_len);
  exportTo(bs);              // ← reuse existing logic
  return bs.length();
}

int RegionMap::exportNamesTo(char *dest, int max_len, uint8_t mask, bool invert) {
  if (dest == NULL || max_len <= 0) return 0;
  char *dp = dest;
  
  // Check wildcard region
  bool wildcard_matches = invert ? (wildcard.flags & mask) : !(wildcard.flags & mask);
  if (wildcard_matches) {
    if (max_len >= 3) {
      *dp++ = '*';
      *dp++ = ',';
    } else if (max_len == 2) {
      *dp++ = '*';
    }
  }

  for (int i = 0; i < num_regions; i++) {
    auto region = &regions[i];
    
    // Check if region matches the filter criteria
    bool region_matches = invert ? (region->flags & mask) : !(region->flags & mask);
    
    if (region_matches) {
      int len = strlen(skip_hash(region->name));
      if ((dp - dest) + len + 2 < max_len) {   // only append if name will fit
        memcpy(dp, skip_hash(region->name), len);
        dp += len;
        *dp++ = ',';
      }
    }
  }

  if (dp > dest && *(dp - 1) == ',') { dp--; }   // don't include trailing comma

  *dp = 0;  // set null terminator
  return dp - dest;   // return length
}
