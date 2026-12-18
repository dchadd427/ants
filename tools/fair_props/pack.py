"""Transfer source PBR plates and package Blender meshes in game coordinates."""

import sys
from pathlib import Path

import numpy as np
import trimesh as tm
from PIL import Image
from scipy.ndimage import gaussian_filter

food_only = "--food-only" in sys.argv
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
    if not food_only:
        mats["Vinyl"] = original(names[-1]).dump()[0].visual.material
    for key in ["Vinyl", "Birch", "Butter crumb", "Cured meat", "Smoked casing"]:
        if key == "Vinyl" and food_only:
            continue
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
    # Sample only the uncondimented diagonal strip of the supplied photograph.
    from scipy.ndimage import map_coordinates

    assert im.size == (1071, 778)
    y, x = np.mgrid[-49:49, -49:49]
    tile = np.stack(
        [
            map_coordinates(c, [529 + 0.8 * y - 0.6 * x, 621 + 0.6 * y + 0.8 * x])
            for c in np.asarray(im, float).transpose(2, 0, 1)
        ],
        2,
    )
    tile -= gaussian_filter(tile, (15, 15, 0))
    tile = np.pad(tile, ((0, 98), (0, 98), (0, 0)), mode="symmetric")
    h = tile.mean(2) / 22
    tile = np.array([224, 154, 56]) + tile * 0.69
    dy, dx = np.gradient(gaussian_filter(h, 0.55))
    normal = np.stack([-dx * 0.27, dy * 0.27, np.ones_like(dx)], 2)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    orm = np.stack([np.full_like(h, 255), 136 - h * 22, np.zeros_like(h)], 2)
    P = tm.visual.material.PBRMaterial
    for k, factor in [("Fritter", [1, 1, 1]), ("Toast", [0.84, 0.75, 0.68])]:
        mats[k] = P(
            name=k,
            baseColorTexture=rgb(tile * factor),
            normalTexture=rgb(127.5 + 127.5 * normal),
            metallicRoughnessTexture=rgb(orm),
            metallicFactor=0.0,
            roughnessFactor=1.0,
        )
    for k, c, r in [
        ("Mustard", [251, 154, 1], 0.21),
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
    m = mats["Butter crumb"]
    tile = np.asarray(m.baseColorTexture.convert("RGB"), float)
    m.baseColorTexture = rgb(
        [238, 183, 70] + (tile.mean(2, keepdims=True) - tile.mean()) * 0.66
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
    for name in names[:5] if food_only else names:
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
    prep() if "prep" in sys.argv else pack()
