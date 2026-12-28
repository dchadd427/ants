"""Checks for the optional studio repack and the standard standalone packs."""
import io
import json
import os
import tempfile
import unittest
from pathlib import Path

from tools.ant_models import build_game_pack as packs

try:
    from tools.ant_models import repack_hyperreal_pack as studio
except ModuleNotFoundError as exc:
    if exc.name not in {"PIL", "numpy"}:
        raise
    raise unittest.SkipTest("studio pack tests need NumPy and Pillow") from exc


class StudioPackTests(unittest.TestCase):
    def test_grain_bake_aligns_pits_and_normals(self):
        import numpy as np
        from PIL import Image

        plates = [Image.new("RGB", (128, 128), rgb)
                  for rgb in ((180, 150, 120), (128, 128, 255), (255, 0, 0))]
        baked = studio.studio_cereal.bake_grain(*plates)
        for a, b in zip(baked, studio.studio_cereal.bake_grain(*plates)):
            self.assertEqual(a.tobytes(), b.tobytes())
        color, normal, orm = map(np.asarray, baked)
        pits = orm[..., 0] < 180
        self.assertTrue(pits.any())
        self.assertTrue((color[..., 0][pits] < 150).all())
        self.assertGreater(normal[..., 0].std(), 15)
        np.testing.assert_allclose(np.linalg.norm(normal / 127.5 - 1, axis=2), 1, atol=.015)

    def test_cereal_never_uses_sour_candy(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            names = {"fdfrl1.glb", "fdfrl3.glb", "fdcer1.glb"}
            (root / "hyper_sour_rings.glb").touch()
            self.assertEqual(studio.item_targets(root, names), {})
            oat = root / "hyper_frl_s3.glb"
            bowl = root / "hyper_cereal_s1.glb"
            oat.touch()
            bowl.touch()
            self.assertEqual(studio.item_targets(root, names), {
                "fdfrl1.glb": oat, "fdfrl3.glb": oat, "fdcer1.glb": bowl,
            })

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_cereal_silhouettes(self):
        import numpy as np
        from PIL import Image

        from tools.ant_models.glb_decimate import read_accessor

        items = packs.read_pack(Path(os.environ["STUDIO_PACK_DIR"]) / "items_3d.pack")
        metrics = json.loads(items["item_metrics.json"])["items"]
        for i in range(1, 8):
            key = f"fdfrl{i}"
            with self.subTest(key=key):
                doc, binary = studio.parse_glb(items[key + ".glb"])
                self.assertEqual(metrics[key]["chd_id"], 279 + i)
                self.assertEqual(len(doc["meshes"]), 1)
                self.assertEqual(doc["nodes"][0]["name"], key)
                prim = doc["meshes"][0]["primitives"][0]
                attrs = prim["attributes"]
                xyz = read_accessor(doc, binary, attrs["POSITION"])
                normal = read_accessor(doc, binary, attrs["NORMAL"])
                tangent = read_accessor(doc, binary, attrs["TANGENT"])[:, :3]
                np.testing.assert_allclose(np.linalg.norm(normal, axis=1), 1, atol=1e-5)
                np.testing.assert_allclose((normal * tangent).sum(axis=1), 0, atol=1e-5)
                mat = doc["materials"][prim["material"]]
                self.assertIn("normalTexture", mat)
                self.assertNotIn("KHR_materials_clearcoat", mat.get("extensions", {}))
                pbr = mat["pbrMetallicRoughness"]
                texture = doc["textures"][pbr["metallicRoughnessTexture"]["index"]]
                view = doc["bufferViews"][doc["images"][texture["source"]]["bufferView"]]
                start = view.get("byteOffset", 0)
                orm = np.asarray(Image.open(io.BytesIO(binary[start:start + view["byteLength"]])))
                self.assertGreaterEqual(orm[..., 1].min(), .85 * 255)
                self.assertLessEqual(orm[..., 1].max(), .95 * 255)
                self.assertGreater(np.ptp(orm[..., 1]), 10)
                self.assertEqual(orm[..., 2].max(), 0)
                self.assertGreater(np.ptp(xyz[:, 1]), .115)
                if i == 1:
                    rgb = read_accessor(doc, binary, attrs["COLOR_0"]).mean(axis=0)
                    self.assertGreater(rgb[0], 2 * max(rgb[1:]))
                    self.assertGreater(metrics[key]["scale"], 1.2)
                # At the gameplay pitch the whole rings must retain a visible
                # hole. The two broken variants open towards the left.
                x, y, z = xyz.T
                v = .799 * z - .602 * (y - y.max() / 2)
                if i in (4, 6):
                    # The diagonal fl06 crumb reaches the midline. Its gap
                    # is above the center, between the crumb and the arc.
                    gap = -.045 if i == 6 else 0.
                    self.assertFalse(np.any((x < 0) & (abs(v - gap) < .026)))
                    if i == 6:
                        self.assertTrue(np.any((x < -.15) & (v > .08)))
                else:
                    radius = np.hypot(x, v).min()
                    self.assertGreater(radius, .045)
                    self.assertLess(radius, .075)

    def test_pickup_export_names(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            targets = {"combat": "comb", "fire": "mason", "bomber": "bomb",
                       "thief": "thief", "swimmer": "swim"}
            expected = {}
            for name, code in targets.items():
                path = root / f"hyper_pu_{name}.glb"
                path.touch()
                expected[f"pu_{code}.glb"] = path
            (root / "hyper_wallup04.glb").touch()
            self.assertEqual(studio.item_targets(root, set(expected) | {"wallup04.glb"}), expected)

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_worn_pickup_and_four_slot_tip(self):
        import numpy as np

        from tools.ant_models.glb_decimate import read_accessor

        root = Path(os.environ["STUDIO_PACK_DIR"])
        items = packs.read_pack(root / "items_3d.pack")
        doc, buf = studio.parse_glb(items["steakwhiz.glb"])
        tip, = [p for p in doc["meshes"][0]["primitives"] if doc["materials"][p["material"]]["name"] == "Ivory"]
        x, y, z = read_accessor(doc, buf, tip["attributes"]["POSITION"]).T
        self.assertAlmostEqual(x.min(), -.485, places=6)
        self.assertAlmostEqual(x.max(), -.427, places=6)
        self.assertGreater(np.hypot(y - .19, z).min(), .01)
        # At the exit plane the lip has four separate petals centered on the diagonals.
        angle = np.arctan2(z[x < -.483], y[x < -.483] - .19)
        self.assertEqual(set(np.floor(angle / (np.pi / 2))), {-2, -1, 0, 1})
        self.assertTrue(np.all(np.abs(np.sin(2 * angle)) > .49))

        pickup, _ = studio.parse_glb(items["pu_comb.glb"])
        ants = packs.read_pack(root / "ants_3d.pack")
        for lod in range(2):
            doc, buf = studio.parse_glb(ants[f"ant_combat_lod{lod}.glb"])
            gear = next(n for n in doc["nodes"] if n["name"] == "Body_gear_bandolier")
            parts = doc["meshes"][gear["mesh"]]["primitives"]
            self.assertEqual({doc["materials"][p["material"]]["name"] for p in parts},
                             {m["name"] for m in pickup["materials"]})
            for part in parts:
                normals = read_accessor(doc, buf, part["attributes"]["NORMAL"])
                np.testing.assert_allclose(np.linalg.norm(normals, axis=1), 1, atol=1e-5)

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_studio_pack(self):
        root = Path(os.environ["STUDIO_PACK_DIR"])
        manifest = json.loads((root / "manifest_3d.json").read_bytes())
        for meta in manifest["packs"].values():
            self.assertEqual(packs.verify_pack(root / meta["file"]), meta)
            self.assertLessEqual(meta["raw_bytes"], 256 * 2**20)
        for key in ("raw_bytes", "gz_bytes"):
            self.assertEqual(manifest["totals"][key], sum(m[key] for m in manifest["packs"].values()))
        items = packs.read_pack(root / "items_3d.pack")
        metrics = json.loads(items["item_metrics.json"])["items"]
        for hill in studio.HERO_ITEM_STEMS:
            self.assertEqual(metrics[hill]["scale"], 4.0)
        ants = packs.read_pack(root / "ants_3d.pack")
        for name in studio.HERO_ANTS:
            lods = manifest["ants"][name]
            self.assertLess(lods["lod1"]["triangles"], lods["lod0"]["triangles"])
            for model in lods.values():
                data = ants[model["file"]]
                self.assertEqual(len(data), model["bytes"])
                self.assertEqual(studio._tri_count(data), model["triangles"])
                doc, binary = studio.parse_glb(data)
                self.assertTrue(doc["skins"])
                if name == "bomber":
                    studio.check_bomber_walk(doc, binary)
                for mesh in doc["meshes"]:
                    for prim in mesh["primitives"]:
                        count = doc["accessors"][prim["attributes"]["POSITION"]]["count"]
                        for target in prim.get("targets", []):
                            for idx in target.values():
                                self.assertEqual(doc["accessors"][idx]["count"], count)
