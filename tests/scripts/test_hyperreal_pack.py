"""Checks for the optional studio repack and the standard standalone packs."""
import json
import os
from pathlib import Path
import tempfile
import unittest

from tools.ant_models import build_game_pack as packs
try:
    from tools.ant_models import repack_hyperreal_pack as studio
except ModuleNotFoundError as exc:
    if exc.name not in {"PIL", "numpy"}:
        raise
    raise unittest.SkipTest("studio pack tests need NumPy and Pillow") from exc


class StudioPackTests(unittest.TestCase):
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
