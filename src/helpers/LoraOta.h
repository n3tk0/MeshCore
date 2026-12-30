#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <SHA256.h>

extern "C" {
#include <detools.h>
}

// Firmware update over LoRa: an admin sends a delta (detools sequential patch, heatshrink 8/7) made
// from the firmware this node runs to the new one. Only requests heard with no hop between are taken
// (the caller checks that). The patch is applied while it arrives; the new image is checked against
// its SHA-256 before the node boots into it.
//
// Request (after the 4 byte REQ timestamp): [OTA_REQ_TYPE][op][args]
// Reply   (after the 4 byte tag):           [op][status][data]
//   INFO   -> [platform][state][flags][img_size u32][img_sha 32][max_new u32][max_in_place u32][ident...]
//             flags: OTA_FLAG_ENABLED (`set ota on`), OTA_FLAG_UNCONFIRMED (new image not confirmed yet),
//                    OTA_FLAG_FSK (the radio can run the side channel in GFSK, see BEGIN),
//                    OTA_FLAG_RESCUE (this is the rescue firmware: img_size 0, the delta is made from nothing,
//                    i.e. the whole new image), OTA_FLAG_RESCUE_OK (the rescue firmware is installed),
//                    OTA_FLAG_RESCUE_CAN (BEGIN takes OTA_BEGIN_RESCUE)
//             max_in_place: a bigger image (up to this) only goes "in place", see OTA_BEGIN_IN_PLACE
//   BEGIN  [patch_size u32][new_size u32][new_sha 32][old_sha 32][chunk u8]
//          [freq_khz u32][bw_hz u32][sf][cr][timeout_s u16][flags u8] -> [chunk u8]
//          freq_khz 0 = stay on the current radio settings
//          sf 0 = GFSK (only when INFO has OTA_FLAG_FSK): bw_hz is then the bit rate in bit/s, cr unused
//          (see helpers/radiolib/SX126xFsk.h). Firmware before that answers OTA_ERR_BAD_ARG: the admin uses LoRa.
//          flags OTA_BEGIN_IN_PLACE: the admin agrees to an image bigger than max_new. The node keeps the
//          delta and the end of the new image; the start is made again in RAM just before the reboot.
//          A power cut while it copies leaves no firmware: someone has to go there (USB / BLE DFU), unless the
//          rescue firmware is installed (the bootloader starts it then).
//          flags OTA_BEGIN_RESCUE: the image is the rescue firmware (nRF52, see helpers/nrf52/OtaStage.h), the
//          delta made from nothing (old_sha = SHA-256 of no bytes); END writes it to its place, no reboot.
//          the same BEGIN for a paused update goes on from where it stopped (STATUS says where)
//   DATA   [seq u16][chunk bytes]                                    -> no reply
//          a piece ahead of next_seq (up to OTA_SACK_SLOTS - 1 ahead) is kept and used once the ones before it came
//   STATUS                                                           -> [state][next_seq u16][received u32][written u32]
//                                                                       [sack u32] (OTA_FLAG_SACK)
//          sack bit i: piece next_seq + 1 + i is kept already (the admin sends only the missing ones again)
//   END    (all data sent)                                           -> boots into the new image when status is OK
//          OTA_ERR_LOW_BATTERY: the battery is too low for the copy; the update is paused (BEGIN goes on)
//   ABORT                                                            -> back to idle and the normal radio settings
//   PAUSE  (the admin waits for its time on air)                     -> back to the normal radio settings, progress
//          kept for OTA_PAUSE_KEEP_MS (any request of the admin starts that again), BEGIN goes on

#define OTA_REQ_TYPE           0x40

#define OTA_OP_INFO            1
#define OTA_OP_BEGIN           2
#define OTA_OP_DATA            3
#define OTA_OP_STATUS          4
#define OTA_OP_END             5
#define OTA_OP_ABORT           6
#define OTA_OP_PAUSE           7

#define OTA_OK                 0
#define OTA_ERR_STATE          1
#define OTA_ERR_TOO_BIG        2
#define OTA_ERR_PATCH          3
#define OTA_ERR_HASH           4
#define OTA_ERR_UNSUPPORTED    5
#define OTA_ERR_FLASH          6
#define OTA_ERR_BUSY           7
#define OTA_ERR_NOT_DIRECT     8
#define OTA_ERR_BAD_ARG        9
#define OTA_ERR_OLD_IMAGE      10   // the delta was made from other firmware than this node runs
#define OTA_ERR_BAD_IMAGE      11   // the new image is not an app for this board
#define OTA_ERR_DISABLED       12   // `set ota on` first
#define OTA_ERR_NO_RAM         13   // in place: not enough RAM for the start of the new image
#define OTA_ERR_LOW_BATTERY    14   // at END: too little battery for the copy; paused, go on with BEGIN later

#define OTA_BEGIN_IN_PLACE     0x01
#define OTA_BEGIN_RESCUE       0x02

// SHA-256 of no bytes: the old image of a delta for the rescue firmware (OTA_BEGIN_RESCUE) and of one the rescue
// firmware takes (its INFO says img_size 0 and this hash)
static const uint8_t OTA_NOTHING_SHA[32] = {
  0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24,
  0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c, 0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55 };

#define OTA_STATE_IDLE         0
#define OTA_STATE_RECEIVING    1
#define OTA_STATE_READY        2    // new image written and checked, about to boot into it
#define OTA_STATE_FAILED       3
#define OTA_STATE_PAUSED       4    // the admin went quiet: back on the normal radio, progress kept a while

#define OTA_FLAG_ENABLED       0x01
#define OTA_FLAG_UNCONFIRMED   0x02
#define OTA_FLAG_FSK           0x04
#define OTA_FLAG_RESCUE        0x08
#define OTA_FLAG_RESCUE_OK     0x10
#define OTA_FLAG_RESCUE_CAN    0x20
#define OTA_FLAG_SACK          0x40   // keeps pieces that come out of order, STATUS says which (sack)

#define OTA_FSK_MIN_BPS        4800
#define OTA_FSK_MAX_BPS        250000   // SX126x: deviation (0.35 x rate) + rate/2 must stay <= 250 kHz

#define OTA_PLATFORM_NONE      0
#define OTA_PLATFORM_NRF52     1
#define OTA_PLATFORM_ESP32     2

#define OTA_MIN_CHUNK          16
#define OTA_MAX_CHUNK          240   // LoRa: the app sends 136 or 160; Bluetooth: up to 239 in a 244-byte piece
#define OTA_SACK_SLOTS         32    // pieces kept out of order (malloc'ed on the first one, freed when the session stops)
#define OTA_SACK_MAX_CHUNK     168   // the biggest piece LoRa carries; bigger ones (Bluetooth, in order anyway) are not kept
#define OTA_DEFAULT_TIMEOUT    60    // seconds with nothing from the admin before the session is dropped
#define OTA_MAX_TIMEOUT        600
#define OTA_SIDE_FIRST_MS      55000 // after a BEGIN that moves to the side channel: nothing heard there in this long
                                     // (the admin could not switch, or does not hear us, e.g. GFSK too weak): paused at once.
                                     // Longer than an admin whose BEGIN reply got lost takes to come anyway (2 x 20 s + 3.5 s)
#define OTA_PAUSE_KEEP_MS      (30 * 60 * 1000UL)   // a paused update can go on for this long

class OtaTarget {
public:
  virtual uint8_t platform() const = 0;
  virtual uint32_t imageSize() = 0;                                   // the running firmware, as in its .bin
  virtual bool readImage(uint32_t offset, uint8_t* dest, size_t len) = 0;
  virtual uint32_t maxNewSize() = 0;
  virtual bool beginNew(uint32_t size) = 0;
  // In place (an image too big for maxNewSize): the delta is kept (writePatch), writeNew drops the
  // first headSize() bytes, readNew only reads from there on. commitInPlace() gets those bytes made again.
  virtual uint32_t maxInPlaceSize() { return 0; }
  virtual bool beginInPlace(uint32_t size, uint32_t patch_size) { return false; }
  virtual uint32_t headSize() { return 0; }                           // 0: not in place
  virtual bool writePatch(const uint8_t* src, size_t len) { return false; }   // sequential
  virtual bool readPatch(uint32_t offset, uint8_t* dest, size_t len) { return false; }
  virtual void commitInPlace(const uint8_t* head) { }                 // no return when it works
  virtual bool writeNew(const uint8_t* src, size_t len) = 0;         // sequential, from offset 0
  virtual bool finishNew() = 0;                                       // everything written: flush
  virtual bool readNew(uint32_t offset, uint8_t* dest, size_t len) = 0;
  virtual void abortNew() = 0;
  virtual bool newLooksBootable() { return true; }                    // e.g. an image for another chip
  virtual bool isUnconfirmed() { return false; }                      // booted into a new image, not yet confirmed
  virtual void confirm() { }                                          // the new image works: keep it
  virtual void commit() = 0;                                          // boot into the new image; no return when it works
  virtual bool commitSide() { return false; }                         // a side image (OTA_BEGIN_RESCUE): put in place, true when it is
  virtual bool fromNothing() { return false; }                        // imageSize() 0 is right: deltas come from no bytes
};

struct OtaRadioParams {
  float freq, bw;   // MHz, kHz (GFSK: bw is the bit rate in kbps)
  uint8_t sf, cr;   // sf 0: GFSK
};

typedef bool (*OtaRadioCheck)(void* ctx, const OtaRadioParams& p);   // can this node's radio do it?
typedef bool (*OtaPowerCheck)(void* ctx);                            // enough power to copy the new image?
// A place to keep the SHA-256 of the running image over restarts (hashing it again costs seconds of flash reads).
// load: fill sha[32] for an image of img_size bytes, false when nothing valid is kept for exactly this image.
// save: keep it. The owner of the callbacks decides what "exactly this image" means (e.g. a build key).
typedef bool (*OtaShaLoad)(void* ctx, uint32_t img_size, uint8_t* sha);
typedef void (*OtaShaSave)(void* ctx, uint32_t img_size, const uint8_t* sha);
// drop: forget what is kept (a hash that turned out to be wrong, e.g. after an incremental local build).
typedef void (*OtaShaDrop)(void* ctx);

class LoraOta {
public:
  enum Action { ACT_NONE, ACT_SIDE_RADIO, ACT_RESTORE_RADIO, ACT_COMMIT };

private:
  OtaTarget* _target;
  OtaTarget* _side_target;            // OTA_BEGIN_RESCUE: the rescue firmware's place (NULL: not taken)
  OtaTarget* _t;                      // the session's target: _target, or _side_target
  uint8_t _info_flags;                // more INFO flags, from the owner (OTA_FLAG_RESCUE...)
  const char* _ident;
  uint8_t _state, _err, _chunk;
  uint8_t _owner[8];
  uint32_t _patch_size, _new_size, _received, _written, _from_pos;
  uint16_t _next_seq;
  uint8_t _new_sha[32];
  uint32_t _img_size;
  uint8_t _img_sha[32];
  bool _img_sha_ok;
  unsigned long _last_activity;
  uint32_t _timeout_ms;
  Action _action;
  OtaRadioParams _side;
  bool _on_side;
  bool _enabled;
  bool _fsk_ok;
  unsigned long _paused_at;
  OtaRadioCheck _radio_check;
  void* _radio_ctx;
  OtaPowerCheck _power_check;
  void* _power_ctx;
  OtaShaLoad _sha_load;
  OtaShaSave _sha_save;
  OtaShaDrop _sha_drop;
  bool _img_sha_kept;   // _img_sha came from the store, not from hashing the image
  void* _sha_ctx;
  detools_apply_patch_t _patch;
  SHA256 _out_sha;                    // of the new image as the patch makes it (in place: the start is not kept)
  uint8_t* _head;                     // in place, at commit: the start of the new image made again
  uint32_t _head_pos;
  uint8_t* _ooo;                      // OTA_SACK_SLOTS pieces that came ahead of _next_seq (NULL: none kept yet)
  uint16_t _ooo_seq[OTA_SACK_SLOTS];  // which piece each slot holds
  uint32_t _ooo_used;                 // bit per slot: holds a piece
  bool _side_unheard;                 // moved to the side channel by a BEGIN, no request from the admin there yet

  static uint32_t getU32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
  static uint16_t getU16(const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }
  static void putU32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }
  static void putU16(uint8_t* p, uint16_t v) { memcpy(p, &v, 2); }

  uint32_t fromSize() const { return _t == _target ? _img_size : 0; }   // a side image comes from nothing

  static int fromRead(void* arg, uint8_t* buf, size_t size) {
    LoraOta* self = (LoraOta*) arg;
    if (self->_from_pos + size > self->fromSize()) return -1;
    if (!self->_t->readImage(self->_from_pos, buf, size)) return -1;
    self->_from_pos += size;
    return 0;
  }
  static int fromSeek(void* arg, int offset) {
    LoraOta* self = (LoraOta*) arg;
    int64_t pos = (int64_t)self->_from_pos + offset;
    if (pos < 0 || pos > (int64_t)self->fromSize()) return -1;
    self->_from_pos = (uint32_t) pos;
    return 0;
  }
  static int toWrite(void* arg, const uint8_t* buf, size_t size) {
    LoraOta* self = (LoraOta*) arg;
    if (self->_written + size > self->_new_size) return -1;
    if (!self->_t->writeNew(buf, size)) return -1;
    self->_out_sha.update(buf, size);
    self->_written += size;
    return 0;
  }
  // in place, at commit: the delta again, keeping only the start of the new image
  static int headWrite(void* arg, const uint8_t* buf, size_t size) {
    LoraOta* self = (LoraOta*) arg;
    uint32_t head = self->_t->headSize();
    if (self->_head_pos < head) {
      size_t n = head - self->_head_pos < size ? head - self->_head_pos : size;
      memcpy(&self->_head[self->_head_pos], buf, n);
    }
    self->_head_pos += size;
    return 0;
  }

  bool computeImageSha() {
    if (_img_sha_ok) return true;
    _img_size = _target->imageSize();
    if (_img_size == 0 && !_target->fromNothing()) return false;
    if (_img_size == 0) {   // deltas from no bytes (the rescue firmware): the SHA-256 of nothing, nothing to keep
      memcpy(_img_sha, OTA_NOTHING_SHA, 32);
      _img_sha_ok = true;
      _img_sha_kept = false;
      return true;
    }
    // A kept hash that does not match the image only lets BEGIN accept a delta that then fails the check of
    // the new image at the end, so a wrong one is harmless; the owner's key keeps it strict anyway.
    _img_sha_kept = false;
    if (_sha_load && _sha_load(_sha_ctx, _img_size, _img_sha)) {
      _img_sha_ok = true;
      _img_sha_kept = true;
      return true;
    }
    SHA256 sha;
    uint8_t buf[256];
    for (uint32_t off = 0; off < _img_size; off += sizeof(buf)) {
      size_t n = _img_size - off < sizeof(buf) ? _img_size - off : sizeof(buf);
      if (!_target->readImage(off, buf, n)) return false;
      sha.update(buf, n);
    }
    sha.finalize(_img_sha, 32);
    _img_sha_ok = true;
    if (_sha_save) _sha_save(_sha_ctx, _img_size, _img_sha);
    return true;
  }

  // The kept hash may be of another build (same size, same key): forget it, the next use hashes the image.
  void dropKeptSha() {
    if (!_img_sha_kept) return;
    _img_sha_ok = _img_sha_kept = false;
    if (_sha_drop) _sha_drop(_sha_ctx);
  }

  bool newImageMatches() {
    uint8_t got[32];
    if (_t->headSize() > 0) {   // the start is not kept: what the patch made, checked again at commit
      _out_sha.finalize(got, 32);
      return memcmp(got, _new_sha, 32) == 0;
    }
    SHA256 sha;
    uint8_t buf[256];
    for (uint32_t off = 0; off < _new_size; off += sizeof(buf)) {
      size_t n = _new_size - off < sizeof(buf) ? _new_size - off : sizeof(buf);
      if (!_t->readNew(off, buf, n)) return false;
      sha.update(buf, n);
    }
    sha.finalize(got, 32);
    return memcmp(got, _new_sha, 32) == 0;
  }

  // in place: the start of the new image from the kept delta, then the whole image against its SHA-256
  bool makeHead() {
    uint32_t head = _t->headSize();
    _head = (uint8_t*) malloc(head);
    if (_head == NULL) return false;
    _head_pos = 0;
    _from_pos = 0;
    detools_apply_patch_init(&_patch, fromRead, fromSeek, _patch_size, headWrite, this);
    uint8_t buf[256];
    for (uint32_t off = 0; off < _patch_size; off += sizeof(buf)) {
      size_t n = _patch_size - off < sizeof(buf) ? _patch_size - off : sizeof(buf);
      if (!_t->readPatch(off, buf, n) || detools_apply_patch_process(&_patch, buf, n) < 0) return false;
    }
    if (detools_apply_patch_finalize(&_patch) != (int)_new_size || _head_pos != _new_size) return false;
    SHA256 sha;
    sha.update(_head, head);
    for (uint32_t off = head; off < _new_size; off += sizeof(buf)) {
      size_t n = _new_size - off < sizeof(buf) ? _new_size - off : sizeof(buf);
      if (!_t->readNew(off, buf, n)) return false;
      sha.update(buf, n);
    }
    uint8_t got[32];
    sha.finalize(got, 32);
    return memcmp(got, _new_sha, 32) == 0;
  }

  void freeHead() {
    free(_head);
    _head = NULL;
  }

  void restoreRadio() {
    if (_on_side) _action = ACT_RESTORE_RADIO;
    _on_side = false;
    _side_unheard = false;
  }

  bool held() const { return isActive() || _state == OTA_STATE_PAUSED; }

  void freeOoo() {
    free(_ooo);
    _ooo = NULL;
    _ooo_used = 0;
  }

  // the size of piece seq (the last one may be short); 0 for one past the end
  size_t pieceSize(uint16_t seq) const {
    uint64_t off = (uint64_t)seq * _chunk;
    if (off >= _patch_size) return 0;
    uint32_t left = _patch_size - (uint32_t)off;
    return left < _chunk ? left : _chunk;
  }

  // sack bit i: piece _next_seq + 1 + i is kept
  uint32_t sackBits() const {
    uint32_t bits = 0;
    if (_ooo == NULL) return 0;
    for (int i = 0; i < OTA_SACK_SLOTS - 1; i++) {
      uint16_t seq = (uint16_t)(_next_seq + 1 + i);
      int slot = seq % OTA_SACK_SLOTS;
      if ((_ooo_used & (1UL << slot)) && _ooo_seq[slot] == seq) bits |= 1UL << i;
    }
    return bits;
  }

  void fail(uint8_t err) {
    freeOoo();
    if (_state == OTA_STATE_RECEIVING || _state == OTA_STATE_PAUSED) _t->abortNew();
    _t = _target;
    _state = OTA_STATE_FAILED;
    _err = err;
    restoreRadio();
  }

  int reply(uint8_t* out, uint8_t op, uint8_t status) {
    out[0] = op;
    out[1] = status;
    return 2;
  }

  void setTimeout(uint16_t timeout_s) {
    if (timeout_s == 0) timeout_s = OTA_DEFAULT_TIMEOUT;
    if (timeout_s > OTA_MAX_TIMEOUT) timeout_s = OTA_MAX_TIMEOUT;
    _timeout_ms = (uint32_t)timeout_s * 1000;
  }

  void startSide(bool on, const OtaRadioParams& side) {
    _side_unheard = on;
    if (!on) return;
    _side = side;
    _on_side = true;
    _action = ACT_SIDE_RADIO;
  }

  int handleBegin(const uint8_t* sender_key, const uint8_t* args, size_t len, uint8_t* out, unsigned long now_ms) {
    if (len < 4 + 4 + 32 + 32 + 1 + 4 + 4 + 1 + 1 + 2) return reply(out, OTA_OP_BEGIN, OTA_ERR_BAD_ARG);
    uint32_t patch_size = getU32(&args[0]);
    uint32_t new_size = getU32(&args[4]);
    const uint8_t* new_sha = &args[8];
    const uint8_t* old_sha = &args[40];
    uint8_t chunk = args[72];
    uint32_t freq_khz = getU32(&args[73]);
    uint32_t bw_hz = getU32(&args[77]);
    uint8_t sf = args[81], cr = args[82];
    uint16_t timeout_s = getU16(&args[83]);
    uint8_t begin_flags = len > 85 ? args[85] : 0;

    if (_state == OTA_STATE_RECEIVING || _state == OTA_STATE_READY) {
      // the same BEGIN again (its reply was lost) is answered again; anything else waits for this one
      bool same = memcmp(_owner, sender_key, sizeof(_owner)) == 0 && _patch_size == patch_size && _new_size == new_size
                  && memcmp(_new_sha, new_sha, 32) == 0;
      if (!same) return reply(out, OTA_OP_BEGIN, OTA_ERR_BUSY);
      _last_activity = now_ms;
      int n = reply(out, OTA_OP_BEGIN, OTA_OK);
      out[n++] = _chunk;
      return n;
    }
    if (!_enabled) return reply(out, OTA_OP_BEGIN, OTA_ERR_DISABLED);
    const uint8_t* NOTHING_SHA = OTA_NOTHING_SHA;
    bool side_img = (begin_flags & OTA_BEGIN_RESCUE) != 0;
    if (side_img && _side_target == NULL) return reply(out, OTA_OP_BEGIN, OTA_ERR_UNSUPPORTED);
    bool resume = false;
    if (_state == OTA_STATE_PAUSED) {
      bool own = memcmp(_owner, sender_key, sizeof(_owner)) == 0;
      if (!own) return reply(out, OTA_OP_BEGIN, OTA_ERR_BUSY);
      // pieces bigger than asked (paused over Bluetooth, resumed over LoRa) would not fit: start again
      resume = _patch_size == patch_size && _new_size == new_size && memcmp(_new_sha, new_sha, 32) == 0
               && (side_img ? _t == _side_target && memcmp(old_sha, NOTHING_SHA, 32) == 0
                            : _t == _target && memcmp(old_sha, _img_sha, 32) == 0)
               && _chunk <= chunk;
      if (!resume) {   // the owner starts another update: the paused one is dropped
        _t->abortNew();
        _t = _target;
        _state = OTA_STATE_IDLE;
      }
    }
    if (patch_size == 0 || chunk < OTA_MIN_CHUNK || chunk > OTA_MAX_CHUNK || new_size == 0
        || ((uint64_t)patch_size + chunk - 1) / chunk > 65535) {
      return reply(out, OTA_OP_BEGIN, OTA_ERR_BAD_ARG);
    }
    bool lora = bw_hz >= 7000 && bw_hz <= 500000 && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8;
    bool fsk = _fsk_ok && sf == 0 && bw_hz >= OTA_FSK_MIN_BPS && bw_hz <= OTA_FSK_MAX_BPS;
    if (freq_khz != 0 && !(freq_khz >= 150000 && freq_khz <= 2500000 && (lora || fsk))) {
      return reply(out, OTA_OP_BEGIN, OTA_ERR_BAD_ARG);
    }
    OtaRadioParams side;
    side.freq = (float)freq_khz / 1000.0f;
    side.bw = (float)bw_hz / 1000.0f;
    side.sf = sf;
    side.cr = cr;
    if (freq_khz != 0 && _radio_check && !_radio_check(_radio_ctx, side)) return reply(out, OTA_OP_BEGIN, OTA_ERR_BAD_ARG);
    freeOoo();   // pieces kept out of order belong to the session before (or to its piece size)
    if (resume) {
      setTimeout(timeout_s);
      _last_activity = now_ms;
      _state = OTA_STATE_RECEIVING;
      startSide(freq_khz != 0, side);
      int n = reply(out, OTA_OP_BEGIN, OTA_OK);
      out[n++] = _chunk;
      return n;
    }
    if (side_img) {   // the whole image, from nothing, to its own place: the running firmware is not touched
      if (memcmp(old_sha, NOTHING_SHA, 32) != 0) return reply(out, OTA_OP_BEGIN, OTA_ERR_OLD_IMAGE);
      if (new_size > _side_target->maxNewSize()) return reply(out, OTA_OP_BEGIN, OTA_ERR_TOO_BIG);
      if (!_side_target->beginNew(new_size)) return reply(out, OTA_OP_BEGIN, OTA_ERR_FLASH);
      _t = _side_target;
    } else {
      if (!computeImageSha()) return reply(out, OTA_OP_BEGIN, OTA_ERR_FLASH);
      if (memcmp(old_sha, _img_sha, 32) != 0 && _img_sha_kept) {   // maybe the kept hash is stale: hash again
        dropKeptSha();
        if (!computeImageSha()) return reply(out, OTA_OP_BEGIN, OTA_ERR_FLASH);
      }
      if (memcmp(old_sha, _img_sha, 32) != 0) return reply(out, OTA_OP_BEGIN, OTA_ERR_OLD_IMAGE);
      if (new_size <= _target->maxNewSize()) {
        if (!_target->beginNew(new_size)) return reply(out, OTA_OP_BEGIN, OTA_ERR_FLASH);
      } else if ((begin_flags & OTA_BEGIN_IN_PLACE) && new_size <= _target->maxInPlaceSize()) {
        if (!_target->beginInPlace(new_size, patch_size)) return reply(out, OTA_OP_BEGIN, OTA_ERR_TOO_BIG);
      } else {
        return reply(out, OTA_OP_BEGIN, OTA_ERR_TOO_BIG);
      }
      _t = _target;
    }

    memcpy(_owner, sender_key, sizeof(_owner));
    _patch_size = patch_size;
    _new_size = new_size;
    memcpy(_new_sha, new_sha, 32);
    _chunk = chunk;
    _received = _written = _from_pos = 0;
    _next_seq = 0;
    _out_sha.reset();
    _err = OTA_OK;
    setTimeout(timeout_s);
    _last_activity = now_ms;
    detools_apply_patch_init(&_patch, fromRead, fromSeek, patch_size, toWrite, this);
    _state = OTA_STATE_RECEIVING;
    startSide(freq_khz != 0, side);
    int n = reply(out, OTA_OP_BEGIN, OTA_OK);
    out[n++] = _chunk;
    return n;
  }

  // piece _next_seq: into the patch. False when it is short or the patch / flash failed (then the session failed).
  bool takePiece(const uint8_t* data, size_t n) {
    uint32_t left = _patch_size - _received;
    if (left == 0) return false;
    size_t want = left < _chunk ? left : _chunk;
    if (n < want) return false;
    n = want;                       // the rest is zero padding from the encryption
    if (_t->headSize() > 0 && !_t->writePatch(data, n)) {
      fail(OTA_ERR_FLASH);
      return false;
    }
    int res = detools_apply_patch_process(&_patch, data, n);
    if (res < 0) {
      fail(OTA_ERR_PATCH);
      return false;
    }
    _received += n;
    _next_seq++;
    return true;
  }

  // a piece ahead of _next_seq: kept for later (none when there is no RAM for it: the admin sends it again)
  void keepPiece(uint16_t seq, const uint8_t* data, size_t n) {
    size_t want = pieceSize(seq);
    if (want == 0 || n < want || _chunk > OTA_SACK_MAX_CHUNK) return;
    if (_ooo == NULL) {
      _ooo = (uint8_t*) malloc((size_t)OTA_SACK_SLOTS * _chunk);
      if (_ooo == NULL) return;
      _ooo_used = 0;
    }
    int slot = seq % OTA_SACK_SLOTS;
    memcpy(&_ooo[slot * _chunk], data, want);
    _ooo_seq[slot] = seq;
    _ooo_used |= 1UL << slot;
  }

  void handleData(const uint8_t* args, size_t len) {
    if (_state != OTA_STATE_RECEIVING || len < 2) return;
    uint16_t seq = getU16(args);
    const uint8_t* data = &args[2];
    size_t n = len - 2;
    uint16_t ahead = (uint16_t)(seq - _next_seq);
    if (ahead != 0) {               // an old piece again (wraps to a big number) is dropped, one ahead is kept
      if (ahead < OTA_SACK_SLOTS) keepPiece(seq, data, n);
      return;
    }
    if (!takePiece(data, n)) return;
    // the pieces kept for after this one
    while (_ooo != NULL && _state == OTA_STATE_RECEIVING) {
      int slot = _next_seq % OTA_SACK_SLOTS;
      if (!(_ooo_used & (1UL << slot)) || _ooo_seq[slot] != _next_seq) break;
      _ooo_used &= ~(1UL << slot);
      if (!takePiece(&_ooo[slot * _chunk], pieceSize(_next_seq))) break;
    }
  }

  int handleEnd(uint8_t* out, unsigned long now_ms) {
    if (_state == OTA_STATE_READY) return reply(out, OTA_OP_END, OTA_OK);   // reply was lost, say it again
    if (_state != OTA_STATE_RECEIVING) return reply(out, OTA_OP_END, _state == OTA_STATE_FAILED ? _err : OTA_ERR_STATE);
    if (_received != _patch_size) return reply(out, OTA_OP_END, OTA_ERR_STATE);   // still missing data
    if (_power_check && !_power_check(_power_ctx)) {   // a power cut in the copy is the one risk left: wait
      _state = OTA_STATE_PAUSED;
      _paused_at = now_ms;
      restoreRadio();
      return reply(out, OTA_OP_END, OTA_ERR_LOW_BATTERY);
    }

    int res = detools_apply_patch_finalize(&_patch);
    if (res < 0 || (uint32_t)res != _new_size || _written != _new_size) {
      dropKeptSha();
      fail(OTA_ERR_PATCH);
      return reply(out, OTA_OP_END, _err);
    }
    if (!_t->finishNew()) {
      fail(OTA_ERR_FLASH);
      return reply(out, OTA_OP_END, _err);
    }
    if (!newImageMatches()) {
      dropKeptSha();   // a patch made from another image than the hash says
      fail(OTA_ERR_HASH);
      return reply(out, OTA_OP_END, _err);
    }
    if (!_t->newLooksBootable()) {
      fail(OTA_ERR_BAD_IMAGE);
      return reply(out, OTA_OP_END, _err);
    }
    _state = OTA_STATE_READY;
    _action = ACT_COMMIT;
    return reply(out, OTA_OP_END, OTA_OK);
  }

public:
  LoraOta(OtaTarget* target) : _target(target), _side_target(NULL), _t(target), _info_flags(0), _ident(""), _state(OTA_STATE_IDLE), _err(OTA_OK), _chunk(0),
                               _patch_size(0), _new_size(0), _received(0), _written(0), _from_pos(0),
                               _next_seq(0), _img_size(0), _img_sha_ok(false), _last_activity(0),
                               _timeout_ms(OTA_DEFAULT_TIMEOUT * 1000), _action(ACT_NONE), _on_side(false),
                               _enabled(false), _fsk_ok(false), _paused_at(0),
                               _radio_check(NULL), _radio_ctx(NULL), _power_check(NULL), _power_ctx(NULL),
                               _sha_load(NULL), _sha_save(NULL), _sha_drop(NULL), _img_sha_kept(false), _sha_ctx(NULL),
                               _head(NULL), _head_pos(0), _ooo(NULL), _ooo_used(0), _side_unheard(false) {
    memset(_owner, 0, sizeof(_owner));
    memset(&_side, 0, sizeof(_side));
  }
  ~LoraOta() { freeOoo(); freeHead(); }
  LoraOta(const LoraOta&) = delete;              // owns the pieces kept out of order
  LoraOta& operator=(const LoraOta&) = delete;

  void setIdent(const char* ident) { _ident = ident; }
  // where an OTA_BEGIN_RESCUE image goes (the rescue firmware's place); NULL: not taken
  void setSideTarget(OtaTarget* t) { _side_target = t; }
  // more flags for INFO (OTA_FLAG_RESCUE, OTA_FLAG_RESCUE_OK, OTA_FLAG_RESCUE_CAN), as the owner knows them now
  void setInfoFlags(uint8_t flags) { _info_flags = flags; }
  void setShaStore(OtaShaLoad load, OtaShaSave save, void* ctx, OtaShaDrop drop = NULL) {
    _sha_load = load; _sha_save = save; _sha_ctx = ctx; _sha_drop = drop;
  }
  // The SHA-256 of the running image and its size (from the kept copy, else hashed now and kept). False when
  // the image cannot be read.
  bool getImageSha(uint8_t* sha, uint32_t* size) {
    if (!computeImageSha()) return false;
    memcpy(sha, _img_sha, 32);
    *size = _img_size;
    return true;
  }
  // turning it off also drops an update under way (and a reboot into an image already checked)
  void setEnabled(bool on) {
    _enabled = on;
    if (on || _state == OTA_STATE_IDLE || _state == OTA_STATE_FAILED) return;
    if (_state == OTA_STATE_RECEIVING || _state == OTA_STATE_PAUSED) _t->abortNew();
    freeOoo();
    _t = _target;
    _action = ACT_RESTORE_RADIO;
    _on_side = false;
    _side_unheard = false;
    _state = OTA_STATE_IDLE;
    memset(_owner, 0, sizeof(_owner));
  }
  bool isEnabled() const { return _enabled; }
  // the radio can run the side channel in GFSK (INFO says so, BEGIN takes sf 0)
  void setFskSupported(bool on) { _fsk_ok = on; }
  void setRadioCheck(OtaRadioCheck check, void* ctx) { _radio_check = check; _radio_ctx = ctx; }
  void setPowerCheck(OtaPowerCheck check, void* ctx) { _power_check = check; _power_ctx = ctx; }
  bool isOnSideRadio() const { return _on_side; }
  bool isActive() const { return _state == OTA_STATE_RECEIVING || _state == OTA_STATE_READY; }
  uint8_t getState() const { return _state; }
  const OtaRadioParams& sideRadio() const { return _side; }

  // what the node has to do after the last call: switch radio, restore it, boot the new image
  Action takeAction() {
    Action a = _action;
    _action = ACT_NONE;
    return a;
  }

  // boot the new image; only returns when that failed
  void commit() {
    if (_t != _target) {   // a side image: put in place, the node runs on
      bool ok = _t->commitSide();
      _t = _target;
      _state = ok ? OTA_STATE_IDLE : OTA_STATE_FAILED;
      _err = ok ? OTA_OK : OTA_ERR_FLASH;
      restoreRadio();
      return;
    }
    if (_target->headSize() > 0) {
      if (!makeHead()) {
        bool no_ram = _head == NULL;
        freeHead();
        _target->abortNew();
        _state = OTA_STATE_FAILED;
        _err = no_ram ? OTA_ERR_NO_RAM : OTA_ERR_HASH;
        restoreRadio();
        return;
      }
      _target->commitInPlace(_head);
      freeHead();
    } else {
      _target->commit();
    }
    _state = OTA_STATE_FAILED;
    _err = OTA_ERR_FLASH;
    restoreRadio();
  }

  // a session nobody talks to any more is paused, so the node gets back to its normal radio settings;
  // what was received is kept for OTA_PAUSE_KEEP_MS, for the same BEGIN to go on with
  bool checkTimeout(unsigned long now_ms) {
    if (_state == OTA_STATE_RECEIVING) {
      unsigned long idle = now_ms - _last_activity;
      if (idle < _timeout_ms && !(_side_unheard && idle >= OTA_SIDE_FIRST_MS)) return false;
      _side_unheard = false;
      freeOoo();
      _state = OTA_STATE_PAUSED;
      _paused_at = now_ms;
      restoreRadio();
      return true;
    }
    if (_state == OTA_STATE_PAUSED && (unsigned long)(now_ms - _paused_at) >= OTA_PAUSE_KEEP_MS) {
      fail(OTA_ERR_STATE);
      return true;
    }
    return false;
  }

  // req starts at the OTA_REQ_TYPE byte. Returns the reply length (written to out), 0 for none.
  int handleRequest(const uint8_t* sender_key, bool is_zero_hop, const uint8_t* req, size_t len, uint8_t* out,
                    unsigned long now_ms) {
    int n = handleRequestOp(sender_key, is_zero_hop, req, len, out, now_ms);
    if (_state != OTA_STATE_RECEIVING && _ooo != NULL) freeOoo();   // paused, ended, aborted: give the RAM back (END: the in-place commit needs it)
    return n;
  }

private:
  int handleRequestOp(const uint8_t* sender_key, bool is_zero_hop, const uint8_t* req, size_t len, uint8_t* out,
                      unsigned long now_ms) {
    if (len < 2 || req[0] != OTA_REQ_TYPE) return 0;
    uint8_t op = req[1];
    const uint8_t* args = &req[2];
    size_t args_len = len - 2;

    if (_target == NULL || _target->platform() == OTA_PLATFORM_NONE) return op == OTA_OP_DATA ? 0 : reply(out, op, OTA_ERR_UNSUPPORTED);
    if (!is_zero_hop) return op == OTA_OP_DATA ? 0 : reply(out, op, OTA_ERR_NOT_DIRECT);

    bool owner = memcmp(_owner, sender_key, sizeof(_owner)) == 0;
    if (op != OTA_OP_INFO && op != OTA_OP_BEGIN && held() && !owner) {
      return op == OTA_OP_DATA ? 0 : reply(out, op, OTA_ERR_BUSY);
    }
    if (owner && isActive()) _last_activity = now_ms;
    // heard on the side channel: what the session sends there (not an INFO or a BEGIN, which may still come on the
    // normal channel in the 2.5 s before the switch)
    if (owner && (op == OTA_OP_DATA || op == OTA_OP_STATUS || op == OTA_OP_END || op == OTA_OP_PAUSE)) _side_unheard = false;
    if (owner && _state == OTA_STATE_PAUSED) _paused_at = now_ms;

    switch (op) {
    case OTA_OP_INFO: {
      if (!computeImageSha()) return reply(out, op, OTA_ERR_FLASH);
      int n = reply(out, op, OTA_OK);
      out[n++] = _target->platform();
      out[n++] = _state;
      out[n++] = (_enabled ? OTA_FLAG_ENABLED : 0) | (_target->isUnconfirmed() ? OTA_FLAG_UNCONFIRMED : 0)
                 | (_fsk_ok ? OTA_FLAG_FSK : 0) | OTA_FLAG_SACK | _info_flags;
      putU32(&out[n], _img_size); n += 4;
      memcpy(&out[n], _img_sha, 32); n += 32;
      putU32(&out[n], _target->maxNewSize()); n += 4;
      putU32(&out[n], _target->maxInPlaceSize()); n += 4;
      size_t il = strlen(_ident);
      if (il > 60) il = 60;
      memcpy(&out[n], _ident, il); n += il;
      return n;
    }
    case OTA_OP_BEGIN:
      return handleBegin(sender_key, args, args_len, out, now_ms);
    case OTA_OP_DATA:
      handleData(args, args_len);
      return 0;
    case OTA_OP_STATUS: {
      int n = reply(out, op, _state == OTA_STATE_FAILED ? _err : OTA_OK);
      out[n++] = _state;
      putU16(&out[n], _next_seq); n += 2;
      putU32(&out[n], _received); n += 4;
      putU32(&out[n], _written); n += 4;
      putU32(&out[n], _state == OTA_STATE_RECEIVING ? sackBits() : 0); n += 4;
      return n;
    }
    case OTA_OP_END:
      return handleEnd(out, now_ms);
    case OTA_OP_PAUSE:
      if (_state != OTA_STATE_RECEIVING) return reply(out, op, _state == OTA_STATE_PAUSED ? OTA_OK : OTA_ERR_STATE);
      _state = OTA_STATE_PAUSED;
      _paused_at = now_ms;
      restoreRadio();
      return reply(out, op, OTA_OK);
    case OTA_OP_ABORT:   // also cancels the reboot into an image already checked
      if (_state == OTA_STATE_RECEIVING || _state == OTA_STATE_PAUSED) _t->abortNew();
      _t = _target;
      if (_state != OTA_STATE_IDLE) _action = ACT_RESTORE_RADIO;   // also cancels a reboot after END
      _on_side = false;
      _side_unheard = false;
      _state = OTA_STATE_IDLE;
      _err = OTA_OK;
      memset(_owner, 0, sizeof(_owner));
      return reply(out, op, OTA_OK);
    default:
      return reply(out, op, OTA_ERR_BAD_ARG);
    }
  }
};
