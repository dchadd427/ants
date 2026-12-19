"""Standard MIDI File (Format 1) I/O, 1998 groove DNA analyzer, and originality verifier.

Pure Python standard library module used by tools/audio_v1/compose_steam_v1_music.py
and tests/scripts/test_audio_v1_music.py.
"""
from __future__ import annotations

import collections
from dataclasses import dataclass
import os
import struct
from typing import Dict, Iterable, List, Sequence, Set, Tuple

TPQN_DEFAULT = 480

# Mature, cinematic, gritty adult instrument palette ("Tiny Soldiers. Total War.")
INSTRUMENT_GM_PROGRAM: Dict[str, int] = {
    "dark_marimba": 12,      # Low-register dark rosewood percussive rhythm bed only
    "rhodes_organ": 4,       # Smoky vintage electric piano / dark tonewheel keys
    "steel_guitar": 25,      # Dark dreadnought steel-string acoustic guitar
    "baritone_guitar": 27,   # Gritty tube-warmed baritone electric guitar
    "muted_guitar": 28,      # Tight palm-muted tactical rhythm guitar
    "upright_bass": 32,      # Close-miked smoky upright double bass
    "gritty_bass": 34,       # Picked P-bass with tube mid-grit & sub punch
    "dark_cello": 42,        # Brooding bowed low cello & contrabass ensemble
    "timpani": 47,           # Deep war timpani
    "spiccato_strings": 48,  # Aggressive rosin bow-bite low cello/viola spiccato
    "dark_brass": 57,        # Menacing low trombone / tuba war brass
    "tactical_horns": 60,    # Authoritative dark cinematic French horn section
}

FORBIDDEN_KIDDIE_INSTRUMENTS: Tuple[str, ...] = (
    "bells",
    "tinkle_bell",
    "whistle",
    "flute",
    "xylophone",
)


@dataclass(frozen=True)
class NoteEvent:
    """Single musical note or percussion hit in beat coordinates."""

    beat: float
    duration: float
    pitch: int
    velocity: int
    instrument: str
    channel: int = 0
    pan: float = 0.0


def _encode_varlen(value: int) -> bytes:
    if value < 0:
        value = 0
    out = [value & 0x7F]
    value >>= 7
    while value:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.reverse()
    return bytes(out)


def _decode_varlen(data: bytes, pos: int) -> Tuple[int, int]:
    val = 0
    while True:
        b = data[pos]
        pos += 1
        val = (val << 7) | (b & 0x7F)
        if not (b & 0x80):
            return val, pos


def write_midi_score(
    path: str,
    notes: Sequence[NoteEvent],
    bpm: float,
    total_beats: float,
    track_title: str = "Ants Steam v1 Original",
    tpqn: int = TPQN_DEFAULT,
) -> None:
    """Write a deterministic Standard MIDI File (Format 1) for an original score."""
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)

    by_inst: Dict[Tuple[str, int], List[NoteEvent]] = collections.defaultdict(list)
    for n in notes:
        by_inst[(n.instrument, n.channel)].append(n)

    tracks_bytes: List[bytes] = []

    t0 = bytearray()
    title_b = track_title.encode("ascii", "replace")
    t0.extend(_encode_varlen(0))
    t0.extend(b"\xFF\x03" + _encode_varlen(len(title_b)) + title_b)

    t0.extend(_encode_varlen(0))
    t0.extend(b"\xFF\x58\x04\x04\x02\x18\x08")

    us_per_beat = max(1, int(round(60_000_000.0 / float(bpm))))
    t0.extend(_encode_varlen(0))
    t0.extend(b"\xFF\x51\x03" + us_per_beat.to_bytes(3, "big"))

    end_tick = max(1, int(round(total_beats * tpqn)))
    t0.extend(_encode_varlen(end_tick))
    t0.extend(b"\xFF\x2F\x00")
    tracks_bytes.append(bytes(t0))

    next_melodic_ch = 0
    for (inst, explicit_ch), inst_notes in sorted(by_inst.items(), key=lambda kv: (kv[0][0] == "drums", kv[0][0], kv[0][1])):
        if inst == "drums" or explicit_ch == 9:
            ch = 9
        elif explicit_ch > 0 and explicit_ch != 9:
            ch = explicit_ch & 0x0F
        else:
            if next_melodic_ch == 9:
                next_melodic_ch += 1
            ch = next_melodic_ch % 16
            if ch == 9:
                ch = 10
            next_melodic_ch += 1

        trk = bytearray()
        name_b = inst.encode("ascii", "replace")
        trk.extend(_encode_varlen(0))
        trk.extend(b"\xFF\x03" + _encode_varlen(len(name_b)) + name_b)

        if ch != 9:
            prog = INSTRUMENT_GM_PROGRAM.get(inst, 27) & 0x7F
            trk.extend(_encode_varlen(0))
            trk.extend(bytes([0xC0 | ch, prog]))

        raw_events: List[Tuple[int, int, bytes]] = []
        for ev in inst_notes:
            st = max(0, int(round(ev.beat * tpqn)))
            dur_ticks = max(1, int(round(ev.duration * tpqn)))
            et = min(end_tick, st + dur_ticks)
            if et <= st:
                et = st + 1
            pitch = max(0, min(127, int(ev.pitch)))
            vel = max(1, min(127, int(ev.velocity)))
            raw_events.append((st, 1, bytes([0x90 | ch, pitch, vel])))
            raw_events.append((et, 0, bytes([0x80 | ch, pitch, 0])))

        raw_events.sort(key=lambda item: (item[0], item[1], item[2]))
        cur_tick = 0
        for tick, _prio, payload in raw_events:
            dt = max(0, tick - cur_tick)
            trk.extend(_encode_varlen(dt))
            trk.extend(payload)
            cur_tick = tick

        tail_dt = max(0, end_tick - cur_tick)
        trk.extend(_encode_varlen(tail_dt))
        trk.extend(b"\xFF\x2F\x00")
        tracks_bytes.append(bytes(trk))

    out = bytearray()
    out.extend(b"MThd")
    out.extend(struct.pack(">IHhh", 6, 1, len(tracks_bytes), tpqn))
    for tb in tracks_bytes:
        out.extend(b"MTrk")
        out.extend(struct.pack(">I", len(tb)))
        out.extend(tb)

    with open(path, "wb") as f:
        f.write(out)


@dataclass(frozen=True)
class ParsedMidiSummary:
    filename: str
    tpqn: int
    bpm: float
    total_beats: float
    programs: Tuple[int, ...]
    drum_pitches: Tuple[int, ...]
    channel_pitch_sequences: Dict[int, Tuple[int, ...]]


def parse_midi_file(path: str) -> ParsedMidiSummary:
    """Parse a Standard MIDI file and extract tempo, programs, drums, and deduplicated note lines."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"MThd":
        raise ValueError(f"{path}: missing MThd header")
    hdr_len, _fmt, ntrks, div = struct.unpack(">IHhh", data[4:14])
    if div <= 0:
        raise ValueError(f"{path}: unsupported SMPTE division {div}")

    pos = 8 + hdr_len
    tempos: List[Tuple[int, float]] = []
    programs: Set[int] = set()
    drum_pitches: Set[int] = set()
    ch_prog: Dict[int, int] = {c: 0 for c in range(16)}
    ch_onsets: Dict[int, Set[Tuple[int, int]]] = collections.defaultdict(set)
    max_tick = 0

    for _t_idx in range(ntrks):
        if data[pos : pos + 4] != b"MTrk":
            raise ValueError(f"{path}: missing MTrk chunk at {pos}")
        t_len = struct.unpack(">I", data[pos + 4 : pos + 8])[0]
        end = pos + 8 + t_len
        p = pos + 8
        tick = 0
        running = 0
        while p < end:
            dt, p = _decode_varlen(data, p)
            tick += dt
            if tick > max_tick:
                max_tick = tick
            b = data[p]
            if b >= 0x80:
                status = b
                p += 1
                if status < 0xF0:
                    running = status
            else:
                status = running

            if status == 0xFF:
                mtype = data[p]
                p += 1
                mlen, p = _decode_varlen(data, p)
                mdata = data[p : p + mlen]
                p += mlen
                if mtype == 0x51 and len(mdata) == 3:
                    us = (mdata[0] << 16) | (mdata[1] << 8) | mdata[2]
                    if us > 0:
                        tempos.append((tick, 60_000_000.0 / us))
            elif status in (0xF0, 0xF7):
                slen, p = _decode_varlen(data, p)
                p += slen
            else:
                hi = status & 0xF0
                ch = status & 0x0F
                if hi in (0xC0, 0xD0):
                    d1 = data[p]
                    p += 1
                    if hi == 0xC0:
                        ch_prog[ch] = d1
                        if ch != 9:
                            programs.add(d1)
                else:
                    d1, d2 = data[p], data[p + 1]
                    p += 2
                    if hi == 0x90 and d2 > 0:
                        if ch == 9:
                            drum_pitches.add(d1)
                        else:
                            programs.add(ch_prog[ch])
                            ch_onsets[ch].add((tick, d1))
        pos = end

    bpm = round(tempos[0][1], 2) if tempos else 120.0
    seqs: Dict[int, Tuple[int, ...]] = {}
    for ch, onsets in sorted(ch_onsets.items()):
        ordered = sorted(onsets, key=lambda item: (item[0], item[1]))
        seqs[ch] = tuple(pitch for _t, pitch in ordered)

    return ParsedMidiSummary(
        filename=os.path.basename(path),
        tpqn=div,
        bpm=bpm,
        total_beats=round(max_tick / float(div), 2),
        programs=tuple(sorted(programs)),
        drum_pitches=tuple(sorted(drum_pitches)),
        channel_pitch_sequences=seqs,
    )


def extract_melodic_ngrams(
    pitch_sequences: Iterable[Sequence[int]],
    ngram_len: int = 6,
    min_distinct_pitch_classes: int = 3,
) -> Tuple[Set[Tuple[int, ...]], Set[Tuple[int, ...]]]:
    """Extract exact pitch n-grams and transposition-invariant interval contours."""
    exact_ngrams: Set[Tuple[int, ...]] = set()
    interval_ngrams: Set[Tuple[int, ...]] = set()
    for seq in pitch_sequences:
        if len(seq) < ngram_len:
            continue
        for i in range(len(seq) - ngram_len + 1):
            win = tuple(int(p) for p in seq[i : i + ngram_len])
            pcs = {p % 12 for p in win}
            if len(pcs) < min_distinct_pitch_classes:
                continue
            exact_ngrams.add(win)
            intervals = tuple(win[k + 1] - win[k] for k in range(ngram_len - 1))
            interval_ngrams.add(intervals)
    return exact_ngrams, interval_ngrams


def score_pitch_sequences(notes: Sequence[NoteEvent]) -> List[Tuple[int, ...]]:
    """Group non-drum NoteEvents by instrument and return monophonic-ordered pitch lines."""
    by_inst: Dict[str, Set[Tuple[int, int]]] = collections.defaultdict(set)
    for n in notes:
        if n.instrument == "drums" or n.channel == 9:
            continue
        tick_q = int(round(n.beat * 480))
        by_inst[n.instrument].add((tick_q, int(n.pitch)))
    lines: List[Tuple[int, ...]] = []
    for _inst, items in sorted(by_inst.items()):
        ordered = sorted(items, key=lambda it: (it[0], it[1]))
        lines.append(tuple(p for _t, p in ordered))
    return lines


def check_melodic_originality(
    notes: Sequence[NoteEvent],
    ref_summaries: Sequence[ParsedMidiSummary],
    ngram_len: int = 6,
) -> Tuple[List[Tuple[int, ...]], List[Tuple[int, ...]]]:
    """Compare a composed score against reference MIDIs; returns (exact_hits, interval_hits)."""
    ref_exact: Set[Tuple[int, ...]] = set()
    ref_intervals: Set[Tuple[int, ...]] = set()
    for summary in ref_summaries:
        ex, iv = extract_melodic_ngrams(summary.channel_pitch_sequences.values(), ngram_len=ngram_len)
        ref_exact |= ex
        ref_intervals |= iv

    cand_exact, cand_intervals = extract_melodic_ngrams(score_pitch_sequences(notes), ngram_len=ngram_len)
    return sorted(cand_exact & ref_exact), sorted(cand_intervals & ref_intervals)
