from model import *

ids, meta = json.load(open("swimmer22/poses.json"))
poses = np.memmap("swimmer22/poses.bin", "f", "r").reshape(len(meta), -1, 3)
others = [geo(*pair) for pair in ids]
kit = [p for i, p in enumerate(g.prim(7)) if i in [1, 3, 4, 5] or i >= 10] + g.prim(43)
x = np.vstack(list(map(g.pos, kit)))
u, v = [np.vstack([g.arr(p["targets"][k]["POSITION"]) for p in kit]) for k in [0, 1]]


def inside(x, verts):
    lo = verts.min(0)
    hi = verts.max(0)
    a, b, c = x.T
    return np.flatnonzero(
        (a >= lo[0])
        & (a <= hi[0])
        & (b >= lo[1])
        & (b <= hi[1])
        & (c >= lo[2])
        & (c <= hi[2])
    )


def run(part, N):
    cache = {}
    B = tree(body, faces)
    out = []
    movable = np.any(u != 0, 1) | np.any(v != 0, 1)
    static = np.zeros(len(x), "f")
    ix = inside(x, body)
    ix = ix[~movable[ix]]
    static[ix] = [signed(B, Vector(z)) for z in x[ix]]
    for h in range(part, len(meta), N):
        name, t, a, b, *mat = meta[h]
        scale = float(np.linalg.norm(mat[:3]))
        if scale < 1e-9:
            continue
        w = x + a * u + b * v
        key = (a, b)
        if key not in cache:
            d = static.copy()
            ix = inside(w, body)
            ix = ix[movable[ix]]
            d[ix] = [signed(B, Vector(z)) for z in w[ix]]
            if len(cache) < 90:
                cache[key] = d
        else:
            d = cache[key]
        d = d.copy()
        counts = [int((d < 0).sum())]
        start = 0
        for base, f in others:
            verts = poses[h, start : start + len(base)]
            start += len(base)
            ix = inside(w, verts)
            if not len(ix):
                counts.append(0)
                continue
            T = tree(verts, f)
            vals = np.array([signed(T, Vector(z)) for z in w[ix]])
            counts.append(int((vals < 0).sum()))
            d[ix] = np.minimum(d[ix], vals)
        bad = np.flatnonzero(d < 0)
        out.append(
            (h, len(bad), float(d.min()) * 1000, scale * float(d.min()) * 1000, counts)
        )
        if h == 0 or (h // N) % 100 == 0:
            print(out[-1], flush=True)
    json.dump(out, open("swimmer22/" + sys.argv[2] + str(part) + ".json", "w"))


if __name__ == "__main__":
    run(int(sys.argv[3]), 6)
