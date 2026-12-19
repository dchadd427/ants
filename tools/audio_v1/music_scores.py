"""100% original Steam v1 mature, gritty adult dynamic biome soundtrack compositions (#431 v2).

Aligned with "Tiny Soldiers. Total War." — reimagines the rhythmic drive and syncopated groove DNA
of 1998 Ants in an adult cinematic/tactical/noir production (Command & Conquer / Ocean's Eleven /
Breaking Bad / Hades): punchy upright & gritty P-bass, tube-warmed baritone & palm-muted guitars,
dark spiccato & bowed low strings, low tactical brass, smoky noir keys, studio drums/taiko, and
subtle low-register dark wooden marimba strictly as an understated percussive rhythm bed.
Zero toy bells, zero cartoon whistles, zero bright xylophone timbres, and zero copied 1998 melodies.
"""
from __future__ import annotations

from dataclasses import dataclass
from typing import Callable, Dict, List, Sequence, Tuple

from tools.audio_v1.midi_utils import NoteEvent


@dataclass(frozen=True)
class TrackSpec:
    track_id: str
    filename: str
    midi_filename: str
    title: str
    biome: str
    bpm: float
    bars: int
    total_beats: float
    key_signature: str
    loop: bool
    reverb_preset: str
    reverb_wet: float
    target_lufs: float
    notes: Tuple[NoteEvent, ...]


def _add_chord(
    out: List[NoteEvent],
    beat: float,
    dur: float,
    pitches: Sequence[int],
    vel: int,
    inst: str,
    strum_beats: float = 0.0,
    pan: float = 0.0,
) -> None:
    for idx, p in enumerate(pitches):
        out.append(
            NoteEvent(
                beat=beat + idx * strum_beats,
                duration=max(0.08, dur - idx * strum_beats * 0.5),
                pitch=int(p),
                velocity=max(1, min(127, vel - idx * 2)),
                instrument=inst,
                pan=pan,
            )
        )


def compose_menu_theme() -> TrackSpec:
    """'Tiny Soldiers, Total War' — 104 BPM tactical war-room / noir groove in E Dorian-Minor (24 bars)."""
    bpm = 104.0
    bars = 24
    notes: List[NoteEvent] = []

    # Dark E Dorian / Blues-Noir war-room harmony: Em7 - G6 - A7 - Cmaj7/B7#9
    prog_a = [
        (40, 47, (52, 55, 59)),  # Em
        (40, 47, (52, 55, 62)),  # Em7
        (43, 50, (55, 59, 64)),  # G6
        (45, 52, (52, 57, 61)),  # A
        (40, 47, (52, 55, 59)),  # Em
        (38, 45, (50, 54, 57)),  # D
        (36, 43, (48, 52, 55)),  # Cmaj7
        (35, 42, (47, 51, 54)),  # B7
    ]
    prog_b = [
        (40, 47, (52, 55, 59)),  # Em
        (38, 45, (50, 54, 57)),  # D
        (45, 52, (52, 57, 61)),  # A
        (36, 43, (48, 52, 55)),  # C
        (40, 47, (52, 55, 59)),  # Em
        (43, 50, (55, 59, 62)),  # G
        (45, 52, (52, 57, 61)),  # A
        (35, 42, (47, 51, 54)),  # B
    ]
    prog_c = [
        (36, 43, (48, 52, 55)),  # C
        (38, 45, (50, 54, 57)),  # D
        (40, 47, (52, 55, 59)),  # Em
        (40, 47, (52, 55, 62)),  # Em7
        (36, 43, (48, 52, 55)),  # C
        (45, 52, (52, 57, 61)),  # A
        (35, 42, (47, 52, 54)),  # Bsus4
        (35, 42, (47, 51, 54)),  # B turnaround
    ]
    chords = prog_a + prog_b + prog_c

    for bar, (root, fifth, low_triad) in enumerate(chords):
        b0 = bar * 4.0
        next_root = chords[(bar + 1) % bars][0]

        # Heavy swaggering Upright + Gritty P-Bass war-room groove.
        notes.append(NoteEvent(b0 + 0.0, 0.85, root - 12, 100, "upright_bass"))
        notes.append(NoteEvent(b0 + 0.0, 0.70, root, 86, "gritty_bass"))
        notes.append(NoteEvent(b0 + 1.5, 0.42, root + 3 if root == 40 else fifth - 12, 86, "upright_bass"))
        notes.append(NoteEvent(b0 + 2.0, 0.75, fifth - 12, 94, "upright_bass"))
        notes.append(NoteEvent(b0 + 2.75, 0.40, root, 88, "gritty_bass"))
        notes.append(NoteEvent(b0 + 3.5, 0.45, next_root - 12 + (1 if bar % 2 == 1 else -2), 88, "upright_bass"))

        # Aggressive low cello/viola spiccato off-beat stabs (tactical tension replacing cutesy high pizzicato).
        for off, vel in ((0.5, 82), (1.5, 76), (2.5, 84), (3.5, 78)):
            notes.append(NoteEvent(b0 + off, 0.22, low_triad[0], vel, "spiccato_strings", pan=-0.24))
            notes.append(NoteEvent(b0 + off, 0.22, low_triad[1], vel - 6, "spiccato_strings", pan=0.24))

        # Tight palm-muted rhythm guitar scratches locking into the 16th pocket.
        for mg_b, mg_v in ((0.75, 74), (1.0, 82), (2.25, 74), (3.0, 84)):
            notes.append(NoteEvent(b0 + mg_b, 0.18, low_triad[0], mg_v, "muted_guitar", pan=-0.28))

        # Understated low-register dark wooden marimba rhythmic pulse (strictly subtle percussive bed).
        for dm_b, idx_m in ((0.0, 0), (1.5, 1), (2.5, 2), (3.25, 1)):
            notes.append(NoteEvent(b0 + dm_b, 0.28, low_triad[idx_m], 62, "dark_marimba", pan=0.18))

        # Smoky vintage Rhodes/Tonewheel noir chord stabs across the groove.
        _add_chord(notes, b0 + 1.0, 0.55, [p + 12 for p in low_triad], 72, "rhodes_organ", pan=0.22)
        if bar >= 8:
            _add_chord(notes, b0 + 2.75, 0.45, [p + 12 for p in low_triad], 66, "rhodes_organ", pan=0.22)

        # Heavy Dry Breakbeat Studio Drums: kick (36), crack snare (38), ghost snare (40), dark hat (42/44), low conga (64).
        notes.append(NoteEvent(b0 + 0.0, 0.25, 36, 100, "drums", 9))
        notes.append(NoteEvent(b0 + 1.75, 0.25, 36, 84, "drums", 9))
        notes.append(NoteEvent(b0 + 2.5, 0.25, 36, 94, "drums", 9))
        notes.append(NoteEvent(b0 + 1.0, 0.25, 38, 94, "drums", 9))
        notes.append(NoteEvent(b0 + 3.0, 0.25, 38, 96, "drums", 9))
        notes.append(NoteEvent(b0 + 2.25, 0.18, 40, 62, "drums", 9))  # breakbeat ghost snare
        notes.append(NoteEvent(b0 + 3.75, 0.18, 40, 66, "drums", 9))
        for h in range(8):
            hp = 46 if (h == 7 and bar % 4 == 3) else (42 if h % 2 == 0 else 44)
            notes.append(NoteEvent(b0 + h * 0.5, 0.14, hp, 68 + (h % 2) * 8, "drums", 9))
        notes.append(NoteEvent(b0 + 1.5, 0.22, 64, 72, "drums", 9))
        notes.append(NoteEvent(b0 + 3.25, 0.22, 63, 70, "drums", 9))
        if bar in (7, 15, 23):
            for k, tp in enumerate((48, 45, 43, 41)):
                notes.append(NoteEvent(b0 + 3.0 + k * 0.25, 0.22, tp, 90 + k * 3, "drums", 9))

    # Section A (Bars 0-7): Gritty Tube-Warmed Baritone Guitar Noir Riff!
    bari_a = [
        (0.0, 0.85, 52, 96), (1.0, 0.45, 55, 90), (1.5, 0.90, 57, 96), (2.5, 0.45, 58, 94), (3.0, 0.85, 57, 94),
        (4.0, 1.35, 55, 95), (5.5, 0.85, 52, 92), (6.5, 1.20, 50, 90),
        (8.0, 0.85, 55, 95), (9.0, 0.45, 59, 92), (9.5, 0.90, 62, 98), (10.5, 1.25, 59, 94),
        (12.0, 1.35, 57, 96), (13.5, 0.85, 55, 92), (14.5, 1.20, 52, 94),
        (16.0, 0.85, 52, 96), (17.0, 0.45, 57, 92), (17.5, 0.90, 59, 98), (18.5, 0.45, 62, 96), (19.0, 0.85, 64, 100),
        (20.0, 1.35, 62, 96), (21.5, 0.85, 57, 92), (22.5, 1.20, 54, 90),
        (24.0, 1.35, 55, 95), (25.5, 0.85, 52, 92), (26.5, 1.20, 48, 92),
        (28.0, 1.80, 51, 96), (30.0, 1.60, 47, 94),
    ]
    for bt, du, pi, ve in bari_a:
        notes.append(NoteEvent(bt, du, pi, ve, "baritone_guitar", pan=-0.08))

    # Section B (Bars 8-15, beats 32..64): Dark Cinematic French Horns & Brooding Cello Theme + Baritone Guitar fills!
    horns_b = [
        (32.0, 1.80, 59, 94), (34.0, 0.90, 62, 92), (35.0, 0.90, 64, 96),
        (36.0, 2.20, 62, 95), (38.5, 1.25, 57, 90),
        (40.0, 1.80, 61, 96), (42.0, 1.80, 57, 92),
        (44.0, 2.40, 60, 96), (46.5, 1.25, 55, 90),
        (48.0, 1.80, 59, 96), (50.0, 0.90, 64, 96), (51.0, 0.90, 67, 98),
        (52.0, 2.20, 66, 98), (54.5, 1.25, 62, 94),
        (56.0, 1.80, 64, 96), (58.0, 1.80, 61, 94),
        (60.0, 2.80, 59, 98),
    ]
    for bt, du, pi, ve in horns_b:
        notes.append(NoteEvent(bt, du, pi, ve, "tactical_horns", pan=-0.14))
        notes.append(NoteEvent(bt, du, pi - 12, ve - 6, "dark_cello", pan=0.18))

    bari_fills_b = [
        (38.5, 0.45, 52, 90), (39.0, 0.45, 55, 92), (39.5, 0.45, 57, 94),
        (46.5, 0.45, 55, 90), (47.0, 0.45, 57, 92), (47.5, 0.45, 59, 94),
        (62.5, 0.45, 59, 94), (63.0, 0.45, 58, 94), (63.5, 0.45, 55, 92),
    ]
    for bt, du, pi, ve in bari_fills_b:
        notes.append(NoteEvent(bt, du, pi, ve, "baritone_guitar", pan=0.12))

    # Section C (Bars 16-23, beats 64..96): Heavy Command & Conquer War-Brass + Baritone Guitar Escalation!
    c_lead = [
        (64.0, 1.40, 60, 96), (65.5, 0.50, 64, 94), (66.0, 1.80, 67, 98),
        (68.0, 1.40, 66, 98), (69.5, 0.50, 62, 94), (70.0, 1.80, 57, 94),
        (72.0, 1.40, 59, 98), (73.5, 0.50, 62, 95), (74.0, 1.80, 64, 100),
        (76.0, 2.40, 67, 100), (78.5, 1.30, 64, 94),
        (80.0, 1.80, 60, 98), (82.0, 1.80, 64, 98),
        (84.0, 1.80, 61, 98), (86.0, 1.80, 64, 100),
        (88.0, 1.80, 66, 100), (90.0, 1.80, 64, 98),
        (92.0, 2.80, 63, 102),
    ]
    for bt, du, pi, ve in c_lead:
        notes.append(NoteEvent(bt, du, pi - 12, ve, "dark_brass", pan=-0.18))
        notes.append(NoteEvent(bt, du * 0.9, pi, ve - 6, "baritone_guitar", pan=0.14))

    return TrackSpec(
        track_id="menu_theme",
        filename="menu_theme.wav",
        midi_filename="menu_theme.mid",
        title="Tiny Soldiers, Total War",
        biome="menu",
        bpm=bpm,
        bars=bars,
        total_beats=bars * 4.0,
        key_signature="E Dorian Minor",
        loop=True,
        reverb_preset="backyard_studio",
        reverb_wet=0.16,
        target_lufs=-16.0,
        notes=tuple(notes),
    )


def compose_backyard_theme() -> TrackSpec:
    """'Turf War' — 156 BPM gritty tactical rock/funk raid groove in D Minor/Dorian (32 bars)."""
    bpm = 156.0
    bars = 32
    notes: List[NoteEvent] = []

    sec_a = [
        (38, 45, (50, 53, 57)), (38, 45, (50, 53, 60)), (43, 50, (50, 55, 59)), (36, 43, (48, 52, 55)),
        (38, 45, (50, 53, 57)), (41, 48, (53, 57, 60)), (36, 43, (48, 52, 55)), (38, 45, (50, 53, 57)),
    ]
    sec_b = [
        (34, 41, (46, 50, 53)), (36, 43, (48, 52, 55)), (38, 45, (50, 53, 57)), (38, 45, (50, 53, 60)),
        (34, 41, (46, 50, 53)), (36, 43, (48, 52, 55)), (40, 47, (52, 55, 59)), (45, 52, (49, 55, 57)),
    ]
    sec_c = [
        (38, 45, (50, 53, 57)), (36, 43, (48, 52, 55)), (34, 41, (46, 50, 53)), (45, 52, (49, 55, 57)),
        (38, 45, (50, 53, 57)), (41, 48, (53, 57, 60)), (43, 50, (50, 55, 59)), (45, 52, (49, 55, 57)),
    ]
    chords = sec_a + sec_b + sec_c + sec_a

    for bar, (root, fifth, low_tri) in enumerate(chords):
        b0 = bar * 4.0
        in_stealth_break = 16 <= bar < 20

        # Driving Gritty Picked P-Bass + Upright Sub-Punch (3+3+2 tactical scurry drive).
        notes.append(NoteEvent(b0 + 0.0, 0.65, root, 100, "gritty_bass"))
        notes.append(NoteEvent(b0 + 0.0, 0.65, root - 12, 92, "upright_bass"))
        notes.append(NoteEvent(b0 + 1.0, 0.45, root, 84, "gritty_bass"))
        notes.append(NoteEvent(b0 + 1.5, 0.65, fifth, 94, "gritty_bass"))
        notes.append(NoteEvent(b0 + 2.5, 0.45, root + 10 if root == 38 else fifth, 90, "gritty_bass"))
        notes.append(NoteEvent(b0 + 3.0, 0.55, root + 12, 94, "gritty_bass"))
        notes.append(NoteEvent(b0 + 3.5, 0.45, fifth, 86, "gritty_bass"))

        # Tight Palm-Muted Tactical Guitar 8th-note rhythmic chug!
        for s8 in range(8):
            acc = 88 if s8 in (0, 3, 6) else 72
            p_chug = low_tri[0] if s8 not in (3, 6) else low_tri[1]
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.24, p_chug, acc, "muted_guitar", pan=-0.26))

        # Subtle dark wooden low-marimba rhythmic bed honoring the 1998 Ants groove engine!
        for dm_step, ti in ((0.0, 0), (0.75, 1), (1.5, 2), (2.5, 1), (3.0, 0)):
            notes.append(NoteEvent(b0 + dm_step, 0.30, low_tri[ti], 64, "dark_marimba", pan=0.22))

        # Low Cello Spiccato stabs in Sections B & D.
        if (8 <= bar < 16) or bar >= 24:
            for sp_t in (0.0, 1.5, 3.0):
                notes.append(NoteEvent(b0 + sp_t, 0.26, low_tri[0], 84, "spiccato_strings", pan=0.24))
                notes.append(NoteEvent(b0 + sp_t, 0.26, low_tri[2], 80, "spiccato_strings", pan=-0.24))

        # Punchy Studio Drums + Dry Low Conga/Tom Pocket (zero cowbell/toy percussion!).
        notes.append(NoteEvent(b0 + 0.0, 0.25, 41 if in_stealth_break else 36, 98, "drums", 9))
        notes.append(NoteEvent(b0 + 1.5, 0.25, 36, 86, "drums", 9))
        notes.append(NoteEvent(b0 + 2.5, 0.25, 36, 92, "drums", 9))
        if not in_stealth_break:
            notes.append(NoteEvent(b0 + 1.0, 0.25, 38, 94, "drums", 9))
            notes.append(NoteEvent(b0 + 3.0, 0.25, 38, 96, "drums", 9))
        else:
            notes.append(NoteEvent(b0 + 1.0, 0.20, 37, 86, "drums", 9))
            notes.append(NoteEvent(b0 + 3.0, 0.20, 37, 88, "drums", 9))

        for s8 in range(8):
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.14, 42 if not in_stealth_break else 82, 66 + (s8 % 2) * 10, "drums", 9))
        for cg_b, cg_p in ((0.5, 62), (1.5, 64), (2.5, 63), (3.5, 64)):
            notes.append(NoteEvent(b0 + cg_b, 0.22, cg_p, 74, "drums", 9))
        if bar in (7, 15, 23, 31):
            for idx_t, tp in enumerate((48, 47, 45, 43, 41)):
                notes.append(NoteEvent(b0 + 1.5 + idx_t * 0.5, 0.25, tp, 88 + idx_t * 2, "drums", 9))

    # Section A & D (Bars 0-7 & 24-31): Badass Baritone Guitar Lead Riff (+ Tactical Horns in Climax)!
    for base_beat in (0.0, 96.0):
        is_climax = base_beat > 50.0
        riff = [
            (0.0, 0.70, 50, 98), (0.75, 0.55, 53, 92), (1.5, 0.70, 57, 98), (2.5, 0.50, 56, 94), (3.0, 0.85, 57, 96),
            (4.0, 0.70, 62, 100), (5.0, 0.50, 60, 94), (5.5, 0.70, 57, 96), (6.5, 1.20, 55, 94),
            (8.0, 0.70, 55, 96), (8.75, 0.55, 59, 94), (9.5, 0.70, 62, 98), (10.5, 0.50, 60, 94), (11.0, 0.85, 55, 94),
            (12.0, 1.20, 57, 96), (13.5, 0.65, 55, 92), (14.5, 1.25, 52, 94),
            (16.0, 0.70, 50, 98), (16.75, 0.55, 55, 94), (17.5, 0.70, 57, 98), (18.5, 0.50, 60, 96), (19.0, 0.85, 62, 100),
            (20.0, 0.70, 65, 100), (21.0, 0.50, 64, 96), (21.5, 0.70, 60, 96), (22.5, 1.20, 57, 94),
            (24.0, 0.70, 60, 98), (24.75, 0.55, 57, 94), (25.5, 0.70, 55, 94), (26.5, 1.20, 52, 92),
            (28.0, 1.40, 53, 96), (29.5, 0.70, 52, 94), (30.5, 1.30, 50, 100),
        ]
        for bt, du, pi, ve in riff:
            notes.append(NoteEvent(base_beat + bt, du, pi, ve, "baritone_guitar", pan=-0.10))
            if is_climax and bt in (0.0, 4.0, 12.0, 16.0, 20.0, 28.0):
                notes.append(NoteEvent(base_beat + bt, du + 0.4, pi, 90, "tactical_horns", pan=0.18))
                notes.append(NoteEvent(base_beat + bt, du + 0.4, pi - 12, 88, "dark_brass", pan=-0.18))

    # Section B (Bars 8-15, beats 32..64): Brooding Dark Cello & Tactical Horns Battle Line!
    mel_b = [
        (32.0, 1.80, 58, 96), (34.0, 1.80, 53, 92),
        (36.0, 1.40, 60, 98), (37.5, 0.50, 58, 94), (38.0, 1.80, 55, 94),
        (40.0, 1.40, 57, 98), (41.5, 0.50, 60, 95), (42.0, 1.80, 62, 100),
        (44.0, 2.40, 60, 98), (46.5, 1.30, 57, 92),
        (48.0, 1.80, 62, 100), (50.0, 1.80, 58, 96),
        (52.0, 1.40, 64, 100), (53.5, 0.50, 62, 96), (54.0, 1.80, 60, 96),
        (56.0, 1.80, 64, 100), (58.0, 1.80, 59, 96),
        (60.0, 2.60, 61, 100), (62.75, 1.10, 57, 94),
    ]
    for bt, du, pi, ve in mel_b:
        notes.append(NoteEvent(bt, du, pi, ve, "tactical_horns", pan=-0.14))
        notes.append(NoteEvent(bt, du, pi - 12, ve, "dark_cello", pan=0.16))

    # Section C (Bars 16-23, beats 64..96): Stealth Heist Breakdown -> Escalating Guitar & Brass Build!
    build_c = [
        (64.0, 1.40, 50, 94), (65.5, 0.50, 53, 92), (66.0, 1.80, 57, 96),
        (68.0, 1.40, 55, 94), (69.5, 0.50, 52, 90), (70.0, 1.80, 48, 92),
        (72.0, 1.80, 53, 95), (74.0, 1.80, 50, 92),
        (76.0, 2.60, 49, 96),
        (80.0, 1.40, 57, 96), (81.5, 0.50, 60, 96), (82.0, 1.80, 62, 98),
        (84.0, 1.40, 65, 100), (85.5, 0.50, 64, 98), (86.0, 1.80, 60, 98),
        (88.0, 1.80, 59, 98), (90.0, 1.80, 62, 100),
        (92.0, 2.80, 61, 102),
    ]
    for bt, du, pi, ve in build_c:
        notes.append(NoteEvent(bt, du, pi, ve, "baritone_guitar", pan=-0.06))
        if bt >= 80.0:
            notes.append(NoteEvent(bt, du, pi - 12, ve - 4, "dark_brass", pan=0.18))

    return TrackSpec(
        track_id="backyard_theme",
        filename="backyard_theme.wav",
        midi_filename="backyard_theme.mid",
        title="Turf War",
        biome="backyard",
        bpm=bpm,
        bars=bars,
        total_beats=bars * 4.0,
        key_signature="D Minor / Dorian",
        loop=True,
        reverb_preset="backyard_studio",
        reverb_wet=0.15,
        target_lufs=-16.0,
        notes=tuple(notes),
    )


def compose_backyard_chill() -> TrackSpec:
    """'Midnight Supply Heist' — 100 BPM slick Ocean's Eleven noir-funk groove in G Minor/Dorian (24 bars)."""
    bpm = 100.0
    bars = 24
    notes: List[NoteEvent] = []

    # Smoky G Minor-Noir / Ocean's Eleven jazz-funk harmony: Gm9 - C13 - Gm9 - Eb9/D7#9
    prog = [
        (43, (55, 58, 62, 65)), (36, (52, 58, 62, 67)), (43, (55, 58, 62, 65)), (39, (51, 55, 58, 62)),
        (43, (55, 58, 62, 65)), (36, (52, 58, 62, 67)), (39, (51, 55, 58)), (38, (50, 54, 60, 65)),
        (36, (51, 55, 58, 62)), (41, (51, 57, 60)), (46, (53, 57, 60)), (43, (55, 58, 62)),
        (36, (51, 55, 58, 62)), (38, (50, 54, 60, 65)), (43, (55, 58, 62)), (43, (53, 59, 62)),
        (39, (51, 55, 58, 62)), (38, (53, 57, 60)), (36, (51, 55, 58)), (43, (55, 58, 62)),
        (39, (51, 55, 58, 62)), (45, (51, 55, 60)), (38, (54, 58, 60)), (43, (55, 58, 62)),
    ]

    for bar, (root, chord) in enumerate(prog):
        b0 = bar * 4.0
        next_root = prog[(bar + 1) % bars][0]

        # Close-miked smoky Upright Double Bass walking/syncopated heist pocket.
        notes.append(NoteEvent(b0 + 0.0, 0.70, root - 12 if root >= 41 else root, 98, "upright_bass"))
        notes.append(NoteEvent(b0 + 0.75, 0.45, root - 5 if root >= 41 else root + 7, 86, "upright_bass"))
        notes.append(NoteEvent(b0 + 1.5, 0.65, root - 2 if root == 43 else root + 4, 90, "upright_bass"))
        notes.append(NoteEvent(b0 + 2.5, 0.60, root, 92, "upright_bass"))
        notes.append(NoteEvent(b0 + 3.25, 0.35, root - 5 if root >= 41 else root + 7, 84, "upright_bass"))
        notes.append(NoteEvent(b0 + 3.75, 0.25, (next_root - 12 if next_root >= 41 else next_root) + 1, 86, "upright_bass"))

        # Cool Suitcase Rhodes / Tonewheel Noir Chords.
        _add_chord(notes, b0 + 0.5, 0.55, chord[:3], 70, "rhodes_organ", pan=0.22)
        _add_chord(notes, b0 + 2.25, 0.75, chord, 68, "rhodes_organ", pan=0.22)

        # Tight Dry Funk Palm-Muted Guitar Chuck on beats 2 & 4+.
        notes.append(NoteEvent(b0 + 1.0, 0.16, chord[0], 78, "muted_guitar", pan=-0.26))
        notes.append(NoteEvent(b0 + 2.75, 0.16, chord[1], 74, "muted_guitar", pan=-0.26))
        notes.append(NoteEvent(b0 + 3.5, 0.16, chord[0], 76, "muted_guitar", pan=-0.26))

        # Subtle Low Dark Marimba Percussive Ghost Notes (strictly low/mid wood texture).
        for dm_t, idx_d in ((1.25, 0), (2.0, 1), (3.25, 2)):
            notes.append(NoteEvent(b0 + dm_t, 0.20, chord[idx_d % len(chord)], 58, "dark_marimba", pan=-0.16))

        # Slick Dry Breakbeat Pocket: studio kick (36), cross-stick rim (37), ghost snare (40), dark closed hat (42), low bongo/conga (61/64).
        notes.append(NoteEvent(b0 + 0.0, 0.25, 36, 94, "drums", 9))
        notes.append(NoteEvent(b0 + 2.25, 0.25, 36, 86, "drums", 9))
        notes.append(NoteEvent(b0 + 1.0, 0.20, 37 if bar < 16 else 38, 88, "drums", 9))
        notes.append(NoteEvent(b0 + 3.0, 0.20, 37 if bar < 8 else 38, 90, "drums", 9))
        notes.append(NoteEvent(b0 + 1.75, 0.15, 40, 58, "drums", 9))
        notes.append(NoteEvent(b0 + 3.75, 0.15, 40, 62, "drums", 9))
        for s8 in range(8):
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.12, 42, 62 + (s8 % 2) * 10, "drums", 9))
        notes.append(NoteEvent(b0 + 1.5, 0.20, 64, 70, "drums", 9))
        notes.append(NoteEvent(b0 + 2.75, 0.18, 61, 68, "drums", 9))

    # Sly Baritone Guitar Blues-Noir Heist Lead (Sections A & C) + Dark Cello/Horn Swells (Section B)!
    noir_guitar = [
        # Section A (bars 0-7)
        (0.5, 0.65, 55, 92), (1.25, 0.50, 58, 90), (2.0, 1.15, 62, 96), (3.25, 0.65, 60, 92),
        (4.5, 0.65, 64, 94), (5.25, 0.75, 62, 92), (6.25, 1.35, 57, 90),
        (8.5, 0.65, 55, 92), (9.25, 0.50, 62, 94), (10.0, 1.15, 63, 96), (11.25, 0.65, 62, 92),
        (12.5, 0.85, 67, 96), (13.5, 0.50, 63, 92), (14.25, 1.40, 62, 94),
        (16.5, 0.65, 67, 95), (17.25, 0.65, 65, 92), (18.0, 0.85, 62, 94), (19.0, 0.85, 58, 90),
        (20.5, 0.65, 64, 94), (21.25, 0.75, 62, 92), (22.25, 1.25, 60, 90),
        (24.5, 0.65, 63, 94), (25.25, 0.65, 62, 92), (26.0, 1.10, 58, 90),
        (28.0, 1.20, 57, 94), (29.5, 1.80, 54, 92),
        # Section C (bars 16-23, beats 64..96)
        (64.5, 1.10, 63, 94), (66.0, 0.65, 62, 92), (67.0, 0.85, 58, 90),
        (68.5, 1.10, 60, 92), (70.0, 1.60, 57, 90),
        (72.5, 0.65, 58, 92), (73.5, 0.65, 62, 94), (74.5, 1.40, 55, 92),
        (80.5, 1.10, 63, 95), (82.0, 0.65, 67, 96), (83.0, 0.85, 63, 94),
        (84.5, 1.10, 60, 94), (86.0, 1.60, 63, 94),
        (88.5, 0.85, 66, 96), (89.5, 0.85, 62, 94), (90.5, 1.20, 58, 92),
        (92.0, 2.60, 55, 96),
    ]
    for bt, du, pi, ve in noir_guitar:
        notes.append(NoteEvent(bt, du, pi, ve, "baritone_guitar", pan=-0.10))

    # Section B (Bars 8-15, beats 32..64): Smoky Low Cello & Muted Tactical Horn Espionage Line!
    noir_horns_b = [
        (32.0, 1.80, 62, 90), (34.0, 1.80, 63, 92),
        (36.0, 2.20, 60, 90), (38.5, 1.25, 57, 88),
        (40.0, 1.80, 65, 92), (42.0, 1.80, 62, 90),
        (44.0, 2.60, 58, 92),
        (48.0, 1.80, 63, 94), (50.0, 1.80, 67, 95),
        (52.0, 2.20, 66, 94), (54.5, 1.25, 62, 90),
        (56.0, 1.80, 58, 92), (58.0, 1.80, 62, 92),
        (60.0, 2.80, 59, 94),
    ]
    for bt, du, pi, ve in noir_horns_b:
        notes.append(NoteEvent(bt, du, pi, ve, "tactical_horns", pan=-0.16))
        notes.append(NoteEvent(bt, du, pi - 12, ve, "dark_cello", pan=0.16))

    return TrackSpec(
        track_id="backyard_chill",
        filename="backyard_chill.wav",
        midi_filename="backyard_chill.mid",
        title="Midnight Supply Heist",
        biome="backyard_chill",
        bpm=bpm,
        bars=bars,
        total_beats=bars * 4.0,
        key_signature="G Minor / Dorian Noir",
        loop=True,
        reverb_preset="backyard_studio",
        reverb_wet=0.18,
        target_lufs=-16.0,
        notes=tuple(notes),
    )


def compose_grand_canyon_theme() -> TrackSpec:
    """'Badlands Crossing' — 122 BPM gritty Breaking Bad desert-noir Western in A Minor/Dorian (24 bars)."""
    bpm = 122.0
    bars = 24
    notes: List[NoteEvent] = []

    # Desert-Noir Americana progression: Am - C - G - Dm | Am - Fmaj7 - G - E7
    canyon_prog = [
        (45, 52, (52, 57, 60, 64)),  # Am
        (36, 43, (48, 52, 55, 60)),  # C
        (43, 50, (50, 55, 59, 62)),  # G
        (38, 45, (50, 53, 57, 62)),  # Dm
        (45, 52, (52, 57, 60, 64)),  # Am
        (41, 48, (53, 57, 60, 64)),  # Fmaj7
        (43, 50, (50, 55, 59, 62)),  # G
        (40, 47, (52, 56, 59, 64)),  # E7
        # Section B (bars 8-15): Canyon Chasm Vista
        (45, 52, (52, 57, 60, 64)),  # Am
        (43, 50, (50, 55, 59, 62)),  # G
        (41, 48, (53, 57, 60, 64)),  # Fmaj7
        (40, 47, (52, 56, 59, 64)),  # E7
        (38, 45, (50, 53, 57, 62)),  # Dm
        (45, 52, (52, 57, 60, 64)),  # Am
        (43, 50, (50, 55, 59, 62)),  # G
        (40, 47, (52, 56, 59, 64)),  # E7
        # Section C (bars 16-23): High-Stakes Platform Standoff
        (41, 48, (53, 57, 60, 64)),  # Fmaj7
        (43, 50, (50, 55, 59, 62)),  # G
        (45, 52, (52, 57, 60, 64)),  # Am
        (45, 52, (52, 57, 60, 66)),  # Am6 (Dorian F#!)
        (38, 45, (50, 53, 57, 62)),  # Dm
        (41, 48, (53, 57, 60, 64)),  # Fmaj7
        (40, 47, (52, 57, 59, 64)),  # E7sus4
        (40, 47, (52, 56, 59, 64)),  # E7
    ]

    for bar, (root, fifth, g_voicing) in enumerate(canyon_prog):
        b0 = bar * 4.0

        # Deep desert Upright Bass + Dark Cello low pedal.
        notes.append(NoteEvent(b0 + 0.0, 1.10, root - 12 if root >= 43 else root, 96, "upright_bass"))
        notes.append(NoteEvent(b0 + 1.5, 0.45, fifth - 12 if fifth >= 48 else fifth, 82, "upright_bass"))
        notes.append(NoteEvent(b0 + 2.0, 1.10, fifth - 12 if fifth >= 48 else fifth, 92, "upright_bass"))
        notes.append(NoteEvent(b0 + 3.5, 0.45, root - 12 if root >= 43 else root, 84, "upright_bass"))
        if bar >= 8:
            notes.append(NoteEvent(b0 + 0.0, 3.80, root - 12 if root >= 43 else root, 76, "dark_cello", pan=0.20))

        # Gritty Dreadnought Steel-String Acoustic Guitar: moody arpeggiated picking + resonant dark strums!
        _add_chord(notes, b0 + 0.0, 1.40, g_voicing, 88, "steel_guitar", strum_beats=0.045, pan=-0.24)
        notes.append(NoteEvent(b0 + 1.0, 0.45, g_voicing[1], 78, "steel_guitar", pan=-0.20))
        notes.append(NoteEvent(b0 + 1.5, 0.50, g_voicing[2], 82, "steel_guitar", pan=-0.18))
        _add_chord(notes, b0 + 2.0, 1.25, g_voicing[1:], 84, "steel_guitar", strum_beats=0.035, pan=-0.24)
        notes.append(NoteEvent(b0 + 3.0, 0.45, g_voicing[3], 82, "steel_guitar", pan=-0.18))
        notes.append(NoteEvent(b0 + 3.5, 0.45, g_voicing[2], 78, "steel_guitar", pan=-0.20))

        # Subtle dark wooden low-marimba desert pulse on the right channel.
        for step, v_idx in ((0.5, 0), (1.5, 1), (2.5, 2), (3.5, 1)):
            notes.append(NoteEvent(b0 + step, 0.35, g_voicing[v_idx], 62, "dark_marimba", pan=0.22))

        # Dry Badlands Percussion: heavy kick (36), floor tom (41/43), dry rim/snare (37/38), dark shaker (82).
        notes.append(NoteEvent(b0 + 0.0, 0.30, 36, 96, "drums", 9))
        notes.append(NoteEvent(b0 + 2.0, 0.30, 36, 90, "drums", 9))
        notes.append(NoteEvent(b0 + 2.75, 0.30, 41, 84, "drums", 9))
        notes.append(NoteEvent(b0 + 1.0, 0.25, 37 if bar < 8 else 38, 88, "drums", 9))
        notes.append(NoteEvent(b0 + 3.0, 0.25, 38, 92, "drums", 9))
        for s8 in range(8):
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.14, 82, 60 + (s8 % 2) * 12, "drums", 9))
        if bar % 4 == 3:
            for ti, tp in enumerate((47, 45, 43, 41)):
                notes.append(NoteEvent(b0 + 2.0 + ti * 0.5, 0.28, tp, 88, "drums", 9))

    # Section A (Bars 0-7): Twangy Tube-Driven Baritone Electric Guitar Desert-Noir Theme!
    bari_desert = [
        (0.0, 1.35, 57, 98), (1.5, 0.50, 60, 94), (2.0, 1.80, 64, 100),
        (4.0, 1.35, 67, 98), (5.5, 0.50, 64, 94), (6.0, 1.80, 60, 94),
        (8.0, 1.35, 62, 96), (9.5, 0.50, 59, 92), (10.0, 1.80, 55, 94),
        (12.0, 2.20, 57, 98), (14.5, 1.30, 53, 92),
        (16.0, 1.35, 57, 98), (17.5, 0.50, 64, 96), (18.0, 1.80, 69, 102),
        (20.0, 1.35, 67, 98), (21.5, 0.50, 65, 96), (22.0, 1.80, 64, 96),
        (24.0, 1.35, 62, 96), (25.5, 0.50, 59, 94), (26.0, 1.80, 55, 94),
        (28.0, 2.40, 56, 98), (30.5, 1.30, 52, 94),
    ]
    for bt, du, pi, ve in bari_desert:
        notes.append(NoteEvent(bt, du, pi, ve, "baritone_guitar", pan=0.06))

    # Section B & C (Bars 8-23, beats 32..96): Majestic Dark Tactical Horns & Low Brass + Baritone Guitar Counter-Lines!
    canyon_horns = [
        (32.0, 2.20, 57, 96), (34.5, 1.35, 60, 94),
        (36.0, 2.20, 62, 98), (38.5, 1.35, 64, 96),
        (40.0, 2.20, 65, 100), (42.5, 1.35, 64, 96),
        (44.0, 3.20, 68, 100),
        (48.0, 1.80, 69, 102), (50.0, 1.80, 65, 98),
        (52.0, 1.80, 64, 98), (54.0, 1.80, 60, 94),
        (56.0, 1.80, 62, 96), (58.0, 1.80, 59, 94),
        (60.0, 3.20, 56, 98),
        # Section C Standoff Bridge (beats 64..96)
        (64.0, 1.80, 60, 96), (66.0, 1.80, 64, 98),
        (68.0, 1.80, 67, 100), (70.0, 1.80, 62, 96),
        (72.0, 2.20, 64, 98), (74.5, 1.35, 66, 98),
        (76.0, 3.20, 64, 100),
        (80.0, 1.80, 62, 98), (82.0, 1.80, 65, 100),
        (84.0, 1.80, 64, 98), (86.0, 1.80, 60, 96),
        (88.0, 2.40, 59, 100), (90.5, 1.30, 57, 96),
        (92.0, 3.20, 56, 102),
    ]
    for bt, du, pi, ve in canyon_horns:
        notes.append(NoteEvent(bt, du, pi, ve, "tactical_horns", pan=-0.14))
        if bt >= 48.0:
            notes.append(NoteEvent(bt, du * 0.95, pi - 12, ve - 6, "dark_brass", pan=0.18))
        if bt in (34.5, 42.5, 50.0, 66.0, 74.5, 82.0, 92.0):
            notes.append(NoteEvent(bt, du, pi, ve - 4, "baritone_guitar", pan=0.10))

    return TrackSpec(
        track_id="grand_canyon_theme",
        filename="grand_canyon_theme.wav",
        midi_filename="grand_canyon_theme.mid",
        title="Badlands Crossing",
        biome="grand_canyon",
        bpm=bpm,
        bars=bars,
        total_beats=bars * 4.0,
        key_signature="A Minor / Desert Noir",
        loop=True,
        reverb_preset="grand_canyon",
        reverb_wet=0.23,
        target_lufs=-16.0,
        notes=tuple(notes),
    )


def compose_volcano_theme() -> TrackSpec:
    """'Caldera Attrition' — 138 BPM heavy cinematic molten war theme in C Phrygian Dominant (24 bars)."""
    bpm = 138.0
    bars = 24
    notes: List[NoteEvent] = []

    volc_prog = [
        (36, (48, 52, 55)), (37, (49, 53, 56)), (36, (48, 52, 55)), (34, (46, 49, 53)),
        (36, (48, 52, 55)), (37, (49, 53, 56)), (41, (48, 53, 56)), (43, (47, 50, 55)),
        (36, (48, 52, 55)), (41, (48, 53, 56)), (37, (49, 53, 56)), (43, (47, 53, 55)),
        (44, (48, 51, 56)), (37, (49, 53, 56)), (41, (48, 53, 56)), (43, (47, 50, 55)),
        (41, (48, 53, 56)), (37, (49, 53, 56)), (44, (48, 51, 56)), (43, (47, 53, 55)),
        (36, (48, 52, 55)), (37, (49, 53, 56)), (34, (46, 49, 53)), (43, (47, 50, 55)),
    ]

    for bar, (root, low_tri) in enumerate(volc_prog):
        b0 = bar * 4.0

        # Crushing 3+3+2 Volcanic War Ostinato: Gritty P-Bass + Low Brass + Palm-Muted Guitar!
        for st, acc in ((0.0, 104), (0.5, 84), (1.0, 86), (1.5, 100), (2.0, 84), (2.5, 86), (3.0, 100), (3.5, 88)):
            p_ost = root if st in (0.0, 1.5, 3.0) else (root + 7 if st in (1.0, 2.5) else root)
            notes.append(NoteEvent(b0 + st, 0.38, p_ost, acc, "gritty_bass"))
            notes.append(NoteEvent(b0 + st, 0.24, low_tri[0], acc - 8, "muted_guitar", pan=-0.28))
            if st in (0.0, 1.5, 3.0):
                notes.append(NoteEvent(b0 + st, 0.46, root, acc - 4, "dark_brass", pan=-0.18))
                notes.append(NoteEvent(b0 + st, 0.40, root - 12 if root >= 40 else root, acc - 6, "upright_bass"))

        # Aggressive Rosin-Bite Low Cello/Viola Spiccato War Daggers + Subtle Dark Low Marimba!
        for st_p, idx_t in ((0.0, 0), (0.75, 1), (1.5, 2), (2.25, 1), (3.0, 2), (3.5, 0)):
            notes.append(NoteEvent(b0 + st_p, 0.22, low_tri[idx_t], 90, "spiccato_strings", pan=0.26))
            notes.append(NoteEvent(b0 + st_p, 0.24, low_tri[idx_t], 64, "dark_marimba", pan=-0.16))

        # Subterranean Volcanic Taiko Ensemble: O-Daiko (85), Iron/Hardwood Bachi Rim (86), War Toms (41..47),Crack Snare (38), Dark Ride/Hat (51/42).
        notes.append(NoteEvent(b0 + 0.0, 0.45, 85, 110, "drums", 9))
        notes.append(NoteEvent(b0 + 1.5, 0.45, 85, 102, "drums", 9))
        notes.append(NoteEvent(b0 + 3.0, 0.40, 41, 100, "drums", 9))
        notes.append(NoteEvent(b0 + 1.0, 0.25, 38, 92, "drums", 9))
        notes.append(NoteEvent(b0 + 3.0, 0.25, 38, 96, "drums", 9))
        if bar % 2 == 1:
            notes.append(NoteEvent(b0 + 3.5, 0.35, 85, 98, "drums", 9))

        for rim_t in (0.5, 0.75, 2.0, 2.5, 3.75):
            notes.append(NoteEvent(b0 + rim_t, 0.14, 86, 88, "drums", 9))
        for s8 in range(8):
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.14, 42 if s8 % 2 == 1 else 51, 72 + (s8 % 2) * 8, "drums", 9))

        if bar in (3, 7, 11, 15, 19, 23):
            for k_t, tp in enumerate((48, 47, 45, 43, 85)):
                notes.append(NoteEvent(b0 + 2.0 + k_t * 0.4, 0.3, tp, 96 + k_t * 3, "drums", 9))

    # Section A (Bars 0-7): Snarling Baritone Guitar + Bowed Dark Cello Phrygian Riff!
    volc_a = [
        (0.0, 0.70, 48, 100), (0.75, 0.55, 49, 96), (1.5, 0.90, 52, 102), (2.5, 0.50, 55, 98), (3.0, 0.90, 53, 98),
        (4.0, 1.40, 52, 100), (5.5, 0.90, 49, 96), (6.5, 1.30, 48, 98),
        (8.0, 0.70, 48, 100), (8.75, 0.55, 52, 98), (9.5, 0.90, 55, 102), (10.5, 0.50, 56, 100), (11.0, 0.90, 55, 98),
        (12.0, 1.40, 53, 98), (13.5, 0.90, 49, 96), (14.5, 1.30, 46, 96),
        (16.0, 0.70, 48, 100), (16.75, 0.55, 52, 98), (17.5, 0.90, 55, 102), (18.5, 0.50, 60, 104), (19.0, 0.90, 56, 100),
        (20.0, 1.40, 55, 100), (21.5, 0.90, 53, 98), (22.5, 1.30, 49, 96),
        (24.0, 1.40, 53, 100), (25.5, 0.90, 52, 98), (26.5, 1.30, 48, 98),
        (28.0, 1.80, 47, 100), (30.0, 1.80, 50, 102),
    ]
    for bt, du, pi, ve in volc_a:
        notes.append(NoteEvent(bt, du, pi + 12, ve, "baritone_guitar", pan=-0.12))
        notes.append(NoteEvent(bt, du, pi, ve - 4, "dark_cello", pan=0.14))

    # Section B & C (Bars 8-23, beats 32..96): Massive Low War Brass + Tactical Horns + Baritone Guitar Assault!
    brass_volc = [
        (32.0, 1.40, 60, 102), (33.5, 0.50, 61, 98), (34.0, 1.80, 64, 104),
        (36.0, 1.40, 65, 102), (37.5, 0.50, 68, 100), (38.0, 1.80, 67, 104),
        (40.0, 1.40, 65, 100), (41.5, 0.50, 61, 98), (42.0, 1.80, 64, 100),
        (44.0, 2.40, 62, 102), (46.5, 1.30, 59, 98),
        (48.0, 1.80, 68, 104), (50.0, 1.80, 63, 100),
        (52.0, 1.40, 65, 102), (53.5, 0.50, 61, 98), (54.0, 1.80, 60, 100),
        (56.0, 1.80, 65, 102), (58.0, 1.80, 68, 104),
        (60.0, 3.20, 67, 106),
        # Section C Climactic Caldera Siege (beats 64..96)
        (64.0, 1.40, 65, 104), (65.5, 1.40, 68, 104), (67.0, 0.90, 67, 100),
        (68.0, 1.40, 65, 102), (69.5, 1.40, 61, 100), (71.0, 0.90, 60, 98),
        (72.0, 1.80, 63, 102), (74.0, 1.80, 68, 104),
        (76.0, 2.60, 67, 106), (79.0, 0.90, 62, 100),
        (80.0, 1.40, 64, 104), (81.5, 1.40, 67, 104), (83.0, 0.90, 65, 102),
        (84.0, 1.40, 61, 102), (85.5, 1.40, 65, 102), (87.0, 0.90, 64, 100),
        (88.0, 1.80, 61, 102), (90.0, 1.80, 58, 100),
        (92.0, 1.80, 59, 104), (94.0, 1.80, 62, 106),
    ]
    for bt, du, pi, ve in brass_volc:
        notes.append(NoteEvent(bt, du, pi, ve, "tactical_horns", pan=-0.16))
        notes.append(NoteEvent(bt, du, pi - 12, ve, "dark_brass", pan=0.16))
        notes.append(NoteEvent(bt, du * 0.9, pi - 12, ve - 4, "baritone_guitar", pan=-0.06))

    return TrackSpec(
        track_id="volcano_theme",
        filename="volcano_theme.wav",
        midi_filename="volcano_theme.mid",
        title="Caldera Attrition",
        biome="volcano",
        bpm=bpm,
        bars=bars,
        total_beats=bars * 4.0,
        key_signature="C Phrygian Dominant",
        loop=True,
        reverb_preset="volcano_cavern",
        reverb_wet=0.21,
        target_lufs=-16.0,
        notes=tuple(notes),
    )


def compose_final_minute_intense() -> TrackSpec:
    """'Defcon Zero' — 164 BPM high-urgency final-minute war-room escalation in E Phrygian (16 bars)."""
    bpm = 164.0
    bars = 16
    notes: List[NoteEvent] = []

    prog = [
        (40, (52, 55, 59)), (41, (53, 57, 60)), (43, (55, 59, 62)), (47, (54, 57, 63)),
        (40, (52, 55, 59)), (45, (52, 57, 60)), (41, (53, 57, 60)), (47, (54, 59, 63)),
        (40, (52, 55, 59)), (43, (55, 59, 62)), (45, (57, 60, 64)), (48, (55, 60, 64)),
        (41, (53, 57, 60)), (45, (52, 57, 60)), (47, (54, 57, 63)), (47, (54, 59, 63)),
    ]

    for bar, (root, low_tri) in enumerate(prog):
        b0 = bar * 4.0
        second_half = bar >= 8

        # Relentless eighth-note Gritty P-Bass + Palm-Muted Guitar + Spiccato Strings sprint!
        ost_idx = (0, 1, 2, 1, 2, 0, 1, 2)
        for s8, ti in enumerate(ost_idx):
            bp = root - 12 if (root >= 45 and s8 % 2 == 0) else root
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.36, bp, 96 + (8 if s8 in (0, 3, 6) else 0), "gritty_bass"))
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.22, low_tri[ti], 86, "muted_guitar", pan=-0.26))
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.20, low_tri[ti], 88, "spiccato_strings", pan=0.24))
            if s8 in (0, 3, 6):
                notes.append(NoteEvent(b0 + s8 * 0.5, 0.40, root, 90, "dark_brass", pan=-0.18))

        # Double-time tactical artillery drums (taiko 85, kick 36, snare 38, dark ride/hat 51/42, rim 86).
        notes.append(NoteEvent(b0 + 0.0, 0.3, 85 if bar % 2 == 0 else 36, 106, "drums", 9))
        notes.append(NoteEvent(b0 + 1.5, 0.25, 36, 94, "drums", 9))
        notes.append(NoteEvent(b0 + 2.0, 0.3, 36, 100, "drums", 9))
        notes.append(NoteEvent(b0 + 1.0, 0.25, 38, 98, "drums", 9))
        notes.append(NoteEvent(b0 + 3.0, 0.25, 38, 100, "drums", 9))
        if second_half:
            notes.append(NoteEvent(b0 + 2.5, 0.25, 43, 92, "drums", 9))
            notes.append(NoteEvent(b0 + 3.5, 0.25, 41, 96, "drums", 9))
        for s8 in range(8):
            notes.append(NoteEvent(b0 + s8 * 0.5, 0.14, 51 if s8 % 2 == 0 else 42, 74 + (s8 % 2) * 8, "drums", 9))
        if bar in (7, 15):
            for fi, tp in enumerate((48, 47, 45, 43, 38, 85)):
                notes.append(NoteEvent(b0 + 1.0 + fi * 0.5, 0.25, tp, 96 + fi * 2, "drums", 9))

        # Urgent Tactical Horns + Baritone Guitar Countdown Stabs!
        if bar % 2 == 0 or second_half:
            _add_chord(notes, b0 + 0.0, 0.90, low_tri, 92 if not second_half else 98, "tactical_horns", pan=-0.14)
            notes.append(NoteEvent(b0 + 0.0, 0.90, low_tri[2], 94, "baritone_guitar", pan=0.14))
            if second_half:
                _add_chord(notes, b0 + 2.5, 1.15, low_tri, 96, "tactical_horns", pan=-0.14)
                notes.append(NoteEvent(b0 + 2.5, 1.15, low_tri[2] + 3, 96, "baritone_guitar", pan=0.14))

    return TrackSpec(
        track_id="final_minute_intense",
        filename="final_minute_intense.wav",
        midi_filename="final_minute_intense.mid",
        title="Defcon Zero",
        biome="final_minute",
        bpm=bpm,
        bars=bars,
        total_beats=bars * 4.0,
        key_signature="E Phrygian",
        loop=True,
        reverb_preset="volcano_cavern",
        reverb_wet=0.18,
        target_lufs=-16.0,
        notes=tuple(notes),
    )


def compose_victory_fanfare() -> TrackSpec:
    """'Sector Secured' — 118 BPM badass tactical mission-accomplished cue in D Dorian/Power-Cadence."""
    bpm = 118.0
    total_beats = 11.5
    notes: List[NoteEvent] = []

    # Heavy war-tom & snare pickup into authoritative Dm -> Bbmaj7 -> C -> Asus4 -> D5/Dadd9 cadence!
    for r_i, (bt, tp) in enumerate(((0.0, 45), (0.25, 38), (0.5, 43), (0.75, 38))):
        notes.append(NoteEvent(bt, 0.22, tp, 84 + r_i * 6, "drums", 9))

    cadence = [
        (1.0, 1.4, 38, (50, 57, 62), 100),        # D5 / Dm power statement
        (2.5, 1.4, 34, (46, 53, 58, 62), 98),     # Bbmaj7
        (4.0, 1.4, 36, (48, 55, 60, 64), 100),    # C
        (5.5, 1.4, 33, (45, 52, 57, 62), 102),    # A7sus4
        (7.0, 3.8, 38, (50, 57, 62, 66), 106),    # D Major / Picardy tactical triumph!
    ]
    for bt, du, bass_p, chd, vel in cadence:
        notes.append(NoteEvent(bt, du, bass_p, vel, "gritty_bass"))
        notes.append(NoteEvent(bt, du, bass_p, vel - 4, "timpani"))
        _add_chord(notes, bt, du, chd, vel - 4, "tactical_horns", pan=-0.18)
        _add_chord(notes, bt, du, [c - 12 for c in chd[:2]], vel - 4, "dark_brass", pan=0.18)
        _add_chord(notes, bt, du * 0.9, chd, vel - 6, "dark_cello", pan=0.12)
        notes.append(NoteEvent(bt, du * 0.95, chd[-1], vel - 2, "baritone_guitar", pan=-0.08))

        notes.append(NoteEvent(bt, 0.35, 85 if bt in (1.0, 7.0) else 36, 104, "drums", 9))
        if bt in (1.0, 7.0):
            notes.append(NoteEvent(bt, 1.1, 49, 88, "drums", 9))

    return TrackSpec(
        track_id="victory_fanfare",
        filename="victory_fanfare.wav",
        midi_filename="victory_fanfare.mid",
        title="Sector Secured",
        biome="victory",
        bpm=bpm,
        bars=3,
        total_beats=total_beats,
        key_signature="D Tactical Cadence",
        loop=False,
        reverb_preset="concert_hall",
        reverb_wet=0.22,
        target_lufs=-16.0,
        notes=tuple(notes),
    )


def compose_defeat_stinger() -> TrackSpec:
    """'Colony Overrun' — 84 BPM brooding desert-noir defeat stinger in A Minor-Add9."""
    bpm = 84.0
    total_beats = 7.0
    notes: List[NoteEvent] = []

    # Gritty atmospheric defeat cue: brooding baritone guitar + low cello & dark brass minor-add9 swell + distant taiko thud.
    notes.append(NoteEvent(0.0, 0.5, 85, 92, "drums", 9))
    notes.append(NoteEvent(0.0, 2.4, 33, 90, "upright_bass"))
    notes.append(NoteEvent(0.0, 2.4, 45, 84, "dark_cello", pan=0.18))

    arp = [
        (0.0, 1.8, 52, 88),
        (0.5, 1.6, 57, 86),
        (1.0, 1.6, 60, 88),
        (1.6, 1.6, 59, 86),
        (2.4, 3.8, 41, 88),  # low Fmaj7#11 -> Am(add9) shadow
    ]
    for bt, du, pi, ve in arp[:-1]:
        notes.append(NoteEvent(bt, du, pi, ve, "baritone_guitar", pan=-0.10))

    # Final brooding Am(add9) chord fading into noir silence.
    notes.append(NoteEvent(2.6, 3.8, 33, 92, "upright_bass"))
    notes.append(NoteEvent(2.6, 0.5, 41, 82, "drums", 9))
    _add_chord(notes, 2.6, 3.8, (45, 52, 57), 86, "dark_cello", pan=0.16)
    _add_chord(notes, 2.6, 3.6, (45, 48, 52), 84, "dark_brass", pan=-0.18)
    _add_chord(notes, 2.6, 3.6, (52, 57, 59, 60), 86, "steel_guitar", strum_beats=0.08, pan=-0.06)

    return TrackSpec(
        track_id="defeat_stinger",
        filename="defeat_stinger.wav",
        midi_filename="defeat_stinger.mid",
        title="Colony Overrun",
        biome="defeat",
        bpm=bpm,
        bars=2,
        total_beats=total_beats,
        key_signature="A Minor Noir",
        loop=False,
        reverb_preset="grand_canyon",
        reverb_wet=0.26,
        target_lufs=-17.5,
        notes=tuple(notes),
    )


ALL_COMPOSERS: Tuple[Callable[[], TrackSpec], ...] = (
    compose_menu_theme,
    compose_backyard_theme,
    compose_backyard_chill,
    compose_grand_canyon_theme,
    compose_volcano_theme,
    compose_final_minute_intense,
    compose_victory_fanfare,
    compose_defeat_stinger,
)


def build_all_track_specs() -> Dict[str, TrackSpec]:
    return {fn().track_id: fn() for fn in ALL_COMPOSERS}
