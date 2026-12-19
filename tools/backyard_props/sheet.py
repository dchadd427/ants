import sys

from PIL import Image, ImageDraw, ImageFont

names = [
    "Torn teddy head",
    "Torn teddy body",
    "1950s rockabilly figurine",
    "Pressed tin lunchbox",
    "Worn paddle brush",
    "Snapped tortoiseshell brush",
]
out = Image.new("RGB", (3960, 2376), "#101317")
draw = ImageDraw.Draw(out)


def label(x, y, t, size, color="#eeeae1"):
    draw.text((x, y), t, font=ImageFont.truetype(sys.argv[1], size), fill=color)


label(46, 22, "BACKYARD   /   PROP STUDIES     +     BATCH 02", 42)
for i, n in enumerate(names):
    x = 40 + 1300 * (i % 3)
    y = 108 + 1124 * (i // 3)
    panel = Image.open(f"p{i + 1}.png")
    assert panel.size == (1280, 1024)
    out.paste(panel, (x, y))
    label(x + 8, y + 1037, f"0{i + 1}", 34, "#d4a472")
    label(x + 83, y + 1037, n, 34)
out.save(sys.argv[2])
