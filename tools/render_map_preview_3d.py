#!/usr/bin/env python3
"""Fast pure-CPU 3D map preview renderer using our procedural 3D Map Maker atlas.

Renders any Ants `.LVL` (Version 8 Classic or Version 9 Extended) into a crisp
square PNG (or WebP) using exclusively the 100% original 3D graphics in
`assets/ui_3d/mapmaker_atlas_3d/{atlas.json, ground.png, objects.png}` — zero
1998 sprite reuse, zero GPU, zero Blender!

Modes:
  Single-map CLI:
    python3 tools/render_map_preview_3d.py --map Original-Ants/Maps/TREASURE.LVL \\
        --out assets/ui_3d/map_previews_3d/preview_treasure.png --size 320

  Persistent JSON-line worker (loads atlas ONCE into memory, ~15-30 ms per map):
    python3 tools/render_map_preview_3d.py --worker
    stdin:  {"id": 1, "map": "/path/to/map.lvl", "out": "/path/to/out.png", "size": 320}
    stdout: {"id": 1, "ok": true, "out": "...", "width": 320, "height": 320, "render_ms": 18.2}
"""
from __future__ import annotations

import argparse
from collections import OrderedDict
import json
import os
import struct
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

try:
    import resource as _resource
except ImportError:  # POSIX-only resource limits (absent on Windows)
    _resource = None  # type: ignore[assignment]

import numpy as np
from PIL import Image, ImageDraw

TOOLS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOLS_DIR.parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import library_guard  # noqa: E402

DEFAULT_ATLAS_DIR = REPO_ROOT / "assets" / "ui_3d" / "mapmaker_atlas_3d"
BASE_CELL = 32
EMPTY2 = 0x7FFE
MAX_CELLS = 4_194_304
MAX_MAP_BYTES = 8 * 1024 * 1024

TEAM_OF_MARKER: Dict[int, str] = {
    152: "black",
    153: "blue",
    154: "green",
    155: "red",
}
PLANT_TILES = frozenset({404, 405, 406, 407, 408, 410, 411, 412, 413, 414, 415, 416, 420, 421})
ANT_TYPE_TO_POWERUP: Dict[int, int] = {1: 64, 2: 66, 3: 63, 4: 62, 5: 65}
TEAM_RING_RGB: Dict[str, Tuple[int, int, int]] = {
    "green": (44, 176, 74),
    "red": (224, 58, 52),
    "blue": (52, 132, 240),
    "black": (34, 38, 46),
}
CANVAS_BG_RGB = (16, 25, 22)


def _ant_face(row: int, col: int) -> int:
    """Deterministic start-ant facing (1..7: NE, E, SE, S, SW, W, NW) matching mapmaker_sprites.js."""
    x = (row * 65536 + col + 1) & 0xFFFFFFFF
    x = ((x ^ (x >> 16)) * 0x45D9F3B) & 0xFFFFFFFF
    x = ((x ^ (x >> 16)) * 0x45D9F3B) & 0xFFFFFFFF
    return ((x ^ (x >> 16)) % 7) + 1


def _by_id(tile_id: int) -> bool:
    """Tiles drawn by ID regardless of map dictionary text (matching mapmaker_tiles.js)."""
    return (
        (62 <= tile_id <= 66)
        or (129 <= tile_id <= 132)
        or tile_id == 134
        or (245 <= tile_id <= 248)
        or (34 <= tile_id <= 38)
    )


def parse_lvl_bytes(data: bytes) -> Dict[str, Any]:
    """Parse Version 8 (Classic) or Version 9 (Extended) `.LVL` bytes in pure Python + numpy."""
    nbytes = len(data)
    if nbytes < 46:
        raise ValueError("LVL file is too short")
    if nbytes > MAX_MAP_BYTES:
        raise ValueError(f"LVL file exceeds maximum supported size ({nbytes} bytes)")

    version = struct.unpack_from("<I", data, 0)[0]
    if version == 8:
        at = 40
    elif version == 9:
        if nbytes < 20:
            raise ValueError("Version 9 LVL header is truncated")
        desc_len = struct.unpack_from("<H", data, 16)[0]
        at = 18 + desc_len
    else:
        raise ValueError(f"Unsupported LVL version: {version}")

    if at + 2 > nbytes:
        raise ValueError("LVL file truncated before tile dictionary")
    dict_count = struct.unpack_from("<H", data, at)[0] + 1
    at += 2
    dict_end = at + 11 * dict_count
    if dict_end + 8 > nbytes:
        raise ValueError("LVL file truncated inside tile dictionary or grid header")

    dict_names: List[str] = []
    for i in range(dict_count):
        raw = data[at + 11 * i : at + 11 * (i + 1)]
        nul = raw.find(b"\x00")
        if nul >= 0:
            raw = raw[:nul]
        dict_names.append(raw.decode("latin-1"))

    rows, cols = struct.unpack_from("<II", data, dict_end)
    if version == 8:
        rows &= 0xFFFF
        cols &= 0xFFFF
    cells = rows * cols
    if rows < 1 or cols < 1 or cells > MAX_CELLS:
        raise ValueError(f"Invalid LVL grid dimensions: {cols}x{rows}")

    layer1_off = dict_end + 8
    layer2_off = layer1_off + 6 * cells
    blocks_off = layer2_off + 6 * cells
    if blocks_off > nbytes:
        raise ValueError("LVL file truncated inside cell layers")

    l1 = np.frombuffer(data, dtype="<u2", count=3 * cells, offset=layer1_off).reshape((rows, cols, 3))
    l2 = np.frombuffer(data, dtype="<u2", count=3 * cells, offset=layer2_off).reshape((rows, cols, 3))

    markers: List[Tuple[int, int, str, int]] = []
    plants: List[Tuple[int, int, int]] = []
    food: Dict[Tuple[int, int], int] = {}
    default_type = EMPTY2

    pos = blocks_off
    block1_ok = False
    if pos + 2 <= nbytes:
        n1 = struct.unpack_from("<H", data, pos)[0]
        pos += 2
        if pos + 6 * n1 <= nbytes:
            block1_ok = True
            for _ in range(n1):
                raw_id, r, c = struct.unpack_from("<HHH", data, pos)
                pos += 6
                raw_type = raw_id >> 12
                base_id = (raw_id & 0x0FFF) if (version == 9 and raw_type <= 5) else raw_id
                team = TEAM_OF_MARKER.get(base_id)
                if team is not None:
                    ant_type = raw_type if (version == 9 and 0 < raw_type <= 5) else 0
                    markers.append((r, c, team, ant_type))
                elif raw_id in PLANT_TILES:
                    plants.append((raw_id, r, c))

    block2_ok = False
    if block1_ok and pos + 2 <= nbytes:
        n2 = struct.unpack_from("<H", data, pos)[0]
        pos += 2
        block2_ok = True
        for _ in range(n2):
            if pos + 10 > nbytes:
                block2_ok = False
                break
            fr, fc, units, _pts, stages = struct.unpack_from("<HHHHH", data, pos)
            if stages == 0 or pos + 10 + 4 * stages > nbytes:
                block2_ok = False
                break
            stage_pos = pos + 10
            for _ in range(stages):
                thresh, stage_tile = struct.unpack_from("<HH", data, stage_pos)
                stage_pos += 4
                if units <= thresh:
                    food[(fr, fc)] = stage_tile
            pos = stage_pos

    if block2_ok and pos + 4 <= nbytes:
        default_type = struct.unpack_from("<H", data, pos + 2)[0]

    return {
        "version": version,
        "rows": rows,
        "cols": cols,
        "dict_names": dict_names,
        "l1_ids": l1[:, :, 0],
        "l2_ids": l2[:, :, 0],
        "l2_flags": l2[:, :, 1],
        "markers": markers,
        "plants": plants,
        "food": food,
        "default_type": default_type,
    }


def _alpha_composite_clipped(dst: Image.Image, src: Image.Image, dx: int, dy: int) -> None:
    """Alpha-composite `src` onto `dst` at `(dx, dy)` while safely clipping negative/edge overhangs."""
    dw, dh = dst.size
    sw, sh = src.size
    if dx >= dw or dy >= dh or dx + sw <= 0 or dy + sh <= 0:
        return
    sx0 = -dx if dx < 0 else 0
    sy0 = -dy if dy < 0 else 0
    sx1 = min(sw, dw - dx)
    sy1 = min(sh, dh - dy)
    if sx1 <= sx0 or sy1 <= sy0:
        return
    dst_x = dx if dx >= 0 else 0
    dst_y = dy if dy >= 0 else 0
    if sx0 == 0 and sy0 == 0 and sx1 == sw and sy1 == sh:
        dst.alpha_composite(src, (dst_x, dst_y))
    else:
        dst.alpha_composite(src.crop((sx0, sy0, sx1, sy1)), (dst_x, dst_y))


def _make_letterbox_backdrop(size: int) -> Image.Image:
    """Subtle dark slate-forest backdrop for non-square maps (zero harsh pure-black clipping)."""
    y = np.linspace(0.0, 1.0, size, dtype=np.float32)[:, None]
    x = np.linspace(-1.0, 1.0, size, dtype=np.float32)[None, :]
    radial = np.clip(1.0 - 0.28 * (x * x + (2.0 * y - 1.0) ** 2), 0.72, 1.0)
    r = (18.0 + 7.0 * (1.0 - y)) * radial
    g = (27.0 + 9.0 * (1.0 - y)) * radial
    b = (23.0 + 7.0 * (1.0 - y)) * radial
    rgb = np.stack([r, g, b], axis=2)
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8), mode="RGB")


class Atlas3DPreviewRenderer:
    """Holds `mapmaker_atlas_3d` in memory once and renders arbitrary `.LVL` maps rapidly."""

    def __init__(self, atlas_dir: Path = DEFAULT_ATLAS_DIR, *, max_sprite_cache: int = 768) -> None:
        self.atlas_dir = Path(atlas_dir).resolve()
        index_path = self.atlas_dir / "atlas.json"
        if not index_path.is_file():
            raise FileNotFoundError(f"3D map atlas index not found: {index_path}")

        self.index: Dict[str, Any] = json.loads(index_path.read_text(encoding="utf-8"))
        if int(self.index.get("v", 0)) != 1:
            raise ValueError(f"Unsupported atlas version in {index_path}")

        self.scale = max(1, int(self.index.get("scale", 1)))
        ground_meta = self.index["ground"]
        self.g_first = int(ground_meta["first"])
        self.g_count = int(ground_meta["count"])
        self.g_cols = int(ground_meta["columns"])
        self.g_cell = BASE_CELL * self.scale

        self.ground_img = Image.open(self.atlas_dir / ground_meta["png"]).convert("RGB")
        self.objects_img = Image.open(self.atlas_dir / self.index["objects"]["png"]).convert("RGBA")

        # Pre-extract 64x64 ground tiles into compact RGB images for fast per-size scaling
        self._ground_tiles_src: List[Image.Image] = []
        for k in range(self.g_count):
            sx = (k % self.g_cols) * self.g_cell
            sy = (k // self.g_cols) * self.g_cell
            self._ground_tiles_src.append(self.ground_img.crop((sx, sy, sx + self.g_cell, sy + self.g_cell)))

        # Animation lookup tables matching mapmaker_tiles.js
        names: List[str] = list(self.index["names"])
        self.anim_names = names
        self.anim_names_lower = [n.lower() for n in names]
        self.anim_exact: Dict[str, int] = {}
        self.anim_lower: Dict[str, int] = {}
        for i, nm in enumerate(names):
            self.anim_exact[nm] = i
            low = nm.lower()
            if low not in self.anim_lower:
                self.anim_lower[low] = i

        self.items: Dict[int, Tuple[int, int, int, int, int, int]] = {
            int(k): (int(v[0]), int(v[1]), int(v[2]), int(v[3]), int(v[4]), int(v[5]))
            for k, v in self.index["objects"]["items"].items()
        }
        self.ant_default_id = int(self.index["ant"])
        self.ants_pos: Dict[str, Tuple[int, int]] = {
            t: (int(xy[0]), int(xy[1])) for t, xy in self.index["ants"].items()
        }
        self.ant_types: Dict[int, Dict[str, Any]] = {}
        for k, entry in self.index["antTypes"].items():
            self.ant_types[int(k)] = {
                "id": int(entry["id"]),
                "teams": {t: (int(entry[t][0]), int(entry[t][1])) for t in ("black", "blue", "red", "green")},
            }
        self.faces: Dict[int, Tuple[int, int, int]] = {
            int(k): (int(v[0]), int(v[1]), int(v[2])) for k, v in self.index["faces"].items()
        }
        self.ant_faces: Dict[int, Dict[str, Tuple[int, int]]] = {
            int(k): {t: (int(v[t][0]), int(v[t][1])) for t in ("black", "blue", "red", "green")}
            for k, v in self.index["antFaces"].items()
        }

        # Bounded caches so worker RAM stays tiny while repeated renders stay ultra-fast
        self._ground_tile_cache: OrderedDict[Tuple[int, int], np.ndarray] = OrderedDict()
        self._sprite_cache: OrderedDict[Tuple[Any, ...], Image.Image] = OrderedDict()
        self._backdrop_cache: Dict[int, Image.Image] = {}
        self._max_sprite_cache = max(128, int(max_sprite_cache))
        self._max_ground_cache = 2048

    def _build_dict_table(self, dict_names: List[str]) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
        n = len(dict_names)
        anim = np.full(n, -1, dtype=np.int32)
        blank = np.zeros(n, dtype=np.bool_)
        pu = np.zeros(n, dtype=np.bool_)
        n_anim = len(self.anim_names_lower)

        for i, name in enumerate(dict_names):
            is_blank = (name == "" or name == ".")
            low = name.lower()
            blank[i] = is_blank
            pu[i] = low.startswith("pu")
            if is_blank or (152 <= i <= 155):
                anim[i] = -1
            elif i < n_anim and self.anim_names_lower[i] == low:
                anim[i] = i
            else:
                hit = self.anim_exact.get(name)
                if hit is None:
                    hit = self.anim_lower.get(low, -1)
                anim[i] = hit
        return anim, blank, pu

    def _get_ground_tile_arr(self, k: int, cell_px: int) -> np.ndarray:
        key = (k, cell_px)
        arr = self._ground_tile_cache.get(key)
        if arr is not None:
            self._ground_tile_cache.move_to_end(key)
            return arr
        src = self._ground_tiles_src[k]
        if cell_px == self.g_cell:
            resized = src
        else:
            resized = src.resize((cell_px, cell_px), Image.Resampling.LANCZOS)
        arr = np.asarray(resized, dtype=np.uint8)
        self._ground_tile_cache[key] = arr
        if len(self._ground_tile_cache) > self._max_ground_cache:
            self._ground_tile_cache.popitem(last=False)
        return arr

    def _get_sprite(self, sx: int, sy: int, sw: int, sh: int, iw: int, ih: int, flip_x: bool = False) -> Image.Image:
        key = (sx, sy, sw, sh, iw, ih, flip_x)
        img = self._sprite_cache.get(key)
        if img is not None:
            self._sprite_cache.move_to_end(key)
            return img
        crop = self.objects_img.crop((sx, sy, sx + sw, sy + sh))
        if iw != sw or ih != sh:
            crop = crop.resize((iw, ih), Image.Resampling.LANCZOS)
        if flip_x:
            crop = crop.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        self._sprite_cache[key] = crop
        if len(self._sprite_cache) > self._max_sprite_cache:
            self._sprite_cache.popitem(last=False)
        return crop

    def _object_anim_for_id(
        self,
        tile_id: int,
        anim_arr: np.ndarray,
        blank_arr: np.ndarray,
        pu_arr: np.ndarray,
    ) -> int:
        if _by_id(tile_id):
            return tile_id
        if tile_id >= len(anim_arr) or blank_arr[tile_id] or pu_arr[tile_id]:
            return -1
        return int(anim_arr[tile_id])

    def _stage_anim_for_id(self, tile_id: int, anim_arr: np.ndarray) -> int:
        a = int(anim_arr[tile_id]) if tile_id < len(anim_arr) else -1
        if a >= 0:
            return a
        return tile_id if tile_id < len(self.anim_names) else -1

    def render_image(self, lvl_path: Path, *, size: int = 320) -> Tuple[Image.Image, Dict[str, int]]:
        """Render `lvl_path` into a square `(size, size)` RGB PIL Image."""
        size = max(32, min(2048, int(size)))
        raw_bytes = Path(lvl_path).read_bytes()
        parsed = parse_lvl_bytes(raw_bytes)

        rows: int = parsed["rows"]
        cols: int = parsed["cols"]
        l1_ids: np.ndarray = parsed["l1_ids"]
        l2_ids: np.ndarray = parsed["l2_ids"]
        l2_flags: np.ndarray = parsed["l2_flags"]
        anim_arr, blank_arr, pu_arr = self._build_dict_table(parsed["dict_names"])
        dict_len = len(anim_arr)

        # Choose 2x supersampled working cell size for razor-sharp LANCZOS downsampling
        max_dim = max(rows, cols)
        target_work = size * 2
        cell_px = max(2, min(48, int(round(target_work / float(max_dim)))))
        work_w = cols * cell_px
        work_h = rows * cell_px

        # 1. Layer 1 ground composition via vectorized numpy tile-bank indexing
        l1_anim = np.where(l1_ids < dict_len, anim_arr[np.minimum(l1_ids, max(0, dict_len - 1))], -1)
        g_idx = l1_anim - self.g_first
        in_ground = (g_idx >= 0) & (g_idx < self.g_count)
        unique_k = np.unique(g_idx[in_ground])

        # Build compact local bank for only the ground tiles used in this map (+ slot 0 = bg)
        bank = np.empty((len(unique_k) + 1, cell_px, cell_px, 3), dtype=np.uint8)
        bank[0] = CANVAS_BG_RGB
        remap = np.zeros(self.g_count, dtype=np.int32)
        for slot, k_val in enumerate(unique_k, start=1):
            k_int = int(k_val)
            bank[slot] = self._get_ground_tile_arr(k_int, cell_px)
            remap[k_int] = slot

        bank_grid = np.where(in_ground, remap[np.clip(g_idx, 0, self.g_count - 1)], 0)
        ground_rgb = bank[bank_grid].transpose(0, 2, 1, 3, 4).reshape((work_h, work_w, 3))

        # Assemble RGBA canvas with opaque ground
        rgba = np.empty((work_h, work_w, 4), dtype=np.uint8)
        rgba[:, :, :3] = ground_rgb
        rgba[:, :, 3] = 255
        canvas = Image.fromarray(rgba, mode="RGBA")

        ratio = cell_px / float(self.g_cell)

        def paste_item(anim_id: int, col_f: float, row_f: float) -> None:
            it = self.items.get(anim_id)
            if it is None:
                return
            sx, sy, sw, sh, ox, oy = it
            iw = max(1, int(round(sw * ratio)))
            ih = max(1, int(round(sh * ratio)))
            dx = int(round(col_f * cell_px + ox * ratio))
            dy = int(round(row_f * cell_px + oy * ratio))
            sprite = self._get_sprite(sx, sy, sw, sh, iw, ih)
            _alpha_composite_clipped(canvas, sprite, dx, dy)

        # Handle any non-ground Layer 1 tiles that resolve to an object item
        non_ground_obj = (~in_ground) & (l1_anim >= 0)
        if np.any(non_ground_obj):
            ng_rows, ng_cols = np.nonzero(non_ground_obj)
            for r_i, c_i in zip(ng_rows.tolist(), ng_cols.tolist()):
                paste_item(int(l1_anim[r_i, c_i]), float(c_i), float(r_i))

        # 2. Layer 2 anchored objects + Block-2 food stages in row-major order
        food_map: Dict[Tuple[int, int], int] = parsed["food"]
        anchored_mask = (l2_ids != EMPTY2) & ((l2_flags & 1) != 0)
        obj_coords: List[Tuple[int, int, int]] = []

        if np.any(anchored_mask):
            ar_list, ac_list = np.nonzero(anchored_mask)
            for r_i, c_i in zip(ar_list.tolist(), ac_list.tolist()):
                tid = int(l2_ids[r_i, c_i])
                aid = self._object_anim_for_id(tid, anim_arr, blank_arr, pu_arr)
                if aid >= 0:
                    obj_coords.append((r_i, c_i, aid))

        for (fr, fc), ftile in food_map.items():
            if 0 <= fr < rows and 0 <= fc < cols and int(l2_ids[fr, fc]) == EMPTY2 and ftile:
                aid = self._stage_anim_for_id(int(ftile), anim_arr)
                if aid >= 0:
                    obj_coords.append((fr, fc, aid))

        # Strict row-major painter's order (north-to-south, west-to-east)
        obj_coords.sort(key=lambda t: (t[0], t[1]))
        for r_i, c_i, aid in obj_coords:
            paste_item(aid, float(c_i), float(r_i))

        # Block-1 canopy plants (centered on cell, sorted north-to-south)
        plants_valid = [(r_p, c_p, pid) for (pid, r_p, c_p) in parsed["plants"] if 0 <= r_p < rows and 0 <= c_p < cols]
        plants_valid.sort(key=lambda t: (t[0], t[1]))
        for r_p, c_p, pid in plants_valid:
            paste_item(pid, float(c_p) + 0.5, float(r_p) + 0.5)

        # 3. Starting ants (Block-1 markers with Block-3 defaultType / V9 antType)
        markers_valid = [
            (r_m, c_m, team, atype)
            for (r_m, c_m, team, atype) in parsed["markers"]
            if 0 <= r_m < rows and 0 <= c_m < cols
        ]
        if markers_valid:
            markers_valid.sort(key=lambda t: (t[0], t[1]))
            draw = ImageDraw.Draw(canvas, "RGBA")
            k1 = cell_px / float(BASE_CELL)
            def_spec = self.ant_types.get(int(parsed["default_type"]))
            ring_w = max(1, int(round(2.2 * k1)))

            for r_m, c_m, team, atype in markers_valid:
                cx = (c_m + 0.5) * cell_px
                ay = (r_m + 0.5) * cell_px
                cy = ay + 11.0 * k1
                rx = max(1.5, 12.0 * k1)
                ry = max(1.0, 5.5 * k1)
                rgb = TEAM_RING_RGB.get(team, (200, 200, 200))
                box = (cx - rx, cy - ry, cx + rx, cy + ry)
                draw.ellipse(box, fill=rgb + (72,))
                if team == "black":
                    draw.ellipse(box, outline=(244, 236, 226, 235), width=ring_w + 1)
                draw.ellipse(box, outline=rgb + (245,), width=ring_w)

                pu_id = ANT_TYPE_TO_POWERUP.get(atype, 0) if atype else 0
                m_spec = self.ant_types.get(pu_id) if pu_id else None
                active_spec = m_spec or def_spec
                sid = active_spec["id"] if active_spec else self.ant_default_id

                d = _ant_face(r_m, c_m)
                b = 8 - d if d > 4 else d
                face_tuple = self.faces.get(sid)
                fid = 0 if (b == 4 or face_tuple is None) else face_tuple[b - 1]
                fit = self.items.get(fid if fid else sid)
                if fit is None:
                    continue
                if fid and fid in self.ant_faces:
                    src_xy = self.ant_faces[fid][team]
                elif active_spec is not None:
                    src_xy = active_spec["teams"][team]
                else:
                    src_xy = self.ants_pos[team]

                iw = max(1, int(round(fit[2] * ratio)))
                ih = max(1, int(round(fit[3] * ratio)))
                flip_x = d > 4 and fid != 0
                ant_sprite = self._get_sprite(src_xy[0], src_xy[1], fit[2], fit[3], iw, ih, flip_x=flip_x)
                if flip_x:
                    dx = int(round(cx + (self.scale - fit[4]) * ratio)) - iw
                else:
                    dx = int(round(cx + fit[4] * ratio))
                dy = int(round(ay + fit[5] * ratio))
                _alpha_composite_clipped(canvas, ant_sprite, dx, dy)

        # 4. Crisp LANCZOS downsample to square (size, size) preserving aspect ratio
        rgb_canvas = canvas.convert("RGB")
        if work_w == work_h:
            final_img = rgb_canvas.resize((size, size), Image.Resampling.LANCZOS)
        else:
            backdrop = self._backdrop_cache.get(size)
            if backdrop is None:
                backdrop = _make_letterbox_backdrop(size)
                self._backdrop_cache[size] = backdrop
            final_img = backdrop.copy()
            pad = max(4, size // 40)
            avail = max(16, size - 2 * pad)
            fit_scale = min(avail / float(work_w), avail / float(work_h))
            fit_w = max(1, min(avail, int(round(work_w * fit_scale))))
            fit_h = max(1, min(avail, int(round(work_h * fit_scale))))
            scaled = rgb_canvas.resize((fit_w, fit_h), Image.Resampling.LANCZOS)
            ox = (size - fit_w) // 2
            oy = (size - fit_h) // 2

            # Subtle clean drop shadow & 1px crisp highlight frame around non-square map
            overlay = Image.new("RGBA", (size, size), (0, 0, 0, 0))
            odraw = ImageDraw.Draw(overlay, "RGBA")
            odraw.rectangle(
                (max(0, ox - 1), max(0, oy - 1), min(size - 1, ox + fit_w + 2), min(size - 1, oy + fit_h + 2)),
                fill=(6, 10, 9, 130),
            )
            final_rgba = Image.alpha_composite(final_img.convert("RGBA"), overlay)
            final_rgba.paste(scaled, (ox, oy))
            fdraw = ImageDraw.Draw(final_rgba, "RGBA")
            fdraw.rectangle(
                (max(0, ox - 1), max(0, oy - 1), min(size - 1, ox + fit_w), min(size - 1, oy + fit_h)),
                outline=(170, 192, 180, 52),
                width=1,
            )
            final_img = final_rgba.convert("RGB")

        return final_img, {"map_cols": cols, "map_rows": rows, "width": size, "height": size}

    def render_to_file(
        self,
        lvl_path: Path,
        out_path: Path,
        *,
        size: int = 320,
        optimize: bool = False,
    ) -> Dict[str, Any]:
        """Render `lvl_path` and atomically write to `out_path` (`out.tmp.<pid>` -> `os.replace`)."""
        t0 = time.perf_counter()
        lvl_p = Path(lvl_path).resolve()
        out_p = Path(out_path).resolve()

        # Library guard: strictly forbid writing into Original-Ants/ or Community-Maps/ or over input
        library_guard.require_writable(str(out_p), inputs=[str(lvl_p)])

        img, meta = self.render_image(lvl_p, size=size)
        out_p.parent.mkdir(parents=True, exist_ok=True)
        tmp_p = out_p.with_name(f"{out_p.name}.tmp.{os.getpid()}")

        ext = out_p.suffix.lower()
        try:
            if ext == ".webp":
                img.save(tmp_p, format="WEBP", quality=88, method=6 if optimize else 4)
            else:
                if optimize:
                    img.save(tmp_p, format="PNG", optimize=True, compress_level=9)
                else:
                    # Fast zlib level 3 keeps on-demand server renders well under 30 ms
                    img.save(tmp_p, format="PNG", compress_level=3)
            os.replace(tmp_p, out_p)
        except Exception:
            try:
                if tmp_p.exists():
                    tmp_p.unlink()
            except OSError:
                pass
            raise

        elapsed_ms = round((time.perf_counter() - t0) * 1000.0, 2)
        return {
            "ok": True,
            "out": str(out_p),
            "width": meta["width"],
            "height": meta["height"],
            "map_cols": meta["map_cols"],
            "map_rows": meta["map_rows"],
            "bytes": out_p.stat().st_size,
            "render_ms": elapsed_ms,
        }


def run_worker(atlas_dir: Path, default_size: int = 320) -> int:
    """Persistent stdin/stdout JSON-line worker mode (loads atlas once, serves many maps)."""
    t0 = time.perf_counter()
    renderer = Atlas3DPreviewRenderer(atlas_dir)
    load_ms = round((time.perf_counter() - t0) * 1000.0, 2)
    sys.stdout.write(json.dumps({"ready": True, "atlas": str(renderer.atlas_dir), "load_ms": load_ms}) + "\n")
    sys.stdout.flush()

    for raw_line in sys.stdin:
        line = raw_line.strip()
        if not line:
            continue
        req_id: Any = None
        try:
            req = json.loads(line)
            if not isinstance(req, dict):
                raise ValueError("Request must be a JSON object")
            req_id = req.get("id")
            cmd = req.get("cmd")
            if cmd == "quit":
                sys.stdout.write(json.dumps({"id": req_id, "ok": True, "quit": True}) + "\n")
                sys.stdout.flush()
                return 0
            if cmd == "ping":
                sys.stdout.write(json.dumps({"id": req_id, "ok": True, "pong": True}) + "\n")
                sys.stdout.flush()
                continue

            map_path = req.get("map")
            out_path = req.get("out")
            size = int(req.get("size", default_size))
            optimize = bool(req.get("optimize", False))
            if not isinstance(map_path, str) or not map_path:
                raise ValueError("Missing 'map' path")
            if not isinstance(out_path, str) or not out_path:
                raise ValueError("Missing 'out' path")

            res = renderer.render_to_file(Path(map_path), Path(out_path), size=size, optimize=optimize)
            res["id"] = req_id
            sys.stdout.write(json.dumps(res) + "\n")
            sys.stdout.flush()
        except Exception as err:
            err_payload = {"id": req_id, "ok": False, "error": f"{err.__class__.__name__}: {err}"}
            sys.stdout.write(json.dumps(err_payload) + "\n")
            sys.stdout.flush()
    return 0


def run_batch(
    maps_dir: Path,
    out_dir: Path,
    atlas_dir: Path,
    *,
    size: int = 300,
    formats: Tuple[str, ...] = ("webp",),
    optimize: bool = False,
) -> int:
    """Batch-render all .lvl/.LVL files in `maps_dir` into `out_dir` using one loaded 3D atlas."""
    library_guard.require_writable(str(out_dir / "probe.webp"))
    out_dir.mkdir(parents=True, exist_ok=True)
    lvl_files = sorted(
        p for p in Path(maps_dir).iterdir() if p.is_file() and p.suffix.lower() == ".lvl"
    )
    renderer = Atlas3DPreviewRenderer(atlas_dir)
    t0 = time.perf_counter()
    ok_count = 0
    for lvl_p in lvl_files:
        img, _meta = renderer.render_image(lvl_p, size=size)
        stem = lvl_p.stem
        for fmt in formats:
            out_p = out_dir / f"{stem}.{fmt}"
            if fmt == "webp":
                img.save(out_p, format="WEBP", quality=86, method=4 if not optimize else 6)
            else:
                img.save(out_p, format="PNG", optimize=optimize, compress_level=6 if optimize else 3)
        ok_count += 1
    elapsed = time.perf_counter() - t0
    sys.stdout.write(
        json.dumps(
            {
                "ok": True,
                "count": ok_count,
                "formats": list(formats),
                "out_dir": str(out_dir),
                "seconds": round(elapsed, 2),
            }
        )
        + "\n"
    )
    return 0


def _apply_resource_limits(memory_mb: int, seconds: int) -> None:
    """Enforce POSIX RLIMIT_AS (--memory-mb) and RLIMIT_CPU (--seconds) limits when available."""
    if _resource is None:
        return
    if memory_mb > 0 and hasattr(_resource, "RLIMIT_AS"):
        limit_bytes = int(memory_mb) * 1024 * 1024
        try:
            soft, hard = _resource.getrlimit(_resource.RLIMIT_AS)
            new_hard = limit_bytes if hard == _resource.RLIM_INFINITY else min(limit_bytes, hard)
            new_soft = new_hard if soft == _resource.RLIM_INFINITY else min(new_hard, soft)
            _resource.setrlimit(_resource.RLIMIT_AS, (new_soft, new_hard))
        except (OSError, ValueError) as err:
            if sys.platform != "darwin":
                raise RuntimeError(f"failed to set RLIMIT_AS={memory_mb}MiB: {err}") from err
    if seconds > 0 and hasattr(_resource, "RLIMIT_CPU"):
        limit_secs = int(seconds)
        soft, hard = _resource.getrlimit(_resource.RLIMIT_CPU)
        new_hard = limit_secs if hard == _resource.RLIM_INFINITY else min(limit_secs, hard)
        new_soft = new_hard if soft == _resource.RLIM_INFINITY else min(new_hard, soft)
        _resource.setrlimit(_resource.RLIMIT_CPU, (new_soft, new_hard))


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("positional_map", nargs="?", help="Optional positional .LVL map path (ants_thumb CLI compat)")
    parser.add_argument("--map", help="Path to a .LVL map file (single-map CLI mode)")
    parser.add_argument("--out", help="Output PNG/WebP file path (single-map CLI mode)")
    parser.add_argument("--size", type=int, default=320, help="Square preview output size in px (default: 320)")
    parser.add_argument("--atlas-dir", default=str(DEFAULT_ATLAS_DIR), help="Path to mapmaker_atlas_3d directory")
    parser.add_argument("--optimize", action="store_true", help="Use max PNG/WebP compression (for static repo assets)")
    parser.add_argument("--worker", action="store_true", help="Run persistent stdin/stdout JSON-line worker")
    parser.add_argument("--batch-dir", help="Batch-render all .lvl files in this directory")
    parser.add_argument("--batch-out", help="Output directory for --batch-dir")
    parser.add_argument("--formats", default="webp", help="Comma-separated output formats for --batch-dir (webp,png)")
    # Drop-in CLI compatibility with ants_server's --map-picture-program invocation
    parser.add_argument("--chd", help="Ignored (or atlas.json/atlas-dir path) for ants_server compatibility")
    parser.add_argument("--memory-mb", type=int, default=0, help="POSIX RLIMIT_AS memory cap in MiB (0 = unlimited)")
    parser.add_argument("--seconds", type=int, default=0, help="POSIX RLIMIT_CPU cap in seconds (0 = unlimited)")
    parser.add_argument("--version", action="store_true", help="Print 3D previewer version and exit")
    args = parser.parse_args(argv)

    if args.version:
        sys.stdout.write("ants_thumb_3d 1\n")
        return 0

    try:
        _apply_resource_limits(args.memory_mb, args.seconds)
    except Exception as err:
        sys.stderr.write(f"render_map_preview_3d: {err}\n")
        return 1

    atlas_dir = Path(args.atlas_dir)
    if args.chd:
        chd_p = Path(args.chd)
        if chd_p.is_dir() and (chd_p / "atlas.json").is_file():
            atlas_dir = chd_p
        elif chd_p.is_file() and chd_p.name == "atlas.json":
            atlas_dir = chd_p.parent

    if args.worker:
        return run_worker(atlas_dir, default_size=args.size)

    if args.batch_dir:
        if not args.batch_out:
            parser.error("--batch-dir requires --batch-out")
        fmts = tuple(f.strip().lower() for f in args.formats.split(",") if f.strip()) or ("webp",)
        return run_batch(
            Path(args.batch_dir),
            Path(args.batch_out),
            atlas_dir,
            size=args.size,
            formats=fmts,
            optimize=args.optimize,
        )

    map_path = args.map or args.positional_map
    if not map_path or not args.out:
        parser.error("Either --worker, --batch-dir, or both --map (or positional map) and --out are required")

    try:
        renderer = Atlas3DPreviewRenderer(atlas_dir)
        res = renderer.render_to_file(Path(map_path), Path(args.out), size=args.size, optimize=args.optimize)
    except library_guard.LibraryRefused as err:
        sys.stderr.write(f"render_map_preview_3d: {err}\n")
        return 2
    except Exception as err:
        sys.stderr.write(f"render_map_preview_3d: {err}\n")
        return 1

    sys.stdout.write(json.dumps(res) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
