import sys
from pathlib import Path

from PIL import Image

panels = [Image.open(f"gear311/panel{i}.png").convert("RGB") for i in range(4)]
w, h = panels[0].size
assert all(im.size == (w, h) for im in panels)
out = Image.new("RGB", (w * 2, h * 2))
for i, im in enumerate(panels):
    out.paste(im, (i % 2 * w, i // 2 * h))
out.save(Path(sys.argv[1]))
