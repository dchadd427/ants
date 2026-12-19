from collections import defaultdict

import build as g
import numpy as np
from numpy import cos, pi, sin


def attrs(p):
    a = p["attributes"]
    return np.hstack(
        [g.get(a[k]) for k in ("POSITION", "NORMAL", "TEXCOORD_0", "TANGENT") if k in a]
    ).astype(float)


def face(out, k, q, f):
    q = q.reshape(-1, q.shape[-1])
    f = np.array(f).reshape(-1, 3)
    if len(f):
        out[k].append((q, f))


def grid(out, k, q, flip=False):
    h, w = q.shape[:2]
    i = np.arange(h * w).reshape(h, w)[:-1, :-1].ravel()
    f = (i[:, None] + [0, 1, w, 1, w + 1, w]).reshape(-1, 3)
    face(out, k, q, f[:, ::-1] if flip else f)


def mat(label, col):
    g.j["materials"].append(
        dict(
            name=label,
            doubleSided=True,
            pbrMetallicRoughness=dict(
                baseColorFactor=col + [1], roughnessFactor=0.56, metallicFactor=0
            ),
        )
    )
    return len(g.j["materials"]) - 1


def chunk(i, out):
    ps = []
    for k, parts in out.items():
        qq, ff = zip(*parts)
        q = np.vstack(qq)
        f = np.vstack([v + o for v, o in zip(ff, np.cumsum([0] + list(map(len, qq))))])
        idx, f = np.unique(f.ravel(), return_inverse=True)
        q = q[idx]
        a = dict(POSITION=g.put(q[:, :3], "POSITION"))
        if q.shape[1] == 3 and "crumb" in g.j["materials"][k]["name"]:
            x, y, z = q.T
            u = (
                (x - z) * 0.707
                if g.j["materials"][k]["name"] == "Cornmeal crumb"
                else x + z * 1.55
            )
            a["TEXCOORD_0"] = g.put(np.c_[u, y] * 3.7, "UV")
            g.j["materials"][k]["pbrMetallicRoughness"].update(
                baseColorTexture=dict(index=crumb_texture), baseColorFactor=[1, 1, 1, 1]
            )
        if q.shape[1] >= 6:
            a["NORMAL"] = g.put(g.unit(q[:, 3:6]), "NORMAL")
        if q.shape[1] >= 8:
            a["TEXCOORD_0"] = g.put(q[:, 6:8], "UV")
        if q.shape[1] == 12:
            a["TANGENT"] = g.put(
                np.c_[g.unit(q[:, 8:11]), np.where(q[:, 11] < 0, -1, 1)], "TANGENT"
            )
        ps.append(dict(material=k, attributes=a, indices=g.put(f.ravel(), "indices")))
    j = g.j
    node = len(j["nodes"])
    j["nodes"].append(dict(name="Chunk_%02d" % i, mesh=len(j["meshes"])))
    j["meshes"].append(dict(primitives=ps))
    j["scenes"][0]["nodes"].append(node)
    t = 0.6 * i
    g.track(
        node,
        "scale",
        [0, t, 6] if i < 10 else [0, 6],
        np.array([[1] * 3] + [[0] * 3] * (2 if i < 10 else 1)),
        "STEP",
    )


def cut(out, p, q, val, lo, hi, core=None):
    # Intersections are interpolated on source edges so adjacent pieces share a boundary.
    k = p["material"]
    f = g.get(p["indices"]).reshape(-1, 3)
    v = val[f]
    f = f[(v.max(1) >= lo) & (v.min(1) <= hi)]
    v = val[f]
    inside = (v.min(1) >= lo) & (v.max(1) <= hi)
    face(out, k, q, f[inside])
    for side, t in [(1, lo), (-1, hi)]:
        crossing = f[(v.min(1) < t) & (v.max(1) > t)]
        edges = []
        for tri in crossing:
            poly = []
            ends = []
            for l, r in zip(tri, tri[[1, 2, 0]]):
                if side * (val[l] - t) >= 0:
                    poly.append(q[l])
                if (val[l] - t) * (val[r] - t) < 0:
                    a, b = sorted([l, r])
                    pt = q[a] + (q[b] - q[a]) * ((t - val[a]) / (val[b] - val[a]))
                    poly.append(pt)
                    ends.append(pt[:3])
            face(
                out, k, np.array(poly), [[0, m, m + 1] for m in range(1, len(poly) - 1)]
            )
            if len(ends) == 2:
                edges.append(ends)
        if not edges:
            continue
        e = np.array(edges)
        c = e.mean((0, 1))
        if isinstance(core, tuple):
            c = np.array([t / 2**0.5, 0.102, t / 2**0.5])
            inner = c + (e - c) * 0.67
            for a, b in zip(e, inner):
                face(out, core[0], np.vstack([a, b]), [[0, 1, 2], [2, 1, 3]])
                face(out, core[1], np.vstack([b, c]), [[0, 1, 2]])
        else:
            for ab in e:
                face(out, core, np.vstack([ab, c]), [[0, 1, 2]])


def init(name):
    global crumb_texture
    # Reuse the original fine golden crumb photograph for the sliced bread.
    if name == "pizza_s1":
        g.read("corndog_s1")
        im = g.j["images"][6].copy()
        v = g.j["bufferViews"][im["bufferView"]]
        o = v["byteOffset"]
        plate = g.b[o : o + v["byteLength"]]
    g.read(name)
    crumb_texture = 6
    if name == "pizza_s1":
        g.b.extend(bytes(-len(g.b) % 4))
        im["bufferView"] = len(g.j["bufferViews"])
        g.j["bufferViews"].append(
            dict(buffer=0, byteLength=len(plate), byteOffset=len(g.b))
        )
        g.b.extend(plate)
        crumb_texture = len(g.j["textures"])
        g.j["textures"].append(dict(source=len(g.j["images"])))
        g.j["images"].append(im)
    g.start("Demo_Eat")
    j = g.j
    ps = [p for m in j["meshes"] for p in m["primitives"]]
    j.update(nodes=[], meshes=[], scenes=[dict(nodes=[])])
    return ps


def corn():
    ps = init("corndog_s1")
    g.j["nodes"].append(dict(name="NonEdible_Core", mesh=0))
    g.j["meshes"].append(dict(primitives=[ps[0]]))
    g.j["scenes"][0]["nodes"].append(0)
    core = (
        mat("Cornmeal crumb", [0.94, 0.55, 0.18]),
        mat("Frankfurter", [0.59, 0.119, 0.079]),
    )
    mustard = mat("Mustard center", [0.96, 0.54, 0.008])
    limits = np.r_[-1, np.linspace(-0.441, 0.198, 9), 1]
    for i, (lo, hi) in enumerate(zip(limits, limits[1:]), 1):
        out = defaultdict(list)
        for p in ps[1:]:
            q = attrs(p)
            x, y, z = q[:, :3].T
            u = (x + z) / 2**0.5
            v = (x - z) / 2**0.5
            val = (
                u
                + 0.011 * sin(65 * v + 13 * y)
                + 0.008 * cos(55 * y - 20 * v)
                + 0.003 * sin(112 * v - 40 * y)
            )
            if p["material"] == 1:
                if i == 10:
                    face(out, 1, q, g.get(p["indices"]))
            else:
                cut(out, p, q, val, lo, hi, core if p["material"] == 2 else mustard)
        chunk(i, out)
    # Release the paddle to the ground when the last supporting bite vanishes.
    depth = attrs(ps[0])[:, 1].min()
    g.track(0, "translation", [0, 6], np.array([[0, 0, 0], [0, -depth, 0]]), "STEP")
    g.save("corndog_eatable")


def pizza():
    ps = init("pizza_s1")
    crumb = mat("Baked crumb", [0.88, 0.49, 0.197])
    sauce = mat("Tomato filling", [0.54, 0.042, 0.008])
    cheese = mat("Molten cheese", [1, 0.69, 0.26])
    meat = mat("Pepperoni interior", [0.54, 0.064, 0.028])
    cols = np.arange(-5, 24) % 144

    def rings(k):
        a = attrs(ps[k])
        return a[: len(a) // 145 * 145].reshape(-1, 145, 12)[:, cols]

    cap = rings(0)
    top = rings(1)
    red = rings(2)
    sole = rings(4)
    center = np.tile(attrs(ps[1])[-1], (1, len(cols), 1))
    upper = np.concatenate([center, top, red[1:], cap[1:]])
    lower = upper[:60].copy()
    lower[:, :, 1] = 0
    lower[:, :, 3:6] = [0, -1, 0]
    lower[:, :, 8:] = [1, 0, 0, 1]
    lower[:, :, 6:8] = 0.5 + lower[:, :, [0, 2]]
    lower[-1] = sole[0]
    lower = np.concatenate(
        [lower, sole[1:11], (sole[10:11] + sole[11:12]) / 2, sole[11:]]
    )
    # Radii for the material borders and the scalloped bite contours.
    cuts = [0, 15, 24, 32, 39, 45, 51, 59, 66, 73, 81]
    sal = attrs(ps[3])
    r = np.linalg.norm(sal[:, [0, 2]], axis=1)
    theta = np.arctan2(sal[:, 2], sal[:, 0])
    r = np.where(abs(theta - 0.393) < 0.61, r, 2.0)

    def wall(out, a, b, crust):
        if crust:
            grid(out, crumb, np.stack([a, b]))
        else:
            d = a + (b - a) * 0.69
            e = a + (b - a) * 0.81
            for k, u, v in [(crumb, a, d), (sauce, d, e), (cheese, e, b)]:
                grid(out, k, np.stack([u, v]))

    for i, (l, h) in enumerate(zip(cuts, cuts[1:]), 1):
        out = defaultdict(list)
        u = upper[l : h + 1]
        d = lower[l : h + 1]
        grid(out, 1 if h <= 51 else 2 if h <= 59 else 0, u)
        grid(out, 4, d, True)
        for idx in [0, -1]:
            wall(out, d[:, idx, :3], u[:, idx, :3], l >= 59)
            if (idx == 0 and l > 0) or (idx == -1 and h < 81):
                wall(out, d[idx, :, :3], u[idx, :, :3], (l if idx == 0 else h) >= 59)
        if l < 51:
            cut(
                out,
                ps[3],
                sal,
                r,
                np.linalg.norm(upper[l, 0, [0, 2]]),
                np.linalg.norm(upper[h, 0, [0, 2]]),
                meat,
            )
        for k, parts in out.items():
            for n, (q, f) in enumerate(parts):
                q = q.copy()
                x, y, z = q[:, :3].T
                rad = np.hypot(x, z)
                a = np.arctan2(z, x) - pi / 8
                rr = rad + 0.009 * sin(17 * a + rad * 15) * np.sin(
                    np.clip(rad / 0.435, 0, 1) * pi
                )
                q[:, 0] = rr * cos(a) - 0.215
                q[:, 2] = rr * sin(a)
                for off in [3, 8]:
                    if q.shape[1] > off:
                        x, z = q[:, [off, off + 2]].T
                        q[:, off] = x * cos(pi / 8) + z * sin(pi / 8)
                        q[:, off + 2] = z * cos(pi / 8) - x * sin(pi / 8)
                parts[n] = (q, f)
        chunk(i, out)
    g.save("pizza_eatable")


if __name__ == "__main__":
    pizza()
    corn()
