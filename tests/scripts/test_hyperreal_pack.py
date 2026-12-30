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
        # Pale flecks on unpitted grain, independent of the toasted rims.
        flat = (orm[..., 0] == 255) & (orm[..., 1] >= 226)
        self.assertGreater((color[..., 2][flat] > 180).mean(), .05)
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

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_bowl_grain_and_treasure_anchors(self):
        import numpy as np
        from PIL import Image

        items = packs.read_pack(Path(os.environ["STUDIO_PACK_DIR"]) / "items_3d.pack")
        metrics = json.loads(items["item_metrics.json"])["items"]
        counts = []
        for key in sorted(studio.studio_cereal.BOWL_IDS):
            doc, binary = studio.parse_glb(items[key + ".glb"])
            grain, = [i for i, m in enumerate(doc["materials"]) if m["name"] == "Toasted grain"]
            mat = doc["materials"][grain]
            self.assertNotIn("KHR_materials_clearcoat", mat.get("extensions", {}))
            self.assertTrue({"Milk", "Stoneware", "Steel"} <= {m["name"] for m in doc["materials"]})
            tex = mat["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"]
            view = doc["bufferViews"][doc["images"][doc["textures"][tex]["source"]]["bufferView"]]
            start = view.get("byteOffset", 0)
            orm = np.asarray(Image.open(io.BytesIO(binary[start:start + view["byteLength"]])))
            self.assertGreaterEqual(orm[..., 1].min(), 217)
            self.assertEqual(orm[..., 2].max(), 0)
            prim, = [p for p in doc["meshes"][0]["primitives"] if p["material"] == grain]
            counts.append(doc["accessors"][prim["indices"]]["count"])
        self.assertGreater(counts[0], counts[1])
        self.assertGreater(counts[1], counts[2])

        for key, cx, cz in (("fdpmeat1", 7/32, -17/32), ("bearbod", 10.5/32, 6/32),
                            ("pizzatube", 0, -4.5/32), ("stick2a", 35/32, 29/32)):
            metric = metrics[key]
            w, _, x, z = packs._glb_projected_bounds(items[key + ".glb"])
            self.assertAlmostEqual(metric["ox"] + metric["scale"] * x, cx, places=3)
            self.assertAlmostEqual(metric["oz"] + metric["scale"] * z, cz, places=3)
            if key == "fdpmeat1":
                self.assertAlmostEqual(w * metric["scale"], metric["w_tiles"], places=3)
        hedge = metrics["grassmed2"]
        _, h, _, z = packs._glb_projected_bounds(items["grassmed2.glb"])
        south = hedge["oz"] - .44 + .90 * hedge["scale"] * (z + h/2)
        self.assertAlmostEqual(south, 4., places=3)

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
            materials = {doc["materials"][p["material"]]["name"] for p in parts}
            self.assertTrue({m["name"] for m in pickup["materials"]} <= materials)
            # Keep both straps and the belt on the same rigid torso transform.
            nodes = doc["nodes"]
            names = [n["name"] for n in nodes]
            # Eyes, feelers and jaws must follow the shortened skull through the nod.
            face = nodes[names.index("Compact face")]
            self.assertIn(names.index("Compact face"), nodes[names.index("Move_face")]["children"])
            for child in ("Combat continuous shell", "Move_lookL", "Move_lookR",
                          "Move_feel_left", "Move_feel_right", "Move_jawL", "Move_jawR",
                          "eyelid_combat_0", "eyelid_combat_1"):
                self.assertIn(names.index(child), face["children"])

            def tip(name):
                mesh = doc["meshes"][nodes[names.index(name)]["mesh"]]
                return max(read_accessor(doc, buf, p["attributes"]["POSITION"])[:, 2].max()
                           for p in mesh["primitives"])

            depth = face["scale"][2]
            self.assertLess(depth, 1)
            for jaw in ("Mandible.L", "Mandible.R"):
                protrusion = depth * (tip(jaw) - tip("Combat continuous shell"))
                self.assertGreater(protrusion, .085)
                self.assertLess(protrusion, .10)
            parent = names.index("Move_gear_bandolier")
            self.assertIn(parent, nodes[names.index("Move_body")]["children"])
            self.assertIn(names.index("Body_gear_bandolier"), nodes[parent]["children"])
            for clip in doc["animations"]:
                self.assertFalse(any(ch["target"]["node"] in (parent, names.index("Body_gear_bandolier"))
                                     for ch in clip["channels"]))
            # Both shoulder loops must reach from chest to back above the pickup.
            strap = next(p for p in parts if doc["materials"][p["material"]]["name"] == "webbing")
            dye = doc["materials"][strap["material"]]["pbrMetallicRoughness"]["baseColorFactor"]
            self.assertTrue(dye[2] < .15 < dye[1] < .6 < dye[0])
            piping = read_accessor(doc, buf, strap["attributes"]["COLOR_0"])
            self.assertLess(piping[:, 0].min(), .4)
            self.assertEqual(piping[:, 0].max(), 1)
            xyz = read_accessor(doc, buf, strap["attributes"]["POSITION"])
            for side in (-1, 1):
                loop = xyz[(side * xyz[:, 0] > .10) & (xyz[:, 1] > .58)]
                self.assertGreater(loop[:, 1].max(), .80)
                self.assertGreater(loop[:, 2].max(), .12)
                self.assertLess(loop[:, 2].min(), -.16)
                # The old raised rim reached 0.97 and tilted up toward the neck.
                crown = loop[(side * loop[:, 0] > .235) & (np.abs(loop[:, 2]) < .095)
                             & (loop[:, 1] > .77), 1]
                self.assertLess(crown.max(), .91)
                self.assertLess(np.ptp(crown), .06)
            finishes = {doc["materials"][p["material"]]["name"]:
                        doc["materials"][p["material"]]["pbrMetallicRoughness"] for p in parts}
            self.assertLess(finishes["pouch"]["baseColorFactor"][1],
                            finishes["flap"]["baseColorFactor"][1])
            self.assertLess(finishes["flap"]["baseColorFactor"][1], dye[1] * .7)
            for part in parts:
                normals = read_accessor(doc, buf, part["attributes"]["NORMAL"])
                np.testing.assert_allclose(np.linalg.norm(normals, axis=1), 1, atol=1e-5)

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_bulldog_clearance(self):
        import numpy as np
        from scipy.spatial.transform import Rotation
        from tools.ant_models import combat_neck_stocky as rig, studio_gear

        path = Path(os.environ["STUDIO_PACK_DIR"]) / "ants_3d.pack"
        self.assertGreater(path.stat().st_size, 150 * 2**20)
        ants = packs.read_pack(path)
        for lod in (0, 1):
            blob = ants[f"ant_combat_lod{lod}.glb"]
            doc, binary, _ = rig._split(blob)
            names = [node["name"] for node in doc["nodes"]]
            world = rig._world_matrices(doc)
            seat = names.index(rig.SEAT_NAME)
            pivot = names.index(rig.PIVOT_NAME)
            collar = names.index(rig.COLLAR_NAME)
            np.testing.assert_allclose(doc["nodes"][seat]["translation"], [0, -.074, .271])
            neck = rig._node_prim_views(doc, binary, collar)[0]
            np.testing.assert_allclose([neck[:, 1].min(), neck[:, 1].max()], [.63, .965], atol=1e-6)
            # The high back of the original tube extended behind the skull.
            self.assertGreater(neck[neck[:, 1] > .91, 2].min(), .10)
            self.assertGreater(np.ptp(neck[:, 0]), .34)
            self.assertEqual(len(doc["animations"]), 19)

            def geometry(name):
                return rig._geometry(doc, binary, world[names.index(name)], name)

            matrix, obstacles = rig._clearances(doc, binary, names)
            obstacles.update(studio_gear._jaw_planes(doc, binary, names))
            gear = rig._geometry(doc, binary, matrix)
            for label, planes in obstacles.items():
                with self.subTest(lod=lod, obstacle=label):
                    self.assertGreaterEqual(rig._separation(*gear, planes)[0].min(), .004)
            for name in (rig.BODY, "Body_Deltoid_left", "Body_Deltoid_right", rig.COLLAR_NAME):
                for label in ("head", "jawL", "jawR"):
                    if name == rig.COLLAR_NAME and label == "head":
                        continue  # The collar terminates inside the skull.
                    with self.subTest(lod=lod, mesh=name, sweep=label):
                        self.assertGreater(rig._separation(*geometry(name), obstacles[label])[0].min(), .004)

            # Undo each nod in the torso frame, then undo face compression.
            # The socket radius is measured in the uncompressed eye frame.
            base = world[seat].copy()
            base[:3, 3] = world[pivot][:3, 3]
            points = rig._apply(np.linalg.inv(base) @ world[collar], neck)
            to_face = np.linalg.inv(world[names.index("Compact face")]) @ world[pivot]
            for clip in doc["animations"]:
                track = next(ch for ch in clip["channels"]
                             if ch["target"] == {"node": pivot, "path": "rotation"})
                keys = rig._view(doc, binary, clip["samplers"][track["sampler"]]["output"])
                for start in range(0, len(keys), 32):
                    rotations = Rotation.from_quat(keys[start:start + 32]).as_matrix()
                    local = rig._apply(to_face, (points @ rotations).reshape(-1, 3))
                    for x in rig.EYES:
                        delta = local - [x, rig.EYE_Y, rig.EYE_Z]
                        self.assertGreater(np.min(np.sum(delta**2, axis=1)), .085**2,
                                           (lod, clip["name"], x))

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_bulldog_harness_layers(self):
        import numpy as np
        from tools.ant_models import ant_combat, combat_neck_stocky as rig

        def crosses(edges, triangles):
            # Intersect segments with triangle planes, then check barycentric
            # coordinates. Test both directions to catch a corner piercing a flap.
            origin, b, c = triangles.transpose(1, 0, 2)
            normal = np.cross(b - origin, c - origin)
            for i in range(3):
                start, end = edges[:, i], edges[:, (i + 1) % 3]
                a = np.sum((start - origin) * normal, axis=1)
                z = np.sum((end - origin) * normal, axis=1)
                active = a * z < 0
                t = a[active] / (a[active] - z[active])
                point = start[active] + t[:, None] * (end - start)[active]
                inside = np.ones(len(t), dtype=bool)
                for j in range(3):
                    u, v = triangles[active, j], triangles[active, (j + 1) % 3]
                    inside &= np.sum(np.cross(v - u, point - u) * normal[active], axis=1) >= 0
                if inside.any():
                    return True
            return False

        ants = packs.read_pack(Path(os.environ["STUDIO_PACK_DIR"]) / "ants_3d.pack")
        for lod in (0, 1):
            doc, binary, _ = rig._split(ants[f"ant_combat_lod{lod}.glb"])
            vertices, faces = rig._geometry(doc, binary, np.eye(4))
            # The pack merges parts by material, preserving each part's index range.
            parts = ant_combat.harness_parts(studio=True, low=bool(lod))
            self.assertEqual(sum(finish == "pouch" for _, finish in parts), 12)
            offset, previous = 0, []
            for prim in rig._prims(doc, rig.BANDOLIER_NAME):
                material = doc["materials"][prim["material"]]["name"]
                for mesh, finish in parts:
                    if finish != material:
                        continue
                    count = mesh.indices.size // 3
                    triangles = vertices[faces[offset:offset + count]]
                    offset += count
                    lo, hi = triangles.min(1), triangles.max(1)
                    for label, other, lower, upper in previous:
                        if (hi.max(0) < lower.min(0)).any() or (lo.min(0) > upper.max(0)).any():
                            continue
                        overlap = (lo[:, None, 0] <= upper[:, 0]) & (hi[:, None, 0] >= lower[:, 0])
                        for axis in (1, 2):
                            overlap &= lo[:, None, axis] <= upper[:, axis]
                            overlap &= hi[:, None, axis] >= lower[:, axis]
                        a, b = np.nonzero(overlap)
                        if len(a):
                            self.assertFalse(crosses(triangles[a], other[b]) or crosses(other[b], triangles[a]),
                                             (lod, mesh.name, label))
                    previous.append((mesh.name, triangles, lo, hi))
            self.assertEqual(offset, len(faces))

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_studio_faces_and_sponge(self):
        from tools.ant_models.glb_decimate import read_accessor

        root = Path(os.environ["STUDIO_PACK_DIR"])
        ants = packs.read_pack(root / "ants_3d.pack")
        for lod in (0, 1):
            doc, binary = studio.parse_glb(ants[f"ant_worker_lod{lod}.glb"])
            nodes = {n["name"]: n for n in doc["nodes"]}
            shell = doc["meshes"][nodes["Worker shell"]["mesh"]]["primitives"][0]
            self.assertGreaterEqual(doc["accessors"][shell["indices"]]["count"] // 3, 2000)
            blink = next(a for a in doc["animations"] if a["name"] == "Blink")
            lids = set()
            for ch in blink["channels"]:
                target = ch["target"]
                name = doc["nodes"][target["node"]]["name"]
                keys = read_accessor(doc, binary, blink["samplers"][ch["sampler"]]["output"])
                if name.startswith("Closing lid ") and target["path"] == "translation":
                    self.assertGreater(keys[:, 1].min(), .6)
                    lids.add(name)
                if name.startswith("Ivory.") and target["path"] == "scale":
                    self.assertLess(keys[:, 0].min(), .8)
            self.assertEqual(lids, {"Closing lid 0", "Closing lid 1"})

            doc, _ = studio.parse_glb(ants[f"ant_swimmer_lod{lod}.glb"])
            mask = next(n for n in doc["nodes"] if n.get("extras", {}).get("kit") == "Mask")
            parts = doc["meshes"][mask["mesh"]]["primitives"]
            mats = [doc["materials"][p["material"]] for p in parts]
            # Check the bezel separately from the smaller steel fittings.
            def triangles(node, material):
                mesh = doc["meshes"][node["mesh"]]
                return next(doc["accessors"][p["indices"]]["count"] // 3
                            for p in mesh["primitives"]
                            if doc["materials"][p["material"]]["name"] == material)

            nodes = {n.get("name"): n for n in doc["nodes"]}
            for material in ("dive_steel_hardware", "dive_yellow_silicone"):
                self.assertGreaterEqual(triangles(mask, material), (1500, 740)[lod])
            hose = triangles(nodes["v2.snorkel.001"], "dive_yellow_silicone")
            eyes = triangles(nodes["v2.eyes.001"], "eye_unified_optical")
            self.assertGreaterEqual(hose, (2900, 1400)[lod])
            self.assertGreaterEqual(eyes, (980, 450)[lod])
            skirt, = [m for m in mats if m["name"] == "dive_yellow_silicone"]
            self.assertGreaterEqual(skirt["pbrMetallicRoughness"]["baseColorFactor"][3], .8)
            glass = [m for m in mats if m["name"] == "dive_mask_glass"]
            self.assertEqual(len(glass), 1)
            self.assertEqual(glass[0]["alphaMode"], "BLEND")
            self.assertFalse(glass[0].get("doubleSided", False))
            alpha = glass[0]["pbrMetallicRoughness"]["baseColorFactor"][3]
            self.assertGreaterEqual(alpha, .06)
            self.assertLessEqual(alpha, .10)

        items = packs.read_pack(root / "items_3d.pack")
        for stage in (1, 2, 3):
            doc, binary = studio.parse_glb(items[f"fdtwink{stage}.glb"])
            parts = {doc["materials"][p["material"]]["name"]: p for p in doc["meshes"][0]["primitives"]}
            cake = parts["Butter gold sponge"]
            mr = doc["materials"][cake["material"]]["pbrMetallicRoughness"]
            self.assertGreater(mr["roughnessFactor"], .9)
            self.assertNotIn("metallicRoughnessTexture", mr)
            if stage == 1:
                cream = read_accessor(doc, binary, parts["Vanilla whip"]["attributes"]["POSITION"])
                crust = read_accessor(doc, binary, cake["attributes"]["POSITION"])
                self.assertGreater(cream[:, 1].max(), crust[:, 1].max())

    @unittest.skipUnless(os.getenv("STUDIO_PACK_DIR"), "requires studio repack")
    def test_plush_limbs_pads_and_face(self):
        from tools.ant_models.glb_decimate import read_accessor

        items = packs.read_pack(Path(os.environ["STUDIO_PACK_DIR"]) / "items_3d.pack")

        def surfaces(name):
            doc, binary = studio.parse_glb(items[name])
            result = {}
            for mesh in doc["meshes"]:
                for part in mesh["primitives"]:
                    material = doc["materials"][part["material"]]["name"]
                    xyz = read_accessor(doc, binary, part["attributes"]["POSITION"])
                    indices = read_accessor(doc, binary, part["indices"]).reshape(-1)
                    result[material] = xyz[indices]
            return result

        body = surfaces("bearbod.glb")
        head = surfaces("bearhed.glb")
        for side in (-1, 1):
            self.assertGreaterEqual((side * body["Velour"][:, 0]).max(), .43)
            pads = body["Biscuit"]
            arms = pads[pads[:, 2] < 0]
            feet = pads[pads[:, 2] > .25]
            self.assertGreaterEqual((side * arms[:, 0]).max(), .40)
            self.assertGreaterEqual((side * feet[:, 0]).max(), .25)
            self.assertGreaterEqual((side * head["Velour"][:, 0]).max(), .43)
            self.assertGreaterEqual((side * head["Jet"][:, 0]).max(), .10)
        self.assertGreater(len(head["Crown saddle stitch"]) // 3, 100)
        self.assertGreater(len(head["Floss"]) // 3, 100)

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
