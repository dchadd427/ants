import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

w, h = 1280, 1024
im = Image.new("RGB", (3 * w + 64, 3 * (h + 102) + 206), (18, 20, 24))
d = ImageDraw.Draw(im)


def label(x, y, text, size, bold=False, color="#f7f3e8"):
    d.text(
        (x, y),
        text,
        fill=color,
        font=ImageFont.truetype("segoeuib.ttf" if bold else "segoeui.ttf", size),
        anchor="lm",
    )


label(52, 91, "BACKYARD FOODS", 68, True)
label(730, 98, "WAVE 01    /    NATIVE MODEL STUDY", 34, True, "#edbc78")
label(3120, 96, "ANTS   /   CYCLES OPTIX     +     36 SPP", 35, True, "#b5bec9")
names = [
    "Strawberry donut",
    "Watermelon wedge",
    "Twin cherry ice pop",
    "Honeycrisp apple",
    "Vanilla chunk waffle cone",
    "Nachos with guacamole",
    "Colony Crunch    /    Wrapped",
    "Colony Crunch    /    Half eaten",
    "Colony Crunch    /    Empty foil",
]
for i, name in enumerate(names):
    x = 16 + i % 3 * (w + 16)
    y = 171 + i // 3 * (h + 102)
    panel = Image.open("batch6/panel%d.png" % i)
    assert panel.size == (w, h)
    im.paste(panel, (x, y))
    label(
        x + 29,
        y + h + 45,
        ("%02d" % (i + 1) if i < 6 else ["0%", "50%", "100%"][i - 6]),
        36,
        True,
        "#edbc78",
    )
    label(x + (112 if i < 6 else 171), y + h + 45, name, 39, True)
    if i >= 6:
        label(
            x + 1065,
            y + h + 45,
            ["0.00 s", "3.00 s", "6.00 s"][i - 6],
            34,
            False,
            "#b5bec9",
        )
im.save(Path(sys.argv[1]) / "batch6_new_foods_and_eatable_proto_proof.png")
im.thumbnail((1380, 1380))
im.save("batch6/preview.png")
