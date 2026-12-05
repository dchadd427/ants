#!/usr/bin/env python3
"""Generate the 15 Ants 3D high-DPI (64x64 RGBA) cursor PNGs into assets/ui_3d/cursors/.

Deterministic, zero-dependency on ants.chd or hud_art.
Each cursor is rendered at 256x256 (4x supersampled) with crisp obsidian halos,
burnished-gold or tactical-accent bevels, and downsampled cleanly to 64x64 RGBA.
"""

from __future__ import annotations

import math
from pathlib import Path
from typing import Iterable, Sequence, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

REPO_ROOT = Path(__file__).resolve().parents[2]
OUT_DIR = REPO_ROOT / "assets" / "ui_3d" / "cursors"
MASTER_SIZE = 256
FINAL_SIZE = 64

Point = Tuple[float, float]
ColorRGB = Tuple[int, int, int]


def add_drop_shadow(
    img: Image.Image,
    offset: Tuple[int, int] = (5, 7),
    radius: float = 6.0,
    opacity: int = 145,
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
    outer_stroke: int = 19,
    rim_stroke: int = 11,
    inner_highlight: Sequence[Point] | None = None,
) -> Image.Image:
    base = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(base).polygon(pts, fill=(8, 11, 16, 255))
    halo_mask = base.split()[3].filter(ImageFilter.MaxFilter(outer_stroke | 1))
    halo = Image.new("RGBA", (size, size), (7, 10, 15, 245))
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
        ImageDraw.Draw(hl).polygon(inner_highlight, fill=(255, 255, 255, 72))
        out = Image.alpha_composite(out, hl)

    return out


def render_normal(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (4, 4) in 64x64 => tip at (16, 16) in 256x256.
    ox, oy = 16, 16
    pts = [
        (ox, oy),
        (ox, oy + 184),
        (ox + 48, oy + 138),
        (ox + 80, oy + 204),
        (ox + 110, oy + 190),
        (ox + 78, oy + 124),
        (ox + 144, oy + 124),
    ]
    facet = [
        (ox + 10, oy + 18),
        (ox + 10, oy + 162),
        (ox + 50, oy + 122),
        (ox + 66, oy + 110),
    ]
    img = draw_poly_bevel(
        s,
        pts,
        fill_top=(46, 54, 68),
        fill_bot=(16, 20, 28),
        rim_top=(255, 232, 150),
        rim_bot=(196, 138, 42),
        outer_stroke=19,
        rim_stroke=11,
        inner_highlight=facet,
    )
    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    d.line([(ox + 8, oy + 14), (ox + 122, oy + 116)], fill=(255, 236, 170, 120), width=4)
    d.polygon([(ox, oy), (ox + 22, oy + 30), (ox + 6, oy + 38)], fill=(255, 250, 224, 210))
    d.line([(ox + 22, oy + 94), (ox + 40, oy + 78), (ox + 62, oy + 100)], fill=(244, 198, 96, 220), width=7)
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(7, 9), radius=7.0, opacity=150)


def render_select(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (32, 32) => center (128, 128).
    c = s // 2
    r = 82
    arm = 42
    thick = 18

    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)
    for sx in (-1, 1):
        for sy in (-1, 1):
            x0 = c + sx * r
            y0 = c + sy * r
            pts = [
                (x0 - sx * 6, y0),
                (x0 - sx * arm, y0),
                (x0 - sx * arm, y0 - sy * thick),
                (x0 - sx * thick, y0 - sy * thick),
                (x0 - sx * thick, y0 - sy * arm),
                (x0, y0 - sy * arm),
                (x0, y0 - sy * 6),
            ]
            dm.polygon(pts, fill=255)
    dm.polygon([(c, c - 14), (c + 14, c), (c, c + 14), (c - 14, c)], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(21))
    halo = Image.new("RGBA", (s, s), (7, 12, 16, 240))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (118, 255, 242), (24, 184, 196))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    for sx in (-1, 1):
        for sy in (-1, 1):
            x0 = c + sx * (r - 5)
            y0 = c + sy * (r - 5)
            d.line([(x0 - sx * 28, y0), (x0, y0), (x0, y0 - sy * 28)], fill=(230, 255, 255, 200), width=4)
    d.polygon([(c, c - 7), (c + 7, c), (c, c + 7), (c - 7, c)], fill=(255, 255, 255, 245))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(5, 7), radius=6.0, opacity=140)


def render_move(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (32, 32) => center (128, 128).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    r_out, r_in = 76, 58
    dm.ellipse([c - r_out, c - r_out, c + r_out, c + r_out], fill=255)
    dm.ellipse([c - r_in, c - r_in, c + r_in, c + r_in], fill=0)
    for rect in (
        [c - 16, c - r_out - 5, c + 16, c - r_in + 5],
        [c - 16, c + r_in - 5, c + 16, c + r_out + 5],
        [c - r_out - 5, c - 16, c - r_in + 5, c + 16],
        [c + r_in - 5, c - 16, c + r_out + 5, c + 16],
    ):
        dm.rectangle(rect, fill=0)

    chevrons = (
        [(c, c - 30), (c - 26, c - 74), (c - 12, c - 86), (c, c - 64), (c + 12, c - 86), (c + 26, c - 74)],
        [(c, c + 30), (c - 26, c + 74), (c - 12, c + 86), (c, c + 64), (c + 12, c + 86), (c + 26, c + 74)],
        [(c - 30, c), (c - 74, c - 26), (c - 86, c - 12), (c - 64, c), (c - 86, c + 12), (c - 74, c + 26)],
        [(c + 30, c), (c + 74, c - 26), (c + 86, c - 12), (c + 64, c), (c + 86, c + 12), (c + 74, c + 26)],
    )
    for pts in chevrons:
        dm.polygon(pts, fill=255)
    dm.ellipse([c - 11, c - 11, c + 11, c + 11], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(21))
    halo = Image.new("RGBA", (s, s), (6, 12, 10, 240))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (132, 255, 184), (28, 198, 108))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(ov).ellipse([c - 6, c - 6, c + 6, c + 6], fill=(245, 255, 248, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(5, 7), radius=6.0, opacity=140)


def render_attack(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (32, 32) => center (128, 128).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    dm.ellipse([c - 68, c - 68, c + 68, c + 68], fill=255)
    dm.ellipse([c - 50, c - 50, c + 50, c + 50], fill=0)

    blades = (
        [(c, c - 20), (c - 13, c - 52), (c - 8, c - 100), (c, c - 110), (c + 8, c - 100), (c + 13, c - 52)],
        [(c, c + 20), (c - 13, c + 52), (c - 8, c + 100), (c, c + 110), (c + 8, c + 100), (c + 13, c + 52)],
        [(c - 20, c), (c - 52, c - 13), (c - 100, c - 8), (c - 110, c), (c - 100, c + 8), (c - 52, c + 13)],
        [(c + 20, c), (c + 52, c - 13), (c + 100, c - 8), (c + 110, c), (c + 100, c + 8), (c + 52, c + 13)],
    )
    for b in blades:
        dm.polygon(b, fill=255)

    for sx in (-1, 1):
        for sy in (-1, 1):
            dm.polygon(
                [
                    (c + sx * 42, c + sy * 42),
                    (c + sx * 68, c + sy * 54),
                    (c + sx * 76, c + sy * 76),
                    (c + sx * 54, c + sy * 68),
                ],
                fill=255,
            )
    dm.ellipse([c - 10, c - 10, c + 10, c + 10], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(21))
    halo = Image.new("RGBA", (s, s), (16, 6, 8, 245))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (255, 112, 102), (206, 26, 44))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    d.line([(c, c - 96), (c, c - 36)], fill=(255, 224, 210, 210), width=4)
    d.line([(c, c + 96), (c, c + 36)], fill=(255, 224, 210, 210), width=4)
    d.line([(c - 96, c), (c - 36, c)], fill=(255, 224, 210, 210), width=4)
    d.line([(c + 96, c), (c + 36, c)], fill=(255, 224, 210, 210), width=4)
    d.ellipse([c - 6, c - 6, c + 6, c + 6], fill=(255, 248, 220, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(5, 7), radius=6.0, opacity=150)


def render_target(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (32, 32) => center (128, 128).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    r_o, r_i = 84, 64
    dm.polygon([(c, c - r_o), (c + r_o, c), (c, c + r_o), (c - r_o, c)], fill=255)
    dm.polygon([(c, c - r_i), (c + r_i, c), (c, c + r_i), (c - r_i, c)], fill=0)

    dm.ellipse([c - 34, c - 34, c + 34, c + 34], fill=255)
    dm.ellipse([c - 22, c - 22, c + 22, c + 22], fill=0)

    dm.rectangle([c - 7, c - 104, c + 7, c - 52], fill=255)
    dm.rectangle([c - 7, c + 52, c + 7, c + 104], fill=255)
    dm.rectangle([c - 104, c - 7, c - 52, c + 7], fill=255)
    dm.rectangle([c + 52, c - 7, c + 104, c + 7], fill=255)
    dm.ellipse([c - 9, c - 9, c + 9, c + 9], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(21))
    halo = Image.new("RGBA", (s, s), (14, 10, 6, 245))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (255, 232, 128), (226, 134, 24))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(ov).ellipse([c - 5, c - 5, c + 5, c + 5], fill=(255, 252, 235, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(5, 7), radius=6.0, opacity=145)


def render_food(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (32, 32) => center (128, 128).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    dm.ellipse([c - 84, c - 84, c + 84, c + 84], fill=255)
    dm.ellipse([c - 66, c - 66, c + 66, c + 66], fill=0)
    dm.rectangle([c - 28, c - 90, c + 28, c + 90], fill=0)
    dm.rectangle([c - 90, c - 28, c + 90, c + 28], fill=0)

    drop = [
        (c, c - 46),
        (c + 24, c - 8),
        (c + 34, c + 16),
        (c + 24, c + 38),
        (c, c + 48),
        (c - 24, c + 38),
        (c - 34, c + 16),
        (c - 24, c - 8),
    ]
    dm.polygon(drop, fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(21))
    halo = Image.new("RGBA", (s, s), (14, 10, 6, 245))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (255, 236, 132), (228, 152, 28))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    d.polygon([(c + 4, c - 44), (c + 32, c - 62), (c + 38, c - 42), (c + 12, c - 32)], fill=(76, 235, 148, 255))
    d.ellipse([c - 18, c - 4, c - 4, c + 16], fill=(255, 252, 224, 215))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(5, 7), radius=6.0, opacity=145)


def render_ping(s: int = MASTER_SIZE) -> Image.Image:
    # Hotspot at (32, 32) => center (128, 128).
    c = s // 2
    mask = Image.new("L", (s, s), 0)
    dm = ImageDraw.Draw(mask)

    dm.ellipse([c - 92, c - 92, c + 92, c + 92], fill=255)
    dm.ellipse([c - 78, c - 78, c + 78, c + 78], fill=0)

    dm.ellipse([c - 56, c - 56, c + 56, c + 56], fill=255)
    dm.ellipse([c - 42, c - 42, c + 42, c + 42], fill=0)

    dm.rectangle([c - 7, c - 108, c + 7, c - 66], fill=255)
    dm.rectangle([c - 7, c + 66, c + 7, c + 108], fill=255)
    dm.rectangle([c - 108, c - 7, c - 66, c + 7], fill=255)
    dm.rectangle([c + 66, c - 7, c + 108, c + 7], fill=255)

    dm.polygon([(c, c - 24), (c + 24, c), (c, c + 24), (c - 24, c)], fill=255)

    halo_mask = mask.filter(ImageFilter.MaxFilter(21))
    halo = Image.new("RGBA", (s, s), (6, 12, 18, 240))
    halo.putalpha(halo_mask)

    body = apply_linear_gradient(mask, (140, 232, 255), (36, 156, 248))
    img = Image.alpha_composite(halo, body)

    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(ov).polygon([(c, c - 12), (c + 12, c), (c, c + 12), (c - 12, c)], fill=(240, 252, 255, 255))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(5, 7), radius=6.0, opacity=140)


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


def render_scroll_arrow(angle_deg: float, hot_x_64: int, hot_y_64: int, s: int = MASTER_SIZE) -> Image.Image:
    # Local arrow shape anchored with tip at (0, 0) pointing North (-y), tail extending toward +y.
    # Placed so the rotated tip sits exactly on (hot_x_64 * 4, hot_y_64 * 4).
    tip = (hot_x_64 * (s / FINAL_SIZE), hot_y_64 * (s / FINAL_SIZE))
    local_pts = [
        (0.0, 0.0),       # tip (exact hotspot)
        (74.0, 88.0),     # right barb
        (30.0, 82.0),     # right stem top
        (36.0, 168.0),    # right stem bottom
        (0.0, 146.0),     # tail notch
        (-36.0, 168.0),   # left stem bottom
        (-30.0, 82.0),    # left stem top
        (-74.0, 88.0),    # left barb
    ]
    local_facet = [
        (0.0, 16.0),
        (-52.0, 78.0),
        (-18.0, 74.0),
        (-22.0, 146.0),
        (0.0, 132.0),
    ]
    local_chevron = [
        (0.0, 40.0),
        (25.0, 76.0),
        (0.0, 66.0),
        (-25.0, 76.0),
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
        outer_stroke=19,
        rim_stroke=11,
        inner_highlight=facet,
    )
    ov = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(ov).polygon(chev, fill=(255, 224, 120, 230))
    img = Image.alpha_composite(img, ov)
    return add_drop_shadow(img, offset=(4, 6), radius=5.5, opacity=140)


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
        ("scroll_n.png", render_scroll_arrow(0.0, 32, 6)),
        ("scroll_ne.png", render_scroll_arrow(45.0, 58, 6)),
        ("scroll_e.png", render_scroll_arrow(90.0, 58, 32)),
        ("scroll_se.png", render_scroll_arrow(135.0, 58, 58)),
        ("scroll_s.png", render_scroll_arrow(180.0, 32, 58)),
        ("scroll_sw.png", render_scroll_arrow(225.0, 6, 58)),
        ("scroll_w.png", render_scroll_arrow(270.0, 6, 32)),
        ("scroll_nw.png", render_scroll_arrow(315.0, 6, 6)),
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
    print(f"Generated {len(paths)} 64x64 RGBA cursors in {OUT_DIR}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
