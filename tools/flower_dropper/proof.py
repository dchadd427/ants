"""Assemble the four render passes and the supplied keyed atlas frame."""

import sys

from PIL import Image, ImageDraw, ImageFont

frames = [Image.open(f"flower_{i}.png").convert("RGBA") for i in range(4)]
w, h = frames[1].size
assert w == 1600
pad = 24
row = h + 110
sheet = Image.new("RGB", (2 * w + 3 * pad, 2 * row + 3 * pad), "#10191c")
draw = ImageDraw.Draw(sheet)


def label(x, y, text, size, color="#f3f0dd", anchor="lm"):
    draw.text(
        (x, y),
        text,
        fill=color,
        font=ImageFont.truetype("segoeuib.ttf", size),
        anchor=anchor,
    )


for i, (title, detail) in enumerate(
    [
        ("Eight rounded petals", "FRONT  /  MATCHED SCALE"),
        ("Backyard view", "56°  /  RTS"),
        ("Petal curvature and veins", "THREE-QUARTER DETAIL"),
        ("Stem bend and head turn", "DANCE  /  0.35 s"),
    ]
):
    x = pad + (i % 2) * (w + pad)
    y = pad + (i // 2) * (row + pad)
    draw.rectangle((x, y, x + w - 1, y + row - 1), "#233439")
    label(x + 34, y + 54, f"0{i + 1}", 35, "#ffc653")
    label(x + 112, y + 52, title, 50)
    label(x + w - 35, y + 54, detail, 29, "#bfd4c8", "rm")
    y += 110
    if i:
        sheet.paste(frames[i], (x, y))
        continue
    ref = Image.open(sys.argv[1]).convert("RGBA")
    assert ref.size == (118, 118)
    key = ref.getpixel((0, 0))
    ref.putdata([(0, 0, 0, 0) if p == key else p for p in ref.getdata()])
    model = frames[0].crop(frames[0].getbbox())
    for k, f in enumerate(
        [
            ref.resize((708, 708), Image.Resampling.NEAREST),
            model.resize(
                (708, round(708 * model.height / model.width)), Image.Resampling.LANCZOS
            ),
        ]
    ):
        cx = x + 400 + 800 * k
        sheet.paste(f, (cx - f.width // 2, y + 460 - f.height // 2), f)
        label(
            cx,
            y + 924,
            ["1998   /   SPRITE 0597", "3D   /   FLOWER DROPPER"][k],
            32,
            "#ffe29d",
            "mm",
        )
sheet.save(sys.argv[2])
