#!/usr/bin/env python3
"""Unit tests for procedural 3D ant modeling core, glTF 2.0 writer, base ant, and build pipeline.

Pure-stdlib material and .glb validation tests run unconditionally (including on CI
runners without numpy/Pillow). Mesh generation and software preview tests are gated
with @unittest.skipUnless so local runs verify everything and CI never fails on
optional imaging packages.
"""
from __future__ import annotations

import glob
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)

from tools.ant_models import gltf_writer, materials  # noqa: E402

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
    from tools.ant_models import base_ant, build_all, mesh_core, textures  # noqa: E402


class _TinyPart:
    """Pure-Python MeshPart stand-in for testing gltf_writer without numpy."""

    def __init__(self, name, material, positions, normals, indices):
        self.name = name
        self.material = material
        self.positions = positions
        self.normals = normals
        self.indices = indices


class _TinyScene:
    """Pure-Python SceneBuilder stand-in for testing gltf_writer without numpy."""

    def __init__(self, name, nodes):
        self.name = name
        self._nodes = nodes

    def node_names(self):
        return [k for k, v in self._nodes.items() if v]

    def get_node(self, node_name):
        return list(self._nodes.get(node_name, ()))


def _make_pure_python_tetra_scene():
    # Regular tetrahedron with outward CCW faces and unit vertex normals.
    verts = [
        (0.0, 1.0, 0.0),
        (-0.866025, 0.0, -0.5),
        (0.866025, 0.0, -0.5),
        (0.0, 0.0, 1.0),
    ]
    cx = sum(v[0] for v in verts) / 4.0
    cy = sum(v[1] for v in verts) / 4.0
    cz = sum(v[2] for v in verts) / 4.0
    norms = []
    for x, y, z in verts:
        dx, dy, dz = x - cx, y - cy, z - cz
        d = math.sqrt(dx * dx + dy * dy + dz * dz)
        norms.append((dx / d, dy / d, dz / d))
    indices = [
        0, 1, 3,
        0, 3, 2,
        0, 2, 1,
        1, 2, 3,
    ]
    part = _TinyPart("tetra", "chitin_team", verts, norms, indices)
    return _TinyScene("tiny_ant", {"body": [part]})


class MaterialsContract(unittest.TestCase):
    EXPECTED_NAMES = (
        "chitin_team",
        "chitin_dark",
        "eye_white",
        "eye_pupil",
        "gear_gold",
        "gear_gold_metal",
        "gear_accent",
        "gear_dark",
        "glass_tinted",
        "glass_clear",
        "fuse_white",
        "prop_brown",
        "eye_iris",
        "eye_limbal",
        "eye_catchlight",
        "gear_yellow_plastic",
        "gear_steel",
        "gear_brass_trim",
        "bomb_charge",
        "bomb_cup_trim",
        "winter_jacket_team",
        "winter_jacket_accent",
        "winter_jacket_fur",
        "rain_poncho_team",
        "rain_poncho_trim",
        "weather_team_patch",
    )

    def test_all_canonical_materials_present(self):
        self.assertEqual(materials.MATERIAL_ORDER, self.EXPECTED_NAMES)
        for name in self.EXPECTED_NAMES:
            spec = materials.get_material(name)
            self.assertEqual(spec.name, name)
            self.assertEqual(len(spec.base_color), 4)
            for c in spec.base_color:
                self.assertTrue(0.0 <= c <= 1.0)
            self.assertTrue(0.0 <= spec.metallic <= 1.0)
            self.assertTrue(0.0 <= spec.roughness <= 1.0)
            gltf = spec.to_gltf_dict()
            self.assertEqual(gltf["name"], name)
            pbr = gltf["pbrMetallicRoughness"]
            self.assertEqual(len(pbr["baseColorFactor"]), 4)

    def test_to_gltf_dict_emits_iec_linear_base_color(self):
        # Verify IEC 61966-2-1 sRGB EOTF on toe, gamma curve, and endpoints.
        self.assertEqual(materials.srgb_to_linear(0.0), 0.0)
        self.assertEqual(materials.srgb_to_linear(1.0), 1.0)
        self.assertAlmostEqual(materials.srgb_to_linear(0.04045), 0.04045 / 12.92, places=7)
        self.assertAlmostEqual(materials.srgb_to_linear(0.5), ((0.5 + 0.055) / 1.055) ** 2.4, places=7)

        # Verify every canonical material converts RGB to linear and keeps alpha linear.
        for name in self.EXPECTED_NAMES:
            spec = materials.get_material(name)
            bcf = spec.to_gltf_dict()["pbrMetallicRoughness"]["baseColorFactor"]
            for k in range(3):
                expected = materials.srgb_to_linear(spec.base_color[k])
                self.assertAlmostEqual(bcf[k], expected, places=5, msg=f"{name}[{k}]")
                if 0.0 < spec.base_color[k] < 1.0:
                    self.assertLess(bcf[k], spec.base_color[k], f"{name}[{k}] should be linear (< sRGB)")
            self.assertAlmostEqual(bcf[3], spec.base_color[3], places=6)

        # Verify custom alpha stays linear (unconverted by EOTF) and enables BLEND.
        translucent = materials.MaterialSpec("test_alpha", (0.5, 0.5, 0.5, 0.5), 0.0, 0.5)
        t_dict = translucent.to_gltf_dict()
        bcf = t_dict["pbrMetallicRoughness"]["baseColorFactor"]
        self.assertAlmostEqual(bcf[0], ((0.5 + 0.055) / 1.055) ** 2.4, places=5)
        self.assertAlmostEqual(bcf[3], 0.5, places=6)
        self.assertEqual(t_dict["alphaMode"], "BLEND")
        self.assertTrue(t_dict["doubleSided"])

        # Verify serialized GLB carries IEC-linear baseColorFactor in its JSON chunk.
        glb = gltf_writer.scene_to_glb_bytes(_make_pure_python_tetra_scene())
        doc, _ = gltf_writer.parse_glb(glb)
        chitin = materials.get_material("chitin_team")
        glb_bcf = doc["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"]
        for k in range(3):
            self.assertAlmostEqual(glb_bcf[k], materials.srgb_to_linear(chitin.base_color[k]), places=5)
        self.assertAlmostEqual(glb_bcf[3], 1.0, places=6)

    def test_glass_materials_emit_blend_alpha_mode(self):
        for name in ("glass_tinted", "glass_clear"):
            spec = materials.get_material(name)
            gltf = spec.to_gltf_dict()
            self.assertEqual(gltf["alphaMode"], "BLEND", name)
            self.assertTrue(gltf["doubleSided"], name)
            alpha = gltf["pbrMetallicRoughness"]["baseColorFactor"][3]
            self.assertGreater(alpha, 0.0, name)
            self.assertLess(alpha, 0.70, name)
        # Opaque chitin remains OPAQUE with alpha == 1.0.
        chitin_gltf = materials.get_material("chitin_team").to_gltf_dict()
        self.assertEqual(chitin_gltf["alphaMode"], "OPAQUE")
        self.assertAlmostEqual(chitin_gltf["pbrMetallicRoughness"]["baseColorFactor"][3], 1.0, places=6)
        self.assertNotIn("emissiveFactor", chitin_gltf)

        # Eye catchlight emits linear emissiveFactor and limbal ring is registered.
        glint_gltf = materials.get_material("eye_catchlight").to_gltf_dict()
        self.assertIn("emissiveFactor", glint_gltf)
        self.assertGreater(glint_gltf["emissiveFactor"][0], 0.14)
        self.assertLessEqual(glint_gltf["pbrMetallicRoughness"]["roughnessFactor"], 0.06)
        self.assertIn("eye_limbal", materials.MATERIALS)
        # Molded satin yellow beach-toy plastic has no woven cloth texture.
        yp = materials.get_material("gear_yellow_plastic")
        self.assertIsNone(yp.texture_family)
        self.assertTrue(0.45 <= yp.roughness <= 0.65, f"expected satin plastic roughness, got {yp.roughness}")

        # Pure-stdlib GLB validator accepts BLEND glass materials cleanly.
        glass_scene = _make_pure_python_tetra_scene()
        glass_scene._nodes["body"][0].material = "glass_tinted"
        stats = gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(glass_scene))
        self.assertEqual(stats["materials"], ["glass_tinted"])

    def test_unknown_material_raises(self):
        with self.assertRaises(KeyError):
            materials.get_material("does_not_exist")

    def test_team_palettes_cover_all_four_teams(self):
        for team in ("green", "red", "blue", "black"):
            self.assertIn(team, materials.TEAM_COLORS)
            self.assertIn("chitin_team", materials.TEAM_COLORS[team])
            self.assertIn("chitin_dark", materials.TEAM_COLORS[team])
            c_team = materials.material_color("chitin_team", team=team)
            self.assertEqual(len(c_team), 4)
        self.assertNotEqual(
            materials.material_color("chitin_team", "green"),
            materials.material_color("chitin_team", "red"),
        )


class GltfWriterPureStdlib(unittest.TestCase):
    def test_roundtrip_and_determinism_without_numpy(self):
        scene = _make_pure_python_tetra_scene()
        glb1 = gltf_writer.scene_to_glb_bytes(scene)
        glb2 = gltf_writer.scene_to_glb_bytes(scene)
        self.assertEqual(glb1, glb2)
        self.assertEqual(len(glb1) % 4, 0)

        stats = gltf_writer.validate_glb(glb1)
        self.assertEqual(stats["triangles"], 4)
        self.assertEqual(stats["vertices"], 4)
        self.assertEqual(stats["materials"], ["chitin_team"])
        self.assertIn("tiny_ant", stats["nodes"])
        self.assertIn("body", stats["nodes"])
        self.assertAlmostEqual(stats["bbox_min"][1], 0.0, places=4)
        self.assertAlmostEqual(stats["bbox_max"][1], 1.0, places=4)

        with tempfile.TemporaryDirectory() as tmp:
            out_path = os.path.join(tmp, "tetra.glb")
            file_stats = gltf_writer.write_glb(scene, out_path)
            self.assertEqual(file_stats["triangles"], 4)
            self.assertEqual(gltf_writer.validate_glb(out_path)["byte_length"], len(glb1))

    def test_validator_rejects_corrupted_glb(self):
        good = bytearray(gltf_writer.scene_to_glb_bytes(_make_pure_python_tetra_scene()))

        bad_magic = bytearray(good)
        bad_magic[0:4] = b"NOPE"
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(bad_magic)

        truncated = bytes(good[:-4])
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(truncated)

        # Non-unit normal rejected.
        bad_norm_scene = _make_pure_python_tetra_scene()
        bad_norm_scene._nodes["body"][0].normals[0] = (0.0, 5.0, 0.0)
        bad_norm_glb = gltf_writer.scene_to_glb_bytes(bad_norm_scene)
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(bad_norm_glb)

        # Degenerate triangle (duplicate vertex index) rejected.
        bad_tri_scene = _make_pure_python_tetra_scene()
        bad_tri_scene._nodes["body"][0].indices[1] = bad_tri_scene._nodes["body"][0].indices[0]
        bad_tri_glb = gltf_writer.scene_to_glb_bytes(bad_tri_scene)
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(bad_tri_glb)

        # NaN coordinate rejected at serialization time.
        nan_scene = _make_pure_python_tetra_scene()
        nan_scene._nodes["body"][0].positions[0] = (float("nan"), 1.0, 0.0)
        with self.assertRaises(ValueError):
            gltf_writer.scene_to_glb_bytes(nan_scene)

        # Corrupted BIN float (NaN injected directly into valid GLB) rejected by validator.
        doc, bin_data = gltf_writer.parse_glb(bytes(good))
        json_len = struct.unpack_from("<I", good, 12)[0]
        bin_start = 12 + 8 + json_len + 8
        nan_glb = bytearray(good)
        struct.pack_into("<f", nan_glb, bin_start, float("nan"))
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(nan_glb)
        self.assertGreater(len(doc["meshes"]), 0)
        self.assertGreater(len(bin_data), 0)

    def test_hierarchy_parent_child_and_translation_rotation_animations(self):
        """Pure-stdlib verification of parent->child glTF node DAG + translation & rotation clips."""
        base = _make_pure_python_tetra_scene()

        class _StubXf:
            def __init__(self, translation=(0.0, 0.0, 0.0), rotation=(0.0, 0.0, 0.0, 1.0), scale=(1.0, 1.0, 1.0)):
                self.translation = translation
                self.rotation = rotation
                self.scale = scale

        class _StubCh:
            def __init__(self, target_node, path, times, values):
                self.target_node = target_node
                self.path = path
                self.times = times
                self.values = values
                self.interpolation = "LINEAR"

        class _StubClip:
            def __init__(self, name, channels):
                self.name = name
                self.channels = channels

        base._nodes["pivot"] = []
        base._parents = {"body": "pivot"}
        base._xfs = {"pivot": _StubXf((0.0, 0.5, 0.0)), "body": _StubXf((0.0, -0.5, 0.0))}
        base.get_node_parent = lambda n: base._parents.get(n)
        base.get_node_transform = lambda n: base._xfs.get(n)
        base.hierarchy_node_names = lambda: ["pivot", "body"]
        s45 = math.sin(0.25)
        c45 = math.cos(0.25)
        base.animations = [
            _StubClip(
                "Idle",
                [
                    _StubCh("pivot", "translation", [0.0, 0.5, 1.0], [(0.0, 0.5, 0.0), (0.0, 0.6, 0.0), (0.0, 0.5, 0.0)]),
                    _StubCh("pivot", "rotation", [0.0, 0.5, 1.0], [(0.0, 0.0, 0.0, 1.0), (s45, 0.0, 0.0, c45), (0.0, 0.0, 0.0, 1.0)]),
                ],
            )
        ]

        glb = gltf_writer.scene_to_glb_bytes(base)
        stats = gltf_writer.validate_glb(glb)
        self.assertIn("pivot", stats["nodes"])
        self.assertIn("body", stats["nodes"])
        self.assertEqual(stats["animations"], ["Idle"])
        # Composed parent (+0.5) + child (-0.5) preserves exact world bounds [0, 1].
        self.assertAlmostEqual(stats["bbox_min"][1], 0.0, places=4)
        self.assertAlmostEqual(stats["bbox_max"][1], 1.0, places=4)

        doc, bin_data = gltf_writer.parse_glb(glb)
        by_name = {n["name"]: (i, n) for i, n in enumerate(doc["nodes"])}
        piv_i, piv_node = by_name["pivot"]
        body_i, _ = by_name["body"]
        self.assertIn(body_i, piv_node.get("children", []))
        self.assertNotIn(body_i, doc["nodes"][0].get("children", []))

        # Validator rejects cyclic node.children graphs.
        doc["nodes"][body_i]["children"] = [piv_i]
        bad_json = gltf_writer._pad4(json.dumps(doc, separators=(",", ":")).encode("utf-8"), b" ")
        bad_bin = gltf_writer._pad4(bin_data, b"\x00")
        total = 12 + 8 + len(bad_json) + 8 + len(bad_bin)
        bad_glb = (
            struct.pack("<III", gltf_writer.GLB_MAGIC, gltf_writer.GLB_VERSION, total)
            + struct.pack("<II", len(bad_json), gltf_writer.CHUNK_JSON)
            + bad_json
            + struct.pack("<II", len(bad_bin), gltf_writer.CHUNK_BIN)
            + bad_bin
        )
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(bad_glb)

    def test_existing_built_glb_files_validate(self):
        models_dir = os.path.join(REPO, "tools", "ant_models", "models")
        glbs = sorted(glob.glob(os.path.join(models_dir, "*.glb"))) if os.path.isdir(models_dir) else []
        if glbs:
            for glb_path in glbs:
                stats = gltf_writer.validate_glb(glb_path)
                self.assertGreater(stats["triangles"], 0, glb_path)
                self.assertGreaterEqual(stats["bbox_min"][1], -0.02, glb_path)
                self.assertLessEqual(stats["bbox_min"][1], 0.05, glb_path)
            return
        if not HAS_NUMPY:
            self.skipTest("no prebuilt tools/ant_models/models/*.glb and numpy is not installed")
        with tempfile.TemporaryDirectory() as tmp:
            build_all.build_all(out_dir=tmp, quiet=True)
            built_glbs = sorted(glob.glob(os.path.join(tmp, "*.glb")))
            self.assertEqual(len(built_glbs), len(build_all.ANT_CLASSES))
            for glb_path in built_glbs:
                stats = gltf_writer.validate_glb(glb_path)
                self.assertGreater(stats["triangles"], 0, glb_path)
                self.assertGreaterEqual(stats["bbox_min"][1], -0.02, glb_path)
                self.assertLessEqual(stats["bbox_min"][1], 0.05, glb_path)


@unittest.skipUnless(HAS_NUMPY, "numpy is needed")
class MeshCorePrimitives(unittest.TestCase):
    def _assert_valid_closed_mesh(self, part, *, min_tris: int = 8):
        self.assertEqual(part.positions.dtype, np.float32, part.name)
        self.assertEqual(part.normals.dtype, np.float32, part.name)
        self.assertEqual(part.uvs.dtype, np.float32, part.name)
        self.assertEqual(part.colors.dtype, np.float32, part.name)
        self.assertEqual(part.indices.dtype, np.uint32, part.name)
        self.assertEqual(part.uvs.shape, (len(part.positions), 2), part.name)
        self.assertEqual(part.colors.shape, (len(part.positions), 3), part.name)
        self.assertGreaterEqual(part.triangle_count(), min_tris, part.name)
        self.assertTrue(np.all(np.isfinite(part.positions)), part.name)
        self.assertTrue(np.all(np.isfinite(part.normals)), part.name)
        self.assertTrue(np.all(np.isfinite(part.uvs)), part.name)
        self.assertTrue(np.all(np.isfinite(part.colors)), part.name)

        n_lens = np.linalg.norm(part.normals.astype(np.float64), axis=1)
        self.assertTrue(np.allclose(n_lens, 1.0, atol=1e-4), f"{part.name}: non-unit normals")

        idx = part.indices.reshape(-1, 3)
        self.assertTrue(np.all(idx < len(part.positions)), part.name)
        self.assertTrue(np.all(idx[:, 0] != idx[:, 1]), part.name)
        self.assertTrue(np.all(idx[:, 1] != idx[:, 2]), part.name)
        self.assertTrue(np.all(idx[:, 0] != idx[:, 2]), part.name)

        vol = mesh_core.signed_volume(part.positions, part.indices)
        self.assertGreater(vol, 1e-7, f"{part.name}: expected positive outward signed volume, got {vol}")

        # Verify vertex normals point in the same hemisphere as geometric face normals.
        pos64 = part.positions.astype(np.float64)
        v0, v1, v2 = pos64[idx[:, 0]], pos64[idx[:, 1]], pos64[idx[:, 2]]
        face_n = np.cross(v1 - v0, v2 - v0)
        area = np.linalg.norm(face_n, axis=1)
        non_degen = area > 1e-10
        avg_vn = (part.normals[idx[:, 0]] + part.normals[idx[:, 1]] + part.normals[idx[:, 2]]) / 3.0
        dots = np.sum(face_n[non_degen] * avg_vn[non_degen], axis=1)
        self.assertGreater(float(np.mean(dots > 0.0)), 0.98, f"{part.name}: normals disagree with winding")

    def test_all_primitives_have_outward_winding_and_unit_normals(self):
        prims = [
            mesh_core.superellipsoid(0.3, 0.25, 0.28, e1=0.7, e2=0.75, name="vinyl_head"),
            mesh_core.sphere(0.25, name="sphere"),
            mesh_core.ellipsoid(0.2, 0.3, 0.15, name="ellipsoid"),
            mesh_core.swept_tube([(0, 0, 0), (0.1, 0.2, 0.1), (0.2, 0.4, 0.0)], [0.04, 0.03, 0.05], name="open_tube"),
            mesh_core.curved_tube([(0, 0, 0), (0.2, 0.1, 0.1), (0.3, 0.3, -0.1), (0.1, 0.4, 0.2)], 0.03, name="curved_tube"),
            mesh_core.swept_tube(
                [(0.3, 0, 0), (0, 0, 0.3), (-0.3, 0, 0), (0, 0, -0.3)],
                (0.04, 0.025),
                closed=True,
                smooth_subdiv=5,
                name="closed_loop_tube",
            ),
            mesh_core.lathe([(0.0, 0.0), (0.15, 0.1), (0.12, 0.3), (0.0, 0.4)], name="teardrop_lathe"),
            mesh_core.lathe([(0.12, 0.3), (0.15, 0.1), (0.10, 0.0)], cap_bottom=True, cap_top=True, name="reversed_lathe"),
            mesh_core.cylinder(0.10, 0.08, 0.30, bevel=0.02, axis="z", name="beveled_cyl"),
            mesh_core.cone(0.12, 0.25, name="cone"),
            mesh_core.capsule(0.06, 0.20, axis="x", name="capsule_x"),
            mesh_core.torus_arc(0.20, 0.04, plane="xy", name="torus_full"),
            mesh_core.torus_arc(0.20, 0.04, start_ang=0.2, end_ang=2.5, plane="xz", name="torus_open_arc"),
            mesh_core.rounded_box(0.4, 0.3, 0.2, bevel=0.05, segs=3, name="beveled_box"),
            mesh_core.rounded_box(0.3, 0.3, 0.3, bevel=0.0, name="sharp_box"),
            mesh_core.hemisphere_shell(
                0.26,
                0.22,
                0.26,
                thickness=0.03,
                start_phi=-0.1,
                deform_fn=lambda p: np.column_stack([p[:, 0], p[:, 1], p[:, 2] + 0.05 * np.clip(p[:, 2], 0, None)]),
                name="helmet_shell",
            ),
            mesh_core.extrude_polygon(
                [(-0.1, -0.1), (0.1, -0.1), (0.1, 0.0), (0.0, 0.0), (0.0, 0.1), (-0.1, 0.1)],
                depth=0.04,
                name="nonconvex_L",
            ),
        ]
        for p in prims:
            self._assert_valid_closed_mesh(p)

    def test_transforms_mirror_and_winding_repair(self):
        box = mesh_core.rounded_box(0.4, 0.2, 0.3, bevel=0.04)
        bmin, bmax = box.bounds()
        self.assertTrue(np.allclose(bmax - bmin, [0.4, 0.2, 0.3], atol=1e-4))

        moved = box.rotate_xyz(15, 30, 45, degrees=True).scale(1.2, 0.8, 1.0).translate(0.5, 0.2, -0.3)
        self._assert_valid_closed_mesh(moved)

        mirrored = moved.mirror_x("box_r")
        self._assert_valid_closed_mesh(mirrored)
        self.assertAlmostEqual(float(mirrored.bounds()[0][0]), -float(moved.bounds()[1][0]), places=4)

        neg_scaled = box.scale(-1.0, 1.0, 1.0)
        self._assert_valid_closed_mesh(neg_scaled)

        # Deliberately invert winding and confirm ensure_outward restores positive volume.
        flipped = mesh_core.MeshPart(
            "flipped",
            "gear_gold",
            box.positions.copy(),
            -box.normals.copy(),
            box.indices.reshape(-1, 3)[:, [0, 2, 1]].reshape(-1),
        )
        self.assertLess(mesh_core.signed_volume(flipped.positions, flipped.indices), 0.0)
        fixed = flipped.ensure_outward()
        self._assert_valid_closed_mesh(fixed)


@unittest.skipUnless(HAS_NUMPY, "numpy is needed")
class BaseAntAndBuildPipeline(unittest.TestCase):
    REQUIRED_ANCHORS = (
        "head_center",
        "head_top",
        "head_radius",
        "head_radii",
        "brow_y",
        "back_anchor",
        "right_hand",
        "left_hand",
        "ground_y",
        "eye_left",
        "eye_right",
        "eye_center",
    )

    def test_base_ant_grounding_proportions_and_anchors(self):
        scene, anchors = base_ant.build_base_ant("ant_test")
        for key in self.REQUIRED_ANCHORS + (
            "crouch",
            "eyelid_closed_angle",
            "foot_mid_left",
            "foot_mid_right",
            "foot_rear_left",
            "foot_rear_right",
        ):
            self.assertIn(key, anchors)

        self.assertAlmostEqual(anchors["ground_y"], 0.0, places=5)
        self.assertAlmostEqual(anchors["crouch"], 0.0, places=5)
        self.assertGreater(anchors["left_hand"][0], 0.0)
        self.assertLess(anchors["right_hand"][0], 0.0)
        self.assertTrue(0.85 <= anchors["head_top"][1] <= 0.96, f"unexpected head_top {anchors['head_top'][1]}")
        hrx, hry, hrz = anchors["head_radii"]
        self.assertTrue(0.20 <= hrx <= 0.24, f"unexpected iconic 1998 head radius {hrx}")
        self.assertGreater(hrx, hry, "soft-cube head should be slightly wider than tall")
        self.assertGreater(hry, hrz, "head should be narrower front-to-back than tall")
        self.assertGreater(anchors["eyelid_closed_angle"], 0.9)
        # Petite 1998 thorax should be noticeably slimmer than the iconic head (~half head width).
        thorax_w = max(float(p.bounds()[1][0] - p.bounds()[0][0]) for p in scene.get_node("body") if p.name == "thorax_core")
        self.assertLess(thorax_w, hrx * 1.15, f"expected petite thorax narrower than head, got {thorax_w:.3f}")

        glb_bytes = gltf_writer.scene_to_glb_bytes(scene)
        stats = gltf_writer.validate_glb(glb_bytes)
        self.assertGreater(stats["triangles"], 1000)
        self.assertAlmostEqual(stats["bbox_min"][1], 0.0, delta=1e-3)
        self.assertTrue(0.96 <= stats["bbox_max"][1] <= 1.15, f"unexpected height {stats['bbox_max'][1]}")
        width, _, depth = stats["dimensions"]
        self.assertTrue(0.40 <= width <= 0.56, f"unexpected slim width {width}")
        self.assertLessEqual(depth, 0.66, f"expected compact tucked Z depth matching 901 E sprite, got {depth}")
        self.assertGreaterEqual(stats["bbox_min"][2], -0.38, f"gaster protrudes too far back: {stats['bbox_min'][2]}")
        self.assertLessEqual(width / stats["bbox_max"][1], 0.50, "expected upright slim W/H ratio")
        for expected_node in ("ant_test", "head", "eyes", "eyelid_left", "eyelid_right", "antennae", "body", "arms", "legs"):
            self.assertIn(expected_node, stats["nodes"])
        self.assertIn("Blink", stats["animations"])
        self.assertIn("eye_iris", stats["materials"])
        self.assertIn("eye_limbal", stats["materials"])
        self.assertIn("eye_catchlight", stats["materials"])
        self.assertTrue(stats["has_uvs"])
        self.assertTrue(stats["has_ao"])
        self.assertGreaterEqual(stats["textures"], 3)
        self.assertGreaterEqual(stats["images"], 3)
        self.assertLess(stats["byte_length"], 1_800_000)

    def test_pbr_textures_and_baked_crevice_ao(self):
        # Verify all 4 procedural texture families encode valid PNGs and cache deterministically.
        for fam, exp_size in (("chitin", 256), ("cloth", 128), ("metal", 128), ("rubber", 128)):
            p1 = textures.get_texture_pack(fam)
            p2 = textures.get_texture_pack(fam)
            self.assertIs(p1, p2)
            self.assertEqual(p1.size, exp_size)
            for png in (p1.base_color_png, p1.normal_png, p1.metallic_roughness_png):
                self.assertIsNotNone(png)
                self.assertTrue(png.startswith(b"\x89PNG\r\n\x1a\n"))
                iw, ih = struct.unpack_from(">II", png, 16)
                self.assertEqual((iw, ih), (exp_size, exp_size))

        # Verify baked crevice AO creates real depth variation, stays idempotent, and respects floors.
        scene, _ = base_ant.build_base_ant("ao_test")
        mesh_core.bake_scene_ao(scene)
        chitin_ao = np.concatenate([p.colors[:, 0] for p in scene.all_parts() if p.material == "chitin_team"])
        eye_ao = np.concatenate([p.colors[:, 0] for p in scene.all_parts() if p.material == "eye_white"])
        glint_ao = np.concatenate([p.colors[:, 0] for p in scene.all_parts() if p.material == "eye_catchlight"])
        self.assertGreaterEqual(float(chitin_ao.min()), 0.43)
        self.assertLessEqual(float(chitin_ao.max()), 1.001)
        self.assertGreater(float(chitin_ao.max() - chitin_ao.min()), 0.12, "expected real crevice AO contrast")
        self.assertGreaterEqual(float(eye_ao.min()), 0.77, "eyes must stay bright inside sockets")
        self.assertAlmostEqual(float(glint_ao.min()), 1.0, places=5, msg="catchlights must stay pure bright")
        # Calling bake_scene_ao a second time must be idempotent (never double-darkens vertex shading).
        mesh_core.bake_scene_ao(scene)
        chitin_ao_2 = np.concatenate([p.colors[:, 0] for p in scene.all_parts() if p.material == "chitin_team"])
        self.assertTrue(np.allclose(chitin_ao, chitin_ao_2, atol=1e-5))

        # Verify embedded textures, compact U16 indices, and normalized U8 VEC4 COLOR_0 in GLB JSON.
        glb = gltf_writer.scene_to_glb_bytes(scene)
        doc, _ = gltf_writer.parse_glb(glb)
        mats = {m["name"]: m for m in doc["materials"]}
        self.assertIn("baseColorTexture", mats["chitin_team"]["pbrMetallicRoughness"])
        self.assertIn("metallicRoughnessTexture", mats["chitin_team"]["pbrMetallicRoughness"])
        self.assertIn("normalTexture", mats["chitin_team"])
        chitin_ns = float(mats["chitin_team"]["normalTexture"]["scale"])
        self.assertTrue(0.16 <= chitin_ns <= 0.32, f"expected organic matte chitin normal scale, got {chitin_ns}")
        # Optical eyes remain pure untextured gloss.
        self.assertNotIn("normalTexture", mats["eye_white"])
        self.assertNotIn("baseColorTexture", mats["eye_white"]["pbrMetallicRoughness"])
        # Small primitives pack indices as UNSIGNED_SHORT and COLOR_0 as normalized UBYTE VEC4.
        prim0 = doc["meshes"][0]["primitives"][0]
        idx_acc = doc["accessors"][prim0["indices"]]
        col_acc = doc["accessors"][prim0["attributes"]["COLOR_0"]]
        self.assertEqual(idx_acc["componentType"], gltf_writer.COMPONENT_UNSIGNED_SHORT)
        self.assertEqual(col_acc["componentType"], gltf_writer.COMPONENT_UNSIGNED_BYTE)
        self.assertEqual(col_acc["type"], "VEC4")
        self.assertTrue(col_acc["normalized"])

    def test_blink_eyelid_pivots_and_animation_validation(self):
        s_open, anchors = base_ant.build_base_ant("ant_open", blink=0.0)
        s_closed, _ = base_ant.build_base_ant("ant_closed", blink=1.0)
        doc_open, _ = gltf_writer.parse_glb(gltf_writer.scene_to_glb_bytes(s_open))
        doc_closed, _ = gltf_writer.parse_glb(gltf_writer.scene_to_glb_bytes(s_closed))

        nodes_open = {n["name"]: n for n in doc_open["nodes"]}
        nodes_closed = {n["name"]: n for n in doc_closed["nodes"]}
        self.assertEqual(nodes_open["eyelid_left"]["rotation"], [0.0, 0.0, 0.0, 1.0])
        self.assertAlmostEqual(nodes_open["eyelid_left"]["translation"][0], anchors["eye_left"][0], places=4)
        self.assertAlmostEqual(nodes_open["eyelid_right"]["translation"][0], anchors["eye_right"][0], places=4)
        # Closed blink rotates eyelid nodes around +X (non-zero qx).
        self.assertGreater(nodes_closed["eyelid_left"]["rotation"][0], 0.45)
        self.assertGreater(nodes_closed["eyelid_right"]["rotation"][0], 0.45)

        # Both Blink (2 snappy 135 ms eyelid channels) and default Worker Idle (translation+rotation) clips are exported.
        anims_by_name = {a["name"]: a for a in doc_open["animations"]}
        self.assertIn("Blink", anims_by_name)
        self.assertIn("Idle", anims_by_name)
        self.assertEqual(len(anims_by_name["Blink"]["channels"]), 2)
        blink_clip = next(c for c in s_open.animations if c.name == "Blink")
        blink_ts = blink_clip.channels[0].times
        self.assertAlmostEqual(blink_ts[4] - blink_ts[1], 0.135, places=4, msg=f"expected snappy 135ms blink, got {blink_ts}")
        idle_paths = {ch["target"]["path"] for ch in anims_by_name["Idle"]["channels"]}
        self.assertIn("translation", idle_paths)
        self.assertIn("rotation", idle_paths)

        # Verify hierarchical rig parents (legs stay rooted at Y=0; upper_body -> head_group -> head/eyelids).
        idx_of = {n["name"]: i for i, n in enumerate(doc_open["nodes"])}
        self.assertIn(idx_of["legs"], doc_open["nodes"][0]["children"])
        self.assertIn(idx_of["upper_body"], doc_open["nodes"][0]["children"])
        self.assertIn(idx_of["head_group"], doc_open["nodes"][idx_of["upper_body"]]["children"])
        self.assertIn(idx_of["gaster_group"], doc_open["nodes"][idx_of["upper_body"]]["children"])
        self.assertIn(idx_of["eyelid_left"], doc_open["nodes"][idx_of["head_group"]]["children"])

        # Geometric ellipsoidal eyelid clearance across symmetric, asymmetric, and vertically stretched eyes
        # with non-zero eye_look gaze across blink=0..1, plus zero forehead/temple protrusion at blink=0.
        eye_mats = ("eye_white", "eye_limbal", "eye_iris", "eye_pupil", "eye_catchlight")
        for sl, sr, al, ar, look in (
            (1.0, 1.0, 1.0, 1.0, (0.0, 0.0)),
            (0.92, 1.08, 1.0, 1.0, (-0.15, 0.12)),
            (0.94, 1.05, 0.92, 1.18, (-0.12, 0.10)),
        ):
            for b_val in (0.0, 0.25, 0.5, 0.75, 1.0):
                sc_b, _ = base_ant.build_base_ant(
                    f"clearance_{b_val}",
                    blink=b_val,
                    eye_scale_left=sl,
                    eye_scale_right=sr,
                    eye_aspect_left=al,
                    eye_aspect_right=ar,
                    eye_look=look,
                )
                w_parts = sc_b.world_parts()
                hm_inv = np.linalg.inv(sc_b.get_world_matrix("head_group"))
                c_pos = next(p for p in w_parts if p.name == "cranium").positions.astype(np.float64)
                c_loc = (hm_inv[:3, :3] @ c_pos.T).T + hm_inv[:3, 3]
                hc = 0.5 * (c_loc.min(axis=0) + c_loc.max(axis=0))
                c_rel = c_loc - hc
                c_r = np.linalg.norm(c_rel, axis=1)
                c_dir = c_rel / c_r[:, None]

                for side_sign, lid_node, lid_name, s_side, a_side in (
                    (1.0, "eyelid_left", "eyelid_left_shell", sl, al),
                    (-1.0, "eyelid_right", "eyelid_right_shell", sr, ar),
                ):
                    lid_m = sc_b.get_world_matrix(lid_node)
                    lid_m_inv = np.linalg.inv(lid_m)
                    eye_verts = np.vstack(
                        [
                            p.positions.astype(np.float64)
                            for p in w_parts
                            if p.material in eye_mats
                            and float(p.positions[:, 0].mean()) * side_sign > 0.0
                        ]
                    )
                    # Transform eye vertices into the eyelid's local un-yawed shell frame and verify
                    # every vertex sits strictly inside the inner ellipsoid (r_x - thick, r_yz - thick).
                    ev_lid = (lid_m_inv[:3, :3] @ eye_verts.T).T + lid_m_inv[:3, 3]
                    cy, sy = math.cos(-side_sign * 0.15), math.sin(-side_sign * 0.15)
                    ex1 = ev_lid[:, 0] * cy + ev_lid[:, 2] * sy
                    ey1 = ev_lid[:, 1]
                    ez1 = -ev_lid[:, 0] * sy + ev_lid[:, 2] * cy
                    r_x, r_yz = base_ant._eyelid_radii(s_side, a_side)
                    th = 0.0028 * s_side
                    in_rx, in_ryz = r_x - th, r_yz - th
                    ev_r = np.linalg.norm(ev_lid, axis=1)
                    ell_norm = np.sqrt((ex1 / in_rx) ** 2 + (ey1 / in_ryz) ** 2 + (ez1 / in_ryz) ** 2)
                    min_clr = float((ev_r * (1.0 / ell_norm - 1.0)).min())
                    self.assertGreaterEqual(
                        min_clr,
                        0.0012,
                        f"{lid_name} ({sl}/{sr}, aspect={al}/{ar}, look={look}) at blink={b_val}: clearance {min_clr:.5f} < 0.0012",
                    )
                    if b_val == 0.0:
                        # At blink=0, zero eyelid shell vertices may protrude past the smooth cranium.
                        lid_w = next(p for p in w_parts if p.name == lid_name).positions.astype(np.float64)
                        lid_h = (hm_inv[:3, :3] @ lid_w.T).T + hm_inv[:3, 3]
                        l_rel = lid_h - hc
                        l_r = np.linalg.norm(l_rel, axis=1)
                        l_dir = l_rel / l_r[:, None]
                        protrude = float((l_r - c_r[np.argmax(l_dir @ c_dir.T, axis=1)]).max())
                        self.assertLessEqual(
                            protrude,
                            0.001,
                            f"{lid_name} ({sl}/{sr}, aspect={al}/{ar}) protrudes {protrude:.4f} past cranium at blink=0",
                        )

        # Vertical eye_aspect_right > eye_aspect_left makes the viewer-left (-X / right) sclera noticeably taller.
        sc_tall, anc_tall = base_ant.build_base_ant(
            "aspect_test",
            eye_scale_left=0.94,
            eye_scale_right=1.05,
            eye_aspect_left=0.92,
            eye_aspect_right=1.18,
            head_pitch_deg=0.0,
        )
        scl_l = next(p for p in sc_tall.world_parts() if p.name == "sclera_left")
        scl_r = next(p for p in sc_tall.world_parts() if p.name == "sclera_right")
        h_l = float(scl_l.bounds()[1][1] - scl_l.bounds()[0][1])
        h_r = float(scl_r.bounds()[1][1] - scl_r.bounds()[0][1])
        self.assertGreater(h_r, h_l * 1.30, f"expected taller right (-X) eye, got {h_r:.4f} vs {h_l:.4f}")
        self.assertGreater(anc_tall["eye_right"][1], anc_tall["eye_left"][1] + 0.005)

        # attach_world_node preserves exact rest world bounds when specialists parent headgear to head_group.
        sc_hat, a_hat = base_ant.build_base_ant("hat_attach")
        hat_part = mesh_core.sphere(0.08, name="test_hat", material="gear_gold").translate(0.0, a_hat["head_top"][1] + 0.04, 0.02)
        sc_hat.add("test_hat_node", hat_part)
        b_before = sc_hat.bounds()
        sc_hat.attach_world_node("test_hat_node", "head_group")
        b_after = sc_hat.bounds()
        self.assertTrue(np.allclose(b_before[0], b_after[0], atol=1e-5))
        self.assertTrue(np.allclose(b_before[1], b_after[1], atol=1e-5))
        gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc_hat))

        # Validator rejects non-unit quaternion in animation track.
        bad_scene, _ = base_ant.build_base_ant("ant_bad_anim")
        bad_scene.animations[0].channels[0].values[2] = (5.0, 0.0, 0.0, 1.0)
        bad_glb = gltf_writer.scene_to_glb_bytes(bad_scene)
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(bad_glb)

        # Validator rejects non-monotonic timestamps.
        bad_time_scene, _ = base_ant.build_base_ant("ant_bad_time")
        bad_time_scene.animations[0].channels[0].times[3] = bad_time_scene.animations[0].channels[0].times[2]
        bad_time_glb = gltf_writer.scene_to_glb_bytes(bad_time_scene)
        with self.assertRaises(ValueError):
            gltf_writer.validate_glb(bad_time_glb)

    def test_base_ant_crouch_stance(self):
        _, a_up = base_ant.build_base_ant("ant_up", crouch=0.0)
        for c_val in (0.12, 0.18, 0.22):
            sc, anc = base_ant.build_base_ant(f"ant_crouch_{c_val}", crouch=c_val)
            self.assertAlmostEqual(anc["crouch"], c_val, places=5)
            self.assertAlmostEqual(a_up["head_top"][1] - anc["head_top"][1], c_val, delta=1e-3)
            legs_min_y = min(float(p.bounds()[0][1]) for p in sc.world_parts() if p.name.startswith("leg_"))
            gaster_min_y = min(float(p.bounds()[0][1]) for p in sc.get_node("gaster"))
            self.assertAlmostEqual(legs_min_y, 0.0, delta=1e-3, msg=f"feet must stay planted at crouch={c_val}")
            self.assertGreater(gaster_min_y, 0.02, msg=f"gaster must clear ground at crouch={c_val}")
            stats = gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc))
            self.assertAlmostEqual(stats["bbox_min"][1], 0.0, delta=1e-3)
            self.assertIn("Idle", stats["animations"])
            self.assertIn("Blink", stats["animations"])

    def test_organic_leg_stance_and_grounded_knee_flex(self):
        from tools.ant_models import leg_rig

        sc, anc = base_ant.build_base_ant("legs_natural")
        sym, anc_sym = base_ant.build_base_ant("legs_sym", leg_style="symmetric")
        with self.assertRaises(ValueError):
            base_ant.build_base_ant("legs_bad", leg_style="wobbly")
        # Four individual leg nodes under `legs`, each anchored on its own planted foot.
        for node in leg_rig.LEG_NODES:
            self.assertEqual(sc.get_node_parent(node), "legs")
            foot = anc["foot_" + node[4:]]
            self.assertAlmostEqual(foot[1], 0.0, places=6)
            self.assertLess(float(np.linalg.norm(sc.get_world_matrix(node)[:3, 3][[0, 2]] - np.array(foot)[[0, 2]])), 0.03)
        # Natural stance is not a mirrored copy; the symmetric style still mirrors exactly.
        self.assertGreater(abs(anc["foot_mid_left"][2] - anc["foot_mid_right"][2]), 0.01)
        self.assertAlmostEqual(anc_sym["foot_mid_left"][0], -anc_sym["foot_mid_right"][0], places=5)
        self.assertAlmostEqual(anc_sym["foot_mid_left"][2], anc_sym["foot_mid_right"][2], places=5)

        # Idle drives every leg with scale + rotation + translation, and every keyframe keeps the
        # sole exactly on Y = 0.0 while the dip compresses the leg (knee bends) and the lift extends it.
        clip = next(c for c in sc.animations if c.name == "Idle")
        by_node: dict = {}
        for ch in clip.channels:
            if ch.target_node in leg_rig.LEG_NODES:
                by_node.setdefault(ch.target_node, {})[ch.path] = ch
        self.assertEqual(set(by_node), set(leg_rig.LEG_NODES))
        for node, chans in by_node.items():
            self.assertEqual(set(chans), {"scale", "rotation", "translation"})
            local = np.vstack([p.positions for p in sc.get_node(node)]).astype(np.float64)
            sys_ = [v[1] for v in chans["scale"].values]
            self.assertLess(min(sys_), 0.985, node)
            self.assertGreater(max(sys_), 1.015, node)
            for k in range(len(chans["scale"].times)):
                world = leg_rig._quat_rotate(chans["rotation"].values[k], local * np.array(chans["scale"].values[k]))
                world = world + np.array(chans["translation"].values[k])
                self.assertAlmostEqual(float(world[:, 1].min()), 0.0, delta=1e-5, msg=f"{node} key {k}")
        # Verify non-lockstep per-leg variation: all 4 legs have distinct rotation & scale tracks.
        leg_scale_tracks = {n: np.asarray(ch["scale"].values, dtype=np.float64) for n, ch in by_node.items()}
        leg_rot_tracks = {n: np.asarray(ch["rotation"].values, dtype=np.float64) for n, ch in by_node.items()}
        names_list = list(leg_rig.LEG_NODES)
        for i in range(len(names_list)):
            for j in range(i + 1, len(names_list)):
                na, nb = names_list[i], names_list[j]
                self.assertGreater(
                    float(np.abs(leg_rot_tracks[na] - leg_rot_tracks[nb]).max()),
                    0.02,
                    f"{na} and {nb} rotations are moving in lockstep",
                )
                self.assertGreater(
                    float(np.abs(leg_scale_tracks[na] - leg_scale_tracks[nb]).max()),
                    0.01,
                    f"{na} and {nb} scales are moving in lockstep",
                )

        st = gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc))
        self.assertAlmostEqual(st["bbox_min"][1], 0.0, delta=1e-4)
        self.assertIn("legs", st["nodes"])

        # Public helper for custom idles: per-key offsets in, matching leg channels out.
        times = [0.0, 0.5, 1.0]
        chans = base_ant.add_leg_flex_channels(sym, times, [0.0, -0.015, 0.0], upper_dxs=[0.0, 0.01, 0.0])
        self.assertEqual(len(chans), 3 * len(leg_rig.LEG_NODES))
        self.assertTrue(all(len(ch.values) == 3 for ch in chans))
        with self.assertRaises(ValueError):
            base_ant.add_leg_flex_channels(sym, times, [0.0, 0.1])

    def test_defined_elbows_and_articulated_arm_idle(self):
        from tools.ant_models import leg_rig

        sc, anc = base_ant.build_base_ant("arm_rig_test", stance_asymmetry=0.0)
        for key in ("shoulder_left", "shoulder_right", "elbow_left", "elbow_right", "left_hand", "right_hand"):
            self.assertIn(key, anc)

        # Articulated hierarchy: upper_body -> arms -> arm_left/right -> forearm_left/right.
        self.assertEqual(sc.get_node_parent("arms"), "upper_body")
        for tag in ("left", "right"):
            self.assertEqual(sc.get_node_parent(f"arm_{tag}"), "arms")
            self.assertEqual(sc.get_node_parent(f"forearm_{tag}"), f"arm_{tag}")
            u_names = {p.name for p in sc.get_node(f"arm_{tag}")}
            f_names = {p.name for p in sc.get_node(f"forearm_{tag}")}
            self.assertIn(f"arm_upper_{tag}", u_names)
            self.assertIn(f"elbow_cap_{tag}", u_names)
            self.assertIn(f"elbow_joint_{tag}", u_names)
            self.assertIn(f"forearm_{tag}", f_names)
            self.assertIn(f"hand_claw_inner_{tag}", f_names)
            self.assertIn(f"hand_claw_outer_{tag}", f_names)
            el_world = sc.get_world_matrix(f"forearm_{tag}")[:3, 3]
            self.assertTrue(np.allclose(el_world, anc[f"elbow_{tag}"], atol=1e-4))
            for part in sc.get_node(f"arm_{tag}") + sc.get_node(f"forearm_{tag}"):
                self.assertGreater(mesh_core.signed_volume(part.positions, part.indices), 1e-9, part.name)

        # Default Idle includes asymmetric, out-of-phase shoulder & forearm rotation tracks on all 4 arm nodes.
        clip = next(c for c in sc.animations if c.name == "Idle")
        arm_chs = {ch.target_node: ch for ch in clip.channels if ch.target_node in leg_rig.ARM_NODES}
        self.assertEqual(set(arm_chs), set(leg_rig.ARM_NODES))
        fl = np.asarray(arm_chs["forearm_left"].values, dtype=np.float64)
        fr = np.asarray(arm_chs["forearm_right"].values, dtype=np.float64)
        self.assertGreater(float(np.abs(fl[:, 0] - fr[:, 0]).max()), 0.04, "left/right forearms should move out of phase")

        # Selective sync_arm_idle_to_clip(right_scale=0.0) keeps right arm fixed for tool-holding classes.
        left_only = base_ant.sync_arm_idle_to_clip(sc, "Idle", left_scale=1.0, right_scale=0.0)
        self.assertEqual({ch.target_node for ch in left_only}, {"arm_left", "forearm_left"})
        gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc))

    def test_leg_rig_tracks_true_medial_hip_under_crouched_sway_and_heave(self):
        from tools.ant_models import leg_rig

        # Crouched Thief-scale stance where the forward knee sits higher than the medial hip socket.
        sc, _ = base_ant.build_base_ant("hip_track_stress", crouch=0.132, leg_style="thief", include_idle=False)
        info = leg_rig.leg_rig_info(sc)
        self.assertEqual(len(info), 4)
        for node, pivot, hip in info:
            # True medial hip must sit deep near centerline (|x| < 0.04) and below knee peak (~0.25).
            self.assertLess(abs(float(hip[0])), 0.04, f"{node} grabbed knee instead of medial hip: {hip}")
            self.assertLess(float(hip[1]), 0.22, f"{node} hip_y too high (grabbed knee): {hip}")

        # Stress test: Thief-scale +-0.050 sideways shift + +0.040 vertical heave + body roll/pitch.
        xf_ub = sc.get_node_transform("upper_body")
        bx, by, bz = xf_ub.translation
        r0_ub = xf_ub.rotation
        times = [0.0, 0.4, 0.8, 1.2, 1.6, 2.0, 2.4]
        t_vals = [
            (bx, by, bz),
            (bx + 0.050, by - 0.025, bz + 0.015),
            (bx + 0.020, by + 0.040, bz - 0.010),
            (bx, by, bz),
            (bx - 0.050, by - 0.025, bz + 0.015),
            (bx - 0.020, by + 0.040, bz - 0.010),
            (bx, by, bz),
        ]
        r_vals = [
            r0_ub,
            mesh_core.quat_mul(r0_ub, mesh_core.quat_from_euler_xyz(rx=0.06, rz=-0.10)),
            mesh_core.quat_mul(r0_ub, mesh_core.quat_from_euler_xyz(rx=-0.05, rz=-0.04)),
            r0_ub,
            mesh_core.quat_mul(r0_ub, mesh_core.quat_from_euler_xyz(rx=0.06, rz=0.10)),
            mesh_core.quat_mul(r0_ub, mesh_core.quat_from_euler_xyz(rx=-0.05, rz=0.04)),
            r0_ub,
        ]
        sc.add_animation(
            "Idle",
            [
                mesh_core.AnimationChannel("upper_body", "translation", times, t_vals),
                mesh_core.AnimationChannel("upper_body", "rotation", times, r_vals),
            ],
            replace=True,
        )
        leg_rig.sync_leg_flex_to_clip(sc, "Idle")
        clip = next(c for c in sc.animations if c.name == "Idle")
        t_ch = next(ch for ch in clip.channels if ch.target_node == "upper_body" and ch.path == "translation")
        r_ch = next(ch for ch in clip.channels if ch.target_node == "upper_body" and ch.path == "rotation")
        by_node: dict = {}
        for ch in clip.channels:
            if ch.target_node in leg_rig.LEG_NODES:
                by_node.setdefault(ch.target_node, {})[ch.path] = ch
        self.assertEqual(set(by_node), set(leg_rig.LEG_NODES))

        t0_ub = np.asarray(xf_ub.translation, dtype=np.float64)
        for node, pivot, hip in info:
            chans = by_node[node]
            xf = sc.get_node_transform(node)
            r0 = xf.rotation if xf is not None else (0.0, 0.0, 0.0, 1.0)
            t0 = np.asarray(xf.translation if xf is not None else pivot, dtype=np.float64)
            s0 = np.asarray(xf.scale if xf is not None else (1.0, 1.0, 1.0), dtype=np.float64)
            local = np.vstack([p.positions for p in sc.get_node(node)]).astype(np.float64)
            hip_loc = leg_rig._quat_rotate(leg_rig._quat_conj(r0), hip - t0) / s0
            ub_hip_loc = leg_rig._quat_rotate(leg_rig._quat_conj(r0_ub), hip - t0_ub)
            # Verify across BOTH exact keyframes and dense interpolated mid-frames.
            for t_val in np.linspace(0.0, times[-1], 49):
                tt_ub = np.asarray(leg_rig._sample(t_ch.times, t_ch.values, float(t_val), False), dtype=np.float64)
                qq_ub = leg_rig._sample(r_ch.times, r_ch.values, float(t_val), True)
                h_exp = tt_ub + leg_rig._quat_rotate(qq_ub, ub_hip_loc)
                s_v = np.asarray(leg_rig._sample(chans["scale"].times, chans["scale"].values, float(t_val), False), dtype=np.float64)
                q_v = leg_rig._sample(chans["rotation"].times, chans["rotation"].values, float(t_val), True)
                t_v = np.asarray(leg_rig._sample(chans["translation"].times, chans["translation"].values, float(t_val), False), dtype=np.float64)
                h_got = t_v + leg_rig._quat_rotate(q_v, hip_loc * s_v)
                world_verts = t_v + leg_rig._quat_rotate(q_v, local * s_v)
                self.assertLess(
                    float(np.linalg.norm(h_got - h_exp)),
                    0.008,
                    f"{node} at t={t_val:.3f}: hip drifted {np.linalg.norm(h_got - h_exp):.5f}",
                )
                self.assertLess(
                    abs(float(world_verts[:, 1].min())),
                    0.003,
                    f"{node} at t={t_val:.3f}: sole lifted/sank {world_verts[:, 1].min():.5f}",
                )
        gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc))

    def test_base_ant_character_expression_api(self):
        # All brow styles build cleanly; "none" omits brow caps and invalid styles raise ValueError.
        for style in base_ant.BROW_STYLES:
            sc, _ = base_ant.build_base_ant(f"brow_{style}", brow_style=style)
            has_brow = any(p.name.startswith("brow_cap_") for p in sc.get_node("eyes"))
            self.assertEqual(has_brow, style != "none", style)
            gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc))
        with self.assertRaises(ValueError):
            base_ant.build_base_ant("bad_brow", brow_style="grumpy_invalid")

        # head_tilt_deg, head_yaw_deg, eye_look, antenna_asymmetry, and stance_asymmetry compose cleanly.
        sc_expr, anc_expr = base_ant.build_base_ant(
            "ant_expressive",
            brow_style="eager",
            head_tilt_deg=5.0,
            head_yaw_deg=-4.5,
            eye_look=(-0.12, 0.09),
            antenna_asymmetry=0.35,
            stance_asymmetry=0.45,
        )
        self.assertGreater(anc_expr["left_hand"][1], anc_expr["right_hand"][1] + 0.01)
        head_xf = sc_expr.get_node_transform("head_group")
        body_xf = sc_expr.get_node_transform("upper_body")
        self.assertIsNotNone(head_xf)
        self.assertIsNotNone(body_xf)
        self.assertGreater(abs(head_xf.rotation[1]) + abs(head_xf.rotation[2]), 0.04)
        self.assertGreater(abs(body_xf.rotation[1]) + abs(body_xf.rotation[2]), 0.01)

        # Asymmetric antennae differ in peak height; antenna_asymmetry=0.0 mirrors symmetrically.
        ant_l_y = max(float(p.bounds()[1][1]) for p in sc_expr.world_parts() if p.name == "antenna_stalk_left")
        ant_r_y = max(float(p.bounds()[1][1]) for p in sc_expr.world_parts() if p.name == "antenna_stalk_right")
        self.assertGreater(abs(ant_l_y - ant_r_y), 0.01)

        sc_sym, _ = base_ant.build_base_ant("ant_sym_ant", antenna_asymmetry=0.0)
        sym_l_y = max(float(p.bounds()[1][1]) for p in sc_sym.world_parts() if p.name == "antenna_stalk_left")
        sym_r_y = max(float(p.bounds()[1][1]) for p in sc_sym.world_parts() if p.name == "antenna_stalk_right")
        self.assertAlmostEqual(sym_l_y, sym_r_y, places=4)

        # attach_world_node preserves exact world bounds on rotated head_group (preserve_world_pose=True)
        # and tilts canonical gear in lockstep when preserve_world_pose=False.
        hat = mesh_core.sphere(0.06, name="expr_hat", material="gear_gold").translate(0.0, anc_expr["head_top"][1] + 0.04, 0.02)
        sc_expr.add("hat_world", hat.copy("hat_world"))
        b_before = sc_expr.bounds()
        sc_expr.attach_world_node("hat_world", "head_group", preserve_world_pose=True)
        b_after = sc_expr.bounds()
        self.assertTrue(np.allclose(b_before[0], b_after[0], atol=1e-4))
        self.assertTrue(np.allclose(b_before[1], b_after[1], atol=1e-4))

        sc_expr.add("hat_canon", hat.copy("hat_canon"))
        sc_expr.attach_world_node("hat_canon", "head_group", preserve_world_pose=False)
        hat_canon_world = next(p for p in sc_expr.world_parts() if p.name == "hat_canon")
        self.assertGreater(abs(float(hat_canon_world.positions[:, 0].mean())), 0.015)

        st_expr = gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc_expr))
        self.assertAlmostEqual(st_expr["bbox_min"][1], 0.0, delta=1e-3)
        self.assertIn("Idle", st_expr["animations"])
        self.assertIn("Blink", st_expr["animations"])

        # Default chin-up head_pitch_deg (-16.0) lifts pupils & mandibles UP (+Y) toward the 45 deg
        # overhead camera and tilts cranium back (-Z) compared to neutral head_pitch_deg=0.0.
        sc_flat, _ = base_ant.build_base_ant("pitch_flat", head_pitch_deg=0.0)
        sc_up, _ = base_ant.build_base_ant("pitch_up")
        wp_flat, wp_up = sc_flat.world_parts(), sc_up.world_parts()
        eye_y_flat = float(np.mean([p.positions[:, 1].mean() for p in wp_flat if p.name.startswith("pupil_")]))
        eye_y_up = float(np.mean([p.positions[:, 1].mean() for p in wp_up if p.name.startswith("pupil_")]))
        jaw_y_flat = float(np.mean([p.positions[:, 1].mean() for p in wp_flat if p.name.startswith("mandible_claw")]))
        jaw_y_up = float(np.mean([p.positions[:, 1].mean() for p in wp_up if p.name.startswith("mandible_claw")]))
        cran_z_flat = float(next(p for p in wp_flat if p.name == "cranium").positions[:, 2].mean())
        cran_z_up = float(next(p for p in wp_up if p.name == "cranium").positions[:, 2].mean())
        self.assertGreater(eye_y_up, eye_y_flat + 0.02, "negative head_pitch_deg must lift eyes UP toward camera")
        self.assertGreater(jaw_y_up, jaw_y_flat + 0.02, "negative head_pitch_deg must lift mandibles UP")
        self.assertLess(cran_z_up, cran_z_flat - 0.02, "negative head_pitch_deg must tilt skull crown gently back")

    def test_base_ant_variants_and_arm_pose_overrides(self):
        _, a_idle = base_ant.build_base_ant("idle")
        s_tool, a_tool = base_ant.build_base_ant("swimmer_base", right_arm_pose="hold_tool")
        s_high, a_high = base_ant.build_base_ant("fire_base", include_antennae=False, right_arm_pose="hold_high")
        s_custom, a_custom = base_ant.build_base_ant(
            "custom_base",
            left_arm_pose=[(0.25, 0.45, 0.12), (0.30, 0.55, 0.28)],
        )

        self.assertGreater(a_tool["right_hand"][1], a_idle["right_hand"][1] + 0.05)
        self.assertGreater(a_high["right_hand"][1], a_tool["right_hand"][1] + 0.10)
        self.assertNotIn("antennae", s_high.node_names())
        self.assertAlmostEqual(a_custom["left_hand"][1], 0.55, delta=0.01)

        for sc in (s_tool, s_high, s_custom):
            st = gltf_writer.validate_glb(gltf_writer.scene_to_glb_bytes(sc))
            self.assertAlmostEqual(st["bbox_min"][1], 0.0, delta=1e-3)

    def test_build_all_and_every_present_ant_class(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest, built = build_all.build_all(out_dir=tmp, include_base=True, quiet=True)
            manifest_path = os.path.join(tmp, "manifest.json")
            self.assertTrue(os.path.isfile(manifest_path))
            with open(manifest_path, encoding="utf-8") as f:
                loaded = json.load(f)
            self.assertEqual(loaded, manifest)
            self.assertGreaterEqual(len(built), 1)

            for entry in manifest["models"]:
                glb_path = os.path.join(tmp, entry["file"])
                self.assertTrue(os.path.isfile(glb_path))
                stats = gltf_writer.validate_glb(glb_path)
                self.assertEqual(stats["triangles"], entry["triangles"])
                self.assertAlmostEqual(stats["bbox_min"][1], 0.0, delta=0.02, msg=entry["id"])
                if entry["id"] == "combat":
                    self.assertGreaterEqual(stats["dimensions"][0], 0.90)
                    self.assertGreaterEqual(stats["bbox_max"][1], 1.05)
                else:
                    self.assertTrue(0.64 <= stats["bbox_max"][1] <= 1.45, f"{entry['id']} height {stats['bbox_max'][1]}")

    def test_build_all_cli_out_alias_and_comma_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            rc = build_all.main(["--only", "base,worker", "--out", tmp, "--quiet"])
            self.assertEqual(rc, 0)
            self.assertTrue(os.path.isfile(os.path.join(tmp, "base.glb")))
            manifest_path = os.path.join(tmp, "manifest.json")
            self.assertTrue(os.path.isfile(manifest_path))
            with open(manifest_path, encoding="utf-8") as f:
                m1 = json.load(f)
            self.assertRegex(m1["version"], r"^v-[0-9a-f]{8}$")
            self.assertRegex(m1["build_hash"], r"^[0-9a-f]{16}$")
            self.assertRegex(m1["models_hash"], r"^[0-9a-f]{16}$")
            self.assertEqual(m1["version"], "v-" + m1["build_hash"][:8])
            for entry in m1["models"]:
                self.assertRegex(entry["sha256"], r"^[0-9a-f]{12}$")

            # Seed an untouched fake model entry and confirm `--only base` preserves it.
            fake_glb = os.path.join(tmp, "custom.glb")
            with open(fake_glb, "wb") as f:
                f.write(b"fake-glb-bytes")
            m1["models"].append({"id": "custom", "file": "custom.glb", "sha256": "deadbeef1234"})
            with open(manifest_path, "w", encoding="utf-8") as f:
                json.dump(m1, f)

            m2, _ = build_all.build_all(out_dir=tmp, only=["base"], quiet=True)
            ids = {e["id"] for e in m2["models"]}
            self.assertIn("base", ids)
            self.assertIn("custom", ids)
            self.assertNotEqual(m2["models_hash"], m1["models_hash"])
            self.assertEqual(m2["version"], "v-" + m2["build_hash"][:8])


@unittest.skipUnless(HAS_NUMPY and HAS_PIL, "numpy and Pillow are needed")
class SoftwarePreviewRenderer(unittest.TestCase):
    def test_renders_non_blank_contact_sheet(self):
        scene, _ = base_ant.build_base_ant("ant_preview")
        with tempfile.TemporaryDirectory() as tmp:
            out_png = os.path.join(tmp, "sheet.png")
            angles = (("Hero", -28.0, 22.0), ("301 S", 0.0, 50.0))
            build_all.render_preview_sheet([("base", scene)], out_png, team="red", tile_size=64, angles=angles)
            self.assertTrue(os.path.isfile(out_png))
            img = Image.open(out_png).convert("RGB")
            self.assertEqual(img.size, (128, 64 + 26))
            arr = np.asarray(img)
            # Ant pixels should introduce real luminance & color variance beyond flat backdrop.
            self.assertGreater(float(arr.std()), 12.0)

    def test_translucent_glass_reveals_opaque_eye_behind(self):
        sc = mesh_core.SceneBuilder("glass_test")
        sc.add("eye", mesh_core.sphere(0.35, u_segs=16, v_segs=12, name="eye", material="eye_white").translate(0.0, 0.5, 0.0))
        sc.add("lens", mesh_core.rounded_box(0.8, 0.8, 0.04, bevel=0.01, segs=2, name="lens", material="glass_tinted").translate(0.0, 0.5, 0.45))
        img = build_all.render_scene_orthographic(sc, width=64, height=64, yaw_deg=0.0, pitch_deg=0.0, view_span=1.2)
        center_luma = float(img[30:34, 30:34].mean())
        edge_luma = float(img[6:10, 6:10].mean())
        # Bright white eye behind dark tinted glass must shine noticeably brighter than glass-only edges.
        self.assertGreater(center_luma, edge_luma + 35.0)


class All1998ClipsAndViewerTests(unittest.TestCase):
    """Regression coverage for all 127 1998/gameplay glTF clips, hidden FX props, CI stdlib guards, and viewer JS."""

    _SHARED_GAMEPLAY_CLIPS = {
        "CarryWalk": 0.60, "CarryIdle": 1.20,
        "Death1": 0.92, "Death2": 1.00, "Death3": 0.98, "Death4": 0.60,
    }

    _EXPECTED_CLIPS = {
        "worker": {
            "Blink": 3.00, "Idle": 1.65, "Attack": 0.42, "Hit": 0.80,
            "Walk": 0.60, "Harvest": 0.42, "CantGo": 0.36, "Enter": 1.00, "Hatch": 0.52,
            "BlownBack": 0.90, "BlownUp": 1.15, "Stunned": 3.125, "Drown": 2.37,
            **_SHARED_GAMEPLAY_CLIPS,
        },
        "combat": {
            "Blink": 3.00, "Idle": 7.82, "Attack": 0.54, "Hit": 0.88,
            "Walk": 0.60, "Harvest": 0.36, "CantGo": 0.62, "Enter": 1.20, "Hatch": 0.64,
            "BlownBack": 0.98, "BlownUp": 1.165, "Stunned": 3.00, "Drown": 2.37,
            **_SHARED_GAMEPLAY_CLIPS,
        },
        "thief": {
            "Blink": 3.00, "IdleLookout": 2.52, "Idle": 2.52, "Attack": 0.72, "Hit": 0.95,
            "Walk": 0.60, "Harvest": 0.34, "CantGo": 0.89, "Enter": 1.00, "Hatch": 0.52,
            "BlownBack": 0.96, "BlownUp": 1.15, "Stunned": 2.61, "Drown": 2.37, "Steal": 3.51,
            **_SHARED_GAMEPLAY_CLIPS,
        },
        "bomber": {
            "Blink": 3.00, "Idle": 0.80, "Attack": 0.36, "Hit": 1.00,
            "Walk": 0.60, "Harvest": 0.44, "CantGo": 1.38, "Enter": 1.24, "Hatch": 0.64,
            "BlownBack": 1.06, "BlownUp": 1.61, "Stunned": 3.835, "Drown": 2.38,
            "PlantBomb": 1.36, "DefuseBomb": 1.10,
            **_SHARED_GAMEPLAY_CLIPS,
        },
        "swimmer": {
            "Blink": 3.00, "Idle": 0.90, "Attack": 0.76, "Hit": 1.05,
            "Walk": 0.60, "Harvest": 0.32, "CantGo": 0.96, "Enter": 0.90, "Hatch": 0.48,
            "BlownBack": 1.15, "BlownUp": 1.05, "Stunned": 2.88,
            "Swim": 0.48, "Dive": 1.04, "Surface": 0.42, "Shovel": 0.48, "ShovelWater": 0.50,
            "IdleWater": 4.365, "BridgeDemolishLand": 0.48, "BridgeDemolishWater": 0.50,
            **_SHARED_GAMEPLAY_CLIPS,
        },
        "fire": {
            "Blink": 3.00, "Idle": 0.60, "Attack": 0.36, "Hit": 1.00,
            "Walk": 0.60, "Harvest": 0.40, "CantGo": 0.66, "Enter": 0.50, "Hatch": 0.30,
            "BlownBack": 0.98, "BlownUp": 1.33, "Stunned": 3.00, "Drown": 2.37,
            "StartFire": 1.76, "Extinguish": 1.20,
            **_SHARED_GAMEPLAY_CLIPS,
        },
    }

    _EXPECTED_HIDDEN_FX = {
        "worker": ("stun_stars", "drown_splash"),
        "combat": ("stun_stars", "drown_splash"),
        "thief": (
            "stun_stars", "drown_splash", "thief_loot_crumb",
            "thief_whip_lasso", "thief_whip_crack", "thief_whip_recoil",
        ),
        "bomber": ("stun_stars", "drown_splash", "bomber_held_bomb", "bomber_defuse_puff"),
        "swimmer": (
            "stun_stars", "swimmer_splash_ring", "swimmer_dirt_toss", "swimmer_water_toss",
            "snorkel_water_glob", "snorkel_water_spray_a", "snorkel_water_spray_b",
        ),
        "fire": ("stun_stars", "drown_splash", "fire_mag_glass", "fire_sunbeam", "fire_spark", "fire_extinguisher", "fire_foam"),
    }

    _SCENES_CACHE = None

    @classmethod
    def _build_all_six(cls):
        if cls._SCENES_CACHE is None:
            from tools.ant_models import ant_bomber, ant_combat, ant_fire, ant_swimmer, ant_thief, ant_worker

            cls._SCENES_CACHE = {
                "worker": ant_worker.build_ant(),
                "combat": ant_combat.build_ant(),
                "thief": ant_thief.build_ant(),
                "bomber": ant_bomber.build_ant(),
                "swimmer": ant_swimmer.build_ant(),
                "fire": ant_fire.build_ant(),
            }
        return cls._SCENES_CACHE

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_all_classes_export_complete_1998_clips_and_exact_durations(self):
        scenes = self._build_all_six()
        total_clips = 0
        for cls_name, expected in self._EXPECTED_CLIPS.items():
            sc = scenes[cls_name]
            by_name = {clip.name: clip for clip in sc.animations}
            self.assertEqual(
                set(by_name.keys()),
                set(expected.keys()),
                f"{cls_name}: animation set mismatch",
            )
            if cls_name == "swimmer":
                self.assertNotIn("Drown", by_name)
            total_clips += len(by_name)
            for clip_name, exp_dur in expected.items():
                clip = by_name[clip_name]
                self.assertGreater(len(clip.channels), 0, f"{cls_name}.{clip_name} has no channels")
                clip_dur = 0.0
                for ch in clip.channels:
                    self.assertGreater(len(ch.times), 0, f"{cls_name}.{clip_name}.{ch.target_node} empty times")
                    self.assertEqual(len(ch.times), len(ch.values))
                    prev_t = -1.0
                    for t_val, vec in zip(ch.times, ch.values):
                        self.assertTrue(math.isfinite(t_val) and t_val >= 0.0, f"{cls_name}.{clip_name} bad t={t_val}")
                        self.assertGreaterEqual(t_val, prev_t, f"{cls_name}.{clip_name} non-monotonic t")
                        prev_t = t_val
                        for comp in vec:
                            self.assertTrue(math.isfinite(comp), f"{cls_name}.{clip_name} non-finite value")
                    clip_dur = max(clip_dur, float(ch.times[-1]))
                self.assertAlmostEqual(
                    clip_dur,
                    exp_dur,
                    delta=0.02,
                    msg=f"{cls_name}.{clip_name} duration {clip_dur:.4f}s != CHD {exp_dur:.4f}s",
                )
        self.assertEqual(total_clips, 127)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_hidden_fx_props_stay_hidden_at_rest_and_ground_min_y_preserved(self):
        scenes = self._build_all_six()
        for cls_name, expected_fx in self._EXPECTED_HIDDEN_FX.items():
            sc = scenes[cls_name]
            for fx_node in expected_fx:
                self.assertIn(fx_node, sc.nodes, f"{cls_name} missing hidden FX node {fx_node!r}")
                xf = sc.get_node_transform(fx_node)
                self.assertIsNotNone(xf, f"{cls_name}.{fx_node} missing rest transform")
                max_scale = max(abs(float(c)) for c in xf.scale)
                self.assertLessEqual(
                    max_scale,
                    1e-3,
                    f"{cls_name}.{fx_node} must start hidden at rest (max scale {max_scale} > 1e-3)",
                )
            lo, hi = sc.bounds()
            self.assertAlmostEqual(float(lo[1]), 0.0, delta=1e-3, msg=f"{cls_name} rest min_y drifted: {lo[1]}")
            for axis in range(3):
                self.assertTrue(math.isfinite(float(lo[axis])) and math.isfinite(float(hi[axis])))
                self.assertGreater(float(hi[axis] - lo[axis]), 0.1, f"{cls_name} degenerate rest axis {axis}")

    def test_wave_clip_modules_import_without_numpy_or_pil(self):
        # Verify CI pure-stdlib safety in an isolated Python process blocking numpy and PIL.
        modules = (
            "tools.ant_models.shared_clips_loco",
            "tools.ant_models.shared_clips_hazards",
            "tools.ant_models.ability_clips_special",
            "tools.ant_models.ability_clips_swimmer",
            "tools.ant_models.ability_clips_fire",
            "tools.ant_models.gameplay_clips",
            "tools.ant_models.hit_clips",
            "tools.ant_models.hit_clips_special",
            "tools.ant_models.thief_attack",
        )
        script = (
            "import builtins, importlib, sys\n"
            f"sys.path.insert(0, {REPO!r})\n"
            "_orig = builtins.__import__\n"
            "def _blocked(name, *a, **kw):\n"
            "    if name in ('numpy', 'PIL') or name.startswith(('numpy.', 'PIL.')):\n"
            "        raise ImportError(name)\n"
            "    return _orig(name, *a, **kw)\n"
            "builtins.__import__ = _blocked\n"
            f"for mod_name in {modules!r}:\n"
            "    m = importlib.import_module(mod_name)\n"
            "    assert m is not None\n"
        )
        proc = subprocess.run([sys.executable, "-c", script], capture_output=True, text=True, check=False)
        self.assertEqual(proc.returncode, 0, f"Pure-stdlib import failed:\n{proc.stderr}")

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_thief_idle_drives_left_right_eyes_and_has_idle_lookout(self):
        thief = self._build_all_six()["thief"]
        idle_clip = next(c for c in thief.animations if c.name == "Idle")
        by_target = {(ch.target_node, ch.path): ch for ch in idle_clip.channels}
        for side in ("left", "right"):
            ch = by_target.get((f"eye_ball_{side}", "rotation"))
            self.assertIsNotNone(ch, f"Thief Idle clip must animate eye_ball_{side} rotation")
            qys = [float(v[1]) for v in ch.values]
            self.assertLess(min(qys), -0.30, f"Thief eye_ball_{side} must look hard left: {qys}")
            self.assertGreater(max(qys), 0.30, f"Thief eye_ball_{side} must look hard right: {qys}")
        clip_names = [c.name for c in thief.animations]
        self.assertIn("IdleLookout", clip_names)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_slim_heads_flush_gear_fire_holster_and_ability_swaps(self):
        from tools.ant_models import ant_fire

        scenes = self._build_all_six()
        # 1. Worker & Thief heads stay well-proportioned (1998 heart/pear silhouette, not overly wide).
        for cls_name, max_ratio in (("worker", 1.31), ("thief", 1.36)):
            cran = next(p for p in scenes[cls_name].world_parts() if p.name == "cranium")
            b0, b1 = cran.bounds()
            ratio = float((b1[0] - b0[0]) / (b1[1] - b0[1]))
            self.assertLessEqual(ratio, max_ratio, f"{cls_name} cranium W/H {ratio:.3f} > {max_ratio}")

        # 2. Bomber's backpack sits flush against the rear thorax (zero floating air gap).
        bomber_wp = scenes["bomber"].world_parts()
        b_thorax = next(p for p in bomber_wp if p.name == "thorax_core").bounds()
        b_pack = next(p for p in bomber_wp if p.name == "pack_rucksack_body").bounds()
        self.assertGreater(float(b_pack[1][2]), float(b_thorax[0][2]), "Bomber pack must contact rear thorax with zero air gap")

        # 3. Thief's crossbody strap stays tight to thorax_core (no floating shoulder arc).
        thief_wp = scenes["thief"].world_parts()
        t_thorax = next(p for p in thief_wp if p.name == "thorax_core").bounds()
        t_strap = next(p for p in thief_wp if p.name == "rogue_crossbody_strap").bounds()
        self.assertLessEqual(float(t_strap[1][1]), float(t_thorax[1][1]) + 0.015, "Thief strap floats above thorax")

        # 4. Fire Ant wears belt + side-holstered magnifying glass at rest; StartFire swaps belt glass -> hand glass + sunbeam.
        fire = scenes["fire"]
        self.assertIn("fire_belt", fire.nodes)
        self.assertIn("fire_belt_mag_glass", fire.nodes)
        sf_clip = next(c for c in fire.animations if c.name == "StartFire")
        sf_by = {(ch.target_node, ch.path): ch for ch in sf_clip.channels}
        belt_sc = sf_by[("fire_belt_mag_glass", "scale")].values
        hand_sc = sf_by[("fire_mag_glass", "scale")].values
        beam_sc = sf_by[("fire_sunbeam", "scale")].values
        self.assertGreater(belt_sc[0][0], 0.9)
        self.assertGreater(belt_sc[-1][0], 0.9)
        self.assertLess(min(v[0] for v in belt_sc), 1e-3, "belt glass must hide while held during StartFire")
        self.assertGreater(max(v[0] for v in hand_sc), 0.9, "hand glass must appear during StartFire")
        self.assertGreater(max(v[0] for v in beam_sc), 0.9, "sunbeam must activate during StartFire")
        # Never show BOTH holstered belt glass and hand-held glass at the same keyframe!
        for b_v, h_v in zip(belt_sc, hand_sc):
            self.assertFalse(b_v[0] > 0.5 and h_v[0] > 0.5, "duplicate Fire magnifying glasses visible simultaneously")
        # hold_magnifying_glass=True omits belt-holstered copy.
        fire_held = ant_fire.build_fire(hold_magnifying_glass=True)
        self.assertNotIn("fire_belt_mag_glass", fire_held.nodes)

        # 5. Bomber PlantBomb pulls center bomb out of pack and plants it solidly on Y = 0.0.
        pb_clip = next(c for c in scenes["bomber"].animations if c.name == "PlantBomb")
        pb_by = {(ch.target_node, ch.path): ch for ch in pb_clip.channels}
        pack_sc = pb_by[("pack_bomb_center", "scale")].values
        self.assertGreater(pack_sc[0][0], 0.9)
        self.assertLess(min(v[0] for v in pack_sc), 1e-3, "pack_bomb_center must hide while held/planted")
        self.assertIn(("forearm_left", "rotation"), pb_by)
        self.assertIn(("forearm_right", "rotation"), pb_by)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_back_silhouette_tail_rings_burrow_dive_and_swimmer_flippers(self):
        scenes = self._build_all_six()
        # 1. No protruding dorsal lumps on the back/petiole; concentric tail seams stay present.
        for cls_name, sc in scenes.items():
            part_names = {p.name for p in sc.world_parts()}
            for unwanted in ("dorsal_ridge", "dorsal_plate", "petiole_node"):
                self.assertNotIn(unwanted, part_names, f"{cls_name} should not contain protruding lump {unwanted}")
            self.assertIn("gaster_seam_0", part_names, f"{cls_name} missing gaster_seam_0")
            self.assertIn("gaster_seam_1", part_names, f"{cls_name} missing gaster_seam_1")

        # 2. Enter & Hatch keep every ant 100% full size (no shrink scale channel) and plunge below Y = 0.
        for cls_name, sc in scenes.items():
            for clip_name in ("Enter", "Hatch"):
                clip = next(c for c in sc.animations if c.name == clip_name)
                ub_scale = [ch for ch in clip.channels if ch.target_node == "upper_body" and ch.path == "scale"]
                self.assertEqual(ub_scale, [], f"{cls_name} {clip_name} must stay full size instead of shrinking")
                ub_t = next(ch for ch in clip.channels if ch.target_node == "upper_body" and ch.path == "translation")
                self.assertLess(min(v[1] for v in ub_t.values), 0.0, f"{cls_name} {clip_name} must dive below Y=0")

        # 3. Swimmer's 4 flippers attach directly onto individual `leg_*` nodes (never left grounded in static node).
        swimmer = scenes["swimmer"]
        self.assertNotIn("flippers", swimmer.nodes, "Swimmer flippers must ride on individual leg_* nodes")
        for tag in ("mid_left", "mid_right", "rear_left", "rear_right"):
            leg_parts = {p.name for p in swimmer.nodes[f"leg_{tag}"]}
            self.assertIn(f"flipper_{tag}", leg_parts, f"flipper_{tag} missing from leg_{tag}")

        # 4. Combat Ant's leather bandolier clears the outer thighs with zero intersection.
        combat = scenes["combat"]
        bm = combat.get_world_matrix("gear_bandolier")
        bp = np.vstack([p.positions for p in combat.nodes["gear_bandolier"]])
        bw = (bp @ bm[:3, :3].T) + bm[:3, 3]
        for ln in ("leg_mid_left", "leg_mid_right", "leg_rear_left", "leg_rear_right"):
            lm = combat.get_world_matrix(ln)
            lp = np.vstack([p.positions for p in combat.nodes[ln]])
            lw = (lp @ lm[:3, :3].T) + lm[:3, 3]
            outer = lw[np.abs(lw[:, 0]) > 0.16]
            near = bw[
                (np.sign(bw[:, 0]) == np.sign(outer[0, 0]))
                & (np.abs(bw[:, 0]) > 0.16)
                & (bw[:, 2] >= outer[:, 2].min() - 0.02)
                & (bw[:, 2] <= outer[:, 2].max() + 0.02)
            ]
            if len(near):
                self.assertGreater(
                    float(near[:, 1].min()),
                    float(outer[:, 1].max()) - 0.01,
                    f"Combat bandolier clips outer thigh of {ln}",
                )

        # 5. Thief, Bomber, and Fire stand upright matching 1998 proportions (not over-crouched).
        for cls_name in ("thief", "bomber", "fire"):
            tx = next(p for p in scenes[cls_name].world_parts() if p.name == "thorax_core")
            self.assertGreaterEqual(
                float(tx.bounds()[0][1]),
                0.21,
                f"{cls_name} thorax sits too low (over-crouched): {tx.bounds()[0][1]:.3f}",
            )

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_walk_gait_grounding_and_non_lockstep(self):
        """Walk clip keeps exact 0.60 s loop, grounded Y=0 stance soles, and non-lockstep metachronal leg stagger."""
        from tools.ant_models import shared_clips_loco

        scenes = self._build_all_six()
        for cls_name, sc in scenes.items():
            walk = next(c for c in sc.animations if c.name == "Walk")
            by = {(ch.target_node, ch.path): ch for ch in walk.channels}
            # 1. Exact 0.60 s period and periodic loop closure on upper_body and all 4 legs.
            ub_t = by[("upper_body", "translation")]
            self.assertAlmostEqual(ub_t.times[-1], 0.60, places=4, msg=f"{cls_name} Walk duration")
            self.assertEqual(ub_t.values[0], ub_t.values[-1], f"{cls_name} Walk upper_body loop mismatch")

            # 2. Non-lockstep metachronal stagger: mid_left and rear_right must NOT share identical Z-offset waveforms.
            ml_t = by[("leg_mid_left", "translation")].values
            rr_t = by[("leg_rear_right", "translation")].values
            ml_z = [v[2] - ml_t[0][2] for v in ml_t]
            rr_z = [v[2] - rr_t[0][2] for v in rr_t]
            max_pair_diff = max(abs(a - b) for a, b in zip(ml_z, rr_z))
            self.assertGreater(
                max_pair_diff,
                0.012,
                f"{cls_name} Walk legs are in robotic lockstep (max mid_left vs rear_right Z diff={max_pair_diff:.4f})",
            )

            # 3. Grounding check: stance soles reach Y ~= 0.0 and never penetrate below Y = -0.004 at any keyframe.
            node_verts = shared_clips_loco._visible_node_verts(sc)
            min_ys = []
            for k in range(len(ub_t.times)):
                ov = {}
                for (tn, path), ch in by.items():
                    if k < len(ch.values):
                        ov.setdefault(tn, {})[path] = ch.values[k]
                min_ys.append(shared_clips_loco._eval_pose_min_y(sc, ov, node_verts))
            self.assertGreaterEqual(min(min_ys), -0.004, f"{cls_name} Walk dips below Y=0: {min(min_ys):.4f}")
            self.assertLessEqual(min(min_ys), 0.012, f"{cls_name} Walk never plants sole near Y=0: {min(min_ys):.4f}")

    def test_pack_binary_format_roundtrip_and_corruption_detection(self):
        """Pure-stdlib ANTS3DPK v1 binary pack writer/reader is deterministic, 8B-aligned, and SHA-256 checked."""
        import gzip
        import struct
        import tempfile
        from tools.ant_models import build_game_pack as bgp

        self.assertEqual(bgp.PACK_MAGIC, b"ANTS3DPK")
        self.assertEqual(bgp.PACK_VERSION, 1)
        self.assertAlmostEqual(bgp.K_LIFT, 0.7535541, places=7)

        entries = {
            "z_last.bin": b"hello world" * 17,
            "a_first.json": b'{"kLift":0.7535541}',
            "m_mid.glb": b"glTF\x02\x00\x00\x00" + bytes(range(64)),
        }
        raw1 = bgp.encode_pack(entries)
        raw2 = bgp.encode_pack(dict(reversed(list(entries.items()))))
        self.assertEqual(raw1, raw2, "ANTS3DPK encoding must be independent of dict insertion order")
        self.assertEqual(len(raw1) % 8, 0, "Pack total length must be 8-byte aligned")

        magic, ver, count = struct.unpack_from("<8sII", raw1, 0)
        self.assertEqual((magic, ver, count), (b"ANTS3DPK", 1, 3))

        # Round-trip + write_pack + verify_pack + deterministic .pack.gz (mtime=0)
        with tempfile.TemporaryDirectory() as tmp:
            p1 = Path(tmp) / "test.pack"
            p2 = Path(tmp) / "test2.pack"
            m1 = bgp.write_pack(p1, entries, write_gz=True)
            m2 = bgp.write_pack(p2, entries, write_gz=True)
            self.assertEqual(m1["sha256"], m2["sha256"])
            self.assertEqual(m1["gz_sha256"], m2["gz_sha256"])
            self.assertEqual((Path(tmp) / "test.pack.gz").read_bytes(), (Path(tmp) / "test2.pack.gz").read_bytes())
            self.assertEqual(gzip.decompress((Path(tmp) / "test.pack.gz").read_bytes()), raw1)

            unpacked = bgp.read_pack(p1, verify_hashes=True)
            self.assertEqual(list(unpacked.keys()), sorted(entries.keys()))
            self.assertEqual(unpacked, entries)
            vinfo = bgp.verify_pack(p1)
            self.assertEqual(vinfo["entry_count"], 3)
            self.assertEqual(vinfo["sha256"], m1["sha256"])

        # Corrupt a payload byte -> must raise ValueError on SHA-256 check
        corrupt = bytearray(raw1)
        corrupt[-9] ^= 0xFF
        with self.assertRaises(ValueError):
            bgp.read_pack(bytes(corrupt), verify_hashes=True)
        # Corrupt magic -> must raise ValueError
        bad_magic = b"BADMAGIC" + raw1[8:]
        with self.assertRaises(ValueError):
            bgp.read_pack(bad_magic)

    def test_material_team_slot_mapping_and_gltf_extras(self):
        """Material team_slot maps chitin_team->1, chitin_dark->2, fixed->0 without altering showcase defaults."""
        from tools.ant_models.materials import (
            TEAM_SLOT_DARK,
            TEAM_SLOT_FIXED,
            TEAM_SLOT_PRIMARY,
            get_material,
            material_team_slot,
        )

        self.assertEqual(material_team_slot("chitin_team"), TEAM_SLOT_PRIMARY)
        self.assertEqual(material_team_slot("chitin_dark"), TEAM_SLOT_DARK)
        self.assertEqual(material_team_slot("weather_team_patch"), TEAM_SLOT_PRIMARY)
        weather_mats = (
            "winter_jacket_team",
            "winter_jacket_accent",
            "winter_jacket_fur",
            "rain_poncho_team",
            "rain_poncho_trim",
        )
        for fixed_mat in ("gear_gold", "gear_dark", "eye_white", "prop_brown", "glass_tinted", *weather_mats):
            self.assertEqual(material_team_slot(fixed_mat), TEAM_SLOT_FIXED, fixed_mat)
        for team in ("green", "red", "blue", "black"):
            for wmat in weather_mats:
                self.assertEqual(materials.material_color(wmat, team), get_material(wmat).base_color)
            self.assertEqual(
                materials.material_color("weather_team_patch", team),
                materials.material_color("chitin_team", team),
            )

        # Default showcase export omits extras; game-pack export tags extras.team_slot cleanly.
        spec = get_material("chitin_team")
        self.assertNotIn("extras", spec.to_gltf_dict())
        tagged = spec.to_gltf_dict(include_team_slot=True)
        self.assertEqual(tagged["extras"]["team_slot"], TEAM_SLOT_PRIMARY)
        self.assertEqual(get_material("weather_team_patch").to_gltf_dict(include_team_slot=True)["extras"]["team_slot"], TEAM_SLOT_PRIMARY)
        self.assertEqual(get_material("chitin_dark").to_gltf_dict(include_team_slot=True)["extras"]["team_slot"], TEAM_SLOT_DARK)
        self.assertEqual(get_material("gear_gold").to_gltf_dict(include_team_slot=True)["extras"]["team_slot"], TEAM_SLOT_FIXED)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_five_canonical_bridges_valid_grounded_and_221_total_items(self):
        """GAP-1: all 5 bridges (bridge1..bridge4, bridge4b) bring MAP_ITEM_SPECS to 221 valid, grounded 1x1 models."""
        import json
        import struct
        from tools.ant_models.gltf_writer import scene_to_glb_bytes, validate_glb
        from tools.ant_models.map_items import MAP_ITEM_SPECS, SPECS_BY_ID, resolve_builder

        self.assertEqual(len(MAP_ITEM_SPECS), 221, f"Expected 221 canonical map items, got {len(MAP_ITEM_SPECS)}")
        expected_bridges = (
            ("bridge1", 34),
            ("bridge2", 35),
            ("bridge3", 36),
            ("bridge4", 37),
            ("bridge4b", 38),
        )
        reg = {}
        dims_by_id = {}
        tris_by_id = {}
        for bid, expected_chd in expected_bridges:
            self.assertIn(bid, SPECS_BY_ID, f"Missing bridge spec {bid}")
            spec = SPECS_BY_ID[bid]
            self.assertEqual(spec.chd_id, expected_chd)
            sc = resolve_builder(spec)()
            bmin, bmax = sc.bounds()
            self.assertLessEqual(abs(float(bmin[1])), 0.01, f"{bid} not grounded: min_y={bmin[1]}")
            dx = float(bmax[0] - bmin[0])
            dz = float(bmax[2] - bmin[2])
            self.assertLessEqual(dx, 1.02, f"{bid} X footprint exceeds 1 tile: {dx}")
            self.assertLessEqual(dz, 1.02, f"{bid} Z footprint exceeds 1 tile: {dz}")
            dims_by_id[bid] = (dx, dz)

            # Valid embedded GLB (showcase) AND valid external-texture GLB (game pack, zero custom extensions)
            glb_emb = scene_to_glb_bytes(sc, embed_textures=True)
            info_emb = validate_glb(glb_emb)
            glb_ext = scene_to_glb_bytes(sc, embed_textures=False, texture_registry=reg, max_texture_size=256)
            info_ext = validate_glb(glb_ext, texture_registry=reg)
            self.assertEqual(info_emb["triangles"], info_ext["triangles"])
            self.assertGreater(info_ext["triangles"], 100)
            tris_by_id[bid] = info_ext["triangles"]

            jlen = struct.unpack_from("<I", glb_ext, 12)[0]
            doc = json.loads(glb_ext[20 : 20 + jlen].decode("utf-8"))
            self.assertNotIn("extensionsUsed", doc)
            self.assertNotIn("extensionsRequired", doc)
            self.assertTrue(all("uri" in img and "bufferView" not in img for img in doc.get("images", [])))

        # Progression sanity: bridge1 < bridge2 < bridge3 < bridge4 footprint; bridge4b weathered variant distinct.
        self.assertLess(dims_by_id["bridge1"][0], dims_by_id["bridge4"][0])
        self.assertLess(dims_by_id["bridge2"][0], dims_by_id["bridge4"][0])
        self.assertNotEqual(tris_by_id["bridge4"], tris_by_id["bridge4b"])
        self.assertGreater(len(reg), 0)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_ant_lod0_and_lod1_budgets_grounding_and_127_clips(self):
        """All 6 ant classes meet Showcase-grade LOD0 (20,000..52,000 tris) & smooth LOD1 (1,300..3,600 tris incl. weather outfits) with grounding, team_slot, and 127 clips."""
        import json
        import struct
        from tools.ant_models.build_all import ANT_CLASSES, build_scene_for
        from tools.ant_models.gltf_writer import scene_to_glb_bytes, validate_glb

        showcase_scenes = self._build_all_six()
        reg = {}
        # LOD1 includes bundled conditional winter jacket + rain poncho geometry (~1,100 tris, shader-culled when inactive).
        for lod, lo_tris, hi_tris in (("lod0", 20000, 52000), ("lod1", 1300, 3600)):
            total_clips = 0
            for cls_name in ANT_CLASSES:
                sc = build_scene_for(cls_name, lod=lod)
                glb = scene_to_glb_bytes(
                    sc,
                    embed_textures=False,
                    texture_registry=reg,
                    max_texture_size=256,
                    tag_team_slot=True,
                    snap_float_precision=True,
                )
                info = validate_glb(glb, texture_registry=reg)
                tris = info["triangles"]
                self.assertGreaterEqual(tris, lo_tris, f"{cls_name} {lod} too sparse: {tris} tris")
                self.assertLessEqual(tris, hi_tris, f"{cls_name} {lod} exceeds budget: {tris} > {hi_tris} tris")
                self.assertLessEqual(abs(info["bbox_min"][1]), 0.01, f"{cls_name} {lod} not grounded: {info['bbox_min']}")

                # Preserve exact showcase animation clip names & count (127 total across all 6 classes).
                exp_clips = [a.name for a in showcase_scenes[cls_name].animations]
                self.assertEqual(info["animations"], exp_clips, f"{cls_name} {lod} clip mismatch")
                total_clips += len(info["animations"])

                # Standard glTF 2.0 external URIs, zero custom extensions, <= 32 GPU MaterialBlock UBO slots, and valid team_slot extras on every material.
                jlen = struct.unpack_from("<I", glb, 12)[0]
                doc = json.loads(glb[20 : 20 + jlen].decode("utf-8"))
                self.assertNotIn("extensionsUsed", doc)
                self.assertNotIn("extensionsRequired", doc)
                mats = doc.get("materials", [])
                self.assertLessEqual(len(mats), 32, f"{cls_name} {lod} material count {len(mats)} exceeds GPU MaterialBlock[32] cap")
                for mat in mats:
                    self.assertIn("extras", mat, f"{cls_name} {lod} material {mat.get('name')} missing extras")
                    self.assertIn(mat["extras"].get("team_slot"), (0, 1, 2))
            self.assertEqual(total_clips, 127, f"Expected 127 total clips at {lod}, got {total_clips}")
        self.assertGreater(len(reg), 0)

    @unittest.skipUnless(HAS_NUMPY and HAS_PIL, "numpy and Pillow are needed")
    def test_build_game_pack_deterministic_budget_and_item_metrics(self):
        """build_game_pack.py produces 4 deterministic packs <= 28.0 MiB gz, 221 items, and exact kLift=0.7535541."""
        import json
        import tempfile
        from tools.ant_models import build_game_pack as bgp

        with tempfile.TemporaryDirectory() as tmp1, tempfile.TemporaryDirectory() as tmp2:
            d1, d2 = Path(tmp1), Path(tmp2)
            m1 = bgp.build_game_packs(d1, verbose=False)
            m2 = bgp.build_game_packs(d2, verbose=False)

            files1 = sorted(p.name for p in d1.iterdir())
            files2 = sorted(p.name for p in d2.iterdir())
            self.assertEqual(files1, files2)
            expected_files = sorted(
                ["manifest_3d.json"]
                + [f"{p}.pack" for p in bgp.PACK_NAMES]
                + [f"{p}.pack.gz" for p in bgp.PACK_NAMES]
            )
            self.assertEqual(files1, expected_files)

            # Byte-for-byte determinism across two independent runs!
            for fname in expected_files:
                self.assertEqual((d1 / fname).read_bytes(), (d2 / fname).read_bytes(), f"{fname} not deterministic")

            # Verify all 4 packs & total .pack.gz <= 28.0 MiB budget.
            total_gz = 0
            for pname in bgp.PACK_NAMES:
                v = bgp.verify_pack(d1 / f"{pname}.pack")
                self.assertEqual(v["sha256"], m1["packs"][pname]["sha256"])
                self.assertEqual(v["gz_sha256"], m1["packs"][pname]["gz_sha256"])
                total_gz += v["gz_bytes"]
            self.assertEqual(total_gz, m1["totals"]["gz_bytes"])
            self.assertLessEqual(total_gz, bgp.PACK_GZ_BUDGET_BYTES, f"Total .pack.gz {total_gz} exceeds 28 MiB")

            # Check pack contents and item_metrics.json kLift=0.7535541
            self.assertEqual(m1["pack_version"], 1)
            self.assertAlmostEqual(m1["kLift"], 0.7535541, places=7)
            self.assertEqual(m1["item_count"], 221)
            self.assertEqual(m1["total_ant_clips"], 127)
            self.assertEqual(m1, m2)

            ants_entries = bgp.read_pack(d1 / "ants_3d.pack")
            self.assertEqual(len(ants_entries), 12)
            terrain_entries = bgp.read_pack(d1 / "terrain_3d.pack")
            self.assertEqual(sorted(terrain_entries.keys()), ["ground.png", "ground_masks.png"])
            items_entries = bgp.read_pack(d1 / "items_3d.pack")
            self.assertEqual(len(items_entries), 222)  # 221 GLBs + item_metrics.json
            metrics = json.loads(items_entries["item_metrics.json"].decode("utf-8"))
            self.assertAlmostEqual(metrics["kLift"], 0.7535541, places=7)
            self.assertEqual(metrics["item_count"], 221)
            for bid in ("bridge1", "bridge2", "bridge3", "bridge4", "bridge4b"):
                self.assertIn(bid, metrics["items"])
                self.assertTrue(metrics["items"][bid]["is_bridge"])

    def test_all_540_maps_item_and_bridge_ids_resolve(self):
        """Read-only check: every standard CHD item & bridge placed across all 540 .LVL maps resolves cleanly."""
        import json
        import struct
        from tools.ant_models.map_items import SPECS_BY_ID

        orig_dir = Path(REPO) / "Original-Ants" / "Maps"
        comm_dir = Path(REPO) / "Community-Maps"
        t4_path = Path(REPO) / "docs" / "chd_table4_animations.json"
        if not (orig_dir.is_dir() and comm_dir.is_dir() and t4_path.is_file()):
            self.skipTest("Original-Ants/Maps, Community-Maps, or chd_table4_animations.json not present")

        map_files = [
            p for p in sorted(list(orig_dir.iterdir()) + list(comm_dir.iterdir()))
            if p.is_file() and p.suffix.lower() == ".lvl"
        ]
        self.assertEqual(len(map_files), 540, f"Expected 540 .LVL maps, found {len(map_files)}")

        t4 = json.loads(t4_path.read_text(encoding="utf-8"))
        t4_names = [str(e["name"]) for e in t4]
        t4_id_by_low = {nm.lower(): idx for idx, nm in enumerate(t4_names)}
        spec_chd_ids = {s.chd_id for s in SPECS_BY_ID.values()}
        spec_low = {k.lower() for k in SPECS_BY_ID}
        special_ranges = set(range(34, 39)) | set(range(62, 67)) | set(range(129, 133)) | {134} | set(range(245, 249))

        unresolved = set()
        bridges_seen = set()
        resolved_count = 0
        for mp in map_files:
            data = mp.read_bytes()
            if len(data) < 48 or struct.unpack_from("<I", data, 0)[0] != 8:
                continue
            pos = 40
            tcount = struct.unpack_from("<H", data, pos)[0]
            pos += 2
            dnames = [
                data[pos + i * 11 : pos + (i + 1) * 11].split(b"\x00")[0].decode("latin1")
                for i in range(tcount + 1)
            ]
            pos += (tcount + 1) * 11
            rows, cols = struct.unpack_from("<II", data, pos)
            pos += 8
            rows &= 0xFFFF
            cols &= 0xFFFF
            pos += rows * cols * 6  # skip Layer 1 ground
            for _ in range(rows * cols):
                tid, flg, _prop = struct.unpack_from("<HHH", data, pos)
                pos += 6
                if tid in (0, 0xFFFF, 0x7FFE):
                    continue
                nm = dnames[tid] if tid < len(dnames) else ""
                if (not nm or nm == ".") and tid not in special_ranges:
                    continue
                low = nm.lower()
                chd_id = t4_id_by_low.get(low, tid if tid < len(t4_names) else -1)
                if chd_id < 0:
                    continue
                chd_name = t4_names[chd_id].lower()
                if (flg & 1) == 0 and chd_id not in (set(range(34, 39)) | set(range(62, 67)) | set(range(129, 135))):
                    continue
                if 431 <= chd_id <= 669 or chd_id < 34 or 148 <= chd_id <= 155:
                    continue
                if chd_id in spec_chd_ids or chd_name in spec_low:
                    resolved_count += 1
                    if 34 <= chd_id <= 38:
                        bridges_seen.add(chd_name)
                else:
                    unresolved.add((chd_id, chd_name))

        self.assertGreater(resolved_count, 100000)
        self.assertTrue({"bridge2", "bridge3", "bridge4"}.issubset(bridges_seen), f"Expected bridges in maps, saw {bridges_seen}")
        self.assertEqual(unresolved, set(), f"Unresolved standard map items across 540 maps: {sorted(unresolved)}")

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_polish_chd_durations_hit_arcs_combat_rig_socket_and_team_readability(self):
        """Verify Part B model/clip polish: 4 CHD fixes, unified Hit arcs, Combat rig, socket, readability."""
        from tools.ant_models import materials
        from tools.ant_models.hit_clips_special import _eval_min_y_at, _visible_mesh_samples

        scenes = self._build_all_six()
        # 1. Exact 4 CHD duration fixes.
        def _dur(cls_name, clip_name):
            clip = next(c for c in scenes[cls_name].animations if c.name == clip_name)
            return max(float(ch.times[-1]) for ch in clip.channels)

        self.assertAlmostEqual(_dur("thief", "BlownBack"), 0.96, delta=0.005)
        self.assertAlmostEqual(_dur("fire", "BlownBack"), 0.98, delta=0.005)
        self.assertAlmostEqual(_dur("bomber", "Idle"), 0.80, delta=0.005)
        self.assertAlmostEqual(_dur("swimmer", "Idle"), 0.90, delta=0.005)

        # 2. Unified Hit knockback arcs across all 6 classes (root Y-hop + Z-recoil + floor-safe min_y >= 0).
        for cls_name in ("worker", "combat", "fire", "thief", "bomber", "swimmer"):
            sc = scenes[cls_name]
            hit = next(c for c in sc.animations if c.name == "Hit")
            rt = next((ch for ch in hit.channels if ch.target_node == "root" and ch.path == "translation"), None)
            rr = next((ch for ch in hit.channels if ch.target_node == "root" and ch.path == "rotation"), None)
            self.assertIsNotNone(rt, f"{cls_name}.Hit missing root translation")
            self.assertIsNotNone(rr, f"{cls_name}.Hit missing root rotation")
            self.assertGreater(max(v[1] for v in rt.values), 0.05, f"{cls_name}.Hit lacks Y-hop arc")
            ch_by = {}
            for ch in hit.channels:
                ch_by.setdefault(ch.target_node, {})[ch.path] = ch
            samples = _visible_mesh_samples(sc)
            for t_val in rt.times:
                self.assertGreaterEqual(_eval_min_y_at(sc, ch_by, samples, t_val), -0.003, f"{cls_name}.Hit floor dip at t={t_val}")

        # 3. Combat standardized rig matches base_ant.py (`arms`, `arm_*`, `forearm_*`, `antenna_*`, `mandibles`).
        combat = scenes["combat"]
        for req_node in ("arms", "arm_left", "forearm_left", "arm_right", "forearm_right", "antennae", "antenna_left", "antenna_right", "mandibles"):
            self.assertIn(req_node, combat.nodes, f"combat missing standardized node {req_node}")
        for old_node in ("left_arm_group", "left_forearm_group", "right_arm_group", "right_forearm_group"):
            self.assertNotIn(old_node, combat.nodes, f"combat still has legacy node {old_node}")
        self.assertEqual(combat.get_node_parent("mandibles"), "head_group")
        self.assertEqual(combat.get_node_parent("antenna_left"), "antennae")
        self.assertEqual(combat.get_node_parent("forearm_left"), "arm_left")

        # 4. Lunchbox hand attachment socket on all 6 classes (empty transform node under forearm_left).
        for cls_name, sc in scenes.items():
            self.assertIn("lunchbox_socket", sc.nodes, f"{cls_name} missing lunchbox_socket")
            self.assertEqual(sc.nodes["lunchbox_socket"], [], f"{cls_name} lunchbox_socket must have 0 triangles")
            self.assertEqual(sc.get_node_parent("lunchbox_socket"), "forearm_left")
            self.assertIsNotNone(sc.get_node_transform("lunchbox_socket"))

        # 5. Gameplay-zoom team readability: black vs blue contrast + matte-satin chitin + Bomber/Fire/Swimmer team arms.
        c_blue = materials.TEAM_COLORS["blue"]["chitin_team"][:3]
        c_black = materials.TEAM_COLORS["black"]["chitin_team"][:3]
        dist_bb = math.sqrt(sum((a - b) ** 2 for a, b in zip(c_blue, c_black)))
        self.assertGreaterEqual(dist_bb, 0.50, f"blue vs black contrast too weak: {dist_bb:.3f}")
        self.assertLess(max(c_black) - min(c_black), 0.05, "black chitin must stay neutral charcoal (no blue cast)")
        chitin = materials.get_material("chitin_team")
        self.assertEqual(chitin.metallic, 0.0)
        self.assertTrue(0.36 <= chitin.roughness <= 0.50, f"expected Showcase satin-gloss chitin roughness, got {chitin.roughness}")
        chitin_dark = materials.get_material("chitin_dark")
        self.assertEqual(chitin_dark.metallic, 0.0)
        self.assertTrue(0.38 <= chitin_dark.roughness <= 0.54, f"expected Showcase satin-gloss chitin_dark roughness, got {chitin_dark.roughness}")
        for cls_name in ("bomber", "fire", "swimmer"):
            arm_mats = {p.material for p in scenes[cls_name].nodes["arm_left"]}
            self.assertIn("chitin_team", arm_mats, f"{cls_name} arm_left should use chitin_team for top-down readability")

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_rear_back_gear_clearance_and_knee_cap_insets(self):
        """Regression guard: rear/back gear clears body/head/pack and knees have inset shins in lod0 & lod1."""
        import numpy as np
        from tools.ant_models.ant_bomber import build_bomber
        from tools.ant_models.ant_combat import build_combat
        from tools.ant_models.ant_fire import build_fire
        from tools.ant_models.ant_swimmer import build_swimmer
        from tools.ant_models.ant_thief import build_thief
        from tools.ant_models.ant_worker import build_worker

        def _signed_dists(src_parts, tgt_parts):
            sv = np.vstack([p.positions for p in src_parts]).astype(np.float64)
            tv = np.vstack([p.positions for p in tgt_parts]).astype(np.float64)
            tn = np.vstack([p.normals for p in tgt_parts]).astype(np.float64)
            d2 = np.sum((sv[:, None, :] - tv[None, :, :]) ** 2, axis=2)
            idx = np.argmin(d2, axis=1)
            return np.einsum("ij,ij->i", sv - tv[idx], tn[idx])

        def _parts_by_name(sc, exact=None, prefix=None):
            wp = sc.world_parts()
            if exact is not None:
                return [p for p in wp if p.name == exact]
            return [p for p in wp if p.name.startswith(prefix)]

        for lod_name in ("lod0", "lod1"):
            combat = build_combat(lod=lod_name)
            cara = _parts_by_name(combat, exact="dorsal_carapace")
            for strap in ("bandolier_strap_0", "bandolier_strap_1"):
                sd = _signed_dists(_parts_by_name(combat, exact=strap), cara)
                self.assertLessEqual(int(np.sum(sd < -0.005)), 2, f"combat {lod_name} {strap} clips dorsal_carapace")
                self.assertGreaterEqual(float(np.percentile(sd, 10)), 0.0, f"combat {lod_name} {strap} p10 < 0")
            sd_bkl = _signed_dists(_parts_by_name(combat, exact="buckle_frame_back"), cara)
            self.assertGreater(float(sd_bkl.min()), 0.0, f"combat {lod_name} buckle_frame_back clips carapace")
            sd_weave = _signed_dists(
                _parts_by_name(combat, exact="bandolier_strap_1"),
                _parts_by_name(combat, exact="bandolier_strap_0"),
            )
            self.assertGreater(float(np.percentile(sd_weave, 10)), 0.0, f"combat {lod_name} bandolier X weave clips")
            arm_r = [p for p in combat.world_parts() if p.name in ("gorilla_upper_right", "deltoid_cap_right")]
            sd_arm = _signed_dists(_parts_by_name(combat, exact="bicep_cloth_band"), arm_r)
            self.assertGreaterEqual(float(np.percentile(sd_arm, 10)), -0.008, f"combat {lod_name} bicep_cloth_band buried")

            bomber = build_bomber(lod=lod_name)
            if lod_name == "lod0":
                self.assertEqual(_parts_by_name(bomber, prefix="pack_holster_"), [], "bomber lod0 must omit coaxial holsters")
                cup = _parts_by_name(bomber, exact="pack_bomb_0_cup_bot")[0]
                drum = _parts_by_name(bomber, exact="pack_bomb_0_charge_drum")[0]
                self.assertGreater(float(drum.bounds()[0][1]), float(cup.bounds()[0][1]) + 0.05)
                ruck = _parts_by_name(bomber, exact="pack_rucksack_body")
                for ci in ("pack_cinch_strap_0", "pack_cinch_strap_1"):
                    sd_c = _signed_dists(_parts_by_name(bomber, exact=ci), ruck)
                    self.assertEqual(int(np.sum(sd_c < -0.005)), 0, f"bomber lod0 {ci} clips rucksack")
                sd_g = _signed_dists(_parts_by_name(bomber, exact="goggle_strap"), _parts_by_name(bomber, exact="cranium"))
                self.assertGreaterEqual(float(np.percentile(sd_g, 10)), 0.0, "bomber lod0 goggle_strap clips cranium")
            else:
                cup_t = _parts_by_name(bomber, exact="pack_bomb_0_cup_team")[0]
                drum = _parts_by_name(bomber, exact="pack_bomb_0_charge_drum")[0]
                self.assertGreater(float(drum.bounds()[0][1]), float(cup_t.bounds()[0][1]) + 0.015)

            thief = build_thief(lod=lod_name)
            if lod_name == "lod0":
                sd_rs = _signed_dists(_parts_by_name(thief, exact="rogue_crossbody_strap"), _parts_by_name(thief, exact="thorax_core"))
                self.assertEqual(int(np.sum(sd_rs < -0.002)), 0, "thief lod0 rogue_crossbody_strap clips thorax")
            else:
                sd_bm = _signed_dists(_parts_by_name(thief, exact="bandit_mask"), _parts_by_name(thief, exact="cranium"))
                self.assertEqual(int(np.sum(sd_bm < -0.005)), 0, "thief lod1 bandit_mask clips cranium")

            swimmer = build_swimmer(lod=lod_name)
            if lod_name == "lod0":
                sd_ss = _signed_dists(_parts_by_name(swimmer, exact="scuba_strap"), _parts_by_name(swimmer, exact="cranium"))
                self.assertEqual(int(np.sum(sd_ss < -0.002)), 0, "swimmer lod0 scuba_strap clips cranium")
                boot = _parts_by_name(swimmer, exact="scuba_tank_boot")[0].bounds()
                tank = _parts_by_name(swimmer, exact="scuba_tank_body")[0].bounds()
                self.assertGreater(float(boot[1][0] - boot[0][0]), float(tank[1][0] - tank[0][0]) + 0.004)

            fire = build_fire(lod=lod_name)
            if lod_name == "lod0":
                sd_fb = _signed_dists(_parts_by_name(fire, exact="fire_waist_belt"), _parts_by_name(fire, exact="thorax_core"))
                self.assertEqual(int(np.sum(sd_fb < -0.002)), 0, "fire lod0 fire_waist_belt clips thorax")
            else:
                fb = _parts_by_name(fire, exact="fire_waist_belt")[0].bounds()
                tx_v = _parts_by_name(fire, exact="thorax_core")[0].positions
                band_v = tx_v[(tx_v[:, 1] >= fb[0][1]) & (tx_v[:, 1] <= fb[1][1])]
                if len(band_v):
                    self.assertGreater(float(fb[1][0] - fb[0][0]), float(band_v[:, 0].max() - band_v[:, 0].min()))

            # Shared knee-cap inset check: proximal shin vertices stay strictly inside knee femur cap (no coplanar Z-fighting).
            knee_specs = (
                ("combat", lambda lod: combat, "leg_rear_left_limb", "leg_rear_left_shin"),
                ("worker", build_worker, "leg_rear_left", "leg_rear_left_tarsus"),
                ("fire", lambda lod: fire, "leg_rear_left", "leg_rear_left_tarsus"),
                ("thief", lambda lod: thief, "leg_rear_left", "leg_rear_left_tarsus"),
                ("swimmer", lambda lod: swimmer, "leg_rear_left", "leg_rear_left_tarsus"),
            )
            for cname, builder, fem_name, tib_name in knee_specs:
                sc = builder(lod=lod_name)
                fem = _parts_by_name(sc, exact=fem_name)[0].positions
                tib = _parts_by_name(sc, exact=tib_name)[0].positions
                knee_pt = tib[int(np.argmax(tib[:, 1]))]
                f_ring = fem[np.linalg.norm(fem - knee_pt[None, :], axis=1) < 0.08]
                t_ring = tib[np.linalg.norm(tib - knee_pt[None, :], axis=1) < 0.08]
                self.assertGreater(len(f_ring), 0, f"{cname} {lod_name} missing femur knee ring")
                self.assertGreater(len(t_ring), 0, f"{cname} {lod_name} missing shin knee ring")
                self.assertLess(
                    float(t_ring[:, 1].max()),
                    float(f_ring[:, 1].max()) - 0.001,
                    f"{cname} {lod_name} proximal shin knee cap not inset inside femur",
                )

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_showcase_lod0_team_tinted_limbs_fire_emblem_and_combat_pouches(self):
        """Verify Showcase-grade LOD0: zero neutral-black biological limbs/antennae/mandibles, Swimmer rubber flippers, Fire magenta 'A', and Combat leather pouches and brass belt buckle."""
        from tools.ant_models.build_all import ANT_CLASSES, build_scene_for

        bio_tokens = (
            "antenna", "mandible", "arm", "forearm", "hand", "fist", "claw",
            "leg", "shin", "tarsus", "foot", "thigh", "femur", "deltoid",
            "bicep", "elbow", "shoulder", "neck", "brow", "mouth", "clypeus",
            "orbital", "eyelid", "carapace", "thorax", "gaster", "pelvis", "cranium",
        )
        # Inorganic parts whose names happen to contain a bio token (e.g. Combat bicep cloth band, Bomber harness_shoulder / pack_bomb_foot, Swimmer snorkel_mouthpiece)
        inorganic_prefixes = ("bicep_cloth", "cloth_knot", "harness_shoulder", "flipper_", "pack_bomb_", "snorkel_")

        for lod_name in ("showcase", "lod0", "lod1"):
            for cls_name in ANT_CLASSES:
                sc = build_scene_for(cls_name, lod=lod_name)
                for p in sc.world_parts():
                    if p.material != "gear_dark":
                        continue
                    pname = p.name.lower()
                    if any(pname.startswith(pre) for pre in inorganic_prefixes):
                        continue
                    for tok in bio_tokens:
                        self.assertNotIn(
                            tok,
                            pname,
                            f"{cls_name} {lod_name} biological part '{p.name}' must not use flat neutral gear_dark",
                        )

            # Swimmer flippers must remain dark rubber (gear_dark) across every LOD.
            sw = build_scene_for("swimmer", lod=lod_name)
            flippers = [p for p in sw.world_parts() if p.name.startswith("flipper_")]
            self.assertGreaterEqual(len(flippers), 4, f"swimmer {lod_name} missing flippers")
            for fp in flippers:
                self.assertEqual(fp.material, "gear_dark", f"swimmer {lod_name} {fp.name} must remain dark rubber gear_dark")

            # Fire Ant helmet 'A' emblem must use vibrant reddish-pink/magenta bomb_charge across every LOD.
            fire = build_scene_for("fire", lod=lod_name)
            letter_a_parts = [p for p in fire.world_parts() if p.name.startswith("letter_a_")]
            self.assertEqual(
                {p.name for p in letter_a_parts},
                {"letter_a_left", "letter_a_right", "letter_a_apex", "letter_a_bar"},
                f"fire {lod_name} missing helmet 'A' strokes",
            )
            for lp in letter_a_parts:
                self.assertEqual(lp.material, "bomb_charge", f"fire {lod_name} {lp.name} must use bomb_charge")

        # Combat Ant LOD0 must include full beveled multi-piece tactical pouches + full 3-piece front & back X-buckles.
        combat_lod0 = build_scene_for("combat", lod="lod0")
        c_parts = {p.name: p for p in combat_lod0.world_parts()}
        pouch_bodies = [p for name, p in c_parts.items() if name.startswith("tactical_pouch_")]
        pouch_flaps = [p for name, p in c_parts.items() if name.startswith("pouch_flap_")]
        pouch_seams = [p for name, p in c_parts.items() if name.startswith("pouch_seam_")]
        self.assertEqual({p.name for p in pouch_bodies}, {
            f"tactical_pouch_{run}_{side}_{slot}"
            for run in ("front", "back") for side in range(2) for slot in range(3)
        })
        self.assertEqual(combat_lod0.node_parents["gear_bandolier"], "upper_body")
        self.assertEqual(len(pouch_flaps), len(pouch_bodies), "combat lod0 pouches missing top flaps")
        self.assertEqual(len(pouch_seams), len(pouch_bodies), "combat lod0 pouches missing seam creases")
        for pb in pouch_bodies:
            self.assertEqual(pb.material, "prop_brown")
        for name in ("bandolier_strap_0", "bandolier_strap_1", "waist_belt"):
            self.assertEqual(c_parts[name].material, "prop_brown")
        for req_buckle in (
            "buckle_frame_front", "buckle_recess_front", "buckle_boss_front",
            "buckle_frame_back", "buckle_recess_back", "buckle_boss_back",
        ):
            self.assertIn(req_buckle, c_parts, f"combat lod0 missing 3-piece X-buckle part {req_buckle}")

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_anthill_round_bottlecap_hatch_zero_occlusion_and_ground_seat(self):
        """All 4 anthills carve a clean round bottlecap pocket: 0% mound occlusion (vertical & 53-deg) and lift <= 0.002."""
        from tools.ant_models.gltf_writer import scene_to_glb_bytes, validate_glb
        from tools.ant_models.lod_profiles import lod_profile
        from tools.ant_models.map_items.items_anthills import (
            HILL_CAP_RAD,
            build_blackhill,
            build_bluehill,
            build_redhill,
        )
        from tools.ant_models.map_items.items_world import build_greenhill
        from tools.ant_models.mesh_core import _rotation_matrix_xyz, signed_volume

        def _ray_hits_mesh(orig, direction, v0, v1, v2) -> bool:
            e1 = v1 - v0
            e2 = v2 - v0
            h = np.cross(direction, e2)
            a = np.einsum("ij,ij->i", e1, h)
            valid = np.abs(a) > 1e-8
            f = np.zeros_like(a)
            f[valid] = 1.0 / a[valid]
            s = orig - v0
            u = f * np.einsum("ij,ij->i", s, h)
            valid &= (u >= -1e-6) & (u <= 1.0 + 1e-6)
            q = np.cross(s, e1)
            v = f * (q @ direction)
            valid &= (v >= -1e-6) & (u + v <= 1.0 + 1e-6)
            t = f * np.einsum("ij,ij->i", e2, q)
            valid &= t > 1e-5
            return bool(np.any(valid))

        dir_vert = np.array([0.0, 1.0, 0.0], dtype=np.float64)
        dir_53 = np.array([0.0, 0.7986355, 0.6018150], dtype=np.float64)

        hills = (
            ("greenhill", build_greenhill),
            ("redhill", build_redhill),
            ("bluehill", build_bluehill),
            ("blackhill", build_blackhill),
        )
        for name, builder in hills:
            with lod_profile("item_game"):
                sc = builder()
            glb = scene_to_glb_bytes(sc, embed_textures=False)
            stats = validate_glb(glb)
            self.assertGreater(stats["triangles"], 1000, name)

            wp = sc.world_parts()
            mound = next(p for p in wp if p.name == "hill_mound")
            rim = next(p for p in wp if p.name.endswith("_hatch_rim"))
            pit = next(p for p in wp if p.name.endswith("_hatch_pit"))
            # Grounding lift must stay <= 0.002 model units and east edge < 0.50 (clear of east fire walls).
            self.assertLessEqual(float(mound.bounds()[0][1]), 0.002, f"{name} mound lifted by {mound.bounds()[0][1]}")
            self.assertGreaterEqual(float(mound.bounds()[0][1]), -1e-5, f"{name} mound below y=0")
            self.assertLess(max(float(p.bounds()[1][0]) for p in wp), 0.50, f"{name} spills into east fire-wall column")
            self.assertGreater(signed_volume(rim.positions, rim.indices), 1e-6, f"{name} hatch rim inside-out")
            self.assertGreater(signed_volume(pit.positions, pit.indices), 1e-7, f"{name} hatch pit inside-out")

            hole_node = next(n for n in sc.nodes if n.endswith("_hatch_hole"))
            hinge_node = next(n for n in sc.nodes if n.endswith("_cap_hinge"))
            m_hole = sc.get_world_matrix(hole_node)
            idx = mound.indices.reshape(-1, 3)
            mpos = mound.positions.astype(np.float64)
            v0, v1, v2 = mpos[idx[:, 0]], mpos[idx[:, 1]], mpos[idx[:, 2]]

            occ_vert = 0
            occ_53 = 0
            sample_rings = [(r, -0.048) for r in np.linspace(0.0, 0.75 * HILL_CAP_RAD, 6)] + [
                (r, -0.007) for r in np.linspace(0.0, 0.82 * HILL_CAP_RAD, 6)
            ]
            for ri, ly in sample_rings:
                n_ang = 1 if ri == 0.0 else 24
                for ai in range(n_ang):
                    th = 2.0 * math.pi * ai / n_ang
                    gp = (m_hole @ np.array([ri * math.cos(th), ly, ri * math.sin(th), 1.0]))[:3]
                    gp[1] = max(gp[1], 0.0038)
                    occ_vert += int(_ray_hits_mesh(gp, dir_vert, v0, v1, v2))
                    occ_53 += int(_ray_hits_mesh(gp, dir_53, v0, v1, v2))
            self.assertEqual(occ_vert, 0, f"{name}: mound occludes {occ_vert} vertical pit rays")
            self.assertEqual(occ_53, 0, f"{name}: mound occludes {occ_53} 53-deg oblique pit rays")

            # Verify closed (0 deg) and open (146..156 deg) bottlecap stay strictly above ground y=0.
            cap_parts = sc.nodes[hinge_node]
            self.assertGreater(len(cap_parts), 0, f"{name} missing cap parts on {hinge_node}")
            m_hinge = sc.get_world_matrix(hinge_node)
            cap_v = np.vstack([p.positions for p in cap_parts]).astype(np.float64)
            for deg in (0.0, 146.0, 156.0):
                r_open = _rotation_matrix_xyz(0.0, 0.0, math.radians(deg))
                loc = cap_v @ r_open.T
                w_pts = (np.hstack([loc, np.ones((len(loc), 1))]) @ m_hinge.T)[:, :3]
                self.assertGreaterEqual(float(w_pts[:, 1].min()), 0.0, f"{name} cap dips below y=0 at {deg} deg")

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_weather_gear_nodes_rigging_normals_materials_and_ao_isolation(self):
        """All 6 ants export valid rigged weather_winter_* & weather_rain_* outfits in LOD0/LOD1 with AO isolation."""
        import copy
        from tools.ant_models.build_all import ANT_CLASSES, build_scene_for
        from tools.ant_models.gltf_writer import parse_glb, scene_to_glb_bytes, validate_glb
        from tools.ant_models.materials import TEAM_SLOT_FIXED, TEAM_SLOT_PRIMARY

        expected_mat_slots = {
            "winter_jacket_team": TEAM_SLOT_FIXED,
            "winter_jacket_accent": TEAM_SLOT_FIXED,
            "winter_jacket_fur": TEAM_SLOT_FIXED,
            "rain_poncho_team": TEAM_SLOT_FIXED,
            "rain_poncho_trim": TEAM_SLOT_FIXED,
            "weather_team_patch": TEAM_SLOT_PRIMARY,
        }
        head_hood_classes = {"worker", "bomber", "thief", "combat"}
        winter_head_hood_classes = {"worker", "bomber", "thief", "swimmer"}

        for lod_name in ("lod0", "lod1"):
            for cls_name in ANT_CLASSES:
                sc = build_scene_for(cls_name, bake_ao=True, lod=lod_name)
                # Verify required weather nodes & exact rig parenting with identity local transform.
                req_parents = {
                    "weather_winter_body": "body",
                    "weather_winter_arm_l": "arm_left",
                    "weather_winter_arm_r": "arm_right",
                    "weather_rain_body": "body",
                }
                if cls_name in winter_head_hood_classes:
                    req_parents["weather_winter_head"] = "head"
                else:
                    self.assertNotIn("weather_winter_head", sc.nodes, f"{cls_name} should keep head unobstructed in Snow")
                if cls_name in head_hood_classes:
                    req_parents["weather_rain_head"] = "head"
                else:
                    self.assertNotIn("weather_rain_head", sc.nodes, f"{cls_name} should use folded collar hood, not head hood")
                    rain_names = {p.name for p in sc.get_node("weather_rain_body")}
                    self.assertIn("rain_folded_hood", rain_names, f"{cls_name} {lod_name} missing folded rain hood")

                for w_node, exp_parent in req_parents.items():
                    parts = sc.get_node(w_node)
                    self.assertGreater(len(parts), 0, f"{cls_name} {lod_name} missing {w_node}")
                    self.assertEqual(sc.get_node_parent(w_node), exp_parent, f"{cls_name} {lod_name} {w_node} wrong parent")
                    xf = sc.get_node_transform(w_node)
                    if xf is not None:
                        self.assertEqual(xf.translation, (0.0, 0.0, 0.0))
                        self.assertEqual(xf.rotation, (0.0, 0.0, 0.0, 1.0))
                        self.assertEqual(xf.scale, (1.0, 1.0, 1.0))

                    for p in parts:
                        self.assertGreater(p.triangle_count(), 0, f"{cls_name} {lod_name} {p.name} empty")
                        self.assertTrue(np.all(np.isfinite(p.positions)), p.name)
                        self.assertTrue(np.all(np.isfinite(p.normals)), p.name)
                        n_lens = np.linalg.norm(p.normals.astype(np.float64), axis=1)
                        self.assertTrue(np.allclose(n_lens, 1.0, atol=1e-4), f"{cls_name} {lod_name} {p.name} non-unit normals")
                        idx = p.indices.reshape(-1, 3)
                        self.assertTrue(np.all(idx[:, 0] != idx[:, 1]) and np.all(idx[:, 1] != idx[:, 2]) and np.all(idx[:, 0] != idx[:, 2]))
                        pos64 = p.positions.astype(np.float64)
                        face_n = np.cross(pos64[idx[:, 1]] - pos64[idx[:, 0]], pos64[idx[:, 2]] - pos64[idx[:, 0]])
                        area = np.linalg.norm(face_n, axis=1)
                        non_degen = area > 1e-10
                        self.assertTrue(np.any(non_degen), f"{cls_name} {lod_name} {p.name} all degenerate tris")
                        avg_vn = (p.normals[idx[:, 0]] + p.normals[idx[:, 1]] + p.normals[idx[:, 2]]) / 3.0
                        dots = np.sum(face_n[non_degen] * avg_vn[non_degen], axis=1)
                        self.assertGreater(float(np.mean(dots > 0.0)), 0.92, f"{cls_name} {lod_name} {p.name} inverted normals")

                # Verify both Snow and Rain weather outfits include team-colored emblem/accent geometry (`weather_team_patch`).
                winter_mats = {p.material for n in req_parents if n.startswith("weather_winter_") for p in sc.get_node(n)}
                rain_mats = {p.material for n in req_parents if n.startswith("weather_rain_") for p in sc.get_node(n)}
                self.assertIn("weather_team_patch", winter_mats, f"{cls_name} {lod_name} missing winter weather_team_patch")
                self.assertIn("weather_team_patch", rain_mats, f"{cls_name} {lod_name} missing rain weather_team_patch")
                if "weather_winter_head" in req_parents:
                    self.assertIn("weather_team_patch", {p.material for p in sc.get_node("weather_winter_head")})
                if "weather_rain_head" in req_parents:
                    self.assertIn("weather_team_patch", {p.material for p in sc.get_node("weather_rain_head")})

                # Verify GLB serialization, <= 32 materials, and exact team_slot extras on all 6 weather materials.
                glb = scene_to_glb_bytes(sc, embed_textures=False, tag_team_slot=True, snap_float_precision=True)
                validate_glb(glb)
                doc, _ = parse_glb(glb)
                mats = {m["name"]: m for m in doc.get("materials", [])}
                self.assertLessEqual(len(mats), 32, f"{cls_name} {lod_name} exceeds 32 materials")
                for mname, exp_slot in expected_mat_slots.items():
                    self.assertIn(mname, mats, f"{cls_name} {lod_name} missing weather material {mname}")
                    self.assertEqual(mats[mname]["extras"]["team_slot"], exp_slot, f"{cls_name} {lod_name} {mname} team_slot")

        # Verify AO isolation: stripping weather nodes produces identical baked AO on Day-mode base anatomy!
        sc_with = build_scene_for("worker", bake_ao=False, lod="lod0")
        sc_bare = copy.deepcopy(sc_with)
        for k in list(sc_bare.nodes.keys()):
            if k.startswith(("weather_winter_", "weather_rain_")):
                sc_bare.nodes[k] = []
        mesh_core.bake_scene_ao(sc_with)
        mesh_core.bake_scene_ao(sc_bare)
        for pname in ("thorax_core", "cranium"):
            c_with = next(p for p in sc_with.all_parts() if p.name == pname).colors
            c_bare = next(p for p in sc_bare.all_parts() if p.name == pname).colors
            self.assertTrue(np.allclose(c_with, c_bare, atol=1e-5), f"weather gear altered Day-mode AO on {pname}")

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_flower_canopies_stratified_zero_petal_collisions(self):
        """All 9 flowers sit above ground power-ups & ants with zero 3D blossom AABB collisions on MEDIUM/GAUNTLET/ISLANDS."""
        repo_root = Path(REPO)
        tools_dir = str(repo_root / "tools")
        if tools_dir not in sys.path:
            sys.path.insert(0, tools_dir)
        import repair_maps as rm
        from tools.ant_models import build_game_pack as bgp
        from tools.ant_models.gltf_writer import parse_glb, scene_to_glb_bytes, validate_glb
        from tools.ant_models.map_items import SPECS_BY_ID, resolve_builder
        from tools.ant_models.mesh_core import lod_profile

        flower_names = ("flower3a", "flower3b", "flower1a", "flower3c", "flower1b", "flower2a", "flower2b", "flower1", "dflower1")
        specs = [SPECS_BY_ID[n] for n in flower_names]
        tex_reg, glbs, sizes, projs = {}, {}, {}, {}
        with lod_profile("item_game"):
            for sp in specs:
                glb = scene_to_glb_bytes(resolve_builder(sp)(), embed_textures=False, texture_registry=tex_reg, tag_team_slot=True, snap_float_precision=True)
                info = validate_glb(glb, texture_registry=tex_reg)
                glbs[sp.id], sizes[sp.id], projs[sp.id] = glb, [float(v) for v in info["dimensions"]], bgp._glb_projected_bounds(glb, k_lift=bgp.K_LIFT)
        t4, sdims = bgp._load_metadata_entries(repo_root)
        metrics = bgp.compute_item_metrics(t4, specs, sizes, sprites_dir=None, sprite_dims=sdims, k_lift=bgp.K_LIFT, item_proj=projs)["items"]
        local_bounds = {}
        for name in flower_names:
            doc, bdat = parse_glb(glbs[name])
            nodes, parents = doc["nodes"], {}
            for ni, nd in enumerate(nodes):
                for ch in nd.get("children", []): parents[ch] = ni
            def _wm(ni):
                nd, m = nodes[ni], np.eye(4)
                if "matrix" in nd: m = np.array(nd["matrix"], dtype=np.float64).reshape(4, 4).T
                else:
                    qx, qy, qz, qw = nd.get("rotation", [0, 0, 0, 1])
                    R = np.array([[1-2*(qy*qy+qz*qz), 2*(qx*qy-qz*qw), 2*(qx*qz+qy*qw)], [2*(qx*qy+qz*qw), 1-2*(qx*qx+qz*qz), 2*(qy*qz-qx*qw)], [2*(qx*qz-qy*qw), 2*(qy*qz+qx*qw), 1-2*(qx*qx+qy*qy)]])
                    m[:3, :3], m[:3, 3] = R * np.array(nd.get("scale", [1, 1, 1]))[None, :], nd.get("translation", [0, 0, 0])
                return _wm(parents[ni]) @ m if ni in parents else m
            all_p, pet_p = [], []
            for ni, nd in enumerate(nodes):
                if "mesh" not in nd: continue
                wm = _wm(ni)
                for prm in doc["meshes"][nd["mesh"]]["primitives"]:
                    acc = doc["accessors"][prm["attributes"]["POSITION"]]
                    bv = doc["bufferViews"][acc["bufferView"]]
                    arr = np.frombuffer(bdat, dtype=np.float32, count=acc["count"] * 3, offset=bv.get("byteOffset", 0) + acc.get("byteOffset", 0)).reshape(-1, 3)
                    wp = arr.astype(np.float64) @ wm[:3, :3].T + wm[:3, 3]
                    all_p.append(wp)
                    mn = doc["materials"][prm["material"]]["name"] if "material" in prm else ""
                    if any(k in mn for k in ("petal", "pollen", "groucho", "dark_stitch", "tongue", "eye_")): pet_p.append(wp)
            min_y, pet = float(np.vstack(all_p)[:, 1].min()), np.vstack(pet_p)
            local_bounds[name] = (pet.min(0), pet.max(0), min_y)
            self.assertGreater((pet[:, 1].min() - min_y) * metrics[name]["scale"], 1.40, f"{name} canopy sits too low for ants/powerups")
        for lvl_name in ("MEDIUM.LVL", "GAUNTLET.LVL", "ISLANDS.LVL"):
            d = (repo_root / "Original-Ants" / "Maps" / lvl_name).read_bytes()
            lay = rm.layout(d)
            placed = []
            for i in range(lay.b1_count):
                b = lay.b1 + 2 + 6 * i
                tid, rr, cc = rm.u16(d, b), rm.u16(d, b + 2), rm.u16(d, b + 4)
                nm = lay.names[tid].lower() if tid < len(lay.names) else ""
                if nm in local_bounds:
                    pmin, pmax, min_y = local_bounds[nm]
                    it = metrics[nm]
                    sc = it["scale"] * (0.985 + 0.012 * ((cc * 3 + rr * 5) & 3))
                    off = np.array([cc + it["ox"], -min_y * sc, rr + it["oz"]])
                    placed.append((cc, rr, nm, pmin * sc + off, pmax * sc + off))
            for i in range(len(placed)):
                for j in range(i + 1, len(placed)):
                    c1, r1, n1, mn1, mx1 = placed[i]
                    c2, r2, n2, mn2, mx2 = placed[j]
                    if np.all(np.minimum(mx1, mx2) > np.maximum(mn1, mn2)):
                        self.fail(f"{lvl_name}: blossom AABB overlap between ({c1},{r1}) {n1} and ({c2},{r2}) {n2}")

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_combat_belt_waddle_fire_extinguisher_and_swimmer_1998_water_polish(self):
        """Regression guard for Combat rear belt & waddle, Fire 1.6x extinguisher, and Swimmer dive/swim/dig polish."""
        from tools.ant_models import shared_clips_loco
        from tools.ant_models.ability_clips_swimmer import _quat_to_mat3, _sample_ch
        from tools.ant_models.ant_combat import build_combat
        from tools.ant_models.ant_fire import build_fire
        from tools.ant_models.ant_swimmer import build_swimmer

        # 1. Combat Ant rear belt & buckle sit snugly against dorsal_carapace across LOD0/LOD1 (zero 10cm back gap).
        for lod_name in ("lod0", "lod1"):
            combat = build_combat(lod=lod_name)
            wp = combat.world_parts()
            cara = next(p for p in wp if p.name == "dorsal_carapace")
            tv = cara.positions.astype(np.float64)
            tn = cara.normals.astype(np.float64)
            bkl = next(p for p in wp if p.name == "buckle_frame_back").positions.astype(np.float64)
            d2 = np.sum((bkl[:, None, :] - tv[None, :, :]) ** 2, axis=2)
            idx = np.argmin(d2, axis=1)
            sd_bkl = np.einsum("ij,ij->i", bkl - tv[idx], tn[idx])
            self.assertGreater(float(sd_bkl.min()), 0.0, f"combat {lod_name} buckle_frame_back clips carapace")
            self.assertLess(float(sd_bkl.min()), 0.065, f"combat {lod_name} buckle_frame_back floats too far off back")

        # 2. Combat Ant Walk keeps exact stride_z=0.180 & duty=0.56 (no-slip lock) with damped waddle.
        c_cfg = shared_clips_loco._WALK_GAIT_CFG["combat"]
        self.assertAlmostEqual(c_cfg[0], 0.180, places=6)
        self.assertAlmostEqual(c_cfg[10], 0.56, places=6)
        self.assertLessEqual(c_cfg[2], 0.033)
        self.assertLessEqual(c_cfg[3], 0.008)
        self.assertLessEqual(c_cfg[5], 0.100)
        self.assertLessEqual(c_cfg[6], 0.025)
        self.assertLessEqual(c_cfg[11], 0.13)

        # 3. Fire Ant extinguisher is scaled ~1.6x across all 3 LODs with clip-free hand grip during Extinguish.
        for lod_name in ("showcase", "lod0", "lod1"):
            fire = build_fire(lod=lod_name)
            ext_pts = np.vstack([p.positions for p in fire.nodes["fire_extinguisher"]])
            self.assertGreaterEqual(float(ext_pts[:, 0].max() - ext_pts[:, 0].min()), 0.160, f"fire {lod_name} ext radius")
            self.assertGreaterEqual(float(ext_pts[:, 2].max() - ext_pts[:, 2].min()), 0.510, f"fire {lod_name} ext length")
        fire_lod0 = build_fire(lod="lod0")
        ex_clip = next(c for c in fire_lod0.animations if c.name == "Extinguish")
        ex_by = {(ch.target_node, ch.path): ch for ch in ex_clip.channels}

        def _fmat(node_n, k_idx):
            xf = fire_lod0.get_node_transform(node_n)
            tr = ex_by[(node_n, "translation")].values[k_idx] if (node_n, "translation") in ex_by else (xf.translation if xf else (0, 0, 0))
            rt = ex_by[(node_n, "rotation")].values[k_idx] if (node_n, "rotation") in ex_by else (xf.rotation if xf else (0, 0, 0, 1))
            sc_v = ex_by[(node_n, "scale")].values[k_idx] if (node_n, "scale") in ex_by else (xf.scale if xf else (1, 1, 1))
            m = np.eye(4)
            m[:3, :3] = shared_clips_loco._quat_rot_mat(rt) * np.asarray(sc_v)[None, :]
            m[:3, 3] = tr
            par = fire_lod0.get_node_parent(node_n)
            return _fmat(par, k_idx) @ m if par else m

        for k_idx in (3, 4, 5, 6):
            m_ext_inv = np.linalg.inv(_fmat("fire_extinguisher", k_idx))
            for fnode in ("forearm_left", "forearm_right"):
                m_f = _fmat(fnode, k_idx)
                cl = np.vstack([p.positions for p in fire_lod0.nodes[fnode] if "hand_claw" in p.name])
                cl_ext = ((cl @ m_f[:3, :3].T) + m_f[:3, 3]) @ m_ext_inv[:3, :3].T + m_ext_inv[:3, 3]
                self.assertGreaterEqual(float(np.hypot(cl_ext[:, 0], cl_ext[:, 1]).min()), 0.084, f"fire {fnode} clips ext at k={k_idx}")

        # 4. Swimmer Ant Dive, Swim, IdleWater, ShovelWater, and Build-vs-Remove geometry verification.
        sw = build_swimmer(lod="lod0")
        ant_scale = 1.40 * 0.960
        dive_clip = next(c for c in sw.animations if c.name == "Dive")
        self.assertEqual([ch for ch in dive_clip.channels if ch.target_node == "root" and ch.path == "scale"], [])
        self.assertEqual([ch for ch in dive_clip.channels if ch.target_node == "swimmer_splash_ring"], [])
        swim_clip = next(c for c in sw.animations if c.name == "Swim")
        dive_r_end = next(ch for ch in dive_clip.channels if ch.target_node == "root" and ch.path == "rotation").values[-1]
        swim_r_0 = next(ch for ch in swim_clip.channels if ch.target_node == "root" and ch.path == "rotation").values[0]
        self.assertGreater(abs(sum(a * b for a, b in zip(dive_r_end, swim_r_0))), 0.999)

        def _sw_node_wy(clip_name, t_val, depth_frac, node_n):
            cl = next(c for c in sw.animations if c.name == clip_name)
            ch_by = {}
            for ch in cl.channels:
                ch_by.setdefault(ch.target_node, {})[ch.path] = ch

            def _wm(n):
                xf = sw.get_node_transform(n)
                tr = xf.translation if xf else (0, 0, 0)
                rt = xf.rotation if xf else (0, 0, 0, 1)
                sc_v = xf.scale if xf else (1, 1, 1)
                if n in ch_by:
                    cm = ch_by[n]
                    if "translation" in cm:
                        tr = _sample_ch(cm["translation"], t_val)
                    if "rotation" in cm:
                        rt = _sample_ch(cm["rotation"], t_val)
                    if "scale" in cm:
                        sc_v = _sample_ch(cm["scale"], t_val)
                m = np.eye(4)
                m[:3, :3] = _quat_to_mat3(rt) * np.asarray(sc_v)[None, :]
                m[:3, 3] = tr
                par = sw.get_node_parent(n)
                return _wm(par) @ m if par else m

            m = _wm(node_n)
            pts = np.vstack([p.positions for p in sw.nodes[node_n]])
            return float((pts @ m[1, :3] + m[1, 3]).max() * ant_scale + depth_frac * ant_scale)

        # Underwater Swim (-0.98) & IdleWater hover (-0.92): ONLY yellow snorkel protrudes; IdleWater peek (-0.68) shows head.
        for t_val in (0.0, 0.12, 0.24, 0.36):
            self.assertGreater(_sw_node_wy("Swim", t_val, -0.98, "snorkel"), 0.05)
            for sub_n in ("head", "scuba_mask", "antenna_left", "antenna_right", "body"):
                self.assertLess(_sw_node_wy("Swim", t_val, -0.98, sub_n), -0.02, f"Swim {sub_n} pokes out at t={t_val}")
        self.assertGreater(_sw_node_wy("IdleWater", 1.20, -0.92, "snorkel"), 0.04)
        self.assertLess(_sw_node_wy("IdleWater", 1.20, -0.92, "antenna_left"), -0.02)
        self.assertGreater(_sw_node_wy("IdleWater", 3.60, -0.68, "head"), 0.20)

        # Underwater bridge build/remove (-0.98): head/snorkel/antennae stay underwater while ONLY yellow shovel rises +0.30..+0.55.
        for cname, peak_t in (("ShovelWater", 0.18), ("BridgeDemolishWater", 0.19)):
            sh_y = _sw_node_wy(cname, peak_t, -0.98, "shovel")
            self.assertTrue(0.30 <= sh_y <= 0.58, f"{cname} shovel peak {sh_y:.3f} outside [+0.30, +0.58]")
            for sub_n in ("head", "scuba_mask", "snorkel", "antenna_left", "body"):
                self.assertLess(_sw_node_wy(cname, peak_t, -0.98, sub_n), 0.0, f"{cname} {sub_n} above water")

        # Build throws forward (+Z) while Remove scoops backward (-Z).
        sh_toss = next(ch for ch in next(c for c in sw.animations if c.name == "Shovel").channels if ch.target_node == "swimmer_dirt_toss" and ch.path == "translation").values
        dm_toss = next(ch for ch in next(c for c in sw.animations if c.name == "BridgeDemolishLand").channels if ch.target_node == "swimmer_dirt_toss" and ch.path == "translation").values
        self.assertGreater(sh_toss[6][2], sh_toss[2][2] + 0.50)
        self.assertLess(dm_toss[6][2], dm_toss[2][2] - 0.80)

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_studio_r911_powerup_pickups_and_flower_droppers(self):
        """All 5 sculpted Tactical Atelier power-up pickups (62..66) and 5 flower droppers build cleanly (Issues #214, #470)."""
        from tools.ant_models.build_game_pack import _load_metadata_entries, _repo_root, compute_item_metrics
        from tools.ant_models.gltf_writer import scene_to_glb_bytes, validate_glb
        from tools.ant_models.map_items import MAP_ITEM_SPECS, SPECS_BY_ID, resolve_builder
        from tools.ant_models.mesh_core import lod_profile
        from tools.ant_models.sculpted_powerups import ATELIER_MATERIAL_NAMES, ATELIER_TEXTURE_FAMILIES, SCULPTED_POWERUP_METRICS

        expected_atelier_mats = {
            "pu_comb": {"brushed_brass", "flap", "leather_goggle", "pouch", "saddle_stitch", "webbing"},
            "pu_thief": {"cloth_bandana", "pouch", "saddle_stitch", "webbing"},
            "pu_bomb": {"brushed_brass", "crimson_A", "dive_rubber_dark", "explosive_core", "gear_brass_goggles", "goggle_lens_glass", "leather_goggle", "saddle_stitch", "unlit_hemp_fuse"},
            "pu_swim": {"brushed_brass", "dive_mask_glass", "dive_rubber_dark", "dive_yellow_silicone"},
            "pu_mason": {"crimson_A", "helmet_lacquer", "helmet_lining", "leather_sweatband"},
        }
        all_used_mats, pu_sizes = set(), {}

        for lod_name in ("showcase", "item_game"):
            tex_reg = {}
            with lod_profile(lod_name):
                for pid, req_mats in expected_atelier_mats.items():
                    sc = resolve_builder(SPECS_BY_ID[pid])()
                    self.assertIn(pid, sc.nodes, f"{pid} missing root node")
                    glb = scene_to_glb_bytes(sc, embed_textures=False, texture_registry=tex_reg, tag_team_slot=True, snap_float_precision=False)
                    info = validate_glb(glb, texture_registry=tex_reg)
                    expected_y = 0.018 if pid == "pu_comb" else 0.0
                    self.assertAlmostEqual(info["bbox_min"][1], expected_y, places=5, msg=f"{pid} {lod_name}")
                    self.assertGreaterEqual(max(info["dimensions"][0], info["dimensions"][2]), 0.78, f"{pid} {lod_name} span")
                    self.assertGreaterEqual(info["triangles"], 5900, f"{pid} {lod_name} sculpted triangle count")
                    if pid == "pu_comb":
                        # The Y spin preserves the lowest point of the tilted straps.
                        # The flipped lower pouches extend past the original side bounds.
                        np.testing.assert_allclose(info["bbox_min"], [-0.44706, 0.018, -0.53004], atol=1e-4)
                        np.testing.assert_allclose(info["bbox_max"], [0.44706, 0.80668, 0.24141], atol=1e-4)
                        self.assertEqual(info["triangles"], 9180 + 4848)
                        self.assertLessEqual(info["vertices"], 17000)
                        points = np.vstack([p.positions for p in sc.all_parts()])
                        self.assertEqual(len(np.unique(points, axis=0)), 7571)
                        for part in sc.all_parts():
                            uv = part.uvs[part.indices.reshape(-1, 3)]
                            self.assertTrue(np.all((uv > 0) & (uv < 1)))
                            areas = np.linalg.det(uv[:, 1:] - uv[:, :1])
                            self.assertGreater(float(np.min(np.abs(areas))), 1e-10)
                        raw = (_repo_root() / "tools/ant_models/sculpted/pu_comb.glb").read_bytes()
                        self.assertLessEqual(len(raw), 1_250_000)
                        doc, _ = gltf_writer.parse_glb(raw)
                        half = math.radians(62) / 2
                        np.testing.assert_allclose(doc["nodes"][0]["rotation"], [math.sin(half), 0, 0, math.cos(half)])
                        self.assertEqual(
                            [sum(doc["accessors"][p["indices"]]["count"] for p in mesh["primitives"]) // 3
                             for mesh in doc["meshes"]],
                            [9180, 4848],
                        )
                        standalone = validate_glb(raw)
                        self.assertEqual(standalone["images"], 3)
                        self.assertFalse(standalone["external_image_uris"])
                    pu_sizes[pid] = list(info["dimensions"])
                    used = set(info["materials"])
                    if pid == "pu_comb":
                        self.assertTrue(all(name.startswith("combat_") for name in used))
                        used = {name.removeprefix("combat_") for name in used}
                        for suffix in ("baseColor", "normal", "metallicRoughness"):
                            self.assertIn(f"combat_belt_{suffix}.png", tex_reg)
                    all_used_mats |= used
                    self.assertEqual(used, req_mats, f"{pid} {lod_name} material set mismatch")
                    for p in sc.all_parts():
                        self.assertTrue(np.allclose(np.linalg.norm(p.normals.astype(np.float64), axis=1), 1.0, atol=1e-3))
                        idx = p.indices.reshape(-1, 3)
                        p64 = p.positions.astype(np.float64)
                        fn = np.cross(p64[idx[:, 1]] - p64[idx[:, 0]], p64[idx[:, 2]] - p64[idx[:, 0]])
                        nd = np.linalg.norm(fn, axis=1) > 1e-10
                        if np.any(nd):
                            vn = (p.normals[idx[:, 0]] + p.normals[idx[:, 1]] + p.normals[idx[:, 2]]) / 3.0
                            self.assertGreater(float(np.mean(np.sum(fn[nd] * vn[nd], axis=1) > 0.0)), 0.99, f"{pid} {p.name} winding")

                for fam in ATELIER_TEXTURE_FAMILIES:
                    for suffix in ("baseColor", "normal", "metallicRoughness"):
                        self.assertIn(f"{fam}_{suffix}.png", tex_reg, f"missing {fam}_{suffix}.png")

                if lod_name == "item_game":
                    for fd_id in ("FD_COMB", "FD_THIEF", "FD_BOMB", "FD_SWIM", "FD_FIRE"):
                        sc_fd = resolve_builder(SPECS_BY_ID[fd_id])()
                        glb_fd = scene_to_glb_bytes(sc_fd, embed_textures=False, texture_registry=tex_reg, tag_team_slot=True, snap_float_precision=False)
                        info_fd = validate_glb(glb_fd, texture_registry=tex_reg)
                        self.assertGreater(info_fd["triangles"], 6000, f"{fd_id} missing sculpted power-up geometry")
                        self.assertIn("Idle", info_fd["animations"])

        for mat_name in ATELIER_MATERIAL_NAMES:
            self.assertIn(mat_name, all_used_mats)
            self.assertNotIn(mat_name, materials.MATERIAL_ORDER)

        t4_entries, sprite_dims = _load_metadata_entries(_repo_root())
        pu_specs = [s for s in MAP_ITEM_SPECS if s.id.lower() in SCULPTED_POWERUP_METRICS]
        metrics_doc = compute_item_metrics(t4_entries, pu_specs, pu_sizes, sprite_dims=sprite_dims)
        for pid, (exp_scale, exp_ox, exp_oz) in SCULPTED_POWERUP_METRICS.items():
            m = metrics_doc["items"][pid]
            self.assertEqual((m["scale"], m["ox"], m["oz"]), (exp_scale, exp_ox, exp_oz))


if __name__ == "__main__":
    unittest.main()
