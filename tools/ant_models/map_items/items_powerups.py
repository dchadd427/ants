"""Studio R9.11 class gear for map pickups 62 through 66."""
from __future__ import annotations

import math
from typing import List, Sequence, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

if np is not None:
    try:
        from ..ant_bomber import _build_aviator_cup
        from ..ant_fire import (
            _subdivided_rounded_box,
            _build_giant_letter_a,
            _build_option3_wide_shield,
            _helmet_shell_deform_bounds,
            _spow_scalar,
        )
        from ..ant_swimmer import _hollow_oval_housing
        from ..mesh_core import (
            AnimationChannel,
            MeshPart,
            SceneBuilder,
            catmull_rom_spline,
            cone,
            curved_tube,
            cylinder,
            ellipsoid,
            get_lod,
            hemisphere_shell,
            lathe,
            scale_shell,
            recompute_smooth_normals,
            rounded_box,
            sphere,
            superellipsoid,
            swept_tube,
            torus_arc,
        )
        from .item_materials import register_item_materials
        from .items_toys import _finalize_item
    except ImportError:
        from ant_bomber import _build_aviator_cup  # type: ignore
        from ant_fire import (  # type: ignore
            _subdivided_rounded_box,
            _build_giant_letter_a,
            _build_option3_wide_shield,
            _helmet_shell_deform_bounds,
            _spow_scalar,
        )
        from ant_swimmer import _hollow_oval_housing  # type: ignore
        from map_items.item_materials import register_item_materials  # type: ignore
        from map_items.items_toys import _finalize_item  # type: ignore
        from mesh_core import (  # type: ignore
            AnimationChannel,
            MeshPart,
            SceneBuilder,
            catmull_rom_spline,
            cone,
            curved_tube,
            cylinder,
            ellipsoid,
            get_lod,
            hemisphere_shell,
            lathe,
            scale_shell,
            recompute_smooth_normals,
            rounded_box,
            sphere,
            superellipsoid,
            swept_tube,
            torus_arc,
        )


_BRASS = "item_pu_brass_polished"
_COPPER = "item_pu_copper_rivet"
_LEATHER = "item_pu_leather_dark"
_CRIMSON = "item_pu_crimson_enamel"
_GOLD = "item_pu_fire_gold"
_STEEL = "item_machined_steel"
_GUNMETAL = "item_machined_steel_dark"


def _stud(name: str, xyz, radius=0.009, material=_COPPER) -> MeshPart:
    return sphere(radius, u_segs=8, v_segs=6, name=name, material=material).translate(*xyz)


def _bandolier_pouch(name: str) -> List[MeshPart]:
    """Rounded brass cartridge case with a rolled lid and snapped leather keeper."""
    return [
        rounded_box(0.091, 0.064, 0.158, bevel=0.014, segs=2, name=f"{name}_case", material=_BRASS),
        rounded_box(0.094, 0.017, 0.160, bevel=0.007, segs=1, name=f"{name}_lid",
                    material=_BRASS).translate(0, 0.031, 0),
        rounded_box(0.027, 0.079, 0.166, bevel=0.007, segs=1, name=f"{name}_strap",
                    material=_LEATHER).translate(0, 0.006, 0),
        _stud(f"{name}_snap", (0, 0.044, 0.043), 0.013),
    ]


def build_pu_comb() -> SceneBuilder:
    """Crossed leather and canvas bandoliers with a warrior's field knot."""
    register_item_materials()
    sc = SceneBuilder(name="item_pu_comb")
    for angle, lift, tag in ((39, 0.0, "a"), (-39, 0.043, "b")):
        def arch(p):
            u = p[:, 0] / 0.45
            p[:, 2] *= 1 + 0.12 * np.clip((np.abs(u) - 0.72) / 0.28, 0, 1)
            p[:, 1] += lift + 0.09 * (1 - u * u)
            return p

        # Sample across the full belt so the leather and canvas follow the same arch.
        parts = []
        for label, width, height, y, mat in (
            ("leather", 0.247, 0.037, 0.022, _LEATHER), ("canvas", 0.181, 0.019, 0.044, "gear_gold")
        ):
            belt = _subdivided_rounded_box(0.90, height, width, 0.008, 22, 2, 4,
                                           name=f"comb_{label}_{tag}", material=mat)
            parts.append(belt.translate(0, y, 0).deform(arch))
        for side in (-1, 1):
            edge = arch(np.array([(x, 0.040, side * 0.094) for x in np.linspace(-0.44, 0.44, 15)]))
            parts.append(swept_tube(edge, 0.006, radial_segs=6, name=f"comb_pipe_{tag}_{side}", material=_COPPER))
            for i, x in enumerate(np.linspace(-0.42, 0.42, 15)):
                point = arch(np.array([[x, 0.040, side * 0.11]]))[0]
                label = f"comb_edge_{tag}_{side}_{i}"
                if i % 4 == 0 or i == 14:
                    parts.append(_stud(label, point, 0.008))
                elif abs(x) > 0.14:
                    parts.append(ellipsoid(0.015, 0.003, 0.003, u_segs=6, v_segs=4,
                                           name=label, material="gear_gold").deform(
                                               lambda p: arch(p + (x, 0.040, side * 0.11))))

        for i, x in enumerate((-0.365, -0.249, 0.249, 0.365)):
            if tag == "a" and i == 3:
                continue  # Leave one station free for the ribbon.
            center = arch(np.array([[x, 0.081, 0.0]]))[0]
            for part in _bandolier_pouch(f"comb_pouch_{tag}_{i}"):
                parts.append(part.rotate_xyz(rz=-math.atan(0.18 * x / 0.45**2)).translate(*center))

        if tag == "a":
            cloth = "item_pu_magenta_band"
            parts.append(rounded_box(0.092, 0.076, 0.281, bevel=0.018, segs=2,
                                     name="comb_wrap", material=cloth).translate(0.365, 0.028, 0).deform(arch))
            parts.append(ellipsoid(0.054, 0.043, 0.051, u_segs=14, v_segs=8,
                                   name="comb_knot", material=cloth).translate(0.362, 0.111, -0.065))
            for side in (-1, 1):
                parts.append(_broad_ribbon_tail(
                    [(0.36, 0.11, -0.07), (0.351 + side * 0.038, 0.126, -0.104),
                     (0.338 + side * 0.066, 0.076, -0.136), (0.322 + side * 0.106, 0.078 - side * 0.030, -0.170)],
                    [0.021, 0.046, 0.037, 0.006], [0.012, 0.009, 0.007, 0.004],
                    (1, 0, 0), f"comb_tail_{side}", cloth))
        sc.add("pu_comb", [p.rotate_xyz(ry=angle, degrees=True) for p in parts])

    # Four proud rails leave the plate recessed below the polished diamond.
    buckle = [rounded_box(0.213, 0.041, 0.213, bevel=0.012, segs=2,
                          name="comb_plate", material=_GUNMETAL).translate(0, 0.199, 0)]
    for i in range(4):
        rail = rounded_box(0.226, 0.053, 0.032, bevel=0.010, segs=2,
                           name=f"comb_frame_{i}", material=_BRASS).translate(0, 0.207, 0.097)
        buckle.append(rail.rotate_xyz(ry=i * math.pi / 2))
    buckle.append(superellipsoid(0.061, 0.028, 0.061, e1=0.65, e2=0.65, u_segs=16, v_segs=10,
                                 name="comb_boss", material=_CRIMSON).translate(0, 0.226, 0))
    sc.add("pu_comb", [p.rotate_xyz(ry=45, degrees=True) for p in buckle])
    return _finalize_item(sc, target_span=0.96)


def _build_hollow_domino_band(name: str) -> List[MeshPart]:
    """Loft each eye to its cheek panel, sharing the bridge and the rear seam."""
    game = get_lod() == "item_game"
    steps = 6 if game else 10
    extent = 0.96
    parts = []

    def surface(u, y, offset):
        sn, cs = math.sin(u), math.cos(u)
        nx, nz = sn / 0.258, cs / 0.230
        fold = 0.004 * math.sin(31 * y + 2 * u) + 0.006 * math.cos(10 * y)
        d = (offset + fold) / math.hypot(nx, nz)
        pinch = 1 - 0.19 * math.exp(-((math.remainder(u - 1.92, math.tau) / 0.42) ** 2))
        return (0.258 * sn + d * nx, y * pinch, 0.230 * cs + d * nz)

    for overlay in (False, True):
        # The slate layer sinks into the weave on the inside and stands proud outside.
        outer, inner = (0.024, 0.006) if overlay else (0.011, -0.011)
        vertices, lookup, faces, boundary = [], {}, [], {}

        def vertex(u, y):
            key = (round(u, 8), round(y, 8))
            if key not in lookup:
                lookup[key] = len(vertices)
                vertices.append((u, y))
            return lookup[key]

        def panel(u, t):
            cheek = math.exp(-((abs(u) - 0.46) / 0.36) ** 2)
            low = -0.081 - 0.074 * cheek - 0.035 * math.exp(-(u / 0.19) ** 2)
            high = 0.10 + 0.059 * math.exp(-(u / 1.02) ** 2)
            inset = 0.023 if overlay else 0
            return low + inset + t * (high - low - 2 * inset)

        def quad(a, b, c, d):
            faces.extend(((a, b, c), (a, c, d)))
            for i, j in ((a, b), (b, c), (c, d), (d, a)):
                if (j, i) in boundary:
                    del boundary[j, i]
                else:
                    boundary[i, j] = True

        for side in (-1, 1):
            center = side * extent / 2
            rings = []
            rim = []
            for k in range(4 * steps):
                a = math.tau * k / (4 * steps) - math.pi / 4
                x, y = math.cos(a), math.sin(a)
                m = max(abs(x), abs(y))
                u0, y0 = center + 0.28 * x, 0.069 * y + side * 0.010 * x
                u1 = center + extent / 2 * x / m
                y1 = panel(u1, 0.5 + 0.5 * y / m)
                rings.append([vertex(u0 + f * (u1 - u0), y0 + f * (y1 - y0))
                              for f in np.linspace(0, 1, 4 if game else 6)])
                rim.append(surface(u0, y0, 0.025 if overlay else -0.002))
            for k, row in enumerate(rings):
                nxt = rings[(k + 1) % len(rings)]
                for j in range(len(row) - 1):
                    quad(row[j], row[j + 1], nxt[j + 1], nxt[j])
            label = "grommet" if overlay else "hem"
            parts.append(swept_tube(rim, 0.011 if overlay else 0.014, radial_segs=8, closed=True,
                                    name=f"{name}_{label}_{side}", material=_BRASS if overlay else "gear_gold"))
            if overlay:
                for j in range(5):
                    u = side * (0.10 + j * 0.18)
                    stitch = [surface(v, panel(v, 1) - 0.009, outer)
                              for v in (u - 0.047, u + 0.047)]
                    parts.append(swept_tube(stitch, 0.003, radial_segs=5, cap_rings=1,
                                            name=f"thief_stitch_{side}_{j}", material="gear_gold"))

        if not overlay:
            # Match the angular sampling of both vertical panel edges exactly.
            prev = None
            for angle in np.linspace(extent, math.tau - extent, 29 if game else 49):
                u = math.remainder(angle, math.tau)
                col = [vertex(u, panel(u, 0.5 + 0.5 * math.tan(math.pi * (j / steps - 0.5) / 2)))
                       for j in range(steps + 1)]
                if prev is not None:
                    for j in range(steps):
                        quad(prev[j], col[j], col[j + 1], prev[j + 1])
                prev = col

        count = len(vertices)
        pos = np.array([surface(u, y, d) for d in (outer, inner) for u, y in vertices], dtype=np.float32)
        tris = faces + [(a + count, c + count, b + count) for a, b, c in faces]
        for a, b in boundary:
            tris.extend(((a, a + count, b + count), (a, b + count, b)))
        idx = np.asarray(tris, dtype=np.uint32).ravel()
        parts.append(MeshPart("thief_face_shield" if overlay else name,
                              "item_pu_bandit_slate" if overlay else "gear_gold",
                              pos, recompute_smooth_normals(pos, idx), idx).ensure_outward())
    return parts


def _broad_ribbon_tail(
    spine_ctrl: Sequence[Tuple[float, float, float]],
    half_widths: Sequence[float],
    half_thicks: Sequence[float],
    width_axis: Tuple[float, float, float],
    name: str,
    material: str = "gear_gold",
) -> MeshPart:
    """Build a crisp, wide, flattened pleated bandana ribbon flap with clean kite flare & beveled hems."""
    is_game = get_lod() == "item_game"
    spine = catmull_rom_spline(np.asarray(spine_ctrl, dtype=np.float64), samples_per_seg=(4 if is_game else 6), closed=False)
    n_len = len(spine)
    s_u = np.linspace(0.0, 1.0, n_len)
    w_arr = np.interp(s_u, np.linspace(0.0, 1.0, len(half_widths)), half_widths)
    t_arr = np.interp(s_u, np.linspace(0.0, 1.0, len(half_thicks)), half_thicks)

    w_hint = np.asarray(width_axis, dtype=np.float64)
    w_hint /= max(1e-9, float(np.linalg.norm(w_hint)))

    n_prof = 10 if is_game else 12
    angles = np.linspace(0.0, 2.0 * math.pi, n_prof, endpoint=False)
    ca = np.cos(angles)
    sa = np.sin(angles)

    rings: List[np.ndarray] = []
    for i in range(n_len):
        t_vec = spine[min(n_len - 1, i + 1)] - spine[max(0, i - 1)]
        t_len = float(np.linalg.norm(t_vec))
        t_dir = t_vec / max(1e-9, t_len)
        # Orthonormal width (broad ribbon face) and thickness (thin cloth edge) axes!
        w_dir = w_hint - float(np.dot(w_hint, t_dir)) * t_dir
        w_dir /= max(1e-9, float(np.linalg.norm(w_dir)))
        n_dir = np.cross(t_dir, w_dir)
        n_dir /= max(1e-9, float(np.linalg.norm(n_dir)))

        # Subtle cloth wave + sharp flattened oval ribbon cross-section (superellipse exp 0.65)
        wave = 0.012 * math.sin(s_u[i] * math.pi * 1.4) * (1.0 - 0.5 * s_u[i])
        cw = np.sign(ca) * (np.abs(ca) ** 0.72) * w_arr[i]
        ct = np.sign(sa) * (np.abs(sa) ** 0.72) * t_arr[i]
        ring = spine[i][None, :] + wave * n_dir[None, :] + cw[:, None] * w_dir[None, :] + ct[:, None] * n_dir[None, :]
        rings.append(ring)

    start_apex = spine[0] - 0.008 * (spine[1] - spine[0]) / max(1e-9, float(np.linalg.norm(spine[1] - spine[0])))
    end_apex = spine[-1] + 0.012 * (spine[-1] - spine[-2]) / max(1e-9, float(np.linalg.norm(spine[-1] - spine[-2])))
    positions = np.vstack([start_apex[None, :]] + rings + [end_apex[None, :]]).astype(np.float32)

    tris: List[Tuple[int, int, int]] = []
    for j in range(n_prof):
        tris.append((0, 1 + (j + 1) % n_prof, 1 + j))
    for i in range(n_len - 1):
        b0 = 1 + i * n_prof
        b1 = 1 + (i + 1) * n_prof
        for j in range(n_prof):
            jn = (j + 1) % n_prof
            tris.append((b0 + j, b1 + jn, b1 + j))
            tris.append((b0 + j, b0 + jn, b1 + jn))
    end_i = len(positions) - 1
    b_last = 1 + (n_len - 1) * n_prof
    for j in range(n_prof):
        tris.append((end_i, b_last + j, b_last + (j + 1) % n_prof))

    idx_arr = np.asarray(tris, dtype=np.uint32).reshape(-1)
    nrm = recompute_smooth_normals(positions, idx_arr)
    return MeshPart(name, material, positions, nrm, idx_arr).ensure_outward()


def build_pu_thief() -> SceneBuilder:
    """Thief Ant Power-Up: hollow woven-gold cloth domino mask with smooth eye cutouts & broad pleated bandana tails (`63:pu_thief`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_pu_thief")

    # 1. Continuous hollow woven-gold cloth domino headband with smooth hemmed oval eye cutouts (`pu_thief_4x`)!
    all_parts: List[MeshPart] = _build_hollow_domino_band("thief_domino_band")

    knot_pos = (0.244, 0.014, -0.092)
    knot_core = superellipsoid(0.062, 0.054, 0.056, e1=0.80, e2=0.82, u_segs=18, v_segs=12, name="thief_knot_core", material="gear_gold").rotate_xyz(ry=-0.45).translate(*knot_pos)
    knot_fold = superellipsoid(0.044, 0.046, 0.032, e1=0.78, e2=0.78, u_segs=14, v_segs=10, name="thief_knot_fold", material="gear_gold").rotate_xyz(rx=0.35, ry=-0.45).translate(0.228, 0.024, -0.082)
    all_parts.extend([knot_core, knot_fold])

    # 3. Broad, crisp flattened pleated bandana ribbon flaps matching `63:pu_thief`'s iconic twin kite tails!
    tail_upper = _broad_ribbon_tail(
        [(0.244, 0.022, -0.092), (0.312, 0.105, -0.118), (0.388, 0.205, -0.145), (0.458, 0.310, -0.165)],
        half_widths=[0.038, 0.092, 0.082, 0.012],
        half_thicks=[0.016, 0.015, 0.012, 0.005],
        width_axis=(-0.62, 0.62, -0.48),
        name="thief_tail_upper",
    )
    tail_lower = _broad_ribbon_tail(
        [(0.248, 0.002, -0.090), (0.345, -0.004, -0.085), (0.445, 0.006, -0.072), (0.525, 0.014, -0.058)],
        half_widths=[0.036, 0.076, 0.064, 0.010],
        half_thicks=[0.015, 0.014, 0.011, 0.005],
        width_axis=(0.0, 0.81, -0.58),
        name="thief_tail_lower",
    )
    all_parts.extend([tail_upper, tail_lower])

    all_parts.append(torus_arc(0.054, 0.012, plane="yz", u_segs=24, v_segs=8,
                               name="thief_knot_ring", material=_BRASS).rotate_xyz(rz=0.35).translate(0.273, 0.025, -0.092))

    def gather(p):
        angle = np.arctan2(p[:, 0], p[:, 2])
        pleat = 1 + 0.115 * np.cos(8 * angle) * np.clip((p[:, 1] - 0.11) / 0.13, 0, 1)
        p[:, 0] *= pleat
        p[:, 2] *= 0.87 * pleat
        return p

    sack = lathe([(0.065, -0.110), (0.109, -0.092), (0.134, -0.022), (0.139, 0.071),
                  (0.121, 0.148), (0.086, 0.202), (0.055, 0.241), (0.059, 0.257),
                  (0.087, 0.307), (0.079, 0.315), (0.052, 0.305), (0.039, 0.268)],
                 radial_segs=40, name="thief_loot", material=_LEATHER).deform(gather)
    loot = [sack, torus_arc(0.059, 0.012, plane="xz", u_segs=24, v_segs=8,
                            name="thief_cord", material=_BRASS).scale(1, 1, 0.89).translate(0, 0.246, 0)]
    for k, (r, depth, mat) in enumerate(((0.057, 0.014, _BRASS), (0.046, 0.016, _GOLD))):
        loot.append(cylinder(r, r, depth, radial_segs=24, bevel=0.003, axis="z",
                             name=f"thief_coin_{k}", material=mat).rotate_xyz(rx=-0.36, rz=0.22).translate(0, 0.322, 0))
    all_parts.extend(p.translate(-0.091, 0.014, -0.067) for p in loot)
    for p in all_parts:
        sc.add("pu_thief", p.rotate_xyz(rx=-21, ry=-8, degrees=True))
    return _finalize_item(sc, target_span=0.96)


def build_pu_bomb() -> SceneBuilder:
    """Brass flight goggles framing a lit dynamite charge."""
    register_item_materials()
    sc = SceneBuilder(name="item_pu_bomb")
    goggle_parts = []
    for side, tag in ((-1, "r"), (1, "l")):
        cup = _build_aviator_cup(side, bore_r=0.092, lens_z=0.168)
        for part in cup:
            if part.material == "glass_tinted":
                part.material = "item_pu_aviator_glass"
            elif part.material == "gear_gold_metal":
                part.material = _COPPER if any(k in part.name for k in ("stud", "front_rim", "mid_band")) else _BRASS

        def knurl(p):
            theta = np.arctan2(p[:, 1], p[:, 0])
            p[:, :2] *= (1 + 0.014 * np.cos(12 * theta))[:, None]
            return p

        # Sample the teeth explicitly to avoid aliasing at reduced lathe resolution.
        teeth = 36 if get_lod() == "item_game" else 72
        ring = [(0.110 * math.cos(a), 0.110 * math.sin(a), 0.157)
                for a in np.linspace(0, math.tau, teeth, endpoint=False)]
        cup.append(swept_tube(ring, 0.005, radial_segs=6, closed=True,
                              name=f"pubomb_knurl_{tag}", material=_BRASS).deform(knurl))
        for i in range(6):
            a = i * math.pi / 3
            cup.append(_stud(f"pubomb_bezel_{tag}_{i}", (0.100 * math.cos(a), 0.100 * math.sin(a), 0.184),
                             0.006, _BRASS))
        goggle_parts.extend(p.rotate_xyz(rx=-0.32, ry=side * 0.13).translate(side * 0.112, 0.122, 0.118)
                            for p in cup)
        goggle_parts.append(rounded_box(0.040, 0.084, 0.074, bevel=0.009, segs=2,
                                        name=f"pubomb_clasp_{tag}", material=_BRASS).translate(side * 0.218, 0.127, 0.113))
        goggle_parts.append(_stud(f"pubomb_pin_{tag}", (side * 0.238, 0.127, 0.113), 0.014))

    goggle_parts.extend([
        rounded_box(0.069, 0.034, 0.042, bevel=0.008, segs=2, name="pubomb_bridge",
                    material=_BRASS).translate(0, 0.152, 0.205),
        _stud("pubomb_bridge_rivet", (0, 0.152, 0.226), 0.011),
        rounded_box(0.115, 0.128, 0.043, bevel=0.009, segs=2, name="pubomb_adjuster",
                    material=_STEEL).translate(0, 0.138, -0.242),
        rounded_box(0.069, 0.091, 0.049, bevel=0.006, segs=1, name="pubomb_keeper",
                    material=_LEATHER).translate(0, 0.138, -0.242),
    ])
    strap_pts = [
        (-0.216, 0.130, +0.098),
        (-0.268, 0.130, -0.025),
        (-0.212, 0.134, -0.172),
        (0.000, 0.138, -0.242),
        (+0.212, 0.134, -0.172),
        (+0.268, 0.130, -0.025),
        (+0.216, 0.130, +0.098),
    ]
    strap = swept_tube(
        strap_pts,
        (0.056, 0.018),
        radial_segs=12,
        smooth_subdiv=4,
        cap_start=True,
        cap_end=True,
        closed=False,
        name="pubomb_leather_strap",
        material=_LEATHER,
    )
    goggle_parts.append(strap)

    sc.add("pu_bomb", [p.rotate_xyz(ry=27, degrees=True) for p in goggle_parts])

    bx, bz = -0.035, -0.045
    for label, y, height, radius, mat in (
        ("stick", 0.201, 0.376, 0.100, "item_bomb_red"),
        ("charge", 0.254, 0.083, 0.108, "item_bomb_magenta_charge"),
        ("bottom_band", 0.072, 0.028, 0.106, _GUNMETAL),
        ("top_band", 0.300, 0.026, 0.110, _GUNMETAL),
        ("grommet", 0.390, 0.018, 0.051, _GUNMETAL),
        ("hex", 0.405, 0.023, 0.038, _BRASS),
    ):
        sc.add("pu_bomb", cylinder(radius, radius, height, radial_segs=6 if label == "hex" else 28,
                                   bevel=min(0.009, height * 0.21), axis="y",
                                   name=f"pubomb_{label}", material=mat).translate(bx, y, bz))
    fuse = curved_tube(
        [(bx, 0.404, bz), (bx - 0.024, 0.464, bz - 0.006), (bx + 0.008, 0.520, bz + 0.004), (bx + 0.048, 0.514, bz + 0.010)],
        [0.0145, 0.0138, 0.0128, 0.0105],
        samples_per_seg=4,
        radial_segs=10,
        cap_rings=2,
        name="pubomb_fuse",
        material="item_fuse_cord",
    )
    tip = (bx + 0.066, 0.510, bz + 0.012)
    sc.add("pu_bomb", [fuse, _stud("pubomb_char_tip", (bx + 0.048, 0.514, bz + 0.010),
                                   0.014, "item_charcoal_ember"),
                       _stud("pubomb_ember_bead", tip, 0.012, "item_flame_white")])
    core = sphere(0.024, u_segs=12, v_segs=8, name="pubomb_spark_emitter", material="item_spark_volume")
    sc.add("pubomb_spark", core.translate(*tip))
    for i, angle in enumerate((0.28, 2.37, 4.46)):
        needle = cone(0.0055, 0.028, radial_segs=6, name=f"pubomb_ray_{i}", material="item_flame_core")
        sc.add("pubomb_spark", needle.translate(0, 0.024, 0).rotate_xyz(rx=0.54, rz=angle).translate(*tip))

    # Bake both nodes in the same space for the cereal collector. Compensate scale
    # about the grounded emitter center so the animated rays stay on the wick.
    _finalize_item(sc, target_span=0.95)
    center = np.mean(sc.nodes["pubomb_spark"][0].bounds(), axis=0, dtype=np.float64)
    sc.set_node_parent("pubomb_spark", "pu_bomb")
    times = [0.00, 0.25, 0.50, 0.75, 1.00]
    pulse = [1.0, 1.10, 0.88, 1.06, 1.0]
    sc.add_animation("Idle", [
        AnimationChannel("pubomb_spark", "scale", times, [(k, k, k) for k in pulse]),
        AnimationChannel("pubomb_spark", "translation", times, [tuple(center * (1 - k)) for k in pulse]),
    ], replace=True)
    return sc


def build_pu_swim() -> SceneBuilder:
    """Curved dive mask, collared snorkel and a splayed pair of swim fins."""
    register_item_materials()
    sc = SceneBuilder(name="item_pu_swim")
    rx_in, ry_in = 0.176, 0.118
    wall_t = 0.062
    curve_depth = 0.046
    rx_out = rx_in + wall_t

    # 1. Swimmer Ant's EXACT chunky bright-yellow molded oval scuba mask housing (`ant_swimmer._hollow_oval_housing`)!
    frame_prof = [
        (0.00, -0.056),
        (0.86, -0.058),
        (1.00, -0.044),
        (1.04, +0.016),
        (0.96, +0.038),
        (0.76, +0.046),
        (0.18, +0.046),
        (0.02, +0.032),
        (0.00, +0.008),
    ]
    frame = _hollow_oval_housing(
        frame_prof,
        rx_in=rx_in,
        ry_in=ry_in,
        wall_t=wall_t,
        oval_exp=1.0,
        curve_depth=curve_depth,
        radial_segs=56,
        name="puswim_mask_frame",
        material=_GOLD,
    )

    # Dark rubber inner viewport gasket + hollow face-sealing rubber skirt (NO solid egg blob!).
    gasket_prof = [(-0.04, -0.010), (0.10, -0.010), (0.12, +0.022), (-0.02, +0.024), (-0.06, +0.010)]
    gasket = _hollow_oval_housing(
        gasket_prof, rx_in=rx_in, ry_in=ry_in, wall_t=wall_t, oval_exp=1.0, curve_depth=curve_depth, radial_segs=48, name="puswim_gasket", material="gear_dark"
    )
    skirt_prof = [(0.08, -0.125), (0.58, -0.128), (0.96, -0.098), (1.00, -0.050), (0.12, -0.050)]
    skirt = _hollow_oval_housing(
        skirt_prof, rx_in=rx_in * 0.96, ry_in=ry_in * 0.96, wall_t=wall_t * 0.94, oval_exp=1.0, curve_depth=curve_depth, radial_segs=48, name="puswim_skirt", material="gear_dark"
    )

    visor = (
        superellipsoid(rx_in + 0.006, ry_in + 0.006, 0.009, e1=1.0, e2=1.0, u_segs=36, v_segs=18, name="puswim_visor", material="item_pu_aqua_glass")
        .deform(lambda p: np.column_stack([p[:, 0], p[:, 1], p[:, 2] - curve_depth * ((p[:, 0] / rx_out) ** 2)]))
        .translate(0.0, 0.0, +0.008)
    )

    bezel = _hollow_oval_housing(
        [(0.72, 0.042), (0.93, 0.034), (0.94, 0.044), (0.83, 0.054), (0.74, 0.052)],
        rx_in=rx_in, ry_in=ry_in, wall_t=wall_t, oval_exp=1.0, curve_depth=curve_depth,
        radial_segs=56, name="puswim_bezel", material=_BRASS)
    mask_parts = [frame, gasket, skirt, visor, bezel]
    for side in (-1, 1):
        mask_parts.extend([
            rounded_box(0.056, 0.08, 0.085, bevel=0.012, segs=2, name=f"puswim_hinge_{side}",
                        material=_STEEL).translate(side * 0.224, 0, -0.083),
            cylinder(0.026, 0.026, 0.018, radial_segs=18, axis="x", bevel=0.003,
                     name=f"puswim_pin_{side}", material=_BRASS).translate(side * 0.253, 0, -0.083),
        ])
    sc.add("pu_swim", [p.rotate_xyz(rx=-26, ry=14, rz=16, degrees=True).translate(0.045, 0.235, 0.14)
                       for p in mask_parts])

    strap_pts = [(-0.164, 0.143, 0.122), (-0.226, 0.235, -0.024), (-0.175, 0.354, -0.155),
                 (0, 0.411, -0.199), (0.194, 0.382, -0.13), (0.245, 0.263, 0.014)]
    sc.add("pu_swim", [
        swept_tube(strap_pts, (0.022, 0.055), radial_segs=12, smooth_subdiv=5,
                   name="puswim_head_strap", material="gear_dark"),
        rounded_box(0.102, 0.102, 0.067, bevel=0.012, segs=2,
                    name="puswim_rear_clip", material=_STEEL).translate(0, 0.41, -0.2),
        rounded_box(0.031, 0.11, 0.076, bevel=0.008, segs=1,
                    name="puswim_clip_bar", material=_BRASS).translate(0, 0.41, -0.2),
    ])

    hose_ctrl = [(-0.166, 0.147, 0.135), (-0.212, 0.080, 0.137), (-0.264, 0.079, 0.113),
                 (-0.293, 0.123, 0.09), (-0.302, 0.168, 0.09)]
    sc.add("pu_swim", swept_tube(hose_ctrl, 0.029, radial_segs=14, smooth_subdiv=5,
                                 name="puswim_hose", material="gear_dark"))
    path = catmull_rom_spline(np.asarray(hose_ctrl), samples_per_seg=5, closed=False)
    for i in range(2, len(path) - 1, 3):
        dx, dy, dz = path[i + 1] - path[i - 1]
        rib = torus_arc(0.029, 0.006, u_segs=18, v_segs=6, plane="xy",
                        name=f"puswim_rib_{i}", material=_GUNMETAL)
        sc.add("pu_swim", rib.rotate_xyz(rx=-math.atan2(dy, math.hypot(dx, dz)),
                                         ry=math.atan2(dx, dz)).translate(*path[i]))

    # All collar heights share the tube's local axis, including the recessed intake.
    pipe = []
    for label, y, r, h, mat in (
        ("tube", 0.192, 0.031, 0.403, "gear_dark"),
        ("foot", 0.031, 0.039, 0.062, _GUNMETAL),
        ("lower", 0.061, 0.041, 0.021, _BRASS),
        ("socket", 0.322, 0.040, 0.089, _GUNMETAL),
        ("trim", 0.293, 0.043, 0.020, _BRASS),
        ("collar", 0.352, 0.044, 0.024, _BRASS),
        ("intake", 0.399, 0.045, 0.075, _GOLD),
        ("bore", 0.436, 0.031, 0.005, "gear_dark"),
    ):
        pipe.append(cylinder(r, r, h, radial_segs=24, bevel=min(0.005, h / 4), axis="y",
                             name=f"puswim_{label}", material=mat).translate(0, y, 0))
    pipe.append(torus_arc(0.038, 0.007, plane="xz", u_segs=24, v_segs=8,
                          name="puswim_lip", material=_GOLD).translate(0, 0.437, 0))
    sc.add("pu_swim", [p.rotate_xyz(rz=0.206).translate(-0.302, 0.166, 0.09) for p in pipe])

    def flare(p):
        p[:, 0] *= 1 - 2.7 * p[:, 2]
        p[:, 1] += 0.014 * (p[:, 2] / 0.16) ** 2
        return p

    for side in (-1, 1):
        blade = _subdivided_rounded_box(0.146, 0.026, 0.32, 0.011, 6, 2, 10,
                                         name=f"puswim_fin_{side}", material="gear_dark").deform(flare)
        fins = [blade, ellipsoid(0.059, 0.042, 0.091, u_segs=16, v_segs=8,
                                 name=f"puswim_foot_{side}", material="gear_dark").translate(0, 0.021, 0.103)]
        for j in (-1, 0, 1):
            rib = flare(np.array([(0.039 * j, 0.013, z) for z in np.linspace(-0.147, 0.055, 7)]))
            fins.append(swept_tube(rib, 0.006, radial_segs=6, cap_rings=1,
                                   name=f"puswim_blade_rib_{side}_{j}", material="gear_dark"))
        fins.append(swept_tube([(-0.05, 0.021, 0.102), (-0.053, 0.031, 0.171), (0, 0.036, 0.201),
                                (0.053, 0.031, 0.171), (0.05, 0.021, 0.102)],
                               0.013, radial_segs=8, smooth_subdiv=3, name=f"puswim_heel_{side}", material=_GOLD))
        sc.add("pu_swim", [p.rotate_xyz(ry=-side * 0.62).translate(side * 0.195, 0.014, -0.355) for p in fins])
    return _finalize_item(sc, target_span=0.96)


def build_pu_mason() -> SceneBuilder:
    """Fluted fire helmet with a raised enamel badge and inspection glass."""
    register_item_materials()
    sc = SceneBuilder(name="item_pu_mason")

    dome_rx, dome_ry, dome_rz = 0.242, 0.262, 0.256
    u_segs = 80
    start_phi = -0.04
    e_dom = 0.92
    y_min_raw = dome_ry * _spow_scalar(math.sin(start_phi), e_dom)
    y_max_raw = dome_ry

    def _deform_dome(pos: np.ndarray) -> np.ndarray:
        return _helmet_shell_deform_bounds(pos, y_min_raw, y_max_raw)

    parts: List[MeshPart] = []

    # The shell helper reduces both subdivisions for gameplay.
    dome = hemisphere_shell(
        dome_rx,
        dome_ry,
        dome_rz,
        thickness=0.022,
        start_phi=start_phi,
        u_segs=u_segs,
        v_segs=32,
        e1=e_dom,
        e2=e_dom,
        deform_fn=_deform_dome,
        name="pumason_dome",
        material=_GOLD,
    )
    parts.append(dome)

    # Rolled outer brim edge lip hugging the exact firefighter brim perimeter.
    u_segs, _ = scale_shell(u_segs, 32)
    n_out = (len(dome.positions) - u_segs) // 2
    rim_mid = 0.5 * (dome.positions[:u_segs] + dome.positions[n_out : n_out + u_segs])
    rim_center = 0.88 * rim_mid + 0.12 * dome.positions[-u_segs:]
    parts.append(
        swept_tube(
            [(float(pt[0]), float(pt[1]), float(pt[2])) for pt in rim_center],
            0.0085,
            radial_segs=10,
            closed=True,
            name="pumason_brim_lip",
            material=_GOLD,
        )
    )

    # Dark recessed inner helmet headband liner inside the hollow shell.
    parts.append(cylinder(dome_rx * 0.78, dome_rx * 0.82, 0.048, radial_segs=26, bevel=0.006, axis="y", name="pumason_liner", material="gear_dark").translate(0.0, 0.048, 0.0))

    # 2. Exact vintage fluted dome spine ribs + top crown crest!
    def _sample_dome(phi: float, theta: float) -> Tuple[float, float, float]:
        cp = _spow_scalar(math.cos(phi), e_dom)
        sp = _spow_scalar(math.sin(phi), e_dom)
        st = _spow_scalar(math.sin(theta), e_dom)
        ct = _spow_scalar(math.cos(theta), e_dom)
        raw = np.array([[dome_rx * cp * st, dome_ry * sp, dome_rz * cp * ct]], dtype=np.float64)
        d = _deform_dome(raw)[0]
        return (float(d[0]), float(d[1]), float(d[2]))

    for az_deg, phi_end, peak_rad, tag in ((180.0, 0.24, 0.0135, "back"), (90.0, 0.26, 0.0125, "left"), (-90.0, 0.26, 0.0125, "right"), (135.0, 0.24, 0.0125, "bl"), (-135.0, 0.24, 0.0125, "br")):
        az = math.radians(az_deg)
        phis = np.linspace(0.49 * math.pi, phi_end, 8)
        r_pts = [_sample_dome(float(phi), az) for phi in phis]
        r_rads = [peak_rad * (0.95 - 0.30 * (k / (len(phis) - 1))) for k in range(len(phis))]
        parts.append(curved_tube(r_pts, r_rads, samples_per_seg=4, radial_segs=10, cap_rings=2, name=f"pumason_rib_{tag}", material=_BRASS))

    crest_pts = [_sample_dome(phi, az) for phi, az in ((0.84, 0.0), (1.12, 0.0), (1.36, 0.0), (0.5 * math.pi, 0.0), (1.30, math.pi), (1.02, math.pi), (0.72, math.pi))]
    parts.append(curved_tube(crest_pts, [0.0115, 0.0135, 0.0145, 0.0150, 0.0145, 0.0135, 0.0115], samples_per_seg=4, radial_segs=10, cap_rings=2, name="pumason_crest", material=_BRASS))

    # Swept crown comb with a hooked eagle head facing the badge.
    parts.extend([
        _broad_ribbon_tail([(0, 0.216, -0.162), (0, 0.264, -0.087), (0, 0.295, 0.005),
                            (0, 0.327, 0.075)], [0.012, 0.027, 0.042, 0.024],
                           [0.012, 0.016, 0.021, 0.017], (0, 1, 0), "pumason_comb", _BRASS),
        ellipsoid(0.032, 0.038, 0.045, u_segs=16, v_segs=10,
                  name="pumason_eagle", material=_BRASS).translate(0, 0.329, 0.078),
        curved_tube([(0, 0.334, 0.098), (0, 0.329, 0.135), (0, 0.301, 0.149)],
                    [0.024, 0.017, 0.004], samples_per_seg=4, radial_segs=10,
                    name="pumason_beak", material=_BRASS),
    ])
    for side in (-1, 1):
        parts.append(_stud(f"pumason_eye_{side}", (side * 0.029, 0.339, 0.091), 0.006, _GUNMETAL))
    for i, pt in enumerate(rim_center[::max(1, u_segs // 12)]):
        parts.append(_stud(f"pumason_rivet_{i}", pt + (0, 0.006, 0), 0.011))

    # Trace the front half of the actual rolled brim, drooping below the badge.
    path = []
    for i in range(-u_segs // 4, u_segs // 4 + 1):
        x, y, z = rim_center[i]
        drop = max(0, math.cos(math.tau * i / u_segs))
        path.append((x, y + 0.006 - 0.049 * drop, z + 0.009 * drop))
    strap = _broad_ribbon_tail(path, [0.018, 0.023, 0.018], [0.008, 0.008],
                              (0, 1, 0), "pumason_chinstrap", _LEATHER)
    parts.append(strap)
    # Follow the waved leather surface between its two end caps.
    profile_size = 10 if get_lod() == "item_game" else 12
    seam = strap.positions[1:-1].reshape(-1, profile_size, 3)[:, 1]
    for i in range(0, len(seam) - 2, 4 if get_lod() == "item_game" else 8):
        parts.append(swept_tube(seam[i:i + 3],
                                0.003, radial_segs=5, cap_rings=1, name=f"pumason_seam_{i}", material="gear_gold"))

    w, h, depth, curve = dome_rx * 1.94, dome_ry * 0.96, 0.092, 0.132
    shield = _build_option3_wide_shield(w, h, depth, curve)
    shield.material = _CRIMSON
    # Match the curvature of the larger gunmetal backing to the smaller face.
    rim = _build_option3_wide_shield(w * 1.072, h * 1.115, depth, curve * 1.072**2)
    rim.name, rim.material = "pumason_shield_rim", _GUNMETAL
    badge = [rim.translate(0, 0, -0.015), shield]
    for letter in _build_giant_letter_a(w, h, depth, curve):
        letter.material = _BRASS
        badge.append(letter)
    parts.extend(p.rotate_xyz(rx=-18, degrees=True).translate(0, 0.158, 0.224) for p in badge)
    sc.add("pu_mason", [p.rotate_xyz(rx=-4, ry=19, degrees=True) for p in parts])

    # Lay the glass alongside the right brim, with the handle pointing forward.
    glass = [
        torus_arc(0.124, 0.017, plane="xz", u_segs=40, v_segs=10, name="pumason_lens_ring", material=_BRASS),
        ellipsoid(0.117, 0.016, 0.117, u_segs=32, v_segs=14, name="pumason_lens",
                  material="item_pu_aviator_glass"),
    ]
    for label, z, length, r, mat in (
        ("neck", 0.155, 0.074, 0.023, _BRASS), ("ferrule", 0.192, 0.037, 0.039, _BRASS),
        ("handle", 0.309, 0.222, 0.035, _CRIMSON), ("cap", 0.425, 0.036, 0.040, _BRASS),
    ):
        glass.append(cylinder(r, r, length, radial_segs=20, bevel=0.006, axis="z",
                              name=f"pumason_{label}", material=mat).translate(0, 0, z))
    for i in range(6):
        glass.append(torus_arc(0.034, 0.005, plane="xy", u_segs=18, v_segs=6,
                               name=f"pumason_grip_{i}", material=_CRIMSON).translate(0, 0, 0.234 + i * 0.030))
    floor = float(sc.bounds()[0][1])
    sc.add("pu_mason", [p.rotate_xyz(ry=-12, rz=-10, degrees=True).translate(0.465, floor + 0.042, -0.107)
                        for p in glass])
    return _finalize_item(sc, target_span=0.98)
