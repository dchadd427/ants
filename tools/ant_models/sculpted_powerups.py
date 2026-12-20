"""Sculpted hero 3D power-up pickup models and shared PBR texture packs (items 62..66).

Loads the deduplicated Khronos glTF 2.0 `.glb` meshes and 256x256 lossless PBR PNG
triplets stored in `tools/ant_models/sculpted/` into `SceneBuilder` / `TexturePack`
so `build_game_pack.py` externalizes all 18 textures into `textures_3d.pack`, shares
them cleanly across `pu_*` and `FD_*` flower-dropper reveals, and preserves exact
in-game placement metrics `(scale, ox, oz)`.

Pure-stdlib safe on import so metadata-only scripts can import metric constants
without requiring `numpy` or `Pillow`.
"""
from __future__ import annotations

import functools
import io
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

SCULPTED_DIR: Path = Path(__file__).resolve().parent / "sculpted"
ATELIER_TEXTURE_SIZE: int = 256

ATELIER_TEXTURE_FAMILIES: Tuple[str, ...] = (
    "atelier_brass",
    "atelier_cloth",
    "atelier_explosive",
    "atelier_lacquer",
    "atelier_leather",
    "atelier_rubber",
)

# Exact approved gameplay placement metrics `(scale, ox, oz)` at kLift = 0.7535541.
SCULPTED_POWERUP_METRICS: Dict[str, Tuple[float, float, float]] = {
    "pu_bomb": (1.2003, 0.5313, 0.6718),
    "pu_comb": (0.9348, 0.6094, 0.5235),
    "pu_mason": (1.0815, 0.5469, 0.4590),
    "pu_swim": (1.0872, 0.5000, 0.7145),
    "pu_thief": (1.0364, 0.5312, 0.5075),
}

# Preserve full IEEE-754 float32 vertex precision on sculpted power-ups and the
# scaled-down FD_* flower-dropper reveals so sub-millimeter saddle stitches never snap.
SCULPTED_NO_SNAP_ITEM_IDS: frozenset[str] = frozenset(
    {
        "pu_bomb",
        "pu_comb",
        "pu_mason",
        "pu_swim",
        "pu_thief",
        "fd_bomb",
        "fd_comb",
        "fd_fire",
        "fd_swim",
        "fd_thief",
    }
)

ATELIER_MATERIAL_NAMES: Tuple[str, ...] = (
    "brushed_brass",
    "cloth_bandana",
    "crimson_A",
    "dive_mask_glass",
    "dive_rubber_dark",
    "dive_yellow_silicone",
    "explosive_core",
    "flap",
    "gear_brass_goggles",
    "goggle_lens_glass",
    "helmet_lacquer",
    "helmet_lining",
    "leather_goggle",
    "leather_sweatband",
    "pouch",
    "saddle_stitch",
    "unlit_hemp_fuse",
    "webbing",
)


def _resize_png_rgb(raw_png: bytes, size: int, *, is_normal: bool = False) -> bytes:
    """Deterministically resize a 256x256 RGB PNG when a smaller texture budget is requested."""
    if np is None:
        raise RuntimeError("numpy is required to resize sculpted PBR PNG textures")
    from PIL import Image

    try:
        from .textures import _encode_png_rgb
    except ImportError:
        from textures import _encode_png_rgb  # type: ignore

    img = Image.open(io.BytesIO(raw_png)).convert("RGB")
    if img.size != (size, size):
        img = img.resize((size, size), Image.Resampling.LANCZOS)
    arr = np.asarray(img, dtype=np.uint8)
    if is_normal:
        nrm = arr.astype(np.float32) * (2.0 / 255.0) - 1.0
        nrm[:, :, 2] = np.maximum(nrm[:, :, 2], 1e-3)
        lengths = np.linalg.norm(nrm, axis=2, keepdims=True)
        nrm = nrm / np.maximum(lengths, 1e-6)
        arr = np.clip(np.round((nrm * 0.5 + 0.5) * 255.0), 0.0, 255.0).astype(np.uint8)
    return _encode_png_rgb(arr)


@functools.lru_cache(maxsize=24)
def load_atelier_texture_pack(family: str, size: int = ATELIER_TEXTURE_SIZE) -> Any:
    """Load `(baseColor, normal, metallicRoughness)` PNG triplet for an `atelier_*` family."""
    if family not in ATELIER_TEXTURE_FAMILIES:
        raise KeyError(f"Unknown sculpted power-up texture family {family!r}")
    try:
        from .textures import TexturePack
    except ImportError:
        from textures import TexturePack  # type: ignore

    resolved = int(size)
    base_bytes = (SCULPTED_DIR / f"{family}_baseColor.png").read_bytes()
    norm_bytes = (SCULPTED_DIR / f"{family}_normal.png").read_bytes()
    mr_bytes = (SCULPTED_DIR / f"{family}_metallicRoughness.png").read_bytes()
    if resolved != ATELIER_TEXTURE_SIZE:
        base_bytes = _resize_png_rgb(base_bytes, resolved, is_normal=False)
        norm_bytes = _resize_png_rgb(norm_bytes, resolved, is_normal=True)
        mr_bytes = _resize_png_rgb(mr_bytes, resolved, is_normal=False)
    return TexturePack(
        family=family,
        size=resolved,
        base_color_png=base_bytes,
        normal_png=norm_bytes,
        metallic_roughness_png=mr_bytes,
    )


def _read_accessor(doc: Dict[str, Any], bin_chunk: bytes, acc_idx: int) -> "np.ndarray":
    acc = doc["accessors"][acc_idx]
    bv = doc["bufferViews"][acc["bufferView"]]
    off = int(bv.get("byteOffset", 0)) + int(acc.get("byteOffset", 0))
    cnt = int(acc["count"])
    ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[str(acc["type"])]
    dt = {
        5120: np.int8,
        5121: np.uint8,
        5122: np.int16,
        5123: np.uint16,
        5125: np.uint32,
        5126: np.float32,
    }[int(acc["componentType"])]
    elem_bytes = int(np.dtype(dt).itemsize) * ncomp
    stride = int(bv.get("byteStride", 0))
    if stride and stride != elem_bytes:
        raw = np.frombuffer(bin_chunk, dtype=np.uint8, count=cnt * stride, offset=off)
        sliced = np.ascontiguousarray(raw.reshape(cnt, stride)[:, :elem_bytes])
        arr = np.frombuffer(sliced.tobytes(), dtype=dt).reshape(cnt, ncomp)
    else:
        arr = np.frombuffer(bin_chunk, dtype=dt, count=cnt * ncomp, offset=off).reshape(cnt, ncomp)
    return arr


@functools.lru_cache(maxsize=8)
def _parse_sculpted_parts(
    item_id: str,
) -> Tuple[Tuple[str, str, "np.ndarray", "np.ndarray", "np.ndarray", Optional["np.ndarray"], Optional["np.ndarray"]], ...]:
    """Parse and cache immutable primitive tuples from `tools/ant_models/sculpted/<item_id>.glb`."""
    if np is None:
        raise RuntimeError("numpy is required to load sculpted power-up GLBs")
    try:
        from .gltf_writer import parse_glb
    except ImportError:
        from gltf_writer import parse_glb  # type: ignore

    glb_path = SCULPTED_DIR / f"{item_id}.glb"
    doc, bin_chunk = parse_glb(glb_path.read_bytes())
    materials = doc.get("materials", [])
    nodes = doc.get("nodes", [])
    n_nodes = len(nodes)

    local_mats: List["np.ndarray"] = []
    for nd in nodes:
        if "matrix" in nd:
            m = np.array(nd["matrix"], dtype=np.float64).reshape((4, 4), order="F")
        else:
            t = np.array(nd.get("translation", [0.0, 0.0, 0.0]), dtype=np.float64)
            s = np.array(nd.get("scale", [1.0, 1.0, 1.0]), dtype=np.float64)
            qx, qy, qz, qw = nd.get("rotation", [0.0, 0.0, 0.0, 1.0])
            rot = np.array(
                [
                    [1.0 - 2.0 * (qy * qy + qz * qz), 2.0 * (qx * qy - qz * qw), 2.0 * (qx * qz + qy * qw)],
                    [2.0 * (qx * qy + qz * qw), 1.0 - 2.0 * (qx * qx + qz * qz), 2.0 * (qy * qz - qx * qw)],
                    [2.0 * (qx * qz - qy * qw), 2.0 * (qy * qz + qx * qw), 1.0 - 2.0 * (qx * qx + qy * qy)],
                ],
                dtype=np.float64,
            )
            m = np.eye(4, dtype=np.float64)
            m[:3, :3] = rot * s[None, :]
            m[:3, 3] = t
        local_mats.append(m)

    parents = [-1] * n_nodes
    for idx, nd in enumerate(nodes):
        for ch in nd.get("children", []):
            parents[int(ch)] = idx

    def _world_mat(idx: int) -> "np.ndarray":
        p = parents[idx]
        return local_mats[idx] if p < 0 else (_world_mat(p) @ local_mats[idx])

    parsed: List[
        Tuple[str, str, "np.ndarray", "np.ndarray", "np.ndarray", Optional["np.ndarray"], Optional["np.ndarray"]]
    ] = []
    part_idx = 0
    for ni, nd in enumerate(nodes):
        if "mesh" not in nd:
            continue
        wmat = _world_mat(ni)
        lin = wmat[:3, :3]
        is_identity = bool(np.allclose(wmat, np.eye(4, dtype=np.float64), atol=1e-7))
        nrm_mat = np.eye(3, dtype=np.float64) if is_identity else np.linalg.inv(lin).T
        det_neg = float(np.linalg.det(lin)) < 0.0

        mesh = doc["meshes"][int(nd["mesh"])]
        for prim in mesh.get("primitives", []):
            attrs = prim["attributes"]
            mat_name = str(materials[int(prim["material"])]["name"])

            pos_raw = _read_accessor(doc, bin_chunk, int(attrs["POSITION"])).astype(np.float64)
            if not is_identity:
                pos_raw = pos_raw @ lin.T + wmat[:3, 3][None, :]
            pos = np.ascontiguousarray(pos_raw, dtype=np.float32)

            nrm_raw = _read_accessor(doc, bin_chunk, int(attrs["NORMAL"])).astype(np.float64)
            if not is_identity:
                nrm_raw = nrm_raw @ nrm_mat.T
            n_len = np.linalg.norm(nrm_raw, axis=1, keepdims=True)
            good = n_len[:, 0] > 1e-10
            nrm_unit = np.zeros_like(nrm_raw)
            nrm_unit[good] = nrm_raw[good] / n_len[good]
            if not np.all(good):
                nrm_unit[~good] = np.array([0.0, 1.0, 0.0], dtype=np.float64)
            nrm = np.ascontiguousarray(nrm_unit, dtype=np.float32)

            uvs: Optional["np.ndarray"] = None
            if "TEXCOORD_0" in attrs:
                uvs = np.ascontiguousarray(
                    _read_accessor(doc, bin_chunk, int(attrs["TEXCOORD_0"])), dtype=np.float32
                )

            colors: Optional["np.ndarray"] = None
            if "COLOR_0" in attrs:
                col_acc = doc["accessors"][int(attrs["COLOR_0"])]
                col_raw = _read_accessor(doc, bin_chunk, int(attrs["COLOR_0"]))
                ct = int(col_acc["componentType"])
                if ct == 5121:
                    col_f = col_raw[:, :3].astype(np.float32) / 255.0
                elif ct == 5123:
                    col_f = col_raw[:, :3].astype(np.float32) / 65535.0
                else:
                    col_f = col_raw[:, :3].astype(np.float32)
                colors = np.ascontiguousarray(np.clip(col_f, 0.0, 1.0), dtype=np.float32)

            idx_tri = _read_accessor(doc, bin_chunk, int(prim["indices"])).astype(np.uint32).reshape(-1, 3).copy()
            if det_neg:
                idx_tri = idx_tri[:, [0, 2, 1]]

            # Align any mirrored micro-stitch triangle winding with its outward smooth normal
            # so GL_CULL_FACE back-face culling never drops mirrored stitch segments.
            p64 = pos.astype(np.float64)
            fn = np.cross(p64[idx_tri[:, 1]] - p64[idx_tri[:, 0]], p64[idx_tri[:, 2]] - p64[idx_tri[:, 0]])
            nd_mask = np.linalg.norm(fn, axis=1) > 1e-12
            vn = (nrm_unit[idx_tri[:, 0]] + nrm_unit[idx_tri[:, 1]] + nrm_unit[idx_tri[:, 2]]) / 3.0
            flip = nd_mask & (np.sum(fn * vn, axis=1) < 0.0)
            if np.any(flip):
                idx_tri[flip] = idx_tri[flip][:, [0, 2, 1]]
            indices = np.ascontiguousarray(idx_tri.reshape(-1), dtype=np.uint32)

            parsed.append((f"{item_id}_{part_idx}_{mat_name}", mat_name, pos, nrm, indices, uvs, colors))
            part_idx += 1

    return tuple(parsed)


def load_sculpted_powerup_scene(item_id: str) -> Any:
    """Build a fresh `SceneBuilder` populated with the sculpted hero mesh for `item_id`."""
    if np is None:
        raise RuntimeError("numpy is required to load sculpted power-up scenes")
    try:
        from .map_items.item_materials import register_item_materials
        from .mesh_core import MeshPart, SceneBuilder
    except ImportError:
        from map_items.item_materials import register_item_materials  # type: ignore
        from mesh_core import MeshPart, SceneBuilder  # type: ignore

    register_item_materials()
    sc = SceneBuilder(name=f"item_{item_id}")
    parts = []
    for pname, mat_name, pos, nrm, indices, uvs, colors in _parse_sculpted_parts(item_id):
        part = MeshPart(
            pname,
            mat_name,
            pos.copy(),
            nrm.copy(),
            indices.copy(),
            uvs=None if uvs is None else uvs.copy(),
            colors=None if colors is None else colors.copy(),
        )
        if part.colors is not None:
            part._base_tint = part.colors.copy()
        parts.append(part)
    sc.add(item_id, parts)
    return sc
