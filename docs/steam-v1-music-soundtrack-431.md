# Steam v1 Original Dynamic Biome Soundtrack & Ambience (#431)

## Overview

The Steam v1 soundtrack pipeline (`tools/audio_v1/compose_steam_v1_music.py`) produces a 100% original, deterministic **48 kHz, 16-bit PCM stereo** adaptive music and biome ambience pack (`assets/audio_v1/`). Built to match the game's gritty hyperrealistic 3D tabletop direction (*"Tiny Soldiers. Total War."*), every track reimagines the driving tempos and syncopated groove DNA of the 1998 reference MIDIs in a mature, adult tactical/noir production—featuring close-miked upright double bass, tube-driven gritty P-bass, baritone and palm-muted guitars, low spiccato and bowed cellos, authoritative tactical horns and low war brass, smoky vintage keys, heavy breakbeat/taiko percussion, and subtle low-register dark wooden marimba strictly as an understated percussive rhythm bed (zero toy bells, zero cartoon whistles, zero bright xylophones, and zero third-party SoundFonts).

## 1998 Groove DNA Reference Analysis

Inspection of the four legacy MIDI files (`INTRO.MID`, `ANTS2A.MID`, `ANTS2B.MID`, `ANTSFUN3.MID`) identified the core rhythmic traits honored in mature form without copying melodies:

| Reference File | Tempo | Rhythmic DNA Reimagined for Adult Production |
|---|---|---|
| `INTRO.MID` | 105 BPM | Syncopated mid-tempo off-beat pulse, reimagined as a dark E Dorian tactical war-room breakbeat with low cello spiccato, upright/gritty bass, and baritone guitar |
| `ANTS2A.MID` / `ANTS2B.MID` | 177 BPM | High-tempo minor/Dorian rhythmic propulsion, reimagined as a 156 BPM tactical rock/funk raid with picked P-bass, palm-muted guitar, war toms/congas, and subtle dark bass-marimba |
| `ANTSFUN3.MID` | 102 BPM | Sly syncopated acoustic bass pocket, reimagined as a 100 BPM noir heist groove with walking upright bass, smoky Rhodes/tonewheel keys, dry cross-stick breakbeat, and blues-noir baritone guitar |

`tools/audio_v1/midi_utils.py` enforces complete melodic independence by verifying **zero shared exact pitch 6-grams** and **zero shared transposition-invariant interval 6-grams** against all four 1998 MIDI files.

## Original Music Tracks & Stingers (48 kHz Stereo, `-16 LUFS`)

| Track File | Title | Biome / Cue | Tempo | Key | Form & Instrumentation |
|---|---|---|---|---|---|
| `music/menu_theme.wav` | *Tiny Soldiers, Total War* | Main Menu / Lobby | 104 BPM | E Dorian Minor | 24-bar seamless loop (`55.4s`); upright & gritty P-bass, dry breakbeat drums, low cello spiccato, palm-muted & baritone guitar, smoky keys, dark tactical horns & low brass |
| `music/backyard_theme.wav` | *Turf War* | Backyard / Islands | 156 BPM | D Minor / Dorian | 32-bar seamless loop (`49.2s`); picked gritty P-bass, palm-muted tactical guitar chugs, baritone guitar riff, bowed cellos & tactical horns, studio drums/congas, subtle low dark marimba |
| `music/backyard_chill.wav` | *Midnight Supply Heist* | Backyard Alternate | 100 BPM | G Minor / Dorian Noir | 24-bar seamless loop (`57.6s`); walking upright double bass, suitcase Rhodes noir chords, dry cross-stick breakbeat, sly baritone guitar & muted funk scratches |
| `music/grand_canyon_theme.wav` | *Badlands Crossing* | Grand Canyon | 122 BPM | A Minor / Desert Noir | 24-bar seamless loop (`47.2s`); dark dreadnought steel-string guitar, tube-saturated desert-noir baritone guitar, upright bass & cello drone, badlands toms/shaker, majestic canyon horns |
| `music/volcano_theme.wav` | *Caldera Attrition* | Volcano Caldera | 138 BPM | C Phrygian Dominant | 24-bar seamless loop (`41.7s`); O-Daiko war taiko & iron rim clacks, 3+3+2 gritty bass & low brass ostinato, rosin-bite cello spiccato, snarling baritone guitar & war horns |
| `music/final_minute_intense.wav` | *Defcon Zero* | Final 60s Layer | 164 BPM | E Phrygian | 16-bar seamless loop (`23.4s`); relentless 8th-note gritty bass, palm-muted guitar & spiccato strings, double-time taiko/snare artillery, escalating horn & guitar stabs |
| `music/victory_fanfare.wav` | *Sector Secured* | Victory Scorecard | 118 BPM | D Tactical Cadence | One-shot cue (`7.6s`); war-tom/snare pickup into authoritative tactical horns, low war brass, bowed cellos, timpani, and baritone guitar power cadence |
| `music/defeat_stinger.wav` | *Colony Overrun* | Defeat Scorecard | 84 BPM | A Minor Noir | One-shot stinger (`6.8s`, `-17.5 LUFS`); distant taiko thud, brooding desert-noir baritone & steel guitar arpeggio, low cello & dark brass minor-add9 fade |

## Seamless Biome Ambient Soundscapes (48 kHz Stereo)

| Ambience File | Biome | Duration | Target Loudness | Acoustic Layers |
|---|---|---|---|---|
| `ambience/amb_backyard.wav` | Backyard | `36.0s` loop | `-25.0 LUFS` | Grounded stereo wind through tall grass & foliage, subtle pond shoreline water movement, and sparse distant low-key outdoor ambience |
| `ambience/amb_grand_canyon.wav` | Grand Canyon | `36.0s` loop | `-24.5 LUFS` | High-desert sandstone rim wind gusts with sweeping gorge resonances and air-attenuated distant river turbulence below |
| `ambience/amb_volcano.wav` | Volcano | `36.0s` loop | `-23.5 LUFS` | Sub-bass magma chamber convection (`28–105 Hz`), viscous molten lava bubbles, fumarole vents, and scattered crackling embers |

## Synthesis, Circular Loop Continuity & Mastering

- **Adult Physical & Analog-Modeled Instrument Engine (`tools/audio_v1/music_synth.py`):** Models tube-saturated baritone electric guitar through a 12-inch speaker cabinet contour, palm-muted rhythm guitar, dreadnought steel-string guitar, carved-body upright double bass, dual-band gritty picked P-bass, 4-player rosin-bowed spiccato/sustained cellos, dynamic-bloom French horns & low war brass, suitcase Rhodes electric piano, dark low-pass rosewood bass-marimba (`< 2.25 kHz`), and studio/taiko percussion in 64-bit NumPy/SciPy.
- **Zero-Click Circular Loop Seam:** Looping tracks mix note tails modulo `N` and apply decorrelated stereo studio/canyon/cavern impulse responses via exact circular FFT convolution (`irfft(rfft(dry, N) * rfft(ir, N), N)`), followed by zero-phase circular DC cleanup (`24 Hz`), warm console low-mid shaping, and ITU-R BS.1770-4 loudness mastering (`-16.0 LUFS` music, `-1.0 dBFS` true-peak soft-knee ceiling).

## Reproducing the Pack

```bash
python3 -m tools.audio_v1.compose_steam_v1_music --out-pack-dir build/steam_v1_audio_pack
python3 -m unittest tests/scripts/test_audio_v1_music.py
```
