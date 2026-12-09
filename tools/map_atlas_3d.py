#!/usr/bin/env python3
"""Build 100% original 3D graphics atlas (`mapmaker_atlas_3d/`) for the Map Maker.

Generates crisp hi-DPI (`scale=2`, 64px per cell) RGBA 3D graphics derived
exclusively from our procedural 3D game models (`assets/models_3d/`) and PBR
terrain shaders (ZERO 1998 bitmap pixels copied):

  ground.png    239 seamless 64x64 3D PBR terrain tiles (ids 431..669, 16x15 = 1024x960)
                matching the live 3D engine's dirt/gravel, bubbling mud, golden sand,
                stepped slate ledges, and caustic sapphire pond water.
  objects.png   All 221 3D map items (anthills, vivid team bombs, power-ups, rocks,
                bridges, food stages, plants/flowers, toys/props) + all 96 3D starting
                ants (6 classes x 4 colony colors x 4 facings NE/E/SE/S), rendered via
                Blender Cycles Metal GPU under the exact 53-deg oblique orthographic
                projection (`K_LIFT = cot(53 deg) = 0.7535541`) matching `Camera3D`.
  atlas.json    `v: 1` Map Maker atlas index with `"scale": 2`, `"far": {}` (all 221
                3D items live directly in `objects.png` — zero fallback to 1998 sprites).

Usage:
  python3 tools/map_atlas_3d.py
  python3 tools/map_atlas_3d.py --ground-only
  python3 tools/map_atlas_3d.py --preview-map Original-Ants/Maps/TREASURE.LVL --preview-out /tmp/preview.png
"""
from __future__ import annotations

import argparse
import io
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, List, Mapping, Optional, Sequence, Tuple

REPO_ROOT = Path(__file__).resolve().parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

DEFAULT_OUT_DIR = REPO_ROOT / "assets" / "ui_3d" / "mapmaker_atlas_3d"
DEFAULT_MODELS_DIR = REPO_ROOT / "assets" / "models_3d"
DEFAULT_CATALOG = REPO_ROOT / "asset_catalog" / "catalog_data.js"
DEFAULT_BLENDER = Path("/Applications/Blender.app/Contents/MacOS/Blender")
DEFAULT_TMP_ROOT = Path("/tmp/ants_map_atlas_3d")

GROUND_FIRST = 431
GROUND_LAST = 669
GROUND_COUNT = GROUND_LAST - GROUND_FIRST + 1  # 239
GROUND_COLUMNS = 16
GROUND_ROWS = (GROUND_COUNT + GROUND_COLUMNS - 1) // GROUND_COLUMNS  # 15
BASE_CELL = 32
K_LIFT = 0.7535541  # cot(53 deg)
ELEV_DEG = 53.0
SIN_ELEV = math.sin(math.radians(ELEV_DEG))  # 0.7986355100472928
COS_ELEV = math.cos(math.radians(ELEV_DEG))  # 0.6018150231520483

# Starting ant animation IDs (exact match to tools/map_atlas.py contract)
ANT = 811
ANT_TYPES: Dict[int, int] = {62: 897, 63: 1085, 64: 774, 65: 963, 66: 676}
ANT_FACES: Dict[int, Tuple[int, int, int]] = {
    811: (813, 814, 815),
    897: (899, 900, 896),
    1085: (1087, 1088, 1084),
    774: (776, 777, 773),
    963: (965, 966, 962),
    676: (678, 679, 675),
}
ANT_CLASS_BY_SOUTH: Dict[int, str] = {
    811: "worker",
    897: "combat",
    1085: "thief",
    774: "bomber",
    963: "swimmer",
    676: "fire",
}
# Exact match to include/ants_app/render3d/units_3d.hpp + units_3d.cpp
ANT_BASE_SCALE = 1.40
ANT_CLASS_SCALE_MUL: Dict[str, float] = {
    "worker": 1.015,
    "bomber": 0.985,
    "fire": 0.960,
    "thief": 0.985,
    "combat": 1.085,
    "swimmer": 0.980,
}
ANT_GROUND_Z_OFFSET = 0.24  # seats ant feet neatly inside Map Maker's team ring (ay + 11/32)
ANT_TEAMS: Tuple[str, ...] = ("black", "blue", "red", "green")
# (face_label, rot_z_deg in Blender right-handed coords where -Y is South, +X is East)
ANT_FACING_YAWS: Tuple[Tuple[str, float], ...] = (
    ("S", 0.0),
    ("NE", 135.0),
    ("E", 90.0),
    ("SE", 45.0),
)

# Vibrant authentic colony chitin palettes (sRGB) synced to tools/ant_models/materials.py TEAM_COLORS
TEAM_PALETTES_SRGB: Dict[str, Dict[str, Tuple[float, float, float]]] = {
    "green": {
        "chitin_team": (0.30, 0.62, 0.42),
        "chitin_dark": (0.19, 0.44, 0.29),
    },
    "red": {
        "chitin_team": (0.68, 0.18, 0.20),
        "chitin_dark": (0.48, 0.11, 0.13),
    },
    "blue": {
        "chitin_team": (0.18, 0.44, 0.86),
        "chitin_dark": (0.12, 0.31, 0.66),
    },
    "black": {
        "chitin_team": (0.27, 0.27, 0.28),
        "chitin_dark": (0.18, 0.18, 0.20),
    },
}

# Plant IDs drawn relative to cell center (col+0.5, row+0.5) in web/front/mapmaker_sprites.js
CANOPY_PLANT_IDS = frozenset({404, 405, 406, 407, 408, 410, 411, 412, 413, 414, 415, 416, 420, 421})
BOMB_CHD_IDS = frozenset({129, 130, 131, 132})
FLAT_NO_SHADOW_PREFIXES = ("bridge", "leaf", "ivy", "fdcola", "fdcrakr", "fdcraks", "fdpretz")
BOMB_READABILITY_SCALE = 1.24  # matches src/ants_app/render3d/items_3d.cpp


def _srgb_to_linear(c: float) -> float:
    v = max(0.0, min(1.0, float(c)))
    return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4


def _read_catalog_names(catalog_path: Path) -> List[str]:
    text = catalog_path.read_text(encoding="utf-8")
    start = text.find("animations: [")
    if start < 0:
        raise RuntimeError(f"{catalog_path} has no animations table")
    found = {
        int(m.group(1)): m.group(2)
        for m in re.finditer(r'\n\s*\{ id: (\d+), name: "([^"\\]*)", subitems: \[', text[start:])
    }
    if sorted(found) != list(range(1344)):
        raise RuntimeError(f"Expected 1344 animations in {catalog_path}, got {len(found)}")
    return [found[i] for i in range(1344)]


def _average_hex_u8(rgba_u8) -> int:
    """Mean RGB (0xRRGGBB) of pixels with alpha >= 128."""
    import numpy as np

    mask = rgba_u8[:, :, 3] >= 128
    if not np.any(mask):
        return 0x808080
    rgb = rgba_u8[mask, :3].astype(np.float64).mean(axis=0)
    r, g, b = (int(np.clip(round(v), 0, 255)) for v in rgb)
    return (r << 16) | (g << 8) | b


def _strip_glb_animations(glb_bytes: bytes) -> bytes:
    """Return GLB bytes with any `animations` array removed so Blender imports pure rest pose."""
    if len(glb_bytes) < 20 or glb_bytes[:4] != b"glTF":
        return glb_bytes
    _magic, version, _total_len = struct.unpack_from("<4sII", glb_bytes, 0)
    json_len, json_type = struct.unpack_from("<II", glb_bytes, 12)
    if json_type != 0x4E4F534A:
        return glb_bytes
    json_start = 20
    json_end = json_start + json_len
    doc = json.loads(glb_bytes[json_start:json_end].decode("utf-8"))
    if "animations" not in doc:
        return glb_bytes
    doc.pop("animations", None)
    new_json = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    pad = (-len(new_json)) % 4
    if pad:
        new_json += b" " * pad
    tail = glb_bytes[json_end:]
    new_total = 12 + 8 + len(new_json) + len(tail)
    return struct.pack("<4sII", b"glTF", version, new_total) + struct.pack("<II", len(new_json), 0x4E4F534A) + new_json + tail


# ---------------------------------------------------------------------------
# Stage 1: Procedural 3D PBR Ground Atlas (239 seamless 64x64 tiles)
# ---------------------------------------------------------------------------

def _p_hash(ix, iy, seed: float):
    import numpy as np

    x = (ix.astype(np.float32) + seed * 17.31) * 0.1031
    y = (iy.astype(np.float32) + seed * 29.73) * 0.1030
    fx = x - np.floor(x)
    fy = y - np.floor(y)
    dot = fx * (fy + 33.33) + fy * (fx + 33.33)
    fx = fx + dot
    fy = fy + dot
    v = (fx + fy) * fx
    return v - np.floor(v)


def _p_noise(u, v, px: int, py: int, seed: float):
    """Seamless periodic C1 value noise on [0, 1)^2 with integer tile periods (px, py)."""
    import numpy as np

    gu = u * px
    gv = v * py
    iu = np.floor(gu).astype(np.int32)
    iv = np.floor(gv).astype(np.int32)
    fu = gu - iu
    fv = gv - iv
    su = fu * fu * (3.0 - 2.0 * fu)
    sv = fv * fv * (3.0 - 2.0 * fv)

    i0 = iu % px
    i1 = (iu + 1) % px
    j0 = iv % py
    j1 = (iv + 1) % py

    h00 = _p_hash(i0, j0, seed)
    h10 = _p_hash(i1, j0, seed)
    h01 = _p_hash(i0, j1, seed)
    h11 = _p_hash(i1, j1, seed)
    return (h00 * (1.0 - su) + h10 * su) * (1.0 - sv) + (h01 * (1.0 - su) + h11 * su) * sv


def _smoothstep(edge0: float, edge1: float, x):
    import numpy as np

    t = np.clip((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _p_gravel(u, v, period: int, density: float, seed: float):
    """Seamless periodic 2D jittered mineral gravel stones matching tgGravelLayer."""
    import numpy as np

    qu = u * period - 0.5
    qv = v * period - 0.5
    ipu = np.floor(qu).astype(np.int32)
    ipv = np.floor(qv).astype(np.int32)
    fpu = qu - ipu
    fpv = qv - ipv

    best_norm2 = np.full_like(u, 64.0, dtype=np.float32)
    best_id = np.zeros_like(u, dtype=np.float32)

    for dj in (0, 1):
        for di in (0, 1):
            cu = (ipu + di) % period
            cv = (ipv + dj) % period
            hx = _p_hash(cu, cv, seed + 1.1)
            hy = _p_hash(cu, cv, seed + 4.7)
            present = (hx * 13.37 + hy * 7.31) % 1.0
            active = present >= (1.0 - density)

            dvu = fpu - (di + (hx - 0.5) * 0.48)
            dvv = fpv - (dj + (hy - 0.5) * 0.48)
            avu = (hx - 0.5) * 1.7 + 0.01
            avv = (hy - 0.5) * 1.3 + 0.02
            inv_len = 1.0 / np.sqrt(avu * avu + avv * avv + 1e-8)
            axu, axv = avu * inv_len, avv * inv_len
            rdvu = dvu * axu + dvv * axv
            rdvv = (dvu * (-axv) + dvv * axu) * (1.0 + 0.52 * present)
            rad = 0.14 + 0.20 * hy
            norm_d2 = (rdvu * rdvu + rdvv * rdvv) / (rad * rad)
            norm_d2 = np.where(active, norm_d2, 64.0)

            better = norm_d2 < best_norm2
            best_norm2 = np.where(better, norm_d2, best_norm2)
            cand_id = (hx * 3.71 + hy * 5.19) % 1.0
            best_id = np.where(better, cand_id, best_id)

    best_norm = np.sqrt(best_norm2)
    mask = _smoothstep(1.05, 0.68, best_norm)
    dome = np.sqrt(np.maximum(0.0, 1.0 - np.minimum(best_norm2, 1.0))) * mask
    rim_ao = _smoothstep(0.74, 1.04, best_norm) * (1.0 - _smoothstep(1.04, 1.46, best_norm))
    return mask, dome, best_id, rim_ao


def _gravel_color(gid):
    import numpy as np

    out = np.empty(gid.shape + (3,), dtype=np.float32)
    c0 = np.array([0.50, 0.45, 0.39], dtype=np.float32)
    c1 = np.array([0.24, 0.255, 0.285], dtype=np.float32)
    c2 = np.array([0.41, 0.295, 0.195], dtype=np.float32)
    c3 = np.array([0.115, 0.110, 0.108], dtype=np.float32)
    out[:] = c3
    out[gid < 0.78] = c2
    out[gid < 0.54] = c1
    out[gid < 0.26] = c0
    return out


def _aces_tonemap(x):
    import numpy as np

    return np.clip((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0)


def _linear_to_srgb(c):
    import numpy as np

    c = np.maximum(c, 0.0)
    return np.where(c <= 0.0031308, 12.92 * c, 1.055 * np.power(c, 1.0 / 2.4) - 0.055)


def build_ground_3d(
    models_dir: Path,
    out_png: Path,
    *,
    tile_px: int = 64,
) -> Tuple[int, int, str, int]:
    """Synthesize all 239 seamless 3D PBR ground tiles from smooth terrain masks."""
    import numpy as np
    from PIL import Image
    from tools.ant_models.build_game_pack import read_pack

    tpack = read_pack(models_dir / "terrain_3d.pack", verify_hashes=False)
    masks_img = Image.open(io.BytesIO(tpack["ground_masks.png"])).convert("RGBA")
    src_tw = masks_img.width // GROUND_COLUMNS
    src_th = masks_img.height // GROUND_ROWS
    if src_tw != tile_px or src_th != tile_px:
        masks_img = masks_img.resize((GROUND_COLUMNS * tile_px, GROUND_ROWS * tile_px), Image.Resampling.BILINEAR)
    masks_arr = np.asarray(masks_img, dtype=np.float32) / 255.0

    # Shared seamless periodic procedural fields on [0, 1)^2 so adjacent tiles join with ZERO seams!
    lin = (np.arange(tile_px, dtype=np.float32) + 0.5) / float(tile_px)
    u, v = np.meshgrid(lin, lin)  # u = X (right), v = Z (south/down)

    broad = _p_noise(u, v, 1, 1, 1.3)
    patch = _p_noise(u, v, 2, 2, 3.7)
    macro = _p_noise(u, v, 2, 2, 5.1) * 0.65 + _p_noise(u, v, 4, 4, 8.9) * 0.35
    med = _p_noise(u, v, 5, 5, 11.4)
    fine = _p_noise(u, v, 14, 14, 19.2)
    crack_n = _p_noise(u + med * 0.14, v - macro * 0.10, 4, 4, 23.6)
    crack = np.power(np.clip(1.0 - np.abs(2.0 * crack_n - 1.0), 0.0, 1.0), 7.5)

    g_cm, g_cd, g_cid, g_cao = _p_gravel(u, v, 5, 0.56, 31.0)
    g_fm, g_fd, g_fid, g_fao = _p_gravel(u, v, 10, 0.62, 47.0)
    stone_h = g_cd * 0.22 + g_fd * 0.10
    stone_mask = np.clip(g_cm * 0.78 + g_fm * 0.36, 0.0, 1.0)
    c_col = _gravel_color(g_cid) * (0.86 + 0.24 * g_cd)[:, :, None]
    f_col_base = _gravel_color(g_fid)

    # 1. Warm backyard dirt / gravel (`g`)
    mottle = macro * 0.55 + med * 0.45
    mulch = _smoothstep(0.76, 0.91, fine)
    t_dirt = np.clip(macro * 0.52 + med * 0.28 + broad * 0.20, 0.0, 1.0)[:, :, None]
    col_dirt = (1.0 - t_dirt) * np.array([0.190, 0.134, 0.098], dtype=np.float32) + t_dirt * np.array([0.348, 0.252, 0.185], dtype=np.float32)
    pt_mix = (_smoothstep(0.38, 0.78, patch) * 0.40)[:, :, None]
    col_dirt = col_dirt * (1.0 - pt_mix) + np.array([0.265, 0.244, 0.225], dtype=np.float32) * pt_mix
    warm_mix = (_smoothstep(0.56, 0.88, broad * 0.60 + mottle * 0.40) * 0.32)[:, :, None]
    col_dirt = col_dirt * (1.0 - warm_mix) + np.array([0.410, 0.320, 0.238], dtype=np.float32) * warm_mix
    col_dirt *= (0.91 + 0.16 * mottle)[:, :, None]
    f_col = (f_col_base * 0.70 + col_dirt * 0.30) * (0.88 + 0.20 * g_fd)[:, :, None]
    col_dirt *= (1.0 - g_cao * 0.10 - g_fao * 0.06)[:, :, None]
    col_dirt = col_dirt * (1.0 - g_fm * 0.17)[:, :, None] + f_col * (g_fm * 0.17)[:, :, None]
    col_dirt = col_dirt * (1.0 - g_cm * 0.30)[:, :, None] + c_col * (g_cm * 0.30)[:, :, None]
    mc_mix = np.clip(mulch * 0.13 + crack * 0.13, 0.0, 0.4)[:, :, None]
    col_dirt = col_dirt * (1.0 - mc_mix) + np.array([0.135, 0.095, 0.070], dtype=np.float32) * mc_mix
    col_dirt *= (0.95 + 0.10 * fine)[:, :, None]

    # 2. Dark damp mud (`m`)
    mud_flow0 = _p_noise(u + macro * 0.16, v + broad * 0.12, 3, 3, 61.3)
    mud_flow1 = _p_noise(u - mud_flow0 * 0.22, v + patch * 0.18, 4, 4, 73.1)
    ooze = mud_flow0 * 0.54 + mud_flow1 * 0.46
    silt_fine = fine * 0.50 + _p_noise(u, v, 16, 16, 81.9) * 0.50
    t_mud = np.clip(ooze * 0.74 + broad * 0.26, 0.0, 1.0)[:, :, None]
    col_mud_bank = ((1.0 - t_mud) * np.array([0.070, 0.068, 0.066], dtype=np.float32) + t_mud * np.array([0.094, 0.091, 0.087], dtype=np.float32)) * (0.92 + 0.16 * silt_fine)[:, :, None]
    col_mud_pool = ((1.0 - t_mud) * np.array([0.036, 0.036, 0.037], dtype=np.float32) + t_mud * np.array([0.052, 0.052, 0.053], dtype=np.float32)) * (0.95 + 0.10 * silt_fine)[:, :, None]

    # 3. Warm golden-cream beach sand (`d`)
    dune = 0.5 + 0.5 * np.sin(2.0 * math.pi * (2.0 * u + 1.0 * v) + macro * 2.2)
    t_sand = np.clip(dune * 0.34 + macro * 0.42 + broad * 0.24, 0.0, 1.0)[:, :, None]
    col_sand = (1.0 - t_sand) * np.array([0.52, 0.46, 0.39], dtype=np.float32) + t_sand * np.array([0.74, 0.67, 0.58], dtype=np.float32)
    sp_mix = (_smoothstep(0.42, 0.80, patch) * 0.30)[:, :, None]
    col_sand = (col_sand * (1.0 - sp_mix) + np.array([0.57, 0.54, 0.50], dtype=np.float32) * sp_mix) * (0.94 + 0.12 * fine)[:, :, None]
    col_sand *= (1.0 - g_cao * 0.08)[:, :, None]
    sf_col = f_col_base * 0.55 + np.array([0.66, 0.62, 0.56], dtype=np.float32) * 0.45
    sc_col = _gravel_color(g_cid) * 0.62 + np.array([0.68, 0.64, 0.58], dtype=np.float32) * 0.38
    col_sand = col_sand * (1.0 - g_fm * 0.13)[:, :, None] + sf_col * (g_fm * 0.13)[:, :, None]
    col_sand = col_sand * (1.0 - g_cm * 0.18)[:, :, None] + sc_col * (g_cm * 0.18)[:, :, None]
    sm_mix = (mulch * 0.14)[:, :, None]
    col_sand = col_sand * (1.0 - sm_mix) + np.array([0.41, 0.36, 0.30], dtype=np.float32) * sm_mix

    # 4. Cool stepped slate stone (`s`)
    t_sl = np.clip(med * 0.65 + fine * 0.35, 0.0, 1.0)[:, :, None]
    col_slate = (1.0 - t_sl) * np.array([0.20, 0.21, 0.30], dtype=np.float32) + t_sl * np.array([0.36, 0.37, 0.48], dtype=np.float32)
    sl_cr = (crack * 0.30)[:, :, None]
    col_slate = col_slate * (1.0 - sl_cr) + np.array([0.10, 0.11, 0.16], dtype=np.float32) * sl_cr
    sl_ms = (crack * _smoothstep(0.45, 0.80, macro) * 0.26)[:, :, None]
    col_slate = col_slate * (1.0 - sl_ms) + np.array([0.12, 0.21, 0.09], dtype=np.float32) * sl_ms

    # 5. Crystal cobalt-sapphire pond water (`w`) — seamless caustics + ripples
    w_flow_u = _p_noise(u, v, 2, 2, 91.5)
    w_flow_v = _p_noise(u, v, 2, 2, 97.3)
    c1 = _p_noise(u + w_flow_u * 0.22, v - w_flow_v * 0.18, 3, 3, 103.1)
    c2 = _p_noise(u - w_flow_v * 0.20, v + w_flow_u * 0.22, 4, 4, 113.7)
    caust_peak = _smoothstep(0.46, 0.84, c1 * 0.55 + c2 * 0.45)
    caust_web = np.power(np.clip(1.0 - np.abs(c1 - c2) * 1.45, 0.0, 1.0), 4.2) * _smoothstep(0.30, 0.72, 0.5 * (c1 + c2))
    caust = np.clip(caust_peak * 0.72 + caust_web * 0.90, 0.0, 1.25)
    rip_h = _p_noise(u + w_flow_u * 0.12, v - w_flow_v * 0.12, 3, 3, 127.4) * 0.60 + _p_noise(u, v, 6, 6, 139.2) * 0.40
    rip_dx = (np.roll(rip_h, -1, axis=1) - np.roll(rip_h, 1, axis=1)) * 0.5 * 5.2
    rip_dz = (np.roll(rip_h, -1, axis=0) - np.roll(rip_h, 1, axis=0)) * 0.5 * 5.2
    bed_tex = (_p_noise(u, v, 2, 2, 149.1) * 0.60 + _p_noise(u, v, 5, 5, 157.3) * 0.40)[:, :, None]
    sandy_shelf = (1.0 - bed_tex) * np.array([0.055, 0.105, 0.148], dtype=np.float32) + bed_tex * np.array([0.102, 0.155, 0.172], dtype=np.float32)
    shallow_bed = (1.0 - bed_tex) * np.array([0.014, 0.062, 0.158], dtype=np.float32) + bed_tex * np.array([0.028, 0.095, 0.205], dtype=np.float32)
    deep_bed = (1.0 - bed_tex) * np.array([0.004, 0.022, 0.108], dtype=np.float32) + bed_tex * np.array([0.008, 0.044, 0.175], dtype=np.float32)
    shore_break = _smoothstep(0.36, 0.80, _p_noise(u, v, 4, 4, 163.9))

    # Daylight rig matching renderer_3d.cpp (upper-left warm key + cool sky hemisphere)
    key_dir = np.array([-0.46, 0.82, -0.34], dtype=np.float32)
    key_dir /= np.linalg.norm(key_dir)
    fill_dir = np.array([0.48, 0.68, 0.55], dtype=np.float32)
    fill_dir /= np.linalg.norm(fill_dir)
    view_dir = np.array([0.0, SIN_ELEV, COS_ELEV], dtype=np.float32)
    half_dir = key_dir + view_dir
    half_dir /= np.linalg.norm(half_dir)
    key_col = np.array([2.45, 2.34, 2.12], dtype=np.float32)
    sky_col = np.array([0.74, 0.90, 1.18], dtype=np.float32)
    fill_col = np.array([0.62, 0.72, 0.86], dtype=np.float32)

    # Interior-only soft mask (0 at tile edges so tile variants stay 100% seamless!)
    edge_fade = np.sin(math.pi * u) * np.sin(math.pi * v)
    edge_fade = _smoothstep(0.06, 0.45, edge_fade)

    atlas_rgb = np.zeros((GROUND_ROWS * tile_px, GROUND_COLUMNS * tile_px, 3), dtype=np.uint8)
    averages: List[str] = []

    for idx in range(GROUND_COUNT):
        r_cell = idx // GROUND_COLUMNS
        c_cell = idx % GROUND_COLUMNS
        m = masks_arr[r_cell * tile_px : (r_cell + 1) * tile_px, c_cell * tile_px : (c_cell + 1) * tile_px]
        wM = m[:, :, 0]
        wS = m[:, :, 1]
        wL = m[:, :, 2]
        wW = m[:, :, 3]
        wG = np.maximum(0.0, 1.0 - wM - wS - wL - wW)

        w_land_sum = np.maximum(wG + wM + wS + wL, 1e-4)
        lG = wG / w_land_sum
        lM = wM / w_land_sum
        lS = wS / w_land_sum
        lL = wL / w_land_sum

        deep_core = _smoothstep(0.32, 0.90, wM) * (1.0 - _smoothstep(0.08, 0.42, wW))
        mud_wet = np.clip((0.18 + 0.70 * deep_core) * (0.76 + 0.24 * ooze), 0.0, 1.0)
        dip_ring = _smoothstep(0.08, 0.42, deep_core) * (1.0 - _smoothstep(0.45, 0.85, deep_core))
        col_mud = (col_mud_bank * (1.0 - deep_core)[:, :, None] + col_mud_pool * deep_core[:, :, None]) * (1.0 - dip_ring * 0.10)[:, :, None]

        albedo = (
            col_dirt * lG[:, :, None]
            + col_mud * lM[:, :, None]
            + col_sand * lS[:, :, None]
            + col_slate * lL[:, :, None]
        )
        rough = (
            lG * (0.89 - 0.23 * stone_mask * 0.60)
            + lM * (0.74 - 0.40 * mud_wet)
            + lS * (0.83 - 0.15 * stone_mask * 0.45)
            + lL * 0.60
        )
        spec_boost = (
            lG * (0.020 + 0.032 * stone_mask * 0.55)
            + lM * (0.038 + 0.107 * mud_wet)
            + lS * (0.036 + 0.020 * stone_mask * 0.45)
            + lL * 0.075
        )

        # Wet shoreline darkening
        wet_bank = _smoothstep(0.02, 0.48, wW)
        albedo *= (1.0 - 0.24 * wet_bank)[:, :, None]
        rough = rough * (1.0 - wet_bank) + np.minimum(rough, 0.46) * wet_bank
        spec_boost = spec_boost * (1.0 - wet_bank) + np.maximum(spec_boost, 0.10) * wet_bank

        # Biome height-field beveled normal gradient (soft sunlit 3D slopes without harsh dark outlines)
        h_mask = wG * 0.22 - wM * 0.14 + wS * 0.30 + wL * 0.43 - wW * 0.55
        hp = np.pad(h_mask, 2, mode="edge")
        gx = np.clip((hp[2:-2, :-4] - hp[2:-2, 4:]) * 2.1, -0.85, 0.85)
        gz = np.clip((hp[:-4, 2:-2] - hp[4:, 2:-2]) * 2.1, -0.85, 0.85)

        micro_h = lG * (fine * 0.10 + stone_h * 0.42) + lM * (ooze * 0.14) + lS * (dune * 0.08 + stone_h * 0.30) + lL * (fine * 0.09)
        mgx = (np.roll(micro_h, -1, axis=1) - np.roll(micro_h, 1, axis=1)) * 2.1
        mgz = (np.roll(micro_h, -1, axis=0) - np.roll(micro_h, 1, axis=0)) * 2.1
        nx = gx - np.clip(mgx, -0.32, 0.32)
        nz = gz - np.clip(mgz, -0.32, 0.32)
        ny = np.ones_like(nx)

        # Interior-only variant flourishes (mud bubbles, river pebbles, slate cracks)
        if ((9 <= idx <= 12) or (229 <= idx <= 238)) and float(wM.mean()) > 0.30:
            # Glossy rising mud bubbles matching shaders_3d_world.inc
            bubbles = (
                ((0.68, 0.70), 0.125),
                ((0.28, 0.30), 0.095),
            ) if (idx == 11 or 229 <= idx <= 233) else (
                ((0.48 + ((idx * 37) % 11 - 5) * 0.02, 0.50 + ((idx * 53) % 11 - 5) * 0.02), 0.145 if idx != 9 else 0.115),
            )
            for (cx_b, cy_b), rad_b in bubbles:
                du_b = u - cx_b
                dv_b = v - cy_b
                d_b = np.sqrt(du_b * du_b + dv_b * dv_b)
                q_b = d_b / max(rad_b, 1e-4)
                in_b = _smoothstep(1.06, 0.72, q_b) * edge_fade * wM
                rim_b = np.exp(-np.square((q_b - 1.03) / 0.24)) * edge_fade * wM
                dome_b = np.sqrt(np.maximum(0.0, 1.0 - np.minimum(q_b * q_b, 1.0)))
                dir_u = du_b / np.maximum(d_b, 1e-4)
                dir_v = dv_b / np.maximum(d_b, 1e-4)
                nx += dir_u * (in_b * (q_b / np.maximum(dome_b, 0.48)) * 0.42 - rim_b * 0.14)
                nz += dir_v * (in_b * (q_b / np.maximum(dome_b, 0.48)) * 0.42 - rim_b * 0.14)
                albedo = albedo * (1.0 - rim_b * 0.16)[:, :, None] + (col_mud * 1.32 + 0.012) * (in_b * dome_b * 0.35)[:, :, None]
                rough = rough * (1.0 - in_b) + 0.20 * in_b
                spec_boost = spec_boost * (1.0 - in_b) + 0.24 * in_b

        elif idx in (58, 59) and float(wS.mean()) > 0.30:
            # Smooth rounded river pebbles in sand
            pebs = (
                ((0.76, 0.74), (0.12, 0.095), -0.11, 0.99),
                ((0.64, 0.55), (0.068, 0.044), 0.32, 0.95),
            ) if idx == 58 else (
                ((0.68, 0.32), (0.165, 0.105), -0.57, 0.82),
                ((0.28, 0.78), (0.135, 0.078), -0.99, 0.06),
            )
            for (cx_p, cy_p), (rx_p, ry_p), cs_p, sn_p in pebs:
                du_p = u - cx_p
                dv_p = v - cy_p
                rdu = (du_p * cs_p + dv_p * sn_p) / rx_p
                rdv = (-du_p * sn_p + dv_p * cs_p) / ry_p
                dist_p = np.sqrt(rdu * rdu + rdv * rdv)
                pm = _smoothstep(1.04, 0.76, dist_p) * edge_fade * wS
                pao = _smoothstep(0.84, 1.04, dist_p) * (1.0 - _smoothstep(1.04, 1.42, dist_p)) * (1.0 - pm) * edge_fade * wS
                peb_col = (1.0 - fine[:, :, None]) * np.array([0.20, 0.195, 0.198], dtype=np.float32) + fine[:, :, None] * np.array([0.42, 0.40, 0.38], dtype=np.float32)
                albedo = albedo * (1.0 - pao * 0.28)[:, :, None]
                albedo = albedo * (1.0 - pm)[:, :, None] + peb_col * pm[:, :, None]
                nx += (rdu * cs_p - rdv * sn_p) * pm * 0.45
                nz += (rdu * sn_p + rdv * cs_p) * pm * 0.45
                rough = rough * (1.0 - pm) + 0.38 * pm
                spec_boost = spec_boost * (1.0 - pm) + 0.14 * pm

        elif (142 <= idx <= 148) and float(wL.mean()) > 0.30:
            # Carved slate fracture line variants (purely procedural, edge-faded)
            ang = (idx - 142) * 0.72 + 0.35
            line_d = np.abs((u - 0.5) * math.cos(ang) + (v - 0.5) * math.sin(ang) + (med - 0.5) * 0.18)
            fiss = _smoothstep(0.055, 0.012, line_d) * edge_fade * wL
            albedo = albedo * (1.0 - fiss * 0.55)[:, :, None] + np.array([0.095, 0.105, 0.155], dtype=np.float32) * (fiss * 0.55)[:, :, None]
            rough = rough * (1.0 - fiss) + 0.90 * fiss

        n_len = np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
        nx /= n_len
        ny /= n_len
        nz /= n_len

        slope = np.clip(np.sqrt(nx * nx + nz * nz), 0.0, 1.0)
        ledge_face = _smoothstep(0.08, 0.45, wL) * (1.0 - _smoothstep(0.56, 0.92, wL))
        ledge_base_ao = _smoothstep(0.01, 0.16, wL) * (1.0 - _smoothstep(0.22, 0.50, wL))
        mud_edge = _smoothstep(0.015, 0.24, wM) * (1.0 - _smoothstep(0.38, 0.74, wM)) * (1.0 - _smoothstep(0.25, 0.55, wW))
        albedo = albedo * (1.0 - slope * 0.09 - ledge_base_ao * 0.16 - mud_edge * 0.10)[:, :, None]
        albedo = albedo * (1.0 - mud_edge * 0.16)[:, :, None] + np.array([0.056, 0.055, 0.054], dtype=np.float32) * (mud_edge * 0.16)[:, :, None]
        albedo = albedo * (1.0 - ledge_face * 0.28)[:, :, None] + np.array([0.160, 0.168, 0.235], dtype=np.float32) * (ledge_face * 0.28)[:, :, None]

        # Land lighting (Lambert key + cool sky ambient + fill + GGX specular)
        no_l = np.maximum(nx * key_dir[0] + ny * key_dir[1] + nz * key_dir[2], 0.0)
        no_f = np.maximum(nx * fill_dir[0] + ny * fill_dir[1] + nz * fill_dir[2], 0.0)
        no_h = np.maximum(nx * half_dir[0] + ny * half_dir[1] + nz * half_dir[2], 0.0)
        a_ggx = np.maximum(rough * rough, 0.045)
        a2 = a_ggx * a_ggx
        d_ggx = a2 / (math.pi * np.square(no_h * no_h * (a2 - 1.0) + 1.0) + 1e-5)
        land_lit = (
            albedo * ((no_l / max(float(key_dir[1]), 0.28))[:, :, None] * key_col * 0.30 + sky_col * 0.24 + no_f[:, :, None] * fill_col * 0.14)
            + (d_ggx * spec_boost * 0.18)[:, :, None] * key_col
        )

        # Pond water composite (recessed caustic bed + translucent sapphire surface + sky reflection + foam)
        if float(wW.max()) > 0.01:
            bed_depth = _smoothstep(0.14, 0.94, wW)
            sh_bed = sandy_shelf * (1.0 - _smoothstep(0.04, 0.46, bed_depth))[:, :, None] + shallow_bed * _smoothstep(0.04, 0.46, bed_depth)[:, :, None]
            bed_col = sh_bed * (1.0 - bed_depth)[:, :, None] + deep_bed * bed_depth[:, :, None]
            caust_tint = np.array([0.045, 0.165, 0.340], dtype=np.float32) * (1.0 - bed_depth)[:, :, None] + np.array([0.014, 0.082, 0.245], dtype=np.float32) * bed_depth[:, :, None]
            bed_col = (bed_col + caust_tint * (caust * (0.86 - 0.36 * bed_depth))[:, :, None]) * 1.18

            # Water surface
            wnx, wny, wnz = rip_dx * 0.16, np.ones_like(rip_dx), rip_dz * 0.16
            wn_len = np.sqrt(wnx * wnx + wny * wny + wnz * wnz)
            wnx /= wn_len
            wny /= wn_len
            wnz /= wn_len
            wno_l = np.maximum(wnx * key_dir[0] + wny * key_dir[1] + wnz * key_dir[2], 0.0)
            wno_h = np.maximum(wnx * half_dir[0] + wny * half_dir[1] + wnz * half_dir[2], 0.0)
            wno_v = np.maximum(wnx * view_dir[0] + wny * view_dir[1] + wnz * view_dir[2], 0.08)
            fres = 0.18 + 0.56 * np.square(1.0 - wno_v)
            w_spec = (0.085 * 0.085) / (math.pi * np.square(wno_h * wno_h * (0.085 * 0.085 - 1.0) + 1.0) + 1e-5) * 0.042
            refl_sky = np.array([0.22, 0.48, 0.88], dtype=np.float32) * (0.88 + 0.24 * rip_h)[:, :, None]
            pond_base = (
                np.array([0.008, 0.072, 0.215], dtype=np.float32) * (1.0 - bed_depth)[:, :, None]
                + np.array([0.004, 0.032, 0.168], dtype=np.float32) * bed_depth[:, :, None]
            ) * (0.80 + 0.20 * _smoothstep(0.06, 0.62, wW))[:, :, None]
            surf_lit = (
                pond_base * ((wno_l / max(float(key_dir[1]), 0.28))[:, :, None] * key_col * 0.42 + sky_col * 0.30)
                + refl_sky * (fres * _smoothstep(0.10, 0.58, wW) * 0.44)[:, :, None]
                + w_spec[:, :, None] * key_col
            )
            shore_band = _smoothstep(0.22, 0.46, wW) * (1.0 - _smoothstep(0.48, 0.72, wW))
            foam = shore_band * (0.24 + 0.76 * shore_break) * 0.24
            foam_col = np.array([0.78, 0.92, 1.0], dtype=np.float32)
            surf_lit = surf_lit * (1.0 - foam * 0.85)[:, :, None] + foam_col * (foam * 0.85)[:, :, None]

            surf_alpha = _smoothstep(0.04, 0.48, wW) * (0.28 + 0.38 * bed_depth)
            water_comp = bed_col * (1.0 - surf_alpha)[:, :, None] + surf_lit * surf_alpha[:, :, None]
            shore_cut = _smoothstep(0.18, 0.56, wW)[:, :, None]
            lit = land_lit * (1.0 - shore_cut) + water_comp * shore_cut
        else:
            lit = land_lit

        srgb = _linear_to_srgb(_aces_tonemap(lit * 1.08))
        u8 = np.clip(np.round(srgb * 255.0), 0, 255).astype(np.uint8)
        atlas_rgb[r_cell * tile_px : (r_cell + 1) * tile_px, c_cell * tile_px : (c_cell + 1) * tile_px] = u8

        mean_rgb = u8.reshape(-1, 3).mean(axis=0)
        mr, mg, mb = (int(np.clip(round(v), 0, 255)) for v in mean_rgb)
        averages.append(f"{mr:02x}{mg:02x}{mb:02x}")

    out_png.parent.mkdir(parents=True, exist_ok=True)
    # Near-lossless step-2 RGB quantization keeps crisp smooth gradients while cutting PNG size ~35%.
    q_rgb = np.clip(np.round(atlas_rgb.astype(np.float32) / 2.0) * 2.0, 0, 255).astype(np.uint8)
    Image.fromarray(q_rgb, mode="RGB").save(out_png, format="PNG", optimize=True, compress_level=9)
    return atlas_rgb.shape[1], atlas_rgb.shape[0], "".join(averages), out_png.stat().st_size


# ---------------------------------------------------------------------------
# Stage 2: Extract 3D packs & prepare Blender render manifest
# ---------------------------------------------------------------------------

def _prepare_render_manifest(
    models_dir: Path,
    work_dir: Path,
    *,
    atlas_scale: int = 2,
    ssaa: int = 2,
    only: Optional[Sequence[str]] = None,
) -> Path:
    from tools.ant_models.build_game_pack import read_pack
    from tools.ant_models.map_items import MAP_ITEM_SPECS

    work_dir.mkdir(parents=True, exist_ok=True)
    raw_dir = work_dir / "raw"
    raw_dir.mkdir(parents=True, exist_ok=True)

    # 1. Extract shared PBR textures right into work_dir so GLB relative URIs resolve natively in Blender.
    tex_pack = read_pack(models_dir / "textures_3d.pack", verify_hashes=False)
    for tname, tbytes in tex_pack.items():
        (work_dir / tname).write_bytes(tbytes)

    # 2. Extract items_3d.pack (all 221 map items + item_metrics.json)
    item_pack = read_pack(models_dir / "items_3d.pack", verify_hashes=False)
    metrics_doc = json.loads(item_pack["item_metrics.json"].decode("utf-8"))
    item_metrics: Dict[str, Dict[str, Any]] = metrics_doc["items"]

    # 3. Extract ants_3d.pack (all 6 lod0 ant classes, animations stripped to clean rest pose)
    ant_pack = read_pack(models_dir / "ants_3d.pack", verify_hashes=False)
    only_set = set(only) if only else None

    item_jobs: List[Dict[str, Any]] = []
    for spec in MAP_ITEM_SPECS:
        key = str(spec.chd_id)
        low = spec.id.lower()
        if only_set is not None and key not in only_set and low not in only_set and spec.id not in only_set:
            continue
        glb_name = f"{spec.id}.glb"
        if glb_name not in item_pack:
            raise RuntimeError(f"Missing {glb_name} in items_3d.pack")
        glb_path = work_dir / glb_name
        glb_path.write_bytes(_strip_glb_animations(item_pack[glb_name]))

        m = item_metrics[low]
        sc = float(m["scale"])
        ox = float(m["ox"])
        oz = float(m["oz"])
        if spec.chd_id in BOMB_CHD_IDS:
            sc *= BOMB_READABILITY_SCALE
        is_canopy = spec.chd_id in CANOPY_PLANT_IDS
        use_shadow = not low.startswith(FLAT_NO_SHADOW_PREFIXES) and spec.chd_id not in (134,)

        item_jobs.append({
            "kind": "item",
            "chd_id": int(spec.chd_id),
            "id": spec.id,
            "glb_path": str(glb_path),
            "scale": sc,
            "ox_tiles": ox - (0.5 if is_canopy else 0.0),
            "oz_tiles": oz - (0.5 if is_canopy else 0.0),
            "use_shadow": use_shadow,
            "raw_png": str(raw_dir / f"item_{spec.chd_id}.png"),
            "meta_json": str(raw_dir / f"item_{spec.chd_id}.json"),
        })

    ant_jobs: List[Dict[str, Any]] = []
    for south_id, cls_name in ANT_CLASS_BY_SOUTH.items():
        if only_set is not None and f"ant_{cls_name}" not in only_set and cls_name not in only_set and str(south_id) not in only_set:
            continue
        glb_name = f"ant_{cls_name}_lod0.glb"
        glb_path = work_dir / glb_name
        glb_path.write_bytes(_strip_glb_animations(ant_pack[glb_name]))
        ne_id, e_id, se_id = ANT_FACES[south_id]
        face_ids = {"S": south_id, "NE": ne_id, "E": e_id, "SE": se_id}
        ant_jobs.append({
            "kind": "ant",
            "cls": cls_name,
            "south_id": south_id,
            "face_ids": face_ids,
            "glb_path": str(glb_path),
            "scale": ANT_BASE_SCALE * ANT_CLASS_SCALE_MUL[cls_name],
            "raw_dir": str(raw_dir),
        })

    manifest = {
        "px_per_tile": int(BASE_CELL * atlas_scale * ssaa),
        "atlas_px_per_tile": int(BASE_CELL * atlas_scale),
        "item_jobs": item_jobs,
        "ant_jobs": ant_jobs,
    }
    manifest_path = work_dir / "render_manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    return manifest_path


# ---------------------------------------------------------------------------
# Stage 3 (inside Blender): Persistent Cycles Metal GPU 53-deg Ortho Renderer
# ---------------------------------------------------------------------------

def _blender_init_persistent_scene(bpy_mod, samples: int):
    from mathutils import Vector

    bpy_mod.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy_mod.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.samples = int(samples)
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.adaptive_threshold = 0.025
    sc.cycles.use_denoising = True
    sc.cycles.seed = 20260405
    sc.cycles.max_bounces = 4
    sc.cycles.diffuse_bounces = 2
    sc.cycles.glossy_bounces = 2
    sc.cycles.transmission_bounces = 4
    sc.cycles.transparent_max_bounces = 6

    try:
        prefs = bpy_mod.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "METAL"
        prefs.get_devices()
        has_metal = any(d.type == "METAL" for d in prefs.devices)
        for d in prefs.devices:
            d.use = d.type == "METAL"
        sc.cycles.device = "GPU" if has_metal else "CPU"
    except Exception:
        sc.cycles.device = "CPU"

    sc.render.resolution_percentage = 100
    sc.render.pixel_aspect_x = 1.0
    sc.render.pixel_aspect_y = SIN_ELEV  # exact 1:1 square ground tiles under 53-deg ortho!
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"
    sc.render.image_settings.color_depth = "8"

    try:
        sc.view_settings.view_transform = "AgX"
        sc.view_settings.look = "AgX - Punchy"
    except Exception:
        sc.view_settings.view_transform = "Filmic"
        sc.view_settings.look = "Medium High Contrast"
    sc.view_settings.exposure = 0.14

    # Bright sunlit studio world (keeps shadow-catcher shadows subtle & clean, ~25% opacity)
    world = bpy_mod.data.worlds.new("MapAtlas3DWorld")
    sc.world = world
    world.use_nodes = True
    nt = world.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputWorld")
    bg = nt.nodes.new("ShaderNodeBackground")
    bg.inputs["Strength"].default_value = 0.62
    tc = nt.nodes.new("ShaderNodeTexCoord")
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    elems = ramp.color_ramp.elements
    elems[0].position, elems[0].color = 0.0, (0.34, 0.30, 0.25, 1.0)
    elems.new(0.45).color = (0.58, 0.68, 0.80, 1.0)
    elems[2].position, elems[2].color = 0.88, (0.94, 0.96, 1.0, 1.0)
    nt.links.new(tc.outputs["Generated"], sep.inputs["Vector"])
    nt.links.new(sep.outputs["Z"], ramp.inputs["Fac"])
    nt.links.new(ramp.outputs["Color"], bg.inputs["Color"])
    nt.links.new(bg.outputs["Background"], out.inputs["Surface"])

    # Scale-invariant directional SUN rig matching terrain_3d daylight angle!
    def add_sun(name: str, direction: Tuple[float, float, float], energy: float, color: Tuple[float, float, float], angle_deg: float, cast_shadow: bool):
        ldata = bpy_mod.data.lights.new(name=name, type="SUN")
        ldata.energy = energy
        ldata.color = color
        ldata.angle = math.radians(angle_deg)
        ldata.use_shadow = cast_shadow
        lobj = bpy_mod.data.objects.new(name=name, object_data=ldata)
        sc.collection.objects.link(lobj)
        lobj.location = (0.0, 0.0, 10.0)
        dvec = Vector(direction).normalized()
        lobj.rotation_euler = (-dvec).to_track_quat("-Z", "Y").to_euler()
        return lobj

    # Key sun from upper-left-front (Blender: -X left, -Y south/front, +Z up)
    add_sun("AtlasKeySun", (-0.42, -0.34, 0.84), energy=3.35, color=(1.0, 0.96, 0.88), angle_deg=14.0, cast_shadow=True)
    # Cool sky fill from opposite right
    add_sun("AtlasSkyFill", (0.62, -0.35, 0.70), energy=1.05, color=(0.76, 0.88, 1.0), angle_deg=35.0, cast_shadow=False)
    # Crisp warm back rim for separation on dark mud & light sand
    add_sun("AtlasWarmRim", (0.28, 0.78, 0.56), energy=1.35, color=(1.0, 0.95, 0.84), angle_deg=24.0, cast_shadow=False)
    # Soft under-bounce so undersides stay legible
    add_sun("AtlasBounce", (0.0, -0.45, -0.89), energy=0.45, color=(1.0, 0.92, 0.80), angle_deg=45.0, cast_shadow=False)

    # Orthographic 53-deg camera
    cam_data = bpy_mod.data.cameras.new("AtlasOrthoCam")
    cam_data.type = "ORTHO"
    cam_data.sensor_fit = "HORIZONTAL"
    cam_data.clip_start = 0.05
    cam_data.clip_end = 200.0
    cam_obj = bpy_mod.data.objects.new("AtlasOrthoCam", cam_data)
    sc.collection.objects.link(cam_obj)
    cam_dir = Vector((0.0, -COS_ELEV, SIN_ELEV)).normalized()
    cam_obj.rotation_euler = (-cam_dir).to_track_quat("-Z", "Y").to_euler()
    sc.camera = cam_obj

    # Reusable subtle shadow-catcher ground plane at Z=0
    bpy_mod.ops.mesh.primitive_plane_add(size=40.0, location=(0.0, 0.0, -0.001))
    floor_obj = bpy_mod.context.active_object
    floor_obj.name = "AtlasShadowFloor"
    floor_obj.is_shadow_catcher = True
    floor_obj.hide_render = True

    perm_objs = set(bpy_mod.data.objects)
    perm_meshes = set(bpy_mod.data.meshes)
    perm_mats = set(bpy_mod.data.materials)
    return cam_obj, floor_obj, perm_objs, perm_meshes, perm_mats


def _blender_cleanup_temp(bpy_mod, perm_objs, perm_meshes, perm_mats) -> None:
    for obj in list(bpy_mod.data.objects):
        if obj not in perm_objs:
            bpy_mod.data.objects.remove(obj, do_unlink=True)
    for m in list(bpy_mod.data.meshes):
        if m not in perm_meshes and m.users == 0:
            bpy_mod.data.meshes.remove(m)
    for mat in list(bpy_mod.data.materials):
        if mat not in perm_mats and mat.users == 0:
            bpy_mod.data.materials.remove(mat)
    for act in list(bpy_mod.data.actions):
        if act.users == 0:
            bpy_mod.data.actions.remove(act)


def _blender_set_mat_base_rgb(mat, linear_rgb: Tuple[float, float, float]) -> None:
    if not mat.use_nodes or mat.node_tree is None:
        return
    nt = mat.node_tree
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        return
    bc_in = bsdf.inputs.get("Base Color")
    if bc_in is None:
        return
    rgba = (linear_rgb[0], linear_rgb[1], linear_rgb[2], 1.0)
    if not bc_in.is_linked:
        bc_in.default_value = rgba
        return
    src_node = bc_in.links[0].from_node
    if src_node.type == "MIX":
        if src_node.name == "TeamTintMul":
            src_node.inputs[7].default_value = rgba
            return
        for inp in src_node.inputs:
            if inp.type == "RGBA" and not inp.is_linked:
                inp.default_value = rgba
                return
    mul = nt.nodes.new("ShaderNodeMix")
    mul.name = "TeamTintMul"
    mul.data_type = "RGBA"
    mul.blend_type = "MULTIPLY"
    mul.inputs["Factor"].default_value = 1.0
    nt.links.new(bc_in.links[0].from_socket, mul.inputs[6])
    mul.inputs[7].default_value = rgba
    nt.links.new(mul.outputs[2], bc_in)


def _blender_polish_imported_materials(bpy_mod, perm_mats, team: Optional[str] = None) -> None:
    palette = TEAM_PALETTES_SRGB.get(team) if team else None
    for mat in bpy_mod.data.materials:
        if mat in perm_mats or not mat.use_nodes or mat.node_tree is None:
            continue
        nt = mat.node_tree
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        out = next((n for n in nt.nodes if n.type == "OUTPUT_MATERIAL"), None)
        if bsdf is None or out is None:
            continue
        base_name = mat.name.split(".")[0]

        if palette is not None and base_name in palette:
            srgb = palette[base_name]
            lin = (_srgb_to_linear(srgb[0]), _srgb_to_linear(srgb[1]), _srgb_to_linear(srgb[2]))
            _blender_set_mat_base_rgb(mat, lin)

        if base_name in ("chitin_team", "chitin_dark"):
            if "Coat Weight" in bsdf.inputs:
                bsdf.inputs["Coat Weight"].default_value = 0.42 if team == "black" else 0.26
            if "Coat Roughness" in bsdf.inputs:
                bsdf.inputs["Coat Roughness"].default_value = 0.16 if team == "black" else 0.22
            if "Specular IOR Level" in bsdf.inputs:
                bsdf.inputs["Specular IOR Level"].default_value = 0.65 if team == "black" else 0.54
        elif base_name == "eye_catchlight":
            if "Emission Color" in bsdf.inputs:
                bsdf.inputs["Emission Color"].default_value = (1.0, 0.99, 0.97, 1.0)
            if "Emission Strength" in bsdf.inputs:
                bsdf.inputs["Emission Strength"].default_value = 2.0
        elif base_name in ("item_fire_volume", "item_flame_core", "item_flame_spark", "item_spark_volume"):
            if "Emission Strength" in bsdf.inputs:
                bsdf.inputs["Emission Strength"].default_value = 2.4
        elif base_name in ("glass_clear", "glass_tinted"):
            if base_name == "glass_tinted":
                alpha_in = bsdf.inputs.get("Alpha")
                if alpha_in is not None:
                    if alpha_in.is_linked and alpha_in.links[0].from_node.type == "MATH":
                        for inp in alpha_in.links[0].from_node.inputs:
                            if not inp.is_linked:
                                inp.default_value = 0.34
                                break
                    elif not alpha_in.is_linked:
                        alpha_in.default_value = 0.34
            # Only add shadow-ray pass-through once per material
            if not any(n.type == "LIGHT_PATH" for n in nt.nodes):
                lp = nt.nodes.new("ShaderNodeLightPath")
                transp = nt.nodes.new("ShaderNodeBsdfTransparent")
                mix_sh = nt.nodes.new("ShaderNodeMixShader")
                nt.links.new(lp.outputs["Is Shadow Ray"], mix_sh.inputs["Fac"])
                nt.links.new(bsdf.outputs["BSDF"], mix_sh.inputs[1])
                nt.links.new(transp.outputs["BSDF"], mix_sh.inputs[2])
                nt.links.new(mix_sh.outputs["Shader"], out.inputs["Surface"])


def _blender_is_weather_obj(obj) -> bool:
    cur = obj
    while cur is not None:
        if cur.name.lower().startswith("weather_"):
            return True
        cur = cur.parent
    return False


def _blender_prune_imported_helpers(bpy_mod, perm_objs) -> List[Any]:
    bpy_mod.context.view_layer.update()
    to_remove = []
    for obj in list(bpy_mod.data.objects):
        if obj in perm_objs:
            continue
        low = obj.name.lower()
        s = obj.matrix_world.to_scale()
        if (
            _blender_is_weather_obj(obj)
            or "emitter" in low
            or "socket" in low
            or min(abs(s.x), abs(s.y), abs(s.z)) < 0.005
        ):
            to_remove.append(obj)
    for obj in to_remove:
        bpy_mod.data.objects.remove(obj, do_unlink=True)
    bpy_mod.context.view_layer.update()
    return [o for o in bpy_mod.data.objects if o not in perm_objs]


def _blender_collect_imported_world_verts(bpy_mod, perm_objs):
    import numpy as np

    depsgraph = bpy_mod.context.evaluated_depsgraph_get()
    chunks = []
    for obj in bpy_mod.data.objects:
        if obj in perm_objs or obj.type != "MESH" or obj.hide_render:
            continue
        ev = obj.evaluated_get(depsgraph)
        mesh = ev.to_mesh()
        try:
            nv = len(mesh.vertices)
            if nv == 0:
                continue
            co = np.empty(nv * 3, dtype=np.float64)
            mesh.vertices.foreach_get("co", co)
            pts = co.reshape(nv, 3)
            mat = np.array(ev.matrix_world, dtype=np.float64)
            chunks.append(pts @ mat[:3, :3].T + mat[:3, 3])
        finally:
            ev.to_mesh_clear()
    if not chunks:
        raise RuntimeError("No visible mesh vertices after GLB import")
    return np.concatenate(chunks, axis=0)


def _blender_frame_and_render_ortho(
    bpy_mod,
    cam_obj,
    floor_obj,
    perm_objs,
    *,
    ox_tiles: float,
    oz_tiles: float,
    px_per_tile: int,
    use_shadow: bool,
    raw_png: Path,
) -> Dict[str, Any]:
    from mathutils import Vector

    sc = bpy_mod.context.scene
    verts = _blender_collect_imported_world_verts(bpy_mod, perm_objs)
    # In Blender: x_b = x_g, y_b = -z_g, z_b = y_g.
    # Projected screen-tile coords (relative to model origin):
    #   px = x_b
    #   py = (-y_b) - K_LIFT * z_b
    px = verts[:, 0]
    py = (-verts[:, 1]) - K_LIFT * verts[:, 2]
    px_min, px_max = float(px.min()), float(px.max())
    py_min, py_max = float(py.min()), float(py.max())

    # Padding around vertices (extra on right/bottom when contact shadow is active)
    pad_l = 0.08
    pad_t = 0.08
    pad_r = 0.30 if use_shadow else 0.08
    pad_b = 0.24 if use_shadow else 0.08

    bx0 = px_min - pad_l
    bx1 = px_max + pad_r
    by0 = py_min - pad_t
    by1 = py_max + pad_b

    res_x = max(16, int(math.ceil((bx1 - bx0) * px_per_tile)))
    res_y = max(16, int(math.ceil((by1 - by0) * px_per_tile)))
    # Ensure even dimensions for exact 2x SSAA downscaling
    if res_x % 2:
        res_x += 1
    if res_y % 2:
        res_y += 1

    span_x = res_x / float(px_per_tile)
    span_y = res_y / float(px_per_tile)
    cx = 0.5 * (bx0 + bx1)
    cy = 0.5 * (by0 + by1)

    # Target point on ground plane Z=0 projecting to (cx, cy): (cx, -cy, 0)
    cam_dir = Vector((0.0, -COS_ELEV, SIN_ELEV)).normalized()
    target = Vector((cx, -cy, 0.0))
    cam_obj.location = target + cam_dir * 30.0
    cam_obj.data.ortho_scale = span_x

    sc.render.resolution_x = res_x
    sc.render.resolution_y = res_y
    floor_obj.hide_render = not use_shadow
    sc.render.filepath = str(raw_png)
    bpy_mod.ops.render.render(write_still=True)

    return {
        "tile_x_left": ox_tiles + cx - 0.5 * span_x,
        "tile_y_top": oz_tiles + cy - 0.5 * span_y,
        "raw_w": res_x,
        "raw_h": res_y,
    }


def _blender_render_manifest(manifest_path: Path, samples: int) -> None:
    import bpy

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    px_per_tile = int(manifest["px_per_tile"])
    item_jobs = manifest["item_jobs"]
    ant_jobs = manifest["ant_jobs"]

    cam_obj, floor_obj, perm_objs, perm_meshes, perm_mats = _blender_init_persistent_scene(bpy, samples)
    sc = bpy.context.scene

    # 1. Render all map items
    for idx, job in enumerate(item_jobs, start=1):
        _blender_cleanup_temp(bpy, perm_objs, perm_meshes, perm_mats)
        bpy.ops.import_scene.gltf(filepath=job["glb_path"])
        imported = _blender_prune_imported_helpers(bpy, perm_objs)
        _blender_polish_imported_materials(bpy, perm_mats, team=None)

        # Wrap top-level imported nodes in a clean holder so scaling & grounding is exact
        holder = bpy.data.objects.new("ItemHolder", None)
        sc.collection.objects.link(holder)
        for obj in imported:
            if obj.parent is None:
                obj.parent = holder
        s = float(job["scale"])
        holder.scale = (s, s, s)
        bpy.context.view_layer.update()

        verts = _blender_collect_imported_world_verts(bpy, perm_objs)
        min_z = float(verts[:, 2].min())
        holder.location = (0.0, 0.0, -min_z)
        bpy.context.view_layer.update()

        meta = _blender_frame_and_render_ortho(
            bpy,
            cam_obj,
            floor_obj,
            perm_objs,
            ox_tiles=float(job["ox_tiles"]),
            oz_tiles=float(job["oz_tiles"]),
            px_per_tile=px_per_tile,
            use_shadow=bool(job["use_shadow"]),
            raw_png=Path(job["raw_png"]),
        )
        Path(job["meta_json"]).write_text(json.dumps(meta), encoding="utf-8")
        if idx == 1 or idx % 25 == 0 or idx == len(item_jobs):
            print(f"[blender items {idx}/{len(item_jobs)}] {job['id']} ({job['chd_id']}) -> {meta['raw_w']}x{meta['raw_h']}", flush=True)

    # 2. Render all 6 ant classes x 4 facings x 4 teams (only 6 GLB imports total!)
    for idx, job in enumerate(ant_jobs, start=1):
        _blender_cleanup_temp(bpy, perm_objs, perm_meshes, perm_mats)
        bpy.ops.import_scene.gltf(filepath=job["glb_path"])
        imported = _blender_prune_imported_helpers(bpy, perm_objs)

        holder = bpy.data.objects.new("AntHolder", None)
        sc.collection.objects.link(holder)
        for obj in imported:
            if obj.parent is None:
                obj.parent = holder
        s = float(job["scale"])
        holder.scale = (s, s, s)
        bpy.context.view_layer.update()

        verts0 = _blender_collect_imported_world_verts(bpy, perm_objs)
        min_z = float(verts0[:, 2].min())
        holder.location = (0.0, 0.0, -min_z)
        bpy.context.view_layer.update()

        raw_dir = Path(job["raw_dir"])
        face_ids: Dict[str, int] = job["face_ids"]
        for face_name, yaw_deg in ANT_FACING_YAWS:
            fid = int(face_ids[face_name])
            holder.rotation_euler = (0.0, 0.0, math.radians(yaw_deg))
            bpy.context.view_layer.update()
            for team in ANT_TEAMS:
                _blender_polish_imported_materials(bpy, perm_mats, team=team)
                sc.view_settings.exposure = 0.24 if team == "black" else 0.14
                out_png = raw_dir / f"ant_{fid}_{team}.png"
                meta = _blender_frame_and_render_ortho(
                    bpy,
                    cam_obj,
                    floor_obj,
                    perm_objs,
                    ox_tiles=0.0,
                    oz_tiles=ANT_GROUND_Z_OFFSET,
                    px_per_tile=px_per_tile,
                    use_shadow=False,
                    raw_png=out_png,
                )
                if team == "black":
                    (raw_dir / f"ant_{fid}.json").write_text(json.dumps(meta), encoding="utf-8")
        sc.view_settings.exposure = 0.14
        print(f"[blender ants {idx}/{len(ant_jobs)}] {job['cls']} (16 renders done)", flush=True)


# ---------------------------------------------------------------------------
# Stage 4: Premultiplied SSAA downscale, tight crop, shelf pack -> objects.png
# ---------------------------------------------------------------------------

def _premul_downscale(img, ssaa: int):
    """Premultiplied-alpha LANCZOS downscale by `ssaa` (zero dark edge haloing)."""
    import numpy as np
    from PIL import Image

    arr = np.asarray(img.convert("RGBA"), dtype=np.float32) / 255.0
    if ssaa > 1:
        w, h = max(1, img.width // ssaa), max(1, img.height // ssaa)
        pm = np.concatenate([arr[:, :, :3] * arr[:, :, 3:4], arr[:, :, 3:4]], axis=2)
        pm_img = Image.fromarray(np.clip(pm * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="RGBA")
        sm = np.asarray(pm_img.resize((w, h), Image.Resampling.LANCZOS), dtype=np.float32) / 255.0
        a = sm[:, :, 3:4]
        rgb = np.where(a > 1e-4, np.clip(sm[:, :, :3] / np.maximum(a, 1e-4), 0.0, 1.0), 0.0)
        u8 = np.clip(np.concatenate([rgb, a], axis=2) * 255.0 + 0.5, 0, 255).astype(np.uint8)
    else:
        u8 = np.clip(arr * 255.0 + 0.5, 0, 255).astype(np.uint8)
    # Clean near-zero shadow fringe
    u8[:, :, 3] = np.where(u8[:, :, 3] <= 4, 0, u8[:, :, 3])
    u8[u8[:, :, 3] == 0, :3] = 0
    return u8


def _crop_bbox(alpha_u8) -> Tuple[int, int, int, int]:
    import numpy as np

    ys, xs = np.nonzero(alpha_u8 > 5)
    if len(xs) == 0:
        return (0, 0, alpha_u8.shape[1], alpha_u8.shape[0])
    x0 = max(0, int(xs.min()) - 1)
    y0 = max(0, int(ys.min()) - 1)
    x1 = min(alpha_u8.shape[1], int(xs.max()) + 2)
    y1 = min(alpha_u8.shape[0], int(ys.max()) + 2)
    return (x0, y0, x1, y1)


class _RgbaShelfPacker:
    """Packs RGBA NumPy arrays with 2px transparent gutters into a compact sheet."""

    def __init__(self, width: int, pad: int = 2):
        self.width = int(width)
        self.pad = int(pad)
        self.x = pad
        self.y = pad
        self.shelf = 0
        self.placed: List[Tuple[str, int, int, int, int, Any]] = []

    def add(self, key: str, rgba) -> Tuple[int, int]:
        h, w = int(rgba.shape[0]), int(rgba.shape[1])
        if w + 2 * self.pad > self.width:
            raise RuntimeError(f"Sprite {key!r} width {w} exceeds sheet width {self.width}")
        if self.x + w + self.pad > self.width:
            self.x = self.pad
            self.y += self.shelf + self.pad
            self.shelf = 0
        px, py = self.x, self.y
        self.placed.append((key, px, py, w, h, rgba))
        self.x += w + self.pad
        self.shelf = max(self.shelf, h)
        return px, py

    def build(self):
        import numpy as np

        total_h = max(self.pad * 2, self.y + self.shelf + self.pad)
        canvas = np.zeros((total_h, self.width, 4), dtype=np.uint8)
        for _key, px, py, w, h, rgba in self.placed:
            canvas[py : py + h, px : px + w] = rgba
        return canvas


def _save_optimized_rgba_png(rgba_u8, out_png: Path, *, max_bytes: int = 3_550_000) -> int:
    import numpy as np
    from PIL import Image

    out_png.parent.mkdir(parents=True, exist_ok=True)
    img = Image.fromarray(rgba_u8, mode="RGBA")
    img.save(out_png, format="PNG", optimize=True, compress_level=9)
    # Gentle near-lossless step quantization only if sheet exceeds web size budget
    for rgb_step, a_step in ((2, 1), (3, 1), (4, 2), (6, 4), (8, 4), (8, 8)):
        if out_png.stat().st_size <= max_bytes:
            break
        q = rgba_u8.copy()
        q[:, :, :3] = np.clip(np.round(q[:, :, :3].astype(np.float32) / rgb_step) * rgb_step, 0, 255).astype(np.uint8)
        if a_step > 1:
            q[:, :, 3] = np.clip(np.round(q[:, :, 3].astype(np.float32) / a_step) * a_step, 0, 255).astype(np.uint8)
        q[q[:, :, 3] == 0, :3] = 0
        Image.fromarray(q, mode="RGBA").save(out_png, format="PNG", optimize=True, compress_level=9)
    return out_png.stat().st_size


def _pack_rendered_objects(
    manifest_path: Path,
    out_png: Path,
    *,
    ssaa: int = 2,
    sheet_width: int = 2048,
) -> Dict[str, Any]:
    import numpy as np
    from PIL import Image

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    atlas_ppt = int(manifest["atlas_px_per_tile"])

    # Collect cropped items: (key, chd_id, rgba, ox, oy, avg, extra_tag)
    sprites: List[Tuple[str, Any, int, int, int]] = []
    item_meta_map: Dict[str, Tuple[int, int, int]] = {}  # id_str -> (ox, oy, avg)
    ant_team_rgbas: Dict[int, Dict[str, Any]] = {}

    for job in manifest["item_jobs"]:
        chd_id = int(job["chd_id"])
        meta = json.loads(Path(job["meta_json"]).read_text(encoding="utf-8"))
        raw_img = Image.open(job["raw_png"]).convert("RGBA")
        u8 = _premul_downscale(raw_img, ssaa)
        x0, y0, x1, y1 = _crop_bbox(u8[:, :, 3])
        cropped = u8[y0:y1, x0:x1]
        ox = int(round(float(meta["tile_x_left"]) * atlas_ppt)) + x0
        oy = int(round(float(meta["tile_y_top"]) * atlas_ppt)) + y0
        avg = _average_hex_u8(cropped)
        sid = str(chd_id)
        item_meta_map[sid] = (ox, oy, avg)
        sprites.append((sid, cropped, ox, oy, avg))

    for job in manifest["ant_jobs"]:
        raw_dir = Path(job["raw_dir"])
        for face_name, _yaw in ANT_FACING_YAWS:
            fid = int(job["face_ids"][face_name])
            meta = json.loads((raw_dir / f"ant_{fid}.json").read_text(encoding="utf-8"))
            team_imgs: Dict[str, Any] = {}
            union_alpha = None
            for team in ANT_TEAMS:
                im = Image.open(raw_dir / f"ant_{fid}_{team}.png").convert("RGBA")
                u8 = _premul_downscale(im, ssaa)
                team_imgs[team] = u8
                union_alpha = u8[:, :, 3] if union_alpha is None else np.maximum(union_alpha, u8[:, :, 3])
            x0, y0, x1, y1 = _crop_bbox(union_alpha)
            ox = int(round(float(meta["tile_x_left"]) * atlas_ppt)) + x0
            oy = int(round(float(meta["tile_y_top"]) * atlas_ppt)) + y0

            ant_team_rgbas[fid] = {}
            for team in ANT_TEAMS:
                cropped = team_imgs[team][y0:y1, x0:x1]
                ant_team_rgbas[fid][team] = cropped
                if team == "black":
                    avg = _average_hex_u8(cropped)
                    sid = str(fid)
                    item_meta_map[sid] = (ox, oy, avg)
                    sprites.append((sid, cropped, ox, oy, avg))
                else:
                    sprites.append((f"ant_{fid}_{team}", cropped, ox, oy, 0))

    # Pack tallest-first for compact height (keep well under 4096x4096 for mobile Safari!)
    sprites.sort(key=lambda t: (-t[1].shape[0], -t[1].shape[1], t[0]))
    packer = _RgbaShelfPacker(sheet_width, pad=2)
    coords: Dict[str, Tuple[int, int, int, int]] = {}
    for key, rgba, _ox, _oy, _avg in sprites:
        px, py = packer.add(key, rgba)
        coords[key] = (px, py, int(rgba.shape[1]), int(rgba.shape[0]))
    canvas = packer.build()
    if canvas.shape[0] > 3800 and sheet_width < 2560:
        packer = _RgbaShelfPacker(2560, pad=2)
        coords.clear()
        for key, rgba, _ox, _oy, _avg in sprites:
            px, py = packer.add(key, rgba)
            coords[key] = (px, py, int(rgba.shape[1]), int(rgba.shape[0]))
        canvas = packer.build()

    byte_size = _save_optimized_rgba_png(canvas, out_png)

    items_json: Dict[str, List[int]] = {}
    for sid, (ox, oy, avg) in sorted(item_meta_map.items(), key=lambda kv: int(kv[0])):
        px, py, w, h = coords[sid]
        items_json[sid] = [px, py, w, h, ox, oy, avg]

    def _team_positions(fid: int) -> Dict[str, Any]:
        sid = str(fid)
        out_t: Dict[str, Any] = {"black": [coords[sid][0], coords[sid][1]]}
        for team in ("blue", "red", "green"):
            k = f"ant_{fid}_{team}"
            out_t[team] = [coords[k][0], coords[k][1]]
        return out_t

    ants_json = _team_positions(ANT) if str(ANT) in coords else {}
    ant_types_json: Dict[str, Any] = {}
    for ptile, aident in sorted(ANT_TYPES.items()):
        if str(aident) in coords:
            entry = _team_positions(aident)
            entry["id"] = aident
            ant_types_json[str(ptile)] = entry
    ant_faces_json: Dict[str, Any] = {}
    for _south, faces in sorted(ANT_FACES.items()):
        for fid in faces:
            if str(fid) in coords:
                ant_faces_json[str(fid)] = _team_positions(fid)

    return {
        "w": int(canvas.shape[1]),
        "h": int(canvas.shape[0]),
        "bytes": byte_size,
        "items": items_json,
        "ants": ants_json,
        "antTypes": ant_types_json,
        "antFaces": ant_faces_json,
    }


# ---------------------------------------------------------------------------
# Stage 5: Visual Verification Preview Composer (renders any .LVL with 3D atlas!)
# ---------------------------------------------------------------------------

def render_mapmaker_preview(atlas_dir: Path, lvl_path: Path, out_png: Path, *, cell_px: int = 24) -> None:
    """Compose a realistic Map Maker canvas render of `lvl_path` using our 3D atlas."""
    from PIL import Image, ImageDraw

    index = json.loads((atlas_dir / "atlas.json").read_text(encoding="utf-8"))
    g_img = Image.open(atlas_dir / index["ground"]["png"]).convert("RGBA")
    o_img = Image.open(atlas_dir / index["objects"]["png"]).convert("RGBA")
    scale = int(index.get("scale", 1))
    g_cell = BASE_CELL * scale
    g_first = int(index["ground"]["first"])
    g_count = int(index["ground"]["count"])
    g_cols = int(index["ground"]["columns"])
    items = index["objects"]["items"]

    node_code = r"""
const fs = require('fs');
const File = require('./web/front/mapmaker_file.js');
const Tiles = require('./web/front/mapmaker_tiles.js');
const Sprites = require('./web/front/mapmaker_sprites.js');
const index = JSON.parse(fs.readFileSync(process.argv[1], 'utf8'));
Tiles.setAnimations(index.names);
const bytes = new Uint8Array(fs.readFileSync(process.argv[2]));
const f = File.parse(bytes);
const tab = Tiles.tableOf(f);
const food = Sprites.foodTiles(f);
const ground = [];
const objs = [];
for (let r = 0; r < f.rows; r++) {
  for (let c = 0; c < f.columns; c++) {
    ground.push(Sprites.groundAnim(f, tab, r, c));
    const a = Sprites.objectAnim(f, tab, food, r, c);
    if (a >= 0) objs.push([r, c, a]);
  }
}
const ants = f.markers.map(m => ({
  row: m.row, col: m.column, team: m.team, antType: m.antType || 0, face: Sprites.face(m.row, m.column)
}));
console.log(JSON.stringify({
  rows: f.rows, cols: f.columns, defaultType: f.defaultType || 0,
  ground, objs, plants: f.plants || [], ants
}));
"""
    res = subprocess.run(
        ["node", "-e", node_code, str(atlas_dir / "atlas.json"), str(lvl_path)],
        cwd=str(REPO_ROOT),
        capture_output=True,
        text=True,
        check=True,
    )
    parsed = json.loads(res.stdout)
    cols = int(parsed["cols"])
    rows = int(parsed["rows"])
    canvas = Image.new("RGBA", (cols * cell_px, rows * cell_px), (11, 22, 18, 255))

    # 1. Ground layer
    tile_cache: Dict[int, Image.Image] = {}
    for idx_cell, anim_id in enumerate(parsed["ground"]):
        k = int(anim_id) - g_first
        if 0 <= k < g_count:
            if k not in tile_cache:
                sx = (k % g_cols) * g_cell
                sy = (k // g_cols) * g_cell
                tile_cache[k] = g_img.crop((sx, sy, sx + g_cell, sy + g_cell)).resize(
                    (cell_px, cell_px), Image.Resampling.LANCZOS
                )
            r, c = divmod(idx_cell, cols)
            canvas.paste(tile_cache[k], (c * cell_px, r * cell_px))

    # 2. Anchored Layer-2 objects + Block-2 food stages + Block-1 plants (exact mapmaker_sprites.js math!)
    ratio = cell_px / float(BASE_CELL * scale)

    def paste_item(anim_id: int, col_f: float, row_f: float) -> None:
        it = items.get(str(anim_id))
        if not it:
            return
        sx, sy, sw, sh, ox, oy = it[0], it[1], it[2], it[3], it[4], it[5]
        iw = max(1, int(round(sw * ratio)))
        ih = max(1, int(round(sh * ratio)))
        dx = int(round(col_f * cell_px + ox * ratio))
        dy = int(round(row_f * cell_px + oy * ratio))
        crop = o_img.crop((sx, sy, sx + sw, sy + sh)).resize((iw, ih), Image.Resampling.LANCZOS)
        canvas.alpha_composite(crop, (dx, dy))

    for r, c, anim_id in parsed["objs"]:
        paste_item(int(anim_id), float(c), float(r))

    for pl in parsed["plants"]:
        paste_item(int(pl["id"]), float(pl["column"]) + 0.5, float(pl["row"]) + 0.5)

    # 3. Starting ants with team foot rings & deterministic facing (exact mapmaker_sprites.js math!)
    team_rgb = {
        "green": (44, 176, 74),
        "red": (224, 58, 52),
        "blue": (52, 132, 240),
        "black": (34, 38, 46),
    }
    by_type = {1: 64, 2: 66, 3: 63, 4: 62, 5: 65}
    draw = ImageDraw.Draw(canvas, "RGBA")
    k1 = cell_px / float(BASE_CELL)
    def_spec = index["antTypes"].get(str(parsed["defaultType"])) if parsed["defaultType"] else None
    for m in parsed["ants"]:
        r, c, team = int(m["row"]), int(m["col"]), str(m["team"])
        cx = (c + 0.5) * cell_px
        ay = (r + 0.5) * cell_px
        cy = ay + 11.0 * k1
        rx, ry = 12.0 * k1, 5.5 * k1
        rgb = team_rgb.get(team, (200, 200, 200))
        draw.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=rgb + (72,))
        if team == "black":
            draw.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), outline=(244, 236, 226, 255), width=max(2, int(round(2.4 * k1)) + 2))
        draw.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), outline=rgb + (255,), width=max(2, int(round(2.4 * k1))))

        m_spec = index["antTypes"].get(str(by_type.get(m["antType"], 0))) if m["antType"] else None
        sid = m_spec["id"] if m_spec else (def_spec["id"] if def_spec else index["ant"])
        d = int(m["face"])
        b = 8 - d if d > 4 else d
        fid = 0 if b == 4 else index["faces"][str(sid)][b - 1]
        fit = items[str(fid or sid)]
        fsrc = index["antFaces"][str(fid)][team] if fid else (m_spec or def_spec or index["ants"])[team]
        crop = o_img.crop((fsrc[0], fsrc[1], fsrc[0] + fit[2], fsrc[1] + fit[3]))
        iw = max(1, int(round(fit[2] * ratio)))
        ih = max(1, int(round(fit[3] * ratio)))
        crop = crop.resize((iw, ih), Image.Resampling.LANCZOS)
        if d > 4 and fid:
            crop = crop.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            dx = int(round(cx + (scale - fit[4]) * ratio)) - iw
        else:
            dx = int(round(cx + fit[4] * ratio))
        dy = int(round(ay + fit[5] * ratio))
        canvas.alpha_composite(crop, (dx, dy))

    out_png.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(out_png, format="PNG", optimize=True)


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------

def build_map_atlas_3d(
    out_dir: Path = DEFAULT_OUT_DIR,
    *,
    models_dir: Path = DEFAULT_MODELS_DIR,
    catalog_path: Path = DEFAULT_CATALOG,
    blender_bin: Path = DEFAULT_BLENDER,
    atlas_scale: int = 2,
    ssaa: int = 2,
    samples: int = 24,
    ground_only: bool = False,
    only: Optional[Sequence[str]] = None,
    keep_tmp: bool = False,
) -> Dict[str, Any]:
    # Library guard: never write into Original-Ants or Community-Maps
    norm_parts = re.split(r"[\\/]", str(out_dir.resolve()))
    if any(p.lower() in ("original-ants", "community-maps") for p in norm_parts):
        raise SystemExit(f"map_atlas_3d: refusing to write into map library path {out_dir}")

    out_dir.mkdir(parents=True, exist_ok=True)
    tile_px = BASE_CELL * atlas_scale
    gw, gh, g_avg, g_bytes = build_ground_3d(models_dir, out_dir / "ground.png", tile_px=tile_px)
    print(f"[ground] {out_dir / 'ground.png'} ({gw}x{gh}, {g_bytes:,d} B, 239 tiles @ {tile_px}px)", flush=True)

    if ground_only:
        return {"ground.png": g_bytes}

    if not blender_bin.is_file():
        found = shutil.which("blender")
        if not found:
            raise FileNotFoundError(f"Blender executable not found at {blender_bin} or on PATH")
        blender_bin = Path(found)

    DEFAULT_TMP_ROOT.mkdir(parents=True, exist_ok=True)
    work_dir = Path(tempfile.mkdtemp(prefix="run_", dir=str(DEFAULT_TMP_ROOT)))
    try:
        manifest_path = _prepare_render_manifest(
            models_dir,
            work_dir,
            atlas_scale=atlas_scale,
            ssaa=ssaa,
            only=only,
        )
        cmd = [
            str(blender_bin),
            "--background",
            "--factory-startup",
            "--python",
            str(Path(__file__).resolve()),
            "--",
            "--blender-render",
            "--manifest",
            str(manifest_path),
            "--samples",
            str(samples),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(
                f"Blender render failed (code {res.returncode}):\n"
                f"STDOUT:\n{res.stdout[-2500:]}\nSTDERR:\n{res.stderr[-2500:]}"
            )
        for line in res.stdout.splitlines():
            if line.startswith("[blender"):
                print(" ", line, flush=True)

        packed = _pack_rendered_objects(manifest_path, out_dir / "objects.png", ssaa=ssaa)
        print(
            f"[objects] {out_dir / 'objects.png'} ({packed['w']}x{packed['h']} RGBA, "
            f"{packed['bytes']:,d} B, {len(packed['items'])} items)",
            flush=True,
        )

        index = {
            "v": 1,
            "scale": int(atlas_scale),
            "ground": {
                "png": "ground.png",
                "first": GROUND_FIRST,
                "count": GROUND_COUNT,
                "columns": GROUND_COLUMNS,
                "w": gw,
                "h": gh,
                "avg": g_avg,
            },
            "objects": {
                "png": "objects.png",
                "w": packed["w"],
                "h": packed["h"],
                "items": packed["items"],
            },
            "far": {},
            "names": _read_catalog_names(catalog_path),
            "ant": ANT,
            "ants": packed["ants"],
            "antTypes": packed["antTypes"],
            "faces": {str(k): list(v) for k, v in ANT_FACES.items()},
            "antFaces": packed["antFaces"],
        }
        atlas_text = json.dumps(index, sort_keys=True, separators=(",", ":"))
        (out_dir / "atlas.json").write_text(atlas_text, encoding="utf-8")
        a_bytes = len(atlas_text.encode("utf-8"))
        total_b = g_bytes + packed["bytes"] + a_bytes
        print(
            f"[atlas] {out_dir / 'atlas.json'} ({a_bytes:,d} B) | "
            f"TOTAL={total_b:,d} B ({total_b / (1024 * 1024):.2f} MiB)",
            flush=True,
        )
        return {
            "ground.png": g_bytes,
            "objects.png": packed["bytes"],
            "atlas.json": a_bytes,
            "total_bytes": total_b,
            "item_count": len(packed["items"]),
        }
    finally:
        if not keep_tmp:
            shutil.rmtree(work_dir, ignore_errors=True)
            try:
                if DEFAULT_TMP_ROOT.is_dir() and not any(DEFAULT_TMP_ROOT.iterdir()):
                    DEFAULT_TMP_ROOT.rmdir()
            except OSError:
                pass


def _parse_args(argv: Sequence[str]) -> argparse.Namespace:
    if "--" in argv:
        argv = argv[argv.index("--") + 1 :]
    p = argparse.ArgumentParser(description="Build 100% original 3D graphics atlas for Map Maker.")
    p.add_argument("out_dir", nargs="?", type=Path, default=DEFAULT_OUT_DIR)
    p.add_argument("--models-dir", type=Path, default=DEFAULT_MODELS_DIR)
    p.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    p.add_argument("--blender", type=Path, default=DEFAULT_BLENDER)
    p.add_argument("--scale", type=int, default=2)
    p.add_argument("--ssaa", type=int, default=2)
    p.add_argument("--samples", type=int, default=24)
    p.add_argument("--ground-only", action="store_true")
    p.add_argument("--only", nargs="*", default=None)
    p.add_argument("--keep-tmp", action="store_true")
    p.add_argument("--preview-map", type=Path, default=None)
    p.add_argument("--preview-out", type=Path, default=None)
    p.add_argument("--blender-render", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--manifest", type=Path, default=None, help=argparse.SUPPRESS)
    return p.parse_args(list(argv))


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    if args.blender_render:
        assert args.manifest is not None
        _blender_render_manifest(args.manifest, args.samples)
        return 0

    if args.preview_map is not None and args.preview_out is not None and not args.ground_only and args.only is None:
        if not (args.out_dir / "atlas.json").is_file():
            build_map_atlas_3d(
                args.out_dir,
                models_dir=args.models_dir,
                catalog_path=args.catalog,
                blender_bin=args.blender,
                atlas_scale=args.scale,
                ssaa=args.ssaa,
                samples=args.samples,
                keep_tmp=args.keep_tmp,
            )
        render_mapmaker_preview(args.out_dir, args.preview_map, args.preview_out)
        print(f"[preview] wrote {args.preview_out}")
        return 0

    only_list: Optional[List[str]] = None
    if args.only:
        only_list = [tok.strip() for item in args.only for tok in str(item).split(",") if tok.strip()]

    build_map_atlas_3d(
        args.out_dir,
        models_dir=args.models_dir,
        catalog_path=args.catalog,
        blender_bin=args.blender,
        atlas_scale=args.scale,
        ssaa=args.ssaa,
        samples=args.samples,
        ground_only=args.ground_only,
        only=only_list,
        keep_tmp=args.keep_tmp,
    )
    if args.preview_map is not None and args.preview_out is not None:
        render_mapmaker_preview(args.out_dir, args.preview_map, args.preview_out)
        print(f"[preview] wrote {args.preview_out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
