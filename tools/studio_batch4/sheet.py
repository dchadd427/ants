import sys

from PIL import Image, ImageDraw, ImageFont, ImageOps

out = Image.new("RGB", (3100, 3010), "#10151b")
d = ImageDraw.Draw(out)


def label(x, y, msg, size, color="#ecf0f3", bold=False, anchor="lm"):
    font = ImageFont.truetype("segoeuib.ttf" if bold else "segoeui.ttf", size)
    d.text((x, y), msg, fill=color, font=font, anchor=anchor)


gold = "#ffbd65"
label(
    40,
    60,
    "PLAY ANTS     /     NATIVE STUDIO                                          04",
    30,
    gold,
    True,
)
label(
    3060,
    60,
    "CYCLES    /    OPTIX                                      32 SAMPLES",
    28,
    "#afbbc8",
    True,
    "rm",
)


def row(y, title, desc):
    d.line((40, y, 3060, y), fill="#45505b", width=2)
    label(40, y + 54, title, 46, bold=True)
    label(3060, y + 54, desc, 32, "#c6d2db", False, "rm")


def panel(i, x, y, w, h):
    im = Image.open("batch4/panel%d.png" % i).convert("RGB")
    out.paste(ImageOps.fit(im, (w, h), method=Image.Resampling.LANCZOS), (x, y))


row(
    116,
    "Swimmer Ant   /   Scuba harness",
    "Right profile     +     Rear three-quarter view",
)
panel(0, 40, 226, 1500, 1200)
panel(1, 1560, 226, 1500, 1200)
row(
    1466,
    "Safety pin   /   Brushed stainless steel",
    "Spring coil     +     Folded needle catch",
)
panel(2, 40, 1576, 1500, 742)
panel(3, 1560, 1576, 1500, 742)
row(
    2358,
    "Idle   /   Living foods and fire",
    "Food loops     3.0 s                         Fire wall     2.5 s",
)
for i, title in enumerate(
    [
        "Ruby jello     /     0.125 s",
        "Ruby jello     /     0.375 s",
        "Cola     /     Carbonation",
        "Gummy worm     /     Quiver",
        "Fire wall     /     Embers",
    ]
):
    x = 40 + 608 * i
    panel(4 + i, x, 2468, 588, 470)
    label(x, 2969, title, 29, gold, True)
out.save(sys.argv[1])
