"""Visceral, grounded 48 kHz physical Foley & dark tactical stinger synthesis ("Tiny Soldiers. Total War.", #432)."""
from __future__ import annotations

import numpy as np

from tools.audio_v1 import dsp_core as dsp

SR = dsp.SAMPLE_RATE


def _debris_grains(
    rng: np.random.Generator,
    n: int,
    count: int,
    t_min: float,
    t_max: float,
    f_lo: float,
    f_hi: float,
    tau: float = 0.009,
) -> np.ndarray:
    """Grounded stone, shale, chitin, and dirt clod micro-impacts across [t_min, t_max]."""
    out = np.zeros(n, dtype=np.float64)
    bands = (
        rng.uniform(f_lo, f_lo * 1.35),
        rng.uniform(0.45 * (f_lo + f_hi), 0.65 * (f_lo + f_hi)),
        rng.uniform(f_hi * 0.78, f_hi),
    )
    exc = np.zeros(n, dtype=np.float64)
    for _ in range(count):
        idx = int(round(rng.uniform(t_min, t_max) * SR))
        if 0 <= idx < n:
            exc[idx] += rng.uniform(0.35, 1.0) * (1.0 if rng.random() > 0.5 else -1.0)
    out += dsp.modal_bank(exc, bands, [tau * 1.2, tau * 0.8, tau * 0.5], [1.0, 0.8, 0.5])
    return out


def _war_drum_hit(dur: float, f0: float = 68.0, rng: np.random.Generator | None = None) -> np.ndarray:
    """Deep cinematic taiko / field-tom strike with heavy leather skin transient."""
    r = rng or dsp.rng_for(f"drum_{f0}_{dur}")
    n = max(8, int(round(dur * SR)))
    t = dsp.time_grid(dur)
    body = np.tanh(1.55 * dsp.chirp_osc(t, f0 * 1.65, f0, curve=0.35, harmonics=((1.0, 1.0), (1.52, 0.35), (2.1, 0.18))))
    body *= dsp.adsr_exp(n, 0.0018, dur * 0.36)
    skin = dsp.butter_bp(r.standard_normal(n), 180.0, 1650.0) * dsp.adsr_exp(n, 0.0006, 0.022)
    return 0.95 * body + 0.32 * skin


def _dark_brass_voice(dur: float, freq: float, tau: float = 0.50, attack: float = 0.028) -> np.ndarray:
    """Low, dark cinematic French-horn / trombone / cello ensemble voice (no bright toy partials)."""
    n = max(8, int(round(dur * SR)))
    t = dsp.time_grid(dur)
    env = dsp.adsr_exp(n, attack, tau, hold_sec=max(0.0, dur * 0.24))
    drift = 1.0 + 0.0022 * np.sin(dsp.TWO_PI * 4.2 * t)
    ph = np.cumsum(dsp.TWO_PI * (freq * drift) / SR)
    sig = np.zeros(n, dtype=np.float64)
    for k, g in ((1, 1.0), (2, 0.62), (3, 0.38), (4, 0.20), (5, 0.09)):
        if freq * k < 0.45 * SR:
            sig += g * np.sin(ph * k)
    cutoff = min(1950.0, max(520.0, freq * 5.2))
    return dsp.butter_lp(np.tanh(1.25 * sig) * env, cutoff, order=2)


def _damped_slate_strike(dur: float, freq: float, tau: float = 0.055) -> np.ndarray:
    """Weighted dark hardwood / slate / bronze strike (grounded low-mid resonance, zero toy chime)."""
    n = max(8, int(round(dur * SR)))
    exc = np.zeros(n, dtype=np.float64)
    m_len = min(n, int(0.0022 * SR))
    exc[:m_len] = np.sin(np.linspace(0.0, np.pi, m_len)) ** 1.6
    modes = dsp.modal_bank(
        exc,
        [freq, freq * 1.94, freq * 3.12],
        [tau, tau * 0.52, tau * 0.24],
        [1.0, 0.52, 0.22],
    )
    return dsp.butter_lp(modes * 5.5, 2600.0, order=2)


def synth_button_click(tag: str, pitch_mul: float = 1.0, nav: bool = False) -> np.ndarray:
    """Refined tactile dark-slate & oiled-walnut mechanical toggle click (subtle, crisp, grown-up)."""
    rng = dsp.rng_for(tag)
    dur = 0.075 if nav else 0.095
    n = int(round(dur * SR))
    exc = np.zeros(n, dtype=np.float64)
    exc[10] = 1.0
    exc[10 + int(0.0010 * SR)] = -0.55
    if not nav:
        exc[int(0.011 * SR)] = 0.30
    base = (340.0 if nav else 255.0) * pitch_mul
    slate = dsp.modal_bank(
        exc,
        [base, base * 1.82, base * 3.05],
        [0.009, 0.006, 0.0035],
        [1.0, 0.78, 0.42],
    )
    latch = dsp.butter_bp(rng.standard_normal(n), 700.0, 3600.0) * dsp.adsr_exp(n, 0.0003, 0.0018)
    out = dsp.butter_lp(slate * 6.5 + latch * (0.12 if nav else 0.18), 3800.0)
    return dsp.master_sfx(out, target_lufs=-19.5 if nav else -17.5, fade_in_ms=0.4, fade_out_ms=8.0)


def synth_powerup(kind: str) -> np.ndarray:
    """Grounded tactical field-kit / ordnance-canister equip latch & deep warm bronze resonance."""
    rng = dsp.rng_for(f"powerup_{kind}")
    if kind == "heal":
        # Field med/armor kit seal hiss + solid steel clasp + warm low fifth (G2 -> D3)
        dur = 0.38
        n = int(round(dur * SR))
        out = np.zeros(n, dtype=np.float64)
        seal = dsp.butter_bp(dsp.pink_noise(rng, n), 350.0, 2400.0) * dsp.adsr_exp(n, 0.006, 0.075)
        dsp.mix_at(out, _damped_slate_strike(0.18, 196.0, tau=0.065), 0.004, 0.9)
        dsp.mix_at(out, _dark_brass_voice(0.30, 146.83, tau=0.16, attack=0.015), 0.035, 0.65)
        dsp.mix_at(out, _dark_brass_voice(0.28, 220.00, tau=0.15, attack=0.018), 0.065, 0.55)
        return dsp.master_sfx(out + 0.30 * seal, target_lufs=-16.2)
    if kind == "chime":
        # Tactical weapon/gear lock-in: heavy iron bolt rack + dark D3-A3 power lock
        dur = 0.40
        n = int(round(dur * SR))
        exc = np.zeros(n, dtype=np.float64)
        exc[8] = 1.0
        exc[int(0.048 * SR)] = 0.92
        bolt = dsp.modal_bank(exc, [310.0, 680.0, 1420.0, 2380.0], [0.025, 0.018, 0.011, 0.007], [1.0, 0.85, 0.55, 0.35])
        out = bolt * 4.2
        dsp.mix_at(out, _war_drum_hit(0.28, 73.42, rng), 0.048, 0.55)
        dsp.mix_at(out, _dark_brass_voice(0.30, 146.83, tau=0.16, attack=0.012), 0.052, 0.60)
        dsp.mix_at(out, _dark_brass_voice(0.28, 220.00, tau=0.15, attack=0.014), 0.052, 0.48)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.15), target_lufs=-15.5)
    if kind == "blocked":
        # Heavy jammed mechanism dead-stop thud
        dur = 0.28
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        thud = np.tanh(1.4 * dsp.chirp_osc(t, 155.0, 68.0, curve=0.55)) * dsp.adsr_exp(n, 0.001, 0.055)
        clack = _damped_slate_strike(dur, 185.0, tau=0.025)
        return dsp.master_sfx(0.85 * thud + 0.65 * clack, target_lufs=-17.2)
    # powerdrip: supply pod drop impact into turf/foliage
    dur = 0.38
    n = int(round(dur * SR))
    t = dsp.time_grid(dur)
    drop = np.tanh(1.35 * dsp.chirp_osc(t, 145.0, 56.0, curve=0.5)) * dsp.adsr_exp(n, 0.0015, 0.068)
    foliage = dsp.butter_bp(dsp.pink_noise(rng, n), 400.0, 3200.0) * dsp.adsr_exp(n, 0.005, 0.065)
    latch = _damped_slate_strike(0.24, 246.94, tau=0.045)
    out = 0.85 * drop + 0.32 * foliage
    dsp.mix_at(out, latch, 0.028, 0.65)
    return dsp.master_sfx(out, target_lufs=-16.5)


def synth_bomb_explosion(tag: str = "bombexp") -> np.ndarray:
    """Heavy chest-thumping 40-90 Hz sub concussion + razor transient crack + cascading dirt/gravel tail."""
    rng = dsp.rng_for(tag)
    dur = 1.34
    n = int(round(dur * SR))
    t = dsp.time_grid(dur)
    # 1. Sharp high-explosive detonation snap (0..12 ms)
    crack = dsp.butter_bp(rng.standard_normal(n), 700.0, 9500.0) * dsp.adsr_exp(n, 0.0003, 0.011)
    # 2. Heavy 40-90 Hz chest-punching sub-bass shockwave
    sub = np.tanh(2.1 * dsp.chirp_osc(t, 92.0, 36.0, curve=0.38, harmonics=((1.0, 1.0), (2.0, 0.42))))
    sub *= dsp.adsr_exp(n, 0.0012, 0.26)
    # 3. Dark blast pressure roar (low-mid earth & smoke turbulence)
    pink = dsp.pink_noise(rng, n)
    roar_sub = dsp.butter_bp(pink, 38.0, 260.0, order=3) * dsp.adsr_exp(n, 0.006, 0.42)
    roar_mid = dsp.butter_bp(pink, 240.0, 1650.0, order=2) * dsp.adsr_exp(n, 0.003, 0.21)
    # 4. Cascading gritty dirt clods, shale & gravel fallout (70..1220 ms)
    debris_lo = _debris_grains(rng, n, count=36, t_min=0.06, t_max=1.18, f_lo=260.0, f_hi=1450.0, tau=0.014)
    debris_hi = _debris_grains(rng, n, count=42, t_min=0.08, t_max=1.22, f_lo=1200.0, f_hi=4400.0, tau=0.007)
    mix = 0.92 * crack + 1.25 * sub + 0.95 * roar_sub + 0.58 * roar_mid + 1.8 * debris_lo + 1.3 * debris_hi
    return dsp.master_sfx(dsp.early_reflections(mix, wet=0.22), target_lufs=-12.8, fade_in_ms=0.4, fade_out_ms=45.0)


def synth_bomb_aux(kind: str) -> np.ndarray:
    """Grounded ordnance handling: bombdrop (073), bombmuffle (074), bombpick (090)."""
    rng = dsp.rng_for(f"bomb_{kind}")
    if kind == "drop":
        dur = 0.18
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        thud = np.tanh(1.5 * dsp.chirp_osc(t, 145.0, 52.0, curve=0.5)) * dsp.adsr_exp(n, 0.001, 0.042)
        exc = np.zeros(n, dtype=np.float64)
        exc[8] = 1.0
        steel = dsp.modal_bank(exc, [520.0, 1140.0, 2180.0], [0.022, 0.014, 0.008], [0.9, 0.7, 0.45])
        return dsp.master_sfx(0.95 * thud + 2.6 * steel, target_lufs=-16.0, fade_in_ms=0.5)
    if kind == "muffle":
        #Contained subterranean/body-smothered charge thump + venting gas
        dur = 0.78
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        whump = np.tanh(1.9 * dsp.chirp_osc(t, 88.0, 32.0, curve=0.42)) * dsp.adsr_exp(n, 0.003, 0.16)
        vent = dsp.butter_bp(dsp.pink_noise(rng, n), 180.0, 1350.0) * dsp.adsr_exp(n, 0.020, 0.22)
        grit = _debris_grains(rng, n, 14, 0.03, 0.55, 280.0, 1600.0, tau=0.011)
        return dsp.master_sfx(1.1 * whump + 0.42 * vent + 1.4 * grit, target_lufs=-14.8)
    # bombpick: heavy steel safety-pin pull & chemical thermal fuse hiss
    dur = 0.48
    n = int(round(dur * SR))
    exc = np.zeros(n, dtype=np.float64)
    exc[10] = 1.0
    exc[int(0.042 * SR)] = 0.88
    pin = dsp.modal_bank(exc, [680.0, 1480.0, 2860.0], [0.024, 0.015, 0.009], [1.0, 0.8, 0.5])
    fuse = dsp.butter_bp(dsp.pink_noise(rng, n), 1200.0, 6800.0) * dsp.adsr_exp(n, 0.030, 0.20)
    grit = _debris_grains(rng, n, 18, 0.045, 0.44, 1600.0, 5200.0, tau=0.004)
    return dsp.master_sfx(3.6 * pin + 0.36 * fuse + 1.4 * grit, target_lufs=-16.0)


def synth_fire(kind: str) -> np.ndarray:
    """Pressurized napalm/torch ignition, roaring flame wall, industrial CO2 quench, ember collapse."""
    rng = dsp.rng_for(f"fire_{kind}")
    if kind == "beam":
        # Pressurized fuel valve open + focused blowtorch jet roar (zero sci-fi sine sweep!)
        dur = 0.52
        n = int(round(dur * SR))
        pink = dsp.pink_noise(rng, n)
        jet_lo = dsp.butter_bp(pink, 95.0, 680.0, order=2) * dsp.adsr_exp(n, 0.018, 0.24, hold_sec=0.10)
        jet_hi = dsp.butter_bp(rng.standard_normal(n), 900.0, 5400.0, order=2) * dsp.adsr_exp(n, 0.010, 0.22, hold_sec=0.08)
        flint = _debris_grains(rng, n, 6, 0.003, 0.035, 1800.0, 5800.0, tau=0.004)
        return dsp.master_sfx(0.88 * jet_lo + 0.44 * jet_hi + 2.2 * flint, target_lufs=-15.5)
    if kind == "erupt":
        # Heavy napalm fireball ignition WHUMP + roaring turbulent flame + dry timber crackle
        dur = 0.94
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        whump = np.tanh(1.6 * dsp.chirp_osc(t, 95.0, 40.0, curve=0.45)) * dsp.adsr_exp(n, 0.006, 0.14)
        pink = dsp.pink_noise(rng, n)
        roar = dsp.butter_bp(pink, 70.0, 920.0, order=2) * dsp.adsr_exp(n, 0.016, 0.34)
        air = dsp.butter_bp(pink, 850.0, 4200.0, order=2) * dsp.adsr_exp(n, 0.012, 0.36)
        crackle = _debris_grains(rng, n, count=36, t_min=0.04, t_max=0.86, f_lo=1100.0, f_hi=5600.0, tau=0.0045)
        return dsp.master_sfx(0.75 * whump + 0.95 * roar + 0.45 * air + 2.0 * crackle, target_lufs=-14.2)
    if kind == "extinguish":
        # High-pressure industrial CO2 discharge + heavy thermal steam quench
        dur = 0.58
        n = int(round(dur * SR))
        valve_t = dsp.time_grid(0.08)
        valve = np.tanh(1.4 * dsp.chirp_osc(valve_t, 180.0, 68.0)) * dsp.adsr_exp(len(valve_t), 0.001, 0.025)
        co2 = dsp.butter_bp(rng.standard_normal(n), 650.0, 7800.0, order=2) * dsp.adsr_exp(n, 0.003, 0.18, hold_sec=0.07)
        steam = dsp.butter_bp(dsp.pink_noise(rng, n), 160.0, 1450.0, order=2) * dsp.adsr_exp(n, 0.012, 0.24)
        out = 0.72 * co2 + 0.68 * steam
        dsp.mix_at(out, valve, 0.0, 0.65)
        return dsp.master_sfx(out, target_lufs=-15.0)
    # burnout: cooling charred timber & ash collapse
    dur = 0.60
    n = int(round(dur * SR))
    draft = dsp.butter_bp(dsp.pink_noise(rng, n), 140.0, 1600.0) * dsp.adsr_exp(n, 0.015, 0.22)
    char = _debris_grains(rng, n, count=18, t_min=0.02, t_max=0.52, f_lo=550.0, f_hi=3200.0, tau=0.006)
    return dsp.master_sfx(0.68 * draft + 1.8 * char, target_lufs=-17.0)


def synth_combat_foley(kind: str, tag: str, pitch_mul: float = 1.0) -> np.ndarray:
    """Visceral bone, chitin, leather, and earth CQC impacts (zero cartoon boings)."""
    rng = dsp.rng_for(tag)
    if kind in ("melee", "melee_alt", "heavy"):
        heavy = kind == "heavy"
        alt = kind == "melee_alt"
        dur = 0.34 if heavy else 0.27
        n = int(round(dur * SR))
        # Tight air cut
        cut = dsp.butter_bp(dsp.pink_noise(rng, n), 280.0 * pitch_mul, 1850.0 * pitch_mul) * dsp.adsr_exp(n, 0.008, 0.032)
        hit_n = n - int(0.020 * SR)
        hit_t = dsp.time_grid(hit_n / SR)
        f0 = (96.0 if heavy else (148.0 if alt else 126.0)) * pitch_mul
        body = np.tanh(1.75 * dsp.chirp_osc(hit_t, f0, f0 * 0.38, curve=0.48)) * dsp.adsr_exp(hit_n, 0.0007, 0.062 if heavy else 0.042)
        exc = np.zeros(hit_n, dtype=np.float64)
        exc[2] = 1.0
        exc[int(0.0035 * SR)] = -0.62
        chitin = dsp.modal_bank(
            exc,
            [380.0 * pitch_mul, 840.0 * pitch_mul, 1760.0 * pitch_mul],
            [0.016, 0.010, 0.006],
            [1.0, 0.85, 0.50],
        )
        leather = dsp.butter_bp(rng.standard_normal(hit_n), 450.0, 3200.0) * dsp.adsr_exp(hit_n, 0.0005, 0.014)
        out = 0.30 * cut
        dsp.mix_at(out, 1.05 * body + 3.2 * chitin + 0.38 * leather, 0.020, 1.0)
        return dsp.master_sfx(out, target_lufs=-14.5 if heavy else -15.6, fade_in_ms=0.5)
    if kind == "scuffle":
        # Gritty close-quarters brawl: rapid armored body slams, chitin cracks & dirt scuffs
        dur = 0.64
        n = int(round(dur * SR))
        turf = dsp.butter_bp(dsp.pink_noise(rng, n), 140.0, 1250.0) * dsp.adsr_exp(n, 0.025, 0.30) * 0.30
        for idx, onset in enumerate((0.012, 0.118, 0.225, 0.348, 0.468)):
            st = dsp.time_grid(0.12)
            pf = (108.0 + 22.0 * (idx % 3)) * rng.uniform(0.92, 1.08)
            slam = np.tanh(1.6 * dsp.chirp_osc(st, pf, pf * 0.40, curve=0.5)) * dsp.adsr_exp(len(st), 0.0008, 0.038)
            dsp.mix_at(turf, slam, onset, 0.85)
        cracks = _debris_grains(rng, n, count=22, t_min=0.01, t_max=0.56, f_lo=360.0, f_hi=2200.0, tau=0.009)
        return dsp.master_sfx(turf + 2.2 * cracks, target_lufs=-14.8)
    if kind == "bump":
        # Grounded armored chitin plate brush/thud
        dur = 0.19
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        thud = np.tanh(1.3 * dsp.chirp_osc(t, 132.0, 64.0, curve=0.55)) * dsp.adsr_exp(n, 0.001, 0.034)
        plate = _damped_slate_strike(dur, 240.0, tau=0.020)
        return dsp.master_sfx(0.8 * thud + 0.65 * plate, target_lufs=-17.2, fade_in_ms=0.5)
    if kind == "whip":
        # Heavy braided leather / tactical cord snap
        dur = 0.38
        n = int(round(dur * SR))
        out = np.zeros(n, dtype=np.float64)
        air_n = int(0.12 * SR)
        air = dsp.butter_bp(dsp.pink_noise(rng, air_n), 260.0, 2200.0) * (np.sin(np.linspace(0.0, np.pi, air_n)) ** 1.4)
        dsp.mix_at(out, air, 0.004, 0.45)
        cr_n = n - int(0.105 * SR)
        cr_t = dsp.time_grid(cr_n / SR)
        crack = dsp.butter_bp(rng.standard_normal(cr_n), 950.0, 8200.0) * dsp.adsr_exp(cr_n, 0.0003, 0.013)
        thwack = np.tanh(1.6 * dsp.chirp_osc(cr_t, 380.0, 95.0, curve=0.45)) * dsp.adsr_exp(cr_n, 0.0005, 0.028)
        dsp.mix_at(out, 0.88 * crack + 0.78 * thwack, 0.105, 1.0)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.16), target_lufs=-15.0)
    # flythump: blast-thrown soldier hitting packed dirt & gravel
    dur = 0.52
    n = int(round(dur * SR))
    rush = dsp.butter_bp(dsp.pink_noise(rng, n), 180.0, 1200.0) * dsp.adsr_exp(n, 0.018, 0.085)
    land_n = n - int(0.095 * SR)
    land_t = dsp.time_grid(land_n / SR)
    impact = np.tanh(1.7 * dsp.chirp_osc(land_t, 118.0 * pitch_mul, 40.0 * pitch_mul, curve=0.45))
    impact *= dsp.adsr_exp(land_n, 0.001, 0.082)
    gravel = _debris_grains(rng, land_n, count=16, t_min=0.002, t_max=0.28, f_lo=340.0, f_hi=2400.0, tau=0.010)
    out = 0.28 * rush
    dsp.mix_at(out, impact + 1.7 * gravel, 0.095, 1.0)
    return dsp.master_sfx(out, target_lufs=-15.2)


def synth_harvest(tag: str, pitch_mul: float = 1.0, alt: bool = False) -> np.ndarray:
    """Close-mic dry organic ration/crust shear & mandible tear (tactile, grounded foley)."""
    rng = dsp.rng_for(tag)
    dur = 0.34 if alt else 0.38
    n = int(round(dur * SR))
    fracture = _debris_grains(
        rng, n, count=24 if not alt else 18, t_min=0.005, t_max=0.25, f_lo=420.0 * pitch_mul, f_hi=3600.0 * pitch_mul, tau=0.007
    )
    tear1 = dsp.butter_bp(dsp.pink_noise(rng, int(0.11 * SR)), 320.0 * pitch_mul, 2800.0 * pitch_mul) * dsp.adsr_exp(int(0.11 * SR), 0.002, 0.032)
    tear2 = dsp.butter_bp(dsp.pink_noise(rng, int(0.11 * SR)), 380.0 * pitch_mul, 3100.0 * pitch_mul) * dsp.adsr_exp(int(0.11 * SR), 0.002, 0.035)
    out = 2.2 * fracture
    dsp.mix_at(out, tear1, 0.006, 0.62)
    dsp.mix_at(out, tear2, 0.118 if not alt else 0.092, 0.52)
    return dsp.master_sfx(out, target_lufs=-16.2, fade_in_ms=0.6)


def synth_water(kind: str, tag: str, pitch_mul: float = 1.0) -> np.ndarray:
    """Realistic river/pond hydro-displacement, surface shear, and submerged turbulence (zero cartoon bloops)."""
    rng = dsp.rng_for(tag)
    if kind == "splash":
        dur = 1.05
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        # Heavy water-mass displacement thump + broadband surface shear + settling wash
        plunge = np.tanh(1.35 * dsp.chirp_osc(t, 125.0 * pitch_mul, 54.0 * pitch_mul, curve=0.5)) * dsp.adsr_exp(n, 0.004, 0.095)
        pink = dsp.pink_noise(rng, n)
        shear = dsp.butter_bp(rng.standard_normal(n), 550.0, 5200.0) * dsp.adsr_exp(n, 0.0015, 0.065)
        wash_lo = dsp.butter_bp(pink, 140.0, 950.0, order=2) * dsp.adsr_exp(n, 0.022, 0.32)
        wash_hi = dsp.butter_bp(pink, 900.0, 3400.0, order=2) * dsp.adsr_exp(n, 0.015, 0.22)
        spray = _debris_grains(rng, n, 24, 0.08, 0.85, 650.0, 3100.0, tau=0.008)
        mix = 0.72 * plunge + 0.62 * shear + 0.82 * wash_lo + 0.48 * wash_hi + 1.2 * spray
        return dsp.master_sfx(dsp.early_reflections(mix, wet=0.18), target_lufs=-15.0)
    if kind == "drown":
        # Submerged low-frequency hydro-muffle & heavy sinking water churn (no cartoon descending bloops!)
        dur = 1.15
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        sub_churn = dsp.butter_bp(dsp.pink_noise(rng, n), 75.0, 520.0, order=3)
        pulse = 0.55 + 0.45 * np.sin(dsp.TWO_PI * 3.1 * t)
        sub_churn *= pulse * dsp.adsr_exp(n, 0.025, 0.42)
        surge = dsp.butter_bp(dsp.pink_noise(rng, n), 380.0, 1400.0, order=2) * dsp.adsr_exp(n, 0.01, 0.24)
        return dsp.master_sfx(0.92 * sub_churn + 0.48 * surge, target_lufs=-15.8)
    if kind == "waterattack":
        dur = 0.28
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        thud = dsp.chirp_osc(t, 135.0, 58.0, curve=0.5) * dsp.adsr_exp(n, 0.001, 0.045)
        chop = dsp.butter_bp(dsp.pink_noise(rng, n), 350.0, 3800.0) * dsp.adsr_exp(n, 0.0015, 0.055)
        return dsp.master_sfx(0.70 * thud + 0.78 * chop, target_lufs=-15.8)
    if kind == "wateraction":
        dur = 0.90
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        stroke = 0.42 + 0.58 * (np.sin(dsp.TWO_PI * 2.0 * t) ** 2)
        wake = dsp.butter_bp(dsp.pink_noise(rng, n), 130.0, 1550.0, order=2) * stroke * dsp.adsr_exp(n, 0.04, 0.48)
        return dsp.master_sfx(wake, target_lufs=-16.6)
    # shovelwater: heavy timber pontoon & steel spade seating into water bank
    dur = 0.54
    n = int(round(dur * SR))
    t = dsp.time_grid(dur)
    timber = np.tanh(1.4 * dsp.chirp_osc(t, 130.0 * pitch_mul, 52.0 * pitch_mul, curve=0.5)) * dsp.adsr_exp(n, 0.0015, 0.068)
    plank = _damped_slate_strike(dur, 185.0 * pitch_mul, tau=0.038)
    wash = dsp.butter_bp(dsp.pink_noise(rng, n), 220.0, 2900.0) * dsp.adsr_exp(n, 0.006, 0.16)
    return dsp.master_sfx(0.82 * timber + 0.65 * plank + 0.68 * wash, target_lufs=-15.5)


def synth_shovel_gravel(tag: str, pitch_mul: float = 1.0) -> np.ndarray:
    """Forged-steel entrenching spade biting into coarse stone, dry earth, and gravel."""
    rng = dsp.rng_for(tag)
    dur = 0.32
    n = int(round(dur * SR))
    scrape = dsp.butter_bp(dsp.pink_noise(rng, n), 650.0 * pitch_mul, 4800.0 * pitch_mul)
    scrape *= dsp.adsr_exp(n, 0.005, 0.085, hold_sec=0.030)
    stones = _debris_grains(rng, n, count=26, t_min=0.004, t_max=0.24, f_lo=520.0 * pitch_mul, f_hi=4200.0 * pitch_mul, tau=0.006)
    exc = np.zeros(n, dtype=np.float64)
    exc[10] = 1.0
    blade = dsp.modal_bank(exc, [640.0 * pitch_mul, 1390.0 * pitch_mul, 2420.0 * pitch_mul], [0.022, 0.014, 0.008], [0.9, 0.65, 0.4])
    return dsp.master_sfx(0.55 * scrape + 2.2 * stones + 2.2 * blade, target_lufs=-16.0, fade_in_ms=0.6)


def synth_thief_steal(stage: str) -> np.ndarray:
    """Grounded covert infiltration foley: steala (breach 084), stealb (pack 085), stealc (exfil 086)."""
    rng = dsp.rng_for(f"steal_{stage}")
    if stage == "dive":
        # Covert canvas gear brush & earthen tunnel slip
        dur = 0.25
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        thud = dsp.chirp_osc(t, 150.0, 62.0, curve=0.6) * dsp.adsr_exp(n, 0.003, 0.055)
        canvas = dsp.butter_bp(dsp.pink_noise(rng, n), 280.0, 2200.0) * dsp.adsr_exp(n, 0.008, 0.068)
        return dsp.master_sfx(0.65 * thud + 0.55 * canvas, target_lufs=-16.8)
    if stage == "rummage":
        # Tactical canvas pack & supply strap cinch
        dur = 0.28
        n = int(round(dur * SR))
        pack = dsp.butter_bp(dsp.pink_noise(rng, n), 350.0, 2900.0) * dsp.adsr_exp(n, 0.012, 0.095)
        buckles = _debris_grains(rng, n, count=12, t_min=0.015, t_max=0.22, f_lo=750.0, f_hi=3400.0, tau=0.007)
        return dsp.master_sfx(0.52 * pack + 2.0 * buckles, target_lufs=-16.6)
    # emerge: brisk tunnel exit scuff + crisp steel carabiner latch lock
    dur = 0.31
    n = int(round(dur * SR))
    scuff = dsp.butter_bp(dsp.pink_noise(rng, n), 260.0, 2100.0) * dsp.adsr_exp(n, 0.005, 0.075)
    exc = np.zeros(n, dtype=np.float64)
    exc[int(0.055 * SR)] = 1.0
    exc[int(0.082 * SR)] = 0.72
    latch = dsp.modal_bank(exc, [780.0, 1620.0, 2890.0], [0.018, 0.012, 0.007], [0.9, 0.75, 0.45])
    return dsp.master_sfx(0.55 * scuff + 3.4 * latch, target_lufs=-16.0)


def synth_ui_and_match_cues(kind: str) -> np.ndarray:
    """Grounded adult tactical UI cues, field-chronometer ticks, bunker alerts, and dark brass/taiko stingers."""
    rng = dsp.rng_for(f"cue_{kind}")
    if kind == "exithill":
        # Earthen trench/bunker emergence scuff & pebble shift
        dur = 0.25
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        step = dsp.chirp_osc(t, 130.0, 62.0, curve=0.55) * dsp.adsr_exp(n, 0.002, 0.048)
        gravel = _debris_grains(rng, n, 12, 0.004, 0.18, 380.0, 2400.0, tau=0.007)
        return dsp.master_sfx(0.75 * step + 1.8 * gravel, target_lufs=-16.8)
    if kind == "antstop":
        # Crisp dry leather/boot halt & slate click
        dur = 0.11
        n = int(round(dur * SR))
        halt = _damped_slate_strike(dur, 210.0, tau=0.016)
        scuff = dsp.butter_bp(dsp.pink_noise(rng, n), 350.0, 2200.0) * dsp.adsr_exp(n, 0.001, 0.022)
        return dsp.master_sfx(0.8 * halt + 0.32 * scuff, target_lufs=-17.8, fade_in_ms=0.4)
    if kind == "cantgo":
        # Subtle, non-fatiguing low hardwood/iron dead-bolt stop (146 Hz -> 98 Hz)
        dur = 0.23
        out = np.zeros(int(round(dur * SR)), dtype=np.float64)
        dsp.mix_at(out, _damped_slate_strike(0.11, 146.83, tau=0.024), 0.002, 0.85)
        dsp.mix_at(out, _damped_slate_strike(0.13, 98.00, tau=0.030), 0.076, 0.95)
        return dsp.master_sfx(dsp.butter_lp(out, 1400.0), target_lufs=-17.8)
    if kind in ("chatsnda", "chatsnd"):
        # Refined dark-wood & muted field-comms double pulse (low register, zero bright chime)
        dur = 0.32
        out = np.zeros(int(round(dur * SR)), dtype=np.float64)
        notes = (220.00, 329.63) if kind == "chatsnda" else (246.94, 369.99)
        dsp.mix_at(out, _damped_slate_strike(0.16, notes[0], tau=0.048), 0.003, 0.82)
        dsp.mix_at(out, _damped_slate_strike(0.22, notes[1], tau=0.062), 0.068, 0.92)
        return dsp.master_sfx(dsp.butter_lp(out, 2200.0), target_lufs=-17.2)
    if kind == "countdwn":
        # Precision steel field-chronometer escapement tick + low pulse
        dur = 0.26
        n = int(round(dur * SR))
        exc = np.zeros(n, dtype=np.float64)
        exc[8] = 1.0
        exc[int(0.024 * SR)] = -0.42
        tick = dsp.modal_bank(exc, [440.0, 980.0, 1890.0], [0.018, 0.010, 0.005], [1.0, 0.75, 0.45])
        pulse = _war_drum_hit(dur, 65.41, rng) * 0.35
        return dsp.master_sfx(3.8 * tick + pulse, target_lufs=-16.4)
    if kind == "30sec":
        # Urgent double low cast-iron command strike (A3 -> E4 damped bronze/iron)
        dur = 0.34
        out = np.zeros(int(round(dur * SR)), dtype=np.float64)
        dsp.mix_at(out, _damped_slate_strike(0.16, 220.0, tau=0.065) + 0.4 * _war_drum_hit(0.16, 73.42, rng), 0.003, 0.88)
        dsp.mix_at(out, _damped_slate_strike(0.22, 329.63, tau=0.080) + 0.4 * _war_drum_hit(0.22, 82.41, rng), 0.095, 1.0)
        return dsp.master_sfx(out, target_lufs=-15.6)
    if kind == "1min":
        # Deep authoritative single cast-iron command bell + low horn swell (A2/A3)
        dur = 0.44
        out = _damped_slate_strike(dur, 220.0, tau=0.14) + 0.55 * _dark_brass_voice(dur, 110.0, tau=0.22, attack=0.012)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.16), target_lufs=-15.6)
    if kind == "scoreup":
        # Crisp, unmistakable mature ascending struck-bronze register confirmation (D5 -> F#5 -> A5, 587-880 Hz + harmonics, -12.5 LUFS, #453)
        dur = 0.48
        n = int(round(dur * SR))
        out = np.zeros(n, dtype=np.float64)
        # Opening mechanical tally-counter pawl click so the exact instant points bank is tactile
        pawl = np.zeros(int(0.035 * SR), dtype=np.float64)
        pawl[4] = 1.0
        pawl[int(0.008 * SR)] = 0.62
        click = dsp.modal_bank(pawl, [1180.0, 2240.0, 3420.0], [0.009, 0.006, 0.004], [0.9, 0.8, 0.45])
        dsp.mix_at(out, click * 2.2, 0.001, 0.55)
        notes = ((0.006, 587.33, 0.24, 0.82), (0.068, 739.99, 0.26, 0.90), (0.132, 880.00, 0.33, 1.00))
        for onset, f, ndur, gain in notes:
            nt = dsp.time_grid(ndur)
            nn = len(nt)
            strike = np.zeros(nn, dtype=np.float64)
            slen = max(6, int(0.0014 * SR))
            strike[:slen] = np.sin(np.linspace(0.0, np.pi, slen)) ** 1.4
            bronze = dsp.modal_bank(
                strike,
                [f * 0.5, f, f * 2.0, f * 3.01],
                [0.11, 0.16, 0.10, 0.055],
                [0.42, 1.0, 0.48, 0.22],
            )
            harmonic = (
                0.35 * np.sin(dsp.TWO_PI * f * 0.5 * nt)
                + 1.00 * np.sin(dsp.TWO_PI * f * nt)
                + 0.42 * np.sin(dsp.TWO_PI * f * 2.0 * nt) * np.exp(-nt / 0.10)
                + 0.16 * np.sin(dsp.TWO_PI * f * 3.0 * nt) * np.exp(-nt / 0.06)
            ) * dsp.adsr_exp(nn, 0.0018, 0.145)
            dsp.mix_at(out, 4.8 * bronze + 0.72 * harmonic, onset, gain)
        out = dsp.butter_lp(dsp.butter_hp(out, 150.0, order=2), 5600.0, order=2)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.14), target_lufs=-12.5, ceiling_dbtp=-1.0)
    if kind == "scoredn":
        # Matching crisp descending struck-bronze & iron-latch loss alert (A5 -> Eb5, 880 -> 622 Hz, -12.8 LUFS, #453)
        dur = 0.40
        n = int(round(dur * SR))
        out = np.zeros(n, dtype=np.float64)
        pawl = np.zeros(int(0.04 * SR), dtype=np.float64)
        pawl[4] = 1.0
        pawl[int(0.012 * SR)] = -0.75
        latch = dsp.modal_bank(pawl, [960.0, 1880.0, 3100.0], [0.012, 0.008, 0.004], [1.0, 0.75, 0.45])
        dsp.mix_at(out, latch * 2.4, 0.001, 0.65)
        for onset, f, ndur, gain in ((0.005, 880.00, 0.19, 0.92), (0.108, 622.25, 0.27, 1.00)):
            nt = dsp.time_grid(ndur)
            nn = len(nt)
            tone = (
                0.45 * np.sin(dsp.TWO_PI * f * 0.5 * nt)
                + 1.00 * np.sin(dsp.TWO_PI * f * nt)
                + 0.46 * np.sin(dsp.TWO_PI * f * 2.0 * nt) * np.exp(-nt / 0.09)
                + 0.20 * np.sin(dsp.TWO_PI * f * 3.02 * nt) * np.exp(-nt / 0.05)
            ) * dsp.adsr_exp(nn, 0.0016, 0.125)
            dsp.mix_at(out, tone, onset, gain)
        out = dsp.butter_lp(dsp.butter_hp(out, 140.0, order=2), 5200.0, order=2)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.12), target_lufs=-12.8, ceiling_dbtp=-1.0)
    if kind in ("anthill", "underattack"):
        # Issue #453: Unmistakable mix-cutting tactical alarms (700-1450 Hz cut, adult gritty electronic-horn edge)
        if kind == "anthill":
            # Thief base-breach alarm (`sound_048_anthill.wav`): urgent alternating dual-tone klaxon (1318.5 Hz / 932.3 Hz tritone)
            dur = 1.04
            n = int(round(dur * SR))
            out = np.zeros(n, dtype=np.float64)
            klaxon_seq = (
                (0.008, 1318.51, 0.105),
                (0.118, 932.33, 0.115),
                (0.278, 1318.51, 0.105),
                (0.388, 932.33, 0.115),
                (0.548, 1318.51, 0.105),
                (0.658, 932.33, 0.115),
                (0.818, 1318.51, 0.175),
            )
            for onset, f, pdur in klaxon_seq:
                pt = dsp.time_grid(pdur)
                pn = len(pt)
                ph = dsp.TWO_PI * f * pt
                # Gritty saturated tactical klaxon: fundamental + 0.5x chest anchor + cutting 2x/3x horn partials
                raw_k = (
                    0.38 * np.sin(0.5 * ph)
                    + 1.00 * np.sin(ph)
                    + 0.52 * np.sin(2.0 * ph)
                    + 0.24 * np.sin(3.0 * ph)
                )
                klax = np.tanh(1.65 * raw_k) * dsp.adsr_exp(pn, 0.0022, pdur * 0.85, hold_sec=pdur * 0.55)
                # Crisp relay attack transient
                rel = np.zeros(pn, dtype=np.float64)
                rel[2] = 1.0
                click = dsp.modal_bank(rel, [1450.0, 2780.0], [0.006, 0.004], [0.8, 0.6])
                tail_fade = min(pn // 3, int(0.012 * SR))
                if tail_fade > 1:
                    klax[-tail_fade:] *= 0.5 + 0.5 * np.cos(np.linspace(0.0, np.pi, tail_fade))
                dsp.mix_at(out, klax + 1.5 * click, onset, 0.95)
            out = dsp.butter_lp(dsp.butter_hp(out, 240.0, order=2), 4800.0, order=2)
            return dsp.master_sfx(dsp.early_reflections(out, wet=0.12), target_lufs=-12.0, ceiling_dbtp=-1.0)
        # Colony/squad under-attack alert (`sound_058_underattack.wav`): urgent 3-burst rising tactical horn/radar pulse (784 -> 1046 Hz)
        dur = 0.76
        n = int(round(dur * SR))
        out = np.zeros(n, dtype=np.float64)
        for onset in (0.010, 0.240, 0.470):
            pt = dsp.time_grid(0.20)
            pn = len(pt)
            sweep = dsp.chirp_osc(
                pt, 783.99, 1046.50, curve=0.75, harmonics=((0.5, 0.40), (1.0, 1.0), (2.0, 0.48), (3.0, 0.20))
            )
            burst = np.tanh(1.5 * sweep) * dsp.adsr_exp(pn, 0.0025, 0.14, hold_sec=0.07)
            dsp.mix_at(out, burst, onset, 0.95)
        out = dsp.butter_lp(dsp.butter_hp(out, 220.0, order=2), 4600.0, order=2)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.14), target_lufs=-12.5, ceiling_dbtp=-1.0)
    if kind == "stun":
        # Concussive shell-shock thud + low disoriented pressure throb (zero cartoon celesta stars!)
        dur = 1.38
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        hit = _war_drum_hit(0.32, 58.0, rng)
        throb = np.sin(dsp.TWO_PI * 78.0 * t) * (0.55 + 0.45 * np.sin(dsp.TWO_PI * 4.5 * t)) * dsp.adsr_exp(n, 0.03, 0.55)
        ring = np.sin(dsp.TWO_PI * 620.0 * t + 0.3 * np.sin(dsp.TWO_PI * 3.2 * t)) * dsp.adsr_exp(n, 0.05, 0.48)
        out = np.zeros(n, dtype=np.float64)
        dsp.mix_at(out, hit, 0.0, 0.90)
        out += 0.52 * throb + 0.16 * ring
        return dsp.master_sfx(out, target_lufs=-16.0)
    if kind.startswith("ally") or kind == "playerout":
        presets = {
            "allyon": (1.40, ((0.0, 110.00, 0.36), (0.20, 146.83, 0.38), (0.42, 220.00, 0.92)), True),
            "allyyes": (1.12, ((0.0, 130.81, 0.30), (0.18, 164.81, 0.32), (0.38, 196.00, 0.70)), True),
            "allypro": (0.94, ((0.0, 146.83, 0.30), (0.22, 196.00, 0.60)), False),
            "allynot": (0.84, ((0.0, 146.83, 0.30), (0.24, 110.00, 0.56)), False),
            "allyoff": (1.36, ((0.0, 164.81, 0.32), (0.22, 155.56, 0.32), (0.46, 110.00, 0.86)), True),
            "playerout": (0.96, ((0.0, 130.81, 0.30), (0.22, 110.00, 0.30), (0.44, 87.31, 0.50)), True),
        }
        dur, seq, with_drum = presets[kind]
        out = np.zeros(int(round(dur * SR)), dtype=np.float64)
        if with_drum:
            dsp.mix_at(out, _war_drum_hit(0.45, 62.0, rng), 0.0, 0.75)
        for onset, f, ndur in seq:
            voice = _dark_brass_voice(ndur, f, tau=ndur * 0.62) + 0.45 * _dark_brass_voice(ndur, f * 2.0, tau=ndur * 0.5)
            dsp.mix_at(out, voice, onset, 0.85)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.22), target_lufs=-15.0)
    if kind == "losers":
        # Somber cinematic war-drum & low minor brass defeat cadence (D3 -> C3 -> Bb2 -> A2)
        dur = 1.95
        out = np.zeros(int(round(dur * SR)), dtype=np.float64)
        dsp.mix_at(out, _war_drum_hit(0.55, 55.0, rng), 0.02, 0.85)
        dsp.mix_at(out, _war_drum_hit(0.65, 49.0, rng), 1.00, 0.90)
        for onset, f, ndur in ((0.02, 146.83, 0.38), (0.34, 130.81, 0.38), (0.66, 116.54, 0.38), (1.00, 110.00, 0.92)):
            dsp.mix_at(out, _dark_brass_voice(ndur, f, tau=ndur * 0.65) + 0.55 * _dark_brass_voice(ndur, f * 0.5, tau=ndur * 0.65), onset, 0.85)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.25), target_lufs=-14.6)
    if kind == "winner":
        # Commanding cinematic brass & taiko victory resolve (D minor -> D major heroic low-brass power chord)
        dur = 3.35
        out = np.zeros(int(round(dur * SR)), dtype=np.float64)
        for d_on, df in ((0.02, 65.0), (0.36, 65.0), (0.54, 73.42), (1.36, 55.0)):
            dsp.mix_at(out, _war_drum_hit(0.50, df, rng), d_on, 0.82)
        fanfare = (
            (0.02, 146.83, 0.32),
            (0.36, 196.00, 0.18),
            (0.54, 220.00, 0.42),
            (0.98, 261.63, 0.36),
            (1.36, 293.66, 1.88),
        )
        for onset, f, ndur in fanfare:
            voice = 0.80 * _dark_brass_voice(ndur, f * 0.5, tau=ndur * 0.72) + 0.75 * _dark_brass_voice(ndur, f, tau=ndur * 0.68)
            dsp.mix_at(out, voice, onset, 0.85)
        for cf in (73.42, 146.83, 220.00, 369.99):
            dsp.mix_at(out, _dark_brass_voice(1.88, cf, tau=1.15, attack=0.035), 1.36, 0.48)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.26), target_lufs=-14.0, fade_out_ms=50.0)
    # mslogo -> 100% original dark cinematic tactical war-drum & low horn studio emblem
    dur = 2.25
    out = np.zeros(int(round(dur * SR)), dtype=np.float64)
    dsp.mix_at(out, _war_drum_hit(0.65, 58.0, rng), 0.04, 0.90)
    dsp.mix_at(out, _war_drum_hit(0.80, 52.0, rng), 0.52, 0.85)
    for cf in (73.42, 110.00, 146.83, 220.00):
        dsp.mix_at(out, _dark_brass_voice(1.65, cf, tau=0.95, attack=0.08), 0.52, 0.58)
    return dsp.master_sfx(dsp.early_reflections(out, wet=0.26), target_lufs=-14.8, fade_out_ms=55.0)


def synth_steam_v1_feature(name: str) -> np.ndarray:
    """Synthesize all 11 grounded, visceral 48 kHz Steam v1 feature SFX (#376, #400, #418, #422)."""
    rng = dsp.rng_for(f"steam_v1_adult_{name}")
    if name == "cliff_fall":
        # Short visceral canyon wind-shear rush + gear strap whip + loose shale edge scatter (ZERO slide whistle!)
        dur = 0.78
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        pink = dsp.pink_noise(rng, n)
        accel = np.clip(t / (dur * 0.78), 0.0, 1.0) ** 1.35 * dsp.adsr_exp(n, 0.03, 0.55, hold_sec=0.32)
        wind_lo = dsp.butter_bp(pink, 110.0, 680.0, order=2) * accel
        wind_shear = dsp.butter_bp(pink, 650.0, 2600.0, order=2) * accel * (0.68 + 0.32 * np.sin(dsp.TWO_PI * 8.5 * t))
        shale = _debris_grains(rng, n, 14, 0.01, 0.24, 380.0, 2400.0, tau=0.009)
        return dsp.master_sfx(0.85 * wind_lo + 0.55 * wind_shear + 1.6 * shale, target_lufs=-15.6, fade_out_ms=25.0)
    if name == "cliff_splat":
        # Heavy realistic stone/earth body & chitin crunch impact
        dur = 0.52
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        concussion = np.tanh(1.9 * dsp.chirp_osc(t, 94.0, 34.0, curve=0.42)) * dsp.adsr_exp(n, 0.0008, 0.095)
        crunch = dsp.butter_bp(rng.standard_normal(n), 320.0, 3400.0) * dsp.adsr_exp(n, 0.0006, 0.035)
        fracture = _debris_grains(rng, n, 24, 0.002, 0.34, 360.0, 2900.0, tau=0.011)
        return dsp.master_sfx(1.15 * concussion + 0.55 * crunch + 2.2 * fracture, target_lufs=-13.8)
    if name == "platform_glide":
        # Heavy steel cable tension, cast-iron rollers, and low mechanical drive rumble
        dur = 1.36
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        env = np.sin(np.linspace(0.0, np.pi, n)) ** 0.5
        drive = 0.7 * np.sin(dsp.TWO_PI * 58.0 * t) + 0.35 * np.sin(dsp.TWO_PI * 116.0 * t)
        rollers = dsp.butter_bp(dsp.pink_noise(rng, n), 130.0, 980.0, order=2) * (0.74 + 0.26 * np.sin(dsp.TWO_PI * 6.2 * t))
        cable = _debris_grains(rng, n, 16, 0.08, 1.24, 280.0, 1400.0, tau=0.012)
        return dsp.master_sfx((0.48 * drive + 0.62 * rollers + 0.9 * cable) * env, target_lufs=-17.2, fade_in_ms=25.0, fade_out_ms=35.0)
    if name == "platform_dock":
        # Heavy sandstone pier thud + cast-iron locking clamp slam
        dur = 0.50
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        pier = np.tanh(1.75 * dsp.chirp_osc(t, 108.0, 38.0, curve=0.45)) * dsp.adsr_exp(n, 0.0012, 0.092)
        exc = np.zeros(n, dtype=np.float64)
        exc[10] = 1.0
        exc[int(0.062 * SR)] = 0.82
        clamp = dsp.modal_bank(exc, [290.0, 620.0, 1280.0, 2140.0], [0.085, 0.055, 0.035, 0.020], [1.0, 0.85, 0.60, 0.35])
        return dsp.master_sfx(dsp.early_reflections(1.05 * pier + 3.4 * clamp, wet=0.18), target_lufs=-14.4)
    if name == "volcano_warning":
        # Deep ominous 35-80 Hz seismic rumble + sharp low industrial/tactical seismic bulkhead pulse (NO toy siren!)
        dur = 1.32
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        seismic = dsp.butter_bp(dsp.pink_noise(rng, n), 32.0, 84.0, order=3) * dsp.adsr_exp(n, 0.06, 0.85)
        sub_wave = np.tanh(1.5 * np.sin(dsp.TWO_PI * 46.0 * t)) * dsp.adsr_exp(n, 0.08, 0.78) * 0.55
        out = 0.95 * seismic + sub_wave
        for onset in (0.06, 0.46, 0.86):
            pt = dsp.time_grid(0.24)
            pulse = np.tanh(1.6 * dsp.chirp_osc(pt, 148.0, 98.0, curve=0.6, harmonics=((1.0, 1.0), (2.0, 0.45))))
            pulse *= dsp.adsr_exp(len(pt), 0.004, 0.11)
            dsp.mix_at(out, pulse + 0.5 * _damped_slate_strike(0.24, 196.0, tau=0.055), onset, 0.78)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.22), target_lufs=-14.2)
    if name == "volcano_erupt":
        # Massive 28-85 Hz caldera fracture & concussion boom + pyroclastic blast + heavy basalt boulder fallout
        dur = 1.72
        n = int(round(dur * SR))
        t = dsp.time_grid(dur)
        crack = dsp.butter_bp(rng.standard_normal(n), 450.0, 6800.0) * dsp.adsr_exp(n, 0.0005, 0.018)
        boom = np.tanh(2.2 * dsp.chirp_osc(t, 86.0, 26.0, curve=0.38, harmonics=((1.0, 1.0), (2.0, 0.45))))
        boom *= dsp.adsr_exp(n, 0.003, 0.44)
        pink = dsp.pink_noise(rng, n)
        magma = dsp.butter_bp(pink, 35.0, 480.0, order=3) * dsp.adsr_exp(n, 0.018, 0.68)
        blast = dsp.butter_bp(pink, 450.0, 2800.0, order=2) * dsp.adsr_exp(n, 0.012, 0.44)
        boulders = _debris_grains(rng, n, 52, 0.05, 1.56, 220.0, 2600.0, tau=0.016)
        mix = 0.85 * crack + 1.25 * boom + 1.0 * magma + 0.55 * blast + 2.1 * boulders
        return dsp.master_sfx(dsp.early_reflections(mix, wet=0.26), target_lufs=-12.8, fade_out_ms=50.0)
    if name == "lava_burn":
        # Superheated molten rock hiss, viscous 60-220 Hz magma churn, and thermal steam-flash crackle
        dur = 0.78
        n = int(round(dur * SR))
        pink = dsp.pink_noise(rng, n)
        steam = dsp.butter_bp(rng.standard_normal(n), 950.0, 8400.0, order=2) * dsp.adsr_exp(n, 0.004, 0.28, hold_sec=0.08)
        magma = dsp.butter_bp(pink, 58.0, 320.0, order=3) * dsp.adsr_exp(n, 0.015, 0.36)
        crackle = _debris_grains(rng, n, 30, 0.01, 0.68, 700.0, 4800.0, tau=0.005)
        return dsp.master_sfx(0.68 * steam + 0.85 * magma + 1.9 * crackle, target_lufs=-14.8)
    if name == "emote_wave":
        # Tactical harness/leather gear shift + crisp double gauntlet tap
        dur = 0.34
        n = int(round(dur * SR))
        gear = dsp.butter_bp(dsp.pink_noise(rng, n), 280.0, 2100.0) * dsp.adsr_exp(n, 0.010, 0.085)
        out = 0.48 * gear
        dsp.mix_at(out, _damped_slate_strike(0.14, 240.0, tau=0.022), 0.035, 0.75)
        dsp.mix_at(out, _damped_slate_strike(0.16, 285.0, tau=0.025), 0.115, 0.85)
        return dsp.master_sfx(out, target_lufs=-16.8)
    if name == "emote_cheer":
        # Armored fist/chest salute thud + warm low war-horn fifth (D3 + A3)
        dur = 0.56
        out = np.zeros(int(round(dur * SR)), dtype=np.float64)
        dsp.mix_at(out, _war_drum_hit(0.28, 78.0, rng), 0.005, 0.80)
        dsp.mix_at(out, _dark_brass_voice(0.46, 146.83, tau=0.24, attack=0.018), 0.03, 0.75)
        dsp.mix_at(out, _dark_brass_voice(0.44, 220.00, tau=0.22, attack=0.022), 0.06, 0.65)
        return dsp.master_sfx(dsp.early_reflections(out, wet=0.18), target_lufs=-15.4)
    if name == "emote_taunt":
        # Heavy double chitin/armor chest-beat thud + steel weapon rack clack (zero slide whistle!)
        dur = 0.48
        n = int(round(dur * SR))
        out = np.zeros(n, dtype=np.float64)
        dsp.mix_at(out, _war_drum_hit(0.20, 84.0, rng), 0.01, 0.85)
        dsp.mix_at(out, _war_drum_hit(0.24, 76.0, rng), 0.15, 0.95)
        exc = np.zeros(n, dtype=np.float64)
        exc[int(0.27 * SR)] = 1.0
        exc[int(0.31 * SR)] = 0.78
        rack = dsp.modal_bank(exc, [460.0, 1080.0, 2150.0], [0.024, 0.015, 0.009], [0.9, 0.75, 0.45])
        return dsp.master_sfx(out + 3.0 * rack, target_lufs=-15.2)
    # emote_dance: rhythmic 4-beat heavy combat-boot & armored chitin stomp cadence on packed earth
    dur = 0.84
    n = int(round(dur * SR))
    out = np.zeros(n, dtype=np.float64)
    for idx, onset in enumerate((0.01, 0.19, 0.37, 0.55)):
        f_boot = 82.0 if (idx % 2 == 0) else 96.0
        dsp.mix_at(out, _war_drum_hit(0.18, f_boot, rng), onset, 0.85)
        grit = _debris_grains(rng, int(0.12 * SR), 8, 0.002, 0.08, 380.0, 2400.0, tau=0.007)
        dsp.mix_at(out, grit, onset, 1.5)
    return dsp.master_sfx(out, target_lufs=-15.5)
