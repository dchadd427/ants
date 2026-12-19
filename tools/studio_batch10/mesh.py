import io
import json
import struct
from collections import defaultdict
from math import cos, sin, tau
from pathlib import Path

import numpy as np
from PIL import Image


class Tile:
    def __init__(self, name):
        self.name = name
        self.bin = bytearray()
        self.groups = defaultdict(list)
        self.doc = {
            "asset": {"version": "2.0", "generator": "Macro terrain studies"},
            "buffers": [],
            "bufferViews": [],
            "accessors": [],
            "materials": [],
            "textures": [],
            "images": [],
            "meshes": [],
            "nodes": [],
            "scenes": [{"nodes": []}],
            "scene": 0,
        }

    def view(self, b):
        v = self.doc["bufferViews"]
        v.append({"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(b)})
        self.bin.extend(b)
        self.bin.extend(bytes(-len(b) % 4))
        return len(v) - 1

    def texture(self, name, data):
        f = io.BytesIO()
        Image.fromarray(np.uint8(np.clip(data, 0, 255))).save(
            f, "JPEG", quality=94, subsampling=0
        )
        i = len(self.doc["images"])
        self.doc["images"].append(
            {
                "name": name,
                "mimeType": "image/jpeg",
                "bufferView": self.view(f.getvalue()),
            }
        )
        self.doc["textures"].append({"source": i})
        return {"index": i}

    def mat(
        self, name, color=(1, 1, 1), rough=0.7, metal=0, maps=None, trans=0, ior=1.5
    ):
        p = {
            "baseColorFactor": [*color, 1],
            "metallicFactor": metal,
            "roughnessFactor": rough,
        }
        m = {"name": name, "pbrMetallicRoughness": p}
        if maps:
            p["baseColorTexture"] = self.texture(name + " albedo", maps[0])
            m["normalTexture"] = self.texture(name + " normal", maps[1])
            p["metallicRoughnessTexture"] = m["occlusionTexture"] = self.texture(
                name + " ORM", maps[2]
            )
        if trans:
            self.doc["extensionsUsed"] = [
                "KHR_materials_transmission",
                "KHR_materials_ior",
            ]
            m["extensions"] = {
                "KHR_materials_transmission": {"transmissionFactor": trans},
                "KHR_materials_ior": {"ior": ior},
            }
        self.doc["materials"].append(m)
        return len(self.doc["materials"]) - 1

    def grid(self, m, x, y, z, uv=None, wrap=False, col=None):
        xyz = np.stack(np.broadcast_arrays(x, y, z), axis=-1)
        h, w = xyz.shape[:2]
        a = np.arange(h * w).reshape(h, w)[:-1]
        b = np.roll(a, -1, axis=1)
        if not wrap:
            a = a[:, :-1]
            b = b[:, :-1]
        f = np.stack([a, b, b + w, a, b + w, a + w], axis=-1).reshape(-1, 3)
        self.groups[m].append(
            (
                xyz.reshape(-1, 3),
                f,
                None if uv is None else np.stack(uv, -1).reshape(-1, 2),
                None if col is None else np.broadcast_to(col, xyz.shape).reshape(-1, 3),
            )
        )

    def oval(
        self, m, x, y, z, rx, ry, h, angle=0, n=9, col=None, jitter=0, profile=None
    ):
        if profile is None:
            profile = [
                (0, -0.72),
                (0.77, -0.52),
                (1, 0),
                (0.78, 0.62),
                (0.44, 0.9),
                (0, 1),
            ]
        r, t = np.array(profile).T[:, :, None]
        a = np.arange(n) * tau / n
        if n == 6 and m == getattr(self, "hex", None):
            a = np.sort(np.r_[a - 0.021, a + 0.021])
        r = r * (
            1 + jitter * np.sin(3 * a + 12 * x) + jitter * 0.6 * np.cos(5 * a + 17 * y)
        )
        u, v = rx * r * np.cos(a), ry * r * np.sin(a)
        self.grid(
            m,
            x + cos(angle) * u - sin(angle) * v,
            y + sin(angle) * u + cos(angle) * v,
            z + h * t,
            wrap=True,
            col=col,
        )

    def acc(self, a, kind):
        a = np.ascontiguousarray(a, "u4" if kind == "SCALAR" else "f4")
        d = {
            "bufferView": self.view(a.tobytes()),
            "componentType": 5125 if kind == "SCALAR" else 5126,
            "count": len(a),
            "type": kind,
        }
        if kind == "VEC3":
            d.update(min=a.min(0).tolist(), max=a.max(0).tolist())
        self.doc["accessors"].append(d)
        return len(self.doc["accessors"]) - 1

    def save(self):
        d = self.doc
        for m, g in self.groups.items():
            p, f, uv, c = zip(*g)
            f = np.concatenate(
                [a + k for a, k in zip(f, np.cumsum([0] + list(map(len, p[:-1]))))]
            )
            p = np.concatenate(p)[:, [0, 2, 1]] * [1, 1, -1]
            if self.name == "stump":
                p[:, [0, 2]] *= 0.917
            a, b, e = p[f].transpose(1, 0, 2)
            normal = np.cross(b - a, e - a)
            ok = (normal**2).sum(1) > 1e-23
            f = f[ok]
            ids, inv = np.unique(f.ravel(), return_inverse=True)
            norms = np.zeros_like(p)
            for ix in f.T:
                np.add.at(norms, ix, normal[ok])
            norms = norms[ids]
            norms /= np.linalg.norm(norms, axis=1)[:, None]
            attrs = {
                "POSITION": self.acc(p[ids], "VEC3"),
                "NORMAL": self.acc(norms, "VEC3"),
            }
            if uv[0] is not None:
                tex = np.concatenate(uv)
                attrs["TEXCOORD_0"] = self.acc(tex[ids], "VEC2")
                u, v, w = tex[f].transpose(1, 0, 2)
                # Negative UV determinant on both the top and perimeter strips.
                tan = (e - a) * (v - u)[:, 1, None] - (b - a) * (w - u)[:, 1, None]
                axis = np.zeros_like(p)
                for ix in f.T:
                    np.add.at(axis, ix, tan)
                axis = axis[ids]
                axis -= norms * (axis * norms).sum(1, keepdims=True)
                axis /= np.linalg.norm(axis, axis=1, keepdims=True)
                attrs["TANGENT"] = self.acc(np.c_[axis, -np.ones(len(ids))], "VEC4")
            if c[0] is not None:
                attrs["COLOR_0"] = self.acc(
                    np.clip(np.concatenate(c)[ids], 0, 1), "VEC3"
                )
            name = d["materials"][m]["name"]
            d["scenes"][0]["nodes"].append(len(d["nodes"]))
            d["nodes"].append({"name": name, "mesh": len(d["meshes"])})
            d["meshes"].append(
                {
                    "name": name,
                    "primitives": [
                        {
                            "attributes": attrs,
                            "indices": self.acc(inv, "SCALAR"),
                            "material": m,
                        }
                    ],
                }
            )
        d["buffers"] = [{"byteLength": len(self.bin)}]
        j = json.dumps(d, separators=(",", ":"), allow_nan=False).encode()
        j += b" " * (-len(j) % 4)
        out = Path("sculpt/actions/p91/native/exports") / (
            "hyper_biome_" + self.name + ".glb"
        )
        out.write_bytes(
            struct.pack(
                "<4s4I", b"glTF", 2, 28 + len(j) + len(self.bin), len(j), 0x4E4F534A
            )
            + j
            + struct.pack("<II", len(self.bin), 0x004E4942)
            + self.bin
        )
        print(out, len(self.bin), flush=True)
