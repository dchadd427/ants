from PIL import Image, ImageFont, ImageDraw
import sys
from pathlib import Path

W, H = 1440, 1152
out = Image.new("RGB", (2940, 2516), "#101920")
d = ImageDraw.Draw(out)


def font(size, bold=False):
    return ImageFont.truetype("segoeuib.ttf" if bold else "segoeui.ttf", size)


for i, (title, detail) in enumerate(
    [
        ("Ventral view", "Rest"),
        ("Sternum release", "Low three-quarter"),
        ("Tank and shoulder webbing", "Side profile"),
        ("Underside in motion", "Walk   /   0.20 s"),
    ]
):
    x = 20 + (i % 2) * 1460
    y = 20 + (i // 2) * 1248
    im = Image.open(Path("swimmer22") / ("view%d.png" % i)).convert("RGBA")
    assert im.size == (W, H)
    out.paste(im, (x, y + 76), im)
    d.text((x + 15, y + 7), "0" + str(i + 1), font=font(37, True), fill="#70d7cb")
    d.text((x + 92, y + 7), title, font=font(37, True), fill="#f2f5f8")
    d.text((x + W - 16, y + 13), detail, font=font(31), fill="#b7cbd6", anchor="ra")
out.save(sys.argv[1])
out.thumbnail((1050, 940))
out.save("swimmer22/check.jpg", quality=93)
