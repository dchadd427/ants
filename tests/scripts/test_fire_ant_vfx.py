"""Geometry and animation contracts for the Fire Ant's two ability clips."""
import math
import os
import sys
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)

try:
    import numpy as np
except ImportError:
    np = None


def pose(scene, clip_name, index):
    from tools.ant_models.mesh_core import NodeTransform

    clip = next(c for c in scene.animations if c.name == clip_name)
    tracks = {(c.target_node, c.path): c for c in clip.channels}
    time = tracks["upper_body", "rotation"].times[index]

    def world(node):
        rest = scene.get_node_transform(node) or NodeTransform()
        values = {}
        for path in ("translation", "rotation", "scale"):
            channel = tracks.get((node, path))
            values[path] = (channel.values[channel.times.index(time)] if channel
                            else getattr(rest, path))
        local = NodeTransform(**values).to_matrix()
        parent = scene.get_node_parent(node)
        return world(parent) @ local if parent else local

    return world


def transform(matrix, points):
    return points @ matrix[:3, :3].T + matrix[:3, 3]


@unittest.skipUnless(np is not None, "requires NumPy")
class FireAbilityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from tools.ant_models.ant_fire import build_fire

        cls.scenes = {lod: build_fire(lod=lod) for lod in ("showcase", "lod0", "lod1")}

    def test_start_fire_optics(self):
        for lod, scene in self.scenes.items():
            with self.subTest(lod=lod):
                clip = next(c for c in scene.animations if c.name == "StartFire")
                times = next(c.times for c in clip.channels if c.target_node == "upper_body")
                self.assertEqual(max(c.times[-1] for c in clip.channels), 1.76)
                parts = {p.name: p for p in scene.nodes["fire_sunbeam"]}
                self.assertEqual(parts["sunbeam_cone"].material, "glass_clear")
                self.assertEqual({p.material for p in parts.values()}, {"glass_clear", "eye_catchlight"})
                for name in ("core", "rim_glint", "pinpoint"):
                    self.assertEqual(parts["sunbeam_" + name].material, "eye_catchlight")
                rim = next(p for p in scene.nodes["fire_mag_glass"] if p.name.endswith("rim_outer"))
                for index in range(len(times)):
                    world = pose(scene, clip.name, index)
                    held = world("fire_mag_glass")
                    belt = world("fire_belt_mag_glass")
                    self.assertNotEqual(np.linalg.norm(held[:3, 0]) > 0.001,
                                        np.linalg.norm(belt[:3, 0]) > 0.001)
                    self.assertGreater(transform(held, rim.positions)[:, 1].min(), 0)
                for time in (0.48, 0.92, 1.28):
                    world = pose(scene, clip.name, times.index(time))
                    self.assertGreater(world("upper_body")[2, 1], 0.25)
                    pts = transform(world("fire_mag_glass"), rim.positions)
                    center = pts.mean(axis=0)
                    # This measured center is also used by emit_fire_preignition.
                    np.testing.assert_allclose(center, (0.012, 0.414093, 0.648), atol=1e-5)
                    normal = np.linalg.svd(pts - center, full_matrices=False)[2][-1]
                    angle = math.degrees(math.acos(abs(normal[1])))
                    self.assertTrue(36 <= angle <= 42, angle)
                    beam = world("fire_sunbeam")
                    cone = transform(beam, parts["sunbeam_cone"].positions)
                    np.testing.assert_allclose(cone[0], (0.012, 0.002, 0.648), atol=1e-6)
                    np.testing.assert_allclose(cone[1:].mean(axis=0), center, atol=1e-6)
                    np.testing.assert_allclose((cone[1:] - center) @ normal, 0, atol=1e-6)
                    np.testing.assert_allclose(np.linalg.norm(cone[1:] - center, axis=1), 0.177, atol=1e-6)
                    ray = transform(beam, parts["sunbeam_core"].positions)
                    np.testing.assert_allclose([ray[:, 1].min(), ray[:, 1].max()], [0.002, center[1]], atol=1e-6)

    def test_extinguisher_details_and_budgets(self):
        expected = {
            "gear_accent": "tank dome neck gauge_bezel emblem",
            "gear_steel": "valve squeeze_lever carry_handle pin_ring pull_tab upper_ferrule lower_ferrule",
            "eye_white": "dial label diamond",
            "eye_pupil": "needle dial_pin outlet",
            "gear_yellow_plastic": "safe_zone stripe_-1 stripe_1",
            "gear_dark": "header symbol_0 symbol_1 symbol_2 line_0 line_1 line_2 strap hose_clip retainer hose nozzle",
        }
        for lod, scene in self.scenes.items():
            with self.subTest(lod=lod):
                if lod != "showcase":
                    self.assertLessEqual(scene.triangle_count(), {"lod0": 52000, "lod1": 3600}[lod])
                parts = {p.name.removeprefix("ext_"): p for p in scene.nodes["fire_extinguisher"]}
                # Only generic instruction marks and hardware belong on the unbranded prop.
                self.assertEqual(set(parts), {name for group in expected.values() for name in group.split()})
                for material, names in expected.items():
                    for name in names.split():
                        self.assertEqual(parts[name].material, material, name)
                tank = parts["tank"]
                self.assertGreater(tank.colors.min(), 0.45)
                self.assertTrue(np.all(tank.colors[:, 0] > tank.colors[:, 1]))
                span = np.ptp(np.vstack([p.positions for p in parts.values()]), axis=0)
                self.assertGreaterEqual(span[0], 0.160)
                self.assertGreaterEqual(span[2], 0.510)
                self.assertGreater(np.ptp(parts["hose"].positions[:, 2]), 0.26)
                self.assertGreater(np.ptp(parts["hose"].positions[:, 0]), 0.075)
                self.assertGreater(parts["squeeze_lever"].positions[:, 2].max(),
                                   parts["carry_handle"].positions[:, 2].max())
                self.assertGreater(np.linalg.norm(parts["label"].positions[:, :2], axis=1).min(), 0.084)
                nozzle = parts["nozzle"].positions
                self.assertGreater(np.ptp(nozzle[np.isclose(nozzle[:, 1], nozzle[:, 1].min()), 0]),
                                   np.ptp(nozzle[np.isclose(nozzle[:, 1], nozzle[:, 1].max()), 0]))

    def test_grip_and_nozzle_alignment(self):
        for lod, scene in self.scenes.items():
            clip = next(c for c in scene.animations if c.name == "Extinguish")
            self.assertEqual(max(c.times[-1] for c in clip.channels), 1.20)
            outlet = next(p for p in scene.nodes["fire_extinguisher"] if p.name == "ext_outlet")
            tip = np.array([0.144, outlet.positions[:, 1].min(), -0.076])
            for index in range(3, 7):
                with self.subTest(lod=lod, key=index):
                    world = pose(scene, clip.name, index)
                    inverse = np.linalg.inv(world("fire_extinguisher"))
                    foam = inverse @ world("fire_foam")
                    np.testing.assert_allclose(foam[:3, 3], tip, atol=1e-6)
                    np.testing.assert_allclose(foam[:3, 2] / np.linalg.norm(foam[:3, 2]), (0, -1, 0), atol=1e-6)
                    for side in ("left", "right"):
                        node = "forearm_" + side
                        claws = [p.positions for p in scene.nodes[node] if "hand_claw" in p.name]
                        # The distant mesh combines the palm and arm into one part.
                        if lod == "lod1":
                            claws = [p.positions for p in scene.nodes[node]]
                        pts = transform(inverse @ world(node), np.vstack(claws))
                        self.assertGreaterEqual(np.linalg.norm(pts[:, :2], axis=1).min(), 0.084)
                        grip = (0.144, 0, 0) if side == "left" else (-0.12, 0, 0.136)
                        self.assertLess(np.linalg.norm(pts - grip, axis=1).min(), 0.03)
                        if lod != "lod1":
                            self.assertLess(np.linalg.norm(pts.mean(axis=0) - grip), 0.036)
