from audit import *

B = tree(body, faces)
for p in kit[6:9]:
    q = g.pos(p)
    f = g.arr(p["indices"]).reshape(-1, 3)
    assert not B.overlap(tree(q, f.tolist()))
    points = q[f]
    for a in [
        points.mean(1),
        *(0.5 * (points[:, i] + points[:, (i + 1) % 3]) for i in range(3)),
    ]:
        d = np.array([signed(B, Vector(z)) for z in a]) * 1000
        print(d.min(), d.max(), flush=True)
# Rigid chest versus all moving meshes
fixed = [
    tree(g.pos(p), g.arr(p["indices"]).reshape(-1, 3).tolist())
    for p in kit[6:9] + g.prim(43)
]
for h, m in enumerate(meta):
    if not np.linalg.norm(m[4:7]):
        continue
    start = 0
    for base, f in others:
        verts = poses[h, start : start + len(base)]
        start += len(base)
        if verts[:, 1].max() < 0.345:
            continue
        T = tree(verts, f)
        for H in fixed:
            assert not H.overlap(T), (h, m[:2])
print("complete")
