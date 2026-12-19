"""Tests for the Steam v1 100% original mature adult 48 kHz soundtrack & ambience pipeline (Issue #431)."""
from __future__ import annotations

import hashlib
import json
import os
import re
import sys
import tempfile
import unittest
import wave

import numpy as np

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)

from tools.audio_v1.biome_ambience import (  # noqa: E402
    render_amb_backyard,
    render_amb_grand_canyon,
    render_amb_volcano,
)
from tools.audio_v1.compose_steam_v1_music import (  # noqa: E402
    CLASSIC_1998_MIDIS,
    load_reference_1998_summaries,
)
from tools.audio_v1.midi_utils import (  # noqa: E402
    FORBIDDEN_KIDDIE_INSTRUMENTS,
    NoteEvent,
    check_melodic_originality,
    parse_midi_file,
)
from tools.audio_v1.music_scores import build_all_track_specs  # noqa: E402
from tools.audio_v1.music_synth import (  # noqa: E402
    SAMPLE_RATE,
    measure_integrated_lufs,
    render_score_to_stereo,
    write_stereo_wav16,
)


def _read_wav_float(path: str) -> tuple[int, int, int, np.ndarray]:
    with wave.open(path, "rb") as wf:
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        sr = wf.getframerate()
        n = wf.getnframes()
        raw = wf.readframes(n)
    pcm = np.frombuffer(raw, dtype="<i2").reshape(-1, ch).astype(np.float64) / 32767.0
    return ch, sw, sr, pcm


def _band_energy_ratio(stereo: np.ndarray, low_hz: float, high_hz: float) -> float:
    mono = 0.5 * (stereo[:, 0] + stereo[:, 1])
    spec = np.abs(np.fft.rfft(mono)) ** 2
    freqs = np.fft.rfftfreq(len(mono), d=1.0 / SAMPLE_RATE)
    total = float(np.sum(spec[freqs >= 20.0]))
    if total <= 1e-18:
        return 0.0
    mask = (freqs >= low_hz) & (freqs < high_hz)
    return float(np.sum(spec[mask])) / total


class SteamV1OriginalMusicTests(unittest.TestCase):
    def test_zero_copied_melodies_and_zero_kiddie_instruments(self) -> None:
        refs = load_reference_1998_summaries(REPO)
        self.assertEqual([r.filename for r in refs], list(CLASSIC_1998_MIDIS))

        by_name = {r.filename: r for r in refs}
        self.assertAlmostEqual(by_name["INTRO.MID"].bpm, 105.0, delta=1.0)
        self.assertAlmostEqual(by_name["ANTS2A.MID"].bpm, 177.0, delta=1.0)
        self.assertAlmostEqual(by_name["ANTSFUN3.MID"].bpm, 102.0, delta=1.0)

        specs = build_all_track_specs()
        expected_ids = {
            "menu_theme",
            "backyard_theme",
            "backyard_chill",
            "grand_canyon_theme",
            "volcano_theme",
            "final_minute_intense",
            "victory_fanfare",
            "defeat_stinger",
        }
        self.assertEqual(set(specs.keys()), expected_ids)

        forbidden = set(FORBIDDEN_KIDDIE_INSTRUMENTS)
        for track_id, spec in specs.items():
            used_insts = {n.instrument for n in spec.notes}
            self.assertEqual(
                used_insts & forbidden,
                set(),
                f"{track_id} used forbidden cartoon/kiddie instruments: {used_insts & forbidden}",
            )
            exact_hits, interval_hits = check_melodic_originality(spec.notes, refs, ngram_len=6)
            self.assertEqual(exact_hits, [], f"{track_id} shared exact 1998 pitches: {exact_hits}")
            self.assertEqual(interval_hits, [], f"{track_id} shared transposed 1998 contour: {interval_hits}")

        # Non-vacuous guard: verify a transposed 6-note melody from INTRO.MID IS caught!
        intro_mel = by_name["INTRO.MID"].channel_pitch_sequences[4][:6]
        copied_transposed = [
            NoteEvent(beat=float(i), duration=0.5, pitch=p - 12, velocity=90, instrument="baritone_guitar")
            for i, p in enumerate(intro_mel)
        ]
        _ex, iv_caught = check_melodic_originality(copied_transposed, refs, ngram_len=6)
        self.assertTrue(len(iv_caught) >= 1, "Originality guard failed to catch transposed 1998 melody")

    def test_48khz_stereo_rendering_loop_continuity_and_lufs(self) -> None:
        specs = build_all_track_specs()
        with tempfile.TemporaryDirectory() as tmp:
            for track_id in ("menu_theme", "backyard_theme", "grand_canyon_theme", "volcano_theme", "victory_fanfare"):
                spec = specs[track_id]
                beats = spec.total_beats if not spec.loop else 16.0
                slice_notes = [n for n in spec.notes if n.beat < beats]
                stereo = render_score_to_stereo(
                    slice_notes,
                    bpm=spec.bpm,
                    total_beats=beats,
                    loop=spec.loop,
                    reverb_preset=spec.reverb_preset,
                    reverb_wet=spec.reverb_wet,
                    target_lufs=spec.target_lufs,
                )
                wav_path = os.path.join(tmp, spec.filename)
                write_stereo_wav16(wav_path, stereo)
                ch, sw, sr, pcm = _read_wav_float(wav_path)

                self.assertEqual(ch, 2)
                self.assertEqual(sw, 2)
                self.assertEqual(sr, 48000)
                self.assertTrue(np.isfinite(pcm).all())

                peak = float(np.max(np.abs(pcm)))
                self.assertLess(peak, 0.92, f"{track_id} clipped or exceeded ceiling: {peak}")
                self.assertGreater(peak, 0.25, f"{track_id} unexpectedly quiet: {peak}")

                lufs = measure_integrated_lufs(pcm)
                self.assertAlmostEqual(lufs, spec.target_lufs, delta=1.25, msg=f"{track_id} LUFS={lufs}")

                stereo_diff = float(np.mean(np.abs(pcm[:, 0] - pcm[:, 1])))
                self.assertGreater(stereo_diff, 0.004, f"{track_id} lacks stereo width")
                self.assertGreater(_band_energy_ratio(pcm, 35.0, 250.0), 0.05, f"{track_id} lacks bass foundation")
                self.assertGreater(_band_energy_ratio(pcm, 250.0, 2200.0), 0.12, f"{track_id} lacks midrange body")
                self.assertGreater(_band_energy_ratio(pcm, 1600.0, 10000.0), 0.003, f"{track_id} lacks upper definition")

                if spec.loop:
                    seam_delta = float(np.max(np.abs(pcm[0] - pcm[-1])))
                    self.assertLess(seam_delta, 0.09, f"{track_id} loop seam discontinuity too high: {seam_delta}")

    def test_biome_ambience_distinctness_and_seamless_wrap(self) -> None:
        amb_by = render_amb_backyard(duration_s=6.0)
        amb_gc = render_amb_grand_canyon(duration_s=6.0)
        amb_vo = render_amb_volcano(duration_s=6.0)

        for name, bed in (("backyard", amb_by), ("grand_canyon", amb_gc), ("volcano", amb_vo)):
            self.assertEqual(bed.shape, (6 * SAMPLE_RATE, 2))
            self.assertLess(float(np.max(np.abs(bed))), 0.75, f"{name} peak too loud for ambient bed")
            lufs = measure_integrated_lufs(bed)
            self.assertTrue(-28.0 <= lufs <= -21.0, f"{name} ambient LUFS out of subtle range: {lufs}")
            seam_delta = float(np.max(np.abs(bed[0] - bed[-1])))
            self.assertLess(seam_delta, 0.05, f"{name} ambient loop seam click: {seam_delta}")
            self.assertGreater(float(np.mean(np.abs(bed[:, 0] - bed[:, 1]))), 0.003)

        # Volcano magma bed must carry dominant sub-bass energy (<120 Hz) vs Backyard & Canyon.
        sub_vo = _band_energy_ratio(amb_vo, 24.0, 120.0)
        sub_by = _band_energy_ratio(amb_by, 24.0, 120.0)
        sub_gc = _band_energy_ratio(amb_gc, 24.0, 120.0)
        self.assertGreater(sub_vo, sub_by * 2.0)
        self.assertGreater(sub_vo, sub_gc * 1.5)

        # Backyard foliage breeze must carry higher upper-air presence (1.5-6 kHz) than Volcano magma.
        hi_by = _band_energy_ratio(amb_by, 1500.0, 6000.0)
        hi_vo = _band_energy_ratio(amb_vo, 1500.0, 6000.0)
        self.assertGreater(hi_by, hi_vo * 1.8)

    def test_committed_midi_files_and_manifest(self) -> None:
        manifest_path = os.path.join(REPO, "assets", "audio_v1", "music_manifest.json")
        self.assertTrue(os.path.isfile(manifest_path), "Missing assets/audio_v1/music_manifest.json")
        with open(manifest_path, "r", encoding="utf-8") as f:
            raw_text = f.read()
        self.assertIsNone(re.search(r"[A-Za-z]:\\|/Users/|\\Users\\|\b\d{1,3}(?:\.\d{1,3}){3}\b", raw_text))

        manifest = json.loads(raw_text)
        self.assertEqual(manifest["sample_rate_hz"], 48000)
        self.assertEqual(manifest["channels"], 2)
        self.assertEqual(len(manifest["music_tracks"]), 8)
        self.assertEqual(len(manifest["biome_ambience"]), 3)
        self.assertEqual(manifest["originality_verification"]["shared_exact_pitch_ngrams"], 0)
        self.assertEqual(manifest["originality_verification"]["shared_transposed_interval_ngrams"], 0)

        refs = load_reference_1998_summaries(REPO)
        for trk in manifest["music_tracks"]:
            midi_rel = trk["midi_source"]
            midi_full = os.path.join(REPO, "assets", "audio_v1", midi_rel)
            self.assertTrue(os.path.isfile(midi_full), f"Missing committed MIDI {midi_rel}")
            with open(midi_full, "rb") as mf:
                digest = hashlib.sha256(mf.read()).hexdigest()
            self.assertEqual(digest, trk["midi_sha256"])

            parsed = parse_midi_file(midi_full)
            self.assertAlmostEqual(parsed.bpm, trk["bpm"], delta=0.5)
            total_notes = sum(len(seq) for seq in parsed.channel_pitch_sequences.values())
            self.assertGreater(total_notes, 15, f"{midi_rel} has too few melodic notes")
            synth_events = [
                NoteEvent(beat=float(i), duration=0.25, pitch=p, velocity=80, instrument=f"ch{ch}")
                for ch, seq in parsed.channel_pitch_sequences.items()
                for i, p in enumerate(seq)
            ]
            ex, iv = check_melodic_originality(synth_events, refs, ngram_len=6)
            self.assertEqual(ex, [])
            self.assertEqual(iv, [])


if __name__ == "__main__":
    unittest.main()
