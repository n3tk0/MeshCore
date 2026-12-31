#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The heights for the device: python3 gen_heights.py out.l2h [top left bottom right] (degrees). The format is in core/Heights.h.
SRTM, every third second of arc (about 90 m), a little smoothed, in steps of 2 m; blocks outside the country are left out."""
import struct
import sys

import numpy as np

N, STEP_S = 32, 3


def pack(a):
    """one block of 33 x 33 metres -> bytes"""
    low = int(a.min())
    v = ((a - low + 1) // 2).astype(np.int64)
    bits = int(v.max()).bit_length()
    whole = 0
    if bits:
        b = ((v.ravel()[:, None] >> np.arange(bits)) & 1).astype(np.uint8).ravel()
        whole = np.packbits(b, bitorder="little").tobytes()
    return struct.pack("<hBB", low, bits, 0) + (whole or b"")


def write(path, grid, top, left, step_e6, keep=lambda r, c: True):
    """grid: rows from north to south, a line and a column more than the blocks need"""
    rows, cols = (grid.shape[0] - 1) // N, (grid.shape[1] - 1) // N
    index, body, at = [], [], 32 + 4 * rows * cols
    for r in range(rows):
        for c in range(cols):
            if not keep(r, c):
                index.append(0)
                continue
            p = pack(grid[r * N:r * N + N + 1, c * N:c * N + N + 1])
            index.append(at)
            body.append(p)
            at += len(p)
    with open(path, "wb") as f:
        f.write(b"L2H1" + struct.pack("<iiIII", round(top * 1e6), round(left * 1e6), step_e6, cols, rows) + bytes(8))
        f.write(np.array(index, "<u4").tobytes())
        f.write(b"".join(body))
    return at


def main():
    import shapely
    from common import Heights, country, covered, lonlat, to_world
    out = sys.argv[1]
    h = Heights()
    land = covered(country())
    x0, y0, x1, y1 = land.bounds
    (west, north), (east, south) = lonlat(x0, y0), lonlat(x1, y1)
    # 3 seconds are 833.33 millionths of a degree: the step is a whole number, so the grid is taken at 833
    e6 = 833
    rows, cols = int((north - south) * 1e6 / e6 / N) + 1, int((east - west) * 1e6 / e6 / N) + 1
    la, lo = north - np.arange(rows * N + 1) * e6 / 1e6, west + np.arange(cols * N + 1) * e6 / 1e6
    r, c = (h.y1 - la) * 3600, (lo - h.x0) * 3600
    ri, ci = np.clip(r.astype(int), 0, h.a.shape[0] - 2), np.clip(c.astype(int), 0, h.a.shape[1] - 2)
    fr, fc = (r - ri)[:, None], (c - ci)[None, :]
    a = h.a
    g = (a[np.ix_(ri, ci)] * (1 - fc) + a[np.ix_(ri, ci + 1)] * fc) * (1 - fr) + (a[np.ix_(ri + 1, ci)] * (1 - fc) + a[np.ix_(ri + 1, ci + 1)] * fc) * fr
    g = np.rint(g).astype(np.int32)
    shapely.prepare(land)

    def keep(r, c):
        d = N * e6 / 1e6
        return shapely.intersects(land, to_world(shapely.box(west + c * d, north - (r + 1) * d, west + (c + 1) * d, north - r * d)))
    print(write(out, g, north, west, e6, keep), "bytes")


if __name__ == "__main__":
    main()
