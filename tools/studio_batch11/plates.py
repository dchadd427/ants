import sys
from pathlib import Path

import numpy as np
from PIL import Image

root = Path(sys.argv[1])
sheet = Image.open(next(root.glob("arena_biomes_ground_tiles_concept_sheet_*.jpg")))
N = 2048
rng = np.random.default_rng(332)
y, x = np.indices((N, N), dtype="f") / N


def noise(w, h=None):
    return np.asarray(
        Image.fromarray(rng.standard_normal((h or w, w), dtype="f")).resize((N, N), 3)
    )


def sample(im):
    a = np.asarray(im.convert("L").resize((N, N), 3), dtype="f")
    return (a - a.mean()) / a.std()


def save(name, rgb, h, r, s):
    print(name, flush=True)
    dy, dx = np.gradient(h * s)
    a = 1 / np.sqrt(1 + dx * dx + dy * dy)
    for key, channels in [
        ("base", rgb),
        ("normal", [(1 - dx * a) * 127.5, (1 + dy * a) * 127.5, (1 + a) * 127.5]),
        ("orm", [255 + np.minimum(h, 0) * 17, 255 * r - h * 10, 0 * x]),
    ]:
        Image.fromarray(np.clip(np.stack(channels, 2), 0, 255).astype("B")).save(
            "batch11/" + name + key + ".jpg", quality=94, subsampling=0
        )


def tone(c, h, k):
    return [i + h * k for i in c]


fine = noise(N)
p = sample(sheet.crop((417, 528, 525, 602)))
h = noise(12) * 0.35 + p * 0.32 + fine * 0.33 + noise(650) * 0.21
save("glaze", tone([229, 215, 191], h, 9), h, 0.34, 0.064)
p = sample(sheet.crop((685, 389, 806, 493)))
h = p * 0.45 + noise(55) * 0.25 + noise(720) * 0.6 + fine * 0.7
save("snow", tone([225, 237, 248], h, 8), h, 0.66, 0.43)
h = p * 0.5 + noise(10) * 0.7 + noise(90) * 0.25 + fine * 0.09
save("ice", tone([135, 181, 207], h, 21), h, 0.13, 0.12)
p = sample(
    Image.open(next(root.glob("photo_tex_wet_mud_bridge*.jpg"))).crop(
        (0, 570, 500, 1000)
    )
)
h = p + 0.36 * noise(530) + 0.24 * fine
save("soil", tone([86, 58, 37], h, 17), h, 0.87, 0.59)
p = sample(
    sheet.transform((141, 39), Image.Transform.AFFINE, (0.8, 0.6, 6, -0.6, 0.8, 534), 3)
)
v = y + 0.008 * noise(4, 9) + 0.002 * noise(12, 38)
for i, j in [(0.22, 0.28), (0.74, 0.71), (0.45, 0.89)]:
    d = np.hypot((x - i) * 0.48, v - j)
    v += 0.044 * np.exp(-d * 38)
h = (
    0.55 * p
    + 0.33 * noise(8, 230)
    + 0.25 * noise(140, 900)
    + 0.19 * fine
    + 0.43 * noise(6, 48)
)
h -= 1.6 * (0.5 + 0.5 * np.sin(v * 640 + noise(4, 42))) ** 6
h -= np.maximum(0, noise(9, 870) - 1.6) * 1.8
save("cedar", tone([169, 131, 97], h, 32), h, 0.75, 0.39)
a = (np.floor(x * 16) % 2 + np.floor(y * 16) % 2) * 0.5
h = np.sin(1608 * x) * np.sin(1608 * y) + 0.42 * fine + 0.28 * p
save(
    "linen",
    [244 - a * 65 + 10 * h, 235 - a * 214 + 11 * h, 218 - a * 183 + 11 * h],
    h,
    0.84,
    0.39,
)

p = sample(Image.open(next(root.glob("photo_tex_mossy_granite_rock*.jpg"))))
h = 0.61 * p + 0.39 * noise(50) + 0.38 * noise(320) + 0.34 * fine
save("litter", tone([201, 184, 148], h, 40), h, 0.84, 0.47)
