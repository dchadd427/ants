import json
import struct
import sys
from pathlib import Path

import numpy as np
import trimesh as tr


def edge(s):
    v = max(s.geometry.values(), key=lambda m: m.extents[0]).vertices
    return np.unique(v[(v[:, 1] == 0) & (np.linalg.norm(v, axis=1) > 0.2)], axis=0)


ref = tr.load(sys.argv[1])
rim = edge(ref)
ok = True
for skin in ["flowerpot", "coffeemug", "acorn", "gingerbread"]:
    path = Path(sys.argv[2]) / ("hyper_hill_" + skin + ".glb")
    s = tr.load(path, process=False)
    v = s.to_geometry().vertices
    print(
        path.name,
        len(s.to_geometry().faces),
        s.bounds.tolist(),
        np.linalg.norm(v[:, [0, 2]], axis=1).max(),
    )
    data = path.read_bytes()
    d = json.loads(data[20 : 20 + struct.unpack_from("<I", data, 12)[0]])
    assert all(i["mimeType"] == "image/png" and "bufferView" in i for i in d["images"])
    assert all(
        {"normalTexture", "occlusionTexture"} <= set(m)
        and {"baseColorTexture", "metallicRoughnessTexture"}
        <= set(m["pbrMetallicRoughness"])
        for m in d["materials"]
    )
    assert {
        "Steal_Lock_Cover",
        "Team_Accent",
        "Main Entry Tunnel",
        "Steal Opening",
    } <= {n["name"] for n in d["nodes"]}
    assert np.array_equal(rim, edge(s)) and s.bounds[0, 1] == 0
    if (
        not np.allclose(s.bounds, ref.bounds, rtol=0, atol=1e-7)
        or np.linalg.norm(v[:, [0, 2]], axis=1).max()
        != np.linalg.norm(rim, axis=1).max()
    ):
        ok = False
    for k, m in s.geometry.items():
        m.merge_vertices(merge_tex=True, merge_norm=True, digits_vertex=9)
        if not m.is_volume or m.area_faces.min() < 1e-15:
            print(k, m.is_watertight, m.is_volume, m.area_faces.min(), m.bounds)
            ok = False
assert ok
