#include "ants_app/application.hpp"
#include "ants_app/audio_dynamic.hpp"
#include "ants_app/audio_mixer.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/render3d/camera_3d.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_assert_count = 0;
int g_test_failures = 0;
int g_cases_run = 0;

void run_test_case(const char* name, const std::function<void()>& fn) {
    ++g_cases_run;
    const int before = g_test_failures;
    std::cout << "  [RUN ] " << name << " ... ";
    fn();
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

}  // namespace

#include "../common/test_assert.hpp"

namespace {

using namespace ants::app;

constexpr double kTwoPi = 6.28318530717958647692;

void append_le16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
}

void append_le32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
}

void write_bytes_to_disk(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// Writes a clean synthetic 16-bit PCM WAV (mono or stereo) at arbitrary sample rate (e.g. 48000 Hz).
void write_sine_wav_s16(const std::filesystem::path& path,
                        uint32_t sample_rate,
                        uint16_t channels,
                        size_t num_frames,
                        double freq_l_hz,
                        double freq_r_hz,
                        double amplitude = 0.65) {
    const uint16_t bits = 16u;
    const uint16_t block_align = static_cast<uint16_t>(channels * 2u);
    const uint32_t data_bytes = static_cast<uint32_t>(num_frames * static_cast<size_t>(block_align));

    std::vector<uint8_t> wav;
    wav.reserve(44u + data_bytes);
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    append_le32(wav, 36u + data_bytes);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E'});
    wav.insert(wav.end(), {'f', 'm', 't', ' '});
    append_le32(wav, 16u);
    append_le16(wav, 1u);
    append_le16(wav, channels);
    append_le32(wav, sample_rate);
    append_le32(wav, sample_rate * static_cast<uint32_t>(block_align));
    append_le16(wav, block_align);
    append_le16(wav, bits);
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    append_le32(wav, data_bytes);

    for (size_t i = 0u; i < num_frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sample_rate);
        const double sl = std::sin(kTwoPi * freq_l_hz * t) * amplitude;
        const int16_t ql = static_cast<int16_t>(std::clamp(std::lround(sl * 32767.0), -32767L, 32767L));
        append_le16(wav, static_cast<uint16_t>(ql));
        if (channels == 2u) {
            const double sr = std::sin(kTwoPi * freq_r_hz * t) * amplitude;
            const int16_t qr = static_cast<int16_t>(std::clamp(std::lround(sr * 32767.0), -32767L, 32767L));
            append_le16(wav, static_cast<uint16_t>(qr));
        }
    }
    write_bytes_to_disk(path, wav);
}

// Writes a 24-bit stereo WAV at 48 kHz to verify multi-bit-depth Steam v1 pack decoding.
void write_sine_wav_s24_stereo(const std::filesystem::path& path,
                               uint32_t sample_rate,
                               size_t num_frames,
                               double freq_hz,
                               double amplitude = 0.60) {
    const uint16_t channels = 2u;
    const uint16_t block_align = 6u;
    const uint32_t data_bytes = static_cast<uint32_t>(num_frames * static_cast<size_t>(block_align));

    std::vector<uint8_t> wav;
    wav.reserve(44u + data_bytes);
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    append_le32(wav, 36u + data_bytes);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E'});
    wav.insert(wav.end(), {'f', 'm', 't', ' '});
    append_le32(wav, 16u);
    append_le16(wav, 1u);
    append_le16(wav, channels);
    append_le32(wav, sample_rate);
    append_le32(wav, sample_rate * static_cast<uint32_t>(block_align));
    append_le16(wav, block_align);
    append_le16(wav, 24u);
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    append_le32(wav, data_bytes);

    for (size_t i = 0u; i < num_frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sample_rate);
        const double s = std::sin(kTwoPi * freq_hz * t) * amplitude;
        const int32_t q = static_cast<int32_t>(std::clamp(std::lround(s * 8388607.0), -8388607L, 8388607L));
        const uint32_t u = static_cast<uint32_t>(q);
        for (int c = 0; c < 2; ++c) {
            wav.push_back(static_cast<uint8_t>(u & 0xFFu));
            wav.push_back(static_cast<uint8_t>((u >> 8u) & 0xFFu));
            wav.push_back(static_cast<uint8_t>((u >> 16u) & 0xFFu));
        }
    }
    write_bytes_to_disk(path, wav);
}

// Writes a 32-bit IEEE float WAV at 48 kHz.
void write_sine_wav_f32_mono(const std::filesystem::path& path,
                             uint32_t sample_rate,
                             size_t num_frames,
                             double freq_hz,
                             float amplitude = 0.60f) {
    const uint32_t data_bytes = static_cast<uint32_t>(num_frames * sizeof(float));
    std::vector<uint8_t> wav;
    wav.reserve(44u + data_bytes);
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    append_le32(wav, 36u + data_bytes);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E'});
    wav.insert(wav.end(), {'f', 'm', 't', ' '});
    append_le32(wav, 16u);
    append_le16(wav, 3u);  // IEEE float
    append_le16(wav, 1u);
    append_le32(wav, sample_rate);
    append_le32(wav, sample_rate * 4u);
    append_le16(wav, 4u);
    append_le16(wav, 32u);
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    append_le32(wav, data_bytes);

    for (size_t i = 0u; i < num_frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sample_rate);
        const float s = static_cast<float>(std::sin(kTwoPi * freq_hz * t)) * amplitude;
        uint8_t raw[4];
        std::memcpy(raw, &s, sizeof(float));
        wav.insert(wav.end(), raw, raw + 4);
    }
    write_bytes_to_disk(path, wav);
}

// Writes a legacy 8-bit unsigned mono WAV at 11025 Hz.
void write_sine_wav_u8_mono(const std::filesystem::path& path,
                            uint32_t sample_rate,
                            size_t num_frames,
                            double freq_hz,
                            double amplitude = 0.60) {
    const uint32_t data_bytes = static_cast<uint32_t>(num_frames);
    std::vector<uint8_t> wav;
    wav.reserve(44u + data_bytes);
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    append_le32(wav, 36u + data_bytes);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E'});
    wav.insert(wav.end(), {'f', 'm', 't', ' '});
    append_le32(wav, 16u);
    append_le16(wav, 1u);
    append_le16(wav, 1u);
    append_le32(wav, sample_rate);
    append_le32(wav, sample_rate);
    append_le16(wav, 1u);
    append_le16(wav, 8u);
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    append_le32(wav, data_bytes);

    for (size_t i = 0u; i < num_frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sample_rate);
        const double s = std::sin(kTwoPi * freq_hz * t) * amplitude;
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(128.0 + s * 127.0)), 0, 255);
        wav.push_back(static_cast<uint8_t>(q));
    }
    write_bytes_to_disk(path, wav);
}

double estimate_left_freq_hz(const std::vector<int16_t>& stereo_pcm, uint32_t sample_rate, size_t start_frame, size_t count_frames) {
    if (start_frame + count_frames > stereo_pcm.size() / 2u || count_frames < 8u) return 0.0;
    size_t zero_crossings = 0u;
    int16_t prev = stereo_pcm[start_frame * 2u];
    for (size_t i = 1u; i < count_frames; ++i) {
        const int16_t cur = stereo_pcm[(start_frame + i) * 2u];
        if ((prev < 0 && cur >= 0) || (prev >= 0 && cur < 0)) {
            ++zero_crossings;
        }
        prev = cur;
    }
    const double dur_sec = static_cast<double>(count_frames) / static_cast<double>(sample_rate);
    return (static_cast<double>(zero_crossings) * 0.5) / dur_sec;
}

double compute_channel_rms(const std::vector<int16_t>& stereo_pcm, size_t chan, size_t start_frame, size_t count_frames) {
    if (start_frame + count_frames > stereo_pcm.size() / 2u || count_frames == 0u) return 0.0;
    double sum_sq = 0.0;
    for (size_t i = 0u; i < count_frames; ++i) {
        const double s = static_cast<double>(stereo_pcm[(start_frame + i) * 2u + chan]) / 32768.0;
        sum_sq += s * s;
    }
    return std::sqrt(sum_sq / static_cast<double>(count_frames));
}

std::filesystem::path make_temp_dir(const char* label) {
    const auto base = std::filesystem::temp_directory_path() /
                      (std::string("ants_audio_430_") + label + "_" +
                       std::to_string(SDL_GetTicksNS()));
    std::filesystem::remove_all(base);
    std::filesystem::create_directories(base);
    return base;
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== Running Suite: Steam v1 Dynamic SDL3 Audio Engine (#430) ===\n";

    // --------------------------------------------------------------------------------------------
    // 1. Equal-Power Stereo Panning Math [-0.85, +0.85]
    // --------------------------------------------------------------------------------------------
    TEST_CASE("1. Equal-Power Stereo Panning Math: [-0.85, +0.85] Bounds, L^2+R^2==1, Symmetry & Monotonicity") {
        float l0 = 0.0f, r0 = 0.0f;
        equal_power_pan_gains(0.0f, l0, r0);
        ASSERT_NEAR(l0, 0.70710678f, 1e-5f);
        ASSERT_NEAR(r0, 0.70710678f, 1e-5f);
        ASSERT_NEAR(l0 * l0 + r0 * r0, 1.0f, 1e-5f);

        // Far-left / far-right clamp exactly to [-0.85, +0.85]
        const float pan_far_left = compute_stereo_pan_3d(-200.0f, 20.0f, 12.0f);
        const float pan_far_right = compute_stereo_pan_3d(240.0f, 20.0f, 12.0f);
        const float pan_center = compute_stereo_pan_3d(20.0f, 20.0f, 12.0f);
        ASSERT_NEAR(pan_far_left, -kMaxStereoPan3D, 1e-6f);
        ASSERT_NEAR(pan_far_right, kMaxStereoPan3D, 1e-6f);
        ASSERT_NEAR(pan_center, 0.0f, 1e-6f);

        float prev_pan = -1.0f;
        for (int step = -100; step <= 100; ++step) {
            const float dx = static_cast<float>(step) * 0.25f;
            const float pan = compute_stereo_pan_3d(30.0f + dx, 30.0f, 10.0f);
            const float mirror = compute_stereo_pan_3d(30.0f - dx, 30.0f, 10.0f);
            ASSERT_GE(pan, -kMaxStereoPan3D - 1e-6f);
            ASSERT_LE(pan, kMaxStereoPan3D + 1e-6f);
            ASSERT_NEAR(pan, -mirror, 1e-6f);
            ASSERT_GE(pan, prev_pan - 1e-6f);
            prev_pan = pan;

            float gl = 0.0f, gr = 0.0f, ml = 0.0f, mr = 0.0f;
            equal_power_pan_gains(pan, gl, gr);
            equal_power_pan_gains(mirror, ml, mr);
            ASSERT_NEAR(gl * gl + gr * gr, 1.0f, 1e-5f);
            ASSERT_NEAR(gl, mr, 1e-5f);
            ASSERT_NEAR(gr, ml, 1e-5f);
            if (dx > 0.5f) ASSERT_GT(gr, gl);
            if (dx < -0.5f) ASSERT_GT(gl, gr);
        }

        // Clamping past +-0.85 even when out-of-range pan is passed directly
        float cl = 0.0f, cr = 0.0f, el = 0.0f, er = 0.0f;
        equal_power_pan_gains(0.85f, cl, cr);
        equal_power_pan_gains(5.0f, el, er);
        ASSERT_NEAR(cl, el, 1e-6f);
        ASSERT_NEAR(cr, er, 1e-6f);
        ASSERT_GT(cl, 0.10f);  // Preserves natural cross-ear headphone bleed at +0.85
    } TEST_END();

    // --------------------------------------------------------------------------------------------
    // 2. 3D Camera Zoom (0.05x..16x) & Distance Attenuation + Click-Free Ramp + Critical Alerts
    // --------------------------------------------------------------------------------------------
    TEST_CASE("2. 3D Camera Zoom (0.05x..16x) & Distance Attenuation + Camera3D Listener Ramp + Critical Cues") {
        constexpr std::array<float, 9> kZooms = {{0.05f, 0.15f, 0.25f, 0.50f, 0.7071f, 1.0f, 2.0f, 4.0f, 16.0f}};
        float prev_z_gain = 0.0f;
        for (float z : kZooms) {
            const float g = compute_zoom_attenuation_3d(z);
            ASSERT_GT(g, prev_z_gain);
            prev_z_gain = g;
        }
        ASSERT_NEAR(compute_zoom_attenuation_3d(1.0f), 1.0f, 1e-6f);
        ASSERT_GT(compute_zoom_attenuation_3d(16.0f), 1.20f);
        ASSERT_LT(compute_zoom_attenuation_3d(0.25f), 0.65f);
        ASSERT_GT(compute_zoom_attenuation_3d(0.25f), 0.45f);

        // Radial distance falloff is strictly decreasing with distance
        const float d0 = compute_distance_attenuation_3d(0.0f, 0.0f, 1.0f);
        const float d8 = compute_distance_attenuation_3d(8.0f, 0.0f, 1.0f);
        const float d24 = compute_distance_attenuation_3d(0.0f, 24.0f, 1.0f);
        const float d60 = compute_distance_attenuation_3d(36.0f, 48.0f, 1.0f);
        const float d150 = compute_distance_attenuation_3d(150.0f, 0.0f, 1.0f);
        ASSERT_NEAR(d0, 1.0f, 1e-6f);
        ASSERT_GT(d0, d8);
        ASSERT_GT(d8, d24);
        ASSERT_GT(d24, d60);
        ASSERT_NEAR(d150, 0.0f, 1e-6f);

        // Camera3D integration + smooth ramp on live playing 3D sound + critical alerts unattenuated
        const auto dir = make_temp_dir("spatial3d");
        write_sine_wav_s16(dir / "food_harvest.wav", 48000u, 1u, 24000u, 440.0, 440.0, 0.70);
        write_sine_wav_s16(dir / "countdown.wav", 48000u, 1u, 12000u, 880.0, 880.0, 0.70);
        write_sine_wav_s16(dir / "volcano_warning.wav", 48000u, 1u, 12000u, 660.0, 660.0, 0.70);

        AudioMixer mixer;
        mixer.set_headless_mode(true);
        ASSERT_TRUE(mixer.init_from_directory(dir.u8string(), 48000u));
        mixer.set_sfx_randomization_enabled(false);

        const LayoutRect view{0, 0, 1920, 1080};
        const auto cam_close = render3d::Camera3D::from_2d(32.0 * 16.0, 32.0 * 16.0, 16.0f, view);
        mixer.update_listener_3d(cam_close);

        const int ch = mixer.play_sfx_at(SoundId::FoodHarvest,
                                         static_cast<float>(cam_close.center_x_tiles),
                                         static_cast<float>(cam_close.center_z_tiles),
                                         1.0f);
        ASSERT_GE(ch, 0);
        float close_l = 0.0f, close_r = 0.0f;
        ASSERT_TRUE(mixer.channel_volumes(ch, close_l, close_r));
        ASSERT_NEAR(close_l, close_r, 1e-5f);

        // Render initial close-up block, then jump camera wide out & shifted left -> verify smooth 12ms ramp (no step click)
        const auto pcm_before = mixer.render_frames(256u);
        const int16_t last_before_l = pcm_before.back();
        const auto cam_wide = render3d::Camera3D::from_2d(0.0, 0.0, 0.25f, view);
        mixer.update_listener_3d(cam_wide);

        float wide_l = 0.0f, wide_r = 0.0f;
        ASSERT_TRUE(mixer.channel_volumes(ch, wide_l, wide_r));
        ASSERT_LT(wide_l + wide_r, close_l + close_r);

        const auto pcm_ramp = mixer.render_frames(1024u);
        const int32_t boundary_step = std::abs(static_cast<int32_t>(pcm_ramp[0]) - static_cast<int32_t>(last_before_l));
        ASSERT_LT(boundary_step, 4000);  // Smooth 48 kHz sine continuation without instantaneous gain jump

        // Critical countdown & volcano warning cues retain full un-muffled clarity even at 0.15x wide zoom
        mixer.set_listener_3d(20.0f, 20.0f, 0.15f, 40.0f, 24.0f);
        float crit_l = 0.0f, crit_r = 0.0f;
        mixer.calculate_spatial_pan_3d(55.0f, 50.0f, SoundId::Countdown, 1.0f, crit_l, crit_r);
        ASSERT_NEAR(crit_l, 1.0f, 1e-4f);
        ASSERT_NEAR(crit_r, 1.0f, 1e-4f);

        float warn_l = 0.0f, warn_r = 0.0f;
        mixer.calculate_spatial_pan_3d(55.0f, 50.0f, SoundId::VolcanoWarning, 1.0f, warn_l, warn_r);
        ASSERT_NEAR(warn_l * warn_l + warn_r * warn_r, 2.0f, 1e-3f);  // Full un-attenuated stereo power!

        // Issue #453: Thief base-raid alarm (`SoundId::Anthill` / `"raid_alarm"`) and score cues are critical unattenuated cues
        ASSERT_TRUE(is_critical_unattenuated_cue(SoundId::Anthill));
        ASSERT_TRUE(is_critical_unattenuated_cue(SoundId::BaseScoreUp));
        ASSERT_TRUE(is_critical_unattenuated_cue(SoundId::BaseScoreDn));
        ASSERT_FALSE(default_sfx_variation_profile(SoundId::Anthill).has_variation());
        uint32_t raid_id = 0u;
        ASSERT_TRUE(lookup_cue_sound_id("anthill", raid_id));
        ASSERT_EQ(raid_id, SoundId::Anthill);
        raid_id = 0u;
        ASSERT_TRUE(lookup_cue_sound_id("raid_alarm", raid_id));
        ASSERT_EQ(raid_id, SoundId::Anthill);
        float raid_l = 0.0f, raid_r = 0.0f;
        mixer.calculate_spatial_pan_3d(55.0f, 50.0f, SoundId::Anthill, 1.0f, raid_l, raid_r);
        ASSERT_NEAR(raid_l, 1.0f, 1e-4f);
        ASSERT_NEAR(raid_r, 1.0f, 1e-4f);

        std::filesystem::remove_all(dir);
    } TEST_END();

    // --------------------------------------------------------------------------------------------
    // 3. Multi-Variant SFX Lookup, No-Repeat Ring Buffer, Pitch/Gain Bounds & Steam v1 SoundIDs
    // --------------------------------------------------------------------------------------------
    TEST_CASE("3. Multi-Variant No-Repeat Ring Buffer, 48kHz 16/24/32f WAVs, Pitch [0.94..1.06] & Steam v1 Cues") {
        const auto dir = make_temp_dir("variants");

        // 4 distinct frequency variants for FoodHarvest (`harvest_v1.wav`..`harvest_v4.wav`, 48 kHz 16-bit)
        constexpr std::array<double, 4> kVarFreqs = {{300.0, 500.0, 750.0, 1050.0}};
        for (size_t v = 0u; v < 4u; ++v) {
            write_sine_wav_s16(
                dir / ("harvest_v" + std::to_string(v + 1u) + ".wav"),
                48000u, 1u, 12000u, kVarFreqs[v], kVarFreqs[v], 0.65);
        }
        // 3 indexed variants (`sound_000_buttonclick_v1..v3.wav`)
        for (size_t v = 0u; v < 3u; ++v) {
            write_sine_wav_s16(
                dir / ("sound_000_buttonclick_v" + std::to_string(v + 1u) + ".wav"),
                48000u, 1u, 6000u, 400.0 + 150.0 * static_cast<double>(v), 400.0, 0.60);
        }
        // 2 variants in 24-bit stereo and 32-bit float mono for Steam v1 CliffFall!
        write_sine_wav_s24_stereo(dir / "cliff_fall_v1.wav", 48000u, 9600u, 360.0, 0.60);
        write_sine_wav_f32_mono(dir / "cliff_fall_v2.wav", 48000u, 9600u, 620.0, 0.60f);

        AudioMixer mixer;
        mixer.set_headless_mode(true);
        ASSERT_TRUE(mixer.init_from_directory(dir.u8string(), 48000u));

        ASSERT_EQ(mixer.sound_variant_count(SoundId::FoodHarvest), 4u);
        ASSERT_EQ(mixer.sound_variant_count(SoundId::ButtonClick), 3u);
        ASSERT_EQ(mixer.sound_variant_count(SoundId::CliffFall), 2u);

        // Missing Steam v1 cues gracefully no-op (-1, 0 active channels)
        constexpr std::array<uint32_t, 10> kMissingV1Cues = {{
            SoundId::CliffSplat,
            SoundId::PlatformGlide,
            SoundId::PlatformDock,
            SoundId::VolcanoWarning,
            SoundId::VolcanoErupt,
            SoundId::LavaBurn,
            SoundId::EmoteWave,
            SoundId::EmoteCheer,
            SoundId::EmoteTaunt,
            SoundId::EmoteDance,
        }};
        for (uint32_t id : kMissingV1Cues) {
            ASSERT_EQ(mixer.sound_variant_count(id), 0u);
            ASSERT_EQ(mixer.play_sfx(id), -1);
            ASSERT_EQ(mixer.play_sfx_at(id, 10.0f, 10.0f), -1);
        }
        ASSERT_EQ(mixer.active_channel_count(), 0u);

        // Verify 4-variant no-immediate-repeat AND no 2-step ping-pong + pitch/gain bounds across 120 rapid triggers
        std::vector<size_t> picks4;
        std::set<size_t> visited4;
        float min_pitch = 10.0f, max_pitch = 0.0f;
        float min_gain = 10.0f, max_gain = 0.0f;
        for (int i = 0; i < 120; ++i) {
            mixer.stop_all();
            const int ch = mixer.play_sfx(SoundId::FoodHarvest, 1.0f, 128);
            ASSERT_GE(ch, 0);
            const size_t v = mixer.last_variant_played(SoundId::FoodHarvest);
            ASSERT_LT(v, 4u);
            if (!picks4.empty()) {
                ASSERT_NE(v, picks4.back());  // Zero immediate repeats
            }
            if (picks4.size() >= 2u) {
                ASSERT_NE(v, picks4[picks4.size() - 2u]);  // Zero A-B-A ping-pong repeats
            }
            picks4.push_back(v);
            visited4.insert(v);

            const float p = mixer.channel_pitch_scale(ch);
            const float g = mixer.channel_gain_jitter(ch);
            ASSERT_GE(p, 0.94f - 1e-5f);
            ASSERT_LE(p, 1.06f + 1e-5f);
            ASSERT_GE(g, 0.94f - 1e-5f);
            ASSERT_LE(g, 1.04f + 1e-5f);
            min_pitch = std::min(min_pitch, p);
            max_pitch = std::max(max_pitch, p);
            min_gain = std::min(min_gain, g);
            max_gain = std::max(max_gain, g);

            // Verify actual resampled PCM frequency matches variant base freq * pitch_scale!
            if (i < 8) {
                const auto pcm = mixer.render_frames(4800u);
                const double expected_hz = kVarFreqs[v] * static_cast<double>(p);
                const double measured_hz = estimate_left_freq_hz(pcm, 48000u, 200u, 4000u);
                ASSERT_NEAR(measured_hz, expected_hz, 14.0);
            }
        }
        ASSERT_EQ(visited4.size(), 4u);
        ASSERT_LT(min_pitch, 0.96f);
        ASSERT_GT(max_pitch, 1.04f);
        ASSERT_LT(min_gain, 0.96f);
        ASSERT_GT(max_gain, 1.02f);

        // Verify 2-variant 24-bit/32f CliffFall strictly alternates 0, 1, 0, 1... and decodes non-zero PCM
        mixer.set_listener_3d(15.0f, 15.0f, 1.0f);
        size_t prev2 = 999u;
        for (int i = 0; i < 20; ++i) {
            mixer.stop_all();
            const int ch = mixer.play_sfx_at(SoundId::CliffFall, 15.0f, 15.0f, 1.0f);
            ASSERT_GE(ch, 0);
            const size_t v = mixer.last_variant_played(SoundId::CliffFall);
            if (prev2 != 999u) ASSERT_NE(v, prev2);
            prev2 = v;
            const auto pcm = mixer.render_frames(1024u);
            ASSERT_GT(compute_channel_rms(pcm, 0u, 64u, 800u), 0.10);
        }

        std::filesystem::remove_all(dir);
    } TEST_END();

    // --------------------------------------------------------------------------------------------
    // 4. Per-Biome Ambient Soundscape Channel & Persisted Ambience Volume
    // --------------------------------------------------------------------------------------------
    TEST_CASE("4. Per-Biome Ambient Soundscape Bus: Auto-Detection, Smooth Crossfade, Silent No-Op & Settings Persistence") {
        ants::assets::LevelData backyard_lvl{};
        backyard_lvl.description = "Treasure Hunt";
        ASSERT_EQ(detect_map_biome(backyard_lvl, false, "assets/maps/TREASURE.LVL"), AudioBiome::Backyard);

        ants::assets::LevelData canyon_lvl{};
        canyon_lvl.description = "Grand Canyon";
        ASSERT_EQ(detect_map_biome(canyon_lvl, true, "assets/maps/GRAND_CANYON.LVL"), AudioBiome::GrandCanyon);
        ASSERT_EQ(detect_map_biome(backyard_lvl, false, "Community-Maps/RED_GORGE.LVL"), AudioBiome::GrandCanyon);

        ants::assets::LevelData volcano_lvl{};
        volcano_lvl.description = "Volcano";
        ASSERT_EQ(detect_map_biome(volcano_lvl, false, "assets/maps/VOLCANO.LVL"), AudioBiome::Volcano);
        ASSERT_EQ(detect_map_biome(volcano_lvl, true, "assets/maps/VOLCANO.LVL"), AudioBiome::Volcano);

        const auto root = make_temp_dir("ambience");
        write_sine_wav_s16(root / "assets/audio/sfx/button_click.wav", 48000u, 1u, 4800u, 500.0, 500.0, 0.5);

        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.set_audio_data_root(root.u8string());
        ASSERT_TRUE(mixer.init_from_directory((root / "assets/audio/sfx").u8string(), 48000u));
        mixer.set_ambience_volume(100);

        // Missing ambient file on disk -> graceful silent no-op while tracking target biome
        ASSERT_FALSE(mixer.set_biome_ambience(AudioBiome::Volcano, 0.1f));
        ASSERT_EQ(mixer.biome_ambience(), AudioBiome::Volcano);
        ASSERT_FALSE(mixer.is_biome_ambience_file_active());
        for (int16_t s : mixer.render_frames(1024u)) ASSERT_EQ(s, 0);

        // Write Backyard (300 Hz) and GrandCanyon (900 Hz) 48 kHz looping ambient beds into audio_v1/ambience/
        write_sine_wav_s16(root / "assets/audio_v1/ambience/ambience_backyard.wav", 48000u, 2u, 4800u, 300.0, 300.0, 0.55);
        write_sine_wav_s16(root / "assets/audio_v1/ambience/ambience_grand_canyon.wav", 48000u, 2u, 4800u, 900.0, 900.0, 0.55);

        ASSERT_TRUE(mixer.set_biome_ambience(AudioBiome::Backyard, 0.05f));
        ASSERT_TRUE(mixer.is_biome_ambience_file_active());

        // Advance across multiple loop boundaries (4800-frame clip looped across 14400 rendered frames)
        const auto loop_pcm = mixer.render_frames(14400u);
        ASSERT_NEAR(estimate_left_freq_hz(loop_pcm, 48000u, 4000u, 8000u), 300.0, 10.0);

        // Smooth crossfade Backyard (300 Hz) -> GrandCanyon (900 Hz) over 0.10 s (4800 frames)
        ASSERT_TRUE(mixer.set_biome_ambience(AudioBiome::GrandCanyon, 0.10f));
        const auto xfade_mid = mixer.render_frames(2400u);
        ASSERT_GT(compute_channel_rms(xfade_mid, 0u, 200u, 2000u), 0.15);
        const auto xfade_done = mixer.render_frames(6000u);
        ASSERT_NEAR(estimate_left_freq_hz(xfade_done, 48000u, 1500u, 4000u), 900.0, 12.0);

        // SFX volume == 0 leaves Biome Ambience audible; Ambience Volume == 0 mutes it completely!
        mixer.set_sound_volume(0);
        ASSERT_GT(compute_channel_rms(mixer.render_frames(2048u), 0u, 256u, 1500u), 0.20);

        mixer.set_ambience_volume(0);
        (void)mixer.render_frames(1024u);  // Settle 12ms gain ramp
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);

        mixer.set_ambience_volume(80);
        (void)mixer.render_frames(1024u);
        ASSERT_GT(compute_channel_rms(mixer.render_frames(1024u), 0u, 128u, 800u), 0.10);

        // Crossfade to AudioBiome::None fades cleanly to complete silence
        ASSERT_FALSE(mixer.set_biome_ambience(AudioBiome::None, 0.05f));
        (void)mixer.render_frames(3600u);
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);

        // Settings persistence check (`weather_volume` and `ambience_volume` alias)
        {
            ConfigStore store;
            store.set_int("ambience_volume", 73);
            game_menu::MenuSettings ms;
            ms.load(store);
            ASSERT_EQ(ms.weather_volume, 73);
        }

        std::filesystem::remove_all(root);
    } TEST_END();

    // --------------------------------------------------------------------------------------------
    // 5. Dynamic Combat & Final-Minute Music Intensity + Biome Music Routing
    // --------------------------------------------------------------------------------------------
    TEST_CASE("5. Adaptive Music: Biome Routes, Combat Escalation, Final-60s Trigger & Stem Layer Fallback") {
        const auto root = make_temp_dir("music");
        write_sine_wav_s16(root / "assets/audio/sfx/melee_attack.wav", 48000u, 1u, 2400u, 500.0, 500.0, 0.4);

        // Author 48 kHz music themes + synchronized intensity stem for Volcano, and no intensity stem for GrandCanyon
        write_sine_wav_s16(root / "assets/audio_v1/music/menu.wav", 48000u, 2u, 24000u, 220.0, 220.0, 0.55);
        write_sine_wav_s16(root / "assets/audio_v1/music/backyard.wav", 48000u, 2u, 24000u, 260.0, 260.0, 0.55);
        write_sine_wav_s16(root / "assets/audio_v1/music/volcano.wav", 48000u, 2u, 24000u, 240.0, 240.0, 0.55);
        write_sine_wav_s16(root / "assets/audio_v1/music/volcano_intense.wav", 48000u, 2u, 24000u, 960.0, 960.0, 0.55);
        write_sine_wav_s16(root / "assets/audio_v1/music/grand_canyon.wav", 48000u, 2u, 24000u, 330.0, 330.0, 0.55);
        write_sine_wav_s16(root / "assets/audio_v1/music/victory.wav", 48000u, 2u, 6000u, 523.25, 659.25, 0.60);
        write_sine_wav_s16(root / "assets/audio_v1/music/defeat.wav", 48000u, 2u, 6000u, 196.00, 233.08, 0.60);

        AudioMixer mixer;
        mixer.set_headless_mode(false);
        mixer.set_audio_data_root(root.u8string());
        ASSERT_TRUE(mixer.init_from_directory((root / "assets/audio/sfx").u8string(), 48000u));
        mixer.set_music_volume(0.85f);
        mixer.set_music_intensity_slew(0.05f, 0.08f);

        // Route: Menu -> Volcano (with companion volcano_intense.wav stem!)
        ASSERT_TRUE(mixer.play_music_route(MusicRoute::Menu, 0.0f));
        ASSERT_EQ(mixer.current_music_route(), MusicRoute::Menu);
        ASSERT_FALSE(mixer.has_active_intensity_stem());

        ASSERT_TRUE(mixer.play_music_route(MusicRoute::Volcano, 0.05f));
        ASSERT_EQ(mixer.current_music_route(), MusicRoute::Volcano);
        ASSERT_TRUE(mixer.has_active_intensity_stem());
        ASSERT_EQ(mixer.music_intensity(), MusicIntensity::Calm);

        // Calm state plays 240 Hz base Volcano stem
        const auto calm_pcm = mixer.render_frames(7200u);
        ASSERT_NEAR(estimate_left_freq_hz(calm_pcm, 48000u, 3000u, 4000u), 240.0, 12.0);

        // Escalate combat via ingested simulation combat events -> transitions to MusicIntensity::Combat & blends 960 Hz stem!
        mixer.set_sound_volume(0);  // Mute SFX so we measure pure music output
        std::vector<ants::sim::AudioEvent> raid_events(5, ants::sim::AudioEvent{SoundId::MeleeAttack, 320, 320, 1, 255});
        mixer.ingest_simulation_events(raid_events, 0);
        mixer.update_match_music_state(180000u, true, true, 0.05f);
        ASSERT_EQ(mixer.music_intensity(), MusicIntensity::Combat);

        const auto combat_pcm = mixer.render_frames(7200u);
        ASSERT_GT(mixer.music_intensity_level(), 0.70f);
        ASSERT_GT(estimate_left_freq_hz(combat_pcm, 48000u, 3200u, 3800u), 600.0);

        // Quiet down for 8 seconds -> combat heat decays back to Calm (240 Hz)
        for (int t = 0; t < 40; ++t) {
            mixer.update_match_music_state(120000u, true, true, 0.25f);
        }
        ASSERT_EQ(mixer.music_intensity(), MusicIntensity::Calm);
        const auto cooled_pcm = mixer.render_frames(6000u);
        ASSERT_NEAR(estimate_left_freq_hz(cooled_pcm, 48000u, 2000u, 3600u), 240.0, 14.0);

        // Enter final 60 seconds (59,950 ms remaining) -> latches FinalMinute at full 1.0 intensity (960 Hz)!
        mixer.update_match_music_state(59950u, true, true, 0.05f);
        ASSERT_EQ(mixer.music_intensity(), MusicIntensity::FinalMinute);
        const auto final_pcm = mixer.render_frames(6000u);
        ASSERT_NEAR(mixer.music_intensity_level(), 1.0f, 0.02f);
        ASSERT_NEAR(estimate_left_freq_hz(final_pcm, 48000u, 2400u, 3400u), 960.0, 15.0);

        // Fallback check: GrandCanyon has no _intense stem yet -> keeps playing 330 Hz cleanly during FinalMinute!
        ASSERT_TRUE(mixer.play_music_route(MusicRoute::GrandCanyon, 0.04f));
        ASSERT_FALSE(mixer.has_active_intensity_stem());
        mixer.update_match_music_state(30000u, true, true, 0.05f);
        ASSERT_EQ(mixer.music_intensity(), MusicIntensity::FinalMinute);
        const auto canyon_pcm = mixer.render_frames(6000u);
        ASSERT_NEAR(estimate_left_freq_hz(canyon_pcm, 48000u, 2400u, 3400u), 330.0, 12.0);

        // Non-looping Victory / Defeat themes play through and stop cleanly at EOF
        ASSERT_TRUE(mixer.play_music_route(MusicRoute::Victory, 0.0f));
        ASSERT_FALSE(mixer.music_loops());
        ASSERT_TRUE(mixer.is_music_playing());
        (void)mixer.render_frames(8000u);
        ASSERT_FALSE(mixer.is_music_playing());

        ASSERT_TRUE(mixer.play_music_route(MusicRoute::Defeat, 0.0f));
        ASSERT_TRUE(mixer.is_music_playing());
        (void)mixer.render_frames(8000u);
        ASSERT_FALSE(mixer.is_music_playing());

        std::filesystem::remove_all(root);
    } TEST_END();

    // --------------------------------------------------------------------------------------------
    // 6. Steam v1 `assets/audio_v1/` Overlay Priority & Per-Asset Fallback to `assets/audio/`
    // --------------------------------------------------------------------------------------------
    TEST_CASE("6. Steam v1 `assets/audio_v1/` Overlay Priority Over `assets/audio/` Across SFX, Ambience & Music") {
        const auto root = make_temp_dir("overlay_v1");

        // Legacy fallback pack (`assets/audio/`): 11.025 kHz 8-bit 250 Hz SFX & 250 Hz INTRO
        write_sine_wav_u8_mono(root / "assets/audio/sfx/sound_066_harvest.wav", 11025u, 4410u, 250.0, 0.65);
        write_sine_wav_u8_mono(root / "assets/audio/sfx/sound_071_splash.wav", 11025u, 4410u, 310.0, 0.65);
        write_sine_wav_s16(root / "assets/audio/music/INTRO.wav", 44100u, 2u, 12000u, 250.0, 250.0, 0.55);
        write_sine_wav_s16(root / "assets/audio/ambience/ambience_backyard.wav", 44100u, 2u, 8820u, 250.0, 250.0, 0.50);

        // Steam v1 overlay pack (`assets/audio_v1/`): overrides FoodHarvest (1200 Hz 48 kHz), INTRO (1200 Hz 48 kHz),
        // and Backyard ambience (1200 Hz 48 kHz), while leaving WaterSplash to fall back to `assets/audio/` (310 Hz)!
        write_sine_wav_s16(root / "assets/audio_v1/sfx/food_harvest_v1.wav", 48000u, 1u, 12000u, 1200.0, 1200.0, 0.65);
        write_sine_wav_s16(root / "assets/audio_v1/sfx/food_harvest_v2.wav", 48000u, 1u, 12000u, 1200.0, 1200.0, 0.65);
        write_sine_wav_s16(root / "assets/audio_v1/music/INTRO.wav", 48000u, 2u, 16000u, 1200.0, 1200.0, 0.55);
        write_sine_wav_s16(root / "assets/audio_v1/ambience/ambience_backyard.wav", 48000u, 2u, 12000u, 1200.0, 1200.0, 0.50);

        AudioMixer mixer;
        mixer.set_headless_mode(false);
        mixer.set_audio_data_root(root.u8string());
        // Pass legacy `assets/audio/sfx`: init_from_directory must auto-discover sibling `assets/audio_v1/sfx`!
        ASSERT_TRUE(mixer.init_from_directory((root / "assets/audio/sfx").u8string(), 48000u));
        mixer.set_sfx_randomization_enabled(false);

        // 1. Overridden SFX (`FoodHarvest`) uses the 2 variants from `audio_v1` (1200 Hz), NOT legacy 250 Hz!
        ASSERT_EQ(mixer.sound_variant_count(SoundId::FoodHarvest), 2u);
        ASSERT_GE(mixer.play_sfx(SoundId::FoodHarvest, 0.9f, 128), 0);
        const auto sfx_v1_pcm = mixer.render_frames(4800u);
        ASSERT_NEAR(estimate_left_freq_hz(sfx_v1_pcm, 48000u, 200u, 4000u), 1200.0, 16.0);
        mixer.stop_all();

        // 2. Non-overridden SFX (`WaterSplash`) falls back cleanly to `assets/audio/sfx` (310 Hz)!
        ASSERT_EQ(mixer.sound_variant_count(SoundId::WaterSplash), 1u);
        ASSERT_GE(mixer.play_sfx(SoundId::WaterSplash, 0.9f, 128), 0);
        const auto sfx_fb_pcm = mixer.render_frames(4800u);
        ASSERT_NEAR(estimate_left_freq_hz(sfx_fb_pcm, 48000u, 200u, 4000u), 310.0, 16.0);
        mixer.stop_all();

        // 3. Music requesting `assets/audio/music/INTRO.mp3` automatically resolves `assets/audio_v1/music/INTRO.wav` (1200 Hz)!
        ASSERT_TRUE(mixer.play_music((root / "assets/audio/music/INTRO.mp3").u8string(), false));
        ASSERT_TRUE(mixer.resolved_music_filepath().find("audio_v1") != std::string::npos);
        const auto mus_pcm = mixer.render_frames(4800u);
        ASSERT_NEAR(estimate_left_freq_hz(mus_pcm, 48000u, 200u, 4000u), 1200.0, 16.0);
        mixer.stop_music();

        // 4. Biome ambience resolves `assets/audio_v1/ambience/ambience_backyard.wav` (1200 Hz) over `assets/audio/`!
        mixer.set_ambience_volume(100);
        ASSERT_TRUE(mixer.set_biome_ambience(AudioBiome::Backyard, 0.0f));
        ASSERT_TRUE(mixer.biome_ambience_filepath().find("audio_v1") != std::string::npos);
        const auto amb_pcm = mixer.render_frames(4800u);
        ASSERT_NEAR(estimate_left_freq_hz(amb_pcm, 48000u, 200u, 4000u), 1200.0, 16.0);

        std::filesystem::remove_all(root);
    } TEST_END();

    // --------------------------------------------------------------------------------------------
    // 7. Thread-Safe SDL3 Audio Stream Mixer Stability Under `SDL_AUDIO_DRIVER=dummy`
    // --------------------------------------------------------------------------------------------
    TEST_CASE("7. Thread-Safe SDL3 Mixer Stress Under `SDL_AUDIO_DRIVER=dummy`") {
        const auto root = make_temp_dir("sdl_dummy_mt");
        for (int v = 1; v <= 4; ++v) {
            write_sine_wav_s16(
                root / ("assets/audio_v1/sfx/food_harvest_v" + std::to_string(v) + ".wav"),
                48000u, 1u, 6000u, 360.0 + 90.0 * v, 360.0, 0.55);
            write_sine_wav_s16(
                root / ("assets/audio_v1/sfx/emote_dance_v" + std::to_string(v) + ".wav"),
                48000u, 1u, 5000u, 520.0 + 70.0 * v, 520.0, 0.50);
        }
        write_sine_wav_s16(root / "assets/audio_v1/ambience/ambience_volcano.wav", 48000u, 2u, 9600u, 140.0, 145.0, 0.45);
        write_sine_wav_s16(root / "assets/audio_v1/ambience/ambience_grand_canyon.wav", 48000u, 2u, 9600u, 280.0, 285.0, 0.45);
        write_sine_wav_s16(root / "assets/audio_v1/music/volcano.wav", 48000u, 2u, 12000u, 220.0, 330.0, 0.50);
        write_sine_wav_s16(root / "assets/audio_v1/music/volcano_intense.wav", 48000u, 2u, 12000u, 440.0, 660.0, 0.50);
        write_sine_wav_s16(root / "assets/audio_v1/music/grand_canyon.wav", 48000u, 2u, 12000u, 293.66, 440.0, 0.50);

        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);

        AudioMixer mixer;
        mixer.set_headless_mode(false);
        mixer.set_audio_data_root(root.u8string());
        ASSERT_TRUE(mixer.init_from_directory((root / "assets/audio_v1/sfx").u8string(), 48000u));
        const bool sdl_opened = mixer.init_sdl_audio(512u);
        ASSERT_TRUE(sdl_opened);
        {
            const char* drv = SDL_GetCurrentAudioDriver();
            ASSERT_TRUE(drv != nullptr && std::strcmp(drv, "dummy") == 0);
        }

        std::atomic<bool> keep_running{true};
        std::vector<std::thread> workers;

        // Thread A: Rapid spatial & non-spatial multi-variant SFX triggers
        workers.emplace_back([&]() {
            for (int i = 0; i < 240 && keep_running.load(std::memory_order_relaxed); ++i) {
                const float wx = static_cast<float>((i * 7) % 60);
                const float wz = static_cast<float>((i * 11) % 48);
                (void)mixer.play_sfx_at(SoundId::FoodHarvest, wx, wz, 0.85f, static_cast<uint8_t>(100 + (i & 31)));
                (void)mixer.play_sfx(SoundId::EmoteDance, 0.75f, 120);
                if ((i & 15) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });

        // Thread B: Continuous 3D Camera panning & zoom sweeps (0.2x .. 16x)
        workers.emplace_back([&]() {
            for (int i = 0; i < 200 && keep_running.load(std::memory_order_relaxed); ++i) {
                const float z = 0.20f + 15.80f * (static_cast<float>(i % 40) / 39.0f);
                const float cx = 10.0f + static_cast<float>(i % 30);
                const float cz = 8.0f + static_cast<float>((i * 3) % 24);
                mixer.set_listener_3d(cx, cz, z, 16.0f / std::sqrt(z), 10.0f / std::sqrt(z));
                if ((i & 15) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });

        // Thread C: Biome ambience crossfades, adaptive music routes, combat & final-minute intensity transitions
        workers.emplace_back([&]() {
            for (int i = 0; i < 36 && keep_running.load(std::memory_order_relaxed); ++i) {
                const AudioBiome b = (i % 3 == 0) ? AudioBiome::Volcano
                                   : ((i % 3 == 1) ? AudioBiome::GrandCanyon : AudioBiome::None);
                (void)mixer.set_biome_ambience(b, 0.03f);
                (void)mixer.play_music_route((i % 2 == 0) ? MusicRoute::Volcano : MusicRoute::GrandCanyon, 0.03f);
                mixer.notify_combat_intensity(0.60f);
                mixer.update_match_music_state((i > 24) ? 45000u : 180000u, true, true, 0.05f);
                mixer.set_ambience_volume(30 + (i * 7) % 70);
                mixer.set_output_gain(0.50f + 0.50f * static_cast<float>(i & 1));
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
        });

        for (auto& th : workers) th.join();
        keep_running.store(false, std::memory_order_relaxed);

        // Give SDL3 dummy audio thread a short slice so callback mixes live frames concurrently, and also mix a probe block
        std::this_thread::sleep_for(std::chrono::milliseconds(45));
        const auto probe = mixer.render_frames(1024u);
        ASSERT_EQ(probe.size(), 2048u);
        ASSERT_GT(mixer.sample_clock(), 1024u);
        for (int16_t s : probe) {
            ASSERT_GE(static_cast<int32_t>(s), -32768);
            ASSERT_LE(static_cast<int32_t>(s), 32767);
        }

        mixer.shutdown_sdl_audio();
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        std::filesystem::remove_all(root);
    } TEST_END();

    std::cout << "=== Summary: " << g_cases_run << " cases, " << g_assert_count
              << " assertions, " << g_test_failures << " failures ===\n";
    return (g_test_failures == 0) ? 0 : 1;
}
