import json
import pathlib
import struct
from hashlib import sha256

import numpy as np

P = pathlib.Path


def load(name, folder="sculpt/tmp_backups"):
    global j, b, src
    src = P(folder) / ("hyper_ant_" + name + "_pbr.glb")
    data = src.read_bytes()
    if str(src).startswith("sculpt"):
        expected = {
            "swimmer": "4cdcdf4ca4a2ad6be9859146853dc31c2ab021c3c392bbf3d199b5d062af7d36",
            "combat": "3b75f53157d9f830cfd7a7760e49d5ee9ec72ff22b55e1bc3189558722c3b226",
        }
        if sha256(data).hexdigest() != expected[name]:
            raise ValueError("Expected the original studio export for " + name)
    n = struct.unpack_from("<I", data, 12)[0]
    j = json.loads(data[20 : 20 + n])
    b = bytearray(data[28 + n :])


def arr(i):
    a = j["accessors"][i]
    v = j["bufferViews"][a["bufferView"]]
    return (
        np.frombuffer(
            b,
            {5126: "f", 5123: "H", 5125: "I", 5121: "B"}[a["componentType"]],
            a["count"] * {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]],
            v.get("byteOffset", 0) + a.get("byteOffset", 0),
        )
        .reshape(a["count"], -1)
        .copy()
    )


def prim(i):
    return j["meshes"][i]["primitives"]


def pos(p):
    return arr(p["attributes"]["POSITION"])
