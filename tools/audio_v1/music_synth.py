"""48 kHz stereo gritty adult physical-modeling & cinematic synthesizer, circular reverb, and LUFS mastering.

Deterministic NumPy + SciPy synthesis engine for the Steam v1 original soundtrack (#431).
Designed around "Tiny Soldiers. Total War." — punchy acoustic/gritty bass, tube-warmed baritone &
palm-muted guitars, dark bowed spiccato/cello strings, low tactical brass, smoky noir keys,
tight studio drums/taiko, and subtle dark low-register wooden marimba rhythm beds.
"""
from __future__ import annotations

import math
from typing import Dict, Sequence, Tuple
import wave

import numpy as np
from scipy import signal

from tools.audio_v1.midi_utils import NoteEvent

SAMPLE_RATE = 48_000


def midi_to_hz(pitch: float) -> float:
    return 440.0 * (2.0 ** ((float(pitch) - 69.0) / 12.0))


def equal_power_pan(pan: float) -> Tuple[float, float]:
    """Map pan in [-1, +1] to equal-power (gain_l, gain_r)."""
    p = max(-1.0, min(1.0, float(pan)))
    angle = (p + 1.0) * (math.pi / 4.0)
    return math.cos(angle), math.sin(angle)


def _seeded_noise(n: int, seed: int) -> np.ndarray:
    rng = np.random.default_rng(seed & 0xFFFFFFFF)
    return rng.standard_normal(n).astype(np.float64)


def _bandpass(x: np.ndarray, low_hz: float, high_hz: float, order: int = 2) -> np.ndarray:
    nyq = 0.5 * SAMPLE_RATE
    lo = max(18.0, min(low_hz, nyq * 0.92)) / nyq
    hi = max(lo + 0.005, min(high_hz, nyq * 0.96)) / nyq
    sos = signal.butter(order, [lo, hi], btype="bandpass", output="sos")
    return signal.sosfilt(sos, x)


def _lowpass(x: np.ndarray, cutoff_hz: float, order: int = 2) -> np.ndarray:
    nyq = 0.5 * SAMPLE_RATE
    wn = max(20.0, min(cutoff_hz, nyq * 0.95)) / nyq
    sos = signal.butter(order, wn, btype="lowpass", output="sos")
    return signal.sosfilt(sos, x)


def _highpass(x: np.ndarray, cutoff_hz: float, order: int = 2) -> np.ndarray:
    nyq = 0.5 * SAMPLE_RATE
    wn = max(15.0, min(cutoff_hz, nyq * 0.92)) / nyq
    sos = signal.butter(order, wn, btype="highpass", output="sos")
    return signal.sosfilt(sos, x)


def _peaking_biquad(f0_hz: float, q: float, gain_db: float) -> np.ndarray:
    """Audio EQ Cookbook peaking biquad returned as single SOS row."""
    f0 = max(25.0, min(float(f0_hz), SAMPLE_RATE * 0.46))
    a = 10.0 ** (gain_db / 40.0)
    w0 = 2.0 * math.pi * f0 / SAMPLE_RATE
    alpha = math.sin(w0) / (2.0 * max(0.2, q))
    cos_w0 = math.cos(w0)
    b0 = 1.0 + alpha * a
    b1 = -2.0 * cos_w0
    b2 = 1.0 - alpha * a
    a0 = 1.0 + alpha / a
    a1 = -2.0 * cos_w0
    a2 = 1.0 - alpha / a
    return np.array([[b0 / a0, b1 / a0, b2 / a0, 1.0, a1 / a0, a2 / a0]], dtype=np.float64)


def _apply_body_formants(x: np.ndarray, peaks: Sequence[Tuple[float, float, float]]) -> np.ndarray:
    rows = [_peaking_biquad(f_hz, q, db) for f_hz, q, db in peaks if f_hz < SAMPLE_RATE * 0.46]
    if not rows:
        return x
    sos = np.vstack(rows)
    return signal.sosfilt(sos, x)


def _tube_saturate(x: np.ndarray, drive: float = 1.8, asym: float = 0.12) -> np.ndarray:
    """Warm asymmetric analog triode saturation with DC removal."""
    driven = drive * x
    sat = np.tanh(driven + asym * (driven * driven)) - math.tanh(asym * 0.25)
    return sat - float(np.mean(sat))


def _smooth_gate(n: int, attack_s: float, release_s: float, hold_s: float) -> np.ndarray:
    """Smooth raised-cosine attack and release gate preventing note-edge clicks."""
    env = np.ones(n, dtype=np.float64)
    n_att = max(8, min(n // 2, int(round(attack_s * SAMPLE_RATE))))
    env[:n_att] = 0.5 * (1.0 - np.cos(np.linspace(0.0, math.pi, n_att)))

    hold_idx = min(n, max(n_att, int(round(hold_s * SAMPLE_RATE))))
    n_rel = max(16, min(n - hold_idx, int(round(release_s * SAMPLE_RATE))))
    if hold_idx < n:
        rel_curve = np.zeros(n - hold_idx, dtype=np.float64)
        rel_curve[:n_rel] = 0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, n_rel)))
        env[hold_idx:] *= rel_curve
    else:
        tail = min(n, max(16, int(round(0.006 * SAMPLE_RATE))))
        env[-tail:] *= 0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, tail)))
    return env


def _synth_melodic_voice(inst: str, pitch: int, dur_s: float, vel_norm: float) -> Tuple[np.ndarray, np.ndarray]:
    """Synthesize a mature, grounded stereo dry note (left, right) at 48 kHz."""
    f0 = midi_to_hz(pitch)
    nyq_guard = SAMPLE_RATE * 0.44
    seed = (hash(inst) ^ (pitch * 7919) ^ int(round(dur_s * 1000) * 131)) & 0xFFFFFFFF

    if inst == "baritone_guitar":
        # Gritty desert-noir / heist baritone electric guitar: wound steel string + warm tube amp & 12" speaker cab.
        total_s = min(2.0, max(dur_s + 0.22, 0.40))
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        inharm = 0.00024
        vib = 0.0022 * np.clip((t - 0.14) / 0.18, 0.0, 1.0) * np.sin(2.0 * math.pi * 4.6 * t)

        raw = np.zeros(n, dtype=np.float64)
        phase_base = 2.0 * math.pi * np.cumsum(f0 * (1.0 + vib)) / SAMPLE_RATE
        for k in range(1, 17):
            fk = f0 * k * math.sqrt(1.0 + inharm * k * k)
            if fk >= min(nyq_guard, 5400.0):
                break
            # Bridge-middle pickup comb response for authentic twang & bite.
            pickup = abs(math.sin(math.pi * k * 0.21)) * 0.75 + 0.25
            ak = (1.0 / (k ** 0.88)) * pickup * (0.60 + 0.40 * vel_norm)
            dk = 1.65 + 0.62 * k
            raw += ak * np.sin(k * phase_base * math.sqrt(1.0 + inharm * k * k) + k * 0.31) * (
                0.68 * np.exp(-dk * t) + 0.32 * np.exp(-0.38 * dk * t)
            )

        # Heavy plectrum bite on wound string.
        pick_n = min(n, int(0.008 * SAMPLE_RATE))
        pick = _bandpass(_seeded_noise(pick_n, seed), 650.0, 3600.0) * np.exp(-np.linspace(0.0, 7.5, pick_n))
        raw[:pick_n] += 0.34 * vel_norm * pick

        # Tube preamp saturation -> 12" guitar speaker cabinet voicing (110 Hz - 4.2 kHz, strong 450-1850 Hz midrange bite).
        amp_sig = _tube_saturate(raw * (1.20 + 0.55 * vel_norm), drive=1.60, asym=0.14)
        cab_peaks = ((340.0, 1.5, 3.0), (820.0, 1.4, 2.8), (1780.0, 1.8, 4.6))
        cab_sig = _lowpass(_highpass(_apply_body_formants(amp_sig, cab_peaks), 115.0), 4200.0, order=3)

        # Subtle vintage bias-tremolo stereo movement.
        trem_l = 1.0 + 0.08 * np.sin(2.0 * math.pi * 3.8 * t)
        trem_r = 1.0 + 0.08 * np.sin(2.0 * math.pi * 3.8 * t + 1.1)
        gate = _smooth_gate(n, 0.0020, 0.14, dur_s + 0.06)
        return cab_sig * trem_l * gate * 0.36, cab_sig * trem_r * gate * 0.36

    if inst == "muted_guitar":
        # Tight palm-muted tactical rhythm guitar chug & dry funk/rock scratch.
        total_s = min(0.38, max(dur_s + 0.06, 0.15))
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        sig = np.zeros(n, dtype=np.float64)
        for k in range(1, 11):
            fk = f0 * k
            if fk >= 3800.0:
                break
            ak = (1.0 / (k ** 0.95)) * (0.6 + 0.4 * vel_norm)
            # Fast palm-damped string decay (upper partials die rapidly into tight woody thud).
            dk = 9.5 + 4.2 * k
            sig += ak * np.sin(2.0 * math.pi * fk * t + k * 0.2) * np.exp(-dk * t)

        chunk_n = min(n, int(0.011 * SAMPLE_RATE))
        palm_thump = _bandpass(_seeded_noise(chunk_n, seed), 130.0, 2400.0) * np.exp(-np.linspace(0.0, 7.0, chunk_n))
        sig[:chunk_n] += 0.36 * vel_norm * palm_thump

        sat = _lowpass(_tube_saturate(sig * 1.35, drive=1.65, asym=0.12), 3400.0, order=2)
        sat = _apply_body_formants(sat, ((165.0, 1.9, 4.0), (1350.0, 1.8, 3.2)))
        gate = _smooth_gate(n, 0.0012, 0.045, min(dur_s, 0.22))
        return sat * gate * 0.35, sat * gate * 0.35

    if inst == "steel_guitar":
        # Dark resonant dreadnought steel-string acoustic guitar (Breaking Bad / Badlands noir).
        total_s = min(1.85, max(dur_s + 0.24, 0.45))
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        inharm = 0.00020
        yl = np.zeros(n, dtype=np.float64)
        yr = np.zeros(n, dtype=np.float64)

        for det_c, pan_g in ((-2.2, -0.26), (2.2, 0.26)):
            fp = f0 * (2.0 ** (det_c / 1200.0))
            sig = np.zeros(n, dtype=np.float64)
            for k in range(1, 16):
                fk = fp * k * math.sqrt(1.0 + inharm * k * k)
                if fk >= min(nyq_guard, 7200.0):
                    break
                pick_pos = math.sin(math.pi * k * 0.21)
                ak = (1.0 / (k ** 1.05)) * pick_pos * (0.65 + 0.35 * vel_norm)
                fast_d = 2.1 + 0.88 * k
                sig += ak * np.sin(2.0 * math.pi * fk * t + k * 0.29) * (
                    0.70 * np.exp(-fast_d * t) + 0.30 * np.exp(-0.42 * fast_d * t)
                )
            gl, gr = equal_power_pan(pan_g)
            yl += sig * gl
            yr += sig * gr

        pick_n = min(n, int(0.007 * SAMPLE_RATE))
        pick = _bandpass(_seeded_noise(pick_n, seed), 750.0, 3900.0) * np.exp(-np.linspace(0.0, 8.0, pick_n))
        yl[:pick_n] += 0.22 * vel_norm * pick
        yr[:pick_n] += 0.20 * vel_norm * pick
        dreadnought = ((98.0, 2.0, 4.2), (198.0, 2.1, 3.6), (390.0, 2.0, 2.4), (1950.0, 1.8, 1.8))
        gate = _smooth_gate(n, 0.0016, 0.15, total_s - 0.15)
        return _apply_body_formants(yl, dreadnought) * gate * 0.35, _apply_body_formants(yr, dreadnought) * gate * 0.35

    if inst == "upright_bass":
        # Close-miked smoky jazz-noir upright double bass (Ocean's Eleven chesty wood + finger-pull growl).
        total_s = min(1.25, dur_s + 0.14)
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        inharm = 0.00022
        y = np.zeros(n, dtype=np.float64)
        for k in range(1, 10):
            fk = f0 * k * math.sqrt(1.0 + inharm * k * k)
            if fk >= 2600.0:
                break
            roll = 0.92 if k == 2 else (1.0 / (k ** 1.14))
            dk = 2.0 + 1.75 * (k - 1)
            y += roll * np.sin(2.0 * math.pi * fk * t + 0.15 * k) * np.exp(-dk * t)

        pull_n = min(n, int(0.018 * SAMPLE_RATE))
        pull = _bandpass(_seeded_noise(pull_n, seed), 90.0, 640.0) * np.exp(-np.linspace(0.0, 6.2, pull_n))
        y[:pull_n] += 0.28 * vel_norm * pull
        peaks = ((92.0, 1.8, 4.4), (188.0, 2.0, 3.2), (480.0, 1.9, 2.2))
        y = _apply_body_formants(y, peaks)
        y *= _smooth_gate(n, 0.0030, 0.085, dur_s)
        return y * 0.46, y * 0.46

    if inst == "gritty_bass":
        # Picked P-bass with rock-solid clean sub fundamental + warm tube-overdriven midrange snarl (C&C / Hades).
        total_s = min(1.10, dur_s + 0.08)
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE

        sub = np.sin(2.0 * math.pi * f0 * t) * np.exp(-1.5 * t)
        mid = np.zeros(n, dtype=np.float64)
        for k in range(2, 13):
            fk = f0 * k
            if fk >= 3200.0:
                break
            ak = (1.0 / (k ** 0.85)) * (0.65 + 0.35 * vel_norm)
            dk = 2.4 + 1.25 * (k - 1)
            mid += ak * np.sin(2.0 * math.pi * fk * t + 0.2 * k) * np.exp(-dk * t)

        pick_n = min(n, int(0.009 * SAMPLE_RATE))
        pick = _bandpass(_seeded_noise(pick_n, seed), 350.0, 2600.0) * np.exp(-np.linspace(0.0, 7.5, pick_n))
        mid[:pick_n] += 0.36 * vel_norm * pick

        mid_grit = _lowpass(_tube_saturate(mid * 1.45, drive=1.85, asym=0.15), 2400.0, order=2)
        y = 0.68 * sub + 0.52 * _apply_body_formants(mid_grit, ((140.0, 1.8, 3.0), (740.0, 1.7, 3.8)))
        y *= _smooth_gate(n, 0.0022, 0.060, dur_s)
        return y * 0.45, y * 0.45

    if inst in ("spiccato_strings", "dark_cello"):
        # Aggressive rosin bow-bite spiccato cellos/violas OR brooding sustained low cello section.
        is_spic = inst == "spiccato_strings"
        total_s = min(0.46, max(dur_s + 0.08, 0.18)) if is_spic else (dur_s + 0.16)
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE

        vib = (0.0 if is_spic else 0.0030) * np.clip((t - 0.16) / 0.20, 0.0, 1.0) * np.sin(2.0 * math.pi * 4.9 * t)
        yl = np.zeros(n, dtype=np.float64)
        yr = np.zeros(n, dtype=np.float64)

        for det_c, pan_s in ((-6.2, -0.36), (-1.5, -0.12), (2.1, 0.14), (6.4, 0.36)):
            fp = f0 * (2.0 ** (det_c / 1200.0))
            ph = 2.0 * math.pi * np.cumsum(fp * (1.0 + vib)) / SAMPLE_RATE
            sig = np.zeros(n, dtype=np.float64)
            for k in range(1, 15):
                if fp * k >= min(nyq_guard, 5200.0):
                    break
                ak = 1.0 / (k ** 1.06)
                env_k = np.exp(-(5.5 + 1.15 * k) * t) if is_spic else (1.0 - 0.35 * np.exp(-t / 0.06))
                sig += ak * np.sin(k * ph + 0.27 * k) * env_k
            gl, gr = equal_power_pan(pan_s)
            yl += sig * gl * 0.55
            yr += sig * gr * 0.55

        # Authentic rosin bow-hair friction bite on attack.
        bow_len = min(n, int((0.026 if is_spic else 0.055) * SAMPLE_RATE))
        rosin_l = _bandpass(_seeded_noise(bow_len, seed), max(180.0, f0 * 1.2), 2800.0)
        rosin_r = _bandpass(_seeded_noise(bow_len, seed + 29), max(180.0, f0 * 1.2), 2800.0)
        rosin_env = np.exp(-np.linspace(0.0, 5.2, bow_len)) * (0.28 if is_spic else 0.16) * vel_norm
        yl[:bow_len] += rosin_l * rosin_env
        yr[:bow_len] += rosin_r * rosin_env

        cello_body = ((128.0, 1.9, 4.2), (245.0, 2.0, 3.6), (560.0, 1.8, 2.5), (1450.0, 1.8, 1.6))
        att = 0.0055 if is_spic else 0.038
        rel = 0.070 if is_spic else 0.140
        gate = _smooth_gate(n, att, rel, min(dur_s, 0.26) if is_spic else dur_s)
        yl = _lowpass(_apply_body_formants(yl, cello_body), 4400.0) * gate * 0.32
        yr = _lowpass(_apply_body_formants(yr, cello_body), 4400.0) * gate * 0.32
        return yl, yr

    if inst in ("tactical_horns", "dark_brass"):
        # Authoritative dark cinematic French Horns & menacing low Trombone/Tuba War Brass.
        is_low = inst == "dark_brass"
        total_s = dur_s + 0.13
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        att_tau = 0.036 if not is_low else 0.028
        swell = (1.0 - np.exp(-t / att_tau)) * (0.64 + 0.36 * vel_norm)
        vib = 0.0024 * np.clip((t - 0.22) / 0.22, 0.0, 1.0) * np.sin(2.0 * math.pi * 4.4 * t)

        max_h = 13 if not is_low else 16
        roll_exp = 1.24 if not is_low else 1.02
        yl = np.zeros(n, dtype=np.float64)
        yr = np.zeros(n, dtype=np.float64)

        for det_c, pan_b in ((-6.0, -0.38), (0.0, 0.0), (6.0, 0.38)):
            fp = f0 * (2.0 ** (det_c / 1200.0))
            phase = 2.0 * math.pi * np.cumsum(fp * (1.0 + vib)) / SAMPLE_RATE
            sig = np.zeros(n, dtype=np.float64)
            for k in range(1, max_h + 1):
                if fp * k >= min(nyq_guard, 4600.0):
                    break
                bloom = swell ** (0.32 * max(0, k - 1))
                ak = 1.0 / (k ** roll_exp)
                sig += ak * bloom * np.sin(k * phase + 0.14 * k)
            gl, gr = equal_power_pan(pan_b)
            yl += sig * gl
            yr += sig * gr

        chiff_n = min(n, int(0.024 * SAMPLE_RATE))
        lip = _bandpass(_seeded_noise(chiff_n, seed), max(160.0, f0 * 0.8), 2100.0)
        lip *= np.exp(-np.linspace(0.0, 5.5, chiff_n)) * 0.16 * vel_norm
        yl[:chiff_n] += lip
        yr[:chiff_n] += lip

        bell = ((220.0, 1.8, 4.5), (520.0, 1.9, 3.2)) if is_low else ((380.0, 1.9, 4.2), (920.0, 2.0, 2.6))
        gate = _smooth_gate(n, 0.016, 0.10, dur_s)
        yl = _lowpass(_tube_saturate(_apply_body_formants(yl, bell), drive=1.25, asym=0.06), 3900.0) * gate * 0.27
        yr = _lowpass(_tube_saturate(_apply_body_formants(yr, bell), drive=1.25, asym=0.06), 3900.0) * gate * 0.27
        return yl, yr

    if inst == "rhodes_organ":
        # Smoky vintage Suitcase Rhodes / dark tonewheel noir keys (Ocean's Eleven heist chords).
        total_s = min(1.6, dur_s + 0.12)
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE

        # Warm electric piano tine + tonebar fundamental with soft hammer bark (rolled off above 2.9 kHz: zero toy chime!).
        mod_idx = 0.85 * vel_norm * np.exp(-9.5 * t)
        tine = np.sin(2.0 * math.pi * f0 * t + mod_idx * np.sin(2.0 * math.pi * (2.0 * f0) * t)) * np.exp(-1.9 * t)
        warm_sub = 0.35 * np.sin(2.0 * math.pi * (0.5 * f0) * t) * np.exp(-1.6 * t)
        fifth_bar = 0.22 * np.sin(2.0 * math.pi * (1.498 * f0) * t) * np.exp(-2.8 * t)
        core = _lowpass(_tube_saturate(tine + warm_sub + fifth_bar, drive=1.35, asym=0.10), 2900.0)

        # Classic stereo suitcase autopan tremolo.
        pan_l = 0.78 + 0.22 * np.sin(2.0 * math.pi * 4.2 * t)
        pan_r = 0.78 - 0.22 * np.sin(2.0 * math.pi * 4.2 * t)
        gate = _smooth_gate(n, 0.004, 0.09, dur_s)
        return core * pan_l * gate * 0.26, core * pan_r * gate * 0.26

    if inst == "dark_marimba":
        # Low-register dark rosewood bass-marimba strictly as a subtle, sophisticated wooden percussion bed (<2.3 kHz).
        capped_pitch = min(64, max(36, pitch))
        fm = midi_to_hz(capped_pitch)
        total_s = min(0.85, max(dur_s + 0.14, 0.30))
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE

        ratios = (1.0, 2.0, 3.988)
        amps = (1.0, 0.20, 0.28 * vel_norm)
        decays = (3.4 + 0.03 * capped_pitch, 5.8, 15.5)
        y = np.zeros(n, dtype=np.float64)
        for r, a, d in zip(ratios, amps, decays):
            fk = fm * r
            if fk < 2300.0:
                y += a * np.sin(2.0 * math.pi * fk * t) * np.exp(-d * t)

        strike_n = min(n, int(0.012 * SAMPLE_RATE))
        thud = _bandpass(_seeded_noise(strike_n, seed), 140.0, 1350.0) * np.exp(-np.linspace(0.0, 7.5, strike_n))
        y[:strike_n] += 0.22 * vel_norm * thud
        y = _lowpass(y, 2250.0) * _smooth_gate(n, 0.0022, 0.10, total_s - 0.10)
        gl, gr = equal_power_pan(max(-0.22, min(0.22, (capped_pitch - 50) * 0.012)))
        return y * gl * 0.34, y * gr * 0.34

    if inst == "timpani":
        total_s = min(1.6, max(dur_s + 0.45, 0.65))
        n = max(64, int(round(total_s * SAMPLE_RATE)))
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        f_bend = f0 * (1.0 + 0.07 * np.exp(-t / 0.028))
        ph = 2.0 * math.pi * np.cumsum(f_bend) / SAMPLE_RATE
        y = (
            1.0 * np.sin(ph) * np.exp(-2.2 * t)
            + 0.48 * np.sin(1.504 * ph) * np.exp(-3.4 * t)
            + 0.24 * np.sin(1.98 * ph) * np.exp(-5.0 * t)
        )
        thud = _lowpass(_seeded_noise(min(n, int(0.025 * SAMPLE_RATE)), seed), 420.0)
        y[: len(thud)] += 0.35 * thud * np.exp(-np.linspace(0.0, 6.0, len(thud)))
        y *= _smooth_gate(n, 0.002, 0.20, total_s - 0.20)
        return y * 0.48, y * 0.48

    return _synth_melodic_voice("baritone_guitar", pitch, dur_s, vel_norm)


def _synth_drum_voice(pitch: int, vel_norm: float) -> Tuple[np.ndarray, np.ndarray]:
    """Synthesize grounded adult studio breakbeat drums, dry percussion, and heavy cinematic war taiko."""
    seed = (0x5A17C3 ^ (pitch * 4099) ^ int(round(vel_norm * 100) * 97)) & 0xFFFFFFFF

    # Heavy Studio Kick Drum (35, 36)
    if pitch in (35, 36):
        n = int(0.36 * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        freq = 44.0 + 108.0 * np.exp(-t / 0.020)
        ph = 2.0 * math.pi * np.cumsum(freq) / SAMPLE_RATE
        body = np.sin(ph) * np.exp(-8.2 * t) + 0.36 * np.sin(2.0 * ph) * np.exp(-17.0 * t)
        click_n = int(0.011 * SAMPLE_RATE)
        beater = _bandpass(_seeded_noise(click_n, seed), 280.0, 2600.0) * np.exp(-np.linspace(0.0, 7.2, click_n))
        body[:click_n] += 0.30 * vel_norm * beater
        body = _tube_saturate(body, drive=1.22, asym=0.05) * _smooth_gate(n, 0.0008, 0.06, 0.30)
        return body * 0.64, body * 0.64

    # Dry Studio Cross-Stick Rimshot (37)
    if pitch == 37:
        n = int(0.13 * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        wood = (
            0.78 * np.sin(2.0 * math.pi * 410.0 * t) * np.exp(-44.0 * t)
            + 0.85 * np.sin(2.0 * math.pi * 865.0 * t) * np.exp(-56.0 * t)
            + 0.50 * np.sin(2.0 * math.pi * 1680.0 * t) * np.exp(-75.0 * t)
        )
        snap = _bandpass(_seeded_noise(n, seed), 750.0, 4400.0) * np.exp(-68.0 * t)
        y = (wood + 0.48 * snap) * _smooth_gate(n, 0.0005, 0.03, 0.10)
        gl, gr = equal_power_pan(-0.12)
        return y * gl * 0.46, y * gr * 0.46

    # Cracky Breakbeat Studio Snare (38) & Tight Ghost/Brush Groove Snare (40)
    if pitch in (38, 40):
        is_ghost = pitch == 40
        dur = 0.25 if not is_ghost else 0.22
        n = int(dur * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        shell = (
            0.82 * np.sin(2.0 * math.pi * (174.0 + 42.0 * np.exp(-t / 0.011)) * t) * np.exp(-21.0 * t)
            + 0.46 * np.sin(2.0 * math.pi * 312.0 * t) * np.exp(-32.0 * t)
        )
        wires_l = _bandpass(_seeded_noise(n, seed), 950.0, 7800.0)
        wires_r = _bandpass(_seeded_noise(n, seed + 17), 950.0, 7800.0)
        w_env = (1.0 - np.exp(-t / (0.004 if is_ghost else 0.0010))) * np.exp(-(19.0 if is_ghost else 17.5) * t)
        shell_w = 0.42 if is_ghost else 0.78
        wire_w = 0.34 if is_ghost else 0.58
        gate = _smooth_gate(n, 0.0007, 0.045, dur - 0.045)
        yl = _tube_saturate(shell_w * shell + wire_w * wires_l * w_env, drive=1.25, asym=0.05) * gate * 0.50
        yr = _tube_saturate(shell_w * shell + wire_w * wires_r * w_env, drive=1.25, asym=0.05) * gate * 0.50
        return yl, yr

    # Deep Studio & War Toms (41, 43, 45, 47, 48, 50)
    if pitch in (41, 43, 45, 47, 48, 50):
        tom_f = {41: 70.0, 43: 88.0, 45: 108.0, 47: 128.0, 48: 148.0, 50: 172.0}[pitch]
        tom_pan = {41: 0.28, 43: 0.20, 45: 0.08, 47: -0.06, 48: -0.18, 50: -0.28}[pitch]
        n = int(0.38 * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        f_inst = tom_f * (1.0 + 0.26 * np.exp(-t / 0.019))
        ph = 2.0 * math.pi * np.cumsum(f_inst) / SAMPLE_RATE
        head = (
            1.0 * np.sin(ph) * np.exp(-8.0 * t)
            + 0.40 * np.sin(1.59 * ph) * np.exp(-14.5 * t)
            + 0.18 * np.sin(2.14 * ph) * np.exp(-23.0 * t)
        )
        stick = _bandpass(_seeded_noise(int(0.013 * SAMPLE_RATE), seed), 320.0, 3100.0)
        head[: len(stick)] += 0.32 * stick * np.exp(-np.linspace(0.0, 7.0, len(stick)))
        head *= _smooth_gate(n, 0.0008, 0.06, 0.32)
        gl, gr = equal_power_pan(tom_pan)
        return head * gl * 0.52, head * gr * 0.52

    # Subterranean O-Daiko War Taiko (85) & Heavy Iron/Hardwood Bachi Rim Strike (86)
    if pitch == 85:
        n = int(0.70 * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        f_sub = 40.0 + 46.0 * np.exp(-t / 0.032)
        ph = 2.0 * math.pi * np.cumsum(f_sub) / SAMPLE_RATE
        barrel = (
            1.08 * np.sin(ph) * np.exp(-4.0 * t)
            + 0.64 * np.sin(1.58 * ph + 0.2) * np.exp(-6.2 * t)
            + 0.36 * np.sin(2.13 * ph + 0.5) * np.exp(-10.0 * t)
        )
        crack_n = int(0.022 * SAMPLE_RATE)
        crack_l = _bandpass(_seeded_noise(crack_n, seed), 220.0, 3400.0) * np.exp(-np.linspace(0.0, 6.2, crack_n))
        crack_r = _bandpass(_seeded_noise(crack_n, seed + 31), 220.0, 3400.0) * np.exp(-np.linspace(0.0, 6.2, crack_n))
        gate = _smooth_gate(n, 0.0010, 0.12, 0.58)
        yl = barrel.copy()
        yr = barrel.copy()
        yl[:crack_n] += 0.48 * vel_norm * crack_l
        yr[:crack_n] += 0.48 * vel_norm * crack_r
        return yl * gate * 0.62, yr * gate * 0.62

    if pitch == 86:
        # Gritty dark hardwood/iron rim clack (industrial tactical snap, zero tinkly bell!).
        n = int(0.12 * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        rim = (
            0.80 * np.sin(2.0 * math.pi * 690.0 * t) * np.exp(-45.0 * t)
            + 0.90 * np.sin(2.0 * math.pi * 1580.0 * t) * np.exp(-56.0 * t)
            + 0.65 * np.sin(2.0 * math.pi * 2940.0 * t) * np.exp(-72.0 * t)
        )
        rim += 0.70 * _bandpass(_seeded_noise(n, seed), 1400.0, 6800.0) * np.exp(-68.0 * t)
        rim *= _smooth_gate(n, 0.0005, 0.025, 0.095)
        gl, gr = equal_power_pan(0.22)
        return rim * gl * 0.46, rim * gr * 0.46

    # Smoky Dark Bronze Hi-Hats & Ride/Crash Cymbals (42, 44, 46, 49, 51)
    if pitch in (42, 44, 46, 49, 51):
        dur_map = {42: 0.085, 44: 0.10, 46: 0.30, 49: 1.10, 51: 0.46}
        dec_map = {42: 48.0, 44: 40.0, 46: 12.5, 49: 3.4, 51: 8.2}
        dur = dur_map[pitch]
        n = int(dur * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        metal = np.zeros(n, dtype=np.float64)
        for mf in (293.0, 431.0, 647.0, 991.0, 1489.0, 2237.0):
            metal += np.sign(np.sin(2.0 * math.pi * mf * t))
        metal = _bandpass(metal * 0.14, 2400.0 if pitch != 49 else 1600.0, 9600.0)
        air_l = _bandpass(_seeded_noise(n, seed), 3600.0 if pitch != 49 else 2200.0, 10800.0)
        air_r = _bandpass(_seeded_noise(n, seed + 23), 3600.0 if pitch != 49 else 2200.0, 10800.0)
        env = np.exp(-dec_map[pitch] * t) * _smooth_gate(n, 0.0008, min(0.12, dur * 0.3), dur * 0.7)
        gain = 0.23 if pitch in (42, 44) else (0.28 if pitch in (46, 51) else 0.32)
        gl, gr = equal_power_pan(-0.18 if pitch in (42, 44, 46) else 0.22)
        return (0.42 * metal + 0.58 * air_l) * env * gl * gain, (0.42 * metal + 0.58 * air_r) * env * gr * gain

    # Dry Hand Percussion: Low/Mute/Open Congas & Bongos (60..64)
    if pitch in (60, 61, 62, 63, 64):
        cfg = {
            60: (340.0, 24.0, -0.22, 0.16),
            61: (245.0, 18.0, -0.14, 0.20),
            62: (230.0, 36.0, 0.18, 0.13),
            63: (192.0, 13.5, 0.22, 0.26),
            64: (144.0, 11.0, 0.12, 0.30),
        }
        f_base, dec, p_pos, dur = cfg[pitch]
        n = int(dur * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        f_inst = f_base * (1.0 + 0.16 * np.exp(-t / 0.010))
        ph = 2.0 * math.pi * np.cumsum(f_inst) / SAMPLE_RATE
        skin = np.sin(ph) * np.exp(-dec * t) + 0.32 * np.sin(1.59 * ph) * np.exp(-1.7 * dec * t)
        slap_n = min(n, int(0.010 * SAMPLE_RATE))
        slap = _bandpass(_seeded_noise(slap_n, seed), 420.0, 3200.0) * np.exp(-np.linspace(0.0, 7.0, slap_n))
        skin[:slap_n] += 0.32 * slap
        skin *= _smooth_gate(n, 0.0006, 0.035, dur - 0.035)
        gl, gr = equal_power_pan(p_pos)
        return skin * gl * 0.42, skin * gr * 0.42

    # Dry Studio Shaker & Dark Tambourine (54, 70, 82)
    if pitch in (54, 70, 82):
        is_tamb = pitch == 54
        dur = 0.16 if is_tamb else 0.10
        n = int(dur * SAMPLE_RATE)
        t = np.arange(n, dtype=np.float64) / SAMPLE_RATE
        nl = _bandpass(_seeded_noise(n, seed), 2600.0, 10200.0)
        nr = _bandpass(_seeded_noise(n, seed + 41), 2600.0, 10200.0)
        env = np.sin(np.pi * np.clip(t / 0.070, 0.0, 1.0)) ** 1.4 * np.exp(-16.0 * t)
        nl *= env
        nr *= env
        gate = _smooth_gate(n, 0.001, 0.025, dur - 0.025)
        gl, gr = equal_power_pan(0.22 if is_tamb else -0.18)
        gain = 0.22 if is_tamb else 0.20
        return nl * gate * gl * gain, nr * gate * gr * gain

    return _synth_drum_voice(82, vel_norm)


def build_studio_reverb_ir(preset: str = "backyard_studio") -> Tuple[np.ndarray, np.ndarray]:
    """Build a dark, controlled decorrelated stereo studio / desert-canyon / volcanic-cavern IR."""
    cfg = {
        "backyard_studio": (0.62, 6.8, 3600.0, ((0.012, 0.25, -0.35), (0.021, 0.19, 0.36), (0.031, 0.14, -0.22))),
        "grand_canyon": (1.35, 3.3, 3200.0, ((0.026, 0.28, -0.45), (0.052, 0.22, 0.46), (0.094, 0.16, -0.34))),
        "volcano_cavern": (1.18, 3.8, 2600.0, ((0.018, 0.30, -0.42), (0.038, 0.23, 0.40), (0.070, 0.16, -0.28))),
        "concert_hall": (1.15, 3.8, 3500.0, ((0.016, 0.28, -0.38), (0.030, 0.22, 0.40), (0.054, 0.15, -0.25))),
    }
    dur_s, decay_rate, lp_hz, early_taps = cfg.get(preset, cfg["backyard_studio"])
    n = int(round(dur_s * SAMPLE_RATE))
    t = np.arange(n, dtype=np.float64) / SAMPLE_RATE

    tail_env = (1.0 - np.exp(-t / 0.018)) * np.exp(-decay_rate * t)
    nl = _lowpass(_highpass(_seeded_noise(n, 0xA11CE01), 120.0), lp_hz) * tail_env * 0.026
    nr = _lowpass(_highpass(_seeded_noise(n, 0xB22DF02), 120.0), lp_hz) * tail_env * 0.026

    for delay_s, gain, pan_p in early_taps:
        idx = int(round(delay_s * SAMPLE_RATE))
        if 0 < idx < n:
            gl, gr = equal_power_pan(pan_p)
            nl[idx] += gain * gl
            nr[idx] += gain * gr

    fade = min(n // 4, int(0.08 * SAMPLE_RATE))
    win = 0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, fade)))
    nl[-fade:] *= win
    nr[-fade:] *= win
    return nl, nr


def _add_note_into_buffer(
    buf_l: np.ndarray,
    buf_r: np.ndarray,
    start_idx: int,
    note_l: np.ndarray,
    note_r: np.ndarray,
    loop: bool,
) -> None:
    """Mix a stereo note into the track buffer; wraps circularly modulo N when loop=True."""
    total_n = len(buf_l)
    m = len(note_l)
    if m == 0 or total_n == 0:
        return
    if loop:
        s0 = start_idx % total_n
        rem = m
        src = 0
        cur = s0
        while rem > 0:
            chunk = min(rem, total_n - cur)
            buf_l[cur : cur + chunk] += note_l[src : src + chunk]
            buf_r[cur : cur + chunk] += note_r[src : src + chunk]
            src += chunk
            rem -= chunk
            cur = 0
    else:
        if start_idx >= total_n:
            return
        s0 = max(0, start_idx)
        chunk = min(m, total_n - s0)
        if chunk > 0:
            buf_l[s0 : s0 + chunk] += note_l[:chunk]
            buf_r[s0 : s0 + chunk] += note_r[:chunk]


def measure_integrated_lufs(stereo: np.ndarray) -> float:
    """Measure ITU-R BS.1770-4 integrated loudness (LUFS) for a 48 kHz stereo signal."""
    sos_k = np.array(
        [
            [1.53512485958697, -2.69169618940638, 1.19839281085285, 1.0, -1.69065929318241, 0.73248077421585],
            [1.0, -2.0, 1.0, 1.0, -1.99004745483398, 0.99007225036621],
        ],
        dtype=np.float64,
    )
    kl = signal.sosfilt(sos_k, stereo[:, 0])
    kr = signal.sosfilt(sos_k, stereo[:, 1])
    power_inst = kl * kl + kr * kr

    blk = int(0.400 * SAMPLE_RATE)
    step = int(0.100 * SAMPLE_RATE)
    if len(power_inst) < blk:
        mean_p = float(np.mean(power_inst))
        return -70.0 if mean_p <= 1e-12 else (-0.691 + 10.0 * math.log10(mean_p))

    csum = np.concatenate(([0.0], np.cumsum(power_inst)))
    starts = np.arange(0, len(power_inst) - blk + 1, step)
    blk_powers = (csum[starts + blk] - csum[starts]) / float(blk)
    blk_lufs = -0.691 + 10.0 * np.log10(np.maximum(blk_powers, 1e-14))

    abs_mask = blk_lufs > -70.0
    if not np.any(abs_mask):
        return -70.0
    rel_thresh = -0.691 + 10.0 * math.log10(float(np.mean(blk_powers[abs_mask]))) - 10.0
    gated = blk_powers[abs_mask & (blk_lufs > rel_thresh)]
    if len(gated) == 0:
        gated = blk_powers[abs_mask]
    return -0.691 + 10.0 * math.log10(max(1e-14, float(np.mean(gated))))


def master_stereo_track(
    left: np.ndarray,
    right: np.ndarray,
    target_lufs: float = -16.0,
    ceiling_dbfs: float = -1.0,
    loop: bool = True,
) -> np.ndarray:
    """Apply zero-phase circular DC/sub cleanup, analog warmth shelf, LUFS normalization, and limiting."""
    n = len(left)
    if loop:
        freqs = np.fft.rfftfreq(n, d=1.0 / SAMPLE_RATE)
        hp = (freqs ** 2) / (freqs ** 2 + 24.0 ** 2)
        hp[0] = 0.0
        # Subtle console low-mid punch around 95 Hz + smooth high-end roll above 13 kHz (warm studio tape feel).
        punch = 1.0 + 0.08 * np.exp(-(((freqs - 95.0) / 60.0) ** 2))
        smooth_top = 1.0 / (1.0 + (freqs / 14500.0) ** 4)
        H = hp * punch * smooth_top
        l_eq = np.fft.irfft(np.fft.rfft(left, n=n) * H, n=n)
        r_eq = np.fft.irfft(np.fft.rfft(right, n=n) * H, n=n)
    else:
        l_eq = _highpass(left, 24.0)
        r_eq = _highpass(right, 24.0)

    stereo = np.column_stack((l_eq, r_eq))
    cur_lufs = measure_integrated_lufs(stereo)
    gain = 10.0 ** ((target_lufs - cur_lufs) / 20.0)
    stereo *= gain

    ceiling = 10.0 ** (ceiling_dbfs / 20.0)
    knee = 0.72 * ceiling

    peak_inst = np.max(np.abs(stereo), axis=1)
    win_len = max(33, int(0.004 * SAMPLE_RATE) | 1)
    kernel = np.hanning(win_len)
    kernel /= np.sum(kernel)
    if loop:
        pad = win_len // 2
        padded = np.concatenate((peak_inst[-pad:], peak_inst, peak_inst[:pad]))
        env = np.convolve(padded, kernel, mode="valid")[:n]
    else:
        env = np.convolve(peak_inst, kernel, mode="same")
    env = np.maximum(env, peak_inst)

    over = env > knee
    if np.any(over):
        span = ceiling - knee
        compressed = knee + span * np.tanh((env[over] - knee) / max(1e-6, span))
        scale = np.ones(n, dtype=np.float64)
        scale[over] = compressed / np.maximum(env[over], 1e-9)
        stereo[:, 0] *= scale
        stereo[:, 1] *= scale

        post_lufs = measure_integrated_lufs(stereo)
        makeup_db = min(1.2, max(0.0, target_lufs - post_lufs))
        if makeup_db > 0.15:
            max_now = float(np.max(np.abs(stereo)))
            safe_gain = min(10.0 ** (makeup_db / 20.0), (ceiling * 0.998) / max(max_now, 1e-9))
            stereo *= safe_gain

    return np.clip(stereo, -ceiling, ceiling)


def render_score_to_stereo(
    notes: Sequence[NoteEvent],
    bpm: float,
    total_beats: float,
    loop: bool = True,
    reverb_preset: str = "backyard_studio",
    reverb_wet: float = 0.17,
    target_lufs: float = -16.0,
    tail_seconds: float = 1.8,
) -> np.ndarray:
    """Render a sequence of NoteEvents to mastered 48 kHz stereo float64 PCM in [-1, 1]."""
    sec_per_beat = 60.0 / float(bpm)
    base_seconds = total_beats * sec_per_beat
    if loop:
        total_samples = max(256, int(round(base_seconds * SAMPLE_RATE)))
    else:
        total_samples = max(256, int(round((base_seconds + tail_seconds) * SAMPLE_RATE)))

    dry_l = np.zeros(total_samples, dtype=np.float64)
    dry_r = np.zeros(total_samples, dtype=np.float64)

    cache: Dict[Tuple[str, int, int, int], Tuple[np.ndarray, np.ndarray]] = {}

    for idx, ev in enumerate(notes):
        vel_clamped = max(1, min(127, int(ev.velocity)))
        vel_bucket = max(1, min(16, int(round(vel_clamped / 8.0))))
        vel_norm = vel_clamped / 127.0
        dur_s = max(0.04, ev.duration * sec_per_beat)
        dur_key = int(round(dur_s * 200.0))

        is_drum = ev.instrument == "drums" or ev.channel == 9
        key = ("drums" if is_drum else ev.instrument, int(ev.pitch), 0 if is_drum else dur_key, vel_bucket)
        if key not in cache:
            if is_drum:
                cache[key] = _synth_drum_voice(int(ev.pitch), vel_bucket / 16.0)
            else:
                cache[key] = _synth_melodic_voice(ev.instrument, int(ev.pitch), dur_key / 200.0, vel_bucket / 16.0)

        base_l, base_r = cache[key]
        fine = vel_norm / max(0.0625, vel_bucket / 16.0)
        if abs(ev.pan) > 1e-4:
            pl, pr = equal_power_pan(ev.pan)
            mono_mid = 0.5 * (base_l + base_r)
            side = 0.5 * (base_l - base_r)
            nl = (mono_mid * pl * 1.4142 + side * 0.6) * fine
            nr = (mono_mid * pr * 1.4142 - side * 0.6) * fine
        else:
            nl = base_l * fine
            nr = base_r * fine

        jitter = 0
        if (ev.beat % 1.0) > 0.05 and loop:
            jitter = ((idx * 1103515245 + 12345) & 0x7F) - 64
        start_sample = int(round(ev.beat * sec_per_beat * SAMPLE_RATE)) + jitter
        _add_note_into_buffer(dry_l, dry_r, start_sample, nl, nr, loop=loop)

    ir_l, ir_r = build_studio_reverb_ir(reverb_preset)
    if loop:
        if len(ir_l) > total_samples:
            ir_l = ir_l[:total_samples]
            ir_r = ir_r[:total_samples]
        wet_l = np.fft.irfft(np.fft.rfft(dry_l, n=total_samples) * np.fft.rfft(ir_l, n=total_samples), n=total_samples)
        wet_r = np.fft.irfft(np.fft.rfft(dry_r, n=total_samples) * np.fft.rfft(ir_r, n=total_samples), n=total_samples)
    else:
        wet_l = signal.fftconvolve(dry_l, ir_l, mode="full")[:total_samples]
        wet_r = signal.fftconvolve(dry_r, ir_r, mode="full")[:total_samples]

    mix_l = (1.0 - reverb_wet * 0.35) * dry_l + reverb_wet * wet_l
    mix_r = (1.0 - reverb_wet * 0.35) * dry_r + reverb_wet * wet_r

    if not loop:
        fade_out = min(total_samples // 5, int(0.45 * SAMPLE_RATE))
        win = 0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, fade_out)))
        mix_l[-fade_out:] *= win
        mix_r[-fade_out:] *= win

    return master_stereo_track(mix_l, mix_r, target_lufs=target_lufs, ceiling_dbfs=-1.0, loop=loop)


def write_stereo_wav16(path: str, stereo: np.ndarray, sample_rate: int = SAMPLE_RATE) -> None:
    """Write a float64 stereo [-1, 1] array to 48 kHz 16-bit PCM WAV with deterministic TPDF dither."""
    rng = np.random.default_rng(0x431A0D10)
    dither = (rng.random(stereo.shape) - rng.random(stereo.shape)) * (0.5 / 32767.0)
    scaled = np.clip(np.round((stereo + dither) * 32767.0), -32767, 32767).astype("<i2")
    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sample_rate)
        wf.writeframes(scaled.tobytes())
