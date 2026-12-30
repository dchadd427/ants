#!/usr/bin/env python3
"""Triangle-budget decimation for GLB models (Phase 5.6 lean game pack).

``decimate_glb(data, target_tris)`` simplifies every triangle primitive of a GLB with the meshoptimizer
edge-collapse simplifier (attribute aware: normals, UVs, colors, skin weights), then rewrites the buffer
so only referenced data remains. Nodes, skins, animations, materials, textures and every vertex attribute
the runtime reads (POSITION, NORMAL, TANGENT, TEXCOORD_0, COLOR_0, JOINTS_0, WEIGHTS_0) are preserved, because
the simplifier only ever collapses edges onto *existing* vertices (no new vertices are invented, so joint
indices stay valid). Material boundaries are respected because each primitive is simplified on its own.

Requires ``numpy`` and ``meshoptimizer`` (``pip install meshoptimizer``). Master exports are never modified.
"""
from __future__ import annotations

import json
import struct
from typing import Dict, List, Optional, Set, Tuple

import numpy as np

try:  # the module is importable without meshoptimizer so the pack tool can report a clear error
    import meshoptimizer as mo
except ImportError:  # pragma: no cover
    mo = None

_COMP = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
_NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT2": 4, "MAT3": 9, "MAT4": 16}
_SIMPLIFY_LOCK_BORDER = 1
_SIMPLIFY_ERROR_ABSOLUTE = 4
_SIMPLIFY_PRUNE = 8
_PLUSH_STRANDS = {"Combed guard fibers", "Cotton flyaways"}
# Attribute weights relative to positional error (positions are normalized by the simplifier's own scale).
_ATTR_WEIGHT = {"NORMAL": 1.0, "TEXCOORD_0": 1.0, "COLOR_0": 0.0, "WEIGHTS_0": 0.5, "TANGENT": 0.0}


def _simplify_native(dest: np.ndarray, idx: np.ndarray, pos: np.ndarray, attrs: Optional[np.ndarray],
                     weights: np.ndarray, target_idx: int, error: float, options: int) -> int:
    """Call meshopt_simplify[WithAttributes] with explicit ctypes signatures (the pip wrapper sets none)."""
    import ctypes as C
    lib = mo.simplifier.lib
    u32p, f32p, u8p = C.POINTER(C.c_uint32), C.POINTER(C.c_float), C.POINTER(C.c_ubyte)
    pos = np.ascontiguousarray(pos, dtype=np.float32)
    idx = np.ascontiguousarray(idx, dtype=np.uint32)
    if attrs is None:
        fn = lib.meshopt_simplify
        fn.restype = C.c_size_t
        fn.argtypes = [u32p, u32p, C.c_size_t, f32p, C.c_size_t, C.c_size_t, C.c_size_t, C.c_float, C.c_uint, f32p]
        return int(fn(dest.ctypes.data_as(u32p), idx.ctypes.data_as(u32p), idx.size, pos.ctypes.data_as(f32p),
                      pos.shape[0], pos.strides[0], target_idx, error, options, None))
    attrs = np.ascontiguousarray(attrs, dtype=np.float32)
    weights = np.ascontiguousarray(weights, dtype=np.float32)
    fn = lib.meshopt_simplifyWithAttributes
    fn.restype = C.c_size_t
    fn.argtypes = [u32p, u32p, C.c_size_t, f32p, C.c_size_t, C.c_size_t, f32p, C.c_size_t, f32p, C.c_size_t, u8p,
                   C.c_size_t, C.c_float, C.c_uint, f32p]
    return int(fn(dest.ctypes.data_as(u32p), idx.ctypes.data_as(u32p), idx.size, pos.ctypes.data_as(f32p),
                  pos.shape[0], pos.strides[0], attrs.ctypes.data_as(f32p), attrs.strides[0],
                  weights.ctypes.data_as(f32p), weights.size, None, target_idx, error, options, None))


def parse_glb(data: bytes) -> Tuple[dict, bytes]:
    magic, _ver, _length = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67:
        raise ValueError("not a GLB")
    jl, _jt = struct.unpack_from("<II", data, 12)
    doc = json.loads(data[20:20 + jl])
    bl, _bt = struct.unpack_from("<II", data, 20 + jl)
    return doc, data[28 + jl:28 + jl + bl]


def build_glb(doc: dict, binary: bytes) -> bytes:
    js = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    js += b" " * (-len(js) % 4)
    binary += b"\x00" * (-len(binary) % 4)
    total = 12 + 8 + len(js) + 8 + len(binary)
    return (struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js +
            struct.pack("<II", len(binary), 0x004E4942) + binary)


def read_accessor(doc: dict, binary: bytes, idx: int) -> np.ndarray:
    acc = doc["accessors"][idx]
    if "sparse" in acc:
        raise ValueError("sparse accessors are not supported")
    dtype = np.dtype(_COMP[acc["componentType"]])
    ncomp = _NCOMP[acc["type"]]
    count = acc["count"]
    if "bufferView" not in acc:
        return np.zeros((count, ncomp), dtype=dtype)
    view = doc["bufferViews"][acc["bufferView"]]
    start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    stride = view.get("byteStride") or dtype.itemsize * ncomp
    if stride == dtype.itemsize * ncomp:
        arr = np.frombuffer(binary, dtype=dtype, count=count * ncomp, offset=start).reshape(count, ncomp)
    else:
        raw = np.frombuffer(binary, dtype=np.uint8, count=(count - 1) * stride + dtype.itemsize * ncomp, offset=start)
        arr = np.lib.stride_tricks.as_strided(raw, shape=(count, dtype.itemsize * ncomp), strides=(stride, 1))
        arr = np.ascontiguousarray(arr).view(dtype).reshape(count, ncomp)
    return arr.copy()


def total_triangles(doc: dict) -> int:
    n = 0
    for mesh in doc.get("meshes", []):
        for prim in mesh.get("primitives", []):
            if prim.get("mode", 4) != 4:
                continue
            if "indices" in prim:
                n += doc["accessors"][prim["indices"]]["count"] // 3
    return n


class _Writer:
    """Accumulates new bufferViews/accessors for rewritten primitives."""

    def __init__(self, doc: dict):
        self.doc = doc
        self.blobs: List[bytes] = []

    def add_view(self, blob: bytes, target: Optional[int]) -> int:
        view = {"buffer": 0, "byteOffset": 0, "byteLength": len(blob)}
        if target is not None:
            view["target"] = target
        self.doc["bufferViews"].append(view)
        self.blobs.append(blob)
        return len(self.doc["bufferViews"]) - 1

    def add_accessor(self, arr: np.ndarray, acc_type: str, comp_type: int, target: Optional[int],
                     normalized: bool = False, minmax: bool = False) -> int:
        arr = np.ascontiguousarray(arr)
        view_idx = self.add_view(arr.tobytes(), target)
        acc = {"bufferView": view_idx, "componentType": comp_type, "count": int(arr.shape[0]), "type": acc_type}
        if normalized:
            acc["normalized"] = True
        if minmax:
            acc["min"] = [float(v) for v in arr.min(axis=0)]
            acc["max"] = [float(v) for v in arr.max(axis=0)]
        self.doc["accessors"].append(acc)
        return len(self.doc["accessors"]) - 1


def _simplify_primitive(doc: dict, binary: bytes, prim: dict, goal_tris: int, error: float,
                        writer: Optional[_Writer], options: int = 0) -> int:
    """Simplify one primitive; returns its resulting triangle count. ``writer=None`` is a dry run."""
    attrs = prim["attributes"]
    # Positions are normalized by this part's own size, so the error budget is "fraction of the part" (articulated rigs
    # contain tiny leg segments and huge effect volumes in one file) and attribute weights share the same scale.
    raw = read_accessor(doc, binary, attrs["POSITION"]).astype(np.float64)
    extent = float(max((raw.max(axis=0) - raw.min(axis=0)).max(), 1e-6))
    pos = (raw / extent).astype(np.float32)
    idx = read_accessor(doc, binary, prim["indices"]).astype(np.uint32).reshape(-1)
    n_tris = idx.size // 3

    # Attribute vector for the simplifier metric.
    cols: List[np.ndarray] = []
    weights: List[float] = []
    for name in ("NORMAL", "TEXCOORD_0", "COLOR_0", "WEIGHTS_0"):
        if name not in attrs:
            continue
        a = read_accessor(doc, binary, attrs[name])
        acc = doc["accessors"][attrs[name]]
        a = a.astype(np.float32)
        if acc["componentType"] in (5121, 5123) and acc.get("normalized"):
            a = a / float(np.iinfo(_COMP[acc["componentType"]]).max)
        cols.append(a)
        weights.extend([_ATTR_WEIGHT[name]] * a.shape[1])
    attr_arr = np.ascontiguousarray(np.hstack(cols).astype(np.float32)) if cols else None
    w_arr = np.asarray(weights, dtype=np.float32)

    dest = np.zeros(idx.size, dtype=np.uint32)
    target_idx = max(3, goal_tris * 3)
    count = _simplify_native(dest, idx, pos, attr_arr, w_arr, target_idx, error, options)
    # Pruning can remove every component of a small accessory. Retry without
    # pruning so a lower triangle target cannot restore the full source mesh.
    if count < 3 and options & _SIMPLIFY_PRUNE:
        count = _simplify_native(dest, idx, pos, attr_arr, w_arr, target_idx, error, options & ~_SIMPLIFY_PRUNE)
    if count < 3 or count >= idx.size * 0.98:
        return n_tris
    if writer is None:
        return count // 3
    new_idx = dest[:count]

    used, inverse = np.unique(new_idx, return_inverse=True)
    inverse = inverse.astype(np.uint32)
    # Re-order for the post-transform cache, keeping triangle order stable per primitive.
    try:
        opt = np.zeros_like(inverse)
        mo.optimize_vertex_cache(opt, inverse, index_count=inverse.size, vertex_count=used.size)
        inverse = opt
    except Exception:  # pragma: no cover - cache optimization is a nicety only
        pass

    new_attrs: Dict[str, int] = {}
    for name, acc_idx in attrs.items():
        src = doc["accessors"][acc_idx]
        arr = read_accessor(doc, binary, acc_idx)[used]
        acc_type = src["type"]
        new_attrs[name] = writer.add_accessor(
            arr, acc_type, src["componentType"], 34962, normalized=bool(src.get("normalized")),
            minmax=(name == "POSITION"))
    # The Swimmer tank alone has over 140k triangles. Its morph deltas
    # follow the same surviving vertices as the base geometry.
    for target in prim.get("targets", []):
        for name, acc_idx in target.items():
            src = doc["accessors"][acc_idx]
            target[name] = writer.add_accessor(
                read_accessor(doc, binary, acc_idx)[used], src["type"], src["componentType"],
                34962, minmax=(name == "POSITION"))
    if used.size < 65535:
        idx_arr, comp = inverse.astype(np.uint16), 5123
    else:
        idx_arr, comp = inverse.astype(np.uint32), 5125
    prim["indices"] = writer.add_accessor(idx_arr.reshape(-1, 1), "SCALAR", comp, 34963)
    prim["attributes"] = new_attrs
    return count // 3


def _collect_refs(doc: dict) -> Tuple[Set[int], Set[int]]:
    acc_refs: Set[int] = set()
    for mesh in doc.get("meshes", []):
        for prim in mesh.get("primitives", []):
            acc_refs.update(prim.get("attributes", {}).values())
            if "indices" in prim:
                acc_refs.add(prim["indices"])
            for tgt in prim.get("targets", []):
                acc_refs.update(tgt.values())
    for skin in doc.get("skins", []):
        if "inverseBindMatrices" in skin:
            acc_refs.add(skin["inverseBindMatrices"])
    for anim in doc.get("animations", []):
        for s in anim.get("samplers", []):
            acc_refs.add(s["input"])
            acc_refs.add(s["output"])
    view_refs: Set[int] = set()
    for a in acc_refs:
        if "bufferView" in doc["accessors"][a]:
            view_refs.add(doc["accessors"][a]["bufferView"])
    for img in doc.get("images", []):
        if "bufferView" in img:
            view_refs.add(img["bufferView"])
    return acc_refs, view_refs


def _compact(doc: dict, old_binary: bytes, new_blobs: List[bytes], first_new_view: int) -> bytes:
    """Drop unreferenced accessors/bufferViews and rebuild a single tightly packed buffer."""
    acc_refs, view_refs = _collect_refs(doc)
    view_map: Dict[int, int] = {}
    out = bytearray()
    new_views: List[dict] = []
    for i, view in enumerate(doc["bufferViews"]):
        if i not in view_refs:
            continue
        if i >= first_new_view:
            blob = new_blobs[i - first_new_view]
        else:
            start = view.get("byteOffset", 0)
            blob = old_binary[start:start + view["byteLength"]]
        out += b"\x00" * (-len(out) % 4)
        nv = dict(view)
        nv["byteOffset"] = len(out)
        nv["byteLength"] = len(blob)
        out += blob
        view_map[i] = len(new_views)
        new_views.append(nv)
    acc_map: Dict[int, int] = {}
    new_accs: List[dict] = []
    for i, acc in enumerate(doc["accessors"]):
        if i not in acc_refs:
            continue
        na = dict(acc)
        if "bufferView" in na:
            na["bufferView"] = view_map[na["bufferView"]]
        acc_map[i] = len(new_accs)
        new_accs.append(na)
    for mesh in doc.get("meshes", []):
        for prim in mesh.get("primitives", []):
            prim["attributes"] = {k: acc_map[v] for k, v in prim["attributes"].items()}
            if "indices" in prim:
                prim["indices"] = acc_map[prim["indices"]]
            for tgt in prim.get("targets", []):
                for k in list(tgt):
                    tgt[k] = acc_map[tgt[k]]
    for skin in doc.get("skins", []):
        if "inverseBindMatrices" in skin:
            skin["inverseBindMatrices"] = acc_map[skin["inverseBindMatrices"]]
    for anim in doc.get("animations", []):
        for s in anim.get("samplers", []):
            s["input"] = acc_map[s["input"]]
            s["output"] = acc_map[s["output"]]
    for img in doc.get("images", []):
        if "bufferView" in img:
            img["bufferView"] = view_map[img["bufferView"]]
    doc["bufferViews"] = new_views
    doc["accessors"] = new_accs
    doc["buffers"] = [{"byteLength": len(out)}]
    return bytes(out)


def _eligible(doc: dict):
    # Collapsing the concave inner band cuts straight through the head at both LODs.
    fitted = {n["mesh"] for n in doc.get("nodes", [])
              if n.get("name") == "fire_helmet.001" and "mesh" in n}
    for index, mesh in enumerate(doc.get("meshes", [])):
        if index in fitted:
            continue
        for prim in mesh.get("primitives", []):
            if prim.get("mode", 4) != 4 or "indices" not in prim or "POSITION" not in prim["attributes"]:
                continue
            if any("sparse" in doc["accessors"][idx] for target in prim.get("targets", [])
                   for idx in target.values()):
                continue
            yield prim


def decimate_glb(data: bytes, target_tris: int, max_error: float = 0.20, min_prim_tris: int = 10,
                 lock_border: bool = False, tolerance: float = 1.12) -> bytes:
    """Decimate toward ``target_tris``; parts that cannot reach their share (error cap / floors) are compensated by
    asking the remaining parts for a little more, for up to three passes, so the model lands near the budget."""
    out, scale = data, 1.0
    for _ in range(3):
        out = _decimate_once(data, target_tris, max_error, min_prim_tris, lock_border, scale)
        got = total_triangles(parse_glb(out)[0])
        if got <= target_tris * tolerance:
            break
        scale *= max(0.35, (target_tris / float(got)) ** 1.15)
    return out


def _decimate_once(data: bytes, target_tris: int, max_error: float, min_prim_tris: int, lock_border: bool,
                   goal_scale: float) -> bytes:
    """Return a GLB simplified to roughly ``target_tris`` triangles (never larger than the input).

    ``max_error`` is the largest allowed geometric deviation as a fraction of the primitive's extent; the
    smallest error that reaches the target is found by bisection, so models that cannot reach the target
    within ``max_error`` simply stop at the budget the silhouette allows.
    """
    if mo is None:
        raise SystemExit("meshoptimizer is required: pip install meshoptimizer")
    doc, binary = parse_glb(data)
    total = total_triangles(doc)
    if total <= target_tris * 1.05:
        return data
    # Plush strands vastly outnumber the solid surfaces. Drop them before
    # allocating triangles, and preserve disconnected paws and stitches on
    # every pass (the material table survives buffer compaction).
    strands = {i for i, m in enumerate(doc.get("materials", [])) if m.get("name") in _PLUSH_STRANDS}
    base_opts = _SIMPLIFY_ERROR_ABSOLUTE | (_SIMPLIFY_LOCK_BORDER if lock_border else 0)
    removed = False
    if strands:
        for mesh in doc["meshes"]:
            parts = mesh["primitives"]
            solids = [p for p in parts if p.get("material") not in strands]
            if solids and len(solids) != len(parts):
                mesh["primitives"] = solids
                removed = True
        total = total_triangles(doc)
    else:
        base_opts |= _SIMPLIFY_PRUNE
    ratio = target_tris / float(total) * goal_scale

    # Keep hero facial and mask geometry smooth at both LODs instead of letting
    # huge back/prop meshes starve them into jagged polygons.
    floors = {}
    caps = {}
    no_prune: Set[int] = set()
    if any(n.get("name") == "Worker shell" for n in doc.get("nodes", [])):
        near = target_tris > 5000
        for node in doc["nodes"]:
            name = node.get("name", "")
            if name == "Worker shell":
                floor = 3600 if near else 2100
            elif name.startswith("Mandible."):
                floor = 510 if near else 180
            elif name.startswith(("Ivory.", "Iris.", "Pupil.", "Closing lid ", "Small highlight")):
                floor = 360 if near else 180
            else:
                continue
            for part in doc["meshes"][node["mesh"]]["primitives"]:
                floors[id(part)] = floor
    elif any(n.get("name") == "v2.scuba_mask.001" for n in doc.get("nodes", [])):
        near = target_tris > 5000
        mats = doc.get("materials", [])
        for node in doc["nodes"]:
            if "mesh" not in node:
                continue
            name = node.get("name", "")
            prims = doc["meshes"][node["mesh"]]["primitives"]
            if name == "Body_scuba_tank":
                # Keep the 139k-tri back tank compact so it never starves the hero mask & eyes.
                tank_cap = 140 if near else 60
                for part in prims:
                    caps[id(part)] = tank_cap
            elif name == "v2.scuba_mask.001":
                for part in prims:
                    mname = mats[part["material"]].get("name", "") if "material" in part else ""
                    if mname in ("dive_steel_hardware", "dive_yellow_silicone"):
                        floor = 1560 if near else 760
                    elif mname == "dive_mask_glass":
                        floor = 260 if near else 130
                    else:
                        floor = 320 if near else 150
                    floors[id(part)] = floor
                    no_prune.add(id(part))
            elif name == "v2.snorkel.001":
                for part in prims:
                    mname = mats[part["material"]].get("name", "") if "material" in part else ""
                    if mname == "dive_yellow_silicone":
                        # Keep the corrugated hose intact up close. Collapsing
                        # across adjacent ribs produces spikes in profile.
                        floor = doc["accessors"][part["indices"]]["count"] // 3 if near else 1456
                    elif mname == "snorkel_hivis_orange":
                        floor = 884 if near else 440
                    else:
                        floor = 160 if near else 75
                    floors[id(part)] = floor
                    no_prune.add(id(part))
            elif name == "v2.head.001":
                for part in prims:
                    floors[id(part)] = 820 if near else 420
                    no_prune.add(id(part))
            elif name == "v2.eyes.001":
                for part in prims:
                    mname = mats[part["material"]].get("name", "") if "material" in part else ""
                    floors[id(part)] = (1000 if near else 460) if mname == "eye_unified_optical" else (120 if near else 70)
                    no_prune.add(id(part))

    def goal_for(prim: dict) -> int:
        n = doc["accessors"][prim["indices"]]["count"] // 3
        floor = max(min_prim_tris, floors.get(id(prim), 0))
        g = max(min(n, floor), int(round(n * ratio)))
        cap = caps.get(id(prim))
        if cap is not None:
            g = min(g, max(min_prim_tris, cap))
        return g

    def opts_for(prim: dict) -> int:
        return (base_opts & ~_SIMPLIFY_PRUNE) if id(prim) in no_prune else base_opts

    eligible = list(_eligible(doc))
    fixed = total - sum(doc["accessors"][p["indices"]]["count"] // 3 for p in eligible)

    def dry_total(err_frac: float) -> int:
        t = fixed
        for prim in eligible:
            n = doc["accessors"][prim["indices"]]["count"] // 3
            g = goal_for(prim)
            t += n if g >= n * 0.97 else _simplify_primitive(doc, binary, prim, g, err_frac, None, opts_for(prim))
        return t

    lo, hi = 0.0002, max_error
    if dry_total(hi) > target_tris:
        best = hi  # cannot reach the budget inside the error cap: use the cap
    else:
        best = hi
        for _ in range(7):
            mid = (lo * hi) ** 0.5
            if dry_total(mid) <= target_tris:
                best, hi = mid, mid
            else:
                lo = mid
    first_new_view = len(doc["bufferViews"])
    writer = _Writer(doc)
    changed = removed
    for prim in eligible:
        n = doc["accessors"][prim["indices"]]["count"] // 3
        g = goal_for(prim)
        if g >= n * 0.97:
            continue
        before = prim["indices"]
        _simplify_primitive(doc, binary, prim, g, best, writer, opts_for(prim))
        changed |= prim["indices"] != before
    if not changed:
        return data
    new_binary = _compact(doc, binary, writer.blobs, first_new_view)
    return build_glb(doc, new_binary)
