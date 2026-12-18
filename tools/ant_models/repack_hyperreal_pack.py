#!/usr/bin/env python3
"""Repack upgraded hyperreal GLBs into a size-capped, triangle-budgeted ANTS3DPK v1 model pack (Phase 5.6).

Phase 5.6 adds a per-model triangle budget (meshoptimizer decimation, see ``glb_decimate.py``): hero ants get a
``--ant-lod0-tris`` main model and a much leaner ``--ant-lod1-tris`` model (zoomed-out view and shadow pass), hero
props/anthills/foods get a few thousand triangles (normal maps carry the fine surface detail at RTS zoom) and
repeated flora/rocks/clutter a lean count. Requires ``pip install meshoptimizer``; use ``--no-decimate`` for 5.5 output.

Reads an existing pack directory (``ants_3d.pack``, ``items_3d.pack``, ``manifest_3d.json`` plus the
terrain/texture packs), refreshes entries from a directory of master GLB exports, and writes a new pack
directory in which every embedded PNG larger than a resolution cap is downscaled *during packing only*.
Master GLB exports are never modified.

* Props / foods / flora: embedded textures capped at ``--item-cap`` (default 256 px).
* Hero ants and anthills: embedded textures capped at ``--hero-cap`` (default 512 px).

The runtime resamples every material layer into a 256 px texture array (``TextureLibrary3D::kArrayTexSize``),
so these caps lose no on-screen detail.

Usage::

    python tools/ant_models/repack_hyperreal_pack.py --src-pack <dir> --exports <dir> --out <dir>
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import shutil
import struct
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from typing import Dict, List, Optional, Tuple

from PIL import Image

MAGIC = b"ANTS3DPK"
HERO_ANTS = ("bomber", "combat", "fire", "swimmer", "thief", "worker")
HERO_ITEM_STEMS = ("blackhill", "bluehill", "greenhill", "redhill")

# Export stem (``hyper_<stem>.glb``) -> pack item id prefix rules for numbered variants.
_NUMBERED = {
    "burger_s": "fdburgr", "cereal_s": "fdcer", "chicken_s": "fdchick", "choc_s": "fdchoc",
    "cola_s": "fdcola", "corndog_s": "fdcornd", "crakr_s": "fdcrakr", "cracker_cheese_s": "fdcraks",
    "eggs_s": "fdeggs", "fish_s": "fdfish", "frl_s": "fdfrl", "gumw_s": "fdgumw", "jelo_s": "fdjelo",
    "lollipop_s": "fdsuckr", "pizza_s": "fdpizz", "potted_meat_s": "fdpmeat", "pretzel_s": "fdpretz",
    "skit_s": "fdskit", "twink_s": "fdtwink",
}
_EXPLICIT = {
    "bigrock": ["bigrock2"], "grass_tall": ["grassbig1"], "pen_cap": ["pencal1"],
    "pizza_tube": ["pizzatube"], "flower_dropper": ["dflower1"], "sour_rings": ["fdfrl1"],
    "bridge_s1": ["bridge1"], "bridge_s2": ["bridge2"], "bridge_s3": ["bridge3"],
    "bridge_s4": ["bridge4"], "bridge_s5": ["bridge4b"],
    "clover_patch": ["clover1", "clover2", "clover3", "clover4", "clovers"],
    "blackhill": ["BLACKHILL"], "bluehill": ["BLUEHILL"], "greenhill": ["GREENHILL"], "redhill": ["REDHILL"],
}


def align(n: int, a: int = 8) -> int:
    return (n + a - 1) & ~(a - 1)


def read_pack(path: Path) -> List[Tuple[str, bytes]]:
    raw = path.read_bytes()
    magic, ver, count = struct.unpack_from("<8sII", raw, 0)
    if magic != MAGIC or ver != 1:
        raise ValueError(f"{path}: not an ANTS3DPK v1 pack")
    pos, out = 16, []
    for _ in range(count):
        nlen, off, sz = struct.unpack_from("<IQQ", raw, pos)
        pos += 52
        out.append((raw[pos:pos + nlen].decode("utf-8"), raw[off:off + sz]))
        pos += nlen
    return out


def write_pack(path: Path, entries: Dict[str, bytes]) -> Tuple[int, str]:
    """Write a deterministic, payload-deduplicated pack; returns (size, sha256 hex)."""
    items = sorted(entries.items(), key=lambda kv: kv[0])
    toc_size = 16 + sum(52 + len(n.encode("utf-8")) for n, _ in items)
    cur = align(toc_size)
    toc = bytearray(struct.pack("<8sII", MAGIC, 1, len(items)))
    seen: Dict[bytes, int] = {}
    writes: List[Tuple[int, bytes]] = []
    for name, payload in items:
        nb = name.encode("utf-8")
        digest = hashlib.sha256(payload).digest()
        if digest not in seen:
            seen[digest] = cur
            writes.append((cur, payload))
            cur = align(cur + len(payload))
        toc += struct.pack("<IQQ", len(nb), seen[digest], len(payload)) + digest + nb
    h = hashlib.sha256()
    pos = 0
    with open(path, "wb") as f:
        def emit(b: bytes) -> None:
            nonlocal pos
            f.write(b)
            h.update(b)
            pos += len(b)
        emit(bytes(toc))
        for off, payload in writes:
            emit(b"\x00" * (off - pos))
            emit(payload)
    return pos, h.hexdigest()


def parse_glb(data: bytes) -> Tuple[dict, bytes]:
    magic, _ver, _length = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67:
        raise ValueError("not a GLB")
    jl, jt = struct.unpack_from("<II", data, 12)
    doc = json.loads(data[20:20 + jl])
    bl, _bt = struct.unpack_from("<II", data, 20 + jl)
    return doc, data[28 + jl:28 + jl + bl]


def build_glb(doc: dict, binary: bytes) -> bytes:
    js = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    js += b" " * (-len(js) % 4)
    binary += b"\x00" * (-len(binary) % 4)
    total = 12 + 8 + len(js) + 8 + len(binary)
    return (struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js +
            struct.pack("<II", len(binary), 0x004E4942) + binary)


def check_bomber_walk(doc: dict, binary: bytes) -> None:
    """Reject double-stride exports before they reach either pack."""
    for name in ("Walk", "CarryWalk"):
        clip = next(a for a in doc["animations"] if a["name"] == name)
        channel = next(c for c in clip["channels"] if c["target"]["path"] == "translation"
                       and doc["nodes"][c["target"]["node"]]["name"] == "Move_leg_mid_right_pad")
        sampler = clip["samplers"][channel["sampler"]]
        time = doc["accessors"][sampler["input"]]
        pos = doc["accessors"][sampler["output"]]
        if (time["count"] != 145 or pos["count"] != 145 or pos["componentType"] != 5126
                or abs(time["max"][0] - 0.6) > 1e-5):
            raise ValueError(f"Bomber {name} requires 145 keys in 0.6 seconds")
        view = doc["bufferViews"][pos["bufferView"]]
        offset = view.get("byteOffset", 0) + pos.get("byteOffset", 0)
        z = [struct.unpack_from("<f", binary, offset + i * view.get("byteStride", 12) + 8)[0]
             for i in range(pos["count"])]
        mid = sum(z[:-1]) / (len(z) - 1)
        if sum(a <= mid < b for a, b in zip(z, z[1:])) != 1 or abs(z[0] - z[-1]) >= 1e-4:
            raise ValueError(f"Bomber {name} must loop a single stride")


def shrink_png(png: bytes, cap: int) -> bytes:
    """Return ``png`` unchanged if within ``cap``; otherwise a LANCZOS-downscaled re-encode."""
    im = Image.open(io.BytesIO(png))
    w, h = im.size
    if max(w, h) <= cap:
        return png
    scale = cap / float(max(w, h))
    nw, nh = max(1, round(w * scale)), max(1, round(h * scale))
    if im.mode not in ("RGB", "RGBA", "L"):
        im = im.convert("RGBA")
    im = im.resize((nw, nh), Image.Resampling.LANCZOS)
    out = io.BytesIO()
    im.save(out, format="PNG", optimize=True, compress_level=9)
    smaller = out.getvalue()
    return smaller if len(smaller) < len(png) else png


def cap_glb_textures(data: bytes, cap: int) -> bytes:
    doc, binary = parse_glb(data)
    images = doc.get("images", [])
    if not images:
        return data
    replace: Dict[int, bytes] = {}
    cache: Dict[bytes, bytes] = {}
    for img in images:
        bv = img.get("bufferView")
        if bv is None or img.get("mimeType") != "image/png":
            continue
        view = doc["bufferViews"][bv]
        start = view.get("byteOffset", 0)
        png = binary[start:start + view["byteLength"]]
        key = hashlib.sha256(png).digest()
        if key not in cache:
            cache[key] = shrink_png(png, cap)
        if cache[key] is not png and len(cache[key]) != len(png):
            replace[bv] = cache[key]
    if not replace:
        return data
    out = bytearray()
    for i, view in enumerate(doc["bufferViews"]):
        if view.get("buffer", 0) != 0:
            raise ValueError("multi-buffer GLB unsupported")
        start = view.get("byteOffset", 0)
        blob = replace.get(i, binary[start:start + view["byteLength"]])
        out += b"\x00" * (-len(out) % 4)
        view["byteOffset"] = len(out)
        view["byteLength"] = len(blob)
        out += blob
    doc["buffers"][0]["byteLength"] = len(out)
    return build_glb(doc, bytes(out))


def _job(args: Tuple[str, bytes, int, int]) -> Tuple[str, bytes]:
    name, data, cap, tris = args
    if tris > 0:
        import glb_decimate  # imported lazily so ``--no-decimate`` needs no meshoptimizer
        data = glb_decimate.decimate_glb(data, tris, max_error=0.35 if tris <= 5000 else 0.2)
    return name, cap_glb_textures(data, cap)


_FLORA = ("grass", "clover", "flower", "leaf", "plant", "ivy", "stick", "mush", "rock", "pin", "papclp", "lily",
          "jacks", "screw", "bolt", "broken", "botcap", "cray", "wallup", "twig", "pebble", "stone")


def item_tri_budget(name: str, args) -> int:
    """Triangle budget for a pack item entry (0 = leave untouched)."""
    stem = Path(name).stem.lower()
    if stem in HERO_ITEM_STEMS:
        return args.hill_tris
    if stem.startswith("fd") or stem.startswith("pu_"):
        return args.food_tris
    if any(stem.startswith(f) or stem.startswith(f.upper()) for f in _FLORA):
        return args.flora_tris
    return args.prop_tris


def _tri_count(data: bytes) -> int:
    doc, _ = parse_glb(data)
    n = 0
    for mesh in doc.get("meshes", []):
        for prim in mesh.get("primitives", []):
            if "indices" in prim:
                n += doc["accessors"][prim["indices"]]["count"] // 3
    return n


def aabb_footprint(data: bytes) -> Optional[float]:
    doc, _ = parse_glb(data)
    lo, hi = [1e9] * 3, [-1e9] * 3
    for mesh in doc.get("meshes", []):
        for prim in mesh.get("primitives", []):
            idx = prim.get("attributes", {}).get("POSITION")
            if idx is None:
                continue
            acc = doc["accessors"][idx]
            if "min" in acc and "max" in acc:
                for k in range(3):
                    lo[k], hi[k] = min(lo[k], acc["min"][k]), max(hi[k], acc["max"][k])
    return None if lo[0] > hi[0] else max(hi[0] - lo[0], hi[2] - lo[2], 1e-4)


def item_targets(exports: Path, pack_names: set) -> Dict[str, Path]:
    """Map pack item entry names (``x.glb``) to the export that should refresh them."""
    targets: Dict[str, Path] = {}
    for path in sorted(exports.glob("hyper_*.glb")):
        stem = path.stem[len("hyper_"):]
        if stem.endswith("_pbr"):
            continue
        ids: List[str] = list(_EXPLICIT.get(stem, []))
        for prefix, dest in _NUMBERED.items():
            if stem.startswith(prefix) and stem[len(prefix):].isdigit():
                ids.append(f"{dest}{stem[len(prefix):]}")
        if not ids:
            ids = [stem]
        for ident in ids:
            if f"{ident}.glb" in pack_names:
                targets[f"{ident}.glb"] = path
    return targets


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src-pack", type=Path, required=True, help="existing pack dir to start from")
    ap.add_argument("--exports", type=Path, required=True, help="master hyperreal GLB export dir (read only)")
    ap.add_argument("--out", type=Path, required=True, help="new pack dir")
    ap.add_argument("--item-cap", type=int, default=256)
    ap.add_argument("--hero-cap", type=int, default=512)
    ap.add_argument("--budget-mb", type=float, default=450.0, help="fail if items_3d.pack exceeds this")
    ap.add_argument("--no-decimate", action="store_true", help="skip triangle decimation (Phase 5.5 behaviour)")
    ap.add_argument("--ant-lod0-tris", type=int, default=14000)
    ap.add_argument("--ant-lod1-tris", type=int, default=4000)
    ap.add_argument("--hill-tris", type=int, default=10000)
    ap.add_argument("--food-tris", type=int, default=6000)
    ap.add_argument("--prop-tris", type=int, default=5000)
    ap.add_argument("--flora-tris", type=int, default=3000)
    ap.add_argument("--jobs", type=int, default=4)
    args = ap.parse_args(argv)
    if args.out.resolve() == args.src_pack.resolve() or args.exports.resolve() in args.out.resolve().parents:
        raise SystemExit("--out must differ from --src-pack and must not live inside --exports")
    args.out.mkdir(parents=True, exist_ok=True)
    for fn in ("terrain_3d.pack", "textures_3d.pack"):
        shutil.copy2(args.src_pack / fn, args.out / fn)

    # --- ants (6 hero classes, lod0/lod1 share one payload) ---
    ants: Dict[str, bytes] = {}
    for cls in HERO_ANTS:
        data = (args.exports / f"hyper_ant_{cls}_pbr.glb").read_bytes()
        if cls in ("bomber", "fire"):
            doc, binary = parse_glb(data)
            if cls == "bomber":
                check_bomber_walk(doc, binary)
            # The mobile texture pass must preserve the fitted band and gait keys.
            doc["asset"].setdefault("extras", {})["preserveAntRig"] = True
            data = build_glb(doc, binary)
        ants[f"ant_{cls}_lod0.glb"] = ants[f"ant_{cls}_lod1.glb"] = data

    # --- items ---
    items = dict(read_pack(args.src_pack / "items_3d.pack"))
    metrics_key = next(k for k in items if k.endswith(".json"))
    metrics = json.loads(items[metrics_key])
    mdict = metrics["items"] if "items" in metrics else metrics
    refreshed = 0
    for entry, path in item_targets(args.exports, set(items)).items():
        new = path.read_bytes()
        old_fp, new_fp = aabb_footprint(items[entry]), aabb_footprint(new)
        key = entry[:-4].lower()
        if old_fp and new_fp and key in mdict and abs(new_fp / old_fp - 1.0) > 0.02:
            # Preserve the on-map footprint when the new model's bounds differ.
            mdict[key]["scale"] = round(float(mdict[key].get("scale", 1.0)) * old_fp / new_fp, 4)
            print(f"[refit] {entry}: footprint x{new_fp / old_fp:.3f} -> scale {mdict[key]['scale']}")
        items[entry] = new
        refreshed += 1
    items[metrics_key] = json.dumps(metrics, separators=(",", ":")).encode("utf-8")
    print(f"[items] refreshed {refreshed} entries from {args.exports.name}")

    # --- texture caps (unique payloads only) ---
    def cap_for(name: str, hero: bool) -> int:
        return args.hero_cap if hero or Path(name).stem.lower() in HERO_ITEM_STEMS else args.item_cap

    def tris_for(name: str, hero: bool) -> int:
        if args.no_decimate:
            return 0
        if hero:
            return args.ant_lod1_tris if name.endswith("_lod1.glb") else args.ant_lod0_tris
        return item_tri_budget(name, args)

    jobs: Dict[bytes, Tuple[str, bytes, int, int]] = {}
    plan: Dict[str, Tuple[bytes, int]] = {}
    for table, hero in ((ants, True), (items, False)):
        for name, data in table.items():
            if not name.endswith(".glb"):
                continue
            cap = cap_for(name, hero)
            tris = tris_for(name, hero)
            digest = hashlib.sha256(data).digest() + cap.to_bytes(2, "big") + tris.to_bytes(4, "big")
            plan[f"{'a' if hero else 'i'}:{name}"] = (digest, cap)
            jobs.setdefault(digest, (name, data, cap, tris))
    print(f"[cap] {len(jobs)} unique GLB payloads -> item<={args.item_cap}px hero<={args.hero_cap}px "
          f"decimate={'off' if args.no_decimate else 'on'}")
    results: Dict[bytes, bytes] = {}
    with ProcessPoolExecutor(max_workers=args.jobs) as pool:
        for (digest, _job_args), (name, out) in zip(jobs.items(), pool.map(_job, jobs.values(), chunksize=1)):
            results[digest] = out
            tri_note = ""
            if not args.no_decimate:
                tri_note = f"  tris {_tri_count(_job_args[1]):>7d} -> {_tri_count(out):>6d}"
            print(f"  {name:28s} {len(_job_args[1]) / 1e6:7.2f} -> {len(out) / 1e6:7.2f} MB{tri_note}", flush=True)
    for table, tag in ((ants, "a"), (items, "i")):
        for name in list(table):
            if name.endswith(".glb"):
                table[name] = results[plan[f"{tag}:{name}"][0]]

    if not args.no_decimate:
        a_tris = sum(_tri_count(v) for k, v in ants.items() if k.endswith(".glb"))
        i_tris = sum(_tri_count(v) for k, v in items.items() if k.endswith(".glb"))
        print(f"[tris] ants {a_tris:,} | items {i_tris:,} (sum over entries)")
    ants_size, ants_sha = write_pack(args.out / "ants_3d.pack", ants)
    items_size, items_sha = write_pack(args.out / "items_3d.pack", items)
    manifest = json.loads((args.src_pack / "manifest_3d.json").read_text(encoding="utf-8"))
    for key, (size, sha) in (("ants_3d", (ants_size, ants_sha)), ("items_3d", (items_size, items_sha))):
        manifest["packs"][key].update({"sha256": sha, "bytes": size, "raw_bytes": size})
    (args.out / "manifest_3d.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"[pack] ants_3d.pack {ants_size / 2**20:.1f} MiB | items_3d.pack {items_size / 2**20:.1f} MiB")
    if items_size / 1e6 > args.budget_mb:
        print(f"ERROR: items_3d.pack exceeds {args.budget_mb} MB budget", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
