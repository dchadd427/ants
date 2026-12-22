#include "ants_app/audio_mixer.hpp"
#include "ants_app/attack_alerts.hpp"
#include "ants_app/tactical_ping.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ants::app {
namespace {

constexpr uint32_t kSynthRate = 44100u;
constexpr double kTwoPi = 6.28318530717958647692;

ants::assets::SoundClip build_synth_clip(uint32_t sound_id,
                                         const char* name,
                                         const std::vector<float>& samples,
                                         uint32_t sample_rate) {
    ants::assets::SoundClip clip{};
    clip.id = sound_id;
    clip.name = name;
    clip.filename = name;
    clip.format.format_tag = 1;
    clip.format.channels = 1;
    clip.format.samples_per_sec = sample_rate;
    clip.format.bits_per_sample = 16;
    clip.format.block_align = 2;
    clip.format.avg_bytes_per_sec = sample_rate * 2u;

    // Normalize with gentle soft-clipping and click-free fade-out tail.
    float peak = 0.0f;
    for (float s : samples) {
        const float a = std::fabs(s);
        if (a > peak) peak = a;
    }
    const float norm = (peak > 1e-5f) ? (0.86f / peak) : 1.0f;
    const size_t n = samples.size();
    const size_t fade_len = std::min<size_t>(n, static_cast<size_t>(sample_rate / 80u));
    clip.pcm_data.resize(n * 2u);
    for (size_t i = 0; i < n; ++i) {
        float env = 1.0f;
        if (i + fade_len >= n && fade_len > 0u) {
            env = static_cast<float>(n - 1u - i) / static_cast<float>(fade_len);
        }
        const float x = std::tanh(samples[i] * norm * 1.12f) * env;
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(x * 32767.0f)), -32768, 32767);
        const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(q));
        clip.pcm_data[i * 2u + 0u] = static_cast<uint8_t>(u & 0xFFu);
        clip.pcm_data[i * 2u + 1u] = static_cast<uint8_t>((u >> 8u) & 0xFFu);
    }
    return clip;
}

void add_tone(std::vector<float>& buf,
              double start_sec,
              double dur_sec,
              double freq_start,
              double freq_end,
              double glide_sec,
              double attack_sec,
              double decay_tau,
              double amp,
              double h2_amp,
              double h3_amp) {
    const size_t i0 = static_cast<size_t>(std::max(0.0, start_sec * static_cast<double>(kSynthRate)));
    const size_t len = static_cast<size_t>(std::max(0.0, dur_sec * static_cast<double>(kSynthRate)));
    const size_t i1 = std::min(buf.size(), i0 + len);
    double phase = 0.0;
    for (size_t i = i0; i < i1; ++i) {
        const double lt = static_cast<double>(i - i0) / static_cast<double>(kSynthRate);
        const double g = (glide_sec > 1e-6) ? std::min(1.0, lt / glide_sec) : 1.0;
        const double smooth_g = g * g * (3.0 - 2.0 * g);
        const double freq = freq_start + (freq_end - freq_start) * smooth_g;
        phase += (kTwoPi * freq) / static_cast<double>(kSynthRate);
        const double atk = (attack_sec > 1e-6) ? std::min(1.0, lt / attack_sec) : 1.0;
        const double dec = std::exp(-lt / decay_tau);
        // Smooth end taper over final 12 ms so notes never click.
        const double rem = dur_sec - lt;
        const double tail = (rem < 0.012) ? std::max(0.0, rem / 0.012) : 1.0;
        const double wave = std::sin(phase)
                          + h2_amp * std::sin(phase * 2.0) * std::exp(-lt / (decay_tau * 0.65))
                          + h3_amp * std::sin(phase * 3.01) * std::exp(-lt / (decay_tau * 0.35));
        buf[i] += static_cast<float>(amp * atk * dec * tail * wave);
    }
}

}  // namespace

void AudioMixer::init_synth_ping_clips() {
    // 0: Danger (!) — Urgent tactical twin radar alert chime (sharp B5 double-ping with punchy low anchor).
    {
        std::vector<float> buf(static_cast<size_t>(0.48 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.16, 932.33, 987.77, 0.014, 0.003, 0.068, 0.72, 0.30, 0.14);
        add_tone(buf, 0.000, 0.09, 246.94, 220.00, 0.030, 0.002, 0.030, 0.28, 0.10, 0.00);
        add_tone(buf, 0.125, 0.34, 987.77, 1046.50, 0.016, 0.003, 0.115, 0.88, 0.34, 0.18);
        add_tone(buf, 0.125, 0.24, 1479.98, 1567.98, 0.016, 0.004, 0.075, 0.24, 0.08, 0.00);
        add_tone(buf, 0.125, 0.10, 261.63, 246.94, 0.030, 0.002, 0.035, 0.30, 0.08, 0.00);
        synth_ping_clips_[0] = build_synth_clip(kPingSoundDanger, "ping_danger", buf, kSynthRate);
    }

    // 1: Missing (?) — Rising questioning sonar bell chime (F#5 -> A5 -> D6 upward inflection).
    {
        std::vector<float> buf(static_cast<size_t>(0.54 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.20, 739.99, 880.00, 0.055, 0.004, 0.085, 0.70, 0.22, 0.08);
        add_tone(buf, 0.125, 0.40, 1108.73, 1244.51, 0.045, 0.004, 0.150, 0.85, 0.28, 0.12);
        add_tone(buf, 0.125, 0.28, 1760.00, 1864.66, 0.045, 0.005, 0.085, 0.20, 0.06, 0.00);
        synth_ping_clips_[1] = build_synth_clip(kPingSoundMissing, "ping_missing", buf, kSynthRate);
    }

    // 2: Assistance (+) — Bright 3-note rising support beacon (C6 -> E6 -> G6 crystalline triad).
    {
        std::vector<float> buf(static_cast<size_t>(0.58 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.22, 1046.50, 1046.50, 0.001, 0.004, 0.090, 0.62, 0.18, 0.06);
        add_tone(buf, 0.075, 0.26, 1318.51, 1318.51, 0.001, 0.004, 0.110, 0.68, 0.20, 0.07);
        add_tone(buf, 0.150, 0.42, 1567.98, 1567.98, 0.001, 0.004, 0.165, 0.80, 0.22, 0.08);
        add_tone(buf, 0.150, 0.36, 523.25, 523.25, 0.001, 0.006, 0.150, 0.30, 0.10, 0.00);
        synth_ping_clips_[2] = build_synth_clip(kPingSoundAssistance, "ping_assist", buf, kSynthRate);
    }

    // 3: Attack (X) — Assertive target-lock double-strike chime (crisp metallic lock + A5/E6 power sting).
    {
        std::vector<float> buf(static_cast<size_t>(0.48 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.05, 1680.00, 560.00, 0.018, 0.0015, 0.018, 0.55, 0.25, 0.12);
        add_tone(buf, 0.000, 0.14, 659.25, 659.25, 0.001, 0.0025, 0.060, 0.66, 0.28, 0.14);
        add_tone(buf, 0.000, 0.09, 220.00, 185.00, 0.025, 0.002, 0.032, 0.38, 0.12, 0.00);
        add_tone(buf, 0.105, 0.36, 880.00, 880.00, 0.001, 0.0025, 0.135, 0.84, 0.32, 0.16);
        add_tone(buf, 0.105, 0.28, 1318.51, 1318.51, 0.001, 0.003, 0.105, 0.42, 0.14, 0.06);
        add_tone(buf, 0.105, 0.16, 440.00, 440.00, 0.001, 0.002, 0.065, 0.36, 0.14, 0.00);
        synth_ping_clips_[3] = build_synth_clip(kPingSoundAttack, "ping_attack", buf, kSynthRate);
    }

    // 4: On My Way (>>) — Crisp forward-motion propulsion chime (swift D5->A5 glide into bright D6/A6 beacon).
    {
        std::vector<float> buf(static_cast<size_t>(0.52 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.18, 587.33, 880.00, 0.065, 0.003, 0.080, 0.70, 0.22, 0.08);
        add_tone(buf, 0.115, 0.39, 1174.66, 1174.66, 0.001, 0.004, 0.145, 0.86, 0.24, 0.10);
        add_tone(buf, 0.115, 0.30, 587.33, 587.33, 0.001, 0.005, 0.120, 0.34, 0.12, 0.00);
        add_tone(buf, 0.115, 0.22, 1760.00, 1760.00, 0.001, 0.006, 0.075, 0.18, 0.05, 0.00);
        synth_ping_clips_[4] = build_synth_clip(kPingSoundOnMyWay, "ping_omw", buf, kSynthRate);
    }
}

void AudioMixer::init_synth_chime_clips() {
    // 0: Step complete (~0.32 s) — Crisp, gentle 2-note soft-bell chime (G5 -> B5).
    {
        std::vector<float> buf(static_cast<size_t>(0.32 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.190, 783.99, 783.99, 0.001, 0.006, 0.062, 0.68, 0.16, 0.04);
        add_tone(buf, 0.085, 0.235, 987.77, 987.77, 0.001, 0.006, 0.082, 0.82, 0.15, 0.04);
        synth_chime_clips_[0] = build_synth_clip(kTutorialSoundStep, "tutorial_step", buf, kSynthRate);
    }

    // 1: Lesson complete (~0.55 s) — Simple, uplifting 3-note ascending bell triad (C5 -> E5 -> G5).
    {
        std::vector<float> buf(static_cast<size_t>(0.55 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.260, 523.25, 523.25, 0.001, 0.007, 0.095, 0.64, 0.18, 0.04);
        add_tone(buf, 0.095, 0.290, 659.25, 659.25, 0.001, 0.007, 0.110, 0.72, 0.17, 0.04);
        add_tone(buf, 0.190, 0.360, 783.99, 783.99, 0.001, 0.007, 0.135, 0.84, 0.16, 0.04);
        add_tone(buf, 0.190, 0.320, 523.25, 523.25, 0.001, 0.012, 0.125, 0.22, 0.06, 0.00);
        synth_chime_clips_[1] = build_synth_clip(kTutorialSoundLesson, "tutorial_lesson", buf, kSynthRate);
    }

    // 2: Track graduated (~0.85 s) — Warm 4-note completion arpeggio (C5 -> E5 -> G5 -> C6) with gentle shimmer tail.
    {
        std::vector<float> buf(static_cast<size_t>(0.85 * static_cast<double>(kSynthRate)), 0.0f);
        add_tone(buf, 0.000, 0.320, 523.25, 523.25, 0.001, 0.007, 0.115, 0.58, 0.18, 0.04);
        add_tone(buf, 0.095, 0.340, 659.25, 659.25, 0.001, 0.007, 0.125, 0.64, 0.17, 0.04);
        add_tone(buf, 0.190, 0.380, 783.99, 783.99, 0.001, 0.007, 0.145, 0.72, 0.16, 0.04);
        add_tone(buf, 0.285, 0.565, 1046.50, 1046.50, 0.001, 0.008, 0.210, 0.86, 0.15, 0.04);
        add_tone(buf, 0.285, 0.520, 783.99, 783.99, 0.001, 0.018, 0.200, 0.24, 0.05, 0.00);
        add_tone(buf, 0.285, 0.520, 523.25, 523.25, 0.001, 0.018, 0.200, 0.20, 0.05, 0.00);
        add_tone(buf, 0.320, 0.500, 1318.51, 1318.51, 0.001, 0.035, 0.180, 0.14, 0.04, 0.00);
        add_tone(buf, 0.340, 0.460, 2093.00, 2093.00, 0.001, 0.045, 0.140, 0.07, 0.00, 0.00);
        synth_chime_clips_[2] = build_synth_clip(kTutorialSoundGraduated, "tutorial_graduated", buf, kSynthRate);
    }

    // Match the invite cue in electron-client/renderer/lobby_audio.js (D5 then A5).
    {
        std::vector<float> buf(static_cast<size_t>(0.56 * kSynthRate), 0.0f);
        add_tone(buf, 0.000, 0.490, 587.33, 587.33, 0.001, 0.006, 0.12, 0.68, 0.16, 0.04);
        add_tone(buf, 0.115, 0.445, 880.00, 880.00, 0.001, 0.006, 0.12, 0.82, 0.15, 0.04);
        synth_chime_clips_[3] = build_synth_clip(kLobbyReadyReminder, "lobby_ready", buf, kSynthRate);
    }
}

void AudioMixer::init_synth_attack_alert_clips() {
    // Brief (~0.24 s), warm, non-fatiguing tactical radar alert cue: subtle two-pulse muted sonar tap
    // (F#5 -> D5) with a soft low anchor so combat warnings read immediately without ear fatigue.
    std::vector<float> buf(static_cast<size_t>(0.24 * static_cast<double>(kSynthRate)), 0.0f);
    add_tone(buf, 0.000, 0.095, 739.99, 710.00, 0.030, 0.004, 0.034, 0.60, 0.16, 0.04);
    add_tone(buf, 0.000, 0.070, 293.66, 277.18, 0.025, 0.004, 0.024, 0.24, 0.06, 0.00);
    add_tone(buf, 0.082, 0.155, 587.33, 554.37, 0.035, 0.004, 0.052, 0.72, 0.18, 0.04);
    add_tone(buf, 0.082, 0.110, 220.00, 207.65, 0.030, 0.004, 0.036, 0.26, 0.06, 0.00);
    synth_attack_alert_clips_[0] = build_synth_clip(kAttackAlertSoundId, "attack_alert", buf, kSynthRate);
}

}  // namespace ants::app
