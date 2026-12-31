#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

// The people invited to a web room server (docs/room_server_web.md), and the recently heard
// adverts the admin picks them from. No Arduino dependency.

#define ROOM_MAX_MEMBERS   32
#define ROOM_NAME_SIZE     32
#define ROOM_HEARD_MAX     32

struct RoomMember {
  uint8_t key[32];
  char    name[ROOM_NAME_SIZE];
  uint8_t blocked;
};
static_assert(sizeof(RoomMember) == 65, "member record size is part of the file format");

struct RoomMembers {
  uint8_t    invite = 1;       // only members (and the admin) may log in
  uint8_t    count = 0;
  RoomMember list[ROOM_MAX_MEMBERS];
  uint32_t   packs = 0;        // bit i: list[i] reads packed text (helpers/TextPack.h), told at login
  uint32_t   readonly = 0;     // bit i: list[i] may read, not post (`setperm <key> 1`)
  uint32_t   multis = 0;       // bit i: list[i] reads several posts in one message (helpers/RoomMulti.h)
  static_assert(ROOM_MAX_MEMBERS <= 32, "one bit per member");

  bool packsText(int i) const { return (packs >> i) & 1; }
  // true when it changed
  bool setPacksText(int i, bool on) {
    if (packsText(i) == on) return false;
    packs ^= 1UL << i;
    return true;
  }

  bool readsMulti(int i) const { return (multis >> i) & 1; }
  bool setReadsMulti(int i, bool on) {
    if (readsMulti(i) == on) return false;
    multis ^= 1UL << i;
    return true;
  }

  bool isReadOnly(int i) const { return (readonly >> i) & 1; }
  bool setReadOnly(int i, bool on) {
    if (isReadOnly(i) == on) return false;
    readonly ^= 1UL << i;
    return true;
  }

  int find(const uint8_t* key) const {
    for (int i = 0; i < count; i++) if (memcmp(list[i].key, key, 32) == 0) return i;
    return -1;
  }
  // Adds or renames. Returns the index, -1 when the list is full.
  int add(const uint8_t* key, const char* name) {
    int i = find(key);
    if (i < 0) {
      if (count >= ROOM_MAX_MEMBERS) return -1;
      i = count++;
      memset(&list[i], 0, sizeof(list[i]));
      memcpy(list[i].key, key, 32);
      setPacksText(i, false);
      setReadsMulti(i, false);
      setReadOnly(i, false);
    }
    if (name && name[0]) {
      strncpy(list[i].name, name, ROOM_NAME_SIZE - 1);
      list[i].name[ROOM_NAME_SIZE - 1] = 0;
    }
    return i;
  }
  bool remove(const uint8_t* key) {
    int i = find(key);
    if (i < 0) return false;
    uint32_t below = (1UL << i) - 1;
    packs = (packs & below) | ((packs >> 1) & ~below);   // the bits move with their members
    readonly = (readonly & below) | ((readonly >> 1) & ~below);
    multis = (multis & below) | ((multis >> 1) & ~below);
    for (; i < count - 1; i++) list[i] = list[i + 1];
    count--;
    return true;
  }
};

// The route back along a flood packet's path: the same hops, last one first. `path_len` is the packet's
// encoded length (hash size in the top 2 bits, hop count below), which is also what is returned.
inline uint8_t roomReversePath(uint8_t* dest, const uint8_t* src, uint8_t path_len) {
  int size = (path_len >> 6) + 1, hops = path_len & 63;
  for (int i = 0; i < hops; i++) memcpy(&dest[i * size], &src[(hops - 1 - i) * size], size);
  return path_len;
}

struct RoomHeard {
  uint8_t       key[32];
  char          name[ROOM_NAME_SIZE];
  uint8_t       type;          // ADV_TYPE_*, 0 = not known
  uint8_t       tried;         // asked to log in and was refused
  unsigned long at;            // millis(), 0 = empty slot
};

struct RoomHeardList {
  RoomHeard items[ROOM_HEARD_MAX] = {};

  const RoomHeard* find(const uint8_t* key) const {
    for (int i = 0; i < ROOM_HEARD_MAX; i++) if (items[i].at && memcmp(items[i].key, key, 32) == 0) return &items[i];
    return nullptr;
  }
  // The entry for `key`: the one there is, else an empty one, else the oldest.
  RoomHeard& put(const uint8_t* key, unsigned long now) {
    int slot = -1;
    for (int i = 0; i < ROOM_HEARD_MAX && slot < 0; i++) {
      if (items[i].at && memcmp(items[i].key, key, 32) == 0) slot = i;
    }
    if (slot < 0) {
      slot = 0;
      for (int i = 0; i < ROOM_HEARD_MAX; i++) {
        if (!items[i].at) { slot = i; break; }
        if (now - items[i].at > now - items[slot].at) slot = i;
      }
      memset(&items[slot], 0, sizeof(items[slot]));
      memcpy(items[slot].key, key, 32);
    }
    items[slot].at = now ? now : 1;
    return items[slot];
  }
};
