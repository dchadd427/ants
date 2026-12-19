# Steam v1 Dynamic SDL3 Audio Engine (#430)

This document specifies the Steam v1 dynamic audio upgrade to `AudioMixer` (`include/ants_app/audio_mixer.hpp`, `include/ants_app/audio_dynamic.hpp`, `src/ants_app/audio_mixer.cpp`, `src/ants_app/audio_dynamic.cpp`, and `src/ants_app/audio_mixer_ambience.cpp`).

## Overview

The SDL3 audio stream mixer (`SDL_OpenAudioDeviceStream`) combines five dynamic runtime audio systems while preserving 100% deterministic fallback compatibility with existing `assets/audio/` files and headless tests:

1. **Multi-Variant SFX & Subtle Pitch/Gain Randomization**
2. **3D Camera Equal-Power Stereo Panning & Zoom/Distance Attenuation**
3. **Per-Biome Looping Ambient Soundscape Bus & Persisted Ambience Volume**
4. **Per-Biome Music Routing + Dynamic Combat & Final-Minute Intensity**
5. **Steam v1 Original Audio Pack Overlay (`assets/audio_v1/`)**

## 1. Multi-Variant SFX & Pitch/Gain Randomization

- **Multi-Format WAV Support:** `parse_wav_sound_clip` natively loads 8-bit unsigned, 16-bit signed, 24-bit signed, and 32-bit IEEE float mono or stereo PCM WAV files at any sample rate (including 48 kHz studio assets), resampled linearly in `mix_samples_i16`.
- **Automatic Multi-Variant Discovery:** `parse_sfx_wav_filename` indexes both classic numbered files (`sound_066_harvest_v1.wav`..`_v4.wav`) and canonical cue names (`food_harvest_v1.wav`..`_v4.wav`, `harvest_v1.wav`..`_v4.wav`, `cliff_fall_v1.wav`, etc.).
- **No-Immediate-Repeat Ring Buffer:** `VariantRingBuffer` tracks recent variant indices per `SoundID`. Pools with `N == 2` never repeat consecutively; pools with `N >= 3` exclude the two most recent picks while shuffling among remaining candidates so rapid triggers never lock into robotic repetition.
- **Pitch & Gain Variance:** `default_sfx_variation_profile` applies subtle deterministic pitch resampling (`0.94x`–`1.06x`, `0.96x`–`1.04x` on UI clicks) and gain variance (`0.94x`–`1.04x`) to repeated gameplay action SFX (clicks, harvests, hits, thumps, footsteps/bumps, shovels, splashes, cliff/platform/volcano/emote cues) while keeping musical chimes, countdowns, alerts, and voice cues at exact `1.0x` pitch and gain. Custom per-cue profiles can be configured via `AudioMixer::set_sfx_variation_profile`.

## 2. 3D Camera Stereo Panning & Zoom Attenuation

- **World-Space API:** `AudioMixer::play_sfx_at(id, world_x_tiles, world_z_tiles, ...)` and `AudioMixer::update_listener_3d(const render3d::Camera3D&)` spatialize 3D world events directly in tile coordinates (`+X` east, `+Z` south).
- **Equal-Power Stereo Panning:** `compute_stereo_pan_3d` maps horizontal camera offset through a $C^1$-smooth cubic shoulder curve strictly bounded in `[-0.85, +0.85]`. `equal_power_pan_gains` applies the constant-power law ($g_L = \cos\theta$, $g_R = \sin\theta$, $g_L^2 + g_R^2 = 1.0$), preserving subtle cross-ear headphone bleed at maximum pan.
- **Zoom & Radial Distance Curve:** `compute_zoom_attenuation_3d` scales smoothly across `[0.05x, 16.0x]`, boosting intimate macro close-up presence up to `1.24x` at `16x` zoom while gently softening wide tactical views (`~0.60x` at `0.25x` zoom). Active 3D channels re-evaluate on camera pan/zoom updates and ramp over `AUDIO_GAIN_RAMP_MS` (`12 ms`) with zero step clicks.
- **Critical Cue Clarity:** `is_critical_unattenuated_cue` keeps UI clicks, countdowns (`1min`, `30sec`, `countdwn`), score notifications, fanfares, tactical pings, and critical base/volcano warnings clear and un-muffled at every zoom level.

## 3. Per-Biome Ambient Soundscape Channel

- **Biome Auto-Detection:** `detect_map_biome` classifies maps into `AudioBiome::Backyard`, `AudioBiome::GrandCanyon`, or `AudioBiome::Volcano` (plus `AudioBiome::None` in menus, pause, or scorecard screens).
- **Dual-Deck Crossfading Loop Bus:** `AudioMixer::set_biome_ambience` crossfades seamlessly between looping stereo WAV/MP3 beds (`amb_backyard`, `amb_grand_canyon`, `amb_volcano` / `ambience_<biome>`) using an equal-power cosine envelope. Missing ambient files perform a silent no-op without log spam.
- **Persisted Ambience Volume:** Controlled live in Audio Settings via **Ambient sound** (`weather_volume` / `ambience_volume` in `settings.ini`, `0..100`, default `50`), scaling the biome ambient bus and procedural weather/nature ambience independently of SFX volume while obeying Master volume and Mute.

## 4. Per-Biome Music Routing & Adaptive Combat / Final-Minute Intensity

- **Biome & State Routes:** `AudioMixer::play_music_route` routes `MusicRoute::Menu`, `Backyard`, `GrandCanyon`, `Volcano`, `Victory`, and `Defeat` (`menu_theme`, `backyard_theme` / `backyard_chill`, `grand_canyon_theme`, `volcano_theme`, `victory_fanfare`, `defeat_stinger`) with dual-stream crossfading and automatic classic track fallback.
- **Adaptive Intensity (`Calm`, `Combat`, `FinalMinute`):**
  - Combat events (`MeleeAttack`, `HeavyPunch`, `BombDetonate`, `FireErupt`, `LavaBurn`, `BaseAlarmSiren`, attack alerts) build combat heat (`notify_combat_intensity`) to transition `Calm -> Combat` with hysteresis and smooth decay back to `Calm` when skirmishes subside.
  - Entering the final 60 seconds of a timed match (`match_time_remaining_ms <= 60000` or `OneMinute` / `ThirtySeconds` / `Countdown` cues) latches `MusicIntensity::FinalMinute` (`intensity = 1.0`).
  - When a companion `<track>_intense.{wav,mp3}` or `final_minute_intense.{wav,mp3}` stem is present, `mix_music_bus_locked` decodes it frame-locked with the base stream and cross-blends smoothly via equal-power weights; when absent, standard tracks play uninterrupted.

## 5. Steam v1 Audio Pack Hook (`assets/audio_v1/`) & Cue Slots

- **Overlay Priority:** SFX (`init_with_overlay` / `init_from_directory`), biome ambience, and music (`load_music_bytes` / `resolve_overlay_file`) search `assets/audio_v1/{sfx,ambience,music}/` first and fall back per-cue/per-track to `assets/audio/`.
- **Steam v1 `SoundID` Slots:** Defined in `ants::sim::SoundID` and `ants::app::SoundId` (`91..125`): `CliffFall`, `CliffSplat`, `PlatformGlide`, `PlatformDock`, `VolcanoWarning`, `VolcanoErupt`, `LavaBurn`, `EmoteWave`, `EmoteCheer`, `EmoteTaunt`, `EmoteDance`, and per-class emote voice slots `VoWorkerEmote1..4` through `VoSwimmerEmote1..4` (all graceful no-ops when assets are absent).

## Verification

- `test_audio_dynamic_430`: unit and integration coverage for equal-power stereo panning math, `0.05x..16x` zoom/distance attenuation curves, 48 kHz 8/16/24/32f multi-variant no-repeat ring buffer & pitch/gain bounds, biome ambient crossfading & settings persistence, combat & final-60s music intensity transitions, `assets/audio_v1/` overlay priority, and multi-threaded stress under `SDL_AUDIO_DRIVER=dummy`.
