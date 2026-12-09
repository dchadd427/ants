"""Procedural LOD tessellation profile state and segment-scaling helpers.

Pure-stdlib safe on import. Default profile is `"showcase"`, which is a strict
no-op so `/test_3d/` showcase models and existing tests stay 100% bit-identical.

Supported profiles:
  - "showcase"  : full turntable sculpture density (default, unchanged)
  - "lod0"      : game close-up ant LOD (near-showcase sculptural fidelity)
  - "lod1"      : game distant ant LOD (compact 1,400 - 2,400 tris/ant)
  - "item_game" : game runtime map item LOD (smooth near-showcase fidelity)
  - "web_ant"   : low-poly Web ant LOD (~450 - 850 tris/ant, silhouettes & clips intact)
  - "web_item"  : low-poly Web map item LOD (~45 - 55% fewer tris than item_game)
"""
from __future__ import annotations

import contextlib
from typing import Iterator, Optional, Sequence, Tuple, TypeVar

LOD_PROFILES: Tuple[str, ...] = ("showcase", "lod0", "lod1", "item_game", "web_ant", "web_item")
_ACTIVE_LOD: str = "showcase"
_T = TypeVar("_T")


def normalize_lod(lod: Optional[str]) -> str:
    """Validate and normalize an LOD profile name."""
    mode = "showcase" if lod is None else str(lod).strip().lower()
    if mode not in LOD_PROFILES:
        raise ValueError(f"Unknown lod {lod!r}; expected one of: {', '.join(LOD_PROFILES)}")
    return mode


def get_active_profile() -> str:
    """Return the exact active LOD profile name (including web_ant / web_item)."""
    return _ACTIVE_LOD


def get_lod() -> str:
    """Return the structural detail tier for builders (web_ant -> lod1, web_item -> item_game)."""
    if _ACTIVE_LOD == "web_ant":
        return "lod1"
    if _ACTIVE_LOD == "web_item":
        return "item_game"
    return _ACTIVE_LOD


def is_showcase() -> bool:
    """Return True when default turntable showcase density is active."""
    return _ACTIVE_LOD == "showcase"


@contextlib.contextmanager
def lod_profile(lod: Optional[str] = "showcase") -> Iterator[str]:
    """Temporarily activate `lod` tessellation profile for procedural mesh builders."""
    global _ACTIVE_LOD
    mode = normalize_lod(lod)
    prev = _ACTIVE_LOD
    _ACTIVE_LOD = mode
    try:
        yield mode
    finally:
        _ACTIVE_LOD = prev


def _clamp_int(val: float, lo: int, hi: int) -> int:
    return max(lo, min(hi, int(round(val))))


def scale_uv(u_segs: int, v_segs: int) -> Tuple[int, int]:
    """Scale (u_segs, v_segs) for superellipsoid / sphere / ellipsoid (never up-sampling small primitives)."""
    mode = _ACTIVE_LOD
    if mode == "web_ant":
        u_raw, v_raw = max(4, int(u_segs)), max(2, int(v_segs))
        return min(u_raw, _clamp_int(u_raw * 0.16, 4, 5)), min(v_raw, _clamp_int(v_raw * 0.16, 2, 2))
    u0, v0 = max(6, int(u_segs)), max(4, int(v_segs))
    if mode == "showcase":
        return u0, v0
    if mode == "item_game":
        return min(u0, _clamp_int(u0 * 0.68, 12, 24)), min(v0, _clamp_int(v0 * 0.68, 8, 14))
    if mode == "web_item":
        return min(u0, _clamp_int(u0 * 0.28, 6, 9)), min(v0, _clamp_int(v0 * 0.30, 4, 6))
    if mode == "lod0":
        return min(u0, _clamp_int(u0 * 0.88, 14, 36)), min(v0, _clamp_int(v0 * 0.88, 10, 26))
    # lod1: smooth curved silhouette (1,300..2,000 tris/ant)
    return min(u0, _clamp_int(u0 * 0.30, 6, 12)), min(v0, _clamp_int(v0 * 0.32, 4, 7))


def scale_tube(
    radial_segs: int,
    smooth_subdiv: int,
    cap_rings: int,
    point_count: int,
) -> Tuple[int, int, int]:
    """Scale (radial_segs, smooth_subdiv, cap_rings) for swept_tube / curved_tube."""
    mode = _ACTIVE_LOD
    if mode == "web_ant":
        r_raw = max(3, int(radial_segs))
        return min(r_raw, _clamp_int(r_raw * 0.22, 3, 4)), 0, 1
    r0 = max(5, int(radial_segs))
    if mode == "showcase":
        return r0, int(smooth_subdiv), max(2, int(cap_rings))
    if mode == "item_game":
        r = min(r0, _clamp_int(r0 * 0.70, 10, 16))
        s = min(int(smooth_subdiv), 2) if smooth_subdiv > 0 else 0
        return r, s, max(2, min(int(cap_rings), 2))
    if mode == "web_item":
        r = min(r0, _clamp_int(r0 * 0.30, 5, 7))
        s = 0
        return r, s, 1
    if mode == "lod0":
        r = min(r0, _clamp_int(r0 * 0.85, 10, 18))
        s = min(int(smooth_subdiv), 3) if smooth_subdiv > 0 else 0
        return r, s, max(2, min(int(cap_rings), 3))
    # lod1
    r = min(r0, _clamp_int(r0 * 0.42, 5, 8))
    s = 0
    return r, s, 1


def scale_lathe(radial_segs: int, profile_len: int) -> Tuple[int, int]:
    """Return (scaled_radial_segs, max_profile_points) for lathe (never up-sampling low-poly primitives)."""
    mode = _ACTIVE_LOD
    r0 = max(4, int(radial_segs))
    if mode == "showcase":
        return max(6, r0), profile_len
    if mode == "item_game":
        return min(r0, _clamp_int(r0 * 0.70, 16, 28)), min(profile_len, 24)
    if mode == "web_item":
        return min(r0, _clamp_int(r0 * 0.30, 6, 11)), min(profile_len, 8)
    if mode == "lod0":
        return min(r0, _clamp_int(r0 * 0.85, 16, 28)), min(profile_len, 24)
    if mode == "web_ant":
        return min(r0, _clamp_int(r0 * 0.18, 4, 5)), min(profile_len, 4)
    # lod1
    return min(r0, _clamp_int(r0 * 0.34, 4, 12)), min(profile_len, 8)


def scale_torus(u_segs: int, v_segs: int) -> Tuple[int, int]:
    """Scale (u_segs, v_segs) for torus_arc."""
    mode = _ACTIVE_LOD
    if mode == "web_ant":
        u_raw, v_raw = max(4, int(u_segs)), max(3, int(v_segs))
        return min(u_raw, _clamp_int(u_raw * 0.18, 4, 5)), min(v_raw, 3)
    u0, v0 = max(6, int(u_segs)), max(4, int(v_segs))
    if mode == "showcase":
        return u0, max(6, v0)
    if mode == "item_game":
        return min(u0, _clamp_int(u0 * 0.70, 14, 24)), min(v0, max(6, min(v0, 8)))
    if mode == "web_item":
        return min(u0, _clamp_int(u0 * 0.30, 6, 10)), min(v0, 4)
    if mode == "lod0":
        return min(u0, _clamp_int(u0 * 0.85, 16, 26)), min(v0, max(6, min(v0, 10)))
    # lod1
    return min(u0, _clamp_int(u0 * 0.32, 8, 10)), min(v0, 4)


def scale_box(bevel: float, segs: int) -> Tuple[float, int]:
    """Scale (bevel, segs) for rounded_box."""
    mode = _ACTIVE_LOD
    if mode == "showcase":
        return float(bevel), max(1, int(segs))
    if mode == "item_game":
        return (0.0 if float(bevel) <= 0.003 else float(bevel)), max(1, min(int(segs), 2))
    if mode == "web_item":
        return 0.0, 1
    if mode == "lod0":
        return (0.0 if float(bevel) <= 0.003 else float(bevel)), max(1, min(int(segs), 2))
    # lod1 / web_ant
    return 0.0, 1


def scale_shell(u_segs: int, v_segs: int) -> Tuple[int, int]:
    """Scale (u_segs, v_segs) for hemisphere_shell."""
    mode = _ACTIVE_LOD
    if mode == "web_ant":
        u_raw, v_raw = max(5, int(u_segs)), max(2, int(v_segs))
        return min(u_raw, _clamp_int(u_raw * 0.18, 5, 6)), min(v_raw, 2)
    u0, v0 = max(8, int(u_segs)), max(4, int(v_segs))
    if mode == "showcase":
        return u0, v0
    if mode == "item_game":
        return min(u0, _clamp_int(u0 * 0.68, 14, 24)), min(v0, _clamp_int(v0 * 0.68, 6, 12))
    if mode == "web_item":
        return min(u0, _clamp_int(u0 * 0.28, 6, 10)), min(v0, _clamp_int(v0 * 0.30, 3, 4))
    if mode == "lod0":
        return min(u0, _clamp_int(u0 * 0.85, 16, 28)), min(v0, _clamp_int(v0 * 0.85, 8, 12))
    # lod1
    return min(u0, _clamp_int(u0 * 0.30, 8, 12)), min(v0, _clamp_int(v0 * 0.30, 3, 4))


def subsample_indices(n: int, max_len: int) -> list[int]:
    """Return evenly spaced indices keeping endpoints [0, ..., n-1] up to `max_len`."""
    if n <= max_len or max_len < 2:
        return list(range(n))
    indices = [0]
    for k in range(1, max_len - 1):
        idx = int(round(k * (n - 1) / float(max_len - 1)))
        if idx > indices[-1] and idx < n - 1:
            indices.append(idx)
    indices.append(n - 1)
    return indices


def subsample_sequence(seq: Sequence[_T], max_len: int) -> list[_T]:
    """Keep first and last entries plus evenly spaced interior entries up to `max_len`."""
    return [seq[i] for i in subsample_indices(len(seq), max_len)]
