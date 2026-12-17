"""Realistic 3D sculptors for 1998 Ants rocks and team anthills (Wave 1).

Covers:
- `bigrock2`  (290): Weathered faceted granite boulder with organic green moss & lichen patches
- `GREENHILL` (248): Realistic sculpted earthen Green Team Anthill mound with tunnel entrance,
                     scattered soil pebbles, tangled vines, green party cone & bottle cap
"""
from __future__ import annotations

import math
from typing import List, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

if np is not None:
    try:
        from ..mesh_core import (
            MeshPart,
            SceneBuilder,
            cone,
            curved_tube,
            cylinder,
            ellipsoid,
            lathe,
            sphere,
            superellipsoid,
            torus_arc,
        )
        from .item_materials import gradient_y_tint, register_item_materials, tint_part
        from .items_anthills import (
            HILL_CAP_RAD,
            HILL_CAP_X,
            HILL_CAP_Y,
            HILL_CAP_Z,
            HILL_CRATER_X,
            HILL_CRATER_Z,
            _add_hatch_bottle_cap,
            _add_waving_flag,
            _build_anthill_base,
            _crimped_bottle_cap,
            _ground_anthill_scene,
        )
        from .items_plants import _curved_grass_blade
        from .items_toys import _finalize_item
    except ImportError:
        from map_items.item_materials import gradient_y_tint, register_item_materials, tint_part  # type: ignore
        from map_items.items_anthills import (  # type: ignore
            HILL_CAP_RAD,
            HILL_CAP_X,
            HILL_CAP_Y,
            HILL_CAP_Z,
            HILL_CRATER_X,
            HILL_CRATER_Z,
            _add_hatch_bottle_cap,
            _add_waving_flag,
            _build_anthill_base,
            _crimped_bottle_cap,
            _ground_anthill_scene,
        )
        from map_items.items_plants import _curved_grass_blade  # type: ignore
        from map_items.items_toys import _finalize_item  # type: ignore
        from mesh_core import (  # type: ignore
            MeshPart,
            SceneBuilder,
            cone,
            curved_tube,
            cylinder,
            ellipsoid,
            lathe,
            sphere,
            superellipsoid,
            torus_arc,
        )


def build_bigrock2() -> SceneBuilder:
    """Weathered fractured granite boulder with vivid green velvet moss & rust-orange lichen (`290:bigrock2`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bigrock2")

    # Crisp angular granite fracture planes + natural rough stone crags (authentic boulder geometry!).
    planes = (
        (np.array([+0.68, +0.62, +0.38]), 0.34),
        (np.array([-0.72, +0.58, -0.36]), 0.35),
        (np.array([+0.25, +0.76, -0.60]), 0.32),
        (np.array([-0.38, +0.52, +0.76]), 0.34),
        (np.array([+0.82, +0.22, -0.52]), 0.36),
        (np.array([-0.80, +0.32, +0.50]), 0.36),
    )

    def _fracture_boulder(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        # Shear flat rock cleavage planes cleanly like real weathered granite
        for pn, d_lim in planes:
            pn_u = pn / np.linalg.norm(pn)
            proj = p @ pn_u
            over = np.maximum(0.0, proj - d_lim)
            p -= (over * 0.72)[:, None] * pn_u[None, :]
        r = np.maximum(1e-5, np.linalg.norm(p, axis=1, keepdims=True))
        n = p / r
        crag = (
            0.038 * np.sin(p[:, 0] * 9.5 + p[:, 2] * 7.2) * np.cos(p[:, 1] * 10.0)
            + 0.024 * np.abs(np.sin(p[:, 0] * 16.0 - p[:, 2] * 14.0))
            - 0.016 * np.cos(p[:, 1] * 22.0 + p[:, 0] * 18.0)
        )
        p = p + crag[:, None] * n
        p[:, 1] = np.where(p[:, 1] < -0.17, -0.17 + 0.08 * (p[:, 1] + 0.17), p[:, 1])
        return p

    def _mossy_granite_tint(pos: np.ndarray, nrm: np.ndarray) -> np.ndarray:
        up = np.clip(nrm[:, 1], 0.0, 1.0)
        # Bold vivid emerald moss wrapping lower-right & left crevices + warm rust-orange center lichen (`290:bigrock2`)!
        moss_field = (
            np.sin(pos[:, 0] * 8.5 - 0.5) * np.cos(pos[:, 2] * 8.0 - 0.6)
            + 0.50 * np.sin(pos[:, 0] * 19.0 + pos[:, 2] * 15.0)
            + 0.45 * np.clip(pos[:, 0] + pos[:, 2] * 0.7, -0.3, 0.5)
        )
        moss_w = np.clip((moss_field * 0.85 + up * 0.50 - 0.42) * 3.8, 0.0, 1.0)[:, None]
        lichen = np.exp(-(((pos[:, 0] - 0.04) / 0.14) ** 2 + ((pos[:, 2] - 0.02) / 0.13) ** 2))[:, None] * (up[:, None] > 0.35)
        granite = np.array([[0.76, 0.78, 0.76]], dtype=np.float64) * (0.80 + 0.20 * np.sin(pos[:, 0] * 32.0 + pos[:, 2] * 28.0)[:, None])
        moss = np.array([[0.18, 0.96, 0.12]], dtype=np.float64)
        ochre = np.array([[0.98, 0.48, 0.16]], dtype=np.float64)
        col = granite * (1.0 - moss_w) + moss * moss_w
        return np.clip(col * (1.0 - 0.78 * lichen) + ochre * (0.78 * lichen), 0.12, 1.0)

    boulder = tint_part(
        superellipsoid(0.45, 0.31, 0.41, e1=0.72, e2=0.78, u_segs=42, v_segs=28, name="boulder_core", material="item_stone_granite")
        .deform(_fracture_boulder)
        .translate(0.0, 0.21, 0.0),
        _mossy_granite_tint,
    )
    sc.add("rock", boulder)

    # Raised lush velvet moss tufts clinging to the fractured lower-right & crown crevices!
    for idx, (mx, my, mz, rx, ry, rz) in enumerate((
        (+0.18, 0.26, +0.20, 0.13, 0.055, 0.11),
        (+0.22, 0.31, -0.08, 0.11, 0.048, 0.10),
        (-0.22, 0.19, +0.22, 0.10, 0.044, 0.09),
        (+0.02, 0.42, -0.10, 0.09, 0.036, 0.08),
    )):
        moss_pad = (
            ellipsoid(rx, ry, rz, u_segs=16, v_segs=10, name=f"rock_moss_{idx}", material="item_stone_moss")
            .deform(lambda p, k=idx: p + 0.010 * np.sin(p * 42.0 + k))
            .rotate_xyz(rx=0.25 if mz > 0 else -0.20, rz=-0.32 if mx > 0 else 0.30)
            .translate(mx, my, mz)
        )
        sc.add("rock", moss_pad)
    return _finalize_item(sc, target_span=0.95)


def build_greenhill() -> SceneBuilder:
    """Green Team Anthill with eroded earthen crater, braided twig/vine palisade, waving green flag & teal cap (`248:GREENHILL`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_greenhill")
    mx, mz = HILL_CRATER_X, HILL_CRATER_Z
    surf_y = _build_anthill_base(
        sc,
        soil_mat="item_soil_mound",
        seed=248,
        loam_lo=(0.74, 0.68, 0.64),
        loam_hi=(1.04, 0.96, 0.90),
        pebble_count=28,
    )

    # 1. Crooked pale cream-white birch twig flagpole curving along the right crater lip (`248:GREENHILL`)!
    px0, pz0 = mx + 0.110, mz + 0.035
    py0 = surf_y(px0, pz0)
    birch_pole = curved_tube(
        [
            (px0 - 0.015, py0 - 0.025, pz0 + 0.025),
            (px0 + 0.008, py0 + 0.060, pz0 - 0.008),
            (px0 + 0.022, py0 + 0.140, pz0 - 0.042),
            (px0 + 0.008, py0 + 0.205, pz0 - 0.075),
        ],
        [0.017, 0.016, 0.014, 0.010],
        samples_per_seg=4,
        radial_segs=12,
        cap_rings=2,
        name="gh_birch_pole",
        material="item_birch_pole",
    )
    sc.add("anthill", birch_pole)

    # Iconic bright-green triangular cloth pennant snapping & waving to the right (exact 700 ms wave of `248:GREENHILL`!)
    _add_waving_flag(
        sc,
        prefix="gh",
        anchor=(px0 + 0.016, py0 + 0.148, pz0 - 0.048),
        yaw_deg=-8.0,
        pitch_deg=14.0,
        roll_deg=-12.0,
        length=0.29,
        base_height=0.135,
        mat="item_flag_green",
        period_sec=0.70,
        wave_amp=0.30,
        droop=-0.012,
    )

    # 2. Rich braided wooden twig & vine fortress palisade cradling the front lower dirt skirt (`248:GREENHILL`)!
    twig_arcs = (
        ((mx - 0.26, mz + 0.13), (mx - 0.12, mz + 0.27), (mx + 0.08, mz + 0.29), (mx + 0.24, mz + 0.18)),
        ((mx - 0.22, mz + 0.20), (mx - 0.04, mz + 0.31), (mx + 0.15, mz + 0.25), (mx + 0.26, mz + 0.12)),
        ((mx - 0.27, mz + 0.07), (mx - 0.17, mz + 0.22), (mx - 0.01, mz + 0.30), (mx + 0.13, mz + 0.26)),
        ((mx - 0.17, mz + 0.24), (mx + 0.03, mz + 0.28), (mx + 0.19, mz + 0.21), (mx + 0.25, mz + 0.15)),
        ((mx - 0.25, mz + 0.16), (mx - 0.09, mz + 0.25), (mx + 0.05, mz + 0.25), (mx + 0.18, mz + 0.20)),
        ((mx - 0.15, mz + 0.28), (mx - 0.03, mz + 0.32), (mx + 0.11, mz + 0.29), (mx + 0.21, mz + 0.22)),
    )
    for idx, arc in enumerate(twig_arcs):
        y_off = 0.014 + 0.010 * (idx % 3)
        pts = [(x, max(0.016, surf_y(x, z) + y_off), z) for x, z in arc]
        rad = 0.013 + 0.003 * (idx % 2)
        twig = curved_tube(
            pts,
            [rad * 0.9, rad * 1.15, rad * 1.05, rad * 0.78],
            samples_per_seg=4,
            radial_segs=10,
            cap_rings=2,
            name=f"hill_twig_{idx}",
            material="item_twig_bark",
        )
        sc.add("anthill", twig)
        x, y, z = pts[1 + idx % 2]
        knot = ellipsoid(rad, 0.73*rad, rad, u_segs=9, v_segs=6,
                         name=f"gh_node_{idx}", material="item_twig_bark")
        sc.add("anthill", knot.translate(x, y+rad, z))

    # A fallen oak acorn leans into the bank between two mossy stones.
    nut = lathe([(0, -0.052), (0.006, -0.048), (0.011, -0.039), (0.025, -0.029),
                 (0.032, -0.010), (0.033, 0.014), (0.028, 0.026), (0, 0.026)],
                radial_segs=22, axis="y", cap_top=False, cap_bottom=False,
                name="gh_acorn_nut", material="item_dewdrop")
    nut = tint_part(nut, lambda p, n: np.array([0.53, 0.19, 0.045]) * (0.83 - 4*p[:, 1:2]))
    cup = lathe([(0, 0.011), (0.035, 0.011), (0.038, 0.014), (0.036, 0.021),
                 (0.029, 0.032), (0.017, 0.039), (0, 0.041)],
                radial_segs=22, axis="y", cap_top=False, cap_bottom=False,
                name="gh_acorn_cup", material="item_twig_bark")
    stalk = curved_tube([(0, 0.036, 0), (0.003, 0.047, 0), (0.010, 0.053, 0)],
                        [0.006, 0.005, 0.003], samples_per_seg=3, radial_segs=7,
                        name="gh_acorn_stalk", material="item_wood_stick")
    for part in (nut, cup, stalk):
        sc.add("anthill", part.rotate_xyz(rx=-0.65, rz=0.78).translate(-0.308, surf_y(-0.308, 0.262)+0.028, 0.262))
    for k, (x, z, r) in enumerate(((-0.370, 0.239, 0.036), (-0.269, 0.314, 0.030))):
        rock = superellipsoid(r, 0.66*r, 1.16*r, e1=0.77, e2=0.86, u_segs=12, v_segs=8,
                              name=f"gh_moss_{k}", material="item_stone_granite")
        def _moss(p, n):
            patch = np.clip(n[:, 1] + 0.31*np.sin(120*p[:, 0] + 73*p[:, 2]), 0, 1)
            return 0.79 - patch[:, None] * np.array([0.38, 0.19, 0.60])
        sc.add("anthill", tint_part(rock, _moss).translate(x, surf_y(x, z)+0.012, z))

    # 3. Curling green vine tendrils & meadow grass blades hugging the twig weave (keeping crater, thief cap & south edge clean!)
    for k in range(26):
        ang = 0.22 + (k / 25.0) * 2.74
        rad = 0.18 + 0.105 * ((k * 7) % 6) / 5.0
        bx, bz = mx + rad * math.cos(ang), mz + rad * math.sin(ang)
        if math.hypot(bx - HILL_CAP_X, bz - HILL_CAP_Z) < HILL_CAP_RAD * 1.25:
            continue
        if bz > +0.405:
            bz = +0.405
        by = max(0.008, surf_y(bx, bz) - 0.004)
        sc.add(
            "anthill",
            _curved_grass_blade(
                f"hill_vine_{k}",
                base_xz=(bx, bz),
                base_y=by,
                height=0.088 + 0.062 * (k % 4) / 3.0,
                width=0.030 + 0.007 * (k % 2),
                yaw=math.pi/2 - ang + 0.45 * math.sin(k * 2.1),
                lean=0.034 + 0.013 * (k % 3),
                droop=0.032 + 0.012 * (k % 2),
                twist=0.52 * math.cos(k),
                segs=7,
            ),
        )
    # Iconic lone forked bright-green grass sprig sprouting in back-right soil `(bx+3, by+0)` (`248:GREENHILL`)!
    for idx, (yo, lean) in enumerate(((0.5, 0.06), (1.1, 0.08), (-0.4, 0.07))):
        bx, bz = +0.32, -0.28
        sc.add(
            "anthill",
            _curved_grass_blade(
                f"hill_back_sprig_{idx}",
                base_xz=(bx, bz),
                base_y=max(0.0022, surf_y(bx, bz) - 0.004),
                height=0.170 + 0.028 * idx,
                width=0.035,
                yaw=yo,
                lean=lean,
                droop=0.055,
                twist=0.35,
                segs=6,
            ),
        )

    # 4. Hinged metallic silver & deep emerald-teal soda bottle cap secret hatch locked to exact 1998 tile `(bx+3, by+2)`!
    cap_y = max(HILL_CAP_Y, surf_y(HILL_CAP_X, HILL_CAP_Z) + 0.008)
    cap_parts = _crimped_bottle_cap("gh_teal_cap", "item_bottle_teal", radius=HILL_CAP_RAD)
    cap_ring = torus_arc(HILL_CAP_RAD * 0.64, 0.010, u_segs=26, v_segs=8, plane="xz", name="gh_cap_inner_rim", material="item_aluminum").translate(0.0, 0.019, 0.0)
    _add_hatch_bottle_cap(
        sc,
        prefix="gh",
        cap_parts=cap_parts + [cap_ring],
        pos=(HILL_CAP_X, cap_y, HILL_CAP_Z),
        rot_rad=(0.28, -0.10, -0.26),
        radius=HILL_CAP_RAD,
        soil_mat="item_soil_mound",
    )
    return _ground_anthill_scene(sc)
