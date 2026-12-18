import itertools

import gear as g
import numpy as np
from scipy.spatial import cKDTree

for folder in ["sculpt/tmp_backups", "gear311"]:
    g.load("combat", folder)
    p = g.pos(g.prim(1)[2]).reshape(-1, 644, 3)
    ids = (
        [[0, 1, 2], [5, 4, 3]]
        if len(p) == 16
        else [[0, 16, 1, 17, 2], [5, 18, 4, 19, 3]]
    )
    gaps = [
        cKDTree(p[a]).query(p[b])[0].min()
        for row in ids
        for a, b in itertools.pairwise(row)
    ]
    print(len(p), "pouches", np.round(gaps, 4), np.mean(gaps))
