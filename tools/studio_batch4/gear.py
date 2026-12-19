import json
import pathlib
import struct

import numpy as np

P = pathlib.Path


def load(name):
    global j, b, src
    src = P("sculpt/tmp_backups/hyper_ant_" + name + "_pbr.glb")
    data = src.read_bytes()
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
            a["count"] * dict(SCALAR=1, VEC2=2, VEC3=3, VEC4=4)[a["type"]],
            v.get("byteOffset", 0) + a.get("byteOffset", 0),
        )
        .reshape(a["count"], -1)
        .copy()
    )


def prim(i):
    return j["meshes"][i]["primitives"]


def pos(p):
    return arr(p["attributes"]["POSITION"])
