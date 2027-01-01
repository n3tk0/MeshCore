#pragma once

// A ring of records in the external QSPI flash (QspiStorage.h): each save goes to the next slot (wear spread)
// as [magic][seq][len][crc32] then the data. The header is written last, so a save cut short is never seen
// and the slot before stays the newest; it is read back before it counts. Used for the telemetry history and the safe copy of the settings.

#include <stdint.h>
#include <string.h>

#ifndef QSPI_SECTOR
  #define QSPI_SECTOR 4096
#endif

static inline uint32_t qspiRingCrc(uint32_t crc, const uint8_t* p, int n) {
  crc = ~crc;
  while (n-- > 0) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
  }
  return ~crc;
}

// Q: QspiStorage (or a test's RAM flash): erase(addr) one sector, write(addr, p, n), read(addr, p, n)
template<class Q> class QspiRingT {
public:
  static const uint32_t HDR = 16;

  QspiRingT(Q& q, uint32_t base, uint32_t slot_size, uint32_t slots, uint32_t magic)
    : _q(q), _base(base), _size(slot_size), _slots(slots), _magic(magic), _seq(0), _cur(slots - 1), _len(0),
      _crc(0), _found(false), _scanned(false) { }

  // the newest whole record: true when there is one (then length() and seq() say which)
  bool scan() {
    _found = false;
    _read_err = false;
    for (uint32_t i = 0; i < _slots; i++) {
      uint32_t seq, len, crc;
      if (valid(i, &seq, &len, &crc) && (!_found || (int32_t)(seq - _seq) > 0)) {
        _found = true;
        _seq = seq; _cur = i; _len = len; _crc = crc;
      }
    }
    _scanned = !_read_err;   // a read that failed may have hidden the newest slot: a writer scans again
    return _found;
  }
  bool found() const { return _found; }
  bool scanned() const { return _scanned; }
  uint32_t length() const { return _found ? _len : 0; }
  uint32_t crc() const { return _found ? _crc : 0; }
  uint32_t seq() const { return _seq; }
  uint32_t capacity() const { return _size - HDR; }

  bool read(uint32_t off, uint8_t* dest, uint32_t n) {
    if (!_found || off + n > _len) return false;
    return _q.read(slotAddr(_cur) + HDR + off, dest, n);
  }

  struct Reader {
    QspiRingT& r;
    uint32_t pos = 0;
    Reader(QspiRingT& ring) : r(ring) { }
    int read(uint8_t* p, int n) {
      if (n <= 0) return 0;
      if (pos + n > r.length()) n = r.length() - pos;
      if (n <= 0 || !r.read(pos, p, n)) return 0;
      pos += n;
      return n;
    }
  };

  struct Writer {
    QspiRingT& r;
    uint32_t base, pos = 0, erased = 0, crc = 0;
    bool ok = true;
    Writer(QspiRingT& ring) : r(ring) {
      if (!r._scanned) r.scan();   // a seq lower than one already there would look older
      if (!r._scanned) ok = false;  // the flash did not read: no write that could go under the newest
      base = r.slotAddr((r._cur + 1 + r._skip) % r._slots);
    }
    void write(const uint8_t* p, int n) {
      if (!ok || n <= 0) return;
      uint32_t at = HDR + pos;
      if (at + n > r._size) { ok = false; return; }
      while (erased < at + n) {
        if (!r._q.erase(base + erased)) { ok = false; r.passOver(); return; }
        erased += QSPI_SECTOR;
      }
      if (!r._q.write(base + at, p, n)) { ok = false; r.passOver(); return; }
      crc = qspiRingCrc(crc, p, n);
      pos += n;
    }
  };

  // the header last: only now the new record counts
  bool commit(Writer& w) {
    if (!w.ok) return false;
    if (w.erased == 0 && !_q.erase(w.base)) { passOver(); return false; }   // an empty record still needs its header sector
    uint32_t h[4] = { _magic, _seq + 1, w.pos, w.crc };
    if (!_q.write(w.base, (const uint8_t*)h, sizeof(h))) { passOver(); return false; }
    // read back: a worn sector takes a write without an error. Not whole: the one before stays the newest, and the
    // next save tries the slot after this one (with two slots there is no other: this one again)
    uint32_t slot = (w.base - _base) / _size, seq, len, crc;
    if (!valid(slot, &seq, &len, &crc) || seq != h[1] || len != h[2] || crc != h[3]) {
      _q.erase(w.base);   // so that a later start does not take it either, should it read then
      passOver();
      return false;
    }
    _seq++;
    _skip = 0;
    _cur = slot;
    _len = w.pos;
    _crc = w.crc;
    _found = true;
    return true;
  }

  // no record left (the first sector of each slot erased: its header is gone)
  bool clear() {
    bool ok = true;
    for (uint32_t i = 0; i < _slots; i++) ok = _q.erase(slotAddr(i)) && ok;
    _found = false;
    _scanned = ok;   // one that stayed: the next writer looks for it, or its record would look older than that one
    return ok;
  }

private:
  Q& _q;
  uint32_t _base, _size, _slots, _magic, _seq, _cur, _len, _crc;
  uint32_t _skip = 0;   // slots passed over after _cur: they did not take a record (kept by scan(): _cur is the same one)
  bool _found, _scanned, _read_err = false;

  void passOver() { _skip = _slots > 2 ? (_skip + 1) % (_slots - 1) : 0; }   // never onto the newest
  uint32_t slotAddr(uint32_t i) const { return _base + i * _size; }

  bool valid(uint32_t i, uint32_t* seq, uint32_t* len, uint32_t* crc_out) {
    uint32_t h[4];
    uint32_t a = slotAddr(i);
    if (!_q.read(a, (uint8_t*)h, sizeof(h))) { _read_err = true; return false; }
    if (h[0] != _magic || h[2] > _size - HDR) return false;
    uint32_t crc = 0;
    uint8_t buf[256];
    for (uint32_t off = 0; off < h[2]; off += sizeof(buf)) {
      uint32_t n = h[2] - off < sizeof(buf) ? h[2] - off : sizeof(buf);
      if (!_q.read(a + HDR + off, buf, n)) { _read_err = true; return false; }
      crc = qspiRingCrc(crc, buf, n);
    }
    if (crc != h[3]) return false;
    *seq = h[1]; *len = h[2]; *crc_out = crc;
    return true;
  }
};

#ifdef QSPI_IDLE_OFF_MS   // QspiStorage.h was included first
typedef QspiRingT<QspiStorage> QspiRing;
#endif
