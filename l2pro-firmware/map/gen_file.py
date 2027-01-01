# SPDX-License-Identifier: GPL-3.0-only
"""Part 3: everything into one file for the microSD card -> bulgaria.l2m
Header: "L2MAP1", date, number of sections; a section is 32 bytes: kind, zoom, first column and row, columns, rows, where its index is (u64).
The index of a section is a u32 for each tile, where it starts, and one more for the end of the last.
  gen_file.py out.l2m 20261216 [south,west,north,east]: with a box only what is in it; the grid stays that of the country, as roads name tiles by number"""
import pickle
import struct
import sys

from scipy.spatial import cKDTree

from common import *

BLOCK = 2048
SKIP = {"ул", "улица", "бул", "булевард", "св", "свети", "на", "и", "в", "до", "за", "от", "the", "of"}


def words(name):
    """the places in a name where a search may begin"""
    s = name.lower().replace("ё", "е")
    i, first = 0, True
    while i < len(s):
        if s[i].isalnum() and (i == 0 or not s[i - 1].isalnum()):
            j = i
            while j < len(s) and s[j].isalnum(): j += 1
            if s[i:j] not in SKIP or first and j == len(s): yield s[i:]; first = False
            i = j
        else: i += 1


def main():
    out, date = sys.argv[1], int(sys.argv[2])
    tiles = pickle.load(open(f"{WORK}/tiles.pkl", "rb")); points = pickle.load(open(f"{WORK}/points.pkl", "rb")); streets = pickle.load(open(f"{WORK}/streets.pkl", "rb"))
    full, coarse = pickle.load(open(f"{WORK}/graph.pkl", "rb"))
    cov = covered(country()); shapely.prepare(cov)
    points = [p for p, k in zip(points, shapely.contains_xy(cov, [p[2] for p in points], [p[3] for p in points])) if k]
    towns = [p for p in points if p[0] in (CAT["city"], CAT["town"], CAT["village"])]
    if len(sys.argv) > 3:
        a, b, c, d = map(float, sys.argv[3].split(","))
        (x0, y1), (x1, y0) = shapely.get_coordinates(to_world(shapely.points([[b, a], [d, c]])))
        near = lambda k: x0 < (k[1] + 1) * (W >> k[0]) and x1 > k[1] * (W >> k[0]) and y0 < (k[2] + 1) * (W >> k[0]) and y1 > k[2] * (W >> k[0])
        tiles, full, coarse = ({k: v for k, v in t.items() if near(k)} for t in (tiles, full, coarse))
        points = [p for p in points if x0 < p[2] < x1 and y0 < p[3] < y1]; streets = [p for p in streets if x0 < p[1] < x1 and y0 < p[2] < y1]
    s = W >> 12
    poi = {}
    for c, q, x, y, h, n in points:
        if c >= 40: continue
        n = cut(n, 60)
        poi.setdefault((12, x // s, y // s), []).append(bytes([c, q]) + struct.pack("<HHh", x % s, y % s, h if h is not None else -32768) + bytes([len(n)]) + n)
    poi = {k: b"".join(v) for k, v in poi.items()}
    sections = [(b"MAP ", z, {k: v for k, v in tiles.items() if k[0] == z}) for z in (8, 10, 12, 14)] + [(b"POI ", 12, poi), (b"ROAD", 14, full), (b"MAIN", 10, coarse)]

    f = open(out, "wb")
    f.write(b"\0" * 1024)
    head = []
    for kind, z, t in sections:
        gx, gy, nx, ny = grid(z, cov)
        idx = np.zeros(nx * ny + 1, "<u4")
        base = f.tell()
        for j in range(ny):
            for i in range(nx):
                idx[j * nx + i] = f.tell()
                b = t.pop((z, gx + i, gy + j), None)
                if b: f.write(b)
        idx[-1] = f.tell()
        assert not t, (kind, z, len(t), "tiles outside")
        head.append(struct.pack("<4sIIIIIQ", kind, z, gx, gy, nx, ny, f.tell())); f.write(idx.tobytes())
        print(kind.decode(), z, round((f.tell() - base) / 1e6, 1), "MB")

    # the search: names with the nearest town, words sorted, in blocks that can be read one at a time
    tree = cKDTree([(p[2], p[3]) for p in towns])
    big = [p for p in towns if p[0] != CAT["village"]]; tree2 = cKDTree([(p[2], p[3]) for p in big])
    named = [p for p in points if p[5]] + [(CAT["street"] if not (n.startswith("път ") or n[0] == "А" and n[1:2].isdigit()) else CAT["road"], 0, x, y, None, n) for n, x, y in streets]
    named = [p for p in named if p[0] != CAT["road"]]
    xy = [(p[2], p[3]) for p in named]
    _, a = tree.query(xy); _, b = tree2.query(xy)
    base = f.tell(); keys = []; seen = set()
    for p, i, j in zip(named, a, b):
        near = big[j] if p[0] in (CAT["village"], CAT["hamlet"]) else None if p[0] in (CAT["city"], CAT["town"]) else towns[i]
        ctx = near[5] if near else ""
        if p[0] == CAT["street"]:
            if (p[5], ctx) in seen: continue
            seen.add((p[5], ctx))
        at = f.tell(); n, c = cut(p[5], 60), cut(ctx, 40)
        f.write(bytes([p[0], p[1]]) + struct.pack("<iih", p[2], p[3], p[4] if p[4] is not None else -32768) + bytes([len(n)]) + n + bytes([len(c)]) + c)
        keys += [(cut(w, 24), at) for w in words(p[5])]
    keys.sort()
    f.write(b"\0" * (-f.tell() % 512)); start = f.tell(); block = b""; n = 0
    for k, at in keys:
        e = bytes([len(k)]) + k + struct.pack("<I", at)
        if len(block) + len(e) >= BLOCK: f.write(block.ljust(BLOCK, b"\0")); n += 1; block = b""
        block += e
    f.write(block.ljust(BLOCK, b"\0")); n += 1
    head.append(struct.pack("<4sIIIIIQ", b"FIND", BLOCK, n, len(keys), 0, 0, start))
    print("FIND", len(named), "names", len(keys), "words", round((f.tell() - base) / 1e6, 1), "MB")
    size = f.tell(); f.seek(0); f.write(b"L2MAP1\0\0" + struct.pack("<II", date, len(head)) + b"".join(head)); f.close()
    assert size < 1 << 32
    print(out, round(size / 1e6, 1), "MB")


if __name__ == "__main__":
    main()
