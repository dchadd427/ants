import sys

from lib import V, g, json, np, struct


def read(path):
    raw = path.read_bytes()
    l = struct.unpack_from("<I", raw, 12)[0]
    g.j = json.loads(raw[20 : l + 20])
    g.b = raw[l + 28 :]
    return g.j


def extent(q):
    return V([q.min(0), q.max(0)])


def box(name):
    read(name)
    q = [g.pos(p) for p in g.prim(0)]
    return extent(np.vstack(q))


def compare(f):
    old = box(f)
    new = box(g.P(sys.argv[1] if len(sys.argv) > 1 else "batch4") / f.name)
    j = g.j
    print(f.stem, new[0, 1], np.max(abs(old - new)), end=" ")
    assert abs(new[0, 1]) < 1e-7 and np.allclose(old, new, atol=1e-7)
    tracks = {}
    for a in j.get("animations", []):
        for c in a["channels"]:
            n = c["target"]["node"]
            s = a["samplers"][c["sampler"]]
            tracks[n, c["target"]["path"]] = g.arr(s["output"]).reshape(
                len(g.arr(s["input"])), -1
            )
    excess = 0
    for n, node in enumerate(j["nodes"]):
        if "mesh" not in node:
            continue
        scale = tracks.get((n, "scale"), np.ones((1, 3)))
        offset = tracks.get(
            (n, "translation"), V(node.get("translation", [0, 0, 0]))[None, :]
        )
        for p in g.prim(node["mesh"]):
            q = g.pos(p)
            if "targets" in p:
                ds = V([g.arr(d["POSITION"]) for d in p["targets"]])
                if not np.any(ds):
                    continue
                bounds = V(
                    [
                        extent(q + np.einsum("i,ijk->jk", w, ds))
                        for w in tracks[n, "weights"]
                    ]
                )
            else:
                bounds = extent(q)[None, :, :]
            bounds = bounds * scale[:, None, :] + offset[:, None, :]
            excess = max(
                excess, np.max(old[0] - bounds[:, 0]), np.max(bounds[:, 1] - old[1])
            )
    print(excess)
    assert excess < 1e-7


for f in g.P("sculpt/tmp_backups_batch4").glob("*.glb"):
    if "swimmer" not in f.name:
        compare(f)
