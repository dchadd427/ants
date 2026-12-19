import json
import struct
from pathlib import Path

import numpy as np

root = Path("sculpt/actions/p91/native/exports")
for name in "donut watermelon popsicle apple waffle_cone nachos choc_eatable".split():
    b = (root / ("hyper_" + name + ".glb")).read_bytes()
    size = struct.unpack_from("<I", b, 12)[0]
    j = json.loads(b[20 : 20 + size])

    def read(i):
        a = j["accessors"][i]
        v = j["bufferViews"][a["bufferView"]]
        return np.frombuffer(
            b,
            dtype="<f4",
            offset=size + 28 + v["byteOffset"],
            count=a["count"] * dict(SCALAR=1, VEC3=3)[a["type"]],
        ).reshape(a["count"], -1)

    parts = {}
    for n in j["nodes"]:
        parts[n["name"]] = np.vstack(
            [
                read(p["attributes"]["POSITION"])
                for p in j["meshes"][n["mesh"]]["primitives"]
            ]
        ) + n.get("translation", [0] * 3)
    q = np.vstack(list(parts.values()))
    print(name, q.min(0), q.max(0))
    assert q[:, 1].min() == 0
    if name != "choc_eatable":
        assert "Edible_Body" in parts
        assert ("NonEdible_Core" in parts) == (
            name in ("apple", "watermelon", "popsicle")
        )
        continue
    assert np.allclose(np.ptp(q, 0), [0.95, 0.116, 0.698], atol=1e-6)
    clip = j["animations"][0]
    assert clip["name"] == "Demo_Eat_Unwrap"
    tracks = {}
    for channel in clip["channels"]:
        target = channel["target"]
        s = clip["samplers"][channel["sampler"]]
        t = read(s["input"]).ravel()
        a = read(s["output"]).reshape(len(t), -1)
        assert t[0] == 0 and t[-1] == 6
        tracks[j["nodes"][target["node"]]["name"], target["path"]] = t, a
    for i in range(12):
        t, a = tracks["Chunk_%02d" % (i + 1), "scale"]
        assert (
            np.all(np.diff(a, axis=0) <= 0) and np.all(a[0] == 1) and np.all(a[-1] == 0)
        )
        assert abs(t[np.where(a[:, 0] == 0)[0][0]] - 0.48 * (i + 1)) < 1e-5
    t, a = tracks["Wrapper_Shell", "weights"]
    shell = next(n for n in j["nodes"] if n["name"] == "Wrapper_Shell")
    p = j["meshes"][shell["mesh"]]["primitives"]
    y = np.concatenate([read(m["attributes"]["POSITION"])[:, 1] for m in p])
    d = np.hstack(
        [np.stack([read(k["POSITION"])[:, 1] for k in m["targets"]]) for m in p]
    )
    heights = y + a @ d
    print(
        "Wrapper Y ranges at 0,3,6 s",
        [(round(float(q.min()), 6), round(float(q.max()), 6)) for q in heights[::12]],
    )
    assert (
        abs(heights.min()) < 1e-6
        and heights[-1].max() < 0.03
        and heights[12].max() > 0.35
    )
    assert np.max(abs(heights.min(axis=1))) < 1e-6
