# SPDX-License-Identifier: GPL-3.0-only
"""The file format and what the generator's parts share. The reader on the device is core/MapFile.h; keep them in step."""
import gzip
import os

import duckdb
import numpy as np
import shapely
from numba import njit

W = 1 << 26                       # world units: Web Mercator, 4096 units in a tile of zoom 14 (0.44 m in Bulgaria)
WORK = os.environ.get("L2MAP_WORK", "work")
BUFFER_KM = 3                     # outside the border

# map features, in the order they are drawn
AREA = {"forest": 1, "shrub": 2, "rock": 3, "wetland": 4, "urban": 5, "orchard": 6, "park": 7, "water": 8, "industrial": 9}
LINE = {"contour": 20, "contour100": 21, "stream": 22, "river": 23, "cliff": 24, "power": 25, "lift": 26, "rail": 27, "border": 28,
        "path": 30, "track": 31, "footway": 32, "service": 33, "street": 34, "tertiary": 35, "secondary": 36, "primary": 37, "motorway": 38, "steps": 39}
CAT = {"hut": 1, "water": 2, "peak": 3, "view": 4, "camp": 5, "cave": 6, "fall": 7, "church": 8, "parking": 9, "stop": 10, "fuel": 11, "pharmacy": 12,
       "hospital": 13, "shop": 14, "food": 15, "hotel": 16, "police": 17, "sight": 18, "saddle": 19, "info": 20, "tower": 21,
       "city": 40, "town": 41, "village": 42, "hamlet": 43, "quarter": 44, "lake": 45, "river": 46, "street": 47, "road": 48}


def db():
    return duckdb.connect()


def rows(sql):
    return db().execute(sql.replace("@", os.path.join(WORK, "raw") + "/")).fetchall()


def load(sql):
    """rows whose last column is the geometry -> the other columns, geometries in world units"""
    r = rows(sql)
    g = shapely.from_wkb([bytes(x[-1]) for x in r])
    return r, to_world(g)


def to_world(g):
    def f(xy):
        lat = np.radians(xy[:, 1])
        return np.stack([(xy[:, 0] / 360 + .5) * W, (.5 - np.log(np.tan(np.pi / 4 + lat / 2)) / (2 * np.pi)) * W], 1)
    return shapely.transform(g, f)


def lonlat(x, y):
    return (np.asarray(x) / W - .5) * 360, np.degrees(np.arctan(np.sinh(np.pi * (1 - 2 * np.asarray(y) / W))))


def metres(y):
    """metres in one world unit"""
    return 40075016.7 / W / np.cosh(np.pi * (1 - 2 * np.asarray(y) / W))


def country():
    _, g = load("select g from '@bg.parquet'")
    g = shapely.union_all(shapely.make_valid(g))
    return shapely.simplify(g, 60)


def covered(land):
    return shapely.simplify(land.buffer(BUFFER_KM * 1000 / float(metres(27.2e6))), 200)


class Heights:
    """SRTM, one second of arc, a little smoothed against its noise"""
    def __init__(self, x0=22, x1=29, y0=41, y1=45):
        from scipy.ndimage import gaussian_filter
        self.x0, self.y1 = x0, y1
        a = np.zeros(((y1 - y0) * 3600 + 1, (x1 - x0) * 3600 + 1), np.float32)
        for la in range(y0, y1):
            for lo in range(x0, x1):
                with gzip.open(f"{WORK}/hgt/N{la}E{lo:03d}.hgt.gz") as f:
                    t = np.frombuffer(f.read(), ">i2").reshape(3601, 3601).astype(np.float32)
                t[t < -100] = 0
                r, c = (y1 - 1 - la) * 3600, (lo - x0) * 3600
                a[r:r + 3601, c:c + 3601] = t
        self.a = gaussian_filter(a, 1.2, output=np.float32, truncate=3)

    def at(self, x, y):
        lo, la = lonlat(x, y)
        c, r = np.clip((lo - self.x0) * 3600, 0, self.a.shape[1] - 2), np.clip((self.y1 - la) * 3600, 0, self.a.shape[0] - 2)
        ci, ri = c.astype(np.int64), r.astype(np.int64)
        fc, fr = c - ci, r - ri
        a = self.a
        return (a[ri, ci] * (1 - fc) + a[ri, ci + 1] * fc) * (1 - fr) + (a[ri + 1, ci] * (1 - fc) + a[ri + 1, ci + 1] * fc) * fr


@njit(cache=True)
def _put(out, n, v):
    while v >= 128:
        out[n] = (v & 127) | 128
        n += 1
        v >>= 7
    out[n] = v
    return n + 1


@njit(cache=True)
def _zig(v):
    return (v << 1) if v >= 0 else ((-v << 1) - 1)


@njit(cache=True)
def encode(types, xy, starts, closed, least):
    """features: type, number of points, the points as steps from the last one written; repeated points are left out.
    Areas come ring by ring, a hole has 128 added to its type and follows the area it is in; rings smaller than `least` are left out"""
    out = np.empty(len(xy) * 10 + len(types) * 8 + 16, np.uint8)
    n = 0
    px = py = 0
    gone = False
    for i in range(len(types)):
        a, b = starts[i], starts[i + 1]
        k = 0
        lx = ly = 1 << 40
        for j in range(a, b):
            if xy[j, 0] != lx or xy[j, 1] != ly:
                k += 1
                lx, ly = xy[j, 0], xy[j, 1]
        if closed and k > 1 and xy[a, 0] == lx and xy[a, 1] == ly:
            k -= 1
        hole = types[i] >= 128
        if closed:
            size = 0.0
            for j in range(a, b - 1):
                size += float(xy[j, 0] - xy[a, 0]) * (xy[j + 1, 1] - xy[a, 1]) - float(xy[j + 1, 0] - xy[a, 0]) * (xy[j, 1] - xy[a, 1])
            small = k < 3 or abs(size) / 2 < least
            if not hole:
                gone = small
            if small or gone:
                continue
        elif k < 2:
            continue
        out[n] = types[i]
        n = _put(out, n + 1, k)
        lx = ly = 1 << 40
        for j in range(a, b):
            if k and (xy[j, 0] != lx or xy[j, 1] != ly):
                lx, ly = xy[j, 0], xy[j, 1]
                n = _put(out, n, _zig(lx - px))
                n = _put(out, n, _zig(ly - py))
                px, py = lx, ly
                k -= 1
    return out[:n]


def varint(v):
    b = bytearray()
    while v >= 128:
        b.append(v & 127 | 128)
        v >>= 7
    b.append(v)
    return bytes(b)


def cut(s, n):
    """at most n bytes of UTF-8"""
    return s.encode()[:n].decode(errors="ignore").encode()


def grid(z, area):
    """the tiles of a zoom that hold the area: first column and row, columns, rows"""
    s = W >> z
    x0, y0, x1, y1 = area.bounds
    a, b = int(x0 // s), int(y0 // s)
    return a, b, int(x1 // s) - a + 1, int(y1 // s) - b + 1
