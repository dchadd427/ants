"""Transfer source PBR plates and package Blender meshes in game coordinates."""

import sys
from pathlib import Path

import numpy as np
import trimesh as tm
from PIL import Image
from scipy.ndimage import gaussian_filter

source, photo, dest = map(Path, sys.argv[1:4])
names = ["hyper_corndog_s" + str(j) for j in range(1, 6)] + ["hyper_arm1", "hyper_arm2"]


def original(name):
    return tm.load_scene(source / (name + ".glb"), process=False)


def prep():
    for name in names[-2:]:
        g = original(name).dump()[0]
        np.savez(name + ".npz", v=g.vertices, f=g.faces, u=g.visual.uv)


def rgb(a):
    return Image.fromarray(np.clip(a, 0, 255).astype("uint8"))


def surfaces():
    mats = {
        g.visual.material.name: g.visual.material for g in original(names[1]).dump()
    }
    skin = original(names[-1]).dump()[0].visual.material
    mats["Vinyl"] = skin
    for key in ["Vinyl", "Birch", "Butter crumb", "Cured meat", "Smoked casing"]:
        m = mats[key]
        m.occlusionTexture = None
        m.metallicFactor = 0.0
        m.roughnessFactor = 1.0
        for im in [m.baseColorTexture, m.normalTexture, m.metallicRoughnessTexture]:
            if im:
                im.thumbnail((512, 512))
        if key == "Vinyl":
            m.roughnessFactor = 0.96
        if key == "Smoked casing":
            m.baseColorTexture = rgb(np.array(m.baseColorTexture) * [0.93, 0.67, 0.54])
            m.roughnessFactor = 0.53
        if key == "Cured meat":
            m.roughnessFactor = 0.68
    im = Image.open(photo).convert("RGB")
    assert im.size == (1248, 832)
    tile = np.asarray(im.crop((1017, 542, 1182, 707)), float)
    # Remove the softbox gradient before reflecting the edges for repeat sampling.
    tile *= tile.mean((0, 1)) / gaussian_filter(tile, (23, 23, 0))
    tile = np.pad(tile, ((0, 165), (0, 165), (0, 0)), mode="symmetric")
    h = tile.mean(2)
    h = (h - gaussian_filter(h, 9)) / 32
    dy, dx = np.gradient(gaussian_filter(h, 0.67))
    normal = np.stack([-dx * 0.92, dy * 0.92, np.ones_like(dx)], 2)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    orm = np.stack([np.full_like(h, 255), 118 - h * 28, np.zeros_like(h)], 2)
    P = tm.visual.material.PBRMaterial
    for k, factor in [("Fritter", [1.0, 0.955, 0.83]), ("Toast", [0.84, 0.75, 0.68])]:
        mats[k] = P(
            name=k,
            baseColorTexture=rgb(tile * factor),
            normalTexture=rgb(127.5 + 127.5 * normal),
            metallicRoughnessTexture=rgb(orm),
            metallicFactor=0.0,
            roughnessFactor=1.0,
        )
    for k, c, r in [
        ("Mustard", [249, 174, 3], 0.25),
        ("Bearing", [226, 157, 111], 0.4),
        ("Recess", [134, 73, 47], 0.54),
        ("Snap", [244, 185, 137], 0.32),
        ("Seam", [198, 126, 87], 0.49),
        ("Crumb", [250, 195, 88], 0.76),
    ]:
        mats[k] = P(
            name=k,
            baseColorFactor=np.array(c + [255], dtype=np.uint8),
            roughnessFactor=r,
            metallicFactor=0.0,
        )
    return mats


def tangents(mesh):
    f = mesh.faces
    p = mesh.vertices[f]
    uv = mesh.visual.uv[f] * [1, -1]
    e, h = p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]
    a, b = uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
    sign = np.sign(a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0])[:, None]

    def accumulate(d):
        result = np.zeros_like(mesh.vertices)
        for i in range(3):
            np.add.at(result, f[:, i], d * sign)
        return result

    u = accumulate(e * b[:, 1:] - h * a[:, 1:])
    v = accumulate(h * a[:, :1] - e * b[:, :1])
    n = mesh.vertex_normals
    u -= n * (n * u).sum(1, keepdims=True)
    bad = np.linalg.norm(u, axis=1) < 1e-13
    u[bad] = np.cross(n[bad], np.eye(3)[np.argmin(abs(n[bad]), axis=1)])
    u = tm.unitize(u)
    return np.column_stack(
        [u, np.where((np.cross(n, u) * v).sum(1) < 0, -1, 1)]
    ).astype("f")


def rename(tree):
    for m in tree["meshes"]:
        a = m["primitives"][0]["attributes"]
        if "_TANGENT" in a:
            a["TANGENT"] = a.pop("_TANGENT")


def pack():
    mats = surfaces()
    for name in names:
        d = np.load(name + "_mesh.npz")
        low, high = original(name).bounds
        keys = [k[2:] for k in d if k.startswith("v_")]
        allv = np.vstack([d["v_" + k] for k in keys]).astype(float)
        a, b = allv.min(0), allv.max(0)
        scale = (high - low) / (b - a)
        scene = tm.Scene()
        for k in keys:
            v = (d["v_" + k].astype(float) - a) * scale + low
            normals = d["n_" + k] / scale
            mesh = tm.Trimesh(
                v,
                d["f_" + k],
                vertex_normals=tm.unitize(normals),
                visual=tm.visual.TextureVisuals(uv=d["u_" + k], material=mats[k]),
                process=False,
            )
            if mats[k].normalTexture:
                mesh.vertex_attributes["_TANGENT"] = tangents(mesh)
            scene.add_geometry(mesh, geom_name=k, node_name=k)
        path = dest / (name + ".glb")
        scene.export(path, include_normals=True, tree_postprocessor=rename)
        out = tm.load_scene(path, process=False)
        assert (
            np.allclose(out.bounds, [low, high], atol=1e-7, rtol=0)
            and out.bounds[0, 1] == 0
        )
        print(name, scale.round(3), out.bounds.flatten(), path.stat().st_size)


if __name__ == "__main__":
    prep() if len(sys.argv) > 4 else pack()
