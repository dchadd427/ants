#!/usr/bin/env python3
"""Compose and synthesize the 100% original Steam v1 48 kHz soundtrack & biome ambience (#431).

Usage:
  python3 -m tools.audio_v1.compose_steam_v1_music \
      --out-pack-dir <DIR> \
      [--audition-dir <DIR>] \
      [--midi-out-dir assets/audio_v1/midi] \
      [--manifest-out assets/audio_v1/music_manifest.json]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import sys
from typing import Any, Dict, List, Optional

import numpy as np

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO_ROOT not in sys.path:
    sys.path.insert(0, REPO_ROOT)

from tools.audio_v1.biome_ambience import (  # noqa: E402
    AMBIENCE_SPECS,
    build_biomes_audition_preview,
    render_all_ambience,
)
from tools.audio_v1.midi_utils import (  # noqa: E402
    ParsedMidiSummary,
    check_melodic_originality,
    parse_midi_file,
    write_midi_score,
)
from tools.audio_v1.music_scores import TrackSpec, build_all_track_specs  # noqa: E402
from tools.audio_v1.music_synth import (  # noqa: E402
    SAMPLE_RATE,
    measure_integrated_lufs,
    render_score_to_stereo,
    write_stereo_wav16,
)

CLASSIC_1998_MIDIS = ("INTRO.MID", "ANTS2A.MID", "ANTS2B.MID", "ANTSFUN3.MID")


def load_reference_1998_summaries(repo_root: str = REPO_ROOT) -> List[ParsedMidiSummary]:
    midi_dir = os.path.join(repo_root, "assets", "audio", "midi")
    summaries: List[ParsedMidiSummary] = []
    for fn in CLASSIC_1998_MIDIS:
        full = os.path.join(midi_dir, fn)
        if os.path.isfile(full):
            summaries.append(parse_midi_file(full))
    return summaries


def make_audition_excerpt(stereo: np.ndarray, duration_s: float = 38.0, start_s: float = 0.0) -> np.ndarray:
    """Extract a crisp 30-45s audition preview with smooth 35 ms fade-in and 1.1s fade-out."""
    s0 = max(0, int(round(start_s * SAMPLE_RATE)))
    n_want = int(round(duration_s * SAMPLE_RATE))
    if s0 + n_want <= len(stereo):
        clip = stereo[s0 : s0 + n_want].copy()
    else:
        # Wrap seamlessly across the circular loop if excerpt exceeds one cycle.
        idx = (np.arange(n_want) + s0) % len(stereo)
        clip = stereo[idx].copy()

    fi = min(len(clip) // 8, int(0.035 * SAMPLE_RATE))
    fo = min(len(clip) // 4, int(1.10 * SAMPLE_RATE))
    clip[:fi] *= (0.5 * (1.0 - np.cos(np.linspace(0.0, math.pi, fi))))[:, None]
    clip[-fo:] *= (0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, fo))))[:, None]
    return clip


def make_backyard_dual_audition(fast_track: np.ndarray, chill_track: np.ndarray) -> np.ndarray:
    """Build a ~41s audition combining energetic backyard_theme (23s) + sneaky backyard_chill (19.5s)."""
    n1 = min(len(fast_track), int(23.0 * SAMPLE_RATE))
    n2 = min(len(chill_track), int(19.5 * SAMPLE_RATE))
    xf = int(1.5 * SAMPLE_RATE)

    s1 = fast_track[:n1].copy()
    s2 = chill_track[:n2].copy()
    out = np.zeros((n1 + n2 - xf, 2), dtype=np.float64)
    out[:n1] = s1

    fade_out = np.cos(np.linspace(0.0, 0.5 * math.pi, xf))[:, None]
    fade_in = np.sin(np.linspace(0.0, 0.5 * math.pi, xf))[:, None]
    p = n1 - xf
    out[p : p + xf] = s1[-xf:] * fade_out + s2[:xf] * fade_in
    out[p + xf :] = s2[xf:]

    fi = int(0.035 * SAMPLE_RATE)
    fo = int(1.10 * SAMPLE_RATE)
    out[:fi] *= (0.5 * (1.0 - np.cos(np.linspace(0.0, math.pi, fi))))[:, None]
    out[-fo:] *= (0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, fo))))[:, None]
    return out


def compute_wave_metrics(stereo: np.ndarray, loop: bool) -> Dict[str, float]:
    peak = float(np.max(np.abs(stereo)))
    peak_dbfs = -120.0 if peak <= 1e-9 else (20.0 * math.log10(peak))
    rms = float(np.sqrt(np.mean(stereo * stereo)))
    lufs = float(measure_integrated_lufs(stereo))
    seam_step = float(np.max(np.abs(stereo[0] - stereo[-1]))) if len(stereo) > 1 else 0.0
    p99_step = float(np.percentile(np.max(np.abs(np.diff(stereo, axis=0)), axis=1), 99.5)) if len(stereo) > 2 else 0.0
    return {
        "duration_s": round(len(stereo) / float(SAMPLE_RATE), 3),
        "integrated_lufs": round(lufs, 2),
        "peak_dbfs": round(peak_dbfs, 2),
        "rms": round(rms, 5),
        "loop_seam_abs_delta": round(seam_step, 5) if loop else 0.0,
        "internal_p995_step": round(p99_step, 5),
    }


def build_soundtrack_pipeline(
    out_pack_dir: Optional[str],
    audition_dir: Optional[str] = None,
    midi_out_dir: Optional[str] = None,
    manifest_out: Optional[str] = None,
    repo_root: str = REPO_ROOT,
) -> Dict[str, Any]:
    """Run full composition, originality verification, synthesis, WAV export, and manifest generation."""
    ref_summaries = load_reference_1998_summaries(repo_root)
    specs: Dict[str, TrackSpec] = build_all_track_specs()

    # 1. Verify zero copied melodic pitch or interval 6-grams against 1998 MIDI files.
    for track_id, spec in specs.items():
        exact_hits, interval_hits = check_melodic_originality(spec.notes, ref_summaries, ngram_len=6)
        if exact_hits or interval_hits:
            raise RuntimeError(
                f"Originality check failed for {track_id}: exact={exact_hits[:3]} intervals={interval_hits[:3]}"
            )

    if midi_out_dir:
        os.makedirs(midi_out_dir, exist_ok=True)
    music_dir = os.path.join(out_pack_dir, "music") if out_pack_dir else None
    amb_dir = os.path.join(out_pack_dir, "ambience") if out_pack_dir else None
    if music_dir:
        os.makedirs(music_dir, exist_ok=True)
    if amb_dir:
        os.makedirs(amb_dir, exist_ok=True)
    if audition_dir:
        os.makedirs(audition_dir, exist_ok=True)

    rendered_music: Dict[str, np.ndarray] = {}
    manifest_tracks: List[Dict[str, Any]] = []

    for track_id, spec in specs.items():
        midi_sha256 = ""
        if midi_out_dir:
            midi_path = os.path.join(midi_out_dir, spec.midi_filename)
            write_midi_score(
                midi_path,
                spec.notes,
                bpm=spec.bpm,
                total_beats=spec.total_beats,
                track_title=spec.title,
            )
            with open(midi_path, "rb") as mf:
                midi_sha256 = hashlib.sha256(mf.read()).hexdigest()

        stereo = render_score_to_stereo(
            spec.notes,
            bpm=spec.bpm,
            total_beats=spec.total_beats,
            loop=spec.loop,
            reverb_preset=spec.reverb_preset,
            reverb_wet=spec.reverb_wet,
            target_lufs=spec.target_lufs,
        )
        rendered_music[track_id] = stereo

        if music_dir:
            write_stereo_wav16(os.path.join(music_dir, spec.filename), stereo)

        metrics = compute_wave_metrics(stereo, loop=spec.loop)
        manifest_tracks.append(
            {
                "id": spec.track_id,
                "title": spec.title,
                "file": f"music/{spec.filename}",
                "midi_source": f"midi/{spec.midi_filename}",
                "midi_sha256": midi_sha256,
                "biome": spec.biome,
                "bpm": spec.bpm,
                "bars": spec.bars,
                "key_signature": spec.key_signature,
                "loop": spec.loop,
                "sample_rate_hz": SAMPLE_RATE,
                "channels": 2,
                "bit_depth": 16,
                **metrics,
            }
        )

    # 2. Render 3 seamless looping biome ambient soundscapes.
    rendered_amb = render_all_ambience()
    manifest_ambience: List[Dict[str, Any]] = []
    for amb_spec in AMBIENCE_SPECS:
        stereo_amb = rendered_amb[amb_spec.amb_id]
        if amb_dir:
            write_stereo_wav16(os.path.join(amb_dir, amb_spec.filename), stereo_amb)
        metrics = compute_wave_metrics(stereo_amb, loop=True)
        manifest_ambience.append(
            {
                "id": amb_spec.amb_id,
                "file": f"ambience/{amb_spec.filename}",
                "biome": amb_spec.biome,
                "loop": True,
                "sample_rate_hz": SAMPLE_RATE,
                "channels": 2,
                "bit_depth": 16,
                "description": amb_spec.description,
                **metrics,
            }
        )

    # 3. Export 5 crisp 30-45s adult v2 audition preview WAVs when requested.
    if audition_dir:
        write_stereo_wav16(
            os.path.join(audition_dir, "audition_431_adult_menu_v2.wav"),
            make_audition_excerpt(rendered_music["menu_theme"], duration_s=39.0, start_s=0.0),
        )
        write_stereo_wav16(
            os.path.join(audition_dir, "audition_431_adult_backyard_v2.wav"),
            make_backyard_dual_audition(rendered_music["backyard_theme"], rendered_music["backyard_chill"]),
        )
        write_stereo_wav16(
            os.path.join(audition_dir, "audition_431_adult_canyon_v2.wav"),
            make_audition_excerpt(rendered_music["grand_canyon_theme"], duration_s=39.0, start_s=0.0),
        )
        write_stereo_wav16(
            os.path.join(audition_dir, "audition_431_adult_volcano_v2.wav"),
            make_audition_excerpt(rendered_music["volcano_theme"], duration_s=39.0, start_s=0.0),
        )
        write_stereo_wav16(
            os.path.join(audition_dir, "audition_431_adult_ambience_v2.wav"),
            build_biomes_audition_preview(rendered_amb),
        )

    manifest: Dict[str, Any] = {
        "schema_version": 1,
        "pack": "steam_v1_music_and_ambience",
        "license": "100% Original Composition & Physical-Modeling Synthesis (All Rights Reserved)",
        "sample_rate_hz": SAMPLE_RATE,
        "channels": 2,
        "bit_depth": 16,
        "originality_verification": {
            "reference_1998_midis_checked": list(CLASSIC_1998_MIDIS),
            "ngram_length": 6,
            "shared_exact_pitch_ngrams": 0,
            "shared_transposed_interval_ngrams": 0,
        },
        "music_tracks": manifest_tracks,
        "biome_ambience": manifest_ambience,
    }

    if manifest_out:
        os.makedirs(os.path.dirname(os.path.abspath(manifest_out)), exist_ok=True)
        with open(manifest_out, "w", encoding="utf-8", newline="\n") as f:
            json.dump(manifest, f, indent=2)
            f.write("\n")

    if out_pack_dir:
        pack_manifest = os.path.join(out_pack_dir, "music_manifest.json")
        with open(pack_manifest, "w", encoding="utf-8", newline="\n") as f:
            json.dump(manifest, f, indent=2)
            f.write("\n")

    return {
        "manifest": manifest,
        "rendered_music": rendered_music,
        "rendered_ambience": rendered_amb,
    }


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Compose and synthesize Steam v1 original soundtrack & biome ambience.")
    parser.add_argument("--out-pack-dir", default="", help="Output directory for music/ and ambience/ 48 kHz WAVs.")
    parser.add_argument("--audition-dir", default="", help="Optional output directory for 30-45s audition preview WAVs.")
    parser.add_argument(
        "--midi-out-dir",
        default=os.path.join(REPO_ROOT, "assets", "audio_v1", "midi"),
        help="Directory for original Standard MIDI File (.mid) score sources.",
    )
    parser.add_argument(
        "--manifest-out",
        default=os.path.join(REPO_ROOT, "assets", "audio_v1", "music_manifest.json"),
        help="Output JSON manifest path.",
    )
    args = parser.parse_args(argv)

    result = build_soundtrack_pipeline(
        out_pack_dir=args.out_pack_dir or None,
        audition_dir=args.audition_dir or None,
        midi_out_dir=args.midi_out_dir or None,
        manifest_out=args.manifest_out or None,
    )
    manifest = result["manifest"]
    print(
        f"Synthesized {len(manifest['music_tracks'])} original 48 kHz stereo music tracks "
        f"and {len(manifest['biome_ambience'])} biome ambient soundscapes (0 shared 1998 melodic 6-grams)."
    )
    for trk in manifest["music_tracks"]:
        print(
            f"  [music] {trk['file']:28s} | {trk['bpm']:5.1f} BPM | {trk['key_signature']:20s} | "
            f"{trk['duration_s']:5.1f}s | {trk['integrated_lufs']:6.2f} LUFS | peak {trk['peak_dbfs']:5.2f} dBFS | "
            f"seam {trk['loop_seam_abs_delta']:.5f}"
        )
    for amb in manifest["biome_ambience"]:
        print(
            f"  [amb]   {amb['file']:28s} | {amb['biome']:13s} | "
            f"{amb['duration_s']:5.1f}s | {amb['integrated_lufs']:6.2f} LUFS | peak {amb['peak_dbfs']:5.2f} dBFS | "
            f"seam {amb['loop_seam_abs_delta']:.5f}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
