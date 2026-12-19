"""Seamless circular-looping 48 kHz stereo biome ambient soundscapes (#431).

Generates three non-fatiguing, spectrally distinct environmental beds:
  - amb_backyard.wav      (gentle summer breeze, distant chirping songbirds, soft pond lapping)
  - amb_grand_canyon.wav  (airy sandstone rim wind gusts, distant rushing gorge river below)
  - amb_volcano.wav       (deep sub-bass magma rumble, viscous lava bubbling, crackling embers)
"""
from __future__ import annotations

from dataclasses import dataclass
import math
from typing import Dict, Sequence, Tuple

import numpy as np

from tools.audio_v1.music_synth import (
    SAMPLE_RATE,
    equal_power_pan,
    master_stereo_track,
)


@dataclass(frozen=True)
class AmbienceSpec:
    amb_id: str
    filename: str
    biome: str
    duration_s: float
    target_lufs: float
    description: str


AMBIENCE_SPECS: Tuple[AmbienceSpec, ...] = (
    AmbienceSpec(
        amb_id="amb_backyard",
        filename="amb_backyard.wav",
        biome="backyard",
        duration_s=36.0,
        target_lufs=-25.0,
        description="Gentle summer breeze through leaves, distant chirping songbirds, and soft pond water lapping.",
    ),
    AmbienceSpec(
        amb_id="amb_grand_canyon",
        filename="amb_grand_canyon.wav",
        biome="grand_canyon",
        duration_s=36.0,
        target_lufs=-24.5,
        description="Airy high-desert canyon rim wind gusts and rushing distant turquoise gorge river below.",
    ),
    AmbienceSpec(
        amb_id="amb_volcano",
        filename="amb_volcano.wav",
        biome="volcano",
        duration_s=36.0,
        target_lufs=-23.5,
        description="Deep sub-bass volcanic magma rumble, slow viscous lava bubbling, and crisp crackling embers.",
    ),
)


def _circular_shaped_noise(
    n: int,
    seed: int,
    low_hz: float,
    high_hz: float,
    pink_slope: float = 0.5,
) -> np.ndarray:
    """Generate exact-period circularly filtered noise with zero loop-seam discontinuity."""
    rng = np.random.default_rng(seed & 0xFFFFFFFF)
    raw = rng.standard_normal(n)
    spec = np.fft.rfft(raw, n=n)
    freqs = np.fft.rfftfreq(n, d=1.0 / SAMPLE_RATE)

    lo = max(12.0, float(low_hz))
    hi = max(lo + 20.0, float(high_hz))
    hp = (freqs ** 2) / (freqs ** 2 + lo ** 2)
    lp = 1.0 / (1.0 + (freqs / hi) ** 4)
    tilt = 1.0 / np.maximum(freqs, 20.0) ** pink_slope
    hp[0] = 0.0
    out = np.fft.irfft(spec * hp * lp * tilt, n=n)
    std = float(np.std(out))
    return out / max(std, 1e-9)


def _periodic_lfo(n: int, harmonics: Sequence[Tuple[int, float, float]], bias: float = 1.0) -> np.ndarray:
    """Sum integer-harmonic LFOs over [0, 2*pi) so LFO[0] == LFO[N] continuously."""
    theta = np.linspace(0.0, 2.0 * math.pi, n, endpoint=False)
    mod = np.full(n, bias, dtype=np.float64)
    for k, amp, phase in harmonics:
        mod += amp * np.sin(k * theta + phase)
    return np.maximum(0.05, mod)


def _mix_circular(
    buf_l: np.ndarray,
    buf_r: np.ndarray,
    start_s: float,
    ev_l: np.ndarray,
    ev_r: np.ndarray,
) -> None:
    n = len(buf_l)
    m = len(ev_l)
    if m == 0 or n == 0:
        return
    s0 = int(round(start_s * SAMPLE_RATE)) % n
    rem = m
    src = 0
    cur = s0
    while rem > 0:
        chunk = min(rem, n - cur)
        buf_l[cur : cur + chunk] += ev_l[src : src + chunk]
        buf_r[cur : cur + chunk] += ev_r[src : src + chunk]
        src += chunk
        rem -= chunk
        cur = 0


def _synth_distant_bird_phrase(seed: int, base_hz: float, notes_count: int, pan: float) -> Tuple[np.ndarray, np.ndarray]:
    """Synthesize a soft, natural distant backyard songbird warble with outdoor air reflection."""
    rng = np.random.default_rng(seed & 0xFFFFFFFF)
    parts = []
    for i in range(notes_count):
        dur = float(rng.uniform(0.065, 0.135))
        m = int(round(dur * SAMPLE_RATE))
        t = np.arange(m, dtype=np.float64) / SAMPLE_RATE
        f_start = base_hz * float(rng.uniform(0.92, 1.18))
        f_end = f_start * float(rng.uniform(0.84, 1.24))
        vib_hz = float(rng.uniform(22.0, 38.0))
        vib_amt = float(rng.uniform(0.015, 0.045))
        f_t = np.linspace(f_start, f_end, m) * (1.0 + vib_amt * np.sin(2.0 * math.pi * vib_hz * t))
        ph = 2.0 * math.pi * np.cumsum(f_t) / SAMPLE_RATE
        env = np.sin(math.pi * np.linspace(0.0, 1.0, m)) ** 1.6
        chirp = (np.sin(ph) + 0.18 * np.sin(2.0 * ph)) * env
        gap = np.zeros(int(round(float(rng.uniform(0.030, 0.075)) * SAMPLE_RATE)), dtype=np.float64)
        parts.extend((chirp, gap if i + 1 < notes_count else np.zeros(int(0.18 * SAMPLE_RATE))))

    mono = np.concatenate(parts)
    gl, gr = equal_power_pan(pan)
    out_l = mono * gl * 0.14
    out_r = mono * gr * 0.14
    # Distant garden acoustic reflection (55 ms opposite-side soft echo).
    echo_idx = int(0.055 * SAMPLE_RATE)
    if echo_idx < len(mono):
        el, er = equal_power_pan(-pan * 0.6)
        out_l[echo_idx:] += mono[:-echo_idx] * el * 0.042
        out_r[echo_idx:] += mono[:-echo_idx] * er * 0.042
    return out_l, out_r


def _synth_pond_lap(seed: int, pan: float) -> Tuple[np.ndarray, np.ndarray]:
    """Soft pond shoreline water swell plus tiny Minnaert water-bubble plink."""
    dur = 1.65
    m = int(round(dur * SAMPLE_RATE))
    t = np.arange(m, dtype=np.float64) / SAMPLE_RATE
    swell_noise = _circular_shaped_noise(m, seed, 220.0, 1250.0, pink_slope=0.65)
    env = (np.sin(math.pi * (t / dur)) ** 2.2) * (0.75 + 0.25 * np.sin(2.0 * math.pi * 2.4 * t))
    lap = swell_noise * env * 0.18

    # Subtle upward-chirping water bubble droplet (Minnaert resonance).
    rng = np.random.default_rng((seed + 91) & 0xFFFFFFFF)
    if rng.random() < 0.72:
        b_len = int(0.055 * SAMPLE_RATE)
        tb = np.arange(b_len, dtype=np.float64) / SAMPLE_RATE
        f0 = float(rng.uniform(480.0, 760.0))
        fb = f0 * (1.0 + 0.38 * (tb / 0.055) ** 1.4)
        pb = 2.0 * math.pi * np.cumsum(fb) / SAMPLE_RATE
        drop = np.sin(pb) * np.exp(-52.0 * tb) * np.sin(math.pi * np.minimum(1.0, tb / 0.008)) * 0.075
        pos = int(rng.integers(m // 5, (3 * m) // 5))
        lap[pos : pos + b_len] += drop[: max(0, m - pos)]

    gl, gr = equal_power_pan(pan)
    return lap * gl, lap * gr


def render_amb_backyard(duration_s: float = 36.0, target_lufs: float = -25.0) -> np.ndarray:
    n = int(round(duration_s * SAMPLE_RATE))
    # Warm summer breeze + canopy leaf rustle.
    breeze_l = _circular_shaped_noise(n, 0xBAC101, 130.0, 1100.0, pink_slope=0.65) * 0.24
    breeze_r = _circular_shaped_noise(n, 0xBAC102, 130.0, 1100.0, pink_slope=0.65) * 0.24
    leaves_l = _circular_shaped_noise(n, 0xBAC103, 1500.0, 5600.0, pink_slope=0.45) * 0.09
    leaves_r = _circular_shaped_noise(n, 0xBAC104, 1500.0, 5600.0, pink_slope=0.45) * 0.09

    gust_l = _periodic_lfo(n, ((1, 0.28, 0.2), (3, 0.16, 1.1), (5, 0.09, 2.4)), bias=0.85)
    gust_r = _periodic_lfo(n, ((1, 0.28, 1.5), (3, 0.16, 2.7), (5, 0.09, 0.6)), bias=0.85)

    out_l = breeze_l * gust_l + leaves_l * (gust_l ** 1.3)
    out_r = breeze_r * gust_r + leaves_r * (gust_r ** 1.3)

    # Soft continuous pond ripple bed.
    pond_l = _circular_shaped_noise(n, 0xBAC105, 280.0, 950.0, pink_slope=0.70) * 0.08
    pond_r = _circular_shaped_noise(n, 0xBAC106, 280.0, 950.0, pink_slope=0.70) * 0.08
    out_l += pond_l * _periodic_lfo(n, ((4, 0.25, 0.0), (9, 0.15, 0.8)), bias=0.80)
    out_r += pond_r * _periodic_lfo(n, ((4, 0.25, 1.9), (9, 0.15, 2.5)), bias=0.80)

    # Gentle pond shoreline laps across the 36s loop.
    for idx_lap in range(9):
        t_lap = idx_lap * (duration_s / 9.0) + 0.4 * math.sin(idx_lap * 1.7)
        pan_lap = -0.35 + 0.70 * ((idx_lap * 37) % 10) / 10.0
        ll, lr = _synth_pond_lap(0xBAC200 + idx_lap, pan_lap)
        _mix_circular(out_l, out_r, t_lap, ll, lr)

    # Sparse, grounded distant outdoor wildlife (subtle low-mid mourning-dove / distant foliage calls, zero shrill tweets).
    bird_schedule = (
        (3.2, 1680.0, 2, -0.58),
        (11.8, 1940.0, 2, 0.54),
        (21.4, 1560.0, 2, -0.46),
        (30.2, 1820.0, 2, 0.50),
    )
    for idx_b, (t_b, f_b, cnt, pan_b) in enumerate(bird_schedule):
        bl, br = _synth_distant_bird_phrase(0xBAC300 + idx_b, f_b, cnt, pan_b)
        _mix_circular(out_l, out_r, t_b, bl * 0.68, br * 0.68)

    return master_stereo_track(out_l, out_r, target_lufs=target_lufs, ceiling_dbfs=-3.0, loop=True)


def render_amb_grand_canyon(duration_s: float = 36.0, target_lufs: float = -24.5) -> np.ndarray:
    n = int(round(duration_s * SAMPLE_RATE))
    # Multi-band high-desert sandstone canyon rim wind with sweeping stereo gust envelopes.
    low_wind_l = _circular_shaped_noise(n, 0xCA4101, 75.0, 420.0, pink_slope=0.70) * 0.28
    low_wind_r = _circular_shaped_noise(n, 0xCA4102, 75.0, 420.0, pink_slope=0.70) * 0.28
    mid_hollow_l = _circular_shaped_noise(n, 0xCA4103, 360.0, 1180.0, pink_slope=0.55) * 0.22
    mid_hollow_r = _circular_shaped_noise(n, 0xCA4104, 360.0, 1180.0, pink_slope=0.55) * 0.22
    rim_whistle_l = _circular_shaped_noise(n, 0xCA4105, 950.0, 2650.0, pink_slope=0.60) * 0.10
    rim_whistle_r = _circular_shaped_noise(n, 0xCA4106, 950.0, 2650.0, pink_slope=0.60) * 0.10

    gust_slow_l = _periodic_lfo(n, ((1, 0.34, 0.0), (2, 0.22, 1.3), (5, 0.12, 0.7)), bias=0.82)
    gust_slow_r = _periodic_lfo(n, ((1, 0.34, 1.8), (2, 0.22, 3.1), (5, 0.12, 2.2)), bias=0.82)
    rim_swell_l = _periodic_lfo(n, ((2, 0.42, 0.5), (3, 0.28, 2.1)), bias=0.65)
    rim_swell_r = _periodic_lfo(n, ((2, 0.42, 2.4), (3, 0.28, 0.4)), bias=0.65)

    out_l = low_wind_l * gust_slow_l + mid_hollow_l * gust_slow_l + rim_whistle_l * (rim_swell_l ** 1.5)
    out_r = low_wind_r * gust_slow_r + mid_hollow_r * gust_slow_r + rim_whistle_r * (rim_swell_r ** 1.5)

    # Rushing distant turquoise gorge river hundreds of feet below (steady air-attenuated stereo wash).
    river_l = _circular_shaped_noise(n, 0xCA4201, 210.0, 2150.0, pink_slope=0.52) * 0.17
    river_r = _circular_shaped_noise(n, 0xCA4202, 210.0, 2150.0, pink_slope=0.52) * 0.17
    eddy_l = _periodic_lfo(n, ((3, 0.10, 0.2), (7, 0.07, 1.4)), bias=0.92)
    eddy_r = _periodic_lfo(n, ((3, 0.10, 2.0), (7, 0.07, 0.1)), bias=0.92)
    out_l += river_l * eddy_l
    out_r += river_r * eddy_r

    return master_stereo_track(out_l, out_r, target_lufs=target_lufs, ceiling_dbfs=-3.0, loop=True)


def _synth_lava_bubble(seed: int, pan: float) -> Tuple[np.ndarray, np.ndarray]:
    """Viscous low-frequency molten magma bubble swell & thick crust pop."""
    rng = np.random.default_rng(seed & 0xFFFFFFFF)
    dur = float(rng.uniform(0.38, 0.72))
    m = int(round(dur * SAMPLE_RATE))
    t = np.arange(m, dtype=np.float64) / SAMPLE_RATE

    f0 = float(rng.uniform(52.0, 98.0))
    f_curve = f0 * (1.0 + 0.85 * ((t / dur) ** 2.1))
    ph = 2.0 * math.pi * np.cumsum(f_curve) / SAMPLE_RATE
    env = (np.sin(math.pi * (t / dur)) ** 1.7) * np.exp(-1.6 * (t / dur))
    blorp = (np.sin(ph) + 0.35 * np.sin(1.75 * ph)) * env * 0.26

    slosh = _circular_shaped_noise(m, seed + 19, 110.0, 540.0, pink_slope=0.7) * env * 0.14
    y = blorp + slosh
    gl, gr = equal_power_pan(pan)
    return y * gl, y * gr


def _synth_ember_crackle(seed: int, pan: float) -> Tuple[np.ndarray, np.ndarray]:
    """Crisp short cinder / ember crackle snap."""
    rng = np.random.default_rng(seed & 0xFFFFFFFF)
    m = int(0.032 * SAMPLE_RATE)
    t = np.arange(m, dtype=np.float64) / SAMPLE_RATE
    f1 = float(rng.uniform(1450.0, 3200.0))
    f2 = f1 * float(rng.uniform(1.6, 2.3))
    snap = (
        np.sin(2.0 * math.pi * f1 * t) * np.exp(-170.0 * t)
        + 0.65 * np.sin(2.0 * math.pi * f2 * t) * np.exp(-240.0 * t)
    )
    snap *= np.sin(math.pi * np.minimum(1.0, t / 0.0015)) * float(rng.uniform(0.045, 0.105))
    gl, gr = equal_power_pan(pan)
    return snap * gl, snap * gr


def render_amb_volcano(duration_s: float = 36.0, target_lufs: float = -23.5) -> np.ndarray:
    n = int(round(duration_s * SAMPLE_RATE))
    # Deep sub-bass volcanic magma chamber convection + low basalt cavern resonance.
    sub_l = _circular_shaped_noise(n, 0x701C01, 28.0, 105.0, pink_slope=0.80) * 0.44
    sub_r = _circular_shaped_noise(n, 0x701C02, 28.0, 105.0, pink_slope=0.80) * 0.44
    churn_l = _circular_shaped_noise(n, 0x701C03, 95.0, 340.0, pink_slope=0.65) * 0.24
    churn_r = _circular_shaped_noise(n, 0x701C04, 95.0, 340.0, pink_slope=0.65) * 0.24
    vent_l = _circular_shaped_noise(n, 0x701C05, 480.0, 2200.0, pink_slope=0.65) * 0.06
    vent_r = _circular_shaped_noise(n, 0x701C06, 480.0, 2200.0, pink_slope=0.65) * 0.06

    magma_mod_l = _periodic_lfo(n, ((1, 0.24, 0.3), (3, 0.16, 1.7), (5, 0.10, 0.9)), bias=0.86)
    magma_mod_r = _periodic_lfo(n, ((1, 0.24, 1.6), (3, 0.16, 0.2), (5, 0.10, 2.5)), bias=0.86)

    out_l = (sub_l + churn_l) * magma_mod_l + vent_l * (magma_mod_r ** 1.4)
    out_r = (sub_r + churn_r) * magma_mod_r + vent_r * (magma_mod_l ** 1.4)

    # Slow viscous lava bubbles across the caldera.
    rng = np.random.default_rng(0x701CB0B)
    for idx_b in range(26):
        t_b = (idx_b + float(rng.uniform(0.1, 0.85))) * (duration_s / 26.0)
        pan_b = float(rng.uniform(-0.65, 0.65))
        bl, br = _synth_lava_bubble(0x701C400 + idx_b, pan_b)
        _mix_circular(out_l, out_r, t_b, bl, br)

    # Crisp scattered crackling embers.
    for idx_e in range(68):
        t_e = float(rng.uniform(0.0, duration_s))
        pan_e = float(rng.uniform(-0.75, 0.75))
        el, er = _synth_ember_crackle(0x701C800 + idx_e, pan_e)
        _mix_circular(out_l, out_r, t_e, el, er)

    return master_stereo_track(out_l, out_r, target_lufs=target_lufs, ceiling_dbfs=-3.0, loop=True)


def render_all_ambience() -> Dict[str, np.ndarray]:
    return {
        "amb_backyard": render_amb_backyard(),
        "amb_grand_canyon": render_amb_grand_canyon(),
        "amb_volcano": render_amb_volcano(),
    }


def build_biomes_audition_preview(amb_map: Dict[str, np.ndarray]) -> np.ndarray:
    """Create a ~39s 3-biome seamless crossfaded audition showcase (Backyard -> Canyon -> Volcano)."""
    seg_n = int(14.0 * SAMPLE_RATE)
    xf_n = int(1.5 * SAMPLE_RATE)

    s1 = amb_map["amb_backyard"][:seg_n].copy()
    s2 = amb_map["amb_grand_canyon"][:seg_n].copy()
    s3 = amb_map["amb_volcano"][:seg_n].copy()

    total_n = 3 * seg_n - 2 * xf_n
    out = np.zeros((total_n, 2), dtype=np.float64)

    fade_out = np.cos(np.linspace(0.0, 0.5 * math.pi, xf_n))[:, None]
    fade_in = np.sin(np.linspace(0.0, 0.5 * math.pi, xf_n))[:, None]

    # Segment 1: Backyard
    out[:seg_n] = s1
    p1 = seg_n - xf_n
    out[p1 : p1 + xf_n] = s1[-xf_n:] * fade_out + s2[:xf_n] * fade_in
    # Segment 2: Grand Canyon
    out[p1 + xf_n : p1 + seg_n] = s2[xf_n:]
    p2 = p1 + seg_n - xf_n
    out[p2 : p2 + xf_n] = s2[-xf_n:] * fade_out + s3[:xf_n] * fade_in
    # Segment 3: Volcano
    out[p2 + xf_n :] = s3[xf_n:]

    # Gentle audition fade-in (60 ms) and fade-out (1.0 s), boosted slightly to -19 LUFS for easy UI previewing.
    fi = int(0.06 * SAMPLE_RATE)
    fo = int(1.00 * SAMPLE_RATE)
    out[:fi] *= (0.5 * (1.0 - np.cos(np.linspace(0.0, math.pi, fi))))[:, None]
    out[-fo:] *= (0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, fo))))[:, None]
    return master_stereo_track(out[:, 0], out[:, 1], target_lufs=-19.5, ceiling_dbfs=-1.5, loop=False)
