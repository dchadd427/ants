"""Unit tests for the 48 kHz Steam v1 original SFX & Voices-Tab squad voice pipeline (Issue #432)."""
from __future__ import annotations

import json
import os
import re
import struct
import sys
import tempfile
import unittest
import wave

import numpy as np

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO_ROOT not in sys.path:
    sys.path.insert(0, REPO_ROOT)

from tools.audio_v1 import dsp_core as dsp  # noqa: E402
from tools.audio_v1 import generate_vo_and_sfx as gen  # noqa: E402
from tools.audio_v1 import voice_barks as vo  # noqa: E402

EXPECTED_STEAM_V1_SFX = {
    "cliff_fall.wav",
    "cliff_splat.wav",
    "platform_glide.wav",
    "platform_dock.wav",
    "volcano_warning.wav",
    "volcano_erupt.wav",
    "lava_burn.wav",
    "emote_wave.wav",
    "emote_cheer.wav",
    "emote_taunt.wav",
    "emote_dance.wav",
}

EXPECTED_SIX_CLASSES = {"worker", "combat", "bomber", "fire", "thief", "swimmer"}


class TestAudioV1SfxAndVoices(unittest.TestCase):
    def test_catalog_covers_all_91_classic_slots_and_steam_v1_cues(self) -> None:
        classic_vo = {c.filename: c.sound_id for c in vo.CLASSIC_VOICE_CUES}
        classic_sfx = {s.filename: s.sound_id for s in gen.build_classic_sfx_specs()}
        overlap = set(classic_vo).intersection(classic_sfx)
        self.assertEqual(overlap, set(), f"Duplicate classic slot definitions: {overlap}")

        combined_classic = {**classic_vo, **classic_sfx}
        self.assertEqual(len(combined_classic), 91)
        self.assertEqual(sorted(combined_classic.values()), list(range(91)))

        legacy_dir = os.path.join(REPO_ROOT, "assets", "audio", "sfx")
        if os.path.isdir(legacy_dir):
            legacy_wavs = {f for f in os.listdir(legacy_dir) if f.lower().endswith(".wav")}
            self.assertEqual(set(combined_classic.keys()), legacy_wavs)

        steam_v1 = {s.filename for s in gen.build_steam_v1_sfx_specs()}
        self.assertEqual(steam_v1, EXPECTED_STEAM_V1_SFX)

        emote_classes = {c.ant_class for c in vo.EMOTE_VOICE_CUES}
        self.assertEqual(emote_classes, EXPECTED_SIX_CLASSES)
        self.assertEqual(len(vo.EMOTE_VOICE_CUES), 24)

    def test_voices_tab_cast_registry_and_picks_override(self) -> None:
        cast_path = os.path.join(REPO_ROOT, "tools", "audio_v1", "voice_cast.json")
        self.assertTrue(os.path.isfile(cast_path))
        with open(cast_path, "r", encoding="utf-8") as cf:
            raw_cast = cf.read()
        self.assertIsNone(re.search(r"[A-Za-z]:\\\\|/Users/|\\b(?:\\d{1,3}\\.){3}\\d{1,3}\\b", raw_cast))

        default_cast = vo.load_active_cast(voice_cast_path=cast_path)
        self.assertEqual(set(default_cast.keys()), EXPECTED_SIX_CLASSES)
        self.assertEqual(default_cast["combat"].candidate_id, "combat_v2")

        with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False, encoding="utf-8") as pf:
            json.dump({"worker": "worker_v7", "fire": "fire_v7", "bomber": "bomber_v6"}, pf)
            picks_tmp = pf.name
        try:
            overridden = vo.load_active_cast(
                voice_cast_path=cast_path,
                picks_json_path=picks_tmp,
                overrides={"thief": "thief_v13"},
            )
            self.assertEqual(overridden["worker"].candidate_id, "worker_v7")
            self.assertEqual(overridden["fire"].candidate_id, "fire_v7")
            self.assertEqual(overridden["bomber"].candidate_id, "bomber_v6")
            self.assertEqual(overridden["thief"].candidate_id, "thief_v13")
            self.assertEqual(overridden["combat"].candidate_id, "combat_v2")
        finally:
            os.remove(picks_tmp)

    def test_speaches_streaming_wav_decoder_and_tight_trim(self) -> None:
        sr_in = 24000
        lead_zeros = np.zeros(int(0.18 * sr_in), dtype="<i2")
        t = np.arange(int(0.35 * sr_in), dtype=np.float64) / sr_in
        speech = np.round(0.55 * np.sin(2.0 * np.pi * 210.0 * t) * 32767.0).astype("<i2")
        tail_zeros = np.zeros(int(0.22 * sr_in), dtype="<i2")
        pcm = np.concatenate([lead_zeros, speech, tail_zeros]).tobytes()

        fmt_chunk = struct.pack("<4sIHHIIHH", b"fmt ", 16, 1, 1, sr_in, sr_in * 2, 2, 16)
        raw_stream = b"RIFF" + struct.pack("<I", 0xFFFFFFFF) + b"WAVE" + fmt_chunk + b"data" + struct.pack("<I", 0xFFFFFFFF) + pcm

        decoded, got_sr = dsp.read_speaches_wav(raw_stream)
        self.assertEqual(got_sr, sr_in)
        up_48k = dsp.upsample_to_48k(decoded, got_sr)
        mastered = dsp.master_voice_bark(up_48k)
        self.assertLess(dsp.leading_silence_ms(mastered), 20.0)
        self.assertLessEqual(float(np.max(np.abs(mastered))), dsp.db_to_lin(-0.95))

    def test_committed_manifest_integrity_and_hygiene(self) -> None:
        manifest_path = os.path.join(REPO_ROOT, "assets", "audio_v1", "manifest.json")
        self.assertTrue(os.path.isfile(manifest_path), "assets/audio_v1/manifest.json must exist")
        with open(manifest_path, "r", encoding="utf-8") as mf:
            raw_text = mf.read()
        self.assertIsNone(re.search(r"[A-Za-z]:\\\\|/Users/|\\b(?:\\d{1,3}\\.){3}\\d{1,3}\\b", raw_text))

        manifest = json.loads(raw_text)
        self.assertEqual(manifest["sample_rate"], 48000)
        self.assertEqual(manifest["channels"], 1)
        self.assertEqual(manifest["bits_per_sample"], 16)
        self.assertEqual(manifest["counts"]["classic_91_slots"], 91)
        self.assertEqual(manifest["counts"]["steam_v1_feature_sfx"], 11)
        self.assertEqual(manifest["counts"]["emote_voice_barks"], 24)
        self.assertGreaterEqual(manifest["counts"]["rapid_fire_variants"], 15)
        self.assertEqual(len(manifest["files"]), manifest["counts"]["total_files"])

        for item in manifest["files"]:
            self.assertEqual(item["sample_rate"], 48000)
            self.assertEqual(item["bits_per_sample"], 16)
            self.assertGreaterEqual(item["duration_sec"], 0.06)
            self.assertLessEqual(item["duration_sec"], 6.0)
            self.assertLessEqual(item["peak_dbfs"], -0.9)
            if item["category"] in ("voice", "emote_voice"):
                self.assertLess(item["leading_pad_ms"], 20.0, f"Leading pad >= 20ms on {item['filename']}")

    def test_full_pack_generation_headers_clipping_and_variants(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            sfx_dir = os.path.join(tmp, "sfx")
            manifest_out = os.path.join(tmp, "manifest.json")
            vo_show = os.path.join(tmp, "vo_showcase.wav")
            sfx_show = os.path.join(tmp, "sfx_showcase.wav")

            manifest = gen.generate_pack(
                out_sfx_dir=sfx_dir,
                manifest_path=manifest_out,
                tts_mode="fallback",
                voices_audition_path=vo_show,
                sfx_audition_path=sfx_show,
            )
            self.assertEqual(manifest["counts"]["classic_91_slots"], 91)
            self.assertTrue(os.path.isfile(vo_show))
            self.assertTrue(os.path.isfile(sfx_show))

            for item in manifest["files"]:
                wav_path = os.path.join(sfx_dir, item["filename"])
                self.assertTrue(os.path.isfile(wav_path), f"Missing generated WAV: {item['filename']}")
                with wave.open(wav_path, "rb") as wf:
                    self.assertEqual(wf.getnchannels(), 1)
                    self.assertEqual(wf.getsampwidth(), 2)
                    self.assertEqual(wf.getframerate(), 48000)
                    nframes = wf.getnframes()
                    self.assertGreater(nframes, int(0.06 * 48000))
                    self.assertLess(nframes, int(6.0 * 48000))
                    pcm16 = np.frombuffer(wf.readframes(nframes), dtype="<i2")

                peak = int(np.max(np.abs(pcm16.astype(np.int32))))
                self.assertGreater(peak, 1500, f"Signal unexpectedly quiet in {item['filename']}")
                self.assertLess(peak, 32600, f"Clipping hazard in {item['filename']} (peak={peak})")

                if item["category"] in ("voice", "emote_voice"):
                    pad_ms = dsp.leading_silence_ms(pcm16)
                    self.assertLess(pad_ms, 20.0, f"Voice leading pad too slow ({pad_ms:.1f} ms) in {item['filename']}")

            for stem in ("sound_000_buttonclick", "sound_057_attack", "sound_066_harvest", "sound_071_splash", "sound_081_shovelgravel"):
                blobs = []
                for idx in (1, 2, 3):
                    p = os.path.join(sfx_dir, f"{stem}_v{idx}.wav")
                    self.assertTrue(os.path.isfile(p))
                    with open(p, "rb") as bf:
                        blobs.append(bf.read())
                self.assertEqual(len(set(blobs)), 3, f"Variants for {stem} must not be byte-identical")

    def test_harvest_food_grab_warm_matte_and_non_fatiguing_447(self) -> None:
        from tools.audio_v1 import sfx_foley as foley

        cues = [
            ("sound_066_harvest.wav", foley.synth_harvest("harv_66")),
            ("sound_066_harvest_v1.wav", foley.synth_harvest("sound_066_harvest_variant_1", pitch_mul=0.95)),
            ("sound_066_harvest_v2.wav", foley.synth_harvest("sound_066_harvest_variant_2", pitch_mul=1.00)),
            ("sound_066_harvest_v3.wav", foley.synth_harvest("sound_066_harvest_variant_3", pitch_mul=1.055)),
            ("sound_077_harvest_alt.wav", foley.synth_harvest("harv_77", pitch_mul=1.06, alt=True)),
        ]
        for fname, sig in cues:
            dur = len(sig) / float(dsp.SAMPLE_RATE)
            self.assertGreaterEqual(dur, 0.14, fname)
            self.assertLessEqual(dur, 0.24, fname)
            lufs = dsp.k_weighted_lufs(sig)
            self.assertLessEqual(lufs, -19.5, f"{fname} too loud for rapid food grabs ({lufs:.2f} LUFS)")
            self.assertGreaterEqual(lufs, -23.0, f"{fname} too quiet ({lufs:.2f} LUFS)")
            # Ensure >97% of spectral energy is warm/matte below 3.2 kHz (zero harsh static or metallic ring)
            spec_pow = np.abs(np.fft.rfft(sig)) ** 2
            freqs = np.fft.rfftfreq(len(sig), d=1.0 / dsp.SAMPLE_RATE)
            hf_ratio = float(np.sum(spec_pow[freqs > 3200.0]) / max(float(np.sum(spec_pow)), 1e-12))
            self.assertLess(hf_ratio, 0.03, f"{fname} has excessive >3.2 kHz harshness ({hf_ratio:.4f})")


if __name__ == "__main__":
    unittest.main()
