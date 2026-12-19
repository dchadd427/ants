"""Assemble the four Cycles views and atlas crop at equal front-view scale."""

import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

W = 1440
H = int(0.592 * W)
gap = 22
bar = 92
out = Image.new("RGB", (2 * W + 3 * gap, 2 * (H + bar) + 3 * gap + 132), "#101217")
draw = ImageDraw.Draw(out)


def label(x, y, s, size, color="#f7f3e9", bold=False, anchor="lm"):
    font = ImageFont.truetype("segoeuib.ttf" if bold else "segoeui.ttf", size)
    draw.text((x, y), s, font=font, fill=color, anchor=anchor)


gold = "#ffb147"
label(44, 66, "FIRE WALL", 62, bold=True)
label(420, 72, "WALLUP04    /    PURE FLAMES", 30, gold, True)
label(
    out.width - 46,
    72,
    "CYCLES   /   OPTIX      •      IDLE   2.50 s",
    28,
    "#bfc4cc",
    True,
    "rm",
)
for i, (title, detail) in enumerate(
    [
        ("Sprite comparison", "Equal scale   /   29 × 33 px"),
        ("RTS view", "56° elevation   /   bare dirt"),
        ("Low three-quarter view", "Idle   /   0.00 s"),
        ("Mid-loop", "Idle   /   1.25 s"),
    ]
):
    x = gap + (i % 2) * (W + gap)
    y = 132 + gap + (i // 2) * (H + bar + gap)
    draw.rectangle((x, y, x + W - 1, y + bar + H - 1), "#1d2026")
    label(x + 28, y + 45, "0" + str(i + 1), 30, gold, True)
    label(x + 98, y + 45, title, 37, bold=True)
    label(x + W - 30, y + 45, detail, 28, "#ccd0d5", False, "rm")
    y += bar
    p = Image.open(f"wallup04_{i}.png").convert("RGBA")
    assert p.size == (W // 2 if i == 0 else W, H)
    if i:
        out.paste(p, (x, y))
        continue
    draw.rectangle((x, y, x + W - 1, y + H - 1), "#111216")
    draw.line((x + 720, y + 55, x + 720, y + H - 55), "#393b40", 2)
    scale = H / (32 * 1.26)
    f = (
        Image.open("original.png")
        .convert("RGBA")
        .resize((round(29 * scale), round(33 * scale)), Image.Resampling.NEAREST)
    )
    out.paste(f, (x + 360 - f.width // 2, y + (H - f.height) // 2 - 22), f)
    out.paste(p, (x + 720, y - 22), p)
    label(x + 360, y + H - 50, "1998    /    9fire01.bmp", 28, "#ebdfce", True, "mm")
    label(x + 1080, y + H - 50, "3D    /    GLB", 28, gold, True, "mm")
out.save(Path(sys.argv[1]) / "wallup04_pure_flames_v2_proof.png")
