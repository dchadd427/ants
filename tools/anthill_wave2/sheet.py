"""Arrange the six Cycles panels in build order, two columns by three rows."""

import sys
from pathlib import Path
from PIL import Image

panels = Path(sys.argv[1])
for i in range(6):
    with Image.open(panels / f"{i}.png") as tile:
        if not i:
            w, h = tile.size
            sheet = Image.new("RGB", (2 * w, 3 * h))
        assert tile.size == (w, h)
        sheet.paste(tile, (w * (i % 2), h * (i // 2)))
sheet.save(sys.argv[2])
