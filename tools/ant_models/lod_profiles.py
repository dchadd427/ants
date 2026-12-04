"""Procedural LOD tessellation profile state and segment-scaling helpers.

Pure-stdlib safe on import. Default profile is `"showcase"`, which is a strict
no-op so `/test_3d/` showcase models and existing tests stay 100% bit-identical.

Supported profiles:
  - "showcase"  : full turntable sculpture density (default, unchanged)
  - "lod0"      : game close-up ant LOD (target 2,200 - 3,000 tris/ant)
  - "lod1"      : game distant ant LOD (target 650 - 950 tris/ant)
  - "item_game" : game runtime map item LOD (crisp silhouettes, compact pack)
"""
from __future__ import annotations

import contextlib
from typing import Iterator, Optional, Sequence, Tuple, TypeVar

LOD_PROFILES: Tuple[str, ...] = ("showcase", "lod0", "lod1", "item_game")
_ACTIVE_LOD: str = "showcase"
_T = TypeVar("_T")


def normalize_lod(lod: Optional[str]) -> str:
    """Validate and normalize an LOD profile name."""
    mode = "showcase" if lod is None else str(lod).strip().lower()
    if mode not in LOD_PROFILES:
        raise ValueError(f"Unknown lod {lod!r}; expected one of: {', '.join(LOD_PROFILES)}")
    return mode


def get_lod() -> str:
    """Return the currently active LOD profile name."""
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
    """Scale (u_segs, v_segs) for superellipsoid / sphere / ellipsoid."""
    mode = _ACTIVE_LOD
    if mode == "showcase":
        return max(6, int(u_segs)), max(4, int(v_segs))
    if mode == "item_game":
        return _clamp_int(u_segs * 0.30, 6, 10), _clamp_int(v_segs * 0.30, 4, 7)
    if mode == "lod0":
        return _clamp_int(u_segs * 0.28, 6, 10), _clamp_int(v_segs * 0.28, 3, 6)
    # lod1
    return _clamp_int(u_segs * 0.18, 5, 7), _clamp_int(v_segs * 0.20, 3, 4)


def scale_tube(
    radial_segs: int,
    smooth_subdiv: int,
    cap_rings: int,
    point_count: int,
) -> Tuple[int, int, int]:
    """Scale (radial_segs, smooth_subdiv, cap_rings) for swept_tube / curved_tube."""
    mode = _ACTIVE_LOD
    if mode == "showcase":
        return max(5, int(radial_segs)), int(smooth_subdiv), max(2, int(cap_rings))
    if mode == "item_game":
        r = _clamp_int(radial_segs * 0.36, 5, 7)
        s = 0 if (smooth_subdiv > 0 and point_count >= 5) else (2 if smooth_subdiv > 0 else 0)
        return r, s, 1
    if mode == "lod0":
        r = _clamp_int(radial_segs * 0.40, 5, 6)
        s = 0 if (smooth_subdiv > 0 and point_count >= 3) else (2 if smooth_subdiv > 0 else 0)
        return r, s, 1
    # lod1
    r = _clamp_int(radial_segs * 0.30, 4, 5)
    s = 0
    return r, s, 1


def scale_lathe(radial_segs: int, profile_len: int) -> Tuple[int, int]:
    """Return (scaled_radial_segs, max_profile_points) for lathe."""
    mode = _ACTIVE_LOD
    if mode == "showcase":
        return max(6, int(radial_segs)), profile_len
    if mode == "item_game":
        return _clamp_int(radial_segs * 0.32, 6, 10), min(profile_len, 10)
    if mode == "lod0":
        return _clamp_int(radial_segs * 0.30, 6, 10), min(profile_len, 8)
    # lod1
    return _clamp_int(radial_segs * 0.20, 5, 7), min(profile_len, 6)


def scale_torus(u_segs: int, v_segs: int) -> Tuple[int, int]:
    """Scale (u_segs, v_segs) for torus_arc."""
    mode = _ACTIVE_LOD
    if mode == "showcase":
        return max(6, int(u_segs)), max(6, int(v_segs))
    if mode == "item_game":
        return _clamp_int(u_segs * 0.34, 6, 10), 4
    if mode == "lod0":
        return _clamp_int(u_segs * 0.32, 6, 10), 4
    # lod1
    return _clamp_int(u_segs * 0.22, 6, 7), 4


def scale_box(bevel: float, segs: int) -> Tuple[float, int]:
    """Scale (bevel, segs) for rounded_box."""
    mode = _ACTIVE_LOD
    if mode == "showcase":
        return float(bevel), max(1, int(segs))
    if mode == "item_game":
        return (0.0 if float(bevel) <= 0.018 else float(bevel)), 1
    if mode == "lod0":
        return 0.0, 1
    # lod1
    return 0.0, 1


def scale_shell(u_segs: int, v_segs: int) -> Tuple[int, int]:
    """Scale (u_segs, v_segs) for hemisphere_shell."""
    mode = _ACTIVE_LOD
    if mode == "showcase":
        return max(8, int(u_segs)), max(4, int(v_segs))
    if mode == "item_game":
        return _clamp_int(u_segs * 0.34, 8, 12), _clamp_int(v_segs * 0.34, 3, 6)
    if mode == "lod0":
        return _clamp_int(u_segs * 0.22, 6, 12), _clamp_int(v_segs * 0.22, 2, 4)
    # lod1
    return _clamp_int(u_segs * 0.18, 6, 8), _clamp_int(v_segs * 0.20, 2, 3)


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
