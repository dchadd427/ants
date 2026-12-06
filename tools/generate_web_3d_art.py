#!/usr/bin/env python3
"""Generate 100% original 3D web art replacing all legacy 1998 sprites in `web/`.

Generates exclusively from our original Blender Cycles 3D renders, 3D PBR atlases,
3D map previews, 3D app icon, sculpted 3D logo, and SIL OFL fonts (ZERO 1998 pixels):
  - web/front/logo.png                 (sculpted 3D `ants!` logo)
  - web/favicon.png, web/favicon.ico   (3D app icon)
  - web/app/apple-touch-icon.png       (180x180 3D icon on dark obsidian backdrop)
  - web/app/icon-192.png               (192x192 3D icon)
  - web/app/icon-512.png               (512x512 3D icon)
  - web/app/icon-maskable-512.png      (512x512 safe-zone padded adaptive icon)
  - web/front/preview_*.png            (6 official 300x300 3D map previews)
  - web/front/clay.png                 (128x128 seamless procedural PBR backdrop tile)
  - web/front/ants.png                 (672x656 7x4 HiDPI animated 3D team ant sheet)
  - web/front/qh_quickhelp.png         (514x906 HiDPI 3D Quick Help guide card)
  - web/front/qh_power.png             (724x910 HiDPI 3D Power-Ups & Special Ants card)
"""
from __future__ import annotations

import colorsys
import hashlib
import json
import math
import re
import shutil
import sys
from pathlib import Path
from typing import Dict, List, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

REPO_ROOT = Path(__file__).resolve().parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools import library_guard

UI3D_DIR = REPO_ROOT / "assets" / "ui_3d"
FONTS_DIR = REPO_ROOT / "assets" / "fonts"
WEB_DIR = REPO_ROOT / "web"
FRONT_DIR = WEB_DIR / "front"
APP_DIR = WEB_DIR / "app"


def sha256_8(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()[:8]


def _load_font(bold: bool, size: int) -> ImageFont.FreeTypeFont:
    fn = "LibreFranklin-Black.ttf" if bold else "LibreFranklin-Medium.ttf"
    return ImageFont.truetype(str(FONTS_DIR / fn), size=size)


def _crop_alpha(img: Image.Image, pad: int = 2) -> Image.Image:
    rgba = img.convert("RGBA")
    bbox = rgba.getbbox()
    if not bbox:
        return rgba
    x0 = max(0, bbox[0] - pad)
    y0 = max(0, bbox[1] - pad)
    x1 = min(rgba.width, bbox[2] + pad)
    y1 = min(rgba.height, bbox[3] + pad)
    return rgba.crop((x0, y0, x1, y1))


def _fit(img: Image.Image, max_w: int, max_h: int) -> Image.Image:
    scale = min(max_w / max(1, img.width), max_h / max(1, img.height))
    nw = max(1, int(round(img.width * scale)))
    nh = max(1, int(round(img.height * scale)))
    return img.resize((nw, nh), Image.Resampling.LANCZOS)


def _paste_shadowed(canvas: Image.Image, sprite: Image.Image, x: int, y: int, shadow_alpha: int = 110) -> None:
    spr = sprite.convert("RGBA")
    alpha = spr.getchannel("A")
    sh = Image.new("RGBA", spr.size, (0, 0, 0, 0))
    sh.putalpha(alpha.point(lambda a: int(a * (shadow_alpha / 255.0))))
    sh = sh.filter(ImageFilter.GaussianBlur(radius=3))
    canvas.alpha_composite(sh, (x + 2, y + 4))
    canvas.alpha_composite(spr, (x, y))


def _recolor_green_ant(img: Image.Image, team: str) -> Image.Image:
    """Smoothly recolor carapace pixels on a Cycles 3D green ant render with zero edge fringe."""
    if team == "green":
        return img.convert("RGBA")
    arr = np.asarray(img.convert("RGBA"), dtype=np.float32).copy()
    r, g, b, a = arr[:, :, 0] / 255.0, arr[:, :, 1] / 255.0, arr[:, :, 2] / 255.0, arr[:, :, 3]
    cmax = np.maximum(np.maximum(r, g), b)
    cmin = np.minimum(np.minimum(r, g), b)
    delta = cmax - cmin
    sat = np.where(cmax > 1e-4, delta / np.maximum(cmax, 1e-4), 0.0)
    # Soft ramp across ALL green-biased pixels (including desaturated specular edge pixels) -> zero green halo
    green_excess = g - np.maximum(r, b)
    mask = np.where((a > 4.0) & (green_excess > 0.008), np.clip((green_excess - 0.008) / 0.055, 0.0, 1.0), 0.0)
    mask = np.maximum(mask, np.where((a > 4.0) & (g > r * 1.02) & (g > b * 1.02) & (sat > 0.08), np.clip((sat - 0.08) / 0.14, 0.0, 1.0), 0.0))

    target = {
        "red": (0.94, 0.20, 0.16),
        "blue": (0.16, 0.46, 0.96),
        "black": (0.16, 0.19, 0.25),
    }[team]

    lum = 0.299 * r + 0.587 * g + 0.114 * b
    if team == "black":
        nr = lum * 0.44 + target[0] * 0.12
        ng = lum * 0.46 + target[1] * 0.13
        nb = lum * 0.54 + target[2] * 0.16
    else:
        gain = np.clip(lum / 0.43, 0.14, 1.55)
        nr = np.clip(target[0] * gain, 0.0, 1.0)
        ng = np.clip(target[1] * gain, 0.0, 1.0)
        nb = np.clip(target[2] * gain, 0.0, 1.0)

    arr[:, :, 0] = np.clip((r * (1.0 - mask) + nr * mask) * 255.0, 0, 255)
    arr[:, :, 1] = np.clip((g * (1.0 - mask) + ng * mask) * 255.0, 0, 255)
    arr[:, :, 2] = np.clip((b * (1.0 - mask) + nb * mask) * 255.0, 0, 255)
    return Image.fromarray(arr.astype(np.uint8), mode="RGBA")


def generate_logo_and_icons() -> Dict[str, str]:
    """Copy sculpted 3D logo & regenerate all browser favicons + PWA icons from app_icon_3d.png."""
    hashes: Dict[str, str] = {}

    # 1. Logo
    logo_src = UI3D_DIR / "ants_logo.png"
    logo_dst = FRONT_DIR / "logo.png"
    library_guard.require_writable(str(logo_dst), inputs=[str(logo_src)])
    shutil.copyfile(logo_src, logo_dst)
    hashes["front/logo.png"] = sha256_8(logo_dst)

    # 2. Favicons & PWA icons
    icon_src = Image.open(UI3D_DIR / "app_icon_3d.png").convert("RGBA")
    ico_src = UI3D_DIR / "ants_3d.ico"

    fav_png = WEB_DIR / "favicon.png"
    library_guard.require_writable(str(fav_png))
    icon_src.resize((32, 32), Image.Resampling.LANCZOS).save(fav_png, optimize=True)
    hashes["favicon.png"] = sha256_8(fav_png)

    fav_ico = WEB_DIR / "favicon.ico"
    library_guard.require_writable(str(fav_ico))
    shutil.copyfile(ico_src, fav_ico)
    hashes["favicon.ico"] = sha256_8(fav_ico)

    APP_DIR.mkdir(parents=True, exist_ok=True)
    for name, sz in (("icon-192.png", 192), ("icon-512.png", 512)):
        out = APP_DIR / name
        library_guard.require_writable(str(out))
        icon_src.resize((sz, sz), Image.Resampling.LANCZOS).save(out, optimize=True)
        hashes[f"app/{name}"] = sha256_8(out)

    # Apple touch icon (180x180) and Android maskable icon (512x512, solid obsidian backdrop with 80% safe circle)
    def make_padded_icon(size: int, fill_frac: float, solid_bg: bool = False) -> Image.Image:
        if solid_bg:
            base = Image.new("RGBA", (size, size), (11, 16, 23, 255))
        else:
            yy, xx = np.mgrid[0:size, 0:size].astype(np.float32) / float(size)
            dist = np.hypot(xx - 0.5, yy - 0.45)
            t = np.clip(dist * 1.45, 0.0, 1.0)
            bg = np.zeros((size, size, 4), dtype=np.uint8)
            bg[:, :, 0] = np.clip((26.0 * (1.0 - t) + 10.0 * t), 0, 255).astype(np.uint8)
            bg[:, :, 1] = np.clip((35.0 * (1.0 - t) + 15.0 * t), 0, 255).astype(np.uint8)
            bg[:, :, 2] = np.clip((48.0 * (1.0 - t) + 22.0 * t), 0, 255).astype(np.uint8)
            bg[:, :, 3] = 255
            base = Image.fromarray(bg, mode="RGBA")
        inner_sz = int(round(size * fill_frac))
        fg = icon_src.resize((inner_sz, inner_sz), Image.Resampling.LANCZOS)
        off = (size - inner_sz) // 2
        base.alpha_composite(fg, (off, off))
        return base

    apple_out = APP_DIR / "apple-touch-icon.png"
    library_guard.require_writable(str(apple_out))
    make_padded_icon(180, 0.90).convert("RGB").save(apple_out, optimize=True)
    hashes["app/apple-touch-icon.png"] = sha256_8(apple_out)

    mask_out = APP_DIR / "icon-maskable-512.png"
    library_guard.require_writable(str(mask_out))
    # 0.72 fits every spike & antenna of the 3D ant strictly inside Android's 80% safe circle (radius 0.40 * 512)
    make_padded_icon(512, 0.72, solid_bg=True).convert("RGB").save(mask_out, optimize=True)
    hashes["app/icon-maskable-512.png"] = sha256_8(mask_out)

    return hashes


def generate_official_previews() -> None:
    """Replace all 6 web/front/preview_*.png with crisp 300x300 3D renders."""
    src_dir = UI3D_DIR / "map_previews_3d"
    for key in ("tiny", "small", "medium", "gauntlet", "treasure", "islands"):
        src = src_dir / f"preview_{key}.png"
        dst = FRONT_DIR / f"preview_{key}.png"
        library_guard.require_writable(str(dst), inputs=[str(src)])
        im = Image.open(src).convert("RGB")
        if im.size != (300, 300):
            im = im.resize((300, 300), Image.Resampling.LANCZOS)
        im.save(dst, optimize=True)


def generate_clay_tile() -> str:
    """Generate 128x128 seamless procedural PBR warm-obsidian/earth surface tile (zero 1998 pixels)."""
    sz = 128
    lin = np.arange(sz, dtype=np.float32) / float(sz)
    u, v = np.meshgrid(lin, lin)

    def periodic_noise(px: int, py: int, seed: float) -> np.ndarray:
        gx = u * px
        gy = v * py
        x0 = np.floor(gx).astype(np.int32)
        y0 = np.floor(gy).astype(np.int32)
        fx = gx - x0
        fy = gy - y0
        sx = fx * fx * (3.0 - 2.0 * fx)
        sy = fy * fy * (3.0 - 2.0 * fy)

        def h(ix, iy):
            n = np.sin((ix % px) * 127.1 + (iy % py) * 311.7 + seed * 74.7) * 43758.5453
            return n - np.floor(n)

        n00 = h(x0, y0)
        n10 = h(x0 + 1, y0)
        n01 = h(x0, y0 + 1)
        n11 = h(x0 + 1, y0 + 1)
        return (n00 * (1.0 - sx) + n10 * sx) * (1.0 - sy) + (n01 * (1.0 - sx) + n11 * sx) * sy

    fbm = (
        periodic_noise(4, 4, 1.3) * 0.45
        + periodic_noise(8, 8, 5.7) * 0.30
        + periodic_noise(16, 16, 11.1) * 0.15
        + periodic_noise(32, 32, 23.9) * 0.10
    )
    # Subtle warm dark mineral texture harmonious with the 3D theme palette
    r = np.clip(22.0 + fbm * 16.0, 0, 255).astype(np.uint8)
    g = np.clip(27.0 + fbm * 17.0, 0, 255).astype(np.uint8)
    b = np.clip(36.0 + fbm * 18.0, 0, 255).astype(np.uint8)
    out = FRONT_DIR / "clay.png"
    library_guard.require_writable(str(out))
    Image.fromarray(np.stack([r, g, b], axis=-1), mode="RGB").save(out, optimize=True)
    return sha256_8(out)


def generate_ants_sheet() -> str:
    """Generate 672x656 (7 cols x 4 rows) HiDPI 3D team ant sheet from Blender Cycles renders."""
    cell_w, cell_h = 96, 164  # exact 4x of 24x41 CSS sprite grid
    cols, rows = 7, 4
    sheet = Image.new("RGBA", (cell_w * cols, cell_h * rows), (0, 0, 0, 0))

    base_green = _crop_alpha(Image.open(UI3D_DIR / "lobby_art" / "ant_worker_green_l.png"), pad=2)
    teams = ("green", "red", "blue", "black")
    # 7 gentle idle animation frames (subtle breathing bob & micro tilt)
    frame_anim = [
        (0.0, 0.0, 1.00),
        (0.0, -2.0, 1.01),
        (1.0, -3.5, 1.015),
        (0.0, -2.0, 1.01),
        (-1.0, 0.0, 0.995),
        (0.0, 1.5, 0.99),
        (2.0, -4.0, 1.02),
    ]

    for row_idx, team in enumerate(teams):
        ant_img = _recolor_green_ant(base_green, team)
        fitted = _fit(ant_img, cell_w - 8, cell_h - 14)
        for col_idx, (rot_deg, dy, scale) in enumerate(frame_anim):
            rw = max(1, int(round(fitted.width * scale)))
            rh = max(1, int(round(fitted.height * scale)))
            fr = fitted.resize((rw, rh), Image.Resampling.LANCZOS)
            if abs(rot_deg) > 1e-3:
                fr = fr.rotate(rot_deg, resample=Image.Resampling.BICUBIC, expand=True)
            cx = col_idx * cell_w + (cell_w - fr.width) // 2
            cy = row_idx * cell_h + cell_h - fr.height - 6 + int(round(dy))
            # Soft ground shadow ellipse
            sh_layer = Image.new("RGBA", (cell_w, cell_h), (0, 0, 0, 0))
            sd = ImageDraw.Draw(sh_layer)
            sd.ellipse((18, cell_h - 18, cell_w - 18, cell_h - 4), fill=(0, 0, 0, 95))
            sh_layer = sh_layer.filter(ImageFilter.GaussianBlur(radius=3))
            sheet.alpha_composite(sh_layer, (col_idx * cell_w, row_idx * cell_h))
            sheet.alpha_composite(fr, (cx, max(row_idx * cell_h + 2, cy)))

    out = FRONT_DIR / "ants.png"
    library_guard.require_writable(str(out))
    sheet.save(out, optimize=True)
    return sha256_8(out)


def _atlas_crop(atlas_img: Image.Image, atlas_data: dict, name_lower: str) -> Image.Image:
    names = atlas_data["names"]
    items = atlas_data["objects"]["items"]
    for k, rect in items.items():
        idx = int(k)
        if idx < len(names) and str(names[idx]).lower() == name_lower:
            x, y, w, h = int(rect[0]), int(rect[1]), int(rect[2]), int(rect[3])
            return _crop_alpha(atlas_img.crop((x, y, x + w, y + h)), pad=2)
    raise KeyError(f"3D atlas item not found: {name_lower}")


def _make_card_bg(w: int, h: int) -> Image.Image:
    yy = np.linspace(0.0, 1.0, h, dtype=np.float32)[:, None]
    xx = np.linspace(0.0, 1.0, w, dtype=np.float32)[None, :]
    glow = np.exp(-((xx - 0.5) ** 2 / 0.35 + (yy - 0.08) ** 2 / 0.12))
    r = np.clip(11.0 + yy * 7.0 + glow * 28.0, 0, 255).astype(np.uint8)
    g = np.clip(16.0 + yy * 9.0 + glow * 22.0, 0, 255).astype(np.uint8)
    b = np.clip(24.0 + yy * 12.0 + glow * 10.0, 0, 255).astype(np.uint8)
    a = np.full((h, w), 255, dtype=np.uint8)
    img = Image.fromarray(np.stack([r, g, b, a], axis=-1), mode="RGBA")
    draw = ImageDraw.Draw(img)
    draw.rectangle((0, 0, w - 1, h - 1), outline=(214, 158, 46, 175), width=3)
    draw.rectangle((6, 6, w - 7, h - 7), outline=(255, 255, 255, 28), width=1)
    return img


def _draw_panel(canvas: Image.Image, box: Tuple[int, int, int, int], radius: int = 16) -> None:
    overlay = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(overlay)
    d.rounded_rectangle(box, radius=radius, fill=(20, 28, 40, 224), outline=(228, 174, 62, 110), width=2)
    canvas.alpha_composite(overlay)


def _draw_wrapped(draw: ImageDraw.ImageDraw, text: str, x: int, y: int, max_w: int, font, fill, line_gap: int = 6) -> int:
    words = text.split()
    lines: List[str] = []
    cur = ""
    for w in words:
        cand = f"{cur} {w}".strip()
        if draw.textlength(cand, font=font) <= max_w or not cur:
            cur = cand
        else:
            lines.append(cur)
            cur = w
    if cur:
        lines.append(cur)
    bbox = font.getbbox("Ag")
    lh = (bbox[3] - bbox[1]) + line_gap
    for ln in lines:
        draw.text((x, y), ln, font=font, fill=fill)
        y += lh
    return y


def generate_quickhelp_cards() -> None:
    """Generate 100% original 3D Quick Help (`qh_quickhelp.png`) and Power-Ups (`qh_power.png`) cards."""
    atlas_data = json.loads((UI3D_DIR / "mapmaker_atlas_3d" / "atlas.json").read_text(encoding="utf-8"))
    atlas_img = Image.open(UI3D_DIR / "mapmaker_atlas_3d" / "objects.png").convert("RGBA")

    f_title = _load_font(True, 36)
    f_head = _load_font(True, 22)
    f_sub = _load_font(True, 19)
    f_body = _load_font(False, 17)
    f_small = _load_font(False, 15)

    gold = (246, 196, 83, 255)
    cream = (238, 242, 248, 255)
    muted = (176, 192, 212, 255)
    emerald = (74, 222, 128, 255)

    # --- Card 1: qh_quickhelp.png (514 x 906, 2x of 257x453) ---
    w1, h1 = 514, 906
    c1 = _make_card_bg(w1, h1)
    d1 = ImageDraw.Draw(c1)

    d1.text((28, 22), "QUICK HELP", font=f_title, fill=gold)
    d1.line((28, 70, w1 - 28, 70), fill=(246, 196, 83, 120), width=2)

    # Panel 1: How to Win
    _draw_panel(c1, (20, 86, w1 - 20, 290))
    d1 = ImageDraw.Draw(c1)
    d1.text((38, 100), "How to Win the Match", font=f_head, fill=gold)
    worker = _fit(_crop_alpha(Image.open(UI3D_DIR / "lobby_art" / "ant_worker_green_l.png")), 104, 134)
    _paste_shadowed(c1, worker, w1 - 134, 118)
    d1 = ImageDraw.Draw(c1)
    y = _draw_wrapped(
        d1,
        "Guide your colony to gather Food and score the most points before time runs out.",
        38,
        136,
        320,
        f_body,
        cream,
    )
    _draw_wrapped(
        d1,
        "Track your score and rival colonies on the live 3D HUD bar.",
        38,
        y + 8,
        320,
        f_small,
        muted,
    )

    # Panel 2: How to Move Your Ants
    _draw_panel(c1, (20, 306, w1 - 20, 586))
    d1 = ImageDraw.Draw(c1)
    d1.text((38, 320), "How to Move Your Ants", font=f_head, fill=gold)
    cur_sel = _fit(_crop_alpha(Image.open(UI3D_DIR / "cursors" / "select.png")), 52, 52)
    cur_mov = _fit(_crop_alpha(Image.open(UI3D_DIR / "cursors" / "move.png")), 52, 52)
    _paste_shadowed(c1, cur_sel, w1 - 92, 354)
    _paste_shadowed(c1, cur_mov, w1 - 92, 424)
    d1 = ImageDraw.Draw(c1)
    y = _draw_wrapped(d1, "1. Click an Ant or drag a box to select a squad.", 38, 356, 350, f_body, cream)
    y = _draw_wrapped(d1, "2. Click or right-click anywhere on the terrain to march there.", 38, y + 10, 350, f_body, cream)
    _draw_wrapped(d1, "Pan the 3D camera with edge scroll, arrow keys, WASD, or minimap click.", 38, max(y + 18, 496), 436, f_small, muted)

    # Panel 3: Gathering Food & Anthills
    _draw_panel(c1, (20, 602, w1 - 20, h1 - 20))
    d1 = ImageDraw.Draw(c1)
    d1.text((38, 616), "Gathering Food & Anthills", font=f_head, fill=gold)
    cur_food = _fit(_crop_alpha(Image.open(UI3D_DIR / "cursors" / "food.png")), 56, 56)
    food_3d = _fit(_atlas_crop(atlas_img, atlas_data, "fdfrl1"), 62, 62)
    _paste_shadowed(c1, food_3d, w1 - 156, 652)
    _paste_shadowed(c1, cur_food, w1 - 92, 654)
    d1 = ImageDraw.Draw(c1)
    y = _draw_wrapped(
        d1,
        "Send Ants onto Food to carry crumbs home to your Anthill. Each Ant holds one crumb at a time.",
        38,
        652,
        296,
        f_body,
        cream,
    )
    # 4 real 3D Anthills row
    hills = ["redhill", "bluehill", "greenhill", "blackhill"]
    cell_x = 34
    for hname in hills:
        hi = _fit(_atlas_crop(atlas_img, atlas_data, hname), 104, 86)
        _paste_shadowed(c1, hi, cell_x + (108 - hi.width) // 2, 778 + (86 - hi.height) // 2)
        cell_x += 112

    out1 = FRONT_DIR / "qh_quickhelp.png"
    library_guard.require_writable(str(out1))
    c1.convert("RGB").save(out1, optimize=True)

    # --- Card 2: qh_power.png (724 x 910, 2x of 362x455) ---
    w2, h2 = 724, 910
    c2 = _make_card_bg(w2, h2)
    d2 = ImageDraw.Draw(c2)
    d2.text((28, 22), "POWER-UPS & SPECIAL ANTS", font=f_title, fill=gold)
    d2.line((28, 70, w2 - 28, 70), fill=(246, 196, 83, 120), width=2)

    _draw_panel(c2, (20, 84, w2 - 20, 172), radius=12)
    d2 = ImageDraw.Draw(c2)
    _draw_wrapped(
        d2,
        "Special Flowers drop Power-Ups that transform any Worker Ant into a specialist. Each Ant holds one Power-Up at a time; picking up another drops the first.",
        36,
        96,
        w2 - 72,
        f_small,
        cream,
    )

    specs = [
        ("pu_swim", "ant_swimmer_green_l.png", "Swimmer Ant", "Swims across ponds and builds or destroys mud bridges.", None),
        ("pu_bomb", "ant_bomber_red_l.png", "Bomber Ant", "Plants timed bombs to blast enemy ants and clear rivals.", "redbomb"),
        ("pu_thief", "ant_thief_green_r.png", "Thief Ant", "Sneaks into rival Anthills to steal stored food crumbs.", None),
        ("pu_mason", "ant_fire_red_l.png", "Fire Ant", "Ignites and extinguishes defensive walls of fire.", "wallup04"),
        ("pu_comb", "ant_combat_red_r.png", "Combat Ant", "High attack strength and auto-engages nearby enemies.", None),
    ]

    row_y = 184
    row_h = 112
    for pu_name, ant_file, title, desc, extra_item in specs:
        _draw_panel(c2, (20, row_y, w2 - 20, row_y + row_h - 8), radius=14)
        pu = _fit(_atlas_crop(atlas_img, atlas_data, pu_name), 78, 74)
        _paste_shadowed(c2, pu, 36 + (80 - pu.width) // 2, row_y + (row_h - 8 - pu.height) // 2)

        # Gold arrow
        d2 = ImageDraw.Draw(c2)
        ax, ay = 130, row_y + (row_h - 8) // 2
        d2.polygon([(ax, ay - 7), (ax + 18, ay - 7), (ax + 18, ay - 14), (ax + 34, ay), (ax + 18, ay + 14), (ax + 18, ay + 7), (ax, ay + 7)], fill=gold)

        ant = _fit(_crop_alpha(Image.open(UI3D_DIR / "lobby_art" / ant_file)), 92, 92)
        _paste_shadowed(c2, ant, 174 + (94 - ant.width) // 2, row_y + (row_h - 8 - ant.height) // 2)

        d2 = ImageDraw.Draw(c2)
        text_w = (w2 - 395) if extra_item else (w2 - 310)
        d2.text((284, row_y + 14), title, font=f_sub, fill=emerald)
        _draw_wrapped(d2, desc, 284, row_y + 42, text_w, f_small, cream)

        if extra_item:
            ex = _fit(_atlas_crop(atlas_img, atlas_data, extra_item), 68, 68)
            _paste_shadowed(c2, ex, w2 - 102, row_y + (row_h - 8 - ex.height) // 2)

        row_y += row_h

    # Bottom footer card: Using Special Powers
    _draw_panel(c2, (20, row_y + 4, w2 - 20, h2 - 20), radius=14)
    cur_tgt = _fit(_crop_alpha(Image.open(UI3D_DIR / "cursors" / "target.png")), 68, 68)
    _paste_shadowed(c2, cur_tgt, w2 - 108, row_y + 34)
    d2 = ImageDraw.Draw(c2)
    d2.text((38, row_y + 18), "Using a Special Power", font=f_head, fill=gold)
    _draw_wrapped(
        d2,
        "Select a powered Ant, then right-click (or press Space / Special Power button) and click the target tile on the 3D map.",
        38,
        row_y + 52,
        w2 - 170,
        f_body,
        cream,
    )

    out2 = FRONT_DIR / "qh_power.png"
    library_guard.require_writable(str(out2))
    c2.convert("RGB").save(out2, optimize=True)


def update_web_cache_busters(hashes: Dict[str, str]) -> int:
    """Update ?v=<8hex> cache-busters across web HTML, CSS, and manifest files."""
    replacements = [
        (r"(/favicon\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['favicon.png']}"),
        (r"(/favicon\.ico)\?v=[0-9a-f]{8}", rf"\1?v={hashes['favicon.ico']}"),
        (r"(/app/apple-touch-icon\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['app/apple-touch-icon.png']}"),
        (r"(/app/icon-192\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['app/icon-192.png']}"),
        (r"(/app/icon-512\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['app/icon-512.png']}"),
        (r"(/app/icon-maskable-512\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['app/icon-maskable-512.png']}"),
        (r"(clay\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['front/clay.png']}"),
        (r"(ants\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['front/ants.png']}"),
    ]
    targets: List[Path] = [
        WEB_DIR / "manifest.webmanifest",
        FRONT_DIR / "classic.css",
        WEB_DIR / "map_pages" / "page.html",
        REPO_ROOT / "tools" / "changelog_to_html.py",
    ] + sorted(WEB_DIR.glob("*.html"))

    changed = 0
    for path in targets:
        if not path.is_file():
            continue
        orig = path.read_text(encoding="utf-8")
        text = orig
        for pat, rep in replacements:
            text = re.sub(pat, rep, text)
        if text != orig:
            library_guard.require_writable(str(path))
            path.write_text(text, encoding="utf-8")
            changed += 1
    return changed


def main() -> int:
    hashes = generate_logo_and_icons()
    generate_official_previews()
    hashes["front/clay.png"] = generate_clay_tile()
    hashes["front/ants.png"] = generate_ants_sheet()
    generate_quickhelp_cards()
    touched = update_web_cache_busters(hashes)
    print(f"[generate_web_3d_art] Regenerated all 3D web art & updated {touched} web files:")
    for k, v in sorted(hashes.items()):
        print(f"  {k:28s} -> v={v}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
