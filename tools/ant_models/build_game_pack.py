"""Deterministic 3D Game Asset Pack Builder (`ANTS3DPK` v1) for Ants 3D.

Produces four flat binary `.pack` archives, deterministic `.pack.gz` (`mtime=0`)
companions, and `manifest_3d.json` under `assets/models_3d/` (gitignored):

  1. `textures_3d.pack` — deduplicated shared PBR PNG textures across all ~42 families
  2. `ants_3d.pack`     — 6 ant classes x (`lod0` near-showcase + `lod1` <= 950 tris),
                          all 88 clips intact, `team_slot` material tags (0/1/2)
  3. `items_3d.pack`    — all 221 map items (including 5 bridges) + `item_metrics.json`
                          computed at exact `kLift = 0.7535541` (`cot(53 deg)`)
  4. `terrain_3d.pack`  — procedural 3D PBR `ground.png` (239 64x64 tiles) +
                          smooth RGBA biome weight masks `ground_masks.png`

Flat Binary Wire Format (`ANTS3DPK` v1, all integers little-endian)
-------------------------------------------------------------------
Designed so C++ `model_pack.cpp` reads it verbatim with zero zip dependency and
8-byte aligned GLB/PNG payloads:

    struct PackHeader {               // 16 bytes at file offset 0
        char     magic[8];            // "ANTS3DPK"
        uint32_t version;             // 1
        uint32_t entry_count;         // N (entries sorted lexicographically by UTF-8 name)
    };

    // Followed immediately by N variable-length TOC entries starting at offset 16:
    struct PackTocEntryPrefix {       // 52 bytes ("<IQQ32s")
        uint32_t name_len;            // byte length of UTF-8 name (not NUL-terminated)
        uint64_t offset;              // absolute file offset of payload (offset % 8 == 0)
        uint64_t size;                // exact payload byte length
        uint8_t  sha256[32];          // raw SHA-256 digest of payload bytes
    };
    // Followed immediately by `uint8_t name[name_len]` (UTF-8).

    // After the Nth TOC entry: 0..7 zero padding bytes up to an 8-byte boundary.
    // Then each entry's `size` payload bytes at `offset`, padded with 0..7 zero bytes
    // so every subsequent payload and the final file length are 8-byte aligned.

Pure-stdlib safe on import for `PACK_MAGIC`, `PACK_VERSION`, `K_LIFT`,
`write_pack`, `read_pack`, `verify_pack`, and `gzip_deterministic`.

Usage:
    python3 -m tools.ant_models.build_game_pack --out assets/models_3d
"""
from __future__ import annotations

import argparse
import contextlib
import gzip
import hashlib
import io
import json
import math
import os
import struct
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, List, Mapping, Optional, Sequence, Tuple

PACK_MAGIC: bytes = b"ANTS3DPK"
PACK_VERSION: int = 1
HEADER_STRUCT = struct.Struct("<8sII")      # 16 bytes
TOC_PREFIX_STRUCT = struct.Struct("<IQQ32s")  # 52 bytes
PAYLOAD_ALIGN: int = 8

K_LIFT: float = 0.7535541  # exact cot(53 deg) = 1 / tan(53 deg)
K_LIFT_DEG: float = 53.0
TILE_PX: float = 32.0
DEFAULT_MAX_TEXTURE_SIZE: int = 256
PACK_GZ_BUDGET_BYTES: int = int(28.0 * 1024 * 1024)  # 28.0 MiB budget (smooth near-showcase fidelity)

ANT_CLASSES: Tuple[str, ...] = ("bomber", "combat", "fire", "swimmer", "thief", "worker")
ANT_LODS: Tuple[str, ...] = ("lod0", "lod1")
PACK_NAMES: Tuple[str, ...] = ("textures_3d", "ants_3d", "items_3d", "terrain_3d")


def _align8(n: int) -> int:
    rem = n % PAYLOAD_ALIGN
    return n if rem == 0 else n + (PAYLOAD_ALIGN - rem)


def sha256_bytes(data: bytes) -> bytes:
    return hashlib.sha256(data).digest()


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def gzip_deterministic(data: bytes, *, compresslevel: int = 9) -> bytes:
    """Compress `data` into deterministic gzip bytes (`filename=""`, `mtime=0`)."""
    buf = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=buf, compresslevel=compresslevel, mtime=0) as gz:
        gz.write(data)
    return buf.getvalue()


def encode_pack(entries: Mapping[str, bytes]) -> bytes:
    """Encode `{name: payload_bytes}` into deterministic `ANTS3DPK` v1 binary bytes."""
    sorted_items: List[Tuple[str, bytes, bytes]] = []
    for name in sorted(entries.keys()):
        if not name:
            raise ValueError("Pack entry name must be non-empty")
        name_b = name.encode("utf-8")
        payload = bytes(entries[name])
        sorted_items.append((name, name_b, payload))

    toc_size = sum(TOC_PREFIX_STRUCT.size + len(name_b) for _, name_b, _ in sorted_items)
    cur_offset = _align8(HEADER_STRUCT.size + toc_size)

    toc_chunks: List[bytes] = []
    payload_chunks: List[bytes] = []
    for _, name_b, payload in sorted_items:
        digest = sha256_bytes(payload)
        toc_chunks.append(
            TOC_PREFIX_STRUCT.pack(len(name_b), cur_offset, len(payload), digest) + name_b
        )
        payload_chunks.append(payload)
        pad_len = _align8(len(payload)) - len(payload)
        if pad_len:
            payload_chunks.append(b"\x00" * pad_len)
        cur_offset += len(payload) + pad_len

    header = HEADER_STRUCT.pack(PACK_MAGIC, PACK_VERSION, len(sorted_items))
    toc_raw = b"".join(toc_chunks)
    toc_pad_len = _align8(HEADER_STRUCT.size + len(toc_raw)) - (HEADER_STRUCT.size + len(toc_raw))
    return header + toc_raw + (b"\x00" * toc_pad_len) + b"".join(payload_chunks)


def write_pack(path: Path, entries: Mapping[str, bytes], *, write_gz: bool = True) -> Dict[str, Any]:
    """Write `<path>` and optional `<path>.gz`, returning byte counts and SHA-256 hashes."""
    raw = encode_pack(entries)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(raw)
    meta: Dict[str, Any] = {
        "file": path.name,
        "entry_count": len(entries),
        "raw_bytes": len(raw),
        "sha256": sha256_hex(raw),
    }
    if write_gz:
        gz_bytes = gzip_deterministic(raw)
        gz_path = path.with_suffix(path.suffix + ".gz")
        gz_path.write_bytes(gz_bytes)
        meta["gz_file"] = gz_path.name
        meta["gz_bytes"] = len(gz_bytes)
        meta["gz_sha256"] = sha256_hex(gz_bytes)
    return meta


def read_pack(data_or_path: Any, *, verify_hashes: bool = True) -> Dict[str, bytes]:
    """Read an `ANTS3DPK` v1 pack (from bytes or file path) into `{name: payload_bytes}`."""
    if isinstance(data_or_path, (bytes, bytearray, memoryview)):
        raw = bytes(data_or_path)
    else:
        raw = Path(data_or_path).read_bytes()

    if len(raw) < HEADER_STRUCT.size:
        raise ValueError(f"Pack truncated: {len(raw)} bytes < {HEADER_STRUCT.size}")
    magic, version, entry_count = HEADER_STRUCT.unpack_from(raw, 0)
    if magic != PACK_MAGIC:
        raise ValueError(f"Invalid pack magic {magic!r}; expected {PACK_MAGIC!r}")
    if version != PACK_VERSION:
        raise ValueError(f"Unsupported pack version {version}; expected {PACK_VERSION}")

    pos = HEADER_STRUCT.size
    toc: List[Tuple[str, int, int, bytes]] = []
    prev_name: Optional[str] = None
    for idx in range(entry_count):
        if pos + TOC_PREFIX_STRUCT.size > len(raw):
            raise ValueError(f"TOC entry {idx} prefix extends past EOF")
        name_len, offset, size, expected_sha = TOC_PREFIX_STRUCT.unpack_from(raw, pos)
        pos += TOC_PREFIX_STRUCT.size
        if name_len == 0 or pos + name_len > len(raw):
            raise ValueError(f"TOC entry {idx} invalid name_len {name_len}")
        name = raw[pos : pos + name_len].decode("utf-8")
        pos += name_len
        if prev_name is not None and name <= prev_name:
            raise ValueError(f"TOC not strictly sorted: {name!r} <= {prev_name!r}")
        prev_name = name
        if offset % PAYLOAD_ALIGN != 0:
            raise ValueError(f"TOC entry {name!r} offset {offset} is not {PAYLOAD_ALIGN}-byte aligned")
        if offset + size > len(raw):
            raise ValueError(f"TOC entry {name!r} payload [{offset}:{offset + size}] exceeds EOF {len(raw)}")
        toc.append((name, offset, size, expected_sha))

    toc_end = _align8(pos)
    out: Dict[str, bytes] = {}
    for name, offset, size, expected_sha in toc:
        if offset < toc_end:
            raise ValueError(f"TOC entry {name!r} overlaps TOC ({offset} < {toc_end})")
        payload = raw[offset : offset + size]
        if verify_hashes and sha256_bytes(payload) != expected_sha:
            raise ValueError(f"SHA-256 mismatch for pack entry {name!r}")
        out[name] = payload
    return out


def verify_pack(path: Path) -> Dict[str, Any]:
    """Verify `.pack` (and `.pack.gz` if present) and return summary metadata."""
    raw = path.read_bytes()
    entries = read_pack(raw, verify_hashes=True)
    info: Dict[str, Any] = {
        "file": path.name,
        "entry_count": len(entries),
        "raw_bytes": len(raw),
        "sha256": sha256_hex(raw),
    }
    gz_path = path.with_suffix(path.suffix + ".gz")
    if gz_path.exists():
        gz_raw = gz_path.read_bytes()
        unpacked = gzip.decompress(gz_raw)
        if unpacked != raw:
            raise ValueError(f"{gz_path.name} decompressed payload does not match {path.name}")
        info["gz_file"] = gz_path.name
        info["gz_bytes"] = len(gz_raw)
        info["gz_sha256"] = sha256_hex(gz_raw)
    return info


def _repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def _read_png_dims(path: Path) -> Tuple[int, int]:
    with path.open("rb") as fh:
        head = fh.read(24)
    return struct.unpack(">II", head[16:24])


def _glb_projected_bounds(glb_bytes: bytes, k_lift: float = K_LIFT) -> Tuple[float, float, float, float]:
    """Compute exact rest-pose oblique projected bounds `(proj_w, proj_h, px_mid, py_mid)` under `k_lift`.

    Evaluates full node hierarchy transforms (ignoring `emitter`/`socket`/collapsed `< 1e-3` nodes)
    and seats `min_y == 0` matching C++ `ItemsRenderer3D` (`wy = -asset->bbox_min()[1] * sc`).
    """
    import numpy as np  # local import keeps module pure-stdlib safe
    try:
        from .gltf_writer import parse_glb
    except ImportError:
        from gltf_writer import parse_glb  # type: ignore

    doc, bin_chunk = parse_glb(glb_bytes)
    nodes = doc.get("nodes", [])
    n_nodes = len(nodes)
    local_mats = []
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
    for i, nd in enumerate(nodes):
        for ch in nd.get("children", []):
            parents[ch] = i
    world_mats: List[Optional[Any]] = [None] * n_nodes

    def _get_world(idx: int) -> Any:
        if world_mats[idx] is None:
            world_mats[idx] = local_mats[idx] if parents[idx] < 0 else (_get_world(parents[idx]) @ local_mats[idx])
        return world_mats[idx]

    pts_all = []
    for ni, nd in enumerate(nodes):
        if "mesh" not in nd:
            continue
        nname = str(nd.get("name", "")).lower()
        if "emitter" in nname or "socket" in nname:
            continue
        wmat = _get_world(ni)
        if float(np.linalg.norm(wmat[:3, :3])) < 1e-3:
            continue
        for prim in doc["meshes"][nd["mesh"]].get("primitives", []):
            acc = doc["accessors"][prim["attributes"]["POSITION"]]
            bv = doc["bufferViews"][acc["bufferView"]]
            off = int(bv.get("byteOffset", 0)) + int(acc.get("byteOffset", 0))
            cnt = int(acc["count"])
            arr = np.frombuffer(bin_chunk, dtype=np.float32, count=cnt * 3, offset=off).reshape(cnt, 3).astype(np.float64)
            pts_all.append(arr @ wmat[:3, :3].T + wmat[:3, 3][None, :])

    if not pts_all:
        return (1.0, 1.0, 0.0, 0.0)
    pts = np.vstack(pts_all)
    pts[:, 1] -= float(pts[:, 1].min())
    px = pts[:, 0]
    py = pts[:, 2] - float(k_lift) * pts[:, 1]
    px_min, px_max = float(px.min()), float(px.max())
    py_min, py_max = float(py.min()), float(py.max())
    return (
        max(0.08, px_max - px_min),
        max(0.08, py_max - py_min),
        0.5 * (px_min + px_max),
        0.5 * (py_min + py_max),
    )


def compute_item_metrics(
    t4_entries: Sequence[Mapping[str, Any]],
    item_specs: Sequence[Any],
    item_sizes: Mapping[str, Sequence[float]],
    sprites_dir: Optional[Path] = None,
    *,
    sprite_dims: Optional[Mapping[int, Tuple[int, int]]] = None,
    k_lift: float = K_LIFT,
    item_proj: Optional[Mapping[str, Sequence[float]]] = None,
) -> Dict[str, Any]:
    """Compute exact gameplay sprite footprint, center anchor, and 1:1 3D scale using `k_lift`."""
    try:
        from .sculpted_powerups import SCULPTED_POWERUP_METRICS
    except ImportError:
        from sculpted_powerups import SCULPTED_POWERUP_METRICS  # type: ignore

    t4_by_name = {str(e["name"]).lower(): e for e in t4_entries}
    png_dim_cache: Dict[int, Tuple[int, int]] = dict(sprite_dims) if sprite_dims is not None else {}

    def get_dims(sprite_idx: int) -> Tuple[int, int]:
        if sprite_idx not in png_dim_cache:
            if sprites_dir is None:
                raise KeyError(f"Missing sprite_dims entry for sprite index {sprite_idx}")
            png_dim_cache[sprite_idx] = _read_png_dims(sprites_dir / f"sprite_{sprite_idx:04d}.png")
        return png_dim_cache[sprite_idx]

    half_lift = 0.5 * float(k_lift)
    items_out: Dict[str, Dict[str, Any]] = {}
    for spec in sorted(item_specs, key=lambda s: s.id.lower()):
        item_id = spec.id
        low = item_id.lower()
        t4 = t4_by_name.get(low)
        if not t4 or not t4.get("subitems"):
            raise ValueError(f"Missing Table-4 animation entry for item {item_id!r} (chd_id={spec.chd_id})")
        sub = t4["subitems"][0]
        frames = sub.get("frames") or []
        if not frames:
            raise ValueError(f"Empty frame list in Table-4 entry for item {item_id!r}")

        min_x = min_y = 1e9
        max_x = max_y = -1e9
        for fr in frames:
            w, h = get_dims(int(fr["sprite_index"]))
            dx, dy = float(fr["dx"]), float(fr["dy"])
            min_x = min(min_x, dx)
            min_y = min(min_y, dy)
            max_x = max(max_x, dx + w)
            max_y = max(max_y, dy + h)
        px_w = max(4.0, max_x - min_x)
        px_h = max(4.0, max_y - min_y)
        w_tiles = px_w / TILE_PX
        h_tiles = px_h / TILE_PX

        bounds = sub.get("bounds") or {"left": 5, "top": 5, "right": 20, "bottom": 20}
        bw = float(bounds["right"]) - float(bounds["left"])

        is_canopy = low.startswith(("clover", "flower", "dflower"))
        is_bridge = low.startswith("bridge")
        is_anthill = low in ("greenhill", "redhill", "bluehill", "blackhill")

        sx, sy, sz = [max(0.08, float(v)) for v in item_sizes[item_id]]
        if item_proj is not None and item_id in item_proj:
            proj_w, proj_h, px_mid, py_mid = [float(v) for v in item_proj[item_id]]
            proj_w = max(0.08, proj_w)
            proj_h = max(0.08, proj_h)
        else:
            proj_w = sx
            proj_h = max(0.08, sz + float(k_lift) * sy)
            px_mid = 0.0
            py_mid = -half_lift * sy

        # 2D screen-tile box center relative to cell anchor `(col, row)`:
        # Block-1 canopy plants draw relative to cell center `(col+0.5, row+0.5)`;
        # Layer-2 static/food/grass/prop items draw relative to cell top-left `(col, row)`.
        cx_2d = (0.5 if is_canopy else 0.0) + 0.5 * (min_x + max_x) / TILE_PX
        cy_2d = (0.5 if is_canopy else 0.0) + 0.5 * (min_y + max_y) / TILE_PX

        if low in SCULPTED_POWERUP_METRICS:
            scale, ox, oz = SCULPTED_POWERUP_METRICS[low]
        elif is_anthill:
            # Canonical 4x4-tile anthill space: origin at (bx+2, by+2) = anchor (bx+1, by+1) + (1.0, 1.0),
            # 1.0 model unit = 4.0 tiles so main hole (bx+1, by+1), thief cap (bx+3, by+2), and east
            # fire-wall tiles (bx+4, by+1..3) line up 1:1 with the 1998 2D sprites under kLift.
            scale = 4.0
            ox = 1.0
            oz = 1.0
        elif is_bridge:
            # Ground-flush pond bridge stepping pads match exact 1998 sprite tile coverage.
            scale = min(w_tiles / proj_w, h_tiles / proj_h)
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale
        elif low == "grassmed2":
            # Vertical 2x4-tile hedge column on strict 4.0-tile Z stride (weaves seamlessly with zero gaps).
            scale = max(w_tiles / proj_w, (h_tiles * 1.06) / sz)
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale
        elif low == "grassmed1":
            # Horizontal 5x2-tile hedge wall on strict 5.0-tile X stride (weaves seamlessly with zero gaps).
            scale = max((w_tiles * 1.07) / proj_w, h_tiles / proj_h)
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale
        elif low.startswith("grass"):
            scale = 0.5 * (w_tiles / proj_w + h_tiles / proj_h)
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale
        elif is_canopy:
            # Authentic 1:1 1998 canopy footprint & stem/bloom screen alignment under exact 53-deg projection.
            scale = min(w_tiles / proj_w, h_tiles / proj_h)
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale
        elif low in ("leg1", "leg2"):
            scale = h_tiles / proj_h
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale
        elif low.startswith(("ivy", "leaf")) or bw >= 60.0:
            scale = min((w_tiles / proj_w) * 1.02, (h_tiles / proj_h) * 1.04)
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale
        else:
            scale_x = w_tiles / proj_w
            scale_h = h_tiles / proj_h
            scale = min(scale_x * 1.04, scale_h * 1.06) if (sx > 0.25 and sz > 0.25) else math.sqrt(scale_x * scale_h)
            ox = cx_2d - px_mid * scale
            oz = cy_2d - py_mid * scale

        items_out[low] = {
            "id": item_id,
            "chd_id": int(spec.chd_id),
            "category": str(spec.category),
            "ox": round(ox, 4),
            "oz": round(oz, 4),
            "scale": round(scale, 4),
            "w_tiles": round(w_tiles, 3),
            "h_tiles": round(h_tiles, 3),
            "size": [round(sx, 4), round(sy, 4), round(sz, 4)],
            "is_plant": bool(is_canopy or low.startswith(("grass", "ivy", "leaf", "plant"))),
            "is_bridge": is_bridge,
        }

    return {
        "schema_version": 1,
        "kLift": float(k_lift),
        "kLift_deg": K_LIFT_DEG,
        "tile_px": int(TILE_PX),
        "item_count": len(items_out),
        "items": items_out,
    }


def _load_metadata_entries(repo_root: Path) -> Tuple[List[Dict[str, Any]], Dict[int, Tuple[int, int]]]:
    """Load Table-4 animation bounds and Table-1 sprite dimensions from pixel-free `anim_meta.bin`."""
    meta_path = repo_root / "assets" / "metadata" / "anim_meta.bin"
    if meta_path.is_file():
        tools_dir = str(repo_root)
        if tools_dir not in sys.path:
            sys.path.insert(0, tools_dir)
        from tools.export_anim_meta import read_anim_meta

        meta = read_anim_meta(meta_path)
        sprite_dims = {int(s["id"]): (int(s["width"]), int(s["height"])) for s in meta["sprites"]}
        t4_entries: List[Dict[str, Any]] = []
        for anim in meta["animations"]:
            subs = []
            for sub in anim["subitems"]:
                subs.append(
                    {
                        "bounds": {
                            "left": int(sub["box_left"]),
                            "top": int(sub["box_top"]),
                            "right": int(sub["box_right"]),
                            "bottom": int(sub["box_bottom"]),
                        },
                        "frames": sub["frames"],
                    }
                )
            t4_entries.append({"id": int(anim["id"]), "name": str(anim["name"]), "subitems": subs})
        return t4_entries, sprite_dims
    raise FileNotFoundError(
        f"Missing standalone animation metadata: {meta_path} "
        "(generate with `python3 tools/export_anim_meta.py`)"
    )


def _build_terrain_entries(repo_root: Path) -> Dict[str, bytes]:
    """Assemble 100% original procedural 3D PBR `ground.png` + smooth biome `ground_masks.png`."""
    ground_path = repo_root / "assets" / "ui_3d" / "mapmaker_atlas_3d" / "ground.png"
    masks_path = repo_root / "assets" / "metadata" / "ground_masks.png"
    if not masks_path.is_file():
        raise FileNotFoundError(f"Missing standalone terrain biome masks: {masks_path}")
    if not ground_path.is_file():
        raise FileNotFoundError(f"Missing procedural 3D PBR ground atlas: {ground_path}")
    return {
        "ground.png": ground_path.read_bytes(),
        "ground_masks.png": masks_path.read_bytes(),
    }


def refresh_ant_manifest(manifest, entries):
    """Refresh per-LOD statistics and aggregate sizes after replacing pack payloads."""
    if __package__:
        from .gltf_writer import validate_glb
    else:
        from gltf_writer import validate_glb
    for lods in manifest["ants"].values():
        for model in lods.values():
            data = entries[model["file"]]
            info = validate_glb(data)
            model.update({k: info[k] for k in ("vertices", "triangles", "bbox_min", "bbox_max")})
            model.update(bytes=len(data), clips=len(info["animations"]), clip_names=list(info["animations"]))
    manifest["total_ant_clips"] = sum(lods["lod0"]["clips"] for lods in manifest["ants"].values())
    for kind in ("raw", "gz"):
        key = kind + "_bytes"
        size = sum(meta[key] for meta in manifest["packs"].values())
        manifest["totals"][key] = size
        manifest["totals"][kind + "_mib"] = round(size / 1048576, 4)


def build_game_packs(
    out_dir: Path,
    *,
    max_texture_size: int = DEFAULT_MAX_TEXTURE_SIZE,
    web: bool = False,
    verbose: bool = True,
) -> Dict[str, Any]:
    """Build all 4 deterministic `.pack` + `.pack.gz` archives and `manifest_3d.json`."""
    try:
        from .build_all import build_scene_for
        from .gltf_writer import scene_to_glb_bytes, validate_glb
        from .lod_profiles import lod_profile
        from .map_items import MAP_ITEM_SPECS, resolve_builder
        from .materials import TEAM_SLOT_DARK, TEAM_SLOT_FIXED, TEAM_SLOT_PRIMARY
        from .sculpted_powerups import SCULPTED_NO_SNAP_ITEM_IDS
    except ImportError:
        from build_all import build_scene_for  # type: ignore
        from gltf_writer import scene_to_glb_bytes, validate_glb  # type: ignore
        from lod_profiles import lod_profile  # type: ignore
        from map_items import MAP_ITEM_SPECS, resolve_builder  # type: ignore
        from materials import TEAM_SLOT_DARK, TEAM_SLOT_FIXED, TEAM_SLOT_PRIMARY  # type: ignore
        from sculpted_powerups import SCULPTED_NO_SNAP_ITEM_IDS  # type: ignore

    out_dir = Path(out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    repo_root = _repo_root()
    texture_registry: Dict[str, bytes] = {}
    ant_lod_map: Dict[str, str] = {"lod0": "lod1", "lod1": "web_ant"} if web else {"lod0": "lod0", "lod1": "lod1"}
    item_lod = "web_item" if web else "item_game"

    # 1. Build all 6 ant classes x (lod0, lod1) with external textures + team_slot metadata.
    ant_entries: Dict[str, bytes] = {}
    ant_manifest: Dict[str, Dict[str, Any]] = {}
    total_ant_clips = 0
    for cls in ANT_CLASSES:
        ant_manifest[cls] = {}
        for lod in ANT_LODS:
            scene = build_scene_for(cls, lod=ant_lod_map[lod])
            glb = scene_to_glb_bytes(
                scene,
                embed_textures=False,
                texture_registry=texture_registry,
                max_texture_size=max_texture_size,
                tag_team_slot=True,
                snap_float_precision=True,
            )
            info = validate_glb(glb, texture_registry=texture_registry)
            entry_name = f"ant_{cls}_{lod}.glb"
            ant_entries[entry_name] = glb
            ant_manifest[cls][lod] = {
                "file": entry_name,
                "triangles": int(info["triangles"]),
                "vertices": int(info["vertices"]),
                "clips": len(info["animations"]),
                "clip_names": list(info["animations"]),
                "bytes": len(glb),
                "bbox_min": info["bbox_min"],
                "bbox_max": info["bbox_max"],
            }
            if lod == "lod0":
                total_ant_clips += len(info["animations"])

    # 2. Build all 221 map items (including 5 bridges) under `item_game` (or `web_item`) LOD + `item_metrics.json`.
    item_entries: Dict[str, bytes] = {}
    item_sizes: Dict[str, List[float]] = {}
    item_proj: Dict[str, Tuple[float, float, float, float]] = {}
    with lod_profile(item_lod):
        for spec in MAP_ITEM_SPECS:
            scene = resolve_builder(spec)()
            glb = scene_to_glb_bytes(
                scene,
                embed_textures=False,
                texture_registry=texture_registry,
                max_texture_size=max_texture_size,
                tag_team_slot=True,
                snap_float_precision=(spec.id.lower() not in SCULPTED_NO_SNAP_ITEM_IDS),
            )
            info = validate_glb(glb, texture_registry=texture_registry)
            item_entries[f"{spec.id}.glb"] = glb
            item_sizes[spec.id] = [float(v) for v in info["dimensions"]]
            item_proj[spec.id] = _glb_projected_bounds(glb, k_lift=K_LIFT)

    t4_entries, sprite_dims = _load_metadata_entries(repo_root)
    metrics_doc = compute_item_metrics(
        t4_entries,
        MAP_ITEM_SPECS,
        item_sizes,
        sprites_dir=None,
        sprite_dims=sprite_dims,
        k_lift=K_LIFT,
        item_proj=item_proj,
    )
    item_entries["item_metrics.json"] = (
        json.dumps(metrics_doc, sort_keys=True, separators=(",", ":")).encode("utf-8") + b"\n"
    )

    # 3. Build deterministic terrain pack (100% procedural PBR `ground.png` + `ground_masks.png`).
    terrain_entries = _build_terrain_entries(repo_root)

    # 4. Write all 4 packs + deterministic .pack.gz companions.
    pack_payloads: List[Tuple[str, Dict[str, bytes]]] = [
        ("textures_3d", texture_registry),
        ("ants_3d", ant_entries),
        ("items_3d", item_entries),
        ("terrain_3d", terrain_entries),
    ]
    packs_meta: Dict[str, Dict[str, Any]] = {}
    total_raw = 0
    total_gz = 0
    for pack_name, entries in pack_payloads:
        meta = write_pack(out_dir / f"{pack_name}.pack", entries, write_gz=True)
        packs_meta[pack_name] = meta
        total_raw += int(meta["raw_bytes"])
        total_gz += int(meta["gz_bytes"])
        if verbose:
            print(
                f"  {pack_name:12s}: {meta['entry_count']:3d} entries | "
                f"raw={meta['raw_bytes'] / 1048576:.2f} MiB | "
                f"gz={meta['gz_bytes'] / 1048576:.2f} MiB | sha256={meta['sha256'][:12]}..."
            )

    manifest: Dict[str, Any] = {
        "pack_format": PACK_MAGIC.decode("ascii"),
        "pack_version": PACK_VERSION,
        "kLift": K_LIFT,
        "kLift_deg": K_LIFT_DEG,
        "max_texture_size": int(max_texture_size),
        "item_count": len(MAP_ITEM_SPECS),
        "ant_classes": list(ANT_CLASSES),
        "ant_lods": list(ANT_LODS),
        "total_ant_clips": total_ant_clips,
        "texture_png_count": len(texture_registry),
        "team_slot_map": {
            "fixed": TEAM_SLOT_FIXED,
            "chitin_team": TEAM_SLOT_PRIMARY,
            "chitin_dark": TEAM_SLOT_DARK,
            "weather_team_patch": TEAM_SLOT_PRIMARY,
        },
        "ants": ant_manifest,
        "packs": packs_meta,
        "totals": {
            "raw_bytes": total_raw,
            "gz_bytes": total_gz,
            "raw_mib": round(total_raw / 1048576.0, 4),
            "gz_mib": round(total_gz / 1048576.0, 4),
            "budget_gz_mib": round(PACK_GZ_BUDGET_BYTES / 1048576.0, 2),
        },
    }
    manifest_path = out_dir / "manifest_3d.json"
    manifest_bytes = json.dumps(manifest, indent=2, sort_keys=True).encode("utf-8") + b"\n"
    manifest_path.write_bytes(manifest_bytes)
    if verbose:
        print(
            f"TOTAL: raw={total_raw / 1048576:.2f} MiB | "
            f"gz={total_gz / 1048576:.2f} MiB (budget <= {PACK_GZ_BUDGET_BYTES / 1048576:.1f} MiB)"
        )
    if total_gz > PACK_GZ_BUDGET_BYTES:
        raise RuntimeError(
            f"Total .pack.gz size {total_gz:,} bytes ({total_gz / 1048576:.2f} MiB) "
            f"exceeds budget {PACK_GZ_BUDGET_BYTES:,} bytes ({PACK_GZ_BUDGET_BYTES / 1048576:.1f} MiB)"
        )
    return manifest


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Build deterministic ANTS3DPK v1 game packs")
    ap.add_argument(
        "--out",
        default=str(_repo_root() / "assets" / "models_3d"),
        help="Output directory (default: <repo>/assets/models_3d)",
    )
    ap.add_argument(
        "--max-texture-size",
        type=int,
        default=DEFAULT_MAX_TEXTURE_SIZE,
        help="Max shared PBR texture dimension in px (default: 256)",
    )
    ap.add_argument(
        "--web",
        action="store_true",
        help="Build low-poly Web packs (lod0=lod1, lod1=web_ant, items=web_item)",
    )
    ap.add_argument("--quiet", action="store_true", help="Suppress progress summary")
    ap.add_argument("--studio-exports", type=Path, help="Repack from native studio GLBs after building the base packs")
    args = ap.parse_args(argv)
    if args.studio_exports is not None:
        if args.web:
            ap.error("--studio-exports requires desktop base packs")
        if __package__:
            from . import repack_hyperreal_pack
        else:
            import repack_hyperreal_pack
        with tempfile.TemporaryDirectory() as base:
            build_game_packs(Path(base), max_texture_size=args.max_texture_size, verbose=not args.quiet)
            return repack_hyperreal_pack.main([
                "--src-pack", base, "--exports", str(args.studio_exports), "--out", args.out,
            ])
    build_game_packs(
        Path(args.out),
        max_texture_size=args.max_texture_size,
        web=args.web,
        verbose=not args.quiet,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
