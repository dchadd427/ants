#!/usr/bin/env python3
"""Generate 100% original 3D web art replacing all legacy 1998 sprites in `web/`.

Generates exclusively from our original Blender Cycles 3D renders, 3D map
previews, 3D app icon, and sculpted 3D logo (ZERO 1998 pixels):
  - web/front/logo.png                 (sculpted 3D `ants!` logo)
  - web/favicon-96.png, web/favicon-48.png, web/favicon.png, web/apple-touch-icon.png,
    web/favicon.ico, assets/ui_3d/ants_3d.ico  (3D browser & OS icons from app_icon_3d.png)
  - web/front/preview_*.png            (6 official 300x300 3D map previews)
  - web/front/clay.png                 (128x128 seamless procedural PBR backdrop tile)
  - web/front/ants.png                 (672x656 7x4 HiDPI animated 3D team ant sheet)
"""
from __future__ import annotations

import hashlib
import re
import shutil
import sys
from pathlib import Path
from typing import Dict, List

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

REPO_ROOT = Path(__file__).resolve().parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools import library_guard

UI3D_DIR = REPO_ROOT / "assets" / "ui_3d"
WEB_DIR = REPO_ROOT / "web"
FRONT_DIR = WEB_DIR / "front"


def sha256_8(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()[:8]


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


def generate_pwa_icons(icon_src: Image.Image) -> None:
    """Save full-bleed icons as transparent RGBA and maskable icons on opaque #070b10."""
    rgba_src = icon_src.convert("RGBA")
    for size in (192, 512):
        any_path = WEB_DIR / f"icon-{size}.png"
        library_guard.require_writable(str(any_path))
        any_img = rgba_src if rgba_src.size == (size, size) else rgba_src.resize((size, size), Image.Resampling.LANCZOS)
        any_img.save(any_path, optimize=True)

        mask_path = WEB_DIR / f"icon-maskable-{size}.png"
        library_guard.require_writable(str(mask_path))
        side = round(size * 0.77 / 2) * 2
        offset = (size - side) // 2
        canvas = Image.new("RGBA", (size, size), "#070b10")
        canvas.alpha_composite(rgba_src.resize((side, side), Image.Resampling.LANCZOS), (offset, offset))
        canvas.convert("RGB").save(mask_path, optimize=True)


def generate_logo_and_icons() -> Dict[str, str]:
    """Copy sculpted 3D logo & regenerate browser favicons from app_icon_3d.png."""
    hashes: Dict[str, str] = {}

    # 1. Logo
    logo_src = UI3D_DIR / "ants_logo.png"
    logo_dst = FRONT_DIR / "logo.png"
    library_guard.require_writable(str(logo_dst), inputs=[str(logo_src)])
    shutil.copyfile(logo_src, logo_dst)
    hashes["front/logo.png"] = sha256_8(logo_dst)

    # 2. Browser favicons, Apple touch icon, and multi-size Windows/browser ICO from app_icon_3d.png
    icon_src = Image.open(UI3D_DIR / "app_icon_3d.png").convert("RGBA")
    ico_src = UI3D_DIR / "ants_3d.ico"

    generate_pwa_icons(icon_src)

    # Regenerate multi-size ants_3d.ico (16/32/48/64/256) directly from app_icon_3d.png so Win32/Electron/web stay in lockstep
    library_guard.require_writable(str(ico_src), inputs=[str(UI3D_DIR / "app_icon_3d.png")])
    icon_src.save(
        ico_src,
        format="ICO",
        sizes=[(16, 16), (32, 32), (48, 48), (64, 64), (256, 256)],
    )

    fav96_png = WEB_DIR / "favicon-96.png"
    library_guard.require_writable(str(fav96_png))
    icon_src.resize((96, 96), Image.Resampling.LANCZOS).save(fav96_png, optimize=True)
    hashes["favicon-96.png"] = sha256_8(fav96_png)

    fav48_png = WEB_DIR / "favicon-48.png"
    library_guard.require_writable(str(fav48_png))
    icon_src.resize((48, 48), Image.Resampling.LANCZOS).save(fav48_png, optimize=True)
    hashes["favicon-48.png"] = sha256_8(fav48_png)

    fav_png = WEB_DIR / "favicon.png"
    library_guard.require_writable(str(fav_png))
    icon_src.resize((32, 32), Image.Resampling.LANCZOS).save(fav_png, optimize=True)
    hashes["favicon.png"] = sha256_8(fav_png)

    apple_png = WEB_DIR / "apple-touch-icon.png"
    library_guard.require_writable(str(apple_png))
    apple_canvas = Image.new("RGBA", (180, 180), (14, 10, 8, 255))  # #0e0a08 dark backdrop for iOS rounded mask
    apple_fg = icon_src.resize((160, 160), Image.Resampling.LANCZOS)
    apple_canvas.alpha_composite(apple_fg, (10, 10))
    apple_canvas.convert("RGB").save(apple_png, optimize=True)
    hashes["apple-touch-icon.png"] = sha256_8(apple_png)

    fav_ico = WEB_DIR / "favicon.ico"
    library_guard.require_writable(str(fav_ico))
    shutil.copyfile(ico_src, fav_ico)
    hashes["favicon.ico"] = sha256_8(fav_ico)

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


def update_web_cache_busters(hashes: Dict[str, str]) -> int:
    """Update ?v=<8hex> cache-busters across web HTML, CSS, Electron HTML, and changelog generator."""
    replacements = [
        (r"(/favicon-96\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['favicon-96.png']}"),
        (r"(/favicon-48\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['favicon-48.png']}"),
        (r"(/favicon\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['favicon.png']}"),
        (r"(/apple-touch-icon\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['apple-touch-icon.png']}"),
        (r"(/favicon\.ico)\?v=[0-9a-f]{8}", rf"\1?v={hashes['favicon.ico']}"),
    ]
    if "front/clay.png" in hashes:
        replacements.append((r"(clay\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['front/clay.png']}"))
    if "front/ants.png" in hashes:
        replacements.append((r"(ants\.png)\?v=[0-9a-f]{8}", rf"\1?v={hashes['front/ants.png']}"))
    targets: List[Path] = [
        FRONT_DIR / "classic.css",
        WEB_DIR / "map_pages" / "page.html",
        REPO_ROOT / "tools" / "changelog_to_html.py",
        REPO_ROOT / "electron-client" / "renderer" / "index.html",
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
    touched = update_web_cache_busters(hashes)
    print(f"[generate_web_3d_art] Regenerated all 3D web art & updated {touched} web files:")
    for k, v in sorted(hashes.items()):
        print(f"  {k:28s} -> v={v}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
