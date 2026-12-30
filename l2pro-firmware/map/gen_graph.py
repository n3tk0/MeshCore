# SPDX-License-Identifier: GPL-3.0-only
"""Part 2: the road network for routes on foot, by bicycle and by car -> work/graph.pkl
Every crossing is a node, every piece of road between two of them an edge in both directions. A second, coarse network
holds only the bigger roads with the crossings in between left out, for the middle of a long way."""
import pickle

import numpy as np
import shapely
from numba import njit

from common import *

CLASS = {"motorway": 0, "trunk": 1, "primary": 2, "secondary": 3, "tertiary": 4, "unclassified": 5, "residential": 6, "living_street": 7, "service": 8, "unknown": 8,
         "pedestrian": 9, "cycleway": 10, "footway": 11, "track": 12, "path": 13, "bridleway": 13, "steps": 14}
SPEED = [120, 80, 75, 65, 55, 40, 35, 15, 15, 5, 5, 5, 18, 5, 5]          # by car, where no limit is known
FOOT, BIKE, CAR = 1, 2, 4
USUAL = [CAR, CAR | BIKE, 7, 7, 7, 7, 7, 7, 7, FOOT | BIKE, FOOT | BIKE, FOOT | BIKE, 7, FOOT | BIKE, FOOT | BIKE]
MODES = {"foot": FOOT, "bicycle": BIKE, "motor_vehicle": CAR, "car": CAR, "vehicle": BIKE | CAR}
Z_FULL, Z_MAIN = 14, 10
MAIN = 5                          # classes below this one are in the coarse network


def access(cls, rules):
    """who may go: forward, backward"""
    r = [USUAL[cls], USUAL[cls]]
    if cls <= 1: r = [r[0], r[1]]
    for a in sorted(rules or [], key=lambda a: a["when"] is not None and a["when"]["mode"] is not None):      # the general ones first
        w = a["when"] or {}
        if w.get("during") or w.get("vehicle") or a["between"]: continue
        if a["access_type"] != "denied" and (w.get("recognized") or [u for u in w.get("using") or [] if u not in ("at_destination", "as_customer")]): continue
        who = 0
        for m in w.get("mode") or ["foot", "vehicle"]: who |= MODES.get(m, 0)
        if w.get("heading") and not w.get("mode"): who &= ~FOOT         # a one-way street is not one for walkers
        for d in (0, 1):
            if w.get("heading") == ("backward", "forward")[d]: continue
            r[d] = r[d] | who if a["access_type"] != "denied" else r[d] & ~who
    return r


def limit(v):
    for x in v or []:
        m = x["max_speed"]
        if m and not (x["when"] and any(x["when"].values())): return round(m["value"] * (1.61 if m["unit"] == "mph" else 1))
    return 0


def edges_of(cov, H):
    r, g = load("select class,n,subclass,connectors,a,s,f,r,v,g from '@seg.parquet' where subtype='road' and class is not null and len(connectors)>1")
    keep = shapely.intersects(cov, g); r = [x for x, k in zip(r, keep) if k]; g = g[keep]
    print("roads", len(r), flush=True)
    xy, gi = shapely.get_coordinates(g, return_index=True)
    first = np.concatenate([[0], np.cumsum(np.bincount(gi, minlength=len(g)))])
    step = np.hypot(*np.diff(xy, axis=0, prepend=xy[:1]).T); step[first[:-1]] = 0
    along = np.cumsum(step)
    ele = H.at(xy[:, 0], xy[:, 1])
    ids, names, nm = {}, {"": 0}, [""]
    E, geo = [], []
    for i, (cls, n, sub, con, acc, surf, flags, routes, speed, _) in enumerate(r):
        c = CLASS.get(cls)
        fl = {v for f in flags or [] if not f["between"] for v in f["values"]}
        if c is None or fl & {"is_under_construction", "is_abandoned", "is_indoor"}: continue
        a, b = first[i], first[i + 1]
        L = along[b - 1] - along[a]
        ref = next((x["ref"] for x in routes or [] if x["ref"] and x["network"] and x["network"].startswith("bg") and not x["ref"].startswith("E")), None) if c < 5 else None
        t = n or (("А" + ref[1:] if ref[0] in "AА" else "път " + ref) if ref else "")
        t = cut(t, 48).decode()
        if t not in names: names[t] = len(nm); nm.append(t)
        su = (surf or [{}])[0].get("value")
        rough = 0 if su in ("paved", "metal", "paving_stones") else 1 if su else 2 if c in (12, 13) else 0        # 0 hard, 1 loose, 2 not known
        fw, bw = access(c, acc)
        sp = limit(speed) or (50 if sub == "link" else SPEED[c])
        level = "is_bridge" in fl or "is_tunnel" in fl
        last, lid = a, None
        for k in con:
            j = a + int(np.searchsorted(along[a:b] - along[a], k["at"] * L))
            if j >= b: j = b - 1
            if j > a and k["at"] * L - (along[j - 1] - along[a]) < along[j] - along[a] - k["at"] * L: j -= 1
            node = ids.setdefault(k["connector_id"], len(ids))
            if lid is not None and j > last:
                E.append((lid, node, last, j, c, rough, fw, bw, min(sp, 140), names[t], level))
            last, lid = j, node
    print("nodes", len(ids), "edges", len(E), flush=True)
    return np.array(E, np.int64), xy, along, ele, nm, len(ids)


@njit
def climbs(E, ele):
    up, down = np.zeros(len(E)), np.zeros(len(E))
    for i in range(len(E)):
        a, b = E[i, 2], E[i, 3]
        if E[i, 10]:
            d = ele[b] - ele[a]
            if d > 0: up[i] = d
            else: down[i] = -d
            continue
        for j in range(a + 1, b + 1):
            d = ele[j] - ele[j - 1]
            if d > 0: up[i] += d
            else: down[i] -= d
    return up, down


@njit
def islands(n, a, b, ok, least):
    """edges that hang on a piece of network with fewer nodes than this lead nowhere"""
    p = np.arange(n)
    def root(x):
        while p[x] != x:
            p[x] = p[p[x]]
            x = p[x]
        return x
    for i in range(len(a)):
        if ok[i]:
            x, y = root(a[i]), root(b[i])
            if x != y: p[x] = y
    size = np.zeros(n, np.int64)
    for i in range(n): size[root(i)] += 1
    out = ok.copy()
    for i in range(len(a)):
        if ok[i] and size[root(a[i])] < least: out[i] = False
    return out


def pack(z, area, nx, ny, nele, E, up, down, length, geom, nm, other, main_geom=None):
    """one network -> {(z,x,y): bytes} and the number of each node: tile * 65536 + place in it.
    A tile: u16 nodes, u16 names, u32 edges, u32 bytes of shapes; nodes of 16 bytes, edges of 12, then what only the drawing needs:
    for each edge its name (u16) and its shape (u32), the shapes, the names."""
    gx, gy, cols, nrows = grid(z, area)
    assert cols * nrows < 65536
    s = W >> z
    x, y = np.rint(nx).astype(np.int64), np.rint(ny).astype(np.int64)
    tx, ty = np.clip(x // s - gx, 0, cols - 1), np.clip(y // s - gy, 0, nrows - 1)
    t = ty * cols + tx
    used = np.zeros(len(x), bool); used[E[:, 0]] = used[E[:, 1]] = True
    order = np.lexsort((np.arange(len(x)), t)); order = order[used[order]]
    ids = np.full(len(x), 0xFFFFFFFF, np.int64)
    ts, start = np.unique(t[order], return_index=True)
    ends = np.append(start[1:], len(order))
    for a, b in zip(start, ends): ids[order[a:b]] = t[order[a]] * 65536 + np.arange(b - a)
    # both directions, sorted by the node they start from
    m = len(E)
    src, dst = np.concatenate([E[:, 0], E[:, 1]]), np.concatenate([E[:, 1], E[:, 0]])
    acc = np.concatenate([E[:, 6], E[:, 7]])
    u, d = np.concatenate([up, down]), np.concatenate([down, up])
    o = np.argsort(ids[src], kind="stable")
    cnt = np.bincount(src, minlength=len(x)); 
    pos = np.searchsorted(ids[src][o], ids[order])
    out = {}
    for a, b in zip(start, ends):
        nodes = order[a:b]; k = len(nodes); tl = int(t[nodes[0]])
        es = o[pos[a]:pos[b - 1] + cnt[nodes[-1]]]
        rec = np.zeros(len(es), np.dtype([("to", "<u4"), ("len", "<u2"), ("cls", "u1"), ("fl", "u1"), ("speed", "u1"), ("up", "u1"), ("down", "u1"), ("high", "u1")]))
        more = np.zeros(len(es), np.dtype([("name", "<u2"), ("geom", "<u4")]))
        e = es % m
        x0, y0 = (tl % cols + gx) * s, (tl // cols + gy) * s
        blob, where, local, ln = bytearray(), {}, {0: 0}, [b""]
        for q, ei in enumerate(e):
            if ei not in where: where[ei] = len(blob); blob += geom(ei)
            v = int(E[ei, 9])
            if v not in local: local[v] = len(ln); ln.append(nm[v].encode())
            more["geom"][q] = where[ei]; more["name"][q] = local[v]
        rec["to"], rec["len"], rec["cls"] = ids[dst[es]], np.clip(length[e], 1, 65535), E[e, 4] | E[e, 5] << 5
        rec["fl"] = acc[es] | (es >= m) << 3; rec["speed"] = E[e, 8]
        ui, di = (np.minimum(np.rint(v[es]), 4095).astype(np.int64) for v in (u, d)); rec["up"], rec["down"], rec["high"] = ui & 255, di & 255, ui >> 8 | di >> 8 << 4
        nr = np.zeros(k, np.dtype([("adj", "<u4"), ("other", "<u4"), ("x", "<u2"), ("y", "<u2"), ("ele", "<i2"), ("n", "<u2")]))
        c = cnt[nodes]; nr["adj"] = np.concatenate([[0], np.cumsum(c)[:-1]]); nr["n"] = c; nr["other"] = other[nodes]
        kq = s // 4096 if s > 65536 else 1
        nr["x"], nr["y"], nr["ele"] = np.clip((x[nodes] - x0) // kq, 0, 65535), np.clip((y[nodes] - y0) // kq, 0, 65535), np.rint(nele[nodes])
        off = np.cumsum([0] + [len(v) for v in ln]).astype("<u4")
        head = k.to_bytes(2, "little") + len(ln).to_bytes(2, "little") + len(es).to_bytes(4, "little") + len(blob).to_bytes(4, "little")
        out[(z, tl % cols + gx, tl // cols + gy)] = head + nr.tobytes() + rec.tobytes() + more.tobytes() + bytes(blob) + off.tobytes() + b"".join(ln)
    return out, ids


def shape(pts):
    """an edge's points without its two ends, as steps from its first node"""
    p = np.rint(pts).astype(np.int64)
    b = varint(len(p) - 2)
    d = np.diff(p[:-1], axis=0)
    for dx, dy in d.tolist(): b += varint(dx << 1 if dx >= 0 else (-dx << 1) - 1) + varint(dy << 1 if dy >= 0 else (-dy << 1) - 1)
    return b


def thin(p, tol):
    return shapely.get_coordinates(shapely.simplify(shapely.linestrings(p), tol))


def main():
    cov = covered(country())
    E, xy, along, ele, nm, n = edges_of(cov, Heights())
    up, down = climbs(E, ele)
    length = (along[E[:, 3]] - along[E[:, 2]]) * metres(xy[E[:, 2], 1])
    for bit in (FOOT, BIKE, CAR):
        ok = ((E[:, 6] | E[:, 7]) & bit) > 0
        good = islands(n, E[:, 0], E[:, 1], ok, 40)
        for col in (6, 7): E[~good, col] &= ~bit
        print("mode", bit, "edges", int(good.sum()), "of", int(ok.sum()))
    ok = (E[:, 6] | E[:, 7]) > 0
    E, up, down, length = E[ok], up[ok], down[ok], length[ok]
    nx, ny, ne = np.zeros(n), np.zeros(n), np.zeros(n)
    nx[E[:, 0]], ny[E[:, 0]], ne[E[:, 0]] = xy[E[:, 2], 0], xy[E[:, 2], 1], ele[E[:, 2]]
    nx[E[:, 1]], ny[E[:, 1]], ne[E[:, 1]] = xy[E[:, 3], 0], xy[E[:, 3], 1], ele[E[:, 3]]
    # the coarse network: chains of bigger roads of one kind become one edge
    big = np.nonzero(E[:, 4] < MAIN)[0]
    adj = {}
    for i in big: adj.setdefault(int(E[i, 0]), []).append(int(i)); adj.setdefault(int(E[i, 1]), []).append(int(i))
    look = [4, 5, 8, 9]
    def through(v):
        a = adj[v]
        if len(a) != 2 or a[0] == a[1]: return False
        p, q = E[a[0]], E[a[1]]
        if any(p[c] != q[c] for c in look): return False
        f = lambda e, into: (e[6], e[7]) if (e[1] == v) == into else (e[7], e[6])       # along, against, seen in one direction
        return tuple(f(p, True)) == tuple(f(q, False))
    ends = {v for v in adj if not through(v)}
    CE, cu, cd, cl, cg, done = [], [], [], [], [], set()
    def chain(v, i):
        pts, L, U, Dn, at, e0 = [np.array([[nx[v], ny[v]]])], 0, 0, 0, v, None
        while True:
            done.add(i); e = E[i]; fw = e[0] == at
            p = xy[e[2]:e[3] + 1]; pts.append((p if fw else p[::-1])[1:]); L += length[i]
            U += up[i] if fw else down[i]; Dn += down[i] if fw else up[i]
            if e0 is None: e0 = (e, fw)
            at = int(e[1] if fw else e[0])
            if at in ends or at == v or L > 50000: break
            i = next(j for j in adj[at] if j != i)
            if i in done: break
        e, fw = e0
        CE.append([v, at, 0, 0, e[4], e[5], e[6] if fw else e[7], e[7] if fw else e[6], e[8], e[9], 0]); cu.append(U); cd.append(Dn); cl.append(L); cg.append(np.concatenate(pts))
        return at
    for v in sorted(ends):
        for i in adj[v]:
            if i not in done:
                at = chain(v, i)
                if at not in ends: ends.add(at); 
    for i in big:
        if int(i) not in done: ends.add(int(E[i, 0])); chain(int(E[i, 0]), int(i))
    # a chain cut for its length goes on from there
    for v in list(ends):
        for i in adj.get(v, []):
            if i not in done: chain(v, i)
    CE = np.array(CE, np.int64); print("coarse: nodes", len(ends), "edges", len(CE), "km", round(sum(cl) / 1000), "of", round(length[big].sum() / 1000), flush=True)
    none = np.full(n, 0xFFFFFFFF, np.int64)
    _, full_id = pack_ids(Z_FULL, cov, nx, ny, E)
    main_t, main_id = pack(Z_MAIN, cov, nx, ny, ne, CE, np.array(cu), np.array(cd), np.array(cl), lambda i: shape(thin(cg[i], 12)), nm, full_id)
    full_t, _ = pack(Z_FULL, cov, nx, ny, ne, E, up, down, length, lambda i: shape(thin(xy[E[i, 2]:E[i, 3] + 1], 3)), nm, main_id)
    pickle.dump((full_t, main_t), open(f"{WORK}/graph.pkl", "wb"))
    for t in (full_t, main_t): v = [len(b) for b in t.values()]; print(len(v), "tiles", round(sum(v) / 1e6, 1), "MB, largest", max(v) // 1024, "KB")
    # streets for the search: one point for each name in a place
    big_names = {}
    for i in np.nonzero(E[:, 9])[0]:
        k = (int(E[i, 9]), int(nx[E[i, 0]] // 6000), int(ny[E[i, 0]] // 6000))
        if k not in big_names or length[i] > big_names[k][0]: j = (E[i, 2] + E[i, 3]) // 2; big_names[k] = (length[i], int(xy[j, 0]), int(xy[j, 1]))
    pickle.dump([(nm[k[0]], v[1], v[2]) for k, v in big_names.items()], open(f"{WORK}/streets.pkl", "wb"))


def pack_ids(z, area, nx, ny, E):
    """only the numbers pack() will give"""
    gx, gy, cols, nrows = grid(z, area); s = W >> z
    x, y = np.rint(nx).astype(np.int64), np.rint(ny).astype(np.int64)
    t = np.clip(y // s - gy, 0, nrows - 1) * cols + np.clip(x // s - gx, 0, cols - 1)
    used = np.zeros(len(x), bool); used[E[:, 0]] = used[E[:, 1]] = True
    order = np.lexsort((np.arange(len(x)), t)); order = order[used[order]]
    ids = np.full(len(x), 0xFFFFFFFF, np.int64)
    ts, start = np.unique(t[order], return_index=True); ends = np.append(start[1:], len(order))
    for a, b in zip(start, ends): ids[order[a:b]] = t[order[a]] * 65536 + np.arange(b - a)
    return None, ids


if __name__ == "__main__":
    main()
