#!/usr/bin/env python3
"""Compile the SDL_GPU shaders into embedded byte arrays (Epic #339 Stage 2).

2D (Milestone A): src/ants_app/shaders/gpu2d.hlsl + gpu2d.metal -> src/ants_app/gpu2d_shaders.inc
3D (Milestone B): src/ants_app/shaders/gpu3d_*.hlsl            -> src/ants_app/render3d/gpu3d_shaders/<entry>.inc
                  (one generated file per shader, each under the production-file size cap) + gpu3d_shaders.inc (index)

Windows SDK / Vulkan SDK `dxc` produces deterministic DXIL (Direct3D 12) and SPIR-V (Vulkan) blobs.
The 2D MSL (Metal) source is hand-written; the 3D MSL is generated from the SPIR-V by `spirv-cross`
(`--msl-decoration-binding`, so SPIR-V binding N becomes MSL texture/sampler/buffer index N, which is
exactly SDL_GPU's Metal slot convention). Set ANTS_DXC / ANTS_SPIRV_CROSS to pick specific binaries.

Usage: python3 tools/compile_gpu_shaders.py [--only 2d|3d]
"""

from __future__ import annotations

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SHADER_DIR = REPO / "src" / "ants_app" / "shaders"
OUT_INC_2D = REPO / "src" / "ants_app" / "gpu2d_shaders.inc"
OUT_INC_3D = REPO / "src" / "ants_app" / "render3d" / "gpu3d_shaders.inc"
# 32 bytes per line keeps the largest generated 3D file (the FSR 1 composite) well under the production-file line cap.
BYTES_PER_LINE_3D = 32
OUT_DIR_3D = REPO / "src" / "ants_app" / "render3d" / "gpu3d_shaders"

# DXIL ignores the [[vk::...]] attributes by design; everything else stays a hard error (-WX).
DXIL_FLAGS = ["-Qstrip_debug", "-Qstrip_reflect", "-Wno-ignored-attributes"]
SPIRV_FLAGS = ["-spirv", "-fspv-target-env=vulkan1.0"]

# (C++ identifier stem, HLSL file, entry point, stage)  -- order defines Gpu3DShaderId.
SHADERS_3D = [
    ("TerrainVs",        "gpu3d_terrain.hlsl",   "vs_terrain",        "vs"),
    ("TerrainShadowVs",  "gpu3d_terrain.hlsl",   "vs_terrain_shadow", "vs"),
    ("TerrainPs",        "gpu3d_terrain.hlsl",   "ps_terrain",        "ps"),
    ("ModelVs",          "gpu3d_pbr.hlsl",       "vs_model",          "vs"),
    ("ModelShadowVs",    "gpu3d_pbr.hlsl",       "vs_model_shadow",   "vs"),
    ("ModelPs",          "gpu3d_pbr.hlsl",       "ps_model",          "ps"),
    ("DepthOnlyPs",      "gpu3d_depth.hlsl",     "ps_depth_only",     "ps"),
    ("WaterVs",          "gpu3d_fx.hlsl",        "vs_water",          "vs"),
    ("WaterPs",          "gpu3d_fx.hlsl",        "ps_water",          "ps"),
    ("BillboardVs",      "gpu3d_fx.hlsl",        "vs_billboard",      "vs"),
    ("BillboardPs",      "gpu3d_fx.hlsl",        "ps_billboard",      "ps"),
    ("DiscVs",           "gpu3d_fx.hlsl",        "vs_disc",           "vs"),
    ("DiscPs",           "gpu3d_fx.hlsl",        "ps_disc",           "ps"),
    ("BeamVs",           "gpu3d_fx.hlsl",        "vs_beam",           "vs"),
    ("BeamPs",           "gpu3d_fx.hlsl",        "ps_beam",           "ps"),
    ("FullscreenVs",     "gpu3d_composite.hlsl", "vs_fullscreen",     "vs"),
    ("CompositeEasuPs",  "gpu3d_composite.hlsl", "ps_composite_easu", "ps"),
    ("CompositeBlitPs",  "gpu3d_composite.hlsl", "ps_composite_blit", "ps"),
    ("SkyPs",            "gpu3d_sky.hlsl",       "ps_sky",            "ps"),
]


def find_dxc() -> str:
    env_dxc = os.environ.get("ANTS_DXC", "").strip()
    if env_dxc and pathlib.Path(env_dxc).is_file():
        return env_dxc
    found = shutil.which("dxc")
    if found:
        return found
    kits = pathlib.Path(r"C:\Program Files (x86)\Windows Kits\10\bin")
    if kits.is_dir():
        candidates = sorted(kits.glob("*/x64/dxc.exe"), reverse=True)
        if candidates:
            return str(candidates[0])
    raise SystemExit("dxc not found in PATH or Windows 10/11 SDK")


def find_spirv_cross() -> str:
    env_spvc = os.environ.get("ANTS_SPIRV_CROSS", "").strip()
    if env_spvc and pathlib.Path(env_spvc).is_file():
        return env_spvc
    found = shutil.which("spirv-cross")
    if found:
        return found
    raise SystemExit("spirv-cross not found: set ANTS_SPIRV_CROSS or add it to PATH (needed for the 3D MSL)")


def compile_blob(dxc: str, hlsl: pathlib.Path, entry: str, target: str, extra: list[str]) -> bytes:
    with tempfile.TemporaryDirectory() as td:
        out_path = pathlib.Path(td) / f"{entry}.bin"
        cmd = [dxc, "-E", entry, "-T", target, "-O3", "-WX", "-I", str(SHADER_DIR), *extra,
               "-Fo", str(out_path), str(hlsl)]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise SystemExit(f"dxc failed ({hlsl.name}:{entry} {target}):\n{res.stdout}\n{res.stderr}")
        return out_path.read_bytes()


def spirv_to_msl(spvc: str, spirv: bytes, entry: str) -> bytes:
    with tempfile.TemporaryDirectory() as td:
        in_path = pathlib.Path(td) / f"{entry}.spv"
        in_path.write_bytes(spirv)
        cmd = [spvc, str(in_path), "--msl", "--msl-version", "20000", "--msl-decoration-binding"]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise SystemExit(f"spirv-cross failed ({entry}):\n{res.stdout}\n{res.stderr}")
        text = res.stdout.replace("\r\n", "\n")
        if not re.search(r"\b(vertex|fragment)\b[^\n]*\b" + re.escape(entry) + r"\(", text):
            raise SystemExit(f"spirv-cross output for {entry} lost its entry point name")
        return text.encode("utf-8") + b"\x00"


def format_bytes(name: str, data: bytes, per_line: int = 16) -> str:
    lines = [f"constexpr uint8_t {name}[] = {{"]
    for i in range(0, len(data), per_line):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i : i + per_line])
        comma = "," if i + per_line < len(data) else ""
        lines.append(f"    {chunk}{comma}")
    lines.append("};")
    return "\n".join(lines)


def build_2d(dxc: str) -> None:
    hlsl = SHADER_DIR / "gpu2d.hlsl"
    metal = SHADER_DIR / "gpu2d.metal"

    vs_dxil = compile_blob(dxc, hlsl, "vs_main", "vs_6_0", DXIL_FLAGS)
    ps_dxil = compile_blob(dxc, hlsl, "ps_main", "ps_6_0", DXIL_FLAGS)
    vs_spv = compile_blob(dxc, hlsl, "vs_main", "vs_6_0", SPIRV_FLAGS)
    ps_spv = compile_blob(dxc, hlsl, "ps_main", "ps_6_0", SPIRV_FLAGS)
    msl_bytes = metal.read_text(encoding="utf-8").replace("\r\n", "\n").encode("utf-8") + b"\x00"

    parts = [
        "// Generated by tools/compile_gpu_shaders.py from src/ants_app/shaders/gpu2d.hlsl and gpu2d.metal.",
        "// Do not hand-edit byte arrays; re-run python3 tools/compile_gpu_shaders.py after changing shaders.",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        format_bytes("kGpu2dVsDxil", vs_dxil),
        "",
        format_bytes("kGpu2dPsDxil", ps_dxil),
        "",
        format_bytes("kGpu2dVsSpirv", vs_spv),
        "",
        format_bytes("kGpu2dPsSpirv", ps_spv),
        "",
        format_bytes("kGpu2dMslSource", msl_bytes),
        "",
    ]
    OUT_INC_2D.write_bytes(("\n".join(parts) + "\n").encode("utf-8"))
    print(
        f"Wrote {OUT_INC_2D.relative_to(REPO).as_posix()}: "
        f"DXIL=({len(vs_dxil)}B, {len(ps_dxil)}B) "
        f"SPIR-V=({len(vs_spv)}B, {len(ps_spv)}B) "
        f"MSL=({len(msl_bytes)}B)"
    )


def build_3d(dxc: str, spvc: str) -> None:
    OUT_DIR_3D.mkdir(parents=True, exist_ok=True)
    expected = set()
    index = [
        "// Generated by tools/compile_gpu_shaders.py from src/ants_app/shaders/gpu3d_*.hlsl (Epic #339 Stage 2B).",
        "// Index of the per-shader blob files in gpu3d_shaders/ (DXIL + SPIR-V from dxc, MSL from spirv-cross",
        "// --msl-decoration-binding). Do not hand-edit; re-run python3 tools/compile_gpu_shaders.py --only 3d.",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
    ]
    totals = [0, 0, 0]
    for stem, file_name, entry, stage in SHADERS_3D:
        hlsl = SHADER_DIR / file_name
        target = "vs_6_0" if stage == "vs" else "ps_6_0"
        dxil = compile_blob(dxc, hlsl, entry, target, DXIL_FLAGS)
        spirv = compile_blob(dxc, hlsl, entry, target, SPIRV_FLAGS)
        msl = spirv_to_msl(spvc, spirv, entry)
        totals[0] += len(dxil)
        totals[1] += len(spirv)
        totals[2] += len(msl)
        part = [
            f"// Generated by tools/compile_gpu_shaders.py from src/ants_app/shaders/{file_name}:{entry}. Do not hand-edit.",
            "",
            format_bytes(f"kGpu3d{stem}Dxil", dxil, BYTES_PER_LINE_3D),
            format_bytes(f"kGpu3d{stem}Spirv", spirv, BYTES_PER_LINE_3D),
            format_bytes(f"kGpu3d{stem}Msl", msl, BYTES_PER_LINE_3D),
        ]
        out = OUT_DIR_3D / f"{entry}.inc"
        out.write_bytes(("\n".join(part) + "\n").encode("utf-8"))
        expected.add(out.name)
        index.append(f'#include "gpu3d_shaders/{entry}.inc"')
    for stale in OUT_DIR_3D.glob("*.inc"):
        if stale.name not in expected:
            stale.unlink()
    OUT_INC_3D.write_bytes(("\n".join(index) + "\n").encode("utf-8"))
    print(
        f"Wrote {OUT_INC_3D.relative_to(REPO).as_posix()} + {len(SHADERS_3D)} files in "
        f"{OUT_DIR_3D.relative_to(REPO).as_posix()}/: DXIL={totals[0]}B SPIR-V={totals[1]}B MSL={totals[2]}B"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", choices=["2d", "3d"], help="build just one shader set")
    args = parser.parse_args()
    dxc = find_dxc()
    if args.only in (None, "2d"):
        build_2d(dxc)
    if args.only in (None, "3d"):
        build_3d(dxc, find_spirv_cross())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
