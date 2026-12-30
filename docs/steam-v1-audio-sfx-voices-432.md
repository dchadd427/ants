# Steam v1 Original 48 kHz SFX & Voices-Tab Squad Voice Pipeline (Issue #432)

## Overview

`tools/audio_v1/generate_vo_and_sfx.py` builds a **100% original, storefront-clean 48 kHz / 16-bit PCM mono WAV sound effects and mature tactical squad voice pack** aligned with **"Tiny Soldiers. Total War."** for the `assets/audio_v1/sfx/` overlay directory.

- **Voices (`tools/audio_v1/voice_barks.py`, `tools/audio_v1/voice_cast.json`):** Driven directly by the Voices Tab recipe registry (`edge_tts` + `Kokoro-82M` + `ffmpeg` `asetrate`/`atempo` formant scaling and parametric EQ). Passing `--picks-json <picks.json>` or `--set-pick <class>=<candidate_id>` regenerates any class's 48 kHz game WAVs from any starred Voices Tab candidate in a single command.
- **Foley & Tactical Stingers (`tools/audio_v1/sfx_foley.py`):** Synthesized via deterministic physical-modeling DSP (zero toy chimes, cartoon whistles, or synth bloops).

## Pack Coverage (`assets/audio_v1/manifest.json`)

| Category | Count | Filename Pattern / Scope |
|---|---|---|
| Classic Voice Slots | 35 | `sound_007_rndm6.wav`..`sound_039_bombdo.wav` plus `sound_059_combat1.wav` and `sound_060_combat2.wav` (`CombatAttack1`/`2`) |
| Classic Foley & UI Slots | 56 | Remaining slots across `sound_000_buttonclick.wav`..`sound_090_bombpick.wav` (**91 / 91** 1-to-1 slot parity) |
| Rapid-Fire Multi-Variants | 24 | `_v1`..`_v3` pitch- and grain-varied companions for `buttonclick`, `navbuttonclick`, `attack`, `attack2`, `harvest`, `splash`, `shovelgravel`, and `shovelwater` |
| Steam v1 Feature SFX | 11 | `cliff_fall.wav`, `cliff_splat.wav`, `platform_glide.wav`, `platform_dock.wav`, `volcano_warning.wav`, `volcano_erupt.wav`, `lava_burn.wav`, `emote_wave.wav`, `emote_cheer.wav`, `emote_taunt.wav`, `emote_dance.wav` |
| `Ctrl+1`–`Ctrl+4` Class Emote Barks | 24 | `vo_<class>_emote1..4.wav` across all six ant classes (`worker`, `combat`, `bomber`, `fire`, `thief`, `swimmer`) |
| **Total Pack Files** | **150** | **48,000 Hz, 16-bit signed PCM mono WAV (`<= -1.0 dBTP` true peak)** |

## Active Voices Tab Adult Squad Cast (`tools/audio_v1/voice_cast.json`)

All voice cues are filtered at 48 kHz through their Voices Tab `formantScale` and `eq` chains, trimmed to **`< 20 ms` leading pad** for instant RTS command response, and mastered to **`-14.0 LUFS`** integrated K-weighted loudness (ITU-R BS.1770-4) with a 4x-oversampled **`-1.0 dBTP`** true-peak ceiling. `voice_cast.json` embeds all 47 Voices Tab recipes (including the 6 dedicated `Steam v1 Gritty Adult` candidates `worker_v7`, `fire_v7`, `combat_v7`, `thief_v13`, `swimmer_v7`, `bomber_v6`).

| Ant Class | Default Pick | Voices Tab Recipe (`voice`, `rate`, `pitch`, `formantScale`) | Sample Squad Lines |
|---|---|---|---|
| **Combat** | `combat_v2` | `en-US-ChristopherNeural`, `-4%`, `-22Hz`, `0.89x` (Heavy Armored Brawler) | *"Locked in."*, *"Out of my way."*, *"Let's break 'em."*, *"Is that all you got?"* |
| **Bomber** | `bomber_v2` | `en-ZA-LukeNeural`, `-2%`, `-16Hz`, `0.92x` (Grizzled Demo Veteran) | *"Charge armed."*, *"Clear the blast zone."*, *"Watch the fireworks."*, *"Gonna leave a crater."* |
| **Fire** | `fire_v4` | `en-US-SteffanNeural`, `+4%`, `-4Hz`, `0.97x` (Cool Confident Blaze) | *"Torch is lit."*, *"Lighting 'em up."*, *"Play with fire, get burned."*, *"Smells like victory."* |
| **Thief** | `thief_v12` | `kokoro:bm_daniel`, `1.08x`, `+0Hz`, `0.97x` (Hushed Stealth Shadow) | *"Quiet now."*, *"Slipping the perimeter."*, *"Consider it liberated."*, *"Never saw me coming."* |
| **Swimmer** | `swimmer_v5` | `en-CA-LiamNeural`, `+4%`, `-4Hz`, `0.98x` (Calm Deep-Sea Specialist) | *"Water's clear."*, *"Going under."*, *"Crossing now."*, *"Breaching the bank."* |
| **Worker** | `worker_v3` | `en-US-AndrewMultilingualNeural`, `+4%`, `+6Hz`, `1.03x` (Warm Folksy Harvester) | *"On the clock."*, *"Moving out."*, *"Hauling supply."*, *"Got it handled."* |

## Visceral 48 kHz Physical-Modeling Foley Architecture

- **Explosions, Fire & Volcanic Hazards:** Heavy `26–92 Hz` sub-bass concussion waves, sharp high-explosive detonation transients, cascading dirt/shale debris fallout, pressurized liquid-fuel napalm torch roars, industrial CO2 steam quench, `32–84 Hz` seismic volcano rumble with damped steel bulkhead warning pulses, and viscous molten lava hiss (`bombexp`, `firestart*`, `fireextinguish`, `volcano_warning`, `volcano_erupt`, `lava_burn`).
- **Elevation & Moving Platforms:** Accelerating canyon wind-shear & loose shale edge scatter followed by heavy armored stone/earth crunch (`cliff_fall`, `cliff_splat`), low cast-iron cable/roller mechanical rumble, and sandstone pier + iron clamp slam (`platform_glide`, `platform_dock`).
- **Combat, Water, Harvesting & UI:** Close-mic bone/chitin/leather CQC thuds, real water-mass hydro-displacement and submerged wake turbulence, forged-steel spade gravel scrapes, dark-slate & oiled-walnut mechanical UI clicks, mix-cutting `580–1,400 Hz` struck-bronze score register confirmations (`scoreup` / `scoredn` at `-12.5` / `-12.8 LUFS`, #453), urgent alternating dual-tone base-breach klaxon & tactical under-attack alerts (`anthill` / `underattack` at `-12.0` / `-12.5 LUFS`, #453), and cinematic taiko war-drum + dark low-brass match stingers.

## Reproducible Generation & Verification

```bash
# Render full 48 kHz WAV pack (optionally syncing directly with a saved Voices Tab picks.json)
python3 tools/audio_v1/generate_vo_and_sfx.py \
  --out-dir assets/audio_v1/sfx \
  --manifest assets/audio_v1/manifest.json

# Override any class or pass a Voices Tab picks.json file
python3 tools/audio_v1/generate_vo_and_sfx.py \
  --picks-json picks.json \
  --set-pick worker=worker_v7 \
  --out-dir assets/audio_v1/sfx

# Run deterministic unit test suite and repository hygiene checks
python3 -m unittest tests/scripts/test_audio_v1_sfx.py
python3 tools/check_hygiene.py
```
