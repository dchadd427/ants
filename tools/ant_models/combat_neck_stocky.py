#!/usr/bin/env python3
"""Stocky hunched neck for the hyperreal Combat Ant GLBs (Issue #402).

The studio-sculpted Combat Ant masters (`ant_combat_lod0.glb` / `ant_combat_lod1.glb`) hang the heavy
head forward of the shoulders on a narrow `Cervical collar`, which reads as a thin, elongated neck. The
1998 brawler instead sits thick and tight between broad hunched shoulders.

This tool patches those two GLBs in place (no re-sculpt, textures and every animation clip untouched):

* `Combat neck seat` (the static parent of `Neck pivot` / `Move_face` / `Cervical collar`) is dropped and
  pulled back toward the torso, so head, collar, eyelids, mandibles and feelers move rigidly together in
  every clip (Idle, Walk, Attack, Carry, Hit, Fall, Drown, Death...). All clips only animate `Neck pivot` /
  `Move_face`, never the seat, so head-tilt and blinks compose exactly as before.
* The `Cervical collar` vertices (POSITION, NORMAL and TANGENT) are widened and thickened around the collar
  centroid so the visible throat is a short broad column instead of a narrow stalk. The collar's lower end
  stays buried in the chest shell and its upper end inside the head shell.

The patch is idempotent: patched files carry `extras.stocky_neck_402` on the `Cervical collar` node.

Usage::

    python -m tools.ant_models.combat_neck_stocky --src-pack <dir> --out <dir>   # repack ants_3d.pack
    python -m tools.ant_models.combat_neck_stocky --glb in.glb --out out.glb     # patch one GLB
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import struct
import sys
from pathlib import Path
from typing import Dict, Tuple

import numpy as np

try:
    from .build_game_pack import encode_pack, read_pack, sha256_hex
    from .gltf_writer import validate_glb
except ImportError:  # pragma: no cover - script invocation
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from build_game_pack import encode_pack, read_pack, sha256_hex  # type: ignore
    from gltf_writer import validate_glb  # type: ignore

SEAT_NAME = "Combat neck seat"
COLLAR_NAME = "Cervical collar"
MARKER = "stocky_neck_402"

# Original studio seat translation and the stocky target (meters, model space, +Y up, +Z forward).
SEAT_ORIGINAL = (0.0, 0.091, 0.012)
SEAT_STOCKY = (0.0, -0.009, 0.012)
# Collar cross-section scale about its centroid in `Neck pivot` space (x = width, y = height, z = depth).
COLLAR_SCALE = (2.05, 1.30, 1.10)
# Backward shear of the collar toward its lower end (meters at the very bottom) so the broad column buries
# itself into the chest shell instead of jutting out in front of the bandolier.
COLLAR_SHEAR = 0.15

_CT = {5126: np.float32, 5123: np.uint16, 5125: np.uint32, 5121: np.uint8}
_NC = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def _split(blob: bytes) -> Tuple[dict, bytearray, int]:
    if blob[:4] != b"glTF":
        raise ValueError("not a GLB")
    jlen = struct.unpack_from("<I", blob, 12)[0]
    gltf = json.loads(blob[20:20 + jlen])
    bin_hdr = 20 + jlen
    blen = struct.unpack_from("<I", blob, bin_hdr)[0]
    return gltf, bytearray(blob[bin_hdr + 8:bin_hdr + 8 + blen]), blen


def _join(gltf: dict, binary: bytearray) -> bytes:
    js = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    js += b" " * (-len(js) % 4)
    binary = bytes(binary) + b"\x00" * (-len(binary) % 4)
    total = 12 + 8 + len(js) + 8 + len(binary)
    return (struct.pack("<4sII", b"glTF", 2, total) + struct.pack("<I4s", len(js), b"JSON") + js
            + struct.pack("<I4s", len(binary), b"BIN\x00") + binary)


def _view(gltf: dict, binary: bytearray, idx: int) -> np.ndarray:
    a = gltf["accessors"][idx]
    v = gltf["bufferViews"][a["bufferView"]]
    dt = np.dtype(_CT[a["componentType"]])
    nc = _NC[a["type"]]
    stride = v.get("byteStride") or dt.itemsize * nc
    if stride != dt.itemsize * nc:
        raise ValueError("interleaved collar attributes are not supported")
    off = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    return np.frombuffer(binary, dtype=dt, count=a["count"] * nc, offset=off).reshape(a["count"], nc)


BANDOLIER_NAME = "Body_gear_bandolier"
HEAD_NAME = "Combat continuous shell"
PIVOT_NAME = "Neck pivot"
# Straps closer than this to the head hull (in any Neck-pivot pose of any clip) are eased outward.
RELIEF_MARGIN = 0.004
RELIEF_RADIUS = 0.05    # spatial falloff of the strap relief field (meters)
RELIEF_MAX = 0.04       # hard cap on the strap offset (meters)


def _local_matrix(nd: dict) -> np.ndarray:
    if "matrix" in nd:
        return np.asarray(nd["matrix"], dtype=np.float64).reshape(4, 4).T
    x, y, z, w = nd.get("rotation", (0.0, 0.0, 0.0, 1.0))
    m = np.eye(4)
    m[:3, :3] = _quat_matrix((x, y, z, w)) * np.asarray(nd.get("scale", (1.0, 1.0, 1.0)))
    m[:3, 3] = nd.get("translation", (0.0, 0.0, 0.0))
    return m


def _quat_matrix(q) -> np.ndarray:
    x, y, z, w = (float(c) for c in q)
    n = (x * x + y * y + z * z + w * w) ** 0.5 or 1.0
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


def _world_matrices(gltf: dict) -> Dict[int, np.ndarray]:
    out: Dict[int, np.ndarray] = {}

    def rec(i: int, parent: np.ndarray) -> None:
        out[i] = parent @ _local_matrix(gltf["nodes"][i])
        for c in gltf["nodes"][i].get("children", []):
            rec(c, out[i])

    for root in gltf["scenes"][gltf.get("scene", 0)]["nodes"]:
        rec(root, np.eye(4))
    return out


def _node_prim_views(gltf: dict, binary: bytearray, node_idx: int):
    return [_view(gltf, binary, p["attributes"]["POSITION"]) for p in gltf["meshes"][gltf["nodes"][node_idx]["mesh"]]["primitives"]]


def _apply(m: np.ndarray, pts: np.ndarray) -> np.ndarray:
    return pts @ m[:3, :3].T + m[:3, 3]


def _neck_pose_rotations(gltf: dict, binary: bytearray, pivot_idx: int, per_clip: int = 24):
    """Neck pivot rotation keys of every clip (subsampled), plus the rest rotation."""
    rots = [tuple(gltf["nodes"][pivot_idx].get("rotation", (0.0, 0.0, 0.0, 1.0)))]
    for anim in gltf.get("animations", []):
        for ch in anim["channels"]:
            if ch["target"]["node"] == pivot_idx and ch["target"]["path"] == "rotation":
                keys = _view(gltf, binary, anim["samplers"][ch["sampler"]]["output"])
                step = max(1, len(keys) // per_clip)
                rots.extend(tuple(float(c) for c in k) for k in keys[::step])
                rots.append(tuple(float(c) for c in keys[-1]))
    seen, uniq = set(), []
    for q in rots:
        key = tuple(round(c, 4) for c in q)
        if key not in seen:
            seen.add(key)
            uniq.append(q)
    return uniq


def _head_clearance(gltf: dict, binary: bytearray, names: list):
    """Return `(clearance, world)`: `clearance(points)` is the signed distance (positive = outside) from world
    points to the head hull, minimised over the Neck-pivot pose of every clip key."""
    from scipy.spatial import ConvexHull  # tool-time dependency only

    seat_i, pivot_i, head_i = names.index(SEAT_NAME), names.index(PIVOT_NAME), names.index(HEAD_NAME)
    world = _world_matrices(gltf)
    head = np.vstack([_apply(world[head_i], v.astype(np.float64)) for v in _node_prim_views(gltf, binary, head_i)])
    pivot = gltf["nodes"][pivot_i]
    t_rest = np.eye(4)
    t_rest[:3, 3] = pivot.get("translation", (0.0, 0.0, 0.0))
    s_rest = np.diag([*pivot.get("scale", (1.0, 1.0, 1.0)), 1.0])
    to_pivot = np.linalg.inv(world[pivot_i])
    planes = []
    for q in _neck_pose_rotations(gltf, binary, pivot_i):
        rot = np.eye(4)
        rot[:3, :3] = _quat_matrix(q)
        pose = world[seat_i] @ t_rest @ rot @ s_rest
        planes.append(ConvexHull(_apply(pose @ to_pivot, head)).equations)
    planes_all = np.vstack(planes)
    offsets = np.cumsum([0] + [len(p) for p in planes])

    def clearance(pts: np.ndarray) -> np.ndarray:
        d = pts @ planes_all[:, :3].T + planes_all[:, 3]
        return np.min([d[:, a:b].max(axis=1) for a, b in zip(offsets[:-1], offsets[1:])], axis=0)

    return clearance, world


def verify_glb(blob: bytes) -> Dict[str, float]:
    """Smallest clearance (meters, negative = interpenetration) of harness straps and shoulder plates from the
    head hull across every Neck-pivot pose of every clip."""
    gltf, binary, _ = _split(blob)
    names = [n.get("name") for n in gltf["nodes"]]
    clearance, world = _head_clearance(gltf, binary, names)
    out: Dict[str, float] = {}
    groups = {"bandolier": [BANDOLIER_NAME], "deltoids": [n for n in names if n and n.startswith("Body_Deltoid")]}
    for label, group in groups.items():
        worst = float("inf")
        for nm in group:
            i = names.index(nm)
            for v in _node_prim_views(gltf, binary, i):
                worst = min(worst, float(clearance(_apply(world[i], v.astype(np.float64))).min()))
        out[label] = round(worst, 4)
    return out


def _relieve_bandolier(gltf: dict, binary: bytearray, names: list) -> float:
    """Ease harness straps out of the head's swept volume. Returns the largest strap offset (meters)."""
    pivot_i, band_i = names.index(PIVOT_NAME), names.index(BANDOLIER_NAME)
    clearance, world = _head_clearance(gltf, binary, names)
    band_views = _node_prim_views(gltf, binary, band_i)
    band = np.vstack([_apply(world[band_i], v.astype(np.float64)) for v in band_views])
    pivot_w = world[pivot_i][:3, 3]
    radial = band - pivot_w
    radial[:, 1] = 0.0
    radial /= np.maximum(np.linalg.norm(radial, axis=1, keepdims=True), 1e-6)

    hit = np.where(clearance(band) < RELIEF_MARGIN)[0]
    if not len(hit):
        return 0.0
    need = np.zeros(len(band))
    for i0 in range(0, len(hit), 256):
        idx = hit[i0:i0 + 256]
        found = np.full(len(idx), RELIEF_MAX)
        for s in np.arange(0.002, RELIEF_MAX + 1e-9, 0.002)[::-1]:
            ok = clearance(band[idx] + s * radial[idx]) >= RELIEF_MARGIN
            found = np.where(ok, s, found)
        need[idx] = found
    disp = np.zeros(len(band))
    for j in hit:
        r = np.linalg.norm(band - band[j], axis=1)
        disp = np.maximum(disp, need[j] * np.clip(1.0 - r / RELIEF_RADIUS, 0.0, 1.0) ** 2)
    world_disp = radial * disp[:, None]
    local = np.linalg.inv(world[band_i])[:3, :3]
    start = 0
    for view, prim in zip(band_views, gltf["meshes"][gltf["nodes"][band_i]["mesh"]]["primitives"]):
        n = len(view)
        view[:] = (view.astype(np.float64) + world_disp[start:start + n] @ local.T).astype(np.float32)
        acc = gltf["accessors"][prim["attributes"]["POSITION"]]
        acc["min"], acc["max"] = [float(x) for x in view.min(axis=0)], [float(x) for x in view.max(axis=0)]
        start += n
    return float(disp.max())

def patch_glb(blob: bytes) -> bytes:
    """Return the GLB with the stocky neck applied (or `blob` unchanged if already patched)."""
    gltf, binary, _ = _split(blob)
    names = [n.get("name") for n in gltf["nodes"]]
    seat = gltf["nodes"][names.index(SEAT_NAME)]
    collar = gltf["nodes"][names.index(COLLAR_NAME)]
    if (collar.get("extras") or {}).get(MARKER):
        return blob
    if any(abs(a - b) > 1e-6 for a, b in zip(seat["translation"], SEAT_ORIGINAL)):
        raise ValueError(f"unexpected {SEAT_NAME} translation {seat['translation']}")
    seat["translation"] = list(SEAT_STOCKY)

    s = np.asarray(COLLAR_SCALE, dtype=np.float64)
    attrs = gltf["meshes"][collar["mesh"]]["primitives"][0]["attributes"]
    pos = _view(gltf, binary, attrs["POSITION"])
    p = pos.astype(np.float64)
    ctr = p.mean(axis=0)
    q = ctr + (p - ctr) * s
    t = (q[:, 1].max() - q[:, 1]) / max(q[:, 1].max() - q[:, 1].min(), 1e-9)
    q[:, 2] -= COLLAR_SHEAR * t ** 1.3
    pos[:] = q.astype(np.float32)
    acc = gltf["accessors"][attrs["POSITION"]]
    acc["min"], acc["max"] = [float(x) for x in pos.min(axis=0)], [float(x) for x in pos.max(axis=0)]

    nrm = _view(gltf, binary, attrs["NORMAL"])
    n = nrm.astype(np.float64) / s
    nrm[:] = (n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)).astype(np.float32)
    if "TANGENT" in attrs:
        tan = _view(gltf, binary, attrs["TANGENT"])
        t = tan[:, :3].astype(np.float64) * s
        tan[:, :3] = (t / np.maximum(np.linalg.norm(t, axis=1, keepdims=True), 1e-9)).astype(np.float32)

    relief = _relieve_bandolier(gltf, binary, names)
    collar["extras"] = {**(collar.get("extras") or {}), MARKER: True, "strap_relief_m": round(relief, 4)}
    return _join(gltf, binary)


def repack(src_dir: Path, out_dir: Path) -> Dict[str, dict]:
    """Patch both Combat GLBs of `src_dir/ants_3d.pack` and write a refreshed pack + manifest to `out_dir`."""
    out_dir.mkdir(parents=True, exist_ok=True)
    entries = read_pack(src_dir / "ants_3d.pack")
    manifest = json.loads((src_dir / "manifest_3d.json").read_bytes())
    for lod in ("lod0", "lod1"):
        key = f"ant_combat_{lod}.glb"
        entries[key] = patch_glb(entries[key])
        info = validate_glb(entries[key])
        m = manifest["ants"]["combat"][lod]
        m.update({a: info[a] for a in ("vertices", "triangles", "bbox_min", "bbox_max")})
        m.update(bytes=len(entries[key]), clips=len(info["animations"]), clip_names=list(info["animations"]))
    blob = encode_pack(entries)
    assert read_pack(blob) == entries
    manifest["packs"]["ants_3d"].update(raw_bytes=len(blob), entry_count=len(entries), sha256=sha256_hex(blob))
    (out_dir / "ants_3d.pack").write_bytes(blob)
    (out_dir / "manifest_3d.json").write_bytes((json.dumps(manifest, indent=2) + "\n").encode("utf-8"))
    for other in src_dir.iterdir():
        if other.name not in ("ants_3d.pack", "manifest_3d.json") and other.is_file() and not (out_dir / other.name).exists():
            if other.suffix == ".pack":
                try:
                    os.link(other, out_dir / other.name)
                except OSError:
                    shutil.copyfile(other, out_dir / other.name)
    return manifest["ants"]["combat"]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--src-pack", type=Path, help="directory holding ants_3d.pack + manifest_3d.json")
    ap.add_argument("--glb", type=Path, help="single Combat GLB to patch")
    ap.add_argument("--out", type=Path)
    ap.add_argument("--verify", action="store_true", help="print strap/shoulder clearance from the head hull and exit")
    args = ap.parse_args(argv)
    if args.verify:
        blobs = {args.glb.name: args.glb.read_bytes()} if args.glb else {k: v for k, v in read_pack(args.src_pack / "ants_3d.pack").items() if "combat" in k}
        for name, blob in sorted(blobs.items()):
            print(name, json.dumps(verify_glb(blob)))
        return 0
    if args.out is None:
        ap.error("--out required")
    if args.glb:
        args.out.write_bytes(patch_glb(args.glb.read_bytes()))
        return 0
    if not args.src_pack:
        ap.error("--src-pack or --glb required")
    print(json.dumps(repack(args.src_pack, args.out), indent=2)[:600])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
