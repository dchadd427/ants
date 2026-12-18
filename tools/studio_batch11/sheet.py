import io
import json
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sheet = Image.new("RGB", (2888, 2704), "#111417")
draw = ImageDraw.Draw(sheet)
for i, (key, title) in enumerate(
    [
        ("picnic", "Cedar & gingham"),
        ("kitchen", "Ceramic & maple syrup"),
        ("winter", "Snowpack & black ice"),
        ("autumn", "Oak roots & leaf litter"),
    ]
):
    raw = Path(
        "sculpt/actions/p91/native/exports/hyper_biome_" + key + ".glb"
    ).read_bytes()
    off = 20 + struct.unpack_from("<I", raw, 12)[0]
    g = json.loads(raw[20:off])
    for im in g["images"]:
        v = g["bufferViews"][im["bufferView"]]
        start = off + 8 + v["byteOffset"]
        assert Image.open(io.BytesIO(raw[start : start + v["byteLength"]])).size == (
            2048,
            2048,
        )
    print(key, len(g["images"]), "2K maps")
    x = i % 2 * 1448
    y = i // 2 * 1356
    panel = Image.open("batch11/panel%d.png" % i)
    assert panel.size == (1440, 1296)
    sheet.paste(panel, (x, y))
    draw.text(
        (x + 50, y + 1314),
        key.upper(),
        font=ImageFont.truetype("segoeuib.ttf", 30),
        fill="#e3bd83",
        anchor="lm",
    )
    draw.text(
        (x + 1390, y + 1314),
        title,
        font=ImageFont.truetype("segoeui.ttf", 31),
        fill="#e7e5e1",
        anchor="rm",
    )
sheet.save(sys.argv[1])
sheet.thumbnail((1200, 1200))
sheet.save("batch11/preview.jpg", quality=94)
