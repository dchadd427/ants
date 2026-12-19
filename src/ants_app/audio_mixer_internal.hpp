#pragma once

// Internal streaming audio decoders (8/16/24/32f WAV + MP3 with linear sample-rate resampling),
// adaptive dual-deck music crossfader + synchronized intensity stem state, and per-biome looping
// ambient soundscape bus state shared across audio_mixer*.cpp and audio_dynamic.cpp (#430).

#include "ants_app/audio_mixer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "ants_app/dr_mp3.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace ants::app::audio_detail {

inline uint16_t read_le16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                                 static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u));
}

inline uint32_t read_le32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline float decode_wav_sample(const uint8_t* p, uint16_t format_tag, uint16_t bits_per_sample) noexcept {
    if (format_tag == 1u) {
        if (bits_per_sample == 8u) {
            return (static_cast<float>(p[0]) - 128.0f) * (1.0f / 128.0f);
        }
        if (bits_per_sample == 16u) {
            const int16_t v = static_cast<int16_t>(read_le16(p));
            return static_cast<float>(v) * (1.0f / 32768.0f);
        }
        if (bits_per_sample == 24u) {
            uint32_t u = static_cast<uint32_t>(p[0]) |
                         (static_cast<uint32_t>(p[1]) << 8u) |
                         (static_cast<uint32_t>(p[2]) << 16u);
            if ((u & 0x800000u) != 0u) u |= 0xFF000000u;
            const int32_t v = static_cast<int32_t>(u);
            return static_cast<float>(v) * (1.0f / 8388608.0f);
        }
        if (bits_per_sample == 32u) {
            const int32_t v = static_cast<int32_t>(read_le32(p));
            return static_cast<float>(static_cast<double>(v) * (1.0 / 2147483648.0));
        }
    } else if (format_tag == 3u && bits_per_sample == 32u) {
        float v = 0.0f;
        std::memcpy(&v, p, sizeof(float));
        return std::isfinite(v) ? std::clamp(v, -1.0f, 1.0f) : 0.0f;
    }
    return 0.0f;
}

struct WavView {
    uint16_t format_tag{0};
    uint16_t channels{0};
    uint32_t sample_rate{0};
    uint16_t bits_per_sample{0};
    uint16_t bytes_per_sample{0};
    uint16_t frame_bytes{0};
    size_t data_offset{0};
    size_t total_frames{0};
};

inline bool inspect_wav_bytes(const uint8_t* data, size_t size, WavView& out) noexcept {
    if (!data || size < 44u) return false;
    if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) return false;

    uint16_t format_tag = 0u;
    uint16_t channels = 0u;
    uint32_t sample_rate = 0u;
    uint16_t bits_per_sample = 0u;
    bool has_fmt = false;
    size_t data_off = 0u;
    size_t data_len = 0u;
    bool has_data = false;

    size_t pos = 12u;
    while (pos + 8u <= size) {
        const uint8_t* hdr = data + pos;
        const uint32_t chunk_size = read_le32(hdr + 4);
        pos += 8u;
        if (pos + static_cast<size_t>(chunk_size) > size) break;

        if (std::memcmp(hdr, "fmt ", 4) == 0 && chunk_size >= 16u) {
            format_tag = read_le16(data + pos);
            channels = read_le16(data + pos + 2u);
            sample_rate = read_le32(data + pos + 4u);
            bits_per_sample = read_le16(data + pos + 14u);
            has_fmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0 && chunk_size > 0u) {
            data_off = pos;
            data_len = static_cast<size_t>(chunk_size);
            has_data = true;
        }
        pos += static_cast<size_t>(chunk_size) + static_cast<size_t>(chunk_size & 1u);
    }

    if (!has_fmt || !has_data || sample_rate == 0u || (channels != 1u && channels != 2u)) return false;
    const bool valid_pcm = (format_tag == 1u) &&
                           (bits_per_sample == 8u || bits_per_sample == 16u ||
                            bits_per_sample == 24u || bits_per_sample == 32u);
    const bool valid_f32 = (format_tag == 3u) && (bits_per_sample == 32u);
    if (!valid_pcm && !valid_f32) return false;

    const uint16_t bps = static_cast<uint16_t>(bits_per_sample / 8u);
    const uint16_t fb = static_cast<uint16_t>(bps * channels);
    if (fb == 0u || data_len < static_cast<size_t>(fb)) return false;

    out.format_tag = format_tag;
    out.channels = channels;
    out.sample_rate = sample_rate;
    out.bits_per_sample = bits_per_sample;
    out.bytes_per_sample = bps;
    out.frame_bytes = fb;
    out.data_offset = data_off;
    out.total_frames = data_len / static_cast<size_t>(fb);
    return out.total_frames > 0u;
}

/// Parses a WAV file (8/16/24-bit PCM or 32-bit float, mono or stereo, any sample rate including 48 kHz)
/// into a mono `SoundClip` for the 32-channel spatial SFX mixer.
inline bool parse_wav_sound_clip(const std::filesystem::path& path,
                                 uint32_t sound_id,
                                 ants::assets::SoundClip& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    const std::streampos end_pos = f.tellg();
    if (end_pos < std::streampos{44}) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(end_pos));
    f.seekg(0, std::ios::beg);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(end_pos))) return false;

    WavView view{};
    if (!inspect_wav_bytes(buf.data(), buf.size(), view)) return false;

    ants::assets::WaveFormat fmt{};
    fmt.format_tag = 1u;
    fmt.channels = 1u;
    fmt.samples_per_sec = view.sample_rate;

    if (view.format_tag == 1u && view.channels == 1u &&
        (view.bits_per_sample == 8u || view.bits_per_sample == 16u)) {
        fmt.bits_per_sample = view.bits_per_sample;
        fmt.block_align = view.bytes_per_sample;
        fmt.avg_bytes_per_sec = view.sample_rate * static_cast<uint32_t>(view.bytes_per_sample);
        const size_t byte_len = view.total_frames * static_cast<size_t>(view.frame_bytes);
        out.pcm_data.assign(buf.begin() + static_cast<std::ptrdiff_t>(view.data_offset),
                            buf.begin() + static_cast<std::ptrdiff_t>(view.data_offset + byte_len));
    } else {
        fmt.bits_per_sample = 16u;
        fmt.block_align = 2u;
        fmt.avg_bytes_per_sec = view.sample_rate * 2u;
        out.pcm_data.resize(view.total_frames * 2u);
        const uint8_t* raw = buf.data() + view.data_offset;
        for (size_t i = 0u; i < view.total_frames; ++i) {
            const uint8_t* frame_ptr = raw + i * static_cast<size_t>(view.frame_bytes);
            float mono = decode_wav_sample(frame_ptr, view.format_tag, view.bits_per_sample);
            if (view.channels == 2u) {
                const float right = decode_wav_sample(
                    frame_ptr + static_cast<size_t>(view.bytes_per_sample),
                    view.format_tag,
                    view.bits_per_sample);
                mono = 0.5f * (mono + right);
            }
            const int32_t q = std::clamp(static_cast<int32_t>(std::lround(mono * 32767.0f)), -32768, 32767);
            const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(q));
            out.pcm_data[i * 2u + 0u] = static_cast<uint8_t>(u & 0xFFu);
            out.pcm_data[i * 2u + 1u] = static_cast<uint8_t>((u >> 8u) & 0xFFu);
        }
    }

    out.id = sound_id;
    out.name = path.filename().string();
    out.filename = out.name;
    out.format = fmt;
    return true;
}

/// Zero-allocation streaming audio decoder supporting in-memory WAV (8/16/24/32f) and MP3 (`dr_mp3`)
/// with linear stereo resampling from source sample rate (e.g. 48 kHz) to `output_sample_rate`.
struct AudioStreamSource {
    static constexpr size_t kMp3ChunkFrames = 256u;

    std::shared_ptr<const std::vector<uint8_t>> file_data;
    bool is_open{false};
    bool is_wav{false};
    WavView wav{};
    size_t wav_cursor{0u};

    drmp3 mp3{};
    uint32_t sample_rate{44100u};
    uint16_t channels{2u};

    std::array<float, kMp3ChunkFrames * 2u> mp3_buf{};
    size_t mp3_buf_pos{0u};
    size_t mp3_buf_len{0u};

    double resamp_frac{0.0};
    float prev_l{0.0f};
    float prev_r{0.0f};
    float curr_l{0.0f};
    float curr_r{0.0f};
    bool primed{false};

    ~AudioStreamSource() {
        cleanup();
    }

    void cleanup() noexcept {
        if (is_open && !is_wav) {
            drmp3_uninit(&mp3);
        }
        is_open = false;
        is_wav = false;
        file_data.reset();
        wav = WavView{};
        wav_cursor = 0u;
        mp3_buf_pos = 0u;
        mp3_buf_len = 0u;
        resamp_frac = 0.0;
        prev_l = prev_r = curr_l = curr_r = 0.0f;
        primed = false;
    }

    bool open_memory(std::shared_ptr<const std::vector<uint8_t>> bytes) noexcept {
        cleanup();
        if (!bytes || bytes->empty()) return false;

        WavView wv{};
        if (inspect_wav_bytes(bytes->data(), bytes->size(), wv)) {
            file_data = std::move(bytes);
            is_wav = true;
            is_open = true;
            wav = wv;
            wav_cursor = 0u;
            sample_rate = wv.sample_rate;
            channels = wv.channels;
            return true;
        }

        file_data = std::move(bytes);
        if (!drmp3_init_memory(&mp3, file_data->data(), file_data->size(), nullptr)) {
            file_data.reset();
            return false;
        }
        if ((mp3.channels != 1u && mp3.channels != 2u) || mp3.sampleRate == 0u) {
            drmp3_uninit(&mp3);
            file_data.reset();
            return false;
        }
        is_wav = false;
        is_open = true;
        sample_rate = mp3.sampleRate;
        channels = static_cast<uint16_t>(mp3.channels);
        return true;
    }

    bool fetch_native_stereo_frame(float& out_l, float& out_r, bool loop) noexcept {
        if (!is_open || !file_data) return false;
        if (is_wav) {
            if (wav_cursor >= wav.total_frames) {
                if (!loop || wav.total_frames == 0u) return false;
                wav_cursor = 0u;
            }
            const uint8_t* ptr = file_data->data() + wav.data_offset +
                                 wav_cursor * static_cast<size_t>(wav.frame_bytes);
            const float l = decode_wav_sample(ptr, wav.format_tag, wav.bits_per_sample);
            const float r = (wav.channels == 2u)
                                ? decode_wav_sample(ptr + static_cast<size_t>(wav.bytes_per_sample),
                                                    wav.format_tag,
                                                    wav.bits_per_sample)
                                : l;
            ++wav_cursor;
            out_l = l;
            out_r = r;
            return true;
        }

        if (mp3_buf_pos >= mp3_buf_len) {
            mp3_buf_pos = 0u;
            drmp3_uint64 got = drmp3_read_pcm_frames_f32(&mp3, kMp3ChunkFrames, mp3_buf.data());
            if (got == 0u && loop) {
                drmp3_seek_to_pcm_frame(&mp3, 0u);
                got = drmp3_read_pcm_frames_f32(&mp3, kMp3ChunkFrames, mp3_buf.data());
            }
            mp3_buf_len = static_cast<size_t>(got);
            if (mp3_buf_len == 0u) return false;
        }

        if (channels == 2u) {
            out_l = mp3_buf[mp3_buf_pos * 2u + 0u];
            out_r = mp3_buf[mp3_buf_pos * 2u + 1u];
        } else {
            out_l = mp3_buf[mp3_buf_pos];
            out_r = out_l;
        }
        ++mp3_buf_pos;
        return true;
    }

    /// Reads `num_frames` stereo float frames resampled to `output_rate`. Sets `out_eof = true` when non-looping stream ends.
    size_t read_stereo_frames(float* out_stereo,
                              size_t num_frames,
                              uint32_t output_rate,
                              bool loop,
                              bool& out_eof) noexcept {
        out_eof = false;
        if (!is_open || num_frames == 0u || output_rate == 0u) {
            if (num_frames > 0u) std::memset(out_stereo, 0, num_frames * 2u * sizeof(float));
            out_eof = true;
            return 0u;
        }

        if (sample_rate == output_rate && !primed) {
            size_t produced = 0u;
            while (produced < num_frames) {
                float l = 0.0f;
                float r = 0.0f;
                if (!fetch_native_stereo_frame(l, r, loop)) {
                    out_eof = true;
                    break;
                }
                out_stereo[produced * 2u + 0u] = l;
                out_stereo[produced * 2u + 1u] = r;
                ++produced;
            }
            if (produced < num_frames) {
                std::memset(out_stereo + produced * 2u, 0, (num_frames - produced) * 2u * sizeof(float));
            }
            return produced;
        }

        if (!primed) {
            if (!fetch_native_stereo_frame(prev_l, prev_r, loop)) {
                std::memset(out_stereo, 0, num_frames * 2u * sizeof(float));
                out_eof = true;
                return 0u;
            }
            if (!fetch_native_stereo_frame(curr_l, curr_r, loop)) {
                curr_l = prev_l;
                curr_r = prev_r;
            }
            resamp_frac = 0.0;
            primed = true;
        }

        const double step = static_cast<double>(sample_rate) / static_cast<double>(output_rate);
        size_t produced = 0u;
        while (produced < num_frames) {
            const float f = static_cast<float>(resamp_frac);
            out_stereo[produced * 2u + 0u] = prev_l + (curr_l - prev_l) * f;
            out_stereo[produced * 2u + 1u] = prev_r + (curr_r - prev_r) * f;
            ++produced;

            resamp_frac += step;
            while (resamp_frac >= 1.0) {
                resamp_frac -= 1.0;
                prev_l = curr_l;
                prev_r = curr_r;
                float nl = 0.0f;
                float nr = 0.0f;
                if (!fetch_native_stereo_frame(nl, nr, loop)) {
                    out_eof = true;
                    if (produced < num_frames) {
                        std::memset(out_stereo + produced * 2u, 0, (num_frames - produced) * 2u * sizeof(float));
                    }
                    return produced;
                }
                curr_l = nl;
                curr_r = nr;
            }
        }
        return produced;
    }
};

}  // namespace ants::app::audio_detail

namespace ants::app {

struct AudioMixer::MusicStream {
    audio_detail::AudioStreamSource base;
    audio_detail::AudioStreamSource intense;
    bool has_intense_stem{false};
    bool is_open{false};
    bool is_playing{false};
    bool is_paused{false};
    bool loop{true};
    float volume{0.8f};
    float fade_volume{1.0f};
    float fade_start{1.0f};
    float fade_target{1.0f};
    float fade_duration{0.0f};
    float fade_elapsed{0.0f};
    bool is_fading{false};
    bool stop_after_fade{false};
    std::string filepath;
    std::string resolved_filepath;
    std::string intense_filepath;

    void cleanup() noexcept {
        base.cleanup();
        intense.cleanup();
        has_intense_stem = false;
        is_open = false;
        is_playing = false;
        is_paused = false;
        is_fading = false;
        stop_after_fade = false;
        fade_volume = 1.0f;
        fade_start = 1.0f;
        fade_target = 1.0f;
        fade_duration = 0.0f;
        fade_elapsed = 0.0f;
    }

    void begin_fade(float to_gain, float duration_sec, bool stop_on_complete) noexcept {
        const float clamped_to = std::clamp(to_gain, 0.0f, 1.0f);
        if (duration_sec <= 0.001f) {
            fade_volume = clamped_to;
            fade_start = clamped_to;
            fade_target = clamped_to;
            fade_duration = 0.0f;
            fade_elapsed = 0.0f;
            is_fading = false;
            stop_after_fade = false;
            if (stop_on_complete && clamped_to <= 0.0001f) {
                is_playing = false;
            }
            return;
        }
        fade_start = fade_volume;
        fade_target = clamped_to;
        fade_duration = duration_sec;
        fade_elapsed = 0.0f;
        is_fading = true;
        stop_after_fade = stop_on_complete;
    }

    void advance_fade(float dt_sec) noexcept {
        if (!is_playing || !is_fading || dt_sec <= 0.0f) return;
        fade_elapsed += dt_sec;
        if (fade_elapsed >= fade_duration || fade_duration <= 0.0001f) {
            fade_volume = fade_target;
            is_fading = false;
            if (stop_after_fade && fade_target <= 0.0001f) {
                is_playing = false;
            }
            stop_after_fade = false;
        } else {
            const float u = std::clamp(fade_elapsed / fade_duration, 0.0f, 1.0f);
            fade_volume = fade_start + (fade_target - fade_start) * u;
        }
    }
};

struct AmbientDeck {
    audio_detail::AudioStreamSource source;
    AudioBiome biome{AudioBiome::None};
    std::string filepath;
    float gain_now{0.0f};
    float gain_target{0.0f};
    float fade_rate_per_sec{1.0f};
    bool active{false};
};

struct AudioMixer::BiomeAmbientState {
    AudioBiome target_biome{AudioBiome::None};
    std::unique_ptr<AmbientDeck> current;
    std::unique_ptr<AmbientDeck> outgoing;
};

}  // namespace ants::app
