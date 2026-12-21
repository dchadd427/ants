"""Bake a four-tile material atlas from the original Atelier PBR maps."""

import io

import numpy as np
from PIL import Image

try:
    from .sculpted_powerups import load_atelier_texture_pack
    from .textures import TexturePack
except ImportError:
    from sculpted_powerups import load_atelier_texture_pack
    from textures import TexturePack


def bake_atlas(size):
    # Clockwise from upper left: stitched lid, leather trim, brass, canvas.
    y, x = np.mgrid[:256, :256] + 0.5
    rng = np.random.default_rng(539)

    def cloud(n):
        noise = Image.fromarray(rng.standard_normal((n, n)).astype("f"))
        return np.asarray(noise.resize((256, 256), Image.Resampling.BICUBIC))

    def tile(family, lid=False):
        pack = load_atelier_texture_pack("atelier_" + family)

        def read(raw):
            return np.array(Image.open(io.BytesIO(raw)).convert("RGB"), dtype=float)

        color = read(pack.base_color_png)
        normal = read(pack.normal_png) - 127.5
        mr = read(pack.metallic_roughness_png)
        stain = cloud(9) * 0.55 + cloud(32) * 0.3 + cloud(96) * 0.15
        height = 0.22 * stain
        color *= (0.87 + 0.15 * stain)[..., None]
        mr[..., 1] -= 18 * stain
        if family == "brass":
            oxide = np.clip(-stain - 0.38, 0, 1)
            color *= 1 - oxide[..., None] * [0.76, 0.32, 0.08]
            mr[..., 2] -= 148 * oxide
            mr[..., 1] += 63 * oxide
            normal[..., :2] *= 1.45
        elif family == "cloth":
            weave = np.sin(x * np.pi / 3) * np.sin(y * np.pi / 3)
            height += 0.25 * weave
            color += 17 * weave[..., None]
        elif lid:
            # Rounded saddle seam with punched holes, raised waxed thread,
            # polished perimeter and contact shadow beneath the closure tab.
            dx, dy = abs(x - 128), abs(y - 128)
            edge = 111 - np.maximum(dx, dy)
            along = np.where(dx > dy, y, x)
            seam = edge - 13
            dash = np.maximum(abs((along + 8) % 16 - 8) - 4.0, 0)
            thread = np.exp(-(dash**2 + seam**2) / 6)
            groove = np.exp(-((seam / 4.5) ** 2))
            wear = np.exp(-(((edge - 2 + stain * 2) / 6) ** 2))
            tab = np.hypot(np.maximum(dx - 37, 0), np.maximum(166 - y, 0))
            ao = 1 - 0.58 * np.exp(-tab / 9) - 0.68 * groove
            color *= ao[..., None]
            color += wear[..., None] * [44, 56, 69] + thread[..., None] * 220
            height += 3.4 * thread - 1.3 * groove - 0.7 * wear
            mr[..., 1] += 40 * groove - 44 * wear

        gy, gx = np.gradient(height)
        normal[..., 0] -= 110 * gx
        normal[..., 1] += 110 * gy
        normal *= 127.5 / np.linalg.norm(normal, axis=2, keepdims=True)
        return color, normal + 127.5, mr

    def encode(a, b, c, d):
        pixels = np.vstack((np.hstack((a, b)), np.hstack((c, d))))
        image = Image.fromarray(np.clip(pixels, 0, 255).astype("uint8"))
        if size != 512:
            image = image.resize((size, size), Image.Resampling.LANCZOS)
        out = io.BytesIO()
        image.quantize(96, dither=Image.Dither.NONE).save(out, format="PNG")
        return out.getvalue()

    tiles = tile("leather", True), tile("leather"), tile("cloth"), tile("brass")
    return TexturePack("combat_belt", size, *(encode(*channel) for channel in zip(*tiles)))
