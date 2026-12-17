#!/usr/bin/env python3
"""Regression checks for full-size 3D anthill Enter dive and backwards Hatch emergence (#250)."""
from __future__ import annotations

import math
import os
import sys
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)

try:
    import numpy as np  # noqa: E402

    HAS_NUMPY = True
except ImportError:
    np = None  # type: ignore
    HAS_NUMPY = False


class AnthillBurrowClips(unittest.TestCase):
    """Full-scale headfirst Enter dive, backwards Hatch climb, and sculpted mound clearance."""

    @unittest.skipUnless(HAS_NUMPY, "numpy is needed")
    def test_full_size_burrow_clearance(self):
        from tools.ant_models import build_all, shared_clips_loco as loco
        from tools.ant_models.build_lobby_art import _sample_channel
        from tools.ant_models.map_items import items_anthills as hills
        from tools.ant_models.map_items.items_world import build_greenhill

        # Bound all four sculpted outer walls below the lip. Clip the exterior
        # triangles to y <= rim - 0.06. Within each 56-sided lathe sector,
        # projection onto its bisector bounds the whole clipped face from below.
        ceiling = 1.024 - 0.06
        clearance = 0.49
        for build in (build_greenhill, hills.build_redhill, hills.build_blackhill, hills.build_bluehill):
            mound = next(p for p in build().world_parts() if p.name == "hill_mound")
            xyz = (mound.positions - [hills.HILL_CRATER_X, 0, hills.HILL_CRATER_Z]) * 4
            faces = xyz[mound.indices.reshape(-1, 3)]
            # The inner throat ends at radius 0.35, the outer slope starts at 0.45.
            faces = faces[np.hypot(faces[:, :, 0], faces[:, :, 2]).min(axis=1) > 0.40]
            a = faces.reshape(-1, 3)
            b = np.roll(faces, 1, axis=1).reshape(-1, 3)
            crossing = (a[:, 1] >= ceiling) & (b[:, 1] < ceiling)
            lo, hi = b[crossing], a[crossing]
            t = (ceiling - lo[:, 1]) / (hi[:, 1] - lo[:, 1])
            points = np.vstack((a[a[:, 1] < ceiling], lo + (hi - lo) * t[:, None]))
            self.assertGreater(np.hypot(points[:, 0], points[:, 2]).min() * math.cos(math.pi / 56), clearance)

        scales = dict(worker=1.015, combat=0.945, thief=0.985, bomber=0.985, swimmer=0.960, fire=0.960)
        for cls in build_all.ANT_CLASSES:
            scene = build_all.build_scene_for(cls, lod="lod0")
            verts = loco._visible_node_verts(scene)
            legs = loco._leg_infos(scene, verts)
            for clip in (c for c in scene.animations if c.name in ("Enter", "Hatch")):
                hatch = clip.name == "Hatch"
                body = next(c for c in clip.channels if c.target_node == "upper_body" and c.path == "translation")
                duration = body.times[-1]
                self.assertFalse(any(c.target_node == "upper_body" and c.path == "scale" for c in clip.channels))
                # Test authored keys and the exact 30 Hz bake grid (float32 duration).
                intervals = math.ceil(float(np.float32(duration)) * 30)
                headfirst = (0.08, 0.48) if hatch else (0.22, 0.42)
                hidden = (0.0, 0.04) if hatch else (0.43, 0.57)

                def depth(u):
                    t = u / 0.28 if hatch else (min(u, 1 - u) - 0.24) / 0.22
                    t = min(1, max(0, t))
                    smooth = t * t * (3 - 2 * t)
                    return 1 - smooth if hatch else smooth

                for grid in (body.times, np.linspace(0, duration, intervals + 1)):
                    previous = None
                    last_u = 0.0
                    for time in grid:
                        u = time / duration
                        label = f"{cls} {clip.name} u={u:.5f}"
                        ov = {}
                        for ch in clip.channels:
                            ov.setdefault(ch.target_node, {})[ch.path] = _sample_channel(ch, time)
                        world = loco._pose_matrices(scene, ov, verts)
                        points = np.vstack([v @ world[n][:3, :3].T + world[n][:3, 3] for n, v in verts.items()])
                        head = world["head_group"][1, 3]
                        gaster = world["gaster_group"][1, 3]
                        if headfirst[0] <= u <= headfirst[1]:
                            self.assertLess(head, gaster, label)
                        if hidden[0] <= u <= hidden[1]:
                            self.assertLess(points[:, 1].max(), -0.10, label)
                        if u == 1 or (not hatch and u == 0):
                            self.assertGreater(head, gaster, label)
                            self.assertAlmostEqual(points[:, 1].min(), 0.0, places=5, msg=label)
                            for node, *_ in legs:
                                soles = verts[node] @ world[node][1, :3] + world[node][1, 3]
                                self.assertAlmostEqual(soles.min(), 0.0, places=5, msg=label)
                        for node, _, _, _, hip, attached, *_ in legs:
                            delta = world[node] @ np.append(hip, 1) - world["upper_body"] @ np.append(attached, 1)
                            self.assertLess(np.linalg.norm(delta), 1e-7, label)

                        # The renderer linearly blends world matrices between rows.
                        # Bound both ends of every segment that could enter the wall
                        # band at ANY seating depth (hill_y in [0.924, 1.044]).
                        # A disk is convex and yaw preserves radius, so this covers
                        # every intermediate time and all eight k*pi/4 headings.
                        points *= 1.40 * scales[cls]
                        if previous is not None:
                            floor = 1.044 - 0.12 * max(depth(last_u), depth(u))
                            below = np.minimum(previous[:, 1], points[:, 1]) + floor < ceiling
                            above = np.maximum(previous[:, 1], points[:, 1]) + 1.044 > 0
                            for end in (previous, points):
                                sub = end[below & above]
                                self.assertLess(np.hypot(sub[:, 0], sub[:, 2]).max(initial=0), clearance, label)
                        previous, last_u = points, u


if __name__ == "__main__":
    unittest.main()
