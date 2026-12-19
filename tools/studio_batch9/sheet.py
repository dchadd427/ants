import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, ImageOps

W = 2670
canvas = Image.new("RGB", (W, 4070), "#111418")
d = ImageDraw.Draw(canvas)
white = "#f7f4ea"
gray = "#b6c0c5"
gold = "#ffbf73"


def label(x, y, txt, size, color=white, bold=True, anchor="lm"):
    d.text(
        (x, y),
        txt,
        fill=color,
        font=ImageFont.truetype("seguisb.ttf" if bold else "segoeui.ttf", size),
        anchor=anchor,
    )


label(
    48, 50, "ANTS    /    FOOD SCULPTS                                     09", 28, gold
)
label(48, 130, "Ruby banana gelatin", 64)
label(
    W - 50,
    126,
    "IDLE     /     PEAK COMPRESSION      0.30 s     /     3.00 s LOOP",
    31,
    gray,
    anchor="rm",
)


def tile(i, x, y, w, h):
    im = Image.open("batch9/panel%d.png" % i).convert("RGB")
    canvas.paste(ImageOps.fit(im, (w, h), method=Image.Resampling.LANCZOS), (x, y))


for i, x, w, txt in [
    (0, 48, 1050, "S1   /   Crown close-up"),
    (13, 1110, 750, "S2"),
    (16, 1872, 750, "S3"),
]:
    tile(i, x, 196, w, 650)
    label(x + 26, 235, txt, 32)
for row, (name, start) in enumerate(
    [
        ("Cherry twin pop", 1),
        ("Vanilla chip waffle cone", 4),
        ("Pepperoni pizza", 7),
        ("Corn dog", 10),
    ]
):
    y = 866 + row * 780
    label(48, y + 54, name, 46)
    label(
        W - 48,
        y + 56,
        "Demo_Melt_Decay" if row < 2 else "Demo_Eat",
        30,
        gold,
        anchor="rm",
    )
    for n in range(3):
        x = 48 + n * 862
        tile(start + n, x, y + 110, 850, 655)
        label(x + 24, y + 151, ["0%", "50%", "100%"][n], 32)
        label(
            x + 826, y + 151, ["0.00 s", "3.00 s", "6.00 s"][n], 26, gray, anchor="rm"
        )
        if n == 2 and row >= 2:
            label(
                x + 425,
                y + 708,
                "All ten bites removed" if row == 2 else "Birch paddle remains",
                28,
                gray,
                anchor="mm",
            )
label(
    48,
    4023,
    "CYCLES    /    OPTIX                                      60 FPS    /    GLTF 2.0",
    26,
    gray,
)
label(W - 48, 4023, "BATCH 09     /     NATIVE EXPORTS", 26, gold, anchor="rm")
canvas.save(Path(sys.argv[1]))
canvas.thumbnail((840, 1280))
canvas.save("batch9/preview.jpg", quality=94)
