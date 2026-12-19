"""48 kHz studio DSP, physical modeling primitives, and loudness mastering for Steam v1 audio (#432)."""
from __future__ import annotations

import hashlib
import math
import os
import struct
import wave
from typing import Iterable, Sequence

import numpy as np
from scipy import signal

SAMPLE_RATE = 48000
TWO_PI = 2.0 * math.pi


def rng_for(tag: str) -> np.random.Generator:
    """Deterministic per-cue PRNG seeded from SHA-256 of the cue identifier."""
    digest = hashlib.sha256(tag.encode("utf-8")).digest()
    seed = int.from_bytes(digest[:8], "little")
    return np.random.default_rng(seed)


def db_to_lin(db: float) -> float:
    return float(10.0 ** (db / 20.0))


def lin_to_db(lin: float, floor_db: float = -120.0) -> float:
    if lin <= 0.0:
        return floor_db
    return max(floor_db, 20.0 * math.log10(lin))


def time_grid(duration_sec: float, sr: int = SAMPLE_RATE) -> np.ndarray:
    n = max(1, int(round(duration_sec * sr)))
    return np.arange(n, dtype=np.float64) / float(sr)


def adsr_exp(
    n_samples: int,
    attack_sec: float,
    decay_tau_sec: float,
    sr: int = SAMPLE_RATE,
    hold_sec: float = 0.0,
) -> np.ndarray:
    """Fast linear/raised-cosine attack, optional hold, and natural exponential decay."""
    t = np.arange(n_samples, dtype=np.float64) / float(sr)
    env = np.ones(n_samples, dtype=np.float64)
    if attack_sec > 1e-6:
        atk_mask = t < attack_sec
        u = np.clip(t[atk_mask] / attack_sec, 0.0, 1.0)
        env[atk_mask] = 0.5 - 0.5 * np.cos(math.pi * u)
    t_post = np.maximum(0.0, t - attack_sec - hold_sec)
    dec_mask = t >= (attack_sec + hold_sec)
    tau = max(1e-5, decay_tau_sec)
    env[dec_mask] *= np.exp(-t_post[dec_mask] / tau)
    return env


def pink_noise(rng: np.random.Generator, n_samples: int) -> np.ndarray:
    """1/f pink noise via spectral shaping of white Gaussian noise."""
    if n_samples <= 1:
        return np.zeros(max(1, n_samples), dtype=np.float64)
    white = rng.standard_normal(n_samples)
    spec = np.fft.rfft(white)
    freqs = np.fft.rfftfreq(n_samples, d=1.0 / SAMPLE_RATE)
    scale = np.ones_like(freqs)
    nz = freqs > 0.0
    scale[nz] = 1.0 / np.sqrt(np.maximum(freqs[nz], 20.0))
    pink = np.fft.irfft(spec * scale, n=n_samples)
    std = float(np.std(pink))
    return pink / max(std, 1e-9)


def butter_hp(x: np.ndarray, cutoff_hz: float, order: int = 2, sr: int = SAMPLE_RATE) -> np.ndarray:
    nyq = 0.5 * sr
    w = min(max(cutoff_hz / nyq, 1e-4), 0.99)
    sos = signal.butter(order, w, btype="highpass", output="sos")
    return signal.sosfilt(sos, x)


def butter_lp(x: np.ndarray, cutoff_hz: float, order: int = 2, sr: int = SAMPLE_RATE) -> np.ndarray:
    nyq = 0.5 * sr
    w = min(max(cutoff_hz / nyq, 1e-4), 0.99)
    sos = signal.butter(order, w, btype="lowpass", output="sos")
    return signal.sosfilt(sos, x)


def butter_bp(
    x: np.ndarray, low_hz: float, high_hz: float, order: int = 2, sr: int = SAMPLE_RATE
) -> np.ndarray:
    nyq = 0.5 * sr
    lo = min(max(low_hz / nyq, 1e-4), 0.98)
    hi = min(max(high_hz / nyq, lo + 1e-3), 0.995)
    sos = signal.butter(order, [lo, hi], btype="bandpass", output="sos")
    return signal.sosfilt(sos, x)


def biquad_peaking(
    x: np.ndarray, freq_hz: float, q: float, gain_db: float, sr: int = SAMPLE_RATE
) -> np.ndarray:
    """RBJ Audio EQ Cookbook peaking equalizer."""
    if abs(gain_db) < 1e-4:
        return x
    a = 10.0 ** (gain_db / 40.0)
    w0 = TWO_PI * min(max(freq_hz, 15.0), 0.48 * sr) / float(sr)
    alpha = math.sin(w0) / (2.0 * max(q, 0.1))
    cos_w0 = math.cos(w0)
    b0 = 1.0 + alpha * a
    b1 = -2.0 * cos_w0
    b2 = 1.0 - alpha * a
    a0 = 1.0 + alpha / a
    a1 = -2.0 * cos_w0
    a2 = 1.0 - alpha / a
    sos = np.array([[b0 / a0, b1 / a0, b2 / a0, 1.0, a1 / a0, a2 / a0]], dtype=np.float64)
    return signal.sosfilt(sos, x)


def biquad_low_shelf(
    x: np.ndarray, freq_hz: float, gain_db: float, slope: float = 0.9, sr: int = SAMPLE_RATE
) -> np.ndarray:
    if abs(gain_db) < 1e-4:
        return x
    a = 10.0 ** (gain_db / 40.0)
    w0 = TWO_PI * min(max(freq_hz, 15.0), 0.45 * sr) / float(sr)
    cos_w0 = math.cos(w0)
    sin_w0 = math.sin(w0)
    alpha = (sin_w0 / 2.0) * math.sqrt(max(0.05, (a + 1.0 / a) * (1.0 / max(slope, 0.1) - 1.0) + 2.0))
    two_sqrt_a_alpha = 2.0 * math.sqrt(a) * alpha
    b0 = a * ((a + 1.0) - (a - 1.0) * cos_w0 + two_sqrt_a_alpha)
    b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * cos_w0)
    b2 = a * ((a + 1.0) - (a - 1.0) * cos_w0 - two_sqrt_a_alpha)
    a0 = (a + 1.0) + (a - 1.0) * cos_w0 + two_sqrt_a_alpha
    a1 = -2.0 * ((a - 1.0) + (a + 1.0) * cos_w0)
    a2 = (a + 1.0) + (a - 1.0) * cos_w0 - two_sqrt_a_alpha
    sos = np.array([[b0 / a0, b1 / a0, b2 / a0, 1.0, a1 / a0, a2 / a0]], dtype=np.float64)
    return signal.sosfilt(sos, x)


def modal_bank(
    exciter: np.ndarray,
    freqs_hz: Sequence[float],
    decays_sec: Sequence[float],
    amps: Sequence[float],
    sr: int = SAMPLE_RATE,
) -> np.ndarray:
    """Damped 2nd-order modal resonator bank for physical wood, metal, stone, glass, and water droplets."""
    out = np.zeros_like(exciter, dtype=np.float64)
    for f_hz, tau, amp in zip(freqs_hz, decays_sec, amps):
        if f_hz <= 10.0 or f_hz >= 0.48 * sr or amp == 0.0:
            continue
        r = math.exp(-1.0 / max(1.0, tau * sr))
        w = TWO_PI * f_hz / float(sr)
        b = np.array([amp * (1.0 - r) * math.sin(w)], dtype=np.float64)
        a = np.array([1.0, -2.0 * r * math.cos(w), r * r], dtype=np.float64)
        out += signal.lfilter(b, a, exciter)
    return out


def chirp_osc(
    t: np.ndarray,
    f_start: float,
    f_end: float,
    curve: float = 1.0,
    harmonics: Sequence[tuple[float, float]] = ((1.0, 1.0),),
    phase0: float = 0.0,
) -> np.ndarray:
    """Phase-continuous frequency-swept harmonic oscillator."""
    if len(t) == 0:
        return np.zeros(0, dtype=np.float64)
    dur = max(float(t[-1]) if len(t) > 1 else 1.0 / SAMPLE_RATE, 1e-6)
    u = np.clip(t / dur, 0.0, 1.0) ** curve
    freq = f_start + (f_end - f_start) * u
    phase = phase0 + np.cumsum(TWO_PI * freq / float(SAMPLE_RATE))
    out = np.zeros_like(t, dtype=np.float64)
    for mult, gain in harmonics:
        mask = (freq * mult) < (0.47 * SAMPLE_RATE)
        out[mask] += gain * np.sin(phase[mask] * mult)
    return out


def combat_rebreather_filter(x: np.ndarray, sr: int = SAMPLE_RATE) -> np.ndarray:
    """Subtle, grounded frogman / combat-diver dry-suit mask & regulator chest tint (zero cartoon gargle)."""
    chest = biquad_low_shelf(x, 185.0, 2.4, sr=sr)
    mask_eq = biquad_peaking(chest, 520.0, q=1.8, gain_db=2.2, sr=sr)
    mask_eq = biquad_peaking(mask_eq, 2450.0, q=1.6, gain_db=2.0, sr=sr)
    mask_eq = butter_lp(butter_hp(mask_eq, 85.0, order=2, sr=sr), 6800.0, order=2, sr=sr)
    return 0.65 * x + 0.35 * mask_eq


def early_reflections(
    x: np.ndarray,
    delays_ms: Sequence[float] = (9.7, 16.3, 24.1, 34.7),
    gains: Sequence[float] = (0.14, -0.10, 0.07, -0.045),
    wet: float = 0.14,
    sr: int = SAMPLE_RATE,
) -> np.ndarray:
    """Subtle tabletop / outdoor early reflections without smear."""
    if wet <= 0.0 or len(x) == 0:
        return x
    refl = np.zeros_like(x, dtype=np.float64)
    damped = butter_lp(x, 5200.0, order=1, sr=sr)
    for d_ms, g in zip(delays_ms, gains):
        d = int(round(d_ms * 0.001 * sr))
        if 0 < d < len(x):
            refl[d:] += g * damped[:-d]
    return (1.0 - 0.35 * wet) * x + wet * refl


def mix_at(dst: np.ndarray, src: np.ndarray, start_sec: float, gain: float = 1.0, sr: int = SAMPLE_RATE) -> None:
    """Add `src * gain` into `dst` starting at `start_sec`."""
    if len(src) == 0 or gain == 0.0:
        return
    i0 = max(0, int(round(start_sec * sr)))
    if i0 >= len(dst):
        return
    n = min(len(src), len(dst) - i0)
    dst[i0 : i0 + n] += gain * src[:n]


def upsample_to_48k(pcm: np.ndarray, src_sr: int) -> np.ndarray:
    """High-quality polyphase anti-aliased resampling to 48 kHz."""
    x = np.asarray(pcm, dtype=np.float64)
    if src_sr == SAMPLE_RATE or len(x) == 0:
        return x
    g = math.gcd(int(SAMPLE_RATE), int(src_sr))
    up = SAMPLE_RATE // g
    down = src_sr // g
    return signal.resample_poly(x, up, down)


def pitch_shift_semitones(x: np.ndarray, semitones: float) -> np.ndarray:
    """Clean rational polyphase pitch shift (shifts pitch & snappy delivery together)."""
    if abs(semitones) < 1e-3 or len(x) < 8:
        return x
    ratio = 2.0 ** (-semitones / 12.0)
    up = int(round(ratio * 200))
    down = 200
    g = math.gcd(up, down)
    return signal.resample_poly(x, up // g, down // g)


def read_speaches_wav(raw_bytes: bytes) -> tuple[np.ndarray, int]:
    """Decode WAV bytes from Speaches HTTP TTS (handles streaming 0xFFFFFFFF chunk headers)."""
    if len(raw_bytes) < 44 or raw_bytes[:4] != b"RIFF" or raw_bytes[8:12] != b"WAVE":
        raise ValueError("Invalid RIFF/WAVE response from TTS")
    pos = 12
    sample_rate = 24000
    channels = 1
    bits = 16
    pcm_bytes = b""
    while pos + 8 <= len(raw_bytes):
        cid = raw_bytes[pos : pos + 4]
        csize = struct.unpack_from("<I", raw_bytes, pos + 4)[0]
        pos += 8
        if cid == b"fmt " and pos + 16 <= len(raw_bytes):
            _tag, channels, sample_rate, _bps, _align, bits = struct.unpack_from("<HHIIHH", raw_bytes, pos)
            pos += csize + (csize & 1)
        elif cid == b"data":
            if csize == 0xFFFFFFFF or pos + csize > len(raw_bytes):
                pcm_bytes = raw_bytes[pos:]
                break
            pcm_bytes = raw_bytes[pos : pos + csize]
            break
        else:
            if csize == 0xFFFFFFFF or pos + csize > len(raw_bytes):
                break
            pos += csize + (csize & 1)
    if bits == 16:
        usable = len(pcm_bytes) - (len(pcm_bytes) % 2)
        arr = np.frombuffer(pcm_bytes[:usable], dtype="<i2").astype(np.float64) / 32768.0
    elif bits == 32:
        usable = len(pcm_bytes) - (len(pcm_bytes) % 4)
        arr = np.frombuffer(pcm_bytes[:usable], dtype="<f4").astype(np.float64)
    else:
        arr = (np.frombuffer(pcm_bytes, dtype=np.uint8).astype(np.float64) - 128.0) / 128.0
    if channels > 1 and len(arr) >= channels:
        frames = len(arr) // channels
        arr = arr[: frames * channels].reshape(frames, channels).mean(axis=1)
    return arr, int(sample_rate)


def trim_voice_tight(
    x: np.ndarray,
    sr: int = SAMPLE_RATE,
    thresh_db: float = -40.0,
    lead_ms: float = 9.0,
    tail_ms: float = 32.0,
) -> np.ndarray:
    """Trim leading/trailing silence tightly (< 20 ms leading pad so RTS orders feel instant!)."""
    if len(x) == 0:
        return x
    y = x - float(np.mean(x))
    peak = float(np.max(np.abs(y)))
    if peak < 1e-6:
        return y
    # Short-window RMS envelope (4 ms window) so isolated zero-crossings don't fool onset detection
    win = max(16, int(round(0.004 * sr)))
    sq = y * y
    kernel = np.ones(win, dtype=np.float64) / float(win)
    env = np.sqrt(np.convolve(sq, kernel, mode="same"))
    thresh = peak * db_to_lin(thresh_db)
    active = np.where(env > thresh)[0]
    if len(active) == 0:
        return y
    lead_samples = int(round(min(lead_ms, 15.0) * 0.001 * sr))
    tail_samples = int(round(tail_ms * 0.001 * sr))
    i0 = max(0, int(active[0]) - lead_samples)
    i1 = min(len(y), int(active[-1]) + tail_samples)
    trimmed = y[i0:i1].copy()
    # Smooth 5 ms onset & 18 ms tail fade to prevent any boundary click
    fi = min(len(trimmed) // 4, int(round(0.005 * sr)))
    fo = min(len(trimmed) // 3, int(round(0.018 * sr)))
    if fi > 1:
        trimmed[:fi] *= 0.5 - 0.5 * np.cos(np.linspace(0.0, math.pi, fi))
    if fo > 1:
        trimmed[-fo:] *= 0.5 + 0.5 * np.cos(np.linspace(0.0, math.pi, fo))
    return trimmed


def k_weighted_lufs(x: np.ndarray, sr: int = SAMPLE_RATE) -> float:
    """ITU-R BS.1770-4 K-weighted integrated loudness estimate for 48 kHz mono signals."""
    if len(x) == 0:
        return -120.0
    # Exact 48 kHz ITU-R BS.1770-4 Stage 1 high-shelf & Stage 2 RLB high-pass filter coefficients
    if sr != 48000:
        x = upsample_to_48k(x, sr)
    sos_k = np.array(
        [
            [1.53512485958697, -2.69169618940638, 1.19839281085285, 1.0, -1.69065929318241, 0.73248077421585],
            [1.0, -2.0, 1.0, 1.0, -1.99004745483398, 0.99007225036621],
        ],
        dtype=np.float64,
    )
    yk = signal.sosfilt(sos_k, x)
    # Active-frame gated mean square (relative -10 dB gate per BS.1770-4 for short voice barks)
    ms_all = float(np.mean(yk * yk))
    if ms_all <= 1e-12:
        return -120.0
    win = max(256, int(0.10 * 48000))
    step = max(128, win // 2)
    blocks = [
        float(np.mean(yk[i : i + win] ** 2))
        for i in range(0, max(1, len(yk) - win + 1), step)
    ]
    if not blocks:
        blocks = [ms_all]
    rel_gate = 0.1 * (sum(blocks) / len(blocks))
    gated = [b for b in blocks if b >= rel_gate and b > 1e-10]
    ms = (sum(gated) / len(gated)) if gated else ms_all
    return -0.691 + 10.0 * math.log10(max(ms, 1e-12))


def soft_limit_true_peak(x: np.ndarray, ceiling_dbtp: float = -1.0) -> np.ndarray:
    """Transparent soft-knee peak limiter guaranteeing 4x-oversampled true peak <= ceiling_dbtp."""
    if len(x) == 0:
        return x
    ceiling = db_to_lin(ceiling_dbtp)
    knee = 0.78 * ceiling
    y = x.copy()
    ax = np.abs(y)
    over = ax > knee
    if np.any(over):
        headroom = ceiling - knee
        y[over] = np.sign(y[over]) * (knee + headroom * np.tanh((ax[over] - knee) / max(headroom, 1e-6)))
    # Check 4x oversampled true peak and pull down cleanly if inter-sample peaks exceed ceiling
    tp_4x = float(np.max(np.abs(signal.resample_poly(y, 4, 1))))
    if tp_4x > ceiling:
        y *= (ceiling * 0.995) / tp_4x
    return y


def master_voice_bark(
    x: np.ndarray,
    target_lufs: float = -14.0,
    ceiling_dbtp: float = -1.0,
    sr: int = SAMPLE_RATE,
) -> np.ndarray:
    """Trim silence (< 20 ms leading pad), normalize to -14 LUFS, and limit at -1.0 dBTP."""
    y = butter_hp(x, 65.0, order=2, sr=sr)
    y = trim_voice_tight(y, sr=sr, thresh_db=-42.0, lead_ms=11.0, tail_ms=32.0)
    # Guarantee < 18 ms leading pad before -34 dB speech onset while preserving 11 ms pre-consonant ramp
    peak0 = float(np.max(np.abs(y))) if len(y) else 0.0
    if peak0 > 1e-6:
        idx_on = np.where(np.abs(y) >= peak0 * 0.02)[0]
        max_lead = int(round(0.012 * sr))
        if len(idx_on) > 0 and int(idx_on[0]) > max_lead:
            y = y[int(idx_on[0]) - max_lead :].copy()
            fi = min(len(y) // 4, int(round(0.004 * sr)))
            if fi > 1:
                y[:fi] *= 0.5 - 0.5 * np.cos(np.linspace(0.0, math.pi, fi))
    # Gentle vocal broadcast compression (2.2:1 soft knee) before LUFS normalization so loud transients don't starve body
    rms = float(np.sqrt(np.mean(y * y))) if len(y) else 0.0
    if rms > 1e-6:
        y = y / (1.0 + 0.35 * (np.abs(y) / max(rms * 2.2, 1e-6)))
    cur_lufs = k_weighted_lufs(y, sr=sr)
    if cur_lufs > -90.0:
        gain = min(db_to_lin(target_lufs - cur_lufs), db_to_lin(24.0))
        y = y * gain
    y = soft_limit_true_peak(y, ceiling_dbtp=ceiling_dbtp)
    # Run one subtle second LUFS pass after peak limiting if limiting pulled level > 1.2 dB
    post_lufs = k_weighted_lufs(y, sr=sr)
    if -80.0 < post_lufs < (target_lufs - 1.2):
        boost = min(db_to_lin(min(target_lufs - post_lufs, 2.5)), 1.35)
        y = soft_limit_true_peak(y * boost, ceiling_dbtp=ceiling_dbtp)
    return y


def master_sfx(
    x: np.ndarray,
    target_lufs: float = -15.5,
    ceiling_dbtp: float = -1.0,
    fade_in_ms: float = 1.2,
    fade_out_ms: float = 14.0,
    sr: int = SAMPLE_RATE,
) -> np.ndarray:
    """DC-clean, click-free fade edges, LUFS/peak-balanced mastering for 48 kHz game SFX."""
    if len(x) == 0:
        return np.zeros(int(0.05 * sr), dtype=np.float64)
    y = np.nan_to_num(np.asarray(x, dtype=np.float64), nan=0.0, posinf=0.0, neginf=0.0)
    y = butter_hp(y - float(np.mean(y)), 24.0, order=1, sr=sr)
    fi = min(len(y) // 4, max(1, int(round(fade_in_ms * 0.001 * sr))))
    fo = min(len(y) // 3, max(2, int(round(fade_out_ms * 0.001 * sr))))
    if fi > 1:
        y[:fi] *= 0.5 - 0.5 * np.cos(np.linspace(0.0, math.pi, fi))
    if fo > 1:
        y[-fo:] *= 0.5 + 0.5 * np.cos(np.linspace(0.0, math.pi, fo))
    cur_lufs = k_weighted_lufs(y, sr=sr)
    if cur_lufs > -95.0:
        gain = min(db_to_lin(target_lufs - cur_lufs), db_to_lin(26.0))
        y = y * gain
    y = soft_limit_true_peak(y, ceiling_dbtp=ceiling_dbtp)
    if fo > 1:
        y[-1] = 0.0
    return y


def to_pcm16(x: np.ndarray) -> np.ndarray:
    """Quantize float64 [-1, 1] signal cleanly to 16-bit signed PCM without clipping."""
    clamped = np.clip(np.nan_to_num(x, nan=0.0, posinf=0.0, neginf=0.0), -0.985, 0.985)
    return np.round(clamped * 32767.0).astype("<i2")


def write_wav_48k(path: str, samples: np.ndarray, sr: int = SAMPLE_RATE) -> dict:
    """Write 48 kHz 16-bit PCM mono (1D) or stereo (2D Nx2) WAV and return verified metrics."""
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    arr = np.asarray(samples, dtype=np.float64)
    if arr.ndim == 2:
        nch = int(arr.shape[1])
        pcm16 = to_pcm16(arr)
        flat_mono = arr.mean(axis=1)
    else:
        nch = 1
        pcm16 = to_pcm16(arr)
        flat_mono = arr
    with wave.open(path, "wb") as wf:
        wf.setnchannels(nch)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(pcm16.tobytes())
    peak_i16 = int(np.max(np.abs(pcm16.astype(np.int32)))) if pcm16.size else 0
    rms = float(np.sqrt(np.mean(flat_mono * flat_mono))) if flat_mono.size else 0.0
    return {
        "filename": os.path.basename(path),
        "sample_rate": sr,
        "channels": nch,
        "bits_per_sample": 16,
        "frames": int(arr.shape[0]),
        "duration_sec": round(float(arr.shape[0]) / float(sr), 4),
        "peak_dbfs": round(lin_to_db(peak_i16 / 32767.0), 2),
        "rms_dbfs": round(lin_to_db(rms), 2),
        "lufs": round(k_weighted_lufs(flat_mono, sr=sr), 2),
    }


def leading_silence_ms(samples_i16_or_f64: np.ndarray, sr: int = SAMPLE_RATE, thresh_rel: float = 0.02) -> float:
    """Measure leading pad duration in ms before signal reaches `thresh_rel` of peak amplitude."""
    arr = np.asarray(samples_i16_or_f64, dtype=np.float64)
    if arr.ndim == 2:
        arr = arr.mean(axis=1)
    peak = float(np.max(np.abs(arr))) if arr.size else 0.0
    if peak <= 0.0:
        return 0.0
    idx = np.where(np.abs(arr) >= peak * thresh_rel)[0]
    if len(idx) == 0:
        return 0.0
    return 1000.0 * float(idx[0]) / float(sr)
