"""Issue #216 Phase 1 game-LOD asset contracts."""
import io
import sys
import unittest
from pathlib import Path

REPOS = str(Path(__file__).resolve().parents[2])
if REPOS not in sys.path:
    sys.path.insert(0, REPOS)

from tools.ant_models import materials  # noqa: E402
from tools.ant_models.gltf_writer import parse_glb, scene_to_glb_bytes, validate_glb  # noqa: E402
from tools.ant_models.lod_profiles import lod_profile  # noqa: E402
from tools.ant_models.map_items import SPECS_BY_ID, hero_textures, item_materials, resolve_builder  # noqa: E402
from tools.ant_models.map_items.items_anthills import (  # noqa: E402
    HILL_CAP_RAD, HILL_CAP_X, HILL_CAP_Z, HILL_CRATER_X, HILL_CRATER_Z,
)

try:
    import numpy as np  # noqa: E402

    HAS_NUMPY = True
except ImportError:
    np = None  # type: ignore
    HAS_NUMPY = False

try:
    from PIL import Image  # noqa: E402

    HAS_PIL = True
except ImportError:
    Image = None  # type: ignore
    HAS_PIL = False

if HAS_NUMPY:
    from tools.ant_models import textures  # noqa: E402


HILLS = ("GREENHILL", "REDHILL", "BLUEHILL", "BLACKHILL")
FLOWERS = {
    "flower1a": "white", "flower1b": "white", "flower2a": "pink", "flower2b": "rose",
    "flower3a": "lilac", "flower3b": "violet", "flower3c": "googly",
    "flower1": "white", "dflower1": "white",
}


def _scene(name):
    with lod_profile("item_game"):
        return resolve_builder(SPECS_BY_ID[name])()


class HeroMapItems(unittest.TestCase):
    @unittest.skipUnless(HAS_NUMPY and HAS_PIL, "numpy and Pillow are needed")
    def test_texture_channels(self):
        families = (
            "pizza_tube", "pizza_hero", "potted_meat", "hero_organic",
            "foliage", "leaf_vein", "soil", "stone", "metal",
            "petal_daisy_white", "petal_cosmos_pink", "petal_cosmos_rose",
            "petal_lily_lilac", "petal_lily_violet", "petal_lily_googly",
        )
        for family in families:
            with self.subTest(family=family):
                pack = textures.get_texture_pack(family)
                self.assertEqual(pack.size, textures.native_texture_size(family))
                self.assertGreaterEqual(pack.size, 256)
                # Bypass the cache so the second build actually exercises the generator.
                other = textures.get_texture_pack.__wrapped__(family)
                for key in ("base_color_png", "normal_png", "metallic_roughness_png"):
                    data = getattr(pack, key)
                    self.assertTrue(data and data == getattr(other, key), key)
                    with Image.open(io.BytesIO(data)) as image:
                        self.assertEqual(image.format, "PNG")
                        self.assertEqual(image.size, (pack.size, pack.size))
                        self.assertEqual(image.mode, "RGB")
                        self.assertTrue(any(lo < hi for lo, hi in image.getextrema()), key)
                        if family == "pizza_hero" and key == "base_color_png":
                            h = pack.size // 2
                            for box in ((0, 0, h, h), (h, 0, pack.size, h), (0, h, h, pack.size), (h, h, pack.size, pack.size)):
                                self.assertTrue(any(lo < hi for lo, hi in image.crop(box).getextrema()), box)
                        if family == "hero_organic" and key == "base_color_png":
                            h = pack.size // 2
                            for box in ((0, 0, h, pack.size), (h, 0, pack.size, pack.size)):
                                self.assertTrue(any(lo < hi for lo, hi in image.crop(box).getextrema()), box)

    def test_canonical_materials(self):
        item_materials.register_item_materials()
        self.assertEqual(len(hero_textures.HERO_SIZES), 4)
        self.assertEqual(materials.MATERIAL_ORDER, (
            "chitin_team", "chitin_dark", "eye_white", "eye_pupil", "gear_gold", "gear_gold_metal",
            "gear_accent", "gear_dark", "glass_tinted", "glass_clear", "fuse_white", "prop_brown",
            "eye_iris", "eye_limbal", "eye_catchlight", "gear_yellow_plastic", "gear_steel",
            "gear_brass_trim", "bomb_charge", "bomb_cup_trim", "winter_jacket_team",
            "winter_jacket_accent", "winter_jacket_fur", "rain_poncho_team", "rain_poncho_trim",
            "weather_team_patch",
        ))

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_game_exports(self):
        required = {"pizzatube": {"item_pizza_tube", "item_pizza_sauce", "item_tin_aluminum"}}
        for i in range(1, 5):
            required[f"fdpizz{i}"] = {"item_pizza_" + m for m in ("cheese", "crust", "sauce", "pepperoni")}
            if i < 4:
                required[f"fdpizz{i}"].add("item_pizza_basil")
            required[f"fdpmeat{i}"] = {"item_tin_aluminum", "item_potted_meat", "item_potted_meat_fill"}
        for stem, count in (("grass", 4), ("grassmed", 4), ("grassbig", 2)):
            for i in range(1, count + 1):
                required[f"{stem}{i}"] = {"item_grass_blade"}
        for suffix in "1234s":
            required["clover" + suffix] = {"item_clover_leaf"}
            if suffix in "24s":
                required["clover" + suffix].add("item_dewdrop")
        for name, color in FLOWERS.items():
            required[name] = {"item_petal_" + color}
        required["flower3c"].update(("eye_white", "eye_pupil", "item_tongue_pink"))
        for name in HILLS:
            required[name] = {"item_stone_granite", "item_flag_" + name[:-4].lower()}
        self.assertEqual(len(required), 37)
        for name, expected in required.items():
            with self.subTest(name=name):
                scene = _scene(name)
                glb = scene_to_glb_bytes(scene, embed_textures=False)
                info = validate_glb(glb)  # Checks every serialized NORMAL for finiteness.
                self.assertLessEqual(len(info["materials"]), 32)
                self.assertFalse(expected.difference(info["materials"]))
                self.assertAlmostEqual(info["bbox_min"][1], 0, delta=0.002)
                for p in scene.world_parts():
                    if p.material in ("item_potted_meat_fill", "item_clover_leaf"):
                        self.assertTrue(np.isfinite(p.uvs).all())
                        self.assertTrue((np.ptp(p.uvs, axis=0) > 0).all())
                if name in ("dflower1", "flower1", "fdpmeat1"):
                    doc, _ = parse_glb(glb)
                    clips = {a["name"] for a in doc.get("animations", [])}
                    self.assertEqual("Idle" in clips, name != "flower1")  # 421 is the still pose.

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_sealed_half_stays_clear(self):
        sc = _scene("fdpmeat1")
        sheet = next(p for p in sc.nodes["can"] if p.name.endswith("_lid_sheet"))
        angle = np.deg2rad(24)
        axis = np.array([np.cos(angle), 0, -np.sin(angle)])
        underside = sheet.positions[sheet.positions @ axis >= 0, 1].min()
        meat = np.vstack([p.positions for p in sc.nodes["meat_fill"]])
        keys = {c.path: c.values for c in sc.animations[0].channels}
        for scale, offset in zip(keys["scale"], keys["translation"]):
            moved = meat * scale + offset
            self.assertLess(moved[moved @ axis >= 0, 1].max(), underside)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_original_blossom_envelopes(self):
        # Game-LOD min Y, max Y and outer XZ radius before the sculpt pass.
        for name, limits in {
            "flower1a": (0.590945, 0.765466, 0.499928),
            "flower1b": (0.783251, 0.940000, 0.439419),
            "flower2a": (0.760865, 0.940000, 0.495560),
            "flower2b": (0.878784, 0.940000, 0.217912),
            "flower3a": (0.618455, 0.921237, 0.530646),
            "flower3b": (0.771517, 0.940000, 0.291487),
            "flower3c": (0.708481, 0.940000, 0.434415),
            "dflower1": (0.794982, 0.940000, 0.277201),
            "flower1": (0.794982, 0.940000, 0.277201),
        }.items():
            tags = ("petal", "pollen", "groucho", "dark_stitch", "tongue", "eye_")
            x, y, z = np.vstack([p.positions for p in _scene(name).world_parts()
                                 if any(t in p.material for t in tags)]).T
            np.testing.assert_allclose((y.min(), y.max(), np.hypot(x, z).max()), limits,
                                       atol=2e-6, err_msg=name)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_groucho_rig(self):
        for name in ("dflower1", "flower1"):
            sc = _scene(name)
            parts = {p.name for p in sc.world_parts()}
            self.assertIn("groucho_nose", parts)
            for side in "lr":
                for kind in ("frame", "lens", "glint", "spark"):
                    self.assertIn(f"groucho_{kind}_{side}", parts)
            for k in range(9):
                self.assertIn(f"groucho_stache_{k}", parts)
            for stem in ("dflower_lo", "dflower_up"):
                for k in range(5):
                    self.assertIn(stem + str(k), sc.nodes)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_hatch_clearance(self):
        for name in HILLS:
            with self.subTest(name=name):
                sc = _scene(name)
                parts = sc.world_parts()
                self.assertLess(max(p.positions[:, 0].max() for p in parts), 0.50)
                mound = next(p for p in parts if p.name == "hill_mound")
                self.assertAlmostEqual(mound.positions[:, 1].min(), 0, delta=0.002)
                obstacles = [mound]
                for part in parts:
                    if part.name.startswith(("hill_spoil_", "hill_pebble_", "hill_pad_", "hill_twig_",
                                             "gh_node_", "gh_acorn_", "gh_moss_", "hill_vine_", "hill_back_")):
                        x, y, z = part.positions.T
                        self.assertGreaterEqual(y.min(), 0.002, part.name)
                        self.assertLessEqual(x.max(), 0.485, part.name)
                        self.assertGreaterEqual(np.hypot(x-HILL_CAP_X, z-HILL_CAP_Z).min(), 1.4*HILL_CAP_RAD)
                        self.assertGreaterEqual(np.hypot(x-HILL_CRATER_X, z-HILL_CRATER_Z).min(), 0.13)
                        obstacles.append(part)
                # Shear into ray space so both camera directions become vertical.
                tris = np.vstack([p.positions[p.indices.reshape(-1, 3)] for p in obstacles]).astype(float)
                hole = sc.get_world_matrix(next(n for n in sc.nodes if n.endswith("_hatch_hole")))
                for slope in (0, 0.601815 / 0.7986355):
                    for radius, depth in ((0.75, -0.048), (0.82, -0.007)):
                        self._assert_clear(tris, hole, slope, radius*HILL_CAP_RAD, depth)

    def _assert_clear(self, tris, hole, slope, radius, depth):
        a, b, c = tris.transpose(1, 0, 2)
        e, f = b-a, c-a
        ez, fz = e[:, 2]-slope*e[:, 1], f[:, 2]-slope*f[:, 1]
        det = e[:, 0]*fz - f[:, 0]*ez
        inv = np.divide(1, det, out=np.zeros_like(det), where=np.abs(det) > 1e-10)
        for r in np.linspace(0, radius, 6):
            for angle in np.arange(24 if r else 1)*np.pi/12:
                x, y, z, _ = hole @ [r*np.cos(angle), depth, r*np.sin(angle), 1]
                y = max(y, 0.0038)
                dx, dz = x-a[:, 0], z-a[:, 2]-slope*(y-a[:, 1])
                u = (dx*fz - dz*f[:, 0])*inv
                v = (dz*e[:, 0] - dx*ez)*inv
                inside = (inv != 0) & (u >= 0) & (v >= 0) & (u+v <= 1)
                self.assertFalse(np.any(inside & (a[:, 1]+u*e[:, 1]+v*f[:, 1] > y+1e-5)))


if __name__ == "__main__":
    unittest.main()
