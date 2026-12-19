#include "audio_mixer_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ants::app {

bool AudioMixer::any_ambience_active_locked() const noexcept {
    if (storm_.enabled || storm_.gain_now > 1e-5f || storm_.thunder_active ||
        storm_.snow_enabled || storm_.snow_gain_now > 1e-5f ||
        storm_.nature.target_mode != NatureAmbience::None) {
        return true;
    }
    for (float g : storm_.nature.mode_gain) {
        if (g > 1e-6f) return true;
    }
    if (biome_ambient_) {
        if (biome_ambient_->current && biome_ambient_->current->active) return true;
        if (biome_ambient_->outgoing && biome_ambient_->outgoing->active) return true;
    }
    return false;
}

void AudioMixer::set_storm_ambience(bool enabled) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (enabled && !any_ambience_active_locked()) {
        storm_.weather_gain_now =
            (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    }
    storm_.enabled = enabled;
}

bool AudioMixer::storm_ambience_enabled() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return storm_.enabled;
}

void AudioMixer::set_snow_ambience(bool enabled) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (enabled && !any_ambience_active_locked()) {
        storm_.weather_gain_now =
            (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    }
    storm_.snow_enabled = enabled;
}

bool AudioMixer::snow_ambience_enabled() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return storm_.snow_enabled;
}

void AudioMixer::set_nature_ambience(NatureAmbience mode) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const uint8_t raw = static_cast<uint8_t>(mode);
    const NatureAmbience sanitized =
        (raw <= static_cast<uint8_t>(NatureAmbience::Overcast)) ? mode : NatureAmbience::None;
    if (sanitized != NatureAmbience::None && !any_ambience_active_locked()) {
        storm_.weather_gain_now =
            (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    }
    storm_.nature.target_mode = sanitized;
}

NatureAmbience AudioMixer::nature_ambience() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return storm_.nature.target_mode;
}

void AudioMixer::trigger_storm_thunder(float intensity) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const float clamped = std::isfinite(intensity) ? std::clamp(intensity, 0.0f, 1.0f) : 0.0f;
    if (clamped <= 0.01f) return;
    uint32_t x = storm_.rng_l ^ (storm_.rng_r + 0x9E3779B9u);
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    if (x == 0u) x = 0xA3C59AC3u;
    const float r01 = static_cast<float>(x & 0xFFFFu) / 65535.0f;
    const float pan = -0.34f + 0.68f * r01;
    storm_.thunder_active = true;
    storm_.thunder_time = 0.0f;
    storm_.thunder_dur = 3.6f + 1.2f * r01;
    storm_.thunder_amp = clamped;
    storm_.thunder_pan_l = std::clamp(0.75f - pan * 0.45f, 0.35f, 1.0f);
    storm_.thunder_pan_r = std::clamp(0.75f + pan * 0.45f, 0.35f, 1.0f);
    storm_.thunder_phase = r01 * 6.2831853f;
}

void AudioMixer::mix_ambience_bus_locked(float* out_stereo_f32, size_t num_frames, float ramp_step) {
    if (num_frames == 0u) return;

    const bool rain_running = storm_.enabled || storm_.gain_now > 1e-5f || storm_.thunder_active;
    const bool snow_running = storm_.snow_enabled || storm_.snow_gain_now > 1e-5f;
    bool nature_running = (storm_.nature.target_mode != NatureAmbience::None);
    for (float g : storm_.nature.mode_gain) {
        if (g > 1e-6f) {
            nature_running = true;
            break;
        }
    }
    const bool biome_cur_running =
        biome_ambient_ && biome_ambient_->current && biome_ambient_->current->active;
    const bool biome_out_running =
        biome_ambient_ && biome_ambient_->outgoing && biome_ambient_->outgoing->active;

    if (!rain_running && !snow_running && !nature_running && !biome_cur_running && !biome_out_running) {
        return;
    }

    const double sr = std::max<double>(1.0, static_cast<double>(output_sample_rate_));
    const float storm_dt = 1.0f / static_cast<float>(sr);
    const float weather_target =
        (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));

    // Pre-decode looping Biome Ambient Soundscape stream decks (current + outgoing crossfade)
    static constexpr size_t kStackChunk = 1024u;
    float stack_cur[kStackChunk * 2u];
    float stack_out[kStackChunk * 2u];
    std::vector<float> heap_cur;
    std::vector<float> heap_out;
    float* cur_pcm = nullptr;
    float* out_pcm = nullptr;

    if (biome_cur_running) {
        if (num_frames <= kStackChunk) {
            cur_pcm = stack_cur;
        } else {
            heap_cur.resize(num_frames * 2u, 0.0f);
            cur_pcm = heap_cur.data();
        }
        bool eof = false;
        (void)biome_ambient_->current->source.read_stereo_frames(
            cur_pcm, num_frames, output_sample_rate_, true, eof);
    }
    if (biome_out_running) {
        if (num_frames <= kStackChunk) {
            out_pcm = stack_out;
        } else {
            heap_out.resize(num_frames * 2u, 0.0f);
            out_pcm = heap_out.data();
        }
        bool eof = false;
        (void)biome_ambient_->outgoing->source.read_stereo_frames(
            out_pcm, num_frames, output_sample_rate_, true, eof);
    }

    const float storm_fade_step = 1.0f / std::max(1.0f, 0.60f * static_cast<float>(sr));
    const float storm_hp_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 220.0 / sr));
    const float storm_lp_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 3400.0 / sr));
    const float storm_th_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 140.0 / sr));
    const float snow_hp_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 180.0 / sr));
    const float snow_lp_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 920.0 / sr));
    const float snow_air_hp_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 2400.0 / sr));
    const float snow_air_lp_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 5200.0 / sr));
    static constexpr float kTwoPi = 6.283185307179586f;
    static constexpr float kPi = 3.141592653589793f;
    static constexpr float kInvTwoPi = 1.0f / kTwoPi;
    static constexpr float kHalfPi = 0.5f * kPi;

    struct CricketSpec {
        float base_hz;
        float cycle_sec;
        uint32_t pulses;
        float pulse_period;
        float pulse_on;
        float drift_rate;
        float pan_l;
        float pan_r;
        float gain;
    };
    static constexpr std::array<CricketSpec, 3> kCrickets = {{
        {4120.0f, 0.68f, 3u, 0.036f, 0.022f, 0.82f, 0.78f, 0.30f, 0.017f},
        {4480.0f, 0.89f, 4u, 0.034f, 0.020f, 0.63f, 0.28f, 0.78f, 0.015f},
        {4290.0f, 1.17f, 3u, 0.038f, 0.022f, 0.47f, 0.44f, 0.56f, 0.0085f},
    }};
    const float nyquist_safe_hz = 0.45f * static_cast<float>(sr);
    const float nat_hp140_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 140.0 / sr));
    const float nat_lp520_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 520.0 / sr));
    const float nat_lp1900_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 1900.0 / sr));
    const float nat_lp3800_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 3800.0 / sr));
    const float bird_lp_clear_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 4400.0 / sr));
    const float bird_lp_muted_a = static_cast<float>(1.0 - std::exp(-6.2831853 * 2400.0 / sr));
    const float snow_two_pi_dt = 6.2831853f * storm_dt;
    const float drop_r = static_cast<float>(std::exp(-3.14159265 * 420.0 / sr));
    const float drop_c1 = 2.0f * drop_r * static_cast<float>(std::cos(6.2831853 * 2400.0 / sr));
    const float drop_c2 = -(drop_r * drop_r);

    const auto storm_white = [](uint32_t& s) noexcept -> float {
        uint32_t x = s;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s = (x != 0u) ? x : 0x6D2B79F5u;
        return static_cast<float>(static_cast<int32_t>(s)) * (1.0f / 2147483648.0f);
    };
    const auto wrap_phase = [](float& p) noexcept {
        if (p >= kTwoPi) p -= kTwoPi * std::floor(p * kInvTwoPi);
    };
    const auto fast_sin = [](float x) noexcept -> float {
        float t = x * kInvTwoPi;
        t -= std::floor(t);
        const float u = t * 2.0f - 1.0f;
        const float y = -4.0f * u * (1.0f - std::fabs(u));
        return 0.225f * (y * std::fabs(y) - y) + y;
    };
    const auto fast_cos = [&](float x) noexcept -> float { return fast_sin(x + kHalfPi); };
    const auto rand_u32 = [](uint32_t& s) noexcept -> uint32_t {
        uint32_t x = s;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        s = (x != 0u) ? x : 0x6D2B79F5u;
        return s;
    };
    const auto rand01 = [&](uint32_t& s) noexcept -> float {
        return static_cast<float>(rand_u32(s) & 0xFFFFFFu) * (1.0f / 16777215.0f);
    };

    float rain_gust_l = 0.94f, rain_gust_r = 0.94f;
    float snow_gust_l = 0.74f, snow_gust_r = 0.74f, snow_svf_fl = 0.05f, snow_svf_fr = 0.05f;
    float nat_gust_l = 0.85f, nat_gust_r = 0.85f, cic_mod_l = 0.5f, cic_mod_r = 0.5f;
    bool rain_gust_init = false, snow_gust_init = false, nat_gust_init = false, cic_init = false;

    for (size_t f = 0u; f < num_frames; ++f) {
        storm_.weather_gain_now += std::clamp(weather_target - storm_.weather_gain_now, -ramp_step, ramp_step);
        float sl = 0.0f;
        float sr_out = 0.0f;

        if (biome_cur_running && cur_pcm != nullptr) {
            auto& deck = *biome_ambient_->current;
            const float step = deck.fade_rate_per_sec * storm_dt;
            deck.gain_now += std::clamp(deck.gain_target - deck.gain_now, -step, step);
            // Smooth cosine crossfade curve for seamless equal-power ambient transitions
            const float env = std::sin(std::clamp(deck.gain_now, 0.0f, 1.0f) * kHalfPi);
            sl += cur_pcm[f * 2u + 0u] * env;
            sr_out += cur_pcm[f * 2u + 1u] * env;
        }
        if (biome_out_running && out_pcm != nullptr) {
            auto& deck = *biome_ambient_->outgoing;
            if (deck.active) {
                const float step = deck.fade_rate_per_sec * storm_dt;
                deck.gain_now += std::clamp(deck.gain_target - deck.gain_now, -step, step);
                const float env = std::sin(std::clamp(deck.gain_now, 0.0f, 1.0f) * kHalfPi);
                sl += out_pcm[f * 2u + 0u] * env;
                sr_out += out_pcm[f * 2u + 1u] * env;
                if (deck.gain_target <= 0.0f && deck.gain_now <= 1e-5f) {
                    deck.gain_now = 0.0f;
                    deck.active = false;
                }
            }
        }

        if (rain_running) {
            const float target_g = storm_.enabled ? 1.0f : 0.0f;
            storm_.gain_now += std::clamp(target_g - storm_.gain_now, -storm_fade_step, storm_fade_step);
            storm_.gust_phase += storm_dt * 0.68f;
            if (storm_.gust_phase > 6.2831853f) storm_.gust_phase -= 6.2831853f;
            const float wl = storm_white(storm_.rng_l);
            const float wr = storm_white(storm_.rng_r);
            if (storm_.gain_now > 1e-6f) {
                storm_.pink_l[0] = 0.99765f * storm_.pink_l[0] + wl * 0.0990460f;
                storm_.pink_l[1] = 0.96300f * storm_.pink_l[1] + wl * 0.2965164f;
                storm_.pink_l[2] = 0.57000f * storm_.pink_l[2] + wl * 1.0526913f;
                const float rl = (storm_.pink_l[0] + storm_.pink_l[1] + storm_.pink_l[2] + wl * 0.1848f) * 0.14f;
                storm_.hp_l += storm_hp_a * (rl - storm_.hp_l);
                storm_.lp_l += storm_lp_a * ((rl - storm_.hp_l) - storm_.lp_l);
                const float imp_l = ((storm_.rng_l & 0xFFFFu) < 42u) ? (wl * 0.24f) : 0.0f;
                const float d_l = imp_l + drop_c1 * storm_.drop_y1_l + drop_c2 * storm_.drop_y2_l;
                storm_.drop_y2_l = storm_.drop_y1_l;
                storm_.drop_y1_l = d_l;

                storm_.pink_r[0] = 0.99765f * storm_.pink_r[0] + wr * 0.0990460f;
                storm_.pink_r[1] = 0.96300f * storm_.pink_r[1] + wr * 0.2965164f;
                storm_.pink_r[2] = 0.57000f * storm_.pink_r[2] + wr * 1.0526913f;
                const float rr = (storm_.pink_r[0] + storm_.pink_r[1] + storm_.pink_r[2] + wr * 0.1848f) * 0.14f;
                storm_.hp_r += storm_hp_a * (rr - storm_.hp_r);
                storm_.lp_r += storm_lp_a * ((rr - storm_.hp_r) - storm_.lp_r);
                const float imp_r = ((storm_.rng_r & 0xFFFFu) < 42u) ? (wr * 0.24f) : 0.0f;
                const float d_r = imp_r + drop_c1 * storm_.drop_y1_r + drop_c2 * storm_.drop_y2_r;
                storm_.drop_y2_r = storm_.drop_y1_r;
                storm_.drop_y1_r = d_r;

                if (!rain_gust_init || (f & 15u) == 0u) {
                    rain_gust_l = 0.94f + 0.10f * fast_sin(storm_.gust_phase);
                    rain_gust_r = 0.94f + 0.10f * fast_cos(storm_.gust_phase * 0.77f + 1.1f);
                    rain_gust_init = true;
                }
                sl += (storm_.lp_l * 0.22f + d_l * 0.06f) * rain_gust_l * storm_.gain_now;
                sr_out += (storm_.lp_r * 0.22f + d_r * 0.06f) * rain_gust_r * storm_.gain_now;
            }
            if (storm_.thunder_active) {
                if (!storm_.enabled && storm_.gain_now <= 1e-6f) {
                    storm_.thunder_active = false;
                } else {
                    storm_.thunder_time += storm_dt;
                    if (storm_.thunder_time >= storm_.thunder_dur) {
                        storm_.thunder_active = false;
                    } else {
                        const float tt = storm_.thunder_time;
                        const float u = tt / storm_.thunder_dur;
                        const float atk = std::clamp(tt / 0.18f, 0.0f, 1.0f);
                        const float dec = std::exp(-tt * 0.68f);
                        const float roll = 0.52f + 0.48f * (0.5f + 0.5f * fast_sin(tt * 4.8f + storm_.thunder_phase) * fast_cos(tt * 2.1f));
                        const float tail = 1.0f - std::clamp((u - 0.78f) / 0.22f, 0.0f, 1.0f);
                        const float env = atk * dec * roll * tail * storm_.thunder_amp * storm_.gain_now;
                        storm_.th_lp1_l += storm_th_a * (wl - storm_.th_lp1_l);
                        storm_.th_lp2_l += storm_th_a * (storm_.th_lp1_l - storm_.th_lp2_l);
                        storm_.th_lp1_r += storm_th_a * (wr - storm_.th_lp1_r);
                        storm_.th_lp2_r += storm_th_a * (storm_.th_lp1_r - storm_.th_lp2_r);
                        sl += std::tanh(storm_.th_lp2_l * 16.0f) * (0.56f * env * storm_.thunder_pan_l);
                        sr_out += std::tanh(storm_.th_lp2_r * 16.0f) * (0.56f * env * storm_.thunder_pan_r);
                    }
                }
            }
        }
        if (snow_running) {
            const float snow_target = storm_.snow_enabled ? 1.0f : 0.0f;
            storm_.snow_gain_now += std::clamp(snow_target - storm_.snow_gain_now, -storm_fade_step, storm_fade_step);
            if (storm_.snow_gain_now > 1e-6f) {
                storm_.snow_gust_phase_a += storm_dt * 0.58f;
                if (storm_.snow_gust_phase_a > 6.2831853f) storm_.snow_gust_phase_a -= 6.2831853f;
                storm_.snow_gust_phase_b += storm_dt * 0.37f;
                if (storm_.snow_gust_phase_b > 6.2831853f) storm_.snow_gust_phase_b -= 6.2831853f;
                storm_.snow_whistle_phase += storm_dt * 0.82f;
                if (storm_.snow_whistle_phase > 6.2831853f) storm_.snow_whistle_phase -= 6.2831853f;

                const float swl = storm_white(storm_.snow_rng_l);
                const float swr = storm_white(storm_.snow_rng_r);

                storm_.snow_pink_l[0] = 0.99765f * storm_.snow_pink_l[0] + swl * 0.0990460f;
                storm_.snow_pink_l[1] = 0.96300f * storm_.snow_pink_l[1] + swl * 0.2965164f;
                storm_.snow_pink_l[2] = 0.57000f * storm_.snow_pink_l[2] + swl * 1.0526913f;
                const float spl = (storm_.snow_pink_l[0] + storm_.snow_pink_l[1] + storm_.snow_pink_l[2] + swl * 0.1848f) * 0.14f;

                storm_.snow_pink_r[0] = 0.99765f * storm_.snow_pink_r[0] + swr * 0.0990460f;
                storm_.snow_pink_r[1] = 0.96300f * storm_.snow_pink_r[1] + swr * 0.2965164f;
                storm_.snow_pink_r[2] = 0.57000f * storm_.snow_pink_r[2] + swr * 1.0526913f;
                const float spr = (storm_.snow_pink_r[0] + storm_.snow_pink_r[1] + storm_.snow_pink_r[2] + swr * 0.1848f) * 0.14f;

                storm_.snow_hp_l += snow_hp_a * (spl - storm_.snow_hp_l);
                const float sbl = spl - storm_.snow_hp_l;
                storm_.snow_lp1_l += snow_lp_a * (sbl - storm_.snow_lp1_l);
                storm_.snow_lp2_l += snow_lp_a * (storm_.snow_lp1_l - storm_.snow_lp2_l);

                storm_.snow_hp_r += snow_hp_a * (spr - storm_.snow_hp_r);
                const float sbr = spr - storm_.snow_hp_r;
                storm_.snow_lp1_r += snow_lp_a * (sbr - storm_.snow_lp1_r);
                storm_.snow_lp2_r += snow_lp_a * (storm_.snow_lp1_r - storm_.snow_lp2_r);

                if (!snow_gust_init || (f & 15u) == 0u) {
                    snow_gust_l = 0.74f + 0.20f * fast_sin(storm_.snow_gust_phase_a) + 0.10f * fast_cos(storm_.snow_gust_phase_b);
                    snow_gust_r = 0.74f + 0.20f * fast_cos(storm_.snow_gust_phase_a * 0.85f + 1.2f) + 0.10f * fast_sin(storm_.snow_gust_phase_b * 1.15f);
                    const float fc_l = 410.0f + 115.0f * fast_sin(storm_.snow_whistle_phase) + 55.0f * fast_sin(storm_.snow_gust_phase_a);
                    const float fc_r = 465.0f + 115.0f * fast_cos(storm_.snow_whistle_phase * 0.87f + 0.9f) + 55.0f * fast_cos(storm_.snow_gust_phase_b);
                    snow_svf_fl = std::clamp(fc_l * snow_two_pi_dt, 0.002f, 0.45f);
                    snow_svf_fr = std::clamp(fc_r * snow_two_pi_dt, 0.002f, 0.45f);
                    snow_gust_init = true;
                }
                constexpr float kSnowSvfDamp = 0.22f;
                storm_.snow_svf_lp_l += snow_svf_fl * storm_.snow_svf_bp_l;
                storm_.snow_svf_bp_l += snow_svf_fl * (sbl - storm_.snow_svf_lp_l - kSnowSvfDamp * storm_.snow_svf_bp_l);
                storm_.snow_svf_lp_r += snow_svf_fr * storm_.snow_svf_bp_r;
                storm_.snow_svf_bp_r += snow_svf_fr * (sbr - storm_.snow_svf_lp_r - kSnowSvfDamp * storm_.snow_svf_bp_r);

                storm_.snow_air_hp_l += snow_air_hp_a * (spl - storm_.snow_air_hp_l);
                storm_.snow_air_lp_l += snow_air_lp_a * ((spl - storm_.snow_air_hp_l) - storm_.snow_air_lp_l);
                storm_.snow_air_hp_r += snow_air_hp_a * (spr - storm_.snow_air_hp_r);
                storm_.snow_air_lp_r += snow_air_lp_a * ((spr - storm_.snow_air_hp_r) - storm_.snow_air_lp_r);

                const float whistle_l = 0.055f + 0.035f * std::max(0.0f, snow_gust_l - 0.65f);
                const float whistle_r = 0.055f + 0.035f * std::max(0.0f, snow_gust_r - 0.65f);
                sl += (storm_.snow_lp2_l * 0.24f + storm_.snow_svf_bp_l * whistle_l + storm_.snow_air_lp_l * 0.055f) * snow_gust_l * storm_.snow_gain_now;
                sr_out += (storm_.snow_lp2_r * 0.24f + storm_.snow_svf_bp_r * whistle_r + storm_.snow_air_lp_r * 0.055f) * snow_gust_r * storm_.snow_gain_now;
            }
        }
        if (nature_running) {
            auto& nat = storm_.nature;
            const uint8_t target_raw = static_cast<uint8_t>(nat.target_mode);
            float g_total = 0.0f;
            for (size_t m = 0u; m < nat.mode_gain.size(); ++m) {
                const float m_target = (target_raw == static_cast<uint8_t>(m + 1u)) ? 1.0f : 0.0f;
                nat.mode_gain[m] += std::clamp(m_target - nat.mode_gain[m], -storm_fade_step, storm_fade_step);
                g_total += nat.mode_gain[m];
            }
            if (g_total > 1e-6f) {
                const float g_day = nat.mode_gain[0];
                const float g_sunset = nat.mode_gain[1];
                const float g_night = nat.mode_gain[2];
                const float g_twilight = nat.mode_gain[3];
                const float g_overcast = nat.mode_gain[4];

                nat.gust_phase_a += storm_dt * 0.42f;
                wrap_phase(nat.gust_phase_a);
                nat.gust_phase_b += storm_dt * 0.71f;
                wrap_phase(nat.gust_phase_b);

                const float nwl = storm_white(nat.rng_l);
                const float nwr = storm_white(nat.rng_r);

                nat.pink_l[0] = 0.99765f * nat.pink_l[0] + nwl * 0.0990460f;
                nat.pink_l[1] = 0.96300f * nat.pink_l[1] + nwl * 0.2965164f;
                nat.pink_l[2] = 0.57000f * nat.pink_l[2] + nwl * 1.0526913f;
                const float npl = (nat.pink_l[0] + nat.pink_l[1] + nat.pink_l[2] + nwl * 0.1848f) * 0.14f;

                nat.pink_r[0] = 0.99765f * nat.pink_r[0] + nwr * 0.0990460f;
                nat.pink_r[1] = 0.96300f * nat.pink_r[1] + nwr * 0.2965164f;
                nat.pink_r[2] = 0.57000f * nat.pink_r[2] + nwr * 1.0526913f;
                const float npr = (nat.pink_r[0] + nat.pink_r[1] + nat.pink_r[2] + nwr * 0.1848f) * 0.14f;

                nat.hp140_l += nat_hp140_a * (npl - nat.hp140_l);
                const float clean_l = npl - nat.hp140_l;
                nat.lp520_l += nat_lp520_a * (clean_l - nat.lp520_l);
                const float mid_src_l = clean_l - nat.lp520_l;
                nat.lp1900_l += nat_lp1900_a * (mid_src_l - nat.lp1900_l);
                const float hi_src_l = mid_src_l - nat.lp1900_l;
                nat.lp3800_l += nat_lp3800_a * (hi_src_l - nat.lp3800_l);

                nat.hp140_r += nat_hp140_a * (npr - nat.hp140_r);
                const float clean_r = npr - nat.hp140_r;
                nat.lp520_r += nat_lp520_a * (clean_r - nat.lp520_r);
                const float mid_src_r = clean_r - nat.lp520_r;
                nat.lp1900_r += nat_lp1900_a * (mid_src_r - nat.lp1900_r);
                const float hi_src_r = mid_src_r - nat.lp1900_r;
                nat.lp3800_r += nat_lp3800_a * (hi_src_r - nat.lp3800_r);

                const float b1_w = g_day * 0.054f + g_sunset * 0.072f + g_night * 0.028f + g_twilight * 0.044f + g_overcast * 0.042f;
                const float b2_w = g_day * 0.068f + g_sunset * 0.028f + g_night * 0.012f + g_twilight * 0.032f + g_overcast * 0.032f;
                const float b3_w = g_day * 0.016f + g_sunset * 0.006f + g_night * 0.012f + g_twilight * 0.018f + g_overcast * 0.046f;
                if (!nat_gust_init || (f & 15u) == 0u) {
                    const float calm_frac = std::clamp((g_overcast + g_night) / std::max(g_total, 1e-4f), 0.0f, 1.0f);
                    const float gust_depth = 1.0f - 0.55f * calm_frac;
                    const float gust_base = 0.78f + 0.08f * calm_frac;
                    nat_gust_l = gust_base + gust_depth * (0.16f * fast_sin(nat.gust_phase_a) + 0.08f * fast_cos(nat.gust_phase_b));
                    nat_gust_r = gust_base + gust_depth * (0.16f * fast_cos(nat.gust_phase_a * 0.83f + 1.3f) + 0.08f * fast_sin(nat.gust_phase_b * 1.11f + 0.5f));
                    nat_gust_init = true;
                }
                sl += (nat.lp520_l * b1_w + nat.lp1900_l * b2_w + nat.lp3800_l * b3_w) * nat_gust_l;
                sr_out += (nat.lp520_r * b1_w + nat.lp1900_r * b2_w + nat.lp3800_r * b3_w) * nat_gust_r;

                const float bird_presence = std::clamp(g_day + g_sunset + g_twilight + g_overcast, 0.0f, 1.0f);
                if (bird_presence > 1e-5f) {
                    uint8_t dom_mood = 0u;
                    float dom_w = g_day;
                    if (g_sunset > dom_w)   { dom_w = g_sunset;   dom_mood = 1u; }
                    if (g_twilight > dom_w) { dom_w = g_twilight; dom_mood = 2u; }
                    if (g_overcast > dom_w) { dom_w = g_overcast; dom_mood = 3u; }

                    for (auto& bv : nat.birds) {
                        float raw = 0.0f;
                        if (!bv.active) {
                            if (dom_w > 0.05f) {
                                bv.timer_sec -= storm_dt;
                                if (bv.timer_sec <= 0.0f) {
                                    const float r0 = rand01(nat.rng_ev);
                                    const float r1 = rand01(nat.rng_ev);
                                    const float r2 = rand01(nat.rng_ev);
                                    const float r3 = rand01(nat.rng_ev);
                                    const float pan = rand01(nat.rng_ev);
                                    bv.active = true;
                                    bv.in_gap = false;
                                    bv.note_index = 0u;
                                    bv.note_time = 0.0f;
                                    bv.phase = 0.0f;
                                    bv.vib_phase = r0 * kTwoPi;
                                    bv.mood = dom_mood;
                                    bv.pan_l = 0.30f + 0.56f * (1.0f - pan);
                                    bv.pan_r = 0.30f + 0.56f * pan;

                                    if (dom_mood == 0u) {
                                        bv.style = static_cast<uint8_t>((r0 < 0.34f) ? 0u : ((r0 < 0.70f) ? 1u : 2u));
                                        bv.notes_total = static_cast<uint8_t>((bv.style == 0u) ? 1u : ((bv.style == 1u) ? 2u : 3u));
                                        bv.base_freq = 2400.0f + 1050.0f * r1;
                                        bv.end_freq = bv.base_freq * (1.14f + 0.16f * r2);
                                        bv.note_dur = (bv.style == 2u) ? (0.068f + 0.022f * r3) : (0.085f + 0.035f * r3);
                                        bv.gap_dur = 0.040f + 0.024f * r2;
                                        bv.vibrato_rate = 26.0f + 8.0f * r1;
                                        bv.vibrato_depth = 0.022f;
                                        bv.amp = 0.026f + 0.011f * r3;
                                        bv.timer_sec = 5.6f + 5.2f * rand01(nat.rng_ev);
                                    } else if (dom_mood == 1u) {
                                        bv.style = static_cast<uint8_t>((r0 < 0.55f) ? 3u : 1u);
                                        bv.notes_total = static_cast<uint8_t>((bv.style == 1u) ? 2u : 1u);
                                        bv.base_freq = 1780.0f + 780.0f * r1;
                                        bv.end_freq = bv.base_freq * (0.83f + 0.13f * r2);
                                        bv.note_dur = 0.120f + 0.055f * r3;
                                        bv.gap_dur = 0.055f + 0.025f * r2;
                                        bv.vibrato_rate = 18.0f + 5.0f * r1;
                                        bv.vibrato_depth = 0.015f;
                                        bv.amp = 0.018f + 0.008f * r3;
                                        bv.timer_sec = 7.4f + 6.4f * rand01(nat.rng_ev);
                                    } else if (dom_mood == 2u) {
                                        bv.style = 3u;
                                        bv.notes_total = static_cast<uint8_t>((r0 < 0.45f) ? 2u : 1u);
                                        bv.base_freq = 1900.0f + 720.0f * r1;
                                        bv.end_freq = bv.base_freq * (0.87f + 0.11f * r2);
                                        bv.note_dur = 0.110f + 0.045f * r3;
                                        bv.gap_dur = 0.060f + 0.025f * r2;
                                        bv.vibrato_rate = 15.0f + 4.0f * r1;
                                        bv.vibrato_depth = 0.012f;
                                        bv.amp = 0.014f + 0.006f * r3;
                                        bv.timer_sec = 10.2f + 8.0f * rand01(nat.rng_ev);
                                    } else {
                                        bv.style = static_cast<uint8_t>((r0 < 0.60f) ? 1u : 2u);
                                        bv.notes_total = static_cast<uint8_t>((bv.style == 2u) ? 3u : 2u);
                                        bv.base_freq = 1880.0f + 860.0f * r1;
                                        bv.end_freq = bv.base_freq * (1.09f + 0.10f * r2);
                                        bv.note_dur = 0.095f + 0.035f * r3;
                                        bv.gap_dur = 0.048f + 0.022f * r2;
                                        bv.vibrato_rate = 21.0f + 5.0f * r1;
                                        bv.vibrato_depth = 0.016f;
                                        bv.amp = 0.018f + 0.007f * r3;
                                        bv.timer_sec = 6.8f + 5.8f * rand01(nat.rng_ev);
                                    }
                                }
                            }
                        } else if (bv.in_gap) {
                            bv.note_time += storm_dt;
                            if (bv.note_time >= bv.gap_dur) {
                                bv.in_gap = false;
                                bv.note_time = 0.0f;
                                ++bv.note_index;
                                if (bv.note_index == 1u) {
                                    bv.base_freq *= 1.08f;
                                    bv.end_freq = bv.base_freq * 0.89f;
                                } else {
                                    bv.base_freq *= 0.96f;
                                    bv.end_freq = bv.base_freq * 1.07f;
                                }
                            }
                        } else {
                            bv.note_time += storm_dt;
                            if (bv.note_time >= bv.note_dur) {
                                if (static_cast<uint32_t>(bv.note_index) + 1u < static_cast<uint32_t>(bv.notes_total)) {
                                    bv.in_gap = true;
                                    bv.note_time = 0.0f;
                                } else {
                                    bv.active = false;
                                }
                            } else {
                                const float u = bv.note_time / std::max(1e-4f, bv.note_dur);
                                const float sin_u = fast_sin(kPi * u);
                                float freq = bv.base_freq;
                                if (bv.style == 3u) {
                                    const float sm = u * u * (3.0f - 2.0f * u);
                                    freq = bv.base_freq + (bv.end_freq - bv.base_freq) * sm + 0.055f * bv.base_freq * sin_u;
                                } else {
                                    const float ease = 1.0f - (1.0f - u) * (1.0f - u);
                                    freq = bv.base_freq + (bv.end_freq - bv.base_freq) * ease;
                                }
                                bv.vib_phase += kTwoPi * bv.vibrato_rate * storm_dt;
                                wrap_phase(bv.vib_phase);
                                freq *= (1.0f + bv.vibrato_depth * fast_sin(bv.vib_phase) * sin_u);
                                if (freq < nyquist_safe_hz) {
                                    bv.phase += kTwoPi * freq * storm_dt;
                                    wrap_phase(bv.phase);
                                    const float env = sin_u * sin_u * (1.25f - 0.35f * u);
                                    const float h2 = (bv.mood == 0u) ? 0.12f : ((bv.mood == 1u) ? 0.07f : 0.04f);
                                    const float harmonic = (freq * 2.0f < nyquist_safe_hz) ? (h2 * fast_sin(bv.phase * 2.0f)) : 0.0f;
                                    raw = (fast_sin(bv.phase) + harmonic) * env * bv.amp;
                                }
                            }
                        }
                        if (bv.active || std::fabs(bv.lpf_l) > 1e-7f || std::fabs(bv.lpf_r) > 1e-7f) {
                            const float lpf_a = (bv.mood >= 2u) ? bird_lp_muted_a : bird_lp_clear_a;
                            bv.lpf_l += lpf_a * (raw * bv.pan_l - bv.lpf_l);
                            bv.lpf_r += lpf_a * (raw * bv.pan_r - bv.lpf_r);
                            if (!bv.active && std::fabs(bv.lpf_l) <= 1e-7f) bv.lpf_l = 0.0f;
                            if (!bv.active && std::fabs(bv.lpf_r) <= 1e-7f) bv.lpf_r = 0.0f;
                            sl += bv.lpf_l * bird_presence;
                            sr_out += bv.lpf_r * bird_presence;
                        }
                    }
                } else {
                    for (auto& bv : nat.birds) {
                        bv.active = false;
                        bv.lpf_l = 0.0f;
                        bv.lpf_r = 0.0f;
                    }
                }

                const float cricket_mix = std::clamp(g_night + 0.44f * g_twilight + 0.24f * g_sunset, 0.0f, 1.0f);
                if (cricket_mix > 1e-5f) {
                    for (size_t k = 0u; k < kCrickets.size(); ++k) {
                        const auto& spec = kCrickets[k];
                        auto& cv = nat.crickets[k];
                        cv.cycle_t += storm_dt;
                        if (cv.cycle_t >= spec.cycle_sec) {
                            cv.cycle_t -= spec.cycle_sec * std::floor(cv.cycle_t / spec.cycle_sec);
                        }
                        cv.drift_phase += storm_dt * spec.drift_rate;
                        wrap_phase(cv.drift_phase);
                        const float burst_dur = static_cast<float>(spec.pulses) * spec.pulse_period;
                        if (cv.cycle_t < burst_dur && spec.base_hz < nyquist_safe_hz) {
                            const float p_idx = std::floor(cv.cycle_t / spec.pulse_period);
                            const float in_pulse = cv.cycle_t - p_idx * spec.pulse_period;
                            if (in_pulse < spec.pulse_on) {
                                const float pe = fast_sin(kPi * (in_pulse / spec.pulse_on));
                                const float burst_env = 0.75f + 0.25f * fast_sin(kPi * (cv.cycle_t / burst_dur));
                                const float freq = spec.base_hz + 22.0f * fast_sin(cv.drift_phase);
                                const float amp_mod = 0.85f + 0.15f * fast_sin(cv.drift_phase * 0.73f + 0.9f);
                                cv.carrier_phase += kTwoPi * freq * storm_dt;
                                wrap_phase(cv.carrier_phase);
                                const float cs = fast_sin(cv.carrier_phase) * (pe * pe) * burst_env * amp_mod * spec.gain * cricket_mix;
                                sl += cs * spec.pan_l;
                                sr_out += cs * spec.pan_r;
                            }
                        }
                    }
                }

                const float cicada_mix = std::clamp(g_sunset + 0.22f * g_twilight, 0.0f, 1.0f);
                if (cicada_mix > 1e-5f && 3890.0f < nyquist_safe_hz) {
                    nat.cicada_phase_l1 += kTwoPi * 3380.0f * storm_dt; wrap_phase(nat.cicada_phase_l1);
                    nat.cicada_phase_l2 += kTwoPi * 3720.0f * storm_dt; wrap_phase(nat.cicada_phase_l2);
                    nat.cicada_phase_r1 += kTwoPi * 3510.0f * storm_dt; wrap_phase(nat.cicada_phase_r1);
                    nat.cicada_phase_r2 += kTwoPi * 3890.0f * storm_dt; wrap_phase(nat.cicada_phase_r2);
                    nat.cicada_flutter_l += kTwoPi * 18.5f * storm_dt;  wrap_phase(nat.cicada_flutter_l);
                    nat.cicada_flutter_r += kTwoPi * 21.3f * storm_dt;  wrap_phase(nat.cicada_flutter_r);
                    nat.cicada_swell_l += kTwoPi * 0.19f * storm_dt;    wrap_phase(nat.cicada_swell_l);
                    nat.cicada_swell_r += kTwoPi * 0.14f * storm_dt;    wrap_phase(nat.cicada_swell_r);
                    if (!cic_init || (f & 15u) == 0u) {
                        cic_mod_l = (0.78f + 0.22f * fast_sin(nat.cicada_flutter_l)) * (0.45f + 0.55f * (0.5f + 0.5f * fast_sin(nat.cicada_swell_l)));
                        cic_mod_r = (0.78f + 0.22f * fast_sin(nat.cicada_flutter_r)) * (0.45f + 0.55f * (0.5f + 0.5f * fast_cos(nat.cicada_swell_r)));
                        cic_init = true;
                    }
                    sl += (0.58f * fast_sin(nat.cicada_phase_l1) + 0.42f * fast_sin(nat.cicada_phase_l2)) * cic_mod_l * (0.0068f * cicada_mix);
                    sr_out += (0.58f * fast_sin(nat.cicada_phase_r1) + 0.42f * fast_sin(nat.cicada_phase_r2)) * cic_mod_r * (0.0068f * cicada_mix);
                }

                if (g_night > 1e-5f) {
                    if (!nat.owl_active) {
                        if (g_night > 0.05f) {
                            nat.owl_timer_sec -= storm_dt;
                            if (nat.owl_timer_sec <= 0.0f) {
                                nat.owl_active = true;
                                nat.owl_time = 0.0f;
                                nat.owl_phase = 0.0f;
                                nat.owl_vib_phase = 0.0f;
                                const float pan = rand01(nat.rng_ev);
                                nat.owl_pan_l = 0.34f + 0.44f * (1.0f - pan);
                                nat.owl_pan_r = 0.34f + 0.44f * pan;
                                nat.owl_timer_sec = 14.0f + 8.0f * rand01(nat.rng_ev);
                            }
                        }
                    }
                    if (nat.owl_active) {
                        nat.owl_time += storm_dt;
                        float owl_env = 0.0f;
                        float owl_freq = 330.0f;
                        if (nat.owl_time < 0.24f) {
                            const float u = nat.owl_time / 0.24f;
                            const float su = fast_sin(kPi * u);
                            owl_freq = 372.0f - 14.0f * u + 8.0f * su;
                            owl_env = su * su * 0.72f;
                        } else if (nat.owl_time < 0.42f) {
                            owl_env = 0.0f;
                        } else if (nat.owl_time < 1.12f) {
                            const float u = (nat.owl_time - 0.42f) / 0.70f;
                            const float sm = u * u * (3.0f - 2.0f * u);
                            const float su = fast_sin(kPi * u);
                            nat.owl_vib_phase += kTwoPi * 4.6f * storm_dt;
                            wrap_phase(nat.owl_vib_phase);
                            owl_freq = 344.0f - 36.0f * sm + 2.2f * fast_sin(nat.owl_vib_phase);
                            owl_env = su * su * (1.22f - 0.34f * u);
                        } else {
                            nat.owl_active = false;
                        }
                        if (owl_env > 1e-6f && owl_freq < nyquist_safe_hz) {
                            nat.owl_phase += kTwoPi * owl_freq * storm_dt;
                            wrap_phase(nat.owl_phase);
                            const float owl_s = (0.95f * fast_sin(nat.owl_phase) + 0.05f * fast_sin(nat.owl_phase * 2.0f)) * owl_env * 0.032f * g_night;
                            sl += owl_s * nat.owl_pan_l;
                            sr_out += owl_s * nat.owl_pan_r;
                        }
                    }
                } else {
                    nat.owl_active = false;
                }
            } else if (nat.target_mode == NatureAmbience::None) {
                for (auto& bv : nat.birds) {
                    bv.active = false;
                    bv.lpf_l = 0.0f;
                    bv.lpf_r = 0.0f;
                }
                nat.owl_active = false;
            }
        }

        if (storm_.weather_gain_now > 0.0f) {
            out_stereo_f32[f * 2u + 0u] += sl * storm_.weather_gain_now;
            out_stereo_f32[f * 2u + 1u] += sr_out * storm_.weather_gain_now;
        }
    }
}

}  // namespace ants::app
