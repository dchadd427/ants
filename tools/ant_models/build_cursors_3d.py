#!/usr/bin/env python3
"""Generate the 15 Ants 3D high-DPI (96x96 RGBA) cursor PNGs into assets/ui_3d/cursors/.

Deterministic, zero-dependency on ants.chd or hud_art.
Each cursor is rendered at 384x384 (4x supersampled) with crisp obsidian halos,
burnished-gold or tactical-accent bevels, and downsampled cleanly to 96x96 RGBA.
"""

from __future__ import annotations

import math
from pathlib import Path
from typing import Iterable, Sequence, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

REPO_ROOT = Path(__file__).resolve().parents[2]
OUT_DIR = REPO_ROOT / "assets" / "ui_3d" / "cursors"
MASTER_SIZE = 384
FINAL_SIZE = 96
S_REF = MASTER_SIZE / 256.0  # 1.5x scale from 256px reference coordinates

Point = Tuple[float, float]
ColorRGB = Tuple[int, int, int]


def sc(v: float) -> float:
    return v * S_REF


def sci(v: float) -> int:
    return int(round(v * S_REF))


def add_drop_shadow(
    img: Image.Image,
    offset: Tuple[int, int] = (7, 10),
    radius: float = 8.5,
    opacity: int = 150,
) -> Image.Image:
    w, h = img.size
    alpha = img.split()[3]
    shadow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sh_alpha = alpha.point(lambda p: int(p * opacity / 255))
    sh_layer = Image.new("RGBA", (w, h), (4, 6, 10, 255))
    sh_layer.putalpha(sh_alpha)
    shadow.paste(sh_layer, offset, sh_layer)
    shadow = shadow.filter(ImageFilter.GaussianBlur(radius=radius))
    return Image.alpha_composite(shadow, img)


def apply_linear_gradient(mask_img: Image.Image, c_top: ColorRGB, c_bot: ColorRGB) -> Image.Image:
    w, h = mask_img.size
    y = np.linspace(0.0, 1.0, h, dtype=np.float32)[:, None]
    r = (c_top[0] * (1.0 - y) + c_bot[0] * y).astype(np.uint8)
    g = (c_top[1] * (1.0 - y) + c_bot[1] * y).astype(np.uint8)
    b = (c_top[2] * (1.0 - y) + c_bot[2] * y).astype(np.uint8)
    rgb = np.stack(
        [np.repeat(r, w, axis=1), np.repeat(g, w, axis=1), np.repeat(b, w, axis=1)],
        axis=-1,
    )
    a = np.array(mask_img, dtype=np.uint8)
    return Image.fromarray(np.dstack([rgb, a]), "RGBA")


def draw_poly_bevel(
    size: int,
    pts: Sequence[Point],
    fill_top: ColorRGB,
    fill_bot: ColorRGB,
    rim_top: ColorRGB,
    rim_bot: ColorRGB,
    outer_stroke: int = 29,
    rim_stroke: int = 15,
    inner_highlight: Sequence[Point] | None = None,
    highlight_alpha: int = 72,
    halo_color: Tuple[int, int, int, int] = (7, 10, 15, 250),
) -> Image.Image:
    base = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(base).polygon(pts, fill=(8, 11, 16, 255))
    halo_mask = base.split()[3].filter(ImageFilter.MaxFilter(outer_stroke | 1))
    halo = Image.new("RGBA", (size, size), halo_color)
    halo.putalpha(halo_mask)

    rim_mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(rim_mask).polygon(pts, fill=255)
    rim_mask = rim_mask.filter(ImageFilter.MaxFilter(rim_stroke | 1))
    rim_layer = apply_linear_gradient(rim_mask, rim_top, rim_bot)

    body_mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(body_mask).polygon(pts, fill=255)
    body_layer = apply_linear_gradient(body_mask, fill_top, fill_bot)

    out = Image.alpha_composite(halo, rim_layer)
    out = Image.alpha_composite(out, body_layer)

    if inner_highlight is not None:
        hl = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        ImageDraw.Draw(hl).polygon(inner_highlight, fill=(255, 255, 255, highlight_alpha))
        out = Image.alpha_composite(out, hl)

    return out


def render_normal(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (6, 6) in 96x96 => tip at (24, 24) in 384x384.
    # High-contrast warm ivory-pearl fill (#FFF8E6 -> #F5E4BA), bold dark outer
    # silhouette outline for bright grass/sky, and crisp warm-gold inner trim
    # so it pops unmistakably over dark mud and shadows too.
    ox, oy = sc(16), sc(16)
    pts = [
        (ox, oy),
        (ox, oy + sc(184)),
        (ox + sc(48), oy + sc(138)),
        (ox + sc(80), oy + sc(204)),
        (ox + sc(110), oy + sc(190)),
        (ox + sc(78), oy + sc(124)),
        (ox + sc(144), oy + sc(124)),
    ]
    facet = [
        (ox + sc(10), oy + sc(18)),
        (ox + sc(10), oy + sc(158)),
        (ox + sc(48), oy + sc(122)),
        (ox + sc(66), oy + sc(108)),
    ]
    img = draw_poly_bevel(
        s,
        pts,
        fill_top=(255, 248, 230),   # #FFF8E6 warm ivory-pearl
        fill_bot=(245, 228, 186),   # #F5E4BA champagne-ivory
        rim_top=(246, 206, 98),     # warm burnished gold trim
        rim_bot=(196, 136, 36),
        outer_stroke=31,            # bold dark silhouette outline
        rim_stroke=15,              # crisp warm-gold inner trim
        inner_highlight=facet,
        highlight_alpha=125,
        halo_color=(10, 12, 16, 255),
    )
    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    # Clean ivory tip gleam only (no interior ornament/chevron)
    d.polygon([(ox, oy), (ox + sc(20), oy + sc(28)), (ox + sc(6), oy + sc(34))], fill=(255, 255, 250, 230))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(7), sci(9)), radius=sc(6.5), opacity=165)


def render_select(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (48, 48) => center (192, 192).
    c = s // 2
    r = sci(82)
    arm = sci(42)
    thick = sci(18)

    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)
    for sx in (-1, 1):
        for sy in (-1, 1):
            x0 = c + sx * r
            y0 = c + sy * r
            pts = [
                (x0 - sx * sci(6), y0),
                (x0 - sx * arm, y0),
                (x0 - sx * arm, y0 - sy * thick),
                (x0 - sx * thick, y0 - sy * thick),
                (x0 - sx * thick, y0 - sy * arm),
                (x0, y0 - sy * arm),
                (x0, y0 - sy * sci(6)),
            ]
            dm.polygon(pts, fill=255)
    pip = sci(14)
    dm.polygon([(c, c - pip), (c + pip, c), (c, c + pip), (c - pip, c)], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(31))
    halo = Image.new("RGBA", (s, s), (7, 12, 16, 245))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (118, 255, 242), (24, 184, 196))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    for sx in (-1, 1):
        for sy in (-1, 1):
            x0 = c + sx * (r - sci(5))
            y0 = c + sy * (r - sci(5))
            d.line([(x0 - sx * sci(28), y0), (x0, y0), (x0, y0 - sy * sci(28))], fill=(230, 255, 255, 200), width=sci(4))
    pip_in = sci(7)
    d.polygon([(c, c - pip_in), (c + pip_in, c), (c, c + pip_in), (c - pip_in, c)], fill=(255, 255, 255, 245))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(5), sci(7)), radius=sc(6.0), opacity=145)


def render_move(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (48, 48) => center (192, 192).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    r_out, r_in = sci(76), sci(58)
    dm.ellipse([c - r_out, c - r_out, c + r_out, c + r_out], fill=255)
    dm.ellipse([c - r_in, c - r_in, c + r_in, c + r_in], fill=0)
    n_half = sci(16)
    pad = sci(5)
    for rect in (
        [c - n_half, c - r_out - pad, c + n_half, c - r_in + pad],
        [c - n_half, c + r_in - pad, c + n_half, c + r_out + pad],
        [c - r_out - pad, c - n_half, c - r_in + pad, c + n_half],
        [c + r_in - pad, c - n_half, c + r_out + pad, c + n_half],
    ):
        dm.rectangle(rect, fill=0)

    chevrons = (
        [(c, c - sci(30)), (c - sci(26), c - sci(74)), (c - sci(12), c - sci(86)), (c, c - sci(64)), (c + sci(12), c - sci(86)), (c + sci(26), c - sci(74))],
        [(c, c + sci(30)), (c - sci(26), c + sci(74)), (c - sci(12), c + sci(86)), (c, c + sci(64)), (c + sci(12), c + sci(86)), (c + sci(26), c + sci(74))],
        [(c - sci(30), c), (c - sci(74), c - sci(26)), (c - sci(86), c - sci(12)), (c - sci(64), c), (c - sci(86), c + sci(12)), (c - sci(74), c + sci(26))],
        [(c + sci(30), c), (c + sci(74), c - sci(26)), (c + sci(86), c - sci(12)), (c + sci(64), c), (c + sci(86), c + sci(12)), (c + sci(74), c + sci(26))],
    )
    for pts in chevrons:
        dm.polygon(pts, fill=255)
    dot = sci(11)
    dm.ellipse([c - dot, c - dot, c + dot, c + dot], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(31))
    halo = Image.new("RGBA", (s, s), (6, 12, 10, 245))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (132, 255, 184), (28, 198, 108))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    dot_in = sci(6)
    ImageDraw.Draw(ov).ellipse([c - dot_in, c - dot_in, c + dot_in, c + dot_in], fill=(245, 255, 248, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(5), sci(7)), radius=sc(6.0), opacity=145)


def render_attack(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (48, 48) => center (192, 192).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    r_o, r_i = sci(68), sci(50)
    dm.ellipse([c - r_o, c - r_o, c + r_o, c + r_o], fill=255)
    dm.ellipse([c - r_i, c - r_i, c + r_i, c + r_i], fill=0)

    blades = (
        [(c, c - sci(20)), (c - sci(13), c - sci(52)), (c - sci(8), c - sci(100)), (c, c - sci(110)), (c + sci(8), c - sci(100)), (c + sci(13), c - sci(52))],
        [(c, c + sci(20)), (c - sci(13), c + sci(52)), (c - sci(8), c + sci(100)), (c, c + sci(110)), (c + sci(8), c + sci(100)), (c + sci(13), c + sci(52))],
        [(c - sci(20), c), (c - sci(52), c - sci(13)), (c - sci(100), c - sci(8)), (c - sci(110), c), (c - sci(100), c + sci(8)), (c - sci(52), c + sci(13))],
        [(c + sci(20), c), (c + sci(52), c - sci(13)), (c + sci(100), c - sci(8)), (c + sci(110), c), (c + sci(100), c + sci(8)), (c + sci(52), c + sci(13))],
    )
    for b in blades:
        dm.polygon(b, fill=255)

    for sx in (-1, 1):
        for sy in (-1, 1):
            dm.polygon(
                [
                    (c + sx * sci(42), c + sy * sci(42)),
                    (c + sx * sci(68), c + sy * sci(54)),
                    (c + sx * sci(76), c + sy * sci(76)),
                    (c + sx * sci(54), c + sy * sci(68)),
                ],
                fill=255,
            )
    dot = sci(10)
    dm.ellipse([c - dot, c - dot, c + dot, c + dot], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(31))
    halo = Image.new("RGBA", (s, s), (16, 6, 8, 250))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (255, 112, 102), (206, 26, 44))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    w = sci(4)
    d.line([(c, c - sci(96)), (c, c - sci(36))], fill=(255, 224, 210, 210), width=w)
    d.line([(c, c + sci(96)), (c, c + sci(36))], fill=(255, 224, 210, 210), width=w)
    d.line([(c - sci(96), c), (c - sci(36), c)], fill=(255, 224, 210, 210), width=w)
    d.line([(c + sci(96), c), (c + sci(36), c)], fill=(255, 224, 210, 210), width=w)
    dot_in = sci(6)
    d.ellipse([c - dot_in, c - dot_in, c + dot_in, c + dot_in], fill=(255, 248, 220, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(5), sci(7)), radius=sc(6.0), opacity=150)


def render_target(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (48, 48) => center (192, 192).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    r_o, r_i = sci(84), sci(64)
    dm.polygon([(c, c - r_o), (c + r_o, c), (c, c + r_o), (c - r_o, c)], fill=255)
    dm.polygon([(c, c - r_i), (c + r_i, c), (c, c + r_i), (c - r_i, c)], fill=0)

    ri_o, ri_i = sci(34), sci(22)
    dm.ellipse([c - ri_o, c - ri_o, c + ri_o, c + ri_o], fill=255)
    dm.ellipse([c - ri_i, c - ri_i, c + ri_i, c + ri_i], fill=0)

    tw = sci(7)
    dm.rectangle([c - tw, c - sci(104), c + tw, c - sci(52)], fill=255)
    dm.rectangle([c - tw, c + sci(52), c + tw, c + sci(104)], fill=255)
    dm.rectangle([c - sci(104), c - tw, c - sci(52), c + tw], fill=255)
    dm.rectangle([c + sci(52), c - tw, c + sci(104), c + tw], fill=255)
    dot = sci(9)
    dm.ellipse([c - dot, c - dot, c + dot, c + dot], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(31))
    halo = Image.new("RGBA", (s, s), (14, 10, 6, 250))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (255, 232, 128), (226, 134, 24))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    dot_in = sci(5)
    ImageDraw.Draw(ov).ellipse([c - dot_in, c - dot_in, c + dot_in, c + dot_in], fill=(255, 252, 235, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(5), sci(7)), radius=sc(6.0), opacity=145)


def render_food(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (48, 48) => center (192, 192).
    # Classic domed crimson-and-gold lunchbox with arching brass handle,
    # bright gold center latch clasp, and bold dark outer outline.
    c = s // 2

    # 1. Build unified silhouette mask for bold dark outer outline
    sil = Image.new("L", (s, s), 0)
    ds = ImageDraw.Draw(sil)

    # Outer golden gathering corner brackets (subtle tactical framing)
    r_o, r_i = sci(102), sci(88)
    ds.ellipse([c - r_o, c - r_o, c + r_o, c + r_o], fill=255)
    ds.ellipse([c - r_i, c - r_i, c + r_i, c + r_i], fill=0)
    ds.rectangle([c - sci(46), c - sci(108), c + sci(46), c + sci(108)], fill=0)
    ds.rectangle([c - sci(108), c - sci(46), c + sci(108), c + sci(46)], fill=0)

    # Arching top handle
    h_box = [c - sci(30), c - sci(78), c + sci(30), c - sci(24)]
    h_in = [c - sci(18), c - sci(66), c + sci(18), c - sci(32)]
    handle_mask = Image.new("L", (s, s), 0)
    dh = ImageDraw.Draw(handle_mask)
    dh.ellipse(h_box, fill=255)
    dh.ellipse(h_in, fill=0)
    dh.rectangle([c - sci(34), c - sci(46), c + sci(34), c], fill=0)

    # Domed lid (rounded top arch)
    lid_mask = Image.new("L", (s, s), 0)
    dl = ImageDraw.Draw(lid_mask)
    dl.chord([c - sci(64), c - sci(56), c + sci(64), c + sci(36)], start=180, end=360, fill=255)
    dl.rectangle([c - sci(64), c - sci(12), c + sci(64), c + sci(4)], fill=255)

    # Base box (rounded bottom corners)
    base_mask = Image.new("L", (s, s), 0)
    db = ImageDraw.Draw(base_mask)
    db.rounded_rectangle([c - sci(64), c + sci(2), c + sci(64), c + sci(58)], radius=sci(12), fill=255)

    # Combine lunchbox parts into unified silhouette
    box_sil = Image.fromarray(
        np.maximum.reduce([np.array(handle_mask), np.array(lid_mask), np.array(base_mask)]),
        "L",
    )
    full_sil = Image.fromarray(np.maximum(np.array(sil), np.array(box_sil)), "L")

    # Bold dark outer silhouette halo
    halo_mask = full_sil.filter(ImageFilter.MaxFilter(27))
    halo = Image.new("RGBA", (s, s), (10, 8, 8, 252))
    halo.putalpha(halo_mask)

    # Gathering corner arcs in warm gold
    arcs_layer = apply_linear_gradient(sil, (255, 232, 128), (222, 148, 32))

    # Warm brass/gold handle
    handle_layer = apply_linear_gradient(handle_mask, (255, 236, 146), (206, 138, 32))

    # Rich crimson domed lid & deeper crimson base
    lid_layer = apply_linear_gradient(lid_mask, (248, 84, 76), (186, 26, 36))
    base_layer = apply_linear_gradient(base_mask, (196, 32, 40), (132, 16, 26))

    img = Image.alpha_composite(halo, arcs_layer)
    img = Image.alpha_composite(img, handle_layer)
    img = Image.alpha_composite(img, base_layer)
    img = Image.alpha_composite(img, lid_layer)

    # Crisp gold trim bands, horizontal seam, specular dome highlight, and center latch clasp
    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)

    # Specular gloss highlight along left-top of crimson dome
    d.arc(
        [c - sci(54), c - sci(48), c + sci(54), c + sci(26)],
        start=200,
        end=295,
        fill=(255, 224, 210, 175),
        width=sci(8),
    )

    # Vertical gold rib straps on left & right of lunchbox (clipped strictly to dome+base silhouette)
    straps = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d_st = ImageDraw.Draw(straps)
    for sx in (-1, 1):
        rx = c + sx * sci(36)
        d_st.rectangle([rx - sci(5), c - sci(56), rx + sci(5), c + sci(58)], fill=(238, 184, 62, 235))
        d_st.rectangle([rx - sci(2), c - sci(56), rx + sci(1), c + sci(58)], fill=(255, 240, 170, 200))
    st_arr = np.array(straps)
    box_body_mask = np.maximum(np.array(lid_mask), np.array(base_mask))
    st_arr[:, :, 3] = np.minimum(st_arr[:, :, 3], box_body_mask)
    ov = Image.alpha_composite(ov, Image.fromarray(st_arr, "RGBA"))
    d = ImageDraw.Draw(ov)

    # Horizontal gold belt seam between lid and base
    d.rectangle([c - sci(65), c - sci(5), c + sci(65), c + sci(9)], fill=(18, 12, 10, 245))
    d.rectangle([c - sci(63), c - sci(2), c + sci(63), c + sci(6)], fill=(246, 198, 74, 255))
    d.line([(c - sci(62), c - sci(1)), (c + sci(62), c - sci(1))], fill=(255, 244, 184, 230), width=sci(2))

    # Bright gold center latch clasp
    d.rounded_rectangle(
        [c - sci(16), c - sci(13), c + sci(16), c + sci(19)],
        radius=sci(5),
        fill=(18, 12, 10, 250),
    )
    d.rounded_rectangle(
        [c - sci(12), c - sci(9), c + sci(12), c + sci(15)],
        radius=sci(4),
        fill=(252, 212, 92, 255),
    )
    d.rounded_rectangle(
        [c - sci(7), c - sci(5), c + sci(7), c + sci(3)],
        radius=sci(2),
        fill=(255, 250, 218, 245),
    )
    # Dark keyhole notch on latch
    d.rectangle([c - sci(3), c + sci(5), c + sci(3), c + sci(11)], fill=(64, 36, 14, 235))

    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(5), sci(7)), radius=sc(6.0), opacity=155)


def render_ping(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (48, 48) => center (192, 192).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    r1_o, r1_i = sci(92), sci(78)
    dm.ellipse([c - r1_o, c - r1_o, c + r1_o, c + r1_o], fill=255)
    dm.ellipse([c - r1_i, c - r1_i, c + r1_i, c + r1_i], fill=0)

    r2_o, r2_i = sci(56), sci(42)
    dm.ellipse([c - r2_o, c - r2_o, c + r2_o, c + r2_o], fill=255)
    dm.ellipse([c - r2_i, c - r2_i, c + r2_i, c + r2_i], fill=0)

    tw = sci(7)
    dm.rectangle([c - tw, c - sci(108), c + tw, c - sci(66)], fill=255)
    dm.rectangle([c - tw, c + sci(66), c + tw, c + sci(108)], fill=255)
    dm.rectangle([c - sci(108), c - tw, c - sci(66), c + tw], fill=255)
    dm.rectangle([c + sci(66), c - tw, c + sci(108), c + tw], fill=255)

    d_o = sci(24)
    dm.polygon([(c, c - d_o), (c + d_o, c), (c, c + d_o), (c - d_o, c)], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(31))
    halo = Image.new("RGBA", (s, s), (6, 12, 18, 245))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (140, 232, 255), (36, 156, 248))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d_i = sci(12)
    ImageDraw.Draw(ov).polygon([(c, c - d_i), (c + d_i, c), (c, c + d_i), (c - d_i, c)], fill=(240, 252, 255, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(5), sci(7)), radius=sc(6.0), opacity=145)


def _transform_pts(pts: Iterable[Point], angle_deg: float, tip_xy: Point) -> list[Point]:
    rad = math.radians(angle_deg)
    ca, sa = math.cos(rad), math.sin(rad)
    tx, ty = tip_xy
    out: list[Point] = []
    for x, y in pts:
        rx = x * ca - y * sa
        ry = x * sa + y * ca
        out.append((tx + rx, ty + ry))
    return out


def render_scroll_arrow(angle_deg: float, hot_x_96: int, hot_y_96: int, s: int = MASTER_SIZE) -> Image.Image:
    # Local arrow shape anchored with tip at (0, 0) pointing North (-y), tail extending toward +y.
    # Placed so the rotated tip sits exactly on (hot_x_96 * 4, hot_y_96 * 4).
    tip = (hot_x_96 * (s / FINAL_SIZE), hot_y_96 * (s / FINAL_SIZE))
    local_pts = [
        (0.0, 0.0),
        (sc(74.0), sc(88.0)),
        (sc(30.0), sc(82.0)),
        (sc(36.0), sc(168.0)),
        (0.0, sc(146.0)),
        (sc(-36.0), sc(168.0)),
        (sc(-30.0), sc(82.0)),
        (sc(-74.0), sc(88.0)),
    ]
    local_facet = [
        (0.0, sc(16.0)),
        (sc(-52.0), sc(78.0)),
        (sc(-18.0), sc(74.0)),
        (sc(-22.0), sc(146.0)),
        (0.0, sc(132.0)),
    ]
    local_chevron = [
        (0.0, sc(40.0)),
        (sc(25.0), sc(76.0)),
        (0.0, sc(66.0)),
        (sc(-25.0), sc(76.0)),
    ]

    pts = _transform_pts(local_pts, angle_deg, tip)
    facet = _transform_pts(local_facet, angle_deg, tip)
    chev = _transform_pts(local_chevron, angle_deg, tip)

    img = draw_poly_bevel(
        s,
        pts,
        fill_top=(48, 58, 74),
        fill_bot=(16, 20, 28),
        rim_top=(255, 232, 146),
        rim_bot=(204, 142, 38),
        outer_stroke=29,
        rim_stroke=17,
        inner_highlight=facet,
    )
    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(ov).polygon(chev, fill=(255, 224, 120, 230))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(sci(4), sci(6)), radius=sc(5.5), opacity=145)


def build_all() -> list[Path]:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    specs: list[tuple[str, Image.Image]] = [
        ("normal.png", render_normal()),
        ("select.png", render_select()),
        ("move.png", render_move()),
        ("attack.png", render_attack()),
        ("target.png", render_target()),
        ("food.png", render_food()),
        ("ping.png", render_ping()),
        ("scroll_n.png", render_scroll_arrow(0.0, 48, 9)),
        ("scroll_ne.png", render_scroll_arrow(45.0, 87, 9)),
        ("scroll_e.png", render_scroll_arrow(90.0, 87, 48)),
        ("scroll_se.png", render_scroll_arrow(135.0, 87, 87)),
        ("scroll_s.png", render_scroll_arrow(180.0, 48, 87)),
        ("scroll_sw.png", render_scroll_arrow(225.0, 9, 87)),
        ("scroll_w.png", render_scroll_arrow(270.0, 9, 48)),
        ("scroll_nw.png", render_scroll_arrow(315.0, 9, 9)),
    ]

    written: list[Path] = []
    for filename, master in specs:
        out_img = master.resize((FINAL_SIZE, FINAL_SIZE), Image.Resampling.LANCZOS)
        out_path = OUT_DIR / filename
        out_img.save(out_path, format="PNG", optimize=True)
        written.append(out_path)
    return written


def main() -> int:
    paths = build_all()
    print(f"Generated {len(paths)} {FINAL_SIZE}x{FINAL_SIZE} RGBA cursors in {OUT_DIR}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
