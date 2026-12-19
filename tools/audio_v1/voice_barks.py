"""Voices Tab (voice_lab) Edge-TTS + Kokoro + ffmpeg voice bark pipeline ("Tiny Soldiers. Total War.", #432)."""
from __future__ import annotations

from dataclasses import dataclass
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import wave

import numpy as np

from tools.audio_v1 import dsp_core as dsp

SR = dsp.SAMPLE_RATE
DEFAULT_TTS_MODEL = "speaches-ai/Kokoro-82M-v1.0-ONNX"
DEFAULT_TTS_URL = "http://localhost:8782/v1/audio/speech"
DEFAULT_CAST_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "voice_cast.json")


@dataclass(frozen=True)
class VoiceTabRecipe:
    candidate_id: str
    ant_class: str
    title: str
    voice: str
    rate: str
    pitch: str
    formant_scale: float
    eq: str


@dataclass(frozen=True)
class VoiceCueSpec:
    sound_id: int
    filename: str
    ant_class: str
    role: str
    line: str
    accent_fx: str = "none"


CLASSIC_VOICE_CUES: tuple[VoiceCueSpec, ...] = (
    # 6 Random squad status / dry combat humor lines (007..012)
    VoiceCueSpec(7, "sound_007_rndm6.wav", "swimmer", "random", "Depth checked. Ready to cross.", "regulator_breath"),
    VoiceCueSpec(8, "sound_008_rndm5.wav", "thief", "random", "Locks are just suggestions."),
    VoiceCueSpec(9, "sound_009_rndm4.wav", "fire", "random", "Ash doesn't fight back."),
    VoiceCueSpec(10, "sound_010_rndm3.wav", "bomber", "random", "Measure once, detonate twice."),
    VoiceCueSpec(11, "sound_011_rndm2.wav", "combat", "random", "Point me at the heaviest target."),
    VoiceCueSpec(12, "sound_012_rndm1.wav", "worker", "random", "Boots dirty, still standing."),
    # Worker Ant (013..017)
    VoiceCueSpec(13, "sound_013_gantorders.wav", "worker", "ready_alt", "What's the job?"),
    VoiceCueSpec(14, "sound_014_gantrdy.wav", "worker", "ready", "On the clock."),
    VoiceCueSpec(15, "sound_015_gantcommand.wav", "worker", "move_alt", "Hauling supply."),
    VoiceCueSpec(16, "sound_016_gantattack.wav", "worker", "attack", "Clearing 'em off the line."),
    VoiceCueSpec(17, "sound_017_gantgo.wav", "worker", "move", "Moving out."),
    # Thief Ant (018..021)
    VoiceCueSpec(18, "sound_018_theifrdy.wav", "thief", "ready", "Quiet now."),
    VoiceCueSpec(19, "sound_019_theifgo.wav", "thief", "move", "Slipping the perimeter."),
    VoiceCueSpec(20, "sound_020_theifattack.wav", "thief", "attack", "Nothing personal."),
    VoiceCueSpec(21, "sound_021_theifdo.wav", "thief", "ability", "Consider it liberated.", "latch_lock"),
    # Fire Ant (022..025)
    VoiceCueSpec(22, "sound_022_firerdy.wav", "fire", "ready", "Torch is lit."),
    VoiceCueSpec(23, "sound_023_firego.wav", "fire", "move", "Advancing heat."),
    VoiceCueSpec(24, "sound_024_fireattack.wav", "fire", "attack", "Play with fire, get burned."),
    VoiceCueSpec(25, "sound_025_firedo.wav", "fire", "ability", "Lighting 'em up.", "torch_whoosh"),
    # Combat Ant (026..031 + attack slots 059..060)
    VoiceCueSpec(26, "sound_026_combrdy2.wav", "combat", "ready_alt", "Frontline ready."),
    VoiceCueSpec(27, "sound_027_combrdy1.wav", "combat", "ready", "Locked in."),
    VoiceCueSpec(28, "sound_028_combgo1.wav", "combat", "move", "Moving heavy."),
    VoiceCueSpec(29, "sound_029_combgo2.wav", "combat", "move_alt", "Out of my way."),
    VoiceCueSpec(30, "sound_030_combdo2.wav", "combat", "action_alt", "Pushing through."),
    VoiceCueSpec(31, "sound_031_combdo1.wav", "combat", "action", "Holding the line."),
    VoiceCueSpec(59, "sound_059_combat1.wav", "combat", "attack", "Let's break 'em."),
    VoiceCueSpec(60, "sound_060_combat2.wav", "combat", "attack_alt", "Dropping the hammer."),
    # Swimmer / Bridge Ant (032..035)
    VoiceCueSpec(32, "sound_032_brdgrdy.wav", "swimmer", "ready", "Water's clear.", "regulator_breath"),
    VoiceCueSpec(33, "sound_033_brdggo.wav", "swimmer", "move", "Going under.", "regulator_breath"),
    VoiceCueSpec(34, "sound_034_brdgat.wav", "swimmer", "attack", "Engaging from the water."),
    VoiceCueSpec(35, "sound_035_brdgdo.wav", "swimmer", "ability", "Crossing now.", "regulator_breath"),
    # Bomber Ant (036..039)
    VoiceCueSpec(36, "sound_036_bombrdy.wav", "bomber", "ready", "Charge armed."),
    VoiceCueSpec(37, "sound_037_bombgo.wav", "bomber", "move", "Moving payload."),
    VoiceCueSpec(38, "sound_038_bombattack.wav", "bomber", "attack", "Watch the fireworks."),
    VoiceCueSpec(39, "sound_039_bombdo.wav", "bomber", "ability", "Clear the blast zone.", "ordnance_arm"),
)


EMOTE_VOICE_CUES: tuple[VoiceCueSpec, ...] = (
    # Worker (102..105)
    VoiceCueSpec(102, "vo_worker_emote1.wav", "worker", "emote_wave", "Got it handled."),
    VoiceCueSpec(103, "vo_worker_emote2.wav", "worker", "emote_cheer", "Quota met."),
    VoiceCueSpec(104, "vo_worker_emote3.wav", "worker", "emote_taunt", "We build it, we take it."),
    VoiceCueSpec(105, "vo_worker_emote4.wav", "worker", "emote_dance", "Union break."),
    # Combat (106..109)
    VoiceCueSpec(106, "vo_combat_emote1.wav", "combat", "emote_wave", "Eyes front."),
    VoiceCueSpec(107, "vo_combat_emote2.wav", "combat", "emote_cheer", "Target flattened."),
    VoiceCueSpec(108, "vo_combat_emote3.wav", "combat", "emote_taunt", "Is that all you got?", "armor_thud"),
    VoiceCueSpec(109, "vo_combat_emote4.wav", "combat", "emote_dance", "Warming up for round two."),
    # Bomber (110..113)
    VoiceCueSpec(110, "vo_bomber_emote1.wav", "bomber", "emote_wave", "Step back from the wire."),
    VoiceCueSpec(111, "vo_bomber_emote2.wav", "bomber", "emote_cheer", "Clean demolition."),
    VoiceCueSpec(112, "vo_bomber_emote3.wav", "bomber", "emote_taunt", "Gonna leave a crater.", "ordnance_arm"),
    VoiceCueSpec(113, "vo_bomber_emote4.wav", "bomber", "emote_dance", "Still got all my fingers."),
    # Fire (114..117)
    VoiceCueSpec(114, "vo_fire_emote1.wav", "fire", "emote_wave", "Keep your distance."),
    VoiceCueSpec(115, "vo_fire_emote2.wav", "fire", "emote_cheer", "Smells like victory."),
    VoiceCueSpec(116, "vo_fire_emote3.wav", "fire", "emote_taunt", "Watch the flame.", "torch_whoosh"),
    VoiceCueSpec(117, "vo_fire_emote4.wav", "fire", "emote_dance", "Just warming the place up."),
    # Thief (118..121)
    VoiceCueSpec(118, "vo_thief_emote1.wav", "thief", "emote_wave", "Check your supply line."),
    VoiceCueSpec(119, "vo_thief_emote2.wav", "thief", "emote_cheer", "Easy score."),
    VoiceCueSpec(120, "vo_thief_emote3.wav", "thief", "emote_taunt", "Never saw me coming.", "latch_lock"),
    VoiceCueSpec(121, "vo_thief_emote4.wav", "thief", "emote_dance", "Clean in, clean out."),
    # Swimmer (122..125)
    VoiceCueSpec(122, "vo_swimmer_emote1.wav", "swimmer", "emote_wave", "Channel secure."),
    VoiceCueSpec(123, "vo_swimmer_emote2.wav", "swimmer", "emote_cheer", "Bridgehead established."),
    VoiceCueSpec(124, "vo_swimmer_emote3.wav", "swimmer", "emote_taunt", "Breaching the bank.", "regulator_breath"),
    VoiceCueSpec(125, "vo_swimmer_emote4.wav", "swimmer", "emote_dance", "Steady current."),
)


def load_active_cast(
    voice_cast_path: str | None = None,
    picks_json_path: str | None = None,
    overrides: dict[str, str] | None = None,
) -> dict[str, VoiceTabRecipe]:
    """Resolve active 6-class Voices Tab recipes from voice_cast.json + optional picks.json overrides."""
    cast_file = voice_cast_path or DEFAULT_CAST_PATH
    with open(cast_file, "r", encoding="utf-8") as cf:
        data = json.load(cf)
    selected: dict[str, str] = dict(data["selected"])
    candidates: dict[str, dict] = data["candidates"]

    if picks_json_path and os.path.isfile(picks_json_path):
        with open(picks_json_path, "r", encoding="utf-8") as pf:
            picks = json.load(pf)
        for cls_id, cand_id in picks.items():
            if cls_id in selected and cand_id in candidates:
                selected[cls_id] = cand_id

    if overrides:
        for cls_id, cand_id in overrides.items():
            if cand_id not in candidates:
                raise ValueError(f"Unknown Voices Tab candidate '{cand_id}' for class '{cls_id}'")
            selected[cls_id] = cand_id

    resolved: dict[str, VoiceTabRecipe] = {}
    for cls_id, cand_id in selected.items():
        c = candidates[cand_id]
        resolved[cls_id] = VoiceTabRecipe(
            candidate_id=cand_id,
            ant_class=cls_id,
            title=str(c["title"]),
            voice=str(c["voice"]),
            rate=str(c["rate"]),
            pitch=str(c["pitch"]),
            formant_scale=float(c.get("formantScale", 1.0)),
            eq=str(c.get("eq", "")),
        )
    return resolved


def resolve_ffmpeg_bin(ffmpeg_bin: str | None = None) -> str:
    cand = ffmpeg_bin or os.environ.get("ANTS_FFMPEG_BIN") or shutil.which("ffmpeg")
    if cand and os.path.isfile(cand):
        return cand
    try:
        import imageio_ffmpeg

        exe = imageio_ffmpeg.get_ffmpeg_exe()
        if exe and os.path.isfile(exe):
            return exe
    except ImportError:
        pass
    raise RuntimeError("ffmpeg binary not found; install imageio_ffmpeg or set ANTS_FFMPEG_BIN")


def _batch_synth_edge_mp3s(
    jobs: list[dict],
    edge_python: str | None = None,
) -> None:
    """Synthesize a batch of Edge-TTS jobs ({text, voice, rate, pitch, out_path}) in one async call."""
    if not jobs:
        return
    py_exe = edge_python or os.environ.get("ANTS_EDGE_TTS_PYTHON") or sys.executable
    helper_code = (
        "import asyncio, json, os, sys, edge_tts\n"
        "async def run_all(items):\n"
        "    sem = asyncio.Semaphore(4)\n"
        "    async def one(it):\n"
        "        out = it['out_path']\n"
        "        if os.path.isfile(out) and os.path.getsize(out) > 800:\n"
        "            return\n"
        "        async with sem:\n"
        "            last_err = None\n"
        "            for att in range(4):\n"
        "                use_p = it['pitch'] if att < 2 else '+0Hz'\n"
        "                try:\n"
        "                    c = edge_tts.Communicate(it['text'], it['voice'], rate=it['rate'], pitch=use_p)\n"
        "                    await c.save(out)\n"
        "                    if os.path.isfile(out) and os.path.getsize(out) > 800:\n"
        "                        return\n"
        "                except Exception as e:\n"
        "                    last_err = e\n"
        "                await asyncio.sleep(0.8 + att)\n"
        "            raise RuntimeError(f'edge_tts failed for {it}: {last_err}')\n"
        "    await asyncio.gather(*(one(x) for x in items))\n"
        "asyncio.run(run_all(json.loads(sys.stdin.read())))\n"
    )
    proc = subprocess.run(
        [py_exe, "-c", helper_code],
        input=json.dumps(jobs),
        text=True,
        capture_output=True,
        encoding="utf-8",
    )
    if proc.returncode != 0:
        raise RuntimeError(f"Edge-TTS batch synthesis failed ({proc.returncode}): {proc.stderr}")


def _synth_kokoro_raw_wav(text: str, kokoro_voice: str, speed_str: str, out_wav: str, tts_url: str | None = None) -> None:
    if os.path.isfile(out_wav) and os.path.getsize(out_wav) > 800:
        return
    try:
        spd = float(speed_str)
    except ValueError:
        spd = 1.0
    url = (tts_url or os.environ.get("ANTS_SPEACHES_URL") or DEFAULT_TTS_URL).strip()
    payload = json.dumps(
        {
            "model": DEFAULT_TTS_MODEL,
            "voice": kokoro_voice,
            "input": text,
            "response_format": "wav",
            "speed": spd,
        }
    ).encode("utf-8")
    req = urllib.request.Request(url, data=payload, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=20.0) as resp:
        raw_bytes = resp.read()
    pcm, src_sr = dsp.read_speaches_wav(raw_bytes)
    dsp.write_wav_48k(out_wav, dsp.upsample_to_48k(pcm, src_sr))


def _apply_voices_tab_ffmpeg_recipe(raw_audio_path: str, recipe: VoiceTabRecipe, ffmpeg_exe: str) -> np.ndarray:
    """Run the exact Voices Tab ffmpeg formantScale (`asetrate` + `atempo`) and `eq` chain at 48 kHz."""
    chain = [
        "aresample=48000,aformat=sample_fmts=fltp:channel_layouts=mono",
        "silenceremove=start_periods=1:start_threshold=-45dB:start_duration=0.012",
        "areverse,silenceremove=start_periods=1:start_threshold=-45dB:start_duration=0.02,areverse",
    ]
    fs = recipe.formant_scale
    if abs(fs - 1.0) > 1e-4:
        tempo = 1.0 / fs
        chain.append(f"asetrate=48000*{fs:.4f},aresample=48000,atempo={tempo:.4f}")
    if recipe.eq:
        chain.append(recipe.eq)
    chain.append("aresample=48000")
    af = ",".join(chain)

    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tmp_wav = tf.name
    try:
        proc = subprocess.run(
            [
                ffmpeg_exe,
                "-hide_banner",
                "-y",
                "-i",
                raw_audio_path,
                "-af",
                af,
                "-ar",
                "48000",
                "-ac",
                "1",
                "-c:a",
                "pcm_s16le",
                tmp_wav,
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if proc.returncode != 0:
            raise RuntimeError(f"ffmpeg Voices Tab filter failed: {proc.stderr}")
        with wave.open(tmp_wav, "rb") as wf:
            pcm = np.frombuffer(wf.readframes(wf.getnframes()), dtype="<i2").astype(np.float64) / 32768.0
        return pcm
    finally:
        if os.path.exists(tmp_wav):
            try:
                os.remove(tmp_wav)
            except OSError:
                pass


def synth_fallback_formant_bark_48k(spec: VoiceCueSpec) -> np.ndarray:
    """Deterministic low-baritone multi-formant vocalizer for headless CI unit tests without TTS/network."""
    rng = dsp.rng_for(f"vo_fallback_{spec.filename}_{spec.line}")
    words = [w for w in spec.line.replace("!", "").replace("?", "").replace(".", "").replace(",", "").split() if w]
    n_syll = max(2, min(7, sum(max(1, len(w) // 3) for w in words)))
    dur = min(0.95, 0.14 * n_syll + 0.08)
    n = int(round(dur * SR))
    out = np.zeros(n, dtype=np.float64)
    base_f0 = {
        "combat": 98.0,
        "fire": 112.0,
        "swimmer": 118.0,
        "bomber": 124.0,
        "worker": 128.0,
        "thief": 134.0,
    }[spec.ant_class]
    for k in range(n_syll):
        st = 0.01 + k * 0.125
        sdur = 0.115
        t = dsp.time_grid(sdur)
        f0 = base_f0 * rng.uniform(0.94, 1.08)
        glottal = dsp.chirp_osc(
            t, f0, f0 * rng.uniform(0.95, 1.05), harmonics=((1, 1.0), (2, 0.65), (3, 0.45), (4, 0.30), (5, 0.18))
        )
        f1 = rng.uniform(360.0, 660.0)
        f2 = rng.uniform(980.0, 1950.0)
        voiced = 0.62 * dsp.biquad_peaking(glottal, f1, 3.0, 8.5) + 0.38 * dsp.biquad_peaking(glottal, f2, 3.5, 6.5)
        voiced *= dsp.adsr_exp(len(t), 0.008, 0.055)
        dsp.mix_at(out, voiced, st, 0.85)
    return out


def _apply_signature_accent(y: np.ndarray, spec: VoiceCueSpec) -> np.ndarray:
    """Layer subtle grounded military/tactical foley accents (torch ignition, steel pin, regulator breath)."""
    if spec.accent_fx == "none" or len(y) == 0:
        return y
    rng = dsp.rng_for(f"adult_accent_{spec.filename}")
    pad_tail = int(0.18 * SR) if spec.accent_fx in ("torch_whoosh", "ordnance_arm", "regulator_breath") else int(0.08 * SR)
    ext = np.zeros(len(y) + pad_tail, dtype=np.float64)
    ext[: len(y)] = y
    tail_t0 = max(0.02, (len(y) - int(0.06 * SR)) / SR)

    if spec.accent_fx == "torch_whoosh":
        tn = int(0.24 * SR)
        exc = np.zeros(tn, dtype=np.float64)
        exc[6] = 1.0
        flint = dsp.modal_bank(exc, [980.0, 2180.0, 3840.0], [0.010, 0.006, 0.004], [0.8, 0.85, 0.5])
        gust = dsp.butter_bp(dsp.pink_noise(rng, tn), 85.0, 1450.0, order=2) * dsp.adsr_exp(tn, 0.012, 0.085)
        dsp.mix_at(ext, 1.8 * flint + 0.34 * gust, tail_t0, 0.55)
    elif spec.accent_fx == "ordnance_arm":
        on = int(0.20 * SR)
        exc = np.zeros(on, dtype=np.float64)
        exc[5] = 1.0
        pin = dsp.modal_bank(exc, [720.0, 1540.0, 2890.0], [0.014, 0.009, 0.005], [0.9, 0.75, 0.45])
        burn = dsp.butter_bp(dsp.pink_noise(rng, on), 1200.0, 5600.0) * dsp.adsr_exp(on, 0.010, 0.075)
        dsp.mix_at(ext, 2.2 * pin + 0.20 * burn, tail_t0, 0.45)
    elif spec.accent_fx == "regulator_breath":
        rn = int(0.20 * SR)
        breath = dsp.butter_bp(dsp.pink_noise(rng, rn), 220.0, 1950.0, order=2) * dsp.adsr_exp(rn, 0.018, 0.075)
        dsp.mix_at(ext, breath, tail_t0, 0.18)
    elif spec.accent_fx == "armor_thud":
        th_t = dsp.time_grid(0.12)
        th = np.tanh(1.5 * dsp.chirp_osc(th_t, 115.0, 46.0, curve=0.5)) * dsp.adsr_exp(len(th_t), 0.001, 0.038)
        dsp.mix_at(ext, th, max(0.004, tail_t0 - 0.015), 0.34)
    elif spec.accent_fx == "latch_lock":
        ln = int(0.14 * SR)
        exc = np.zeros(ln, dtype=np.float64)
        exc[4] = 1.0
        exc[int(0.028 * SR)] = 0.72
        latch = dsp.modal_bank(exc, [780.0, 1620.0, 2860.0], [0.016, 0.011, 0.006], [0.9, 0.7, 0.4])
        dsp.mix_at(ext, 2.0 * latch, tail_t0, 0.36)
    return ext


def render_all_voice_cues(
    cues: list[VoiceCueSpec],
    active_cast: dict[str, VoiceTabRecipe],
    tts_mode: str = "voices_tab",
    edge_python: str | None = None,
    ffmpeg_bin: str | None = None,
    tts_url: str | None = None,
    raw_cache_dir: str | None = None,
) -> tuple[dict[str, np.ndarray], set[str]]:
    """Render all voice cues via Voices Tab Edge-TTS/Kokoro + ffmpeg recipes (or offline fallback)."""
    rendered: dict[str, np.ndarray] = {}
    backends: set[str] = set()

    if tts_mode == "fallback":
        for spec in cues:
            y = _apply_signature_accent(synth_fallback_formant_bark_48k(spec), spec)
            rendered[spec.filename] = dsp.master_voice_bark(y, target_lufs=-14.0, ceiling_dbtp=-1.0, sr=SR)
        backends.add("formant-fallback")
        return rendered, backends

    ffmpeg_exe = resolve_ffmpeg_bin(ffmpeg_bin)
    temp_ctx = tempfile.TemporaryDirectory() if not raw_cache_dir else None
    cache_dir = raw_cache_dir or temp_ctx.name  # type: ignore[union-attr]
    os.makedirs(cache_dir, exist_ok=True)

    try:
        edge_jobs: list[dict] = []
        raw_paths: dict[str, str] = {}
        for spec in cues:
            rec = active_cast[spec.ant_class]
            sig = hashlib.sha1(f"{rec.candidate_id}|{rec.voice}|{rec.rate}|{rec.pitch}|{spec.line}".encode("utf-8")).hexdigest()[:12]
            if rec.voice.startswith("kokoro:"):
                kv = rec.voice.split(":", 1)[1]
                rpath = os.path.join(cache_dir, f"{spec.filename[:-4]}_{sig}.wav")
                _synth_kokoro_raw_wav(spec.line, kv, rec.rate, rpath, tts_url=tts_url)
                raw_paths[spec.filename] = rpath
                backends.add("voices-tab-kokoro-ffmpeg")
            else:
                rpath = os.path.join(cache_dir, f"{spec.filename[:-4]}_{sig}.mp3")
                edge_jobs.append(
                    {
                        "text": spec.line,
                        "voice": rec.voice,
                        "rate": rec.rate,
                        "pitch": rec.pitch,
                        "out_path": rpath,
                    }
                )
                raw_paths[spec.filename] = rpath
                backends.add("voices-tab-edge-tts-ffmpeg")

        if edge_jobs:
            _batch_synth_edge_mp3s(edge_jobs, edge_python=edge_python)

        for spec in cues:
            rec = active_cast[spec.ant_class]
            processed = _apply_voices_tab_ffmpeg_recipe(raw_paths[spec.filename], rec, ffmpeg_exe)
            if spec.ant_class == "swimmer" and "lowpass" not in rec.eq:
                processed = dsp.combat_rebreather_filter(processed, sr=SR)
            processed = _apply_signature_accent(processed, spec)
            rendered[spec.filename] = dsp.master_voice_bark(processed, target_lufs=-14.0, ceiling_dbtp=-1.0, sr=SR)
        return rendered, backends
    finally:
        if temp_ctx is not None:
            temp_ctx.cleanup()
