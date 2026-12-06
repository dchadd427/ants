#!/usr/bin/env python3
"""Export compact, pixel-free animation & sprite-bounds metadata (`ANTSMETA` v1).

Reads `Original-Ants/ants.chd` (offline, read-only) and writes a compact binary
metadata archive (`assets/metadata/anim_meta.bin`) containing ONLY:
  - Table 1 sprite dimensions & names (`id`, `width`, `height`, `name` — ZERO pixels)
  - Table 3 event tags (`id`, `name`)
  - Table 4 animation sequences (`id`, `name`, flags, subitems, frame offsets/durations)

This allows the 3D engine (`--view 3d`), WebGL2 WASM build, and 3D pack builder
(`tools/ant_models/build_game_pack.py`) to run with ZERO runtime or build-time
dependency on `Original-Ants/ants.chd` or `asset_catalog/sprites/`.

Wire format (`ANTSMETA` v1, all integers little-endian):
    Header (24 bytes):
        char     magic[8]      = "ANTSMETA"
        uint32_t version       = 1
        uint32_t sprite_count
        uint32_t tag_count
        uint32_t anim_count

    Sprites[sprite_count]:
        uint32_t id
        uint32_t width
        uint32_t height
        uint16_t name_len
        uint8_t  name[name_len]

    Tags[tag_count]:
        uint32_t id
        uint16_t name_len
        uint8_t  name[name_len]

    Animations[anim_count]:
        uint32_t id
        uint32_t flag1
        uint32_t flag2
        uint32_t flag3
        uint16_t name_len
        uint8_t  name[name_len]
        uint32_t subitem_count
        SubItems[subitem_count]:
            int32_t  val1, val2
            uint32_t val3
            int32_t  box_left, box_top, box_right, box_bottom
            uint32_t flags
            uint32_t default_sp
            uint32_t frame_count
            Frames[frame_count]:
                int32_t  dx, dy
                uint32_t sprite_index
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path
from typing import Any, Dict, List, Tuple

REPO_ROOT = Path(__file__).resolve().parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools import library_guard

META_MAGIC = b"ANTSMETA"
META_VERSION = 1

DEFAULT_CHD = REPO_ROOT / "Original-Ants" / "ants.chd"
DEFAULT_OUT = REPO_ROOT / "assets" / "metadata" / "anim_meta.bin"


def _read_cstr(buf: bytes, pos: int, length: int) -> str:
    raw = buf[pos : pos + length]
    return raw.rstrip(b"\x00").decode("latin-1")


def parse_chd_metadata(chd_bytes: bytes) -> Dict[str, Any]:
    """Parse Table 1 dims/names, Table 3 tags, and Table 4 animations from ants.chd."""
    if len(chd_bytes) < 28:
        raise ValueError("CHD buffer too small")
    version, _ts, t1_off, t2_off, t3_off, t4_off, pal_bytes = struct.unpack_from("<7I", chd_bytes, 0)
    if version < 9 or pal_bytes != 1024 or t1_off != 28 + pal_bytes:
        raise ValueError(f"Unexpected CHD header (version={version}, pal={pal_bytes}, t1={t1_off})")
    if not (t1_off < t2_off < t3_off < t4_off < len(chd_bytes)):
        raise ValueError("Invalid CHD table offsets")

    # Table 1: sprite dimensions & names only (pixel payloads are intentionally discarded)
    sp_count = struct.unpack_from("<I", chd_bytes, t1_off)[0]
    sp_offsets = struct.unpack_from(f"<{sp_count}I", chd_bytes, t1_off + 4)
    sprites: List[Dict[str, Any]] = []
    for i, off in enumerate(sp_offsets):
        _pitch, w, h, fn_len = struct.unpack_from("<4I", chd_bytes, off)
        name = _read_cstr(chd_bytes, off + 16, fn_len)
        sprites.append({"id": i, "width": int(w), "height": int(h), "name": name})

    # Table 3: event tags
    max_tag_id = struct.unpack_from("<I", chd_bytes, t3_off)[0]
    pos = t3_off + 4
    tags: List[Dict[str, Any]] = []
    while pos + 8 <= len(chd_bytes) and len(tags) < 4:
        tag_id, name_len = struct.unpack_from("<2I", chd_bytes, pos)
        pos += 8
        name = _read_cstr(chd_bytes, pos, name_len)
        pos += name_len
        tags.append({"id": int(tag_id), "name": name})
        if tag_id == max_tag_id:
            break

    # Table 4: animation sequences
    anim_count = struct.unpack_from("<I", chd_bytes, t4_off)[0]
    anim_offsets = struct.unpack_from(f"<{anim_count}I", chd_bytes, t4_off + 4)
    animations: List[Dict[str, Any]] = []
    for i, off in enumerate(anim_offsets):
        p = off
        name_len = struct.unpack_from("<I", chd_bytes, p)[0]
        p += 4
        name = _read_cstr(chd_bytes, p, name_len)
        p += name_len
        flag1, flag2, flag3, sub_count = struct.unpack_from("<4I", chd_bytes, p)
        p += 16
        subitems: List[Dict[str, Any]] = []
        for _ in range(sub_count):
            v1, v2, v3, bl, bt, br, bb, flags, default_sp, frame_count = struct.unpack_from("<iiIiiiiIII", chd_bytes, p)
            p += 40
            frames: List[Dict[str, int]] = []
            for _ in range(frame_count):
                dx, dy, sp_idx = struct.unpack_from("<iiI", chd_bytes, p)
                p += 12
                frames.append({"dx": int(dx), "dy": int(dy), "sprite_index": int(sp_idx)})
            subitems.append(
                {
                    "val1": int(v1),
                    "val2": int(v2),
                    "val3": int(v3),
                    "box_left": int(bl),
                    "box_top": int(bt),
                    "box_right": int(br),
                    "box_bottom": int(bb),
                    "flags": int(flags),
                    "default_sp": int(default_sp),
                    "frames": frames,
                }
            )
        animations.append(
            {
                "id": i,
                "name": name,
                "flag1": int(flag1),
                "flag2": int(flag2),
                "flag3": int(flag3),
                "subitems": subitems,
            }
        )

    return {"sprites": sprites, "tags": tags, "animations": animations}


def encode_anim_meta(meta: Dict[str, Any]) -> bytes:
    """Serialize metadata dict to deterministic ANTSMETA v1 binary."""
    sprites = meta["sprites"]
    tags = meta["tags"]
    anims = meta["animations"]
    parts: List[bytes] = [
        struct.pack("<8sIIII", META_MAGIC, META_VERSION, len(sprites), len(tags), len(anims))
    ]
    for sp in sprites:
        nb = sp["name"].encode("utf-8")
        parts.append(struct.pack("<IIIH", sp["id"], sp["width"], sp["height"], len(nb)))
        parts.append(nb)
    for tag in tags:
        nb = tag["name"].encode("utf-8")
        parts.append(struct.pack("<IH", tag["id"], len(nb)))
        parts.append(nb)
    for anim in anims:
        nb = anim["name"].encode("utf-8")
        subs = anim["subitems"]
        parts.append(struct.pack("<IIIIH", anim["id"], anim["flag1"], anim["flag2"], anim["flag3"], len(nb)))
        parts.append(nb)
        parts.append(struct.pack("<I", len(subs)))
        for sub in subs:
            frames = sub["frames"]
            parts.append(
                struct.pack(
                    "<iiIiiiiIII",
                    sub["val1"],
                    sub["val2"],
                    sub["val3"],
                    sub["box_left"],
                    sub["box_top"],
                    sub["box_right"],
                    sub["box_bottom"],
                    sub["flags"],
                    sub["default_sp"],
                    len(frames),
                )
            )
            for fr in frames:
                parts.append(struct.pack("<iiI", fr["dx"], fr["dy"], fr["sprite_index"]))
    return b"".join(parts)


def read_anim_meta(path: Path) -> Dict[str, Any]:
    """Decode ANTSMETA v1 binary into Python dicts matching Table 1/3/4 metadata."""
    data = Path(path).read_bytes()
    if len(data) < 24:
        raise ValueError("anim_meta.bin truncated")
    magic, version, sp_count, tag_count, anim_count = struct.unpack_from("<8sIIII", data, 0)
    if magic != META_MAGIC or version != META_VERSION:
        raise ValueError(f"Unsupported anim_meta header: magic={magic!r}, version={version}")
    pos = 24
    sprites: List[Dict[str, Any]] = []
    for _ in range(sp_count):
        sid, w, h, nlen = struct.unpack_from("<IIIH", data, pos)
        pos += 14
        name = data[pos : pos + nlen].decode("utf-8")
        pos += nlen
        sprites.append({"id": sid, "width": w, "height": h, "name": name})
    tags: List[Dict[str, Any]] = []
    for _ in range(tag_count):
        tid, nlen = struct.unpack_from("<IH", data, pos)
        pos += 6
        name = data[pos : pos + nlen].decode("utf-8")
        pos += nlen
        tags.append({"id": tid, "name": name})
    animations: List[Dict[str, Any]] = []
    for _ in range(anim_count):
        aid, f1, f2, f3, nlen = struct.unpack_from("<IIIIH", data, pos)
        pos += 18
        name = data[pos : pos + nlen].decode("utf-8")
        pos += nlen
        sub_count = struct.unpack_from("<I", data, pos)[0]
        pos += 4
        subitems: List[Dict[str, Any]] = []
        for _ in range(sub_count):
            v1, v2, v3, bl, bt, br, bb, flags, dsp, fr_count = struct.unpack_from("<iiIiiiiIII", data, pos)
            pos += 40
            frames: List[Dict[str, int]] = []
            for _ in range(fr_count):
                dx, dy, sp_idx = struct.unpack_from("<iiI", data, pos)
                pos += 12
                frames.append({"dx": dx, "dy": dy, "sprite_index": sp_idx})
            subitems.append(
                {
                    "val1": v1,
                    "val2": v2,
                    "val3": v3,
                    "box_left": bl,
                    "box_top": bt,
                    "box_right": br,
                    "box_bottom": bb,
                    "flags": flags,
                    "default_sp": dsp,
                    "frames": frames,
                }
            )
        animations.append(
            {
                "id": aid,
                "name": name,
                "flag1": f1,
                "flag2": f2,
                "flag3": f3,
                "subitems": subitems,
            }
        )
    if pos != len(data):
        raise ValueError(f"Trailing bytes in anim_meta.bin: {len(data) - pos}")
    return {"sprites": sprites, "tags": tags, "animations": animations}


def main(argv: List[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Export pixel-free ANTSMETA v1 binary metadata.")
    ap.add_argument("--chd", type=Path, default=DEFAULT_CHD)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = ap.parse_args(argv)

    library_guard.require_writable(str(args.out), inputs=[str(args.chd)])
    meta = parse_chd_metadata(args.chd.read_bytes())
    payload = encode_anim_meta(meta)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(payload)

    # Round-trip self-check
    rt = read_anim_meta(args.out)
    assert len(rt["sprites"]) == len(meta["sprites"]) == 2794
    assert len(rt["tags"]) == len(meta["tags"]) == 4
    assert len(rt["animations"]) == len(meta["animations"]) == 1344
    print(
        f"[export_anim_meta] Wrote {args.out} ({len(payload):,} bytes): "
        f"{len(rt['sprites'])} sprite dims, {len(rt['tags'])} tags, {len(rt['animations'])} animations (0 pixels)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
