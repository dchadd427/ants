import sys
from pathlib import Path

from PIL import Image

panels = [
    Image.open(Path(sys.argv[2]) / ("panel%d.png" % i)).convert("RGB") for i in range(4)
]
w, h = panels[0].size
sheet = Image.new("RGB", (2 * w, 2 * h))
for i, p in enumerate(panels):
    assert p.size == (w, h)
    sheet.paste(p, ((i % 2) * w, (i // 2) * h))
sheet.save(sys.argv[1])
