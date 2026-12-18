import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

w, h = 1280, 1024
margin = 36
gap = 22
caption = 97
width = 3 * w + 2 * gap + 2 * margin
height = 4 * (h + caption) + 3 * gap + 206
canvas = Image.new("RGB", (width, height), "#11151a")
draw = ImageDraw.Draw(canvas)


def label(x, y, text, size, color="#ecece7", bold=True):
    draw.text(
        (x, y),
        text,
        font=ImageFont.truetype("segoeuib.ttf" if bold else "segoeui.ttf", size),
        fill=color,
        anchor="lm",
    )


accent = "#f3b969"
label(45, 81, "ANTS", 72)
label(275, 87, "NATIVE SCULPTS    /    BATCH 08", 40, accent)
label(width - 767, 88, "CYCLES   /   OPTIX      •      36 SAMPLES", 36, "#b9c3cc")
names = [
    ("Swimmer 2.1", "Sternum release"),
    ("Swimmer 2.1", "Mask from below"),
    ("Wall of fire", "Idle   /   2.50 s"),
    ("Rockabilly 3.0", "Crown from above"),
    ("Rockabilly 3.0", "Nose profile"),
    ("Rockabilly 3.0", "Three-quarter view"),
    ("Sport earbuds", "Open charging case"),
    ("Iced coffee", "Caramel spill"),
    ("House keys", "Split ring and fob"),
    ("Sandbox truck", "Tipped bed"),
    ("Salted fries", "Checkered paper boat"),
    ("Travel bottle", "Loop cap"),
]
for i, k in enumerate([0, 1, 5, 2, 3, 4, 6, 7, 8, 9, 10, 11]):
    x = margin + i % 3 * (w + gap)
    y = 166 + i // 3 * (h + caption + gap)
    panel = Image.open("batch8/p%d.png" % k)
    assert panel.size == (w, h), (panel.size, k)
    canvas.paste(panel, (x, y))
    draw.rectangle([x, y + h, x + w - 1, y + h + caption - 1], fill="#1d232b")
    label(x + 26, y + h + 44, "%02d" % (i + 1), 34, accent)
    label(x + 114, y + h + 43, names[i][0], 40)
    label(x + 596, y + h + 43, names[i][1], 36, "#c4ccd5", False)
canvas.save(Path(sys.argv[1]) / "batch8_fixes_and_everyday_props_proof.png")
