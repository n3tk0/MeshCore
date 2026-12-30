#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A small made-up map in the format of Garmin receivers, for the tests: two sheets around Aleko that meet at 23.30 E,
with a legend, a marked trail, a road over the edge between the sheets, contours, areas and places.
Usage: gen_img.py <folder>   writes garmin.img, and locked.img and nt.img, which the firmware has to refuse."""
import math, struct, sys

U = 2 ** 24 / 360
u24 = lambda v: struct.pack('<I', v & 0xFFFFFF)[:3]
u16 = lambda v: struct.pack('<H', v & 0xFFFF)
u32 = lambda v: struct.pack('<I', v)
at = lambda lat, lon: (round(lon * U), round(lat * U))
EDGE = round(23.30 * U)
SOUTH, NORTH, WEST, EAST = round(42.55 * U), round(42.61 * U), round(23.26 * U), round(23.34 * U)


def bits(points, nodes, ext):
    """the shape of a line after its first point"""
    d = [(b[0] - a[0], b[1] - a[1]) for a, b in zip(points, points[1:])]
    width = lambda b: 2 + b if b <= 9 else 2 * b - 7
    def base(vals):
        b = 0
        while (1 << width(b)) <= max(map(abs, vals)):
            b += 1
        return b
    xb, yb = base([x for x, _ in d]), base([y for _, y in d])
    s = [0, 0] + ([0] if ext else []) + ([0] if nodes is not None else [])
    def put(v, n):
        s.extend(v >> i & 1 for i in range(n))
    for i, (x, y) in enumerate(d):
        put(x & (1 << width(xb) + 1) - 1, width(xb) + 1)
        put(y & (1 << width(yb) + 1) - 1, width(yb) + 1)
        if nodes is not None:
            s.append(1 if points[i + 1] in nodes else 0)
    s += [0] * (-len(s) % 8)
    return bytes([xb | yb << 4]) + bytes(sum(s[i + j] << j for j in range(8)) for i in range(0, len(s), 8))


class Sheet:
    def __init__(self, w, e, code='cp1251', page=1251):
        self.code, self.page, self.towns = code, page, 0
        self.w, self.e = w, e
        self.lon, self.lat = (w + e) // 2, (SOUTH + NORTH) // 2
        self.lbl, self.poi = b'\0', b''
        self.points, self.indexed, self.lines, self.areas, self.marks = b'', b'', b'', b'', b''
        self.count, self.roads, self.nodes = 0, [], {}

    def name(self, s):
        if not s:
            return 0
        o = len(self.lbl)
        self.lbl += s.encode(self.code) + b'\0'
        return o

    def rel(self, p):
        return u16(p[0] - self.lon) + u16(p[1] - self.lat)

    def point(self, t, p, name, indexed=False, poi=False):
        o = self.name(name)
        if poi:
            self.poi += u24(o) + b'\0'
            o = 0x400000 | len(self.poi) - 4
        r = bytes([t >> 8]) + u24(o | (0x800000 if t & 255 else 0)) + self.rel(p) + (bytes([t & 255]) if t & 255 else b'')
        if indexed:
            self.indexed += r
        else:
            self.points += r

    def shape(self, t, pts, label=0, nodes=None):
        b = bits(pts, nodes, False)
        n = len(b) - 1
        return bytes([t | (0x80 if n > 255 else 0)]) + u24(label) + self.rel(pts[0]) + (u16(n) if n > 255 else bytes([n])) + b

    def line(self, t, pts, name=''):
        self.lines += self.shape(t, pts, self.name(name))
        self.count += 1

    def area(self, t, pts):
        self.areas += self.shape(t, pts + pts[:1])

    def mark(self, sub, pts):
        b = bits(pts, None, True)
        self.marks += bytes([0x0a, sub]) + self.rel(pts[0]) + (bytes([len(b) << 1 | 1]) if len(b) < 128 else u16(len(b) << 2)) + b

    def road(self, t, pts, nodes, name, cls, speed, no=0):
        """nodes: which of the points are crossings"""
        self.count += 1
        self.roads.append(dict(t=t, pts=pts, nodes=nodes, name=name, cls=cls, speed=speed, no=no, line=self.count))
        for n in nodes:
            self.nodes.setdefault(n, [])
        way = lambda a, b: sum(math.hypot((q[0] - p[0]) * math.cos(math.radians(42.58)), q[1] - p[1]) * 40075017 / 2 ** 24 for p, q in zip(pts[a:b], pts[a + 1:b + 1]))
        i = [pts.index(n) for n in nodes]
        for a, b in zip(i, i[1:]):
            m = way(a, b)
            self.nodes[pts[a]].append((pts[b], len(self.roads) - 1, True, m))
            self.nodes[pts[b]].append((pts[a], len(self.roads) - 1, False, m))

    def build(self):
        head = lambda n, what: bytearray(u16(n) + b'GARMIN ' + what + b'\x01\0' + b'\0' * (n - 14))
        def part(h, o, ofs, n):
            h[o:o + 8] = u32(ofs) + u32(n)
        # NOD: the crossings, one table for them all, and where each road begins
        size = {n: 6 + sum(6 for _ in v) for n, v in self.nodes.items()}
        ofs, o = {}, 0
        for n in self.nodes:
            ofs[n] = o
            o += size[n]
        table = (o + 63) & ~63
        # NET first needs to know NOD 2, which has records of the same length
        net, where = b'', []
        for i, r in enumerate(self.roads):
            where.append(len(net))
            town = b'\1\xec' + u16(299) if self.towns else b''          # houses: only the town, by its number
            net += u24(self.name(r['name']) | 0x800000) + (b'\x50' if town else b'\x40') + u24(0) + b'\x81' + bytes([r['line']]) + u16(2) + town + b'\0' + bytes([i * 4])
        nod = b''
        for n, arcs in self.nodes.items():
            edge = n[0] == EDGE
            nod += bytes([(table >> 6) - (ofs[n] >> 6) - 1, 0x60 | (8 if edge else 0)]) + self.rel(n)
            for k, (to, road, fwd, m) in enumerate(arcs):
                d, l = ofs[to] - ofs[n], min(1023, round(m / 2.4))
                nod += bytes([(0x80 if k else 0) | (0x40 if fwd else 0) | (l >> 8) << 3, (0x80 if k == len(arcs) - 1 else 0) | (d >> 8 & 63), d & 255, road, l & 255, 0])
        nod += b'\0' * (table - len(nod)) + b'\0' + u24(self.lon) + u24(self.lat) + bytes([len(self.roads), 0])
        for i, r in enumerate(self.roads):
            nod += u24(where[i]) + bytes([r['cls'] << 4 | r['speed'], r['no']])
        nod2 = b''.join(b'\x01' + u24(ofs[r['nodes'][0]]) for r in self.roads)
        nod3 = b''.join(u24(n[0]) + u24(n[1]) + u24(ofs[n]) for n in sorted(self.nodes) if n[0] == EDGE)
        N = head(0x3f, b'NOD')
        part(N, 0x15, 0x3f, len(nod)); N[0x21] = 6; N[0x23] = 5
        part(N, 0x25, 0x3f + len(nod), len(nod2)); part(N, 0x31, 0x3f + len(nod) + len(nod2), len(nod3)); N[0x39] = 9
        E = head(0x64, b'NET')
        net3 = b''.join(u24(w) for w in where)
        part(E, 0x15, 0x64, len(net)); part(E, 0x27, 0x64 + len(net), len(net3)); E[0x2f] = 3
        L = head(0xc4, b'LBL')
        part(L, 0x15, 0xc4, len(self.lbl)); L[0x1e] = 10 if self.page == 65001 else 9; part(L, 0x57, 0xc4 + len(self.lbl), len(self.poi)); L[0xaa:0xac] = u16(self.page)
        towns = b'\0' * 5 * self.towns
        part(L, 0x3b, 0xc4 + len(self.lbl) + len(self.poi), len(towns)); L[0x43] = 5
        # RGN: one empty piece above, one with everything. The roads are the first lines
        roads = b''.join(self.shape(r['t'], r['pts'], 0xC00000 | where[i], r['nodes']) for i, r in enumerate(self.roads))
        kinds = [(16, self.points), (32, self.indexed), (64, roads + self.lines), (128, self.areas)]
        kinds = [k for k in kinds if k[1]]
        body, p = b'', 2 * (len(kinds) - 1)
        for _, k in kinds[:-1]:
            p += len(k)
            body += u16(p)
        body += b''.join(k for _, k in kinds)
        R = head(0x7d, b'RGN')
        part(R, 0x15, 0x7d, len(body)); part(R, 0x39, 0x7d + len(body), len(self.marks))
        # TRE
        T = head(0xbc, b'TRE')
        T[0x15:0x21] = u24(NORTH) + u24(self.e) + u24(SOUTH) + u24(self.w)
        levels = bytes([0x81, 16]) + u16(1) + bytes([0, 24]) + u16(1)
        box = u16((self.e - self.w) // 2 | 0x8000) + u16((NORTH - SOUTH) // 2)
        small = u16((self.e - self.w) // 2 >> 8 | 0x8000) + u16((NORTH - SOUTH) // 2 >> 8)
        subs = u24(0) + b'\0' + u24(self.lon) + u24(self.lat) + small + u16(2) + u24(0) + bytes([sum(k for k, _ in kinds)]) + u24(self.lon) + u24(self.lat) + box
        ext = b''.join(u32(0) + u32(l) + u32(0) + b'\1' for l in (0, 0, len(self.marks)))
        part(T, 0x21, 0xbc, len(levels)); part(T, 0x29, 0xbc + 8, len(subs)); part(T, 0x7c, 0xbc + 8 + len(subs), len(ext)); T[0x84] = 13; T[0x86] = 7
        return {'TRE': bytes(T) + levels + subs + ext, 'RGN': bytes(R) + body + self.marks, 'LBL': bytes(L) + self.lbl + self.poi + towns, 'NET': bytes(E) + net + net3, 'NOD': bytes(N) + nod + nod2 + nod3}


def legend():
    word = lambda s: bytes([len(s.encode('cp1251')) + 2 << 1 | 1, 0]) + s.encode('cp1251') + b'\0'
    rgb = lambda c: bytes([c & 255, c >> 8 & 255, c >> 16])
    line = lambda c, s: b'\0\1' + rgb(c) * 2 + b'\2\3' + word(s)
    area = lambda c, s: b'\x16' + rgb(c) + word(s)
    point = lambda s: bytes([5, 1, 1, 1, 0]) + b'\0' * 3 + b'\0' + word(s)
    num = lambda t: 0x2000 | (t >> 8 & 0xFF) << 5 | t & 31 if t >= 0x10000 else (t >> 8) << 5 | t & 31
    parts = [{0x2b05: point('Alpine hut'), 0x6616: point('Връх'), 0x5000: point('Чешма')},
             {0x1600: line(0x806040, 'Path'), 0x0300: line(0xF0A000, 'Secondary road'), 0x2000: line(0xC0A080, 'Minor contour'), 0x2200: line(0xC0A080, 'Major contour'), 0x10a01: line(0xD02020, 'Red marking'), 0x10a02: line(0x2040D0, 'Blue marking')},
             {0x5000: area(0xB0D8A0, 'Forest'), 0x3c00: area(0x90C0F0, 'Lake')}]
    h = bytearray(0x5b)
    h[0:12] = u16(0x5b) + b'GARMIN TYP'
    h[0x15:0x17] = u16(1251)
    out = b''
    for k, p in enumerate(parts):
        data, index = b'', b''
        for t in sorted(p):
            index += u16(num(t)) + u16(len(data))
            data += p[t]
        h[0x17 + 8 * k:0x1f + 8 * k] = u32(0x5b + len(out)) + u32(len(data))
        out += data
        h[0x33 + 10 * k:0x3d + 10 * k] = u32(0x5b + len(out)) + u16(4) + u32(len(index))
        out += index
    order = b'\x50' + u32(0) + b'\0' * 5 + b'\x3c' + u32(0)
    h[0x51:0x5b] = u32(0x5b + len(out)) + u16(5) + u32(len(order))
    return bytes(h) + out + order


def pack(files):
    """the file system: blocks of 512, a sector of the list for each file"""
    h = bytearray(512)
    h[0x10:0x17] = b'DSKIMG\0'; h[0x39:0x3b] = u16(2026); h[0x40] = 2; h[0x41:0x48] = b'GARMIN\0'
    h[0x49:0x5d] = b'Test map            '; h[0x61] = 9; h[0x65:0x83] = b' ' * 30; h[0x1fe:] = b'\x55\xaa'
    entry = lambda n, x, size, part, blocks: b'\1' + n + x + u32(size) + u16(part) + b'\0' * 14 + b''.join(map(u16, blocks)) + b'\xff' * (480 - 2 * len(blocks))
    todo = [(n, x, d, p) for (n, x), d in files.items() for p in range(max(1, (len(d) + 512 * 240 - 1) // (512 * 240)))]
    first = 3 + len(todo) + 1
    table, data, at_ = entry(b' ' * 8, b' ' * 3, first * 512, 0, range(first)), b'', {}
    for n, x, d, p in todo:
        if p == 0:
            at_[n, x] = first + len(data) // 512
            data += d + b'\0' * (-len(d) % 512)
        n_ = (len(d) + 511) // 512
        table += entry(n, x, len(d) if p == 0 else 0, p, range(at_[n, x] + p * 240, at_[n, x] + min(n_, (p + 1) * 240)))
    return bytes(h) + b'\0' * 512 + table + b'\0' * 512 + data


def main(out):
    west, east = Sheet(WEST, EDGE), Sheet(EDGE, EAST)
    aleko, top, over = at(42.5822, 23.2927), at(42.5637, 23.2786), (EDGE, round(42.5850 * U))
    wave = lambda a, b, n, k: [a] + [(round(a[0] + (b[0] - a[0]) * i / n + k * math.sin(i * 1.7)), round(a[1] + (b[1] - a[1]) * i / n + k * math.cos(i * 1.3))) for i in range(1, n)] + [b]
    trail = wave(aleko, top, 24, 9)
    middle = trail[12]
    west.road(0x16, trail, [aleko, middle, top], 'Червена пътека', 0, 0)
    spring = at(42.5760, 23.2700)
    west.road(0x16, wave(middle, spring, 9, 12), [middle, spring], '', 0, 0)
    west.road(0x03, wave(aleko, over, 8, 6), [aleko, over], 'Пробно шосе', 2, 3)
    far = at(42.5950, 23.3300)
    east.road(0x03, wave(over, far, 16, 10), [over, far], 'Пробно шосе', 2, 3)
    west.mark(1, trail)
    west.mark(2, wave(middle, spring, 9, 12))
    for r in range(1, 12):
        ring = [(top[0] + round(r * 95 * math.cos(a / 24 * math.tau) * (1 + .12 * math.sin(a))), top[1] + round(r * 70 * math.sin(a / 24 * math.tau))) for a in range(25)]
        ring = [(min(max(x, WEST + 1), EDGE - 1), min(max(y, SOUTH + 1), NORTH - 1)) for x, y in ring]
        west.line(0x22 if r % 5 == 0 else 0x20, ring, str(2300 - r * 20))
    box = lambda a, b: [a, (b[0], a[1]), b, (a[0], b[1])]
    west.area(0x50, box(at(42.5800, 23.2800), at(42.6050, 23.2990)))
    west.area(0x3c, box(at(42.5700, 23.2650), at(42.5730, 23.2690)))
    east.area(0x50, box(at(42.5600, 23.3010), at(42.5830, 23.3200)))
    west.point(0x2b05, aleko, 'х. Алеко (1810)', poi=True)
    west.point(0x6616, top, 'Черни връх (2290)')
    west.point(0x5000, spring, 'Пробна чешма')
    east.point(0x0b00, far, 'Пробно село', indexed=True)
    files = {}
    for n, s in ((b'10000001', west), (b'10000002', east)):
        for x, d in s.build().items():
            files[n, x.encode()] = d
    files[b'TESTTYP ', b'TYP'] = legend()
    img = pack(files)
    open(out + '/garmin.img', 'wb').write(img)
    locked = {k: d[:13] + b'\x80' + d[14:] if k[1] == b'TRE' else d for k, d in files.items()}
    open(out + '/locked.img', 'wb').write(pack(locked))
    open(out + '/nt.img', 'wb').write(pack({(b'10000001', b'GMP'): b'\0' * 3000}))
    # Greek names in the three ways such maps keep them
    for f, code, page in (('greek', 'cp1253', 1253), ('greek-iso', 'iso8859-7', 28597), ('greek-utf', 'utf-8', 65001)):
        g = Sheet(WEST, EDGE, code, page)
        g.towns = 300
        g.road(0x16, trail, [aleko, middle, top], 'Μονοπάτι Ε4', 0, 0)
        g.point(0x6616, top, 'Όλυμπος (2917)')
        g.point(0x6616, middle, 'Μύτικας\x1f9573')
        g.point(0x5000, spring, 'Πηγή Αγίου Ευσταθίου')
        g.point(0x0b00, aleko, 'Λιτόχωρο', indexed=True)
        open(out + '/' + f + '.img', 'wb').write(pack({(b'20000001', x.encode()): d for x, d in g.build().items()}))


if __name__ == '__main__':
    main(sys.argv[1])
