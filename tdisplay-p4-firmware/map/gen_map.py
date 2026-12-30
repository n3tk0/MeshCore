# SPDX-License-Identifier: GPL-3.0-only
"""Part 1: what is drawn. Tiles of zoom 8, 10, 12 and 14 with areas, lines and labels -> work/M*.bin, and the points of interest."""
import pickle
import struct
import sys
from multiprocessing import Pool

import contourpy
import numpy as np
import shapely
from shapely import STRtree

from common import *

ZOOMS = (8, 10, 12, 14)
STEP = {8: 0, 10: 200, 12: 100, 14: 20}           # contour lines, metres
TOL_AREA = {8: 14, 10: 12, 12: 10, 14: 8}         # simplification, tile units (16 = one pixel at the tile's own zoom)
TOL_LINE = {8: 12, 10: 10, 12: 8, 14: 5}
MIN_AREA = {8: 6000, 10: 3500, 12: 2500, 14: 500}
ROAD = {"motorway": "motorway", "trunk": "primary", "primary": "primary", "secondary": "secondary", "tertiary": "tertiary", "residential": "street", "unclassified": "street",
        "living_street": "street", "unknown": "service", "service": "service", "track": "track", "path": "path", "bridleway": "path", "footway": "footway", "pedestrian": "footway",
        "cycleway": "footway", "steps": "steps"}
FROM_ZOOM = {"motorway": 8, "primary": 8, "secondary": 10, "tertiary": 10, "street": 12, "track": 12, "path": 12, "service": 14, "footway": 14, "steps": 14,
             "river": 8, "stream": 12, "rail": 10, "border": 8, "cliff": 14, "power": 14, "lift": 12}


def areas():
    out = []
    def add(kind, sql):
        _, g = load(sql)
        g = shapely.make_valid(g)
        out.append((np.full(len(g), AREA[kind], np.uint8), g))
    C = "select g from '@cover.parquet' where ct.max_zoom=15 and subtype="
    add("shrub", C + "'shrub'"); add("rock", C + "'barren'"); add("forest", C + "'forest'"); add("wetland", C + "'wetland'")
    L = "select g from '@land.parquet' where octet_length(g)>60 and class in "
    add("forest", L + "('wood','forest')"); add("shrub", L + "('scrub','heath')"); add("rock", L + "('scree','bare_rock','sand','beach','shingle')")
    U = "select g from '@use.parquet' where class in "
    add("orchard", U + "('orchard','vineyard')"); add("urban", U + "('residential','commercial','retail','farmyard')"); add("park", U + "('park','cemetery','pitch')")
    add("industrial", U + "('industrial','quarry')")
    add("water", "select g from '@water.parquet' where class not in ('swimming_pool','wastewater','bay','cape','reflecting_pool') and subtype<>'physical'")
    t, g = np.concatenate([a for a, _ in out]), np.concatenate([b for _, b in out])
    keep = np.isin(shapely.get_type_id(g), (3, 6, 7))
    return t[keep], g[keep]


def lines(land):
    out = []
    def add(kinds, g, names=None):
        out.append((np.array([LINE[k] for k in kinds], np.uint8), np.array([FROM_ZOOM[k] for k in kinds], np.uint8), g, np.array(names or [""] * len(g), object)))
    r, g = load("select class,subtype,n,g from '@seg.parquet' where (subtype='road' or subtype='rail' and class<>'subway' and not coalesce(list_contains(flatten([x.values for x in f]),'is_tunnel'),false)) and class is not null and not coalesce(list_contains(flatten([x.values for x in f]),'is_indoor'),false)")
    add([ROAD.get(x[0], "service") if x[1] == "road" else "rail" for x in r], g, [x[2] or "" if x[1] == "road" else "" for x in r])
    r, g = load("select class,g from '@water.parquet' where class in ('river','canal','stream','ditch','drain')")
    ok = np.isin(shapely.get_type_id(g), (1, 5))
    add([("river" if x[0] == "river" else "stream") for x, k in zip(r, ok) if k], g[ok])
    for kind, sql in (("cliff", "select g from '@land.parquet' where class in ('cliff')"), ("power", "select g from '@infra.parquet' where class in ('power_line')"),
                      ("lift", "select g from '@infra.parquet' where class in ('chair_lift','gondola','drag_lift','cable_car','platter','t-bar')")):
        _, g = load(sql)
        g = g[np.isin(shapely.get_type_id(g), (1, 5))]
        add([kind] * len(g), g)
    b = shapely.boundary(land)
    add(["border"], np.array([b]))
    return [np.concatenate([o[i] for o in out]) for i in range(4)]


def points():
    """names and points of interest: (category, importance 0..3, x, y, height or None, name)"""
    out = []
    def add(cat, prio, r, g, h=None):
        c = shapely.centroid(g) if len(g) else g
        for i, (x, y) in enumerate(zip(shapely.get_x(c), shapely.get_y(c))):
            if x == x: out.append((CAT[cat], prio(r[i]) if callable(prio) else prio, int(x), int(y), h(r[i]) if h else None, (r[i][0] or "").split(";")[0].strip()))
    r, g = load("select n,class,subtype,p,g from '@div.parquet' where n is not null and subtype in ('locality','macrohood','neighborhood')")
    for i, x in enumerate(r):
        k = x[1] if x[2] == "locality" else "quarter"
        k = {"city": "city", "town": "town", "village": "village", "hamlet": "hamlet", "quarter": "quarter"}.get(k, "hamlet")
        q = 3 if k == "city" else 2 if (x[3] or 0) > 8000 else 1 if k in ("town", "village") else 0
        out.append((CAT[k], q, int(shapely.get_x(g[i])), int(shapely.get_y(g[i])), None, x[0].strip()))
    q = lambda f, w: load(f"select n,class,g from '@{f}.parquet' where {w}")
    r, g = load("select n,e,g from '@land.parquet' where class in ('peak','hill')")
    add("peak", lambda x: 0 if not x[0] else 3 if (x[1] or 0) > 2500 else 2 if (x[1] or 0) > 1800 else 1, r, g, lambda x: x[1])
    r, g = load("select n,e,g from '@land.parquet' where class='saddle'"); add("saddle", 1, r, g, lambda x: x[1])
    add("cave", 1, *q("land", "class='cave_entrance'"))
    add("water", 0, *q("water", "class in ('spring','hot_spring')")); add("water", 0, *q("infra", "class='drinking_water'")); add("fall", 1, *q("water", "class='waterfall'"))
    add("lake", 1, *q("water", "class in ('lake','reservoir') and n is not null"))
    add("view", 0, *q("infra", "class='viewpoint'")); add("camp", 1, *q("infra", "class='camp_site'")); add("info", 0, *q("infra", "class='information'"))
    add("tower", 0, *q("infra", "class in ('observation','watchtower')")); add("parking", 0, *q("infra", "class='parking'"))
    add("stop", 0, *q("infra", "class in ('bus_stop','bus_station','subway_station')")); add("stop", 1, *q("infra", "class in ('railway_station','railway_halt')"))
    hut = "(regexp_matches(lower(n),'(^|[^а-я])(хижа|заслон|навес)([^а-я]|$)') and not regexp_matches(lower(n),'ресторант|механа'))"
    add("hut", lambda x: 2 if x[0] and "навес" not in x[0].lower() else 0, *q("build", f"{hut} or class in ('shelter','cabin')"))
    r, g = load(f"select n,b,g from '@place.parquet' where k>.5 and {hut} and coalesce(b,'') not in ('restaurant')"); add("hut", lambda x: 0 if "навес" in x[0].lower() else 2, r, g)
    add("church", 0, *q("build", "class in ('church','chapel','monastery','mosque') or (subtype='religious')"))
    P = {"fuel": "gas_station", "pharmacy": "pharmacy_and_drug_store", "hospital": "hospital", "shop": "food_and_beverage_store convenience_store grocery_store supermarket", "food": "restaurant casual_eatery cafe fast_food_restaurant",
         "hotel": "hotel lodging private_lodging bed_and_breakfast resort", "police": "police_station", "sight": "historic_site museum monument", "camp": "campground"}
    for k, v in P.items():
        r, g = load(f"select n,b,g from '@place.parquet' where k>{'.75' if k in ('food', 'hotel', 'shop', 'sight', 'hospital') else '.6'} and n is not null and b in ('" + "','".join(v.split()) + f"') and not {hut}")
        add(k, 0, r, g)
    # the same thing twice: the same kind closer than 60 m, or the same name closer than 400 m
    seen, res = {}, []
    out.sort(key=lambda p: (-p[1], p[5] == "", -(p[4] or 0)))
    for p in out:
        near = [(p[2] // 1000 + i, p[3] // 1000 + j) for i in (-1, 0, 1) for j in (-1, 0, 1)]
        dup = False
        for c in near:
            for o in seen.get(c, ()):
                d = abs(o[2] - p[2]) + abs(o[3] - p[3])
                if o[0] == p[0] and (d < 140 or (d < 900 and p[5] and o[5].lower() == p[5].lower())): dup = True
        if not dup:
            seen.setdefault((p[2] // 1000, p[3] // 1000), []).append(p); res.append(p)
    return res


def show_from(p):
    """from which tile zoom a label is there"""
    c, q = p[0], p[1]
    if c == CAT["city"]: return 8
    if c == CAT["town"]: return 10 if q else 12
    if c == CAT["peak"]: return {3: 10, 2: 12, 1: 12}.get(q, 14)
    if c in (CAT["village"], CAT["hut"], CAT["lake"]): return 12
    return 14


def ragged(g, t, x0, y0, k, closed):
    """geometries -> tile coordinates and the start of each part"""
    g, idx = shapely.get_parts(g, return_index=True); t = t[idx]
    ok = np.isin(shapely.get_type_id(g), (3,) if closed else (1,)); g, t = g[ok], t[ok]
    if closed:
        g, idx = shapely.get_rings(g, return_index=True); t = t[idx].copy()
        t[1:][idx[1:] == idx[:-1]] |= 128        # the first ring is the outline, the others are holes
    if not len(g): return t, np.zeros((0, 2), np.int64), np.zeros(1, np.int64)
    xy, i = shapely.get_coordinates(g, return_index=True)
    starts = np.concatenate([[0], np.cumsum(np.bincount(i, minlength=len(g)))]).astype(np.int64)
    return t, np.rint((xy - (x0, y0)) / k).astype(np.int64), starts


def polygons(t, g, x0, y0, k):
    """areas: type, number of rings, the rings"""
    g, idx = shapely.get_parts(g, return_index=True); t = t[idx]
    ok = shapely.get_type_id(g) == 3; g, t = g[ok], t[ok]
    order = np.argsort(t, kind="stable"); g, t = g[order], t[order]
    return ragged(g, t, x0, y0, k, True)


def tile(z, tx, ty, A, L, C, pts):
    s, k = W >> z, 1 << (14 - z)
    x0, y0 = tx * s, ty * s
    at, ag = A
    g = shapely.simplify(ag, TOL_AREA[z] * k) if len(ag) else ag
    big = shapely.area(g) > MIN_AREA[z] * k * k if len(g) else np.zeros(0, bool)
    a = encode(*polygons(at[big], g[big], x0, y0, k), True, MIN_AREA[z]).tobytes() if big.any() else b""
    lt, lg = np.concatenate([C[0], L[0]]), np.concatenate([C[1], L[1]])
    if len(lg):
        lg = shapely.simplify(lg, TOL_LINE[z] * k)
        ln = shapely.length(lg) > np.where(lt == LINE["contour"], 60, 4 if z == 14 else 30) * k
        o = np.argsort(lt[ln], kind="stable")
        l = encode(*ragged(lg[ln][o], lt[ln][o], x0, y0, k, False), False, 0).tobytes()
    else: l = b""
    p = b""
    for c, q, x, y, h, n in pts:
        if x // s == tx and y // s == ty and show_from((c, q)) <= z:
            n = cut(n, 60)
            p += bytes([c, q]) + ((x - x0) // k).to_bytes(2, "little") + ((y - y0) // k).to_bytes(2, "little") + (h if h is not None else -32768).to_bytes(2, "little", signed=True) + bytes([len(n)]) + n
    if z == 14 and len(L[2]):       # the names of the streets, once in a tile, on the longest piece
        best = {}
        for n, ge in zip(L[2], L[1]):
            if n and (n not in best or shapely.length(ge) > best[n][0]): best[n] = (shapely.length(ge), ge)
        for n, (ln, ge) in best.items():
            if ln < 150: continue
            ge = max(shapely.get_parts(ge), key=shapely.length); m = shapely.line_interpolate_point(ge, .5, normalized=True)
            x, y = int(m.x - x0), int(m.y - y0)
            if 0 <= x < s and 0 <= y < s: n = cut(n, 48); p += bytes([CAT["street"], 0]) + struct.pack("<HHh", x, y, -32768) + bytes([len(n)]) + n
    if not (a or l or p): return b""
    return varint(len(a)) + varint(len(l)) + a + l + p


def clip(t, g, x0, y0, x1, y1):
    if not len(g): return t, g
    b = shapely.bounds(g)
    hit = (b[:, 0] < x1) & (b[:, 2] > x0) & (b[:, 1] < y1) & (b[:, 3] > y0)
    t, g, b = t[hit], g[hit], b[hit]
    inside = (b[:, 0] >= x0) & (b[:, 2] <= x1) & (b[:, 1] >= y0) & (b[:, 3] <= y1)
    if not inside.all():
        g = g.copy()
        g[~inside] = shapely.clip_by_rect(g[~inside], x0, y0, x1, y1)
        ok = ~shapely.is_empty(g); t, g = t[ok], g[ok]
    return t, g


def contours(x0, y0, x1, y1, step):
    (lo0, lo1), (la1, la0) = lonlat([x0, x1], [y0, y1])
    H = D["h"]
    c0, c1 = int((lo0 - H.x0) * 3600) - 1, int((lo1 - H.x0) * 3600) + 3
    r0, r1 = int((H.y1 - la1) * 3600) - 1, int((H.y1 - la0) * 3600) + 3
    c0, r0, c1, r1 = max(c0, 0), max(r0, 0), min(c1, H.a.shape[1]), min(r1, H.a.shape[0])
    a = H.a[r0:r1, c0:c1]
    n = max(1, step // 100) if step > 20 else 1
    a = a[::n, ::n]
    lo, la = H.x0 + (c0 + np.arange(a.shape[1]) * n) / 3600, np.radians(H.y1 - (r0 + np.arange(a.shape[0]) * n) / 3600)
    gen = contourpy.contour_generator((lo / 360 + .5) * W, (.5 - np.log(np.tan(np.pi / 4 + la / 2)) / (2 * np.pi)) * W, a, line_type="ChunkCombinedOffset", chunk_size=0)
    t, g = [], []
    for v in range(int(a.min() // step + 1) * step, int(a.max()) + 1, step):
        if v <= 0: continue
        pts, off = gen.lines(v + .3)
        if pts[0] is None: continue
        m = shapely.linestrings(pts[0], indices=np.repeat(np.arange(len(off[0]) - 1), np.diff(off[0].astype(np.int64))))
        g.append(m); t.append(np.full(len(m), LINE["contour100"] if v % (100 if step <= 100 else 1000) == 0 else LINE["contour"], np.uint8))
    if not g: return np.zeros(0, np.uint8), np.zeros(0, object)
    return np.concatenate(t), np.concatenate(g)


D = {}


def big_tile(job):
    """one tile of zoom 10 with all that is under it; zoom 8 on its own"""
    z, tx, ty = job
    out = {}
    s = W >> z
    x0, y0, x1, y1 = tx * s, ty * s, tx * s + s, ty * s + s
    cov = D["cover"]
    if not shapely.intersects(cov, shapely.box(x0, y0, x1, y1)): return out
    part = shapely.intersection(cov, shapely.box(x0 - s / 16, y0 - s / 16, x1 + s / 16, y1 + s / 16))
    m = s // 64 + 40
    i = np.sort(D["at"].query(shapely.box(x0, y0, x1, y1)))
    A = clip(D["areas"][0][i], D["areas"][1][i], x0, y0, x1, y1)
    j = np.sort(D["lt"].query(shapely.box(x0 - m, y0 - m, x1 + m, y1 + m)))
    lt, lz, lg, ln = (D["lines"][q][j] for q in range(4))
    pts = [p for p in D["points"] if x0 <= p[2] < x1 and y0 <= p[3] < y1]
    def fit(t, g):       # nothing outside the country and its edge
        if shapely.contains(part, shapely.box(x0, y0, x1, y1)): return t, g
        g = shapely.intersection(g, part); ok = ~shapely.is_empty(g); return t[ok], g[ok]
    A = fit(*A)
    def go(z2, ux, uy, A, L, C):
        s2 = W >> z2; k2 = 1 << (14 - z2); e = 64 * k2
        a0, b0 = ux * s2, uy * s2
        if not shapely.intersects(part, shapely.box(a0, b0, a0 + s2, b0 + s2)): return
        A = clip(*A, a0, b0, a0 + s2, b0 + s2)
        li, lgeo, lfrom, lname = L
        n = np.arange(len(li))
        n, lgeo = clip(n, lgeo, a0 - e, b0 - e, a0 + s2 + e, b0 + s2 + e); L = (li[n], lgeo, lfrom[n], lname[n])
        C = {zc: clip(*c, a0 - e, b0 - e, a0 + s2 + e, b0 + s2 + e) for zc, c in C.items() if zc >= z2}
        if z2 in ZOOMS and (z2 == 8) == (z == 8):
            see = L[2] <= z2
            b = tile(z2, ux, uy, A, (L[0][see], L[1][see], L[3][see]), C.get(z2, (np.zeros(0, np.uint8), np.zeros(0, object))), pts)
            if b: out[(z2, ux, uy)] = b
        if z2 < 14 and z != 8:
            for v in (0, 1):
                for u in (0, 1): go(z2 + 1, ux * 2 + u, uy * 2 + v, A, L, C)
    C = {} if z == 8 else {zc: fit(*contours(x0 - 400, y0 - 400, x1 + 400, y1 + 400, STEP[zc])) for zc in (10, 12, 14)}
    if len(lg): n, g = fit(np.arange(len(lt)), lg); L = (lt[n], g, lz[n], ln[n])
    else: L = (lt, lg, lz, ln)
    go(z, tx, ty, A, L, C)
    return out


if __name__ == "__main__":
    land = country(); D["cover"] = covered(land)
    D["areas"] = areas(); D["lines"] = lines(land); D["points"] = points()
    pickle.dump(D["points"], open(f"{WORK}/points.pkl", "wb"))
    print("areas", len(D["areas"][0]), "lines", len(D["lines"][0]), "points", len(D["points"]), flush=True)
    D["at"] = STRtree(D["areas"][1]); D["lt"] = STRtree(D["lines"][2]); D["h"] = Heights()
    only = [int(v) for v in sys.argv[1:3]]        # one tile of zoom 10, for a quick look
    jobs = []
    for z in (8, 10):
        a, b, nx, ny = grid(z, D["cover"])
        jobs += [(z, a + i, b + j) for j in range(ny) for i in range(nx) if not only or (z == 10 and [a + i, b + j] == only)]
    tiles = {}
    with Pool(4) as pool:
        for n, r in enumerate(pool.imap_unordered(big_tile, jobs, chunksize=1)):
            tiles.update(r)
            if n % 20 == 0: print(n, "/", len(jobs), len(tiles), flush=True)
    pickle.dump(tiles, open(f"{WORK}/tiles.pkl", "wb"))
    for z in ZOOMS:
        n = [len(v) for k, v in tiles.items() if k[0] == z]
        if n: print("zoom", z, len(n), "tiles", round(sum(n) / 1e6, 1), "MB, largest", max(n) // 1024, "KB")
