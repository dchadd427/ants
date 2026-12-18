import sys

from PIL import Image, ImageDraw, ImageFont

names = ["stump", "concrete", "metal", "sand"]
titles = ["Crooked oak", "Backyard concrete", "Garage workbench", "Rippled beach"]
sub = [
    "GROWTH RINGS   /   MOSS   /   AMBER RESIN",
    "WEATHERED JOINT   /   GRAVEL   /   RAIN",
    "DIAMOND PLATE   /   ZINC   /   OIL FILM",
    "QUARTZ   /   SHELLS   /   WET SAND",
]
colors = ["#dfaa55", "#b6c57d", "#96c4de", "#e9c292"]
im = Image.new("RGB", (3120, 2784), "#0e1013")
d = ImageDraw.Draw(im)


def label(x, y, value, size, color, font="segoeui.ttf", anchor="lm"):
    d.text(
        (x, y), value, font=ImageFont.truetype(font, size), fill=color, anchor=anchor
    )


label(40, 64, "Arena surfaces", 62, "#f5f4f0", "seguisb.ttf")
label(
    3080,
    71,
    "MACRO TERRAIN     /     10      +      CYCLES OPTIX",
    29,
    "#a9b2bc",
    "consola.ttf",
    "rm",
)
for i, name in enumerate(names):
    x, y = 32 + 1536 * (i % 2), 133 + 1314 * (i // 2)
    pic = Image.open("batch10/" + name + ".png")
    assert pic.size == (1520, 1216)
    im.paste(pic, (x, y))
    d.rectangle((x, y + 1216, x + 1519, y + 1296), "#191e23")
    label(x + 24, y + 1257, "0" + str(i + 1), 32, colors[i], "consolab.ttf")
    label(x + 93, y + 1254, titles[i], 38, "#f0f2f4", "seguisb.ttf")
    label(x + 1490, y + 1258, sub[i], 25, colors[i], "consola.ttf", "rm")
im.save(sys.argv[1])
im.thumbnail((1180, 1180))
im.save("batch10/check.png")
