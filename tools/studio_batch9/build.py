import json
import struct
from pathlib import Path

import numpy as np
from numpy import cos, pi, sin

E = Path("sculpt/actions/p91/native/exports")
names = [
    "jelo_s1",
    "jelo_s2",
    "jelo_s3",
    "popsicle",
    "waffle_cone",
    "pizza_s1",
    "corndog_s1",
]


def read(name):
    global j, b
    f = "hyper_" + name + ".glb"
    p = Path("batch9/orig") / f
    p.parent.mkdir(exist_ok=True, parents=True)
    if not p.exists():
        p.write_bytes((E / f).read_bytes())
    d = p.read_bytes()
    n = struct.unpack_from("<I", d, 12)[0]
    j = json.loads(d[20 : 20 + n])
    b = bytearray(d[28 + n :])


def get(i):
    a = j["accessors"][i]
    v = j["bufferViews"][a["bufferView"]]
    return (
        np.frombuffer(
            b,
            {5126: "f", 5123: "H", 5125: "I", 5121: "B"}[a["componentType"]],
            count=a["count"]
            * {"SCALAR": 1, "VEC3": 3, "VEC4": 4, "VEC2": 2}[a["type"]],
            offset=v.get("byteOffset", 0) + a.get("byteOffset", 0),
        )
        .copy()
        .reshape(a["count"], -1)
    )


def unit(q):
    return q / np.maximum(np.linalg.norm(q, axis=-1, keepdims=True), 1e-15)


def put(q, kind=""):
    q = np.asarray(q, "I" if kind == "indices" else "f")
    b.extend(bytes(-len(b) % 4))
    v = dict(buffer=0, byteOffset=len(b), byteLength=q.nbytes)
    if kind:
        v["target"] = 34963 if kind == "indices" else 34962
    a = dict(
        bufferView=len(j["bufferViews"]),
        componentType=5125 if kind == "indices" else 5126,
        count=len(q),
        type="SCALAR" if q.ndim == 1 else "VEC" + str(q.shape[1]),
    )
    if kind == "POSITION" or not kind and q.ndim == 1:
        a.update(
            min=[float(q.min())] if q.ndim == 1 else q.min(0).tolist(),
            max=[float(q.max())] if q.ndim == 1 else q.max(0).tolist(),
        )
    j["bufferViews"].append(v)
    j["accessors"].append(a)
    b.extend(q.tobytes())
    return len(j["accessors"]) - 1


def start(clip):
    global anim
    anim = dict(name=clip, channels=[], samplers=[])
    j["animations"] = [anim]


def track(i, path, t, q, mode="LINEAR"):
    if path == "weights":
        j["meshes"][j["nodes"][i]["mesh"]]["weights"] = q[0].tolist()
        q = q.ravel()
    anim["channels"].append(
        dict(sampler=len(anim["samplers"]), target=dict(node=i, path=path))
    )
    anim["samplers"].append(dict(input=put(t), output=put(q), interpolation=mode))


def save(name):
    # Repack only referenced data, including original photo plates.
    acc = []
    views = []
    buf = bytearray()

    def copy(obj, k, raw=False):
        if raw:
            v = j["bufferViews"][obj[k]].copy()
            o = v.get("byteOffset", 0)
            buf.extend(bytes(-len(buf) % 4))
            v["byteOffset"] = len(buf)
            buf.extend(b[o : o + v["byteLength"]])
            obj[k] = len(views)
            views.append(v)
        else:
            a = j["accessors"][obj[k]].copy()
            copy(a, "bufferView", True)
            obj[k] = len(acc)
            acc.append(a)

    for im in j["images"]:
        copy(im, "bufferView", True)
    for m in j["meshes"]:
        for p in m["primitives"]:
            copy(p, "indices")
            for d in [p["attributes"]] + p.get("targets", []):
                for k in d:
                    copy(d, k)
    for s in anim["samplers"]:
        for k in ("input", "output"):
            copy(s, k)
    buf.extend(bytes(-len(buf) % 4))
    j.update(buffers=[dict(byteLength=len(buf))], accessors=acc, bufferViews=views)
    h = json.dumps(j, separators=(",", ":")).encode()
    h += b" " * (-len(h) % 4)
    (E / ("hyper_" + name + ".glb")).write_bytes(
        struct.pack("<4s4I", b"glTF", 2, 28 + len(h) + len(buf), len(h), 0x4E4F534A)
        + h
        + struct.pack("<II", len(buf), 0x004E4942)
        + buf
    )


def jelly(name):
    read(name)
    start("Idle")
    t = np.linspace(0, 3, 181)
    v = 2 * pi * t / 3
    h = 1 - 0.068 * sin(3 * v) ** 2 + 0.026 * sin(6 * v)
    w = np.c_[h**-0.5 - 1, h - 1, 0.088 * sin(3 * v), 0.048 * sin(2 * v)]
    w[-1] = 0
    j["extensionsUsed"].append("KHR_materials_transmission")
    j["materials"][0]["extensions"]["KHR_materials_transmission"] = dict(
        transmissionFactor=0.54
    )
    for p in j["meshes"][0]["primitives"]:
        a = p["attributes"]
        q = get(a["POSITION"])
        n = get(a["NORMAL"])
        if p["material"] == 1:
            q *= [0.83, 0.65, 0.83] if name.endswith("2") else [0.75, 0.57, 0.75]
            if name.endswith("3"):
                q[-1026:] += [0.012, 0, -0.134]
            a["POSITION"] = put(q, "POSITION")
        x, y, z = q.T
        u, r, s = n.T
        o = x * 0
        # A single affine map also maps every point inside each triangle.
        p["targets"] = [
            dict(POSITION=put(sign * d, "POSITION"), NORMAL=put(sign * dn, "NORMAL"))
            for d, dn in [
                (np.c_[x, o, z], np.c_[-u, o, -s]),
                (np.c_[o, y, o], np.c_[o, -r, o]),
                (np.c_[y, o, o], np.c_[o, -u, o]),
                (np.c_[o, o, y], np.c_[o, -s, o]),
            ]
            for sign in (1, -1)
        ]
    # Separate positive/negative lobes for players with unipolar sliders.
    track(0, "weights", t, np.maximum(0, np.stack([w, -w], -1).reshape(len(t), 8)))
    save(name)


def melt(name):
    read(name)
    start("Demo_Melt_Decay")
    pop = name == "popsicle"
    t = np.linspace(0, 6, 181)
    u = t / 6
    s = u * u * (3 - 2 * u)
    for m in j["meshes"]:
        for p in m["primitives"]:
            k = p["material"]
            a = p["attributes"]
            q = get(a["POSITION"])
            x, y, z = q.T
            end = q.copy()
            slot = 0
            if k == (0 if pop else 3):
                slot = 1
                end[:, 0] = (
                    (x + 0.115) * 1.46 - 0.065 if pop else (x - 0.28) * 1.71 + 0.253
                )
                end[:, 2] = z * (1.36 if pop else 1.41)
                end[:, 1] = (y - y.min()) * (1.52 if pop else 2.05)
                # close the lip down to the ground
                end[-145:, 1] = 0
            elif k == (1 if pop else 2):
                end[:, 0] = x * 0.61 - 0.05 if pop else x * 0.76 + 0.08
                end[:, 2] = z * 0.72
                end[:, 1] = y * 0.018
            elif not pop and k == 4:
                chips = q.reshape(-1, 88, 3)
                c = chips.mean(1)
                # Distribute chips over the meniscus, keeping their individual volume.
                i = np.arange(len(c))
                ang = np.arctan2(c[:, 2], c[:, 0] - 0.23) + 0.14 * sin(i)
                r = 0.86 * np.sqrt(((i * 71) % 265 + 0.5) / len(c))
                dst = np.c_[
                    0.30 + 0.245 * r * cos(ang),
                    0.033 + 0.002 * sin(5 * ang),
                    0.26 * r * sin(ang),
                ]
                end = (chips - c[:, None, :] + dst[:, None, :]).reshape(-1, 3)
            elif pop and k == 2:
                # Extend only the concealed section into the ice, then settle rigidly.
                q[:, 0] -= 0.232 * np.clip((0.178 - x) / 0.088, 0, 1)
                a["POSITION"] = put(q, "POSITION")
                end = q.copy()
                end[:, 1] -= y.min()
            elif not pop and k in (0, 1):
                end[:, 1] -= min(
                    get(pr["attributes"]["POSITION"])[:, 1].min()
                    for pr in m["primitives"]
                    if pr["material"] in (0, 1)
                )
            p["targets"] = [
                dict(POSITION=put((end - q) * (i == slot), "POSITION"))
                for i in range(2)
            ]
    for i in range(len(j["nodes"])):
        track(i, "weights", t, np.c_[s, 1 - (1 - s) ** 2])
    save(name)


if __name__ == "__main__":
    for name in names[:3]:
        jelly(name)
    for name in names[3:5]:
        melt(name)
