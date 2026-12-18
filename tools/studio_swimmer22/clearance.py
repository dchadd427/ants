from audit import *

B = tree(body, faces)
for i, p in enumerate(kit[4:]):
    w = g.pos(p)
    d = np.array([signed(B, Vector(q)) * 1000 for q in w])
    print(i + 10, len(w), d.min(), d.max(), w[d.argmin()], (d < 0).sum())

    if i + 10 in [12, 13, 14]:
        assert d.min() >= 2.5 and d.max() <= 6
