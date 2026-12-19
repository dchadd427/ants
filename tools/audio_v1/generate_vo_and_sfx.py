#!/usr/bin/env python3
"""Generate the 100% original 48 kHz Steam v1 SFX & Voices-Tab-driven squad voice pack (#432)."""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
import sys
from typing import Callable

import numpy as np

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO_ROOT not in sys.path:
    sys.path.insert(0, REPO_ROOT)

from tools.audio_v1 import dsp_core as dsp  # noqa: E402
from tools.audio_v1 import sfx_foley as foley  # noqa: E402
from tools.audio_v1 import voice_barks as vo  # noqa: E402


@dataclass(frozen=True)
class SfxCueSpec:
    sound_id: int
    filename: str
    category: str
    description: str
    synth_fn: Callable[[], np.ndarray]


def build_classic_sfx_specs() -> list[SfxCueSpec]:
    """All 56 non-voice classic SFX slots (the other 35 of 000..090 are voice slots)."""
    return [
        SfxCueSpec(0, "sound_000_buttonclick.wav", "sfx", "Dark-slate & walnut mechanical UI toggle click", lambda: foley.synth_button_click("btn_0")),
        SfxCueSpec(1, "sound_001_powerupc.wav", "sfx", "Field med-kit latch and low bronze fifth", lambda: foley.synth_powerup("heal")),
        SfxCueSpec(2, "sound_002_powerupc2.wav", "sfx", "Ordnance kit bolt lock and low brass power fifth", lambda: foley.synth_powerup("chime")),
        SfxCueSpec(3, "sound_003_combatnetfairy.wav", "sfx", "Close-quarters armored CQC brawl impacts", lambda: foley.synth_combat_foley("scuffle", "scuffle_3")),
        SfxCueSpec(4, "sound_004_bombexp.wav", "sfx", "40-90 Hz sub concussion blast and gravel fallout", lambda: foley.synth_bomb_explosion("bombexp_4")),
        SfxCueSpec(5, "sound_005_fireburnout.wav", "sfx", "Cooling charred timber and ash collapse", lambda: foley.synth_fire("burnout")),
        SfxCueSpec(6, "sound_006_mslogo.wav", "sfx", "Dark cinematic taiko and low-brass studio crest", lambda: foley.synth_ui_and_match_cues("crest")),
        SfxCueSpec(40, "sound_040_powerupd.wav", "sfx", "Jammed mechanism dead-stop thud", lambda: foley.synth_powerup("blocked")),
        SfxCueSpec(41, "sound_041_playerout.wav", "sfx", "Colony eliminated low war-horn cadence", lambda: foley.synth_ui_and_match_cues("playerout")),
        SfxCueSpec(42, "sound_042_losers.wav", "sfx", "Match defeat taiko and dark minor brass stinger", lambda: foley.synth_ui_and_match_cues("losers")),
        SfxCueSpec(43, "sound_043_exithill.wav", "sfx", "Earthen bunker emergence scuff and gravel shift", lambda: foley.synth_ui_and_match_cues("exithill")),
        SfxCueSpec(44, "sound_044_countdwn.wav", "sfx", "Precision steel field-chronometer escapement tick", lambda: foley.synth_ui_and_match_cues("countdwn")),
        SfxCueSpec(45, "sound_045_chatsnda.wav", "sfx", "Muted dark-wood field comms outgoing pulse", lambda: foley.synth_ui_and_match_cues("chatsnda")),
        SfxCueSpec(46, "sound_046_chatsnd.wav", "sfx", "Muted dark-wood field comms incoming pulse", lambda: foley.synth_ui_and_match_cues("chatsnd")),
        SfxCueSpec(47, "sound_047_bump.wav", "sfx", "Armored chitin plate collision thud", lambda: foley.synth_combat_foley("bump", "bump_47")),
        SfxCueSpec(48, "sound_048_anthill.wav", "sfx", "Bunker breach low tactical war-horn alert", lambda: foley.synth_ui_and_match_cues("anthill")),
        SfxCueSpec(49, "sound_049_allyoff.wav", "sfx", "Alliance broken dark low-brass sting", lambda: foley.synth_ui_and_match_cues("allyoff")),
        SfxCueSpec(50, "sound_050_allyon.wav", "sfx", "Alliance forged taiko and low-brass chord", lambda: foley.synth_ui_and_match_cues("allyon")),
        SfxCueSpec(51, "sound_051_allypro.wav", "sfx", "Alliance proposal low horn motif", lambda: foley.synth_ui_and_match_cues("allypro")),
        SfxCueSpec(52, "sound_052_allynot.wav", "sfx", "Alliance refused low horn descent", lambda: foley.synth_ui_and_match_cues("allynot")),
        SfxCueSpec(53, "sound_053_allyyes.wav", "sfx", "Alliance confirmed low-brass fifth resolve", lambda: foley.synth_ui_and_match_cues("allyyes")),
        SfxCueSpec(54, "sound_054_30sec.wav", "sfx", "30 seconds remaining double cast-iron strike", lambda: foley.synth_ui_and_match_cues("30sec")),
        SfxCueSpec(55, "sound_055_1min.wav", "sfx", "1 minute remaining deep cast-iron command strike", lambda: foley.synth_ui_and_match_cues("1min")),
        SfxCueSpec(56, "sound_056_winner.wav", "sfx", "Cinematic taiko and low-brass victory fanfare", lambda: foley.synth_ui_and_match_cues("winner")),
        SfxCueSpec(57, "sound_057_attack.wav", "sfx", "Visceral chitin and bone melee impact", lambda: foley.synth_combat_foley("melee", "atk_57")),
        SfxCueSpec(58, "sound_058_underattack.wav", "sfx", "Colony under attack low tactical horn pulse", lambda: foley.synth_ui_and_match_cues("underattack")),
        SfxCueSpec(61, "sound_061_antstop.wav", "sfx", "Crisp boot halt and damped slate click", lambda: foley.synth_ui_and_match_cues("antstop")),
        SfxCueSpec(62, "sound_062_powerdrip.wav", "sfx", "Supply pod turf impact and steel latch", lambda: foley.synth_powerup("drip")),
        SfxCueSpec(63, "sound_063_cantgo.wav", "sfx", "Non-fatiguing low dead-bolt stop", lambda: foley.synth_ui_and_match_cues("cantgo")),
        SfxCueSpec(64, "sound_064_flythumpa.wav", "sfx", "Blast-thrown body dirt and gravel impact A", lambda: foley.synth_combat_foley("flythump", "fly_64", 1.0)),
        SfxCueSpec(65, "sound_065_flythumpb.wav", "sfx", "Blast-thrown body dirt and gravel impact B", lambda: foley.synth_combat_foley("flythump", "fly_65", 0.92)),
        SfxCueSpec(66, "sound_066_harvest.wav", "sfx", "Dry organic ration shear and crust fracture", lambda: foley.synth_harvest("harv_66")),
        SfxCueSpec(67, "sound_067_firestarta.wav", "sfx", "Pressurized fuel valve and blowtorch jet roar", lambda: foley.synth_fire("beam")),
        SfxCueSpec(68, "sound_068_firestartb.wav", "sfx", "Napalm ignition whump and roaring flame wall", lambda: foley.synth_fire("erupt")),
        SfxCueSpec(69, "sound_069_fireextinguish.wav", "sfx", "Industrial CO2 discharge and wet steam quench", lambda: foley.synth_fire("extinguish")),
        SfxCueSpec(70, "sound_070_stun.wav", "sfx", "Concussive shell-shock thud and low pressure ring", lambda: foley.synth_ui_and_match_cues("stun")),
        SfxCueSpec(71, "sound_071_splash.wav", "sfx", "Deep water-mass plunge and hydro-turbulence", lambda: foley.synth_water("splash", "spl_71")),
        SfxCueSpec(72, "sound_072_antdrown.wav", "sfx", "Submerged hydro-muffle and heavy water churn", lambda: foley.synth_water("drown", "drn_72")),
        SfxCueSpec(73, "sound_073_bombdrop.wav", "sfx", "Heavy steel ordnance set-down thud", lambda: foley.synth_bomb_aux("drop")),
        SfxCueSpec(74, "sound_074_bombmuffle.wav", "sfx", "Smothered blast concussion and venting gas", lambda: foley.synth_bomb_aux("muffle")),
        SfxCueSpec(75, "sound_075_attack_alt.wav", "sfx", "Close-quarters chitin strike variant", lambda: foley.synth_combat_foley("melee_alt", "atk_75", 1.06)),
        SfxCueSpec(76, "sound_076_FlyThumpB.wav", "sfx", "Blast-thrown body packed-earth impact C", lambda: foley.synth_combat_foley("flythump", "fly_76", 1.06)),
        SfxCueSpec(77, "sound_077_harvest_alt.wav", "sfx", "Ration grab shear variant", lambda: foley.synth_harvest("harv_77", 1.06, alt=True)),
        SfxCueSpec(78, "sound_078_attack2.wav", "sfx", "Heavy armored frontline haymaker thud", lambda: foley.synth_combat_foley("heavy", "hvy_78")),
        SfxCueSpec(79, "sound_079_waterattack.wav", "sfx", "Aquatic surface chop and hydro impact", lambda: foley.synth_water("waterattack", "watk_79")),
        SfxCueSpec(80, "sound_080_wateraction.wav", "sfx", "Deep water tactical swim wake", lambda: foley.synth_water("wateraction", "wact_80")),
        SfxCueSpec(81, "sound_081_shovelgravel.wav", "sfx", "Forged-steel spade biting into coarse stone and gravel", lambda: foley.synth_shovel_gravel("shvg_81")),
        SfxCueSpec(82, "sound_082_shovelwater.wav", "sfx", "Timber pontoon and steel spade seating in water", lambda: foley.synth_water("shovelwater", "shvw_82")),
        SfxCueSpec(83, "sound_083_theifwhip.wav", "sfx", "Braided leather tactical cord crack", lambda: foley.synth_combat_foley("whip", "whip_83")),
        SfxCueSpec(84, "sound_084_steala.wav", "sfx", "Covert canvas gear brush and tunnel breach", lambda: foley.synth_thief_steal("dive")),
        SfxCueSpec(85, "sound_085_stealb.wav", "sfx", "Canvas pack and supply buckle cinch", lambda: foley.synth_thief_steal("rummage")),
        SfxCueSpec(86, "sound_086_stealc.wav", "sfx", "Tunnel exfil scuff and steel carabiner lock", lambda: foley.synth_thief_steal("emerge")),
        SfxCueSpec(87, "sound_087_scoreup.wav", "sfx", "Supply crate thud and low bronze fifth", lambda: foley.synth_ui_and_match_cues("scoreup")),
        SfxCueSpec(88, "sound_088_scoredn.wav", "sfx", "Iron hasp unlatch and dark low-brass drop", lambda: foley.synth_ui_and_match_cues("scoredn")),
        SfxCueSpec(89, "sound_089_navbuttonclick.wav", "sfx", "Subtle dark-slate navigation switch click", lambda: foley.synth_button_click("nav_89", nav=True)),
        SfxCueSpec(90, "sound_090_bombpick.wav", "sfx", "Steel safety-pin pull and chemical fuse burn", lambda: foley.synth_bomb_aux("pick")),
    ]


def build_rapid_variant_specs() -> list[SfxCueSpec]:
    """3 subtle multi-variants (_v1.._v3) for rapid-fire gameplay sounds."""
    pitches = (0.95, 1.00, 1.055)
    families: list[tuple[int, str, str, Callable[[str, float], np.ndarray]]] = [
        (0, "sound_000_buttonclick", "Button click", lambda tag, p: foley.synth_button_click(tag, pitch_mul=p)),
        (57, "sound_057_attack", "Melee strike", lambda tag, p: foley.synth_combat_foley("melee", tag, pitch_mul=p)),
        (66, "sound_066_harvest", "Harvest shear", lambda tag, p: foley.synth_harvest(tag, pitch_mul=p)),
        (71, "sound_071_splash", "Water plunge", lambda tag, p: foley.synth_water("splash", tag, pitch_mul=p)),
        (78, "sound_078_attack2", "Heavy punch", lambda tag, p: foley.synth_combat_foley("heavy", tag, pitch_mul=p)),
        (81, "sound_081_shovelgravel", "Shovel gravel", lambda tag, p: foley.synth_shovel_gravel(tag, pitch_mul=p)),
        (82, "sound_082_shovelwater", "Shovel water", lambda tag, p: foley.synth_water("shovelwater", tag, pitch_mul=p)),
        (89, "sound_089_navbuttonclick", "Nav click", lambda tag, p: foley.synth_button_click(tag, pitch_mul=p, nav=True)),
    ]
    specs: list[SfxCueSpec] = []
    for sid, stem, label, fn in families:
        for idx, pm in enumerate(pitches, start=1):
            fname = f"{stem}_v{idx}.wav"
            tag = f"{stem}_variant_{idx}"
            specs.append(
                SfxCueSpec(
                    sound_id=sid,
                    filename=fname,
                    category="sfx_variant",
                    description=f"{label} multi-variant v{idx}",
                    synth_fn=(lambda f=fn, t=tag, p=pm: f(t, p)),
                )
            )
    return specs


STEAM_V1_SFX_NAMES: tuple[tuple[int, str, str], ...] = (
    (91, "cliff_fall.wav", "Accelerating canyon wind-shear and loose shale scatter (#376)"),
    (92, "cliff_splat.wav", "Heavy armored body and chitin crunch on stone/earth (#376)"),
    (93, "platform_glide.wav", "Cast-iron rollers and steel cable tension rumble (#400)"),
    (94, "platform_dock.wav", "Sandstone pier thud and cast-iron clamp lock (#400)"),
    (95, "volcano_warning.wav", "35-80 Hz seismic rumble and industrial bulkhead warning pulse (#418)"),
    (96, "volcano_erupt.wav", "Caldera concussion boom, magma roar, and basalt boulder fallout (#418)"),
    (97, "lava_burn.wav", "Superheated molten rock hiss and viscous magma churn (#418)"),
    (98, "emote_wave.wav", "Tactical harness shift and double gauntlet tap (#422)"),
    (99, "emote_cheer.wav", "Armored chest salute thud and low war-horn fifth (#422)"),
    (100, "emote_taunt.wav", "Heavy double chitin chest-beat and weapon rack clack (#422)"),
    (101, "emote_dance.wav", "Rhythmic 4-beat combat-boot stomp cadence on packed earth (#422)"),
)


def build_steam_v1_sfx_specs() -> list[SfxCueSpec]:
    specs: list[SfxCueSpec] = []
    for sid, fname, desc in STEAM_V1_SFX_NAMES:
        cue_key = fname[:-4]
        specs.append(SfxCueSpec(sid, fname, "steam_v1_sfx", desc, lambda k=cue_key: foley.synth_steam_v1_feature(k)))
    return specs


def concat_showcase(clips: list[tuple[np.ndarray, float]]) -> np.ndarray:
    chunks: list[np.ndarray] = [np.zeros(int(0.08 * dsp.SAMPLE_RATE), dtype=np.float64)]
    for clip, gap_sec in clips:
        chunks.append(np.asarray(clip, dtype=np.float64))
        if gap_sec > 0.0:
            chunks.append(np.zeros(int(round(gap_sec * dsp.SAMPLE_RATE)), dtype=np.float64))
    full = np.concatenate(chunks)
    return dsp.soft_limit_true_peak(full, ceiling_dbtp=-1.0)


def generate_pack(
    out_sfx_dir: str,
    manifest_path: str | None = None,
    tts_mode: str = "voices_tab",
    tts_url: str | None = None,
    voice_cast_path: str | None = None,
    picks_json_path: str | None = None,
    pick_overrides: dict[str, str] | None = None,
    edge_python: str | None = None,
    ffmpeg_bin: str | None = None,
    raw_cache_dir: str | None = None,
    voices_audition_path: str | None = None,
    sfx_audition_path: str | None = None,
) -> dict:
    """Render all 91 classic slots + 24 variants + 11 Steam v1 SFX + 24 emote barks + showcases."""
    os.makedirs(out_sfx_dir, exist_ok=True)
    active_cast = vo.load_active_cast(
        voice_cast_path=voice_cast_path,
        picks_json_path=picks_json_path,
        overrides=pick_overrides,
    )
    all_vo_cues = list(vo.CLASSIC_VOICE_CUES) + list(vo.EMOTE_VOICE_CUES)
    vo_waves, tts_backends_used = vo.render_all_voice_cues(
        cues=all_vo_cues,
        active_cast=active_cast,
        tts_mode=tts_mode,
        edge_python=edge_python,
        ffmpeg_bin=ffmpeg_bin,
        tts_url=tts_url,
        raw_cache_dir=raw_cache_dir,
    )

    rendered_waves: dict[str, np.ndarray] = {}
    entries: list[dict] = []

    for v_spec in all_vo_cues:
        samples = vo_waves[v_spec.filename]
        rendered_waves[v_spec.filename] = samples
        out_path = os.path.join(out_sfx_dir, v_spec.filename)
        meta = dsp.write_wav_48k(out_path, samples)
        rec = active_cast[v_spec.ant_class]
        meta.update(
            {
                "sound_id": v_spec.sound_id,
                "category": "emote_voice" if v_spec.sound_id >= 102 else "voice",
                "ant_class": v_spec.ant_class,
                "role": v_spec.role,
                "voices_tab_id": rec.candidate_id,
                "voice_id": rec.voice,
                "line": v_spec.line,
                "accent_fx": v_spec.accent_fx,
                "leading_pad_ms": round(dsp.leading_silence_ms(samples), 2),
                "rel_path": f"sfx/{v_spec.filename}",
            }
        )
        entries.append(meta)

    all_sfx_specs = build_classic_sfx_specs() + build_rapid_variant_specs() + build_steam_v1_sfx_specs()
    for s_spec in all_sfx_specs:
        samples = s_spec.synth_fn()
        rendered_waves[s_spec.filename] = samples
        out_path = os.path.join(out_sfx_dir, s_spec.filename)
        meta = dsp.write_wav_48k(out_path, samples)
        meta.update(
            {
                "sound_id": s_spec.sound_id,
                "category": s_spec.category,
                "description": s_spec.description,
                "leading_pad_ms": round(dsp.leading_silence_ms(samples), 2),
                "rel_path": f"sfx/{s_spec.filename}",
            }
        )
        entries.append(meta)

    entries.sort(key=lambda e: (int(e["sound_id"]), str(e["filename"])))
    classic_slots = sorted({int(e["sound_id"]) for e in entries if 0 <= int(e["sound_id"]) <= 90 and e["category"] != "sfx_variant"})

    manifest = {
        "schema_version": 1,
        "pack_name": "steam_v1_original_sfx_and_voices",
        "issue": 432,
        "sample_rate": dsp.SAMPLE_RATE,
        "channels": 1,
        "bits_per_sample": 16,
        "target_voice_lufs": -14.0,
        "true_peak_ceiling_dbtp": -1.0,
        "voice_cast_config": "tools/audio_v1/voice_cast.json",
        "tts_backends_used": sorted(tts_backends_used),
        "counts": {
            "total_files": len(entries),
            "classic_91_slots": len(classic_slots),
            "classic_voice_slots": len(vo.CLASSIC_VOICE_CUES),
            "classic_foley_slots": len(build_classic_sfx_specs()),
            "rapid_fire_variants": len(build_rapid_variant_specs()),
            "steam_v1_feature_sfx": len(STEAM_V1_SFX_NAMES),
            "emote_voice_barks": len(vo.EMOTE_VOICE_CUES),
        },
        "active_voices_tab_cast": {
            k: {
                "candidate_id": r.candidate_id,
                "title": r.title,
                "voice": r.voice,
                "rate": r.rate,
                "pitch": r.pitch,
                "formantScale": r.formant_scale,
            }
            for k, r in active_cast.items()
        },
        "files": entries,
    }

    if manifest_path:
        os.makedirs(os.path.dirname(os.path.abspath(manifest_path)), exist_ok=True)
        with open(manifest_path, "w", encoding="utf-8", newline="\n") as mf:
            json.dump(manifest, mf, indent=2)
            mf.write("\n")

    if voices_audition_path:
        class_showcase_files = [
            # Combat (combat_v2): Ready -> Move -> Attack -> Taunt
            ("sound_027_combrdy1.wav", 0.26),
            ("sound_029_combgo2.wav", 0.26),
            ("sound_059_combat1.wav", 0.26),
            ("vo_combat_emote3.wav", 0.62),
            # Bomber (bomber_v2): Ready -> Ability -> Attack -> Taunt
            ("sound_036_bombrdy.wav", 0.26),
            ("sound_039_bombdo.wav", 0.26),
            ("sound_038_bombattack.wav", 0.26),
            ("vo_bomber_emote3.wav", 0.62),
            # Fire (fire_v4): Ready -> Ability -> Attack -> Cheer
            ("sound_022_firerdy.wav", 0.26),
            ("sound_025_firedo.wav", 0.26),
            ("sound_024_fireattack.wav", 0.26),
            ("vo_fire_emote2.wav", 0.62),
            # Thief (thief_v12): Ready -> Move -> Ability -> Taunt
            ("sound_018_theifrdy.wav", 0.26),
            ("sound_019_theifgo.wav", 0.26),
            ("sound_021_theifdo.wav", 0.26),
            ("vo_thief_emote3.wav", 0.62),
            # Swimmer (swimmer_v5): Ready -> Move -> Ability -> Taunt
            ("sound_032_brdgrdy.wav", 0.26),
            ("sound_033_brdggo.wav", 0.26),
            ("sound_035_brdgdo.wav", 0.26),
            ("vo_swimmer_emote3.wav", 0.62),
            # Worker (worker_v3): Ready -> Move -> Haul -> Wave
            ("sound_014_gantrdy.wav", 0.26),
            ("sound_017_gantgo.wav", 0.26),
            ("sound_015_gantcommand.wav", 0.26),
            ("vo_worker_emote1.wav", 0.20),
        ]
        divider = foley.synth_button_click("showcase_div", nav=True) * 0.55
        vo_reel: list[tuple[np.ndarray, float]] = []
        for idx, (fname, gap) in enumerate(class_showcase_files):
            if idx % 4 == 0 and idx > 0:
                vo_reel.append((divider, 0.16))
            vo_reel.append((rendered_waves[fname], gap))
        dsp.write_wav_48k(voices_audition_path, concat_showcase(vo_reel))

    if sfx_audition_path:
        sfx_showcase_files = [
            ("sound_000_buttonclick.wav", 0.20),
            ("sound_002_powerupc2.wav", 0.26),
            ("sound_087_scoreup.wav", 0.32),
            ("sound_066_harvest.wav", 0.24),
            ("sound_078_attack2.wav", 0.32),
            ("sound_090_bombpick.wav", 0.12),
            ("sound_004_bombexp.wav", 0.38),
            ("sound_067_firestarta.wav", 0.08),
            ("sound_068_firestartb.wav", 0.18),
            ("sound_069_fireextinguish.wav", 0.36),
            ("sound_071_splash.wav", 0.28),
            ("sound_081_shovelgravel.wav", 0.28),
            ("cliff_fall.wav", 0.02),
            ("cliff_splat.wav", 0.38),
            ("platform_glide.wav", 0.04),
            ("platform_dock.wav", 0.38),
            ("volcano_warning.wav", 0.10),
            ("volcano_erupt.wav", 0.20),
            ("lava_burn.wav", 0.38),
            ("emote_taunt.wav", 0.24),
            ("sound_056_winner.wav", 0.15),
        ]
        sfx_reel = [(rendered_waves[fname], gap) for fname, gap in sfx_showcase_files]
        dsp.write_wav_48k(sfx_audition_path, concat_showcase(sfx_reel))

    return manifest


def _parse_overrides(items: list[str] | None) -> dict[str, str]:
    out: dict[str, str] = {}
    for item in items or []:
        if "=" not in item:
            raise ValueError(f"--set-pick expects CLASS=CANDIDATE_ID, got '{item}'")
        k, v = item.split("=", 1)
        out[k.strip()] = v.strip()
    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Generate 48 kHz Steam v1 original SFX & Voices-Tab squad voices (#432).")
    parser.add_argument("--out-dir", required=True, help="Output directory for 48 kHz sfx WAV files")
    parser.add_argument("--manifest", default=None, help="Optional output path for manifest.json")
    parser.add_argument("--tts-mode", choices=("voices_tab", "fallback"), default="voices_tab")
    parser.add_argument("--voice-cast", default=None, help="Path to voice_cast.json (defaults to tools/audio_v1/voice_cast.json)")
    parser.add_argument("--picks-json", default=None, help="Optional path to Ants HQ voice_lab/picks.json")
    parser.add_argument("--set-pick", action="append", default=None, help="Override class pick (e.g. combat=combat_v2)")
    parser.add_argument("--edge-python", default=None, help="Optional Python interpreter with edge_tts installed")
    parser.add_argument("--ffmpeg", default=None, help="Optional ffmpeg binary path")
    parser.add_argument("--tts-url", default=None, help="Optional local Kokoro /v1/audio/speech URL for kokoro:* picks")
    parser.add_argument("--raw-cache-dir", default=None, help="Optional directory to cache raw TTS clips")
    parser.add_argument("--voices-audition", default=None, help="Optional path for 6-class voice showcase WAV")
    parser.add_argument("--sfx-audition", default=None, help="Optional path for Steam v1 SFX showcase WAV")
    args = parser.parse_args(argv)

    manifest = generate_pack(
        out_sfx_dir=args.out_dir,
        manifest_path=args.manifest,
        tts_mode=args.tts_mode,
        tts_url=args.tts_url,
        voice_cast_path=args.voice_cast,
        picks_json_path=args.picks_json,
        pick_overrides=_parse_overrides(args.set_pick),
        edge_python=args.edge_python,
        ffmpeg_bin=args.ffmpeg,
        raw_cache_dir=args.raw_cache_dir,
        voices_audition_path=args.voices_audition,
        sfx_audition_path=args.sfx_audition,
    )
    counts = manifest["counts"]
    cast_summary = ", ".join(f"{k}={v['candidate_id']}" for k, v in manifest["active_voices_tab_cast"].items())
    print(
        f"Generated {counts['total_files']} WAV files @ {manifest['sample_rate']} Hz "
        f"(classic={counts['classic_91_slots']}/91, variants={counts['rapid_fire_variants']}, "
        f"steam_v1_sfx={counts['steam_v1_feature_sfx']}, emotes_vo={counts['emote_voice_barks']})\n"
        f"Active Voices Tab cast: {cast_summary}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
