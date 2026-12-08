#include "ants_app/audio_mixer.hpp"
#include "ants_app/tactical_ping.hpp"

#include <cmath>
#include <cstring>
#include <algorithm>
#include <iostream>

#if defined(__has_include)
  #if __has_include(<SDL.h>)
    #include <SDL.h>
  #elif __has_include(<SDL2/SDL.h>)
    #include <SDL2/SDL.h>
  #endif
#else
  #include <SDL2/SDL.h>
#endif

#include <fstream>
#include <filesystem>
#include <cctype>

// dr_mp3 is third-party code: its implementation is compiled without the warnings that the game's own code is held to. The pragmas are GCC / Clang
// only (MSVC warns C4068 about a pragma it does not know; its /W4 set is configured in CMakeLists.txt).
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#define DR_MP3_IMPLEMENTATION
#include "ants_app/dr_mp3.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace ants::app {

struct AudioMixer::MusicStream {
    std::shared_ptr<const std::vector<uint8_t>> file_data;
    drmp3 decoder{};
    bool is_open{false};
    bool is_playing{false};
    bool is_paused{false};
    bool loop{true};
    float volume{0.8f};
    float fade_volume{1.0f};
    float fade_duration{0.0f};
    float fade_timer{0.0f};
    bool is_fading{false};
    std::string filepath;

    void cleanup() {
        if (is_open) {
            drmp3_uninit(&decoder);
            is_open = false;
        }
        file_data.reset();
        is_playing = false;
        is_paused = false;
        is_fading = false;
        fade_volume = 1.0f;
    }

    ~MusicStream() {
        cleanup();
    }
};

static void sdl_audio_callback(void* userdata, uint8_t* stream, int len) {
    auto* mixer = static_cast<AudioMixer*>(userdata);
    if (!mixer) return;
    size_t num_frames = static_cast<size_t>(len) / (2 * sizeof(int16_t));
    mixer->mix_samples_i16(reinterpret_cast<int16_t*>(stream), num_frames);
}

AudioMixer::AudioMixer() : music_stream_(std::make_unique<MusicStream>()) {
    init_synth_ping_clips();
}

AudioMixer::~AudioMixer() {
    stop_music_preload();
    shutdown_sdl_audio();
    music_stream_.reset();
}

AudioMixer::AudioMixer(AudioMixer&& other) noexcept {
    other.stop_music_preload();
    std::scoped_lock lock(other.mixer_mutex_, other.music_cache_mutex_);
    archive_ = other.archive_;
    owned_clips_ = std::move(other.owned_clips_);
    synth_ping_clips_ = std::move(other.synth_ping_clips_);
    output_sample_rate_ = other.output_sample_rate_;
    channels_ = other.channels_;
    for (auto& ch : channels_) {
        for (size_t k = 0; k < synth_ping_clips_.size(); ++k) {
            if (ch.clip == &other.synth_ping_clips_[k]) {
                ch.clip = &synth_ping_clips_[k];
                break;
            }
        }
    }
    listener_x_ = other.listener_x_;
    listener_y_ = other.listener_y_;
    master_volume_ = other.master_volume_;
    output_gain_target_ = other.output_gain_target_;
    output_gain_now_ = other.output_gain_now_;
    limiter_env_ = other.limiter_env_;
    sound_volume_ = other.sound_volume_;
    weather_volume_ = other.weather_volume_;
    cant_go_volume_ = other.cant_go_volume_;
    sample_clock_ = other.sample_clock_;
    cant_go_last_sample_by_owner_ = std::move(other.cant_go_last_sample_by_owner_);
    headless_mode_ = other.headless_mode_;
    sdl_audio_device_ = other.sdl_audio_device_;
    music_stream_ = std::move(other.music_stream_);
    storm_ = other.storm_;
    music_cache_ = std::move(other.music_cache_);

    other.archive_ = nullptr;
    other.sdl_audio_device_ = 0;
    other.limiter_env_ = 0.0f;
    other.storm_ = StormSynthState{};
    for (auto& ch : other.channels_) {
        ch.active = false;
        ch.clip = nullptr;
    }
}

AudioMixer& AudioMixer::operator=(AudioMixer&& other) noexcept {
    if (this != &other) {
        shutdown_sdl_audio();
        other.stop_music_preload();
        std::scoped_lock lock(mixer_mutex_, other.mixer_mutex_, music_cache_mutex_, other.music_cache_mutex_);
        archive_ = other.archive_;
        owned_clips_ = std::move(other.owned_clips_);
        synth_ping_clips_ = std::move(other.synth_ping_clips_);
        output_sample_rate_ = other.output_sample_rate_;
        channels_ = other.channels_;
        for (auto& ch : channels_) {
            for (size_t k = 0; k < synth_ping_clips_.size(); ++k) {
                if (ch.clip == &other.synth_ping_clips_[k]) {
                    ch.clip = &synth_ping_clips_[k];
                    break;
                }
            }
        }
        listener_x_ = other.listener_x_;
        listener_y_ = other.listener_y_;
        master_volume_ = other.master_volume_;
        output_gain_target_ = other.output_gain_target_;
        output_gain_now_ = other.output_gain_now_;
        limiter_env_ = other.limiter_env_;
        sound_volume_ = other.sound_volume_;
        weather_volume_ = other.weather_volume_;
        cant_go_volume_ = other.cant_go_volume_;
        sample_clock_ = other.sample_clock_;
        cant_go_last_sample_by_owner_ = std::move(other.cant_go_last_sample_by_owner_);
        headless_mode_ = other.headless_mode_;
        sdl_audio_device_ = other.sdl_audio_device_;
        music_stream_ = std::move(other.music_stream_);
        storm_ = other.storm_;
        music_cache_ = std::move(other.music_cache_);

        other.archive_ = nullptr;
        other.sdl_audio_device_ = 0;
        other.limiter_env_ = 0.0f;
        other.storm_ = StormSynthState{};
        for (auto& ch : other.channels_) {
            ch.active = false;
            ch.clip = nullptr;
        }
    }
    return *this;
}

bool AudioMixer::init(const ants::assets::AssetArchive& archive, uint32_t output_sample_rate) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    archive_ = &archive;
    owned_clips_.clear();
    output_sample_rate_ = output_sample_rate;
    limiter_env_ = 0.0f;
    sample_clock_ = 0;
    cant_go_last_sample_by_owner_.clear();
    storm_ = StormSynthState{};
    storm_.weather_gain_now = (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    for (auto& ch : channels_) {
        ch.active = false;
        ch.clip = nullptr;
    }
    return true;
}

namespace {

uint16_t read_le16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t read_le32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool parse_wav_file(const std::filesystem::path& path, uint32_t sound_id, ants::assets::SoundClip& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    const std::streampos end_pos = f.tellg();
    if (end_pos < std::streampos{44}) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(end_pos));
    f.seekg(0, std::ios::beg);
    if (!f.read(reinterpret_cast<char*>(buf.data()), end_pos)) return false;

    if (std::memcmp(buf.data(), "RIFF", 4) != 0 || std::memcmp(buf.data() + 8, "WAVE", 4) != 0) {
        return false;
    }

    ants::assets::WaveFormat fmt{};
    bool has_fmt = false;
    bool has_data = false;
    std::vector<uint8_t> pcm;

    size_t pos = 12;
    while (pos + 8 <= buf.size()) {
        const uint8_t* hdr = buf.data() + pos;
        const uint32_t chunk_size = read_le32(hdr + 4);
        pos += 8;
        if (pos + chunk_size > buf.size()) break;

        if (std::memcmp(hdr, "fmt ", 4) == 0 && chunk_size >= 16) {
            fmt.format_tag = read_le16(buf.data() + pos);
            fmt.channels = read_le16(buf.data() + pos + 2);
            fmt.samples_per_sec = read_le32(buf.data() + pos + 4);
            fmt.avg_bytes_per_sec = read_le32(buf.data() + pos + 8);
            fmt.block_align = read_le16(buf.data() + pos + 12);
            fmt.bits_per_sample = read_le16(buf.data() + pos + 14);
            has_fmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0 && chunk_size > 0) {
            pcm.assign(buf.begin() + static_cast<std::ptrdiff_t>(pos),
                       buf.begin() + static_cast<std::ptrdiff_t>(pos + chunk_size));
            has_data = true;
        }
        pos += chunk_size + (chunk_size & 1u);
    }

    if (!has_fmt || !has_data || fmt.format_tag != 1 || fmt.channels != 1 ||
        fmt.bits_per_sample != 8 || fmt.samples_per_sec == 0) {
        return false;
    }

    out.id = sound_id;
    out.name = path.filename().string();
    out.filename = out.name;
    out.format = fmt;
    out.pcm_data = std::move(pcm);
    return true;
}

bool parse_sound_index(const std::string& filename, uint32_t& out_id) noexcept {
    // Expects "sound_NNN_*.wav" or "sound_NNN.wav"
    if (filename.size() < 13) return false;
    if (filename.compare(0, 6, "sound_") != 0) return false;
    std::string ext = filename.substr(filename.size() - 4);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".wav") return false;

    size_t i = 6;
    uint32_t id = 0;
    size_t digits = 0;
    while (i < filename.size() && std::isdigit(static_cast<unsigned char>(filename[i]))) {
        id = id * 10u + static_cast<uint32_t>(filename[i] - '0');
        ++digits;
        ++i;
        if (id > 1024u) return false;
    }
    if (digits == 0 || (i < filename.size() && filename[i] != '_' && filename[i] != '.')) return false;
    out_id = id;
    return true;
}

size_t clip_sample_count(const ants::assets::SoundClip& clip) noexcept {
    return (clip.format.bits_per_sample == 16) ? (clip.pcm_data.size() / 2u) : clip.pcm_data.size();
}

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

}  // namespace

void AudioMixer::init_synth_ping_clips() {
    constexpr uint32_t kRate = 44100u;
    constexpr double kTwoPi = 6.28318530717958647692;

    auto add_tone = [&](std::vector<float>& buf,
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
        const size_t i0 = static_cast<size_t>(std::max(0.0, start_sec * static_cast<double>(kRate)));
        const size_t len = static_cast<size_t>(std::max(0.0, dur_sec * static_cast<double>(kRate)));
        const size_t i1 = std::min(buf.size(), i0 + len);
        double phase = 0.0;
        for (size_t i = i0; i < i1; ++i) {
            const double lt = static_cast<double>(i - i0) / static_cast<double>(kRate);
            const double g = (glide_sec > 1e-6) ? std::min(1.0, lt / glide_sec) : 1.0;
            const double smooth_g = g * g * (3.0 - 2.0 * g);
            const double freq = freq_start + (freq_end - freq_start) * smooth_g;
            phase += (kTwoPi * freq) / static_cast<double>(kRate);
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
    };

    // 0: Danger (!) — Urgent tactical twin radar alert chime (sharp B5 double-ping with punchy low anchor).
    {
        std::vector<float> buf(static_cast<size_t>(0.48 * static_cast<double>(kRate)), 0.0f);
        add_tone(buf, 0.000, 0.16, 932.33, 987.77, 0.014, 0.003, 0.068, 0.72, 0.30, 0.14);
        add_tone(buf, 0.000, 0.09, 246.94, 220.00, 0.030, 0.002, 0.030, 0.28, 0.10, 0.00);
        add_tone(buf, 0.125, 0.34, 987.77, 1046.50, 0.016, 0.003, 0.115, 0.88, 0.34, 0.18);
        add_tone(buf, 0.125, 0.24, 1479.98, 1567.98, 0.016, 0.004, 0.075, 0.24, 0.08, 0.00);
        add_tone(buf, 0.125, 0.10, 261.63, 246.94, 0.030, 0.002, 0.035, 0.30, 0.08, 0.00);
        synth_ping_clips_[0] = build_synth_clip(kPingSoundDanger, "ping_danger", buf, kRate);
    }

    // 1: Missing (?) — Rising questioning sonar bell chime (F#5 -> A5 -> D6 upward inflection).
    {
        std::vector<float> buf(static_cast<size_t>(0.54 * static_cast<double>(kRate)), 0.0f);
        add_tone(buf, 0.000, 0.20, 739.99, 880.00, 0.055, 0.004, 0.085, 0.70, 0.22, 0.08);
        add_tone(buf, 0.125, 0.40, 1108.73, 1244.51, 0.045, 0.004, 0.150, 0.85, 0.28, 0.12);
        add_tone(buf, 0.125, 0.28, 1760.00, 1864.66, 0.045, 0.005, 0.085, 0.20, 0.06, 0.00);
        synth_ping_clips_[1] = build_synth_clip(kPingSoundMissing, "ping_missing", buf, kRate);
    }

    // 2: Assistance (+) — Bright 3-note rising support beacon (C6 -> E6 -> G6 crystalline triad).
    {
        std::vector<float> buf(static_cast<size_t>(0.58 * static_cast<double>(kRate)), 0.0f);
        add_tone(buf, 0.000, 0.22, 1046.50, 1046.50, 0.001, 0.004, 0.090, 0.62, 0.18, 0.06);
        add_tone(buf, 0.075, 0.26, 1318.51, 1318.51, 0.001, 0.004, 0.110, 0.68, 0.20, 0.07);
        add_tone(buf, 0.150, 0.42, 1567.98, 1567.98, 0.001, 0.004, 0.165, 0.80, 0.22, 0.08);
        add_tone(buf, 0.150, 0.36, 523.25, 523.25, 0.001, 0.006, 0.150, 0.30, 0.10, 0.00);
        synth_ping_clips_[2] = build_synth_clip(kPingSoundAssistance, "ping_assist", buf, kRate);
    }

    // 3: Attack (X) — Assertive target-lock double-strike chime (crisp metallic lock + A5/E6 power sting).
    {
        std::vector<float> buf(static_cast<size_t>(0.48 * static_cast<double>(kRate)), 0.0f);
        add_tone(buf, 0.000, 0.05, 1680.00, 560.00, 0.018, 0.0015, 0.018, 0.55, 0.25, 0.12);
        add_tone(buf, 0.000, 0.14, 659.25, 659.25, 0.001, 0.0025, 0.060, 0.66, 0.28, 0.14);
        add_tone(buf, 0.000, 0.09, 220.00, 185.00, 0.025, 0.002, 0.032, 0.38, 0.12, 0.00);
        add_tone(buf, 0.105, 0.36, 880.00, 880.00, 0.001, 0.0025, 0.135, 0.84, 0.32, 0.16);
        add_tone(buf, 0.105, 0.28, 1318.51, 1318.51, 0.001, 0.003, 0.105, 0.42, 0.14, 0.06);
        add_tone(buf, 0.105, 0.16, 440.00, 440.00, 0.001, 0.002, 0.065, 0.36, 0.14, 0.00);
        synth_ping_clips_[3] = build_synth_clip(kPingSoundAttack, "ping_attack", buf, kRate);
    }
}

bool AudioMixer::init_from_directory(const std::string& sfx_dir, uint32_t output_sample_rate) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::u8path(sfx_dir);
    if (!fs::is_directory(dir, ec)) return false;

    std::vector<ants::assets::SoundClip> loaded;
    size_t count = 0;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        uint32_t id = 0;
        if (!parse_sound_index(entry.path().filename().string(), id)) continue;
        ants::assets::SoundClip clip;
        if (!parse_wav_file(entry.path(), id, clip)) continue;
        if (id >= loaded.size()) loaded.resize(static_cast<size_t>(id) + 1u);
        loaded[id] = std::move(clip);
        ++count;
    }
    if (count == 0) return false;

    std::lock_guard<std::mutex> lock(mixer_mutex_);
    for (auto& ch : channels_) {
        ch.active = false;
        ch.clip = nullptr;
    }
    owned_clips_ = std::move(loaded);
    archive_ = nullptr;
    output_sample_rate_ = output_sample_rate;
    limiter_env_ = 0.0f;
    sample_clock_ = 0;
    cant_go_last_sample_by_owner_.clear();
    storm_ = StormSynthState{};
    storm_.weather_gain_now = (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    return true;
}

const ants::assets::SoundClip* AudioMixer::lookup_clip(uint32_t sound_id) const noexcept {
    if (sound_id >= kPingSoundBase && sound_id < kPingSoundBase + synth_ping_clips_.size()) {
        const auto& clip = synth_ping_clips_[sound_id - kPingSoundBase];
        return clip.pcm_data.empty() ? nullptr : &clip;
    }
    if (!owned_clips_.empty()) {
        if (sound_id < owned_clips_.size() && !owned_clips_[sound_id].pcm_data.empty()) {
            return &owned_clips_[sound_id];
        }
        return nullptr;
    }
    if (archive_ && sound_id < archive_->sound_count()) {
        const auto& clip = archive_->get_sound(sound_id);
        return clip.pcm_data.empty() ? nullptr : &clip;
    }
    return nullptr;
}

bool AudioMixer::init_sdl_audio(uint16_t buffer_samples) {
    if (headless_mode_) return true;

#if defined(SDL_INIT_AUDIO)
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
        std::cerr << "[AudioMixer] SDL_InitSubSystem(AUDIO) failed: " << SDL_GetError() << "\n";
        return false;
    }

    SDL_AudioSpec desired{}, obtained{};
    desired.freq = static_cast<int>(output_sample_rate_);
    desired.format = AUDIO_S16SYS;
    desired.channels = 2;
    desired.samples = buffer_samples;
    desired.callback = sdl_audio_callback;
    desired.userdata = this;

    sdl_audio_device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, 0);
    if (sdl_audio_device_ == 0) {
        std::cerr << "[AudioMixer] SDL_OpenAudioDevice failed: " << SDL_GetError() << "\n";
        return false;
    }

    output_sample_rate_ = static_cast<uint32_t>(obtained.freq);
    SDL_PauseAudioDevice(sdl_audio_device_, 0); // Unpause audio
    return true;
#else
    return false;
#endif
}

void AudioMixer::shutdown_sdl_audio() {
    stop_music_preload();
#if defined(SDL_INIT_AUDIO)
    if (sdl_audio_device_ != 0) {
        SDL_CloseAudioDevice(sdl_audio_device_);
        sdl_audio_device_ = 0;
    }
#endif
}

int AudioMixer::allocate_channel(uint8_t priority) {
    // 1. Search for first inactive channel
    for (size_t i = 0; i < channels_.size(); ++i) {
        if (!channels_[i].active) return static_cast<int>(i);
    }

    // 2. All 32 channels busy: search for lowest priority channel
    int lowest_idx = -1;
    uint8_t min_prio = 255;
    double max_progress = 0.0;

    for (size_t i = 0; i < channels_.size(); ++i) {
        if (channels_[i].priority < min_prio) {
            min_prio = channels_[i].priority;
            lowest_idx = static_cast<int>(i);
            if (channels_[i].clip && !channels_[i].clip->pcm_data.empty()) {
                const size_t sc = clip_sample_count(*channels_[i].clip);
                if (sc > 0u) max_progress = channels_[i].cursor / static_cast<double>(sc);
            }
        } else if (channels_[i].priority == min_prio && channels_[i].clip && !channels_[i].clip->pcm_data.empty()) {
            const size_t sc = clip_sample_count(*channels_[i].clip);
            double prog = (sc > 0u) ? (channels_[i].cursor / static_cast<double>(sc)) : 1.0;
            if (prog > max_progress) {
                max_progress = prog;
                lowest_idx = static_cast<int>(i);
            }
        }
    }

    // Preempt if new priority is strictly greater or if tied and past 75% played
    if (lowest_idx >= 0 && (priority > min_prio || (priority == min_prio && max_progress >= 0.75))) {
        return lowest_idx;
    }

    return -1; // Drop sound
}

int AudioMixer::play_sfx(uint32_t sound_id, float volume, uint8_t priority, bool loop, uint32_t owner) {
    const ants::assets::SoundClip* clip_ptr = lookup_clip(sound_id);
    if (!clip_ptr) return -1;
    const auto& clip = *clip_ptr;

    std::lock_guard<std::mutex> lock(mixer_mutex_);
    int ch_idx = allocate_channel(priority);
    if (ch_idx < 0) return -1;

    MixerChannel& ch = channels_[static_cast<size_t>(ch_idx)];
    ch.active = true;
    ch.clip = &clip;
    ch.cursor = 0.0;
    ch.rate_step = static_cast<double>(clip.format.samples_per_sec) / static_cast<double>(output_sample_rate_);
    ch.event_gain = std::clamp(volume, 0.0f, 1.0f);
    ch.owner = owner;
    ch.priority = priority;
    ch.loop = loop;
    if (start_log_) start_log_->push_back({sound_id, owner, 0, 0, false, priority});
    ch.spatial = false;                                // a cue or a UI sound: plain volume 100 %, pan 0 (FUN_0102e883), only the Sound Volume option applies
    apply_law(ch);

    return ch_idx;
}

int AudioMixer::play_spatial(uint32_t sound_id, int32_t world_x, int32_t world_y, uint8_t priority, float volume, bool loop, uint32_t owner) {
    const ants::assets::SoundClip* clip_ptr = lookup_clip(sound_id);
    if (!clip_ptr) return -1;
    const auto& clip = *clip_ptr;

    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (sound_volume_ <= 0) return -1;                 // the option at 0 is -100 dB: nothing to hear, nothing to occupy a channel with

    int ch_idx = allocate_channel(priority);
    if (ch_idx < 0) return -1;

    MixerChannel& ch = channels_[static_cast<size_t>(ch_idx)];
    ch.active = true;
    ch.clip = &clip;
    ch.cursor = 0.0;
    ch.rate_step = static_cast<double>(clip.format.samples_per_sec) / static_cast<double>(output_sample_rate_);
    ch.event_gain = std::clamp(volume, 0.0f, 1.0f);
    ch.owner = owner;
    ch.priority = priority;
    ch.loop = loop;
    if (start_log_) start_log_->push_back({sound_id, owner, world_x, world_y, true, priority});
    ch.spatial = true;
    ch.world_x = world_x;
    ch.world_y = world_y;
    apply_law(ch);                                     // no culling: a sound on the far side of the map is faint (-10 dB at 1000 px), not gone

    return ch_idx;
}

void AudioMixer::stop_all() {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    for (auto& ch : channels_) {
        ch.active = false;
    }
    limiter_env_ = 0.0f;
    cant_go_last_sample_by_owner_.clear();
    storm_.thunder_active = false;
    storm_.thunder_amp = 0.0f;
}

void AudioMixer::stop_owner(uint32_t owner) {
    if (owner == 0) return;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    for (auto& ch : channels_) {
        if (ch.active && ch.owner == owner) ch.active = false;
    }
}

bool AudioMixer::is_channel_active(int channel_id) const {
    if (channel_id < 0 || channel_id >= static_cast<int>(AUDIO_MIXER_MAX_CHANNELS)) return false;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return channels_[static_cast<size_t>(channel_id)].active;
}

size_t AudioMixer::active_channel_count() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    size_t count = 0;
    for (const auto& ch : channels_) {
        if (ch.active) ++count;
    }
    return count;
}

void AudioMixer::set_listener_position(int32_t world_x, int32_t world_y) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (world_x == listener_x_ && world_y == listener_y_) return;
    listener_x_ = world_x;
    listener_y_ = world_y;

    // The playing positional sounds follow the moving view (FUN_0102f777 re-attenuates every playing sound)
    for (auto& ch : channels_) {
        if (ch.active && ch.spatial) apply_law(ch, false);       // (the sound goes on from where it is: its gains ramp to the new law)
    }
}

// ------------------------------------------------------------------------------------------------
// The sound law of the original
// ------------------------------------------------------------------------------------------------

int32_t AudioMixer::distance_percent(int32_t dx, int32_t dy) noexcept {
    const int32_t ax = dx < 0 ? -dx : dx;
    const int32_t ay = dy < 0 ? -dy : dy;
    const int32_t m = (ax <= ay) ? ay : ax;                       // 0x102e913: the larger of the two distances
    const int32_t pct = 100 - (m * 100) / AUDIO_LISTENER_RADIUS;   // imul 100, idiv radius: truncating
    return pct < 0 ? 0 : pct;                                     // (beyond the radius the binary hands DirectSound an invalid volume; no map is that large)
}

int32_t AudioMixer::pan_centibels(int32_t dx) noexcept {
    const int32_t steps = (dx * 100) / AUDIO_LISTENER_RADIUS;      // trunc(dx / 25)
    return (steps * 2500) / 100;                                  // imul 0x9c4, idiv 100: 25 per step, range +-2500
}

int32_t AudioMixer::attenuation_centibels(int32_t sound_volume, int32_t pct) noexcept {
    if (sound_volume <= 0) return -10000;                         // SetSoundVolume(0): the sounds are muted (0x102d80c)
    const int32_t sv = sound_volume > 100 ? 100 : sound_volume;
    const int32_t p = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
    return ((sv * p) / 100 - 100) * 25;                           // 0x102d813: imul, div 100, sub 100, imul 2500, idiv 100
}

float AudioMixer::gain_from_centibels(int32_t centibels) noexcept {
    if (centibels <= -10000) return 0.0f;
    if (centibels >= 0) return 1.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(centibels) / 2000.0));
}

// The gains of a channel: DirectSound SetVolume(att) on both channels, SetPan(pan): a positive pan attenuates the left channel by `pan`, a negative one the right channel.
void AudioMixer::apply_law(MixerChannel& ch, bool snap) const {
    int32_t pct = 100;
    int32_t pan = 0;
    if (ch.spatial) {
        const int32_t dx = ch.world_x - listener_x_;
        const int32_t dy = ch.world_y - listener_y_;
        pct = distance_percent(dx, dy);
        pan = pan_centibels(dx);
    }
    const float volume = gain_from_centibels(attenuation_centibels(sound_volume_, pct)) * ch.event_gain;
    const float left = pan > 0 ? gain_from_centibels(-pan) : 1.0f;
    const float right = pan < 0 ? gain_from_centibels(pan) : 1.0f;
    ch.vol_left = volume * left;
    ch.vol_right = volume * right;
    if (snap) {
        ch.mix_left = ch.vol_left;
        ch.mix_right = ch.vol_right;
    }
}

void AudioMixer::calculate_spatial_pan(int32_t world_x, int32_t world_y, float base_vol, float& out_vol_l, float& out_vol_r) const {
    MixerChannel probe;
    probe.spatial = true;
    probe.world_x = world_x;
    probe.world_y = world_y;
    probe.event_gain = base_vol;
    apply_law(probe);
    out_vol_l = probe.vol_left;
    out_vol_r = probe.vol_right;
}

void AudioMixer::set_sound_volume(int32_t sound_volume) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    sound_volume_ = std::clamp<int32_t>(sound_volume, 0, 100);
    for (auto& ch : channels_) {
        if (ch.active) apply_law(ch);
    }
}

bool AudioMixer::any_ambience_active_locked() const noexcept {
    if (storm_.enabled || storm_.gain_now > 1e-5f || storm_.thunder_active ||
        storm_.snow_enabled || storm_.snow_gain_now > 1e-5f ||
        storm_.nature.target_mode != NatureAmbience::None) {
        return true;
    }
    for (float g : storm_.nature.mode_gain) {
        if (g > 1e-6f) return true;
    }
    return false;
}

void AudioMixer::set_weather_volume(int32_t volume) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    weather_volume_ = std::clamp<int32_t>(volume, 0, 100);
    if (!any_ambience_active_locked()) {
        storm_.weather_gain_now = (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    }
}

int32_t AudioMixer::weather_volume() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return weather_volume_;
}

void AudioMixer::set_output_gain(float gain) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    output_gain_target_ = std::clamp(gain, 0.0f, 1.0f);
}

float AudioMixer::output_gain() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return output_gain_target_;
}

void AudioMixer::set_cant_go_volume(int32_t volume) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    cant_go_volume_ = std::clamp<int32_t>(volume, 0, 100);
}

int32_t AudioMixer::cant_go_volume() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return cant_go_volume_;
}

uint64_t AudioMixer::sample_clock() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return sample_clock_;
}

void AudioMixer::set_sfx_volume(float volume) {
    set_sound_volume(static_cast<int32_t>(std::clamp(volume, 0.0f, 1.0f) * 100.0f + 0.5f));
}

bool AudioMixer::channel_volumes(int channel_id, float& left, float& right) const {
    if (channel_id < 0 || channel_id >= static_cast<int>(AUDIO_MIXER_MAX_CHANNELS)) return false;
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const MixerChannel& ch = channels_[static_cast<size_t>(channel_id)];
    if (!ch.active) return false;
    left = ch.vol_left;
    right = ch.vol_right;
    return true;
}

void AudioMixer::ingest_simulation_events(const std::vector<ants::sim::AudioEvent>& events, uint8_t local_player_id) {
    for (const auto& ev : events) {
        // Filter targeted audio events (e.g. thief base siren targeted to victim)
        if (ev.target_player != 255 && ev.target_player != local_player_id) {
            continue;
        }
        if (ev.stop) {                                   // the owner's clip was replaced or the owner is gone: what it started is cut
            stop_owner(ev.owner);
            continue;
        }

        float event_gain = 1.0f;
        if (ev.sound_id == ants::sim::SoundID::CantGo) {
            std::lock_guard<std::mutex> lock(mixer_mutex_);
            if (cant_go_volume_ <= 0) {
                continue;                                // 0 mutes all simulation ant can't-go cues without allocating a channel
            }
            const uint64_t window_frames = (static_cast<uint64_t>(output_sample_rate_) * AUDIO_CANT_GO_REPEAT_WINDOW_MS) / 1000ull;
            const auto it = cant_go_last_sample_by_owner_.find(ev.owner);
            const bool is_repeat = it != cant_go_last_sample_by_owner_.end() &&
                                   sample_clock_ >= it->second &&
                                   (sample_clock_ - it->second) < window_frames;
            if (it != cant_go_last_sample_by_owner_.end()) {
                it->second = sample_clock_;
            } else {
                if (cant_go_last_sample_by_owner_.size() >= 256u) {
                    for (auto prune = cant_go_last_sample_by_owner_.begin(); prune != cant_go_last_sample_by_owner_.end();) {
                        if (sample_clock_ < prune->second || (sample_clock_ - prune->second) >= window_frames) {
                            prune = cant_go_last_sample_by_owner_.erase(prune);
                        } else {
                            ++prune;
                        }
                    }
                    if (cant_go_last_sample_by_owner_.size() >= 256u) {
                        cant_go_last_sample_by_owner_.clear();
                    }
                }
                cant_go_last_sample_by_owner_.emplace(ev.owner, sample_clock_);
            }
            if (is_repeat) {
                event_gain = static_cast<float>(cant_go_volume_) / 100.0f;
            }
        }

        // Check if sound is non-spatial, broadcast, or player score notification
        if ((ev.world_x == 0 && ev.world_y == 0) ||
            ev.sound_id == ants::sim::SoundID::BaseScoreUp ||
            ev.sound_id == ants::sim::SoundID::BaseScoreDn) {
            play_sfx(ev.sound_id, event_gain, ev.priority, false, ev.owner);
        } else {
            play_spatial(ev.sound_id, ev.world_x, ev.world_y, ev.priority, event_gain, false, ev.owner);
        }
    }
}

void AudioMixer::stop_music_preload() noexcept {
#if !defined(__EMSCRIPTEN__)
    preload_cancel_.store(true, std::memory_order_relaxed);
    if (preload_thread_.joinable()) {
        preload_thread_.join();
    }
#endif
}

std::shared_ptr<const std::vector<uint8_t>> AudioMixer::load_music_bytes(const std::string& filepath, std::string* resolved_path) {
    {
        std::lock_guard<std::mutex> lock(music_cache_mutex_);
        const auto it = music_cache_.find(filepath);
        if (it != music_cache_.end()) {
            if (resolved_path) *resolved_path = filepath;
            return it->second;
        }
    }

    std::string candidate = filepath;
    std::ifstream f(candidate, std::ios::binary | std::ios::ate);
    if (!f.is_open()) {
        const std::string base = std::filesystem::path(filepath).filename().string();
        const std::array<std::string, 4> fallbacks = {
            std::string("assets/audio/music/") + base,
            std::string("Original-Ants/") + base,
            std::string("Original-Ants/") + filepath,
            std::string("../") + filepath
        };
        for (const std::string& fb : fallbacks) {
            f.open(fb, std::ios::binary | std::ios::ate);
            if (f.is_open()) {
                candidate = fb;
                break;
            }
        }
    }

    if (!f.is_open()) {
        return nullptr;
    }

    const std::streampos end_pos = f.tellg();
    if (end_pos < std::streampos{0}) {
        return nullptr;
    }
    const std::streamsize size = static_cast<std::streamsize>(end_pos);
    f.seekg(0, std::ios::beg);
    auto bytes = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(size));
    if (size > 0 && !f.read(reinterpret_cast<char*>(bytes->data()), size)) {
        return nullptr;
    }
    f.close();
    if (resolved_path) *resolved_path = candidate;

    std::shared_ptr<const std::vector<uint8_t>> result = std::move(bytes);
    if (!result->empty()) {
        std::lock_guard<std::mutex> lock(music_cache_mutex_);
        auto [it, inserted] = music_cache_.emplace(filepath, result);
        (void)inserted;
        if (candidate != filepath) {
            music_cache_.emplace(candidate, it->second);
        }
        return it->second;
    }
    return result;
}

void AudioMixer::preload_music_async(std::vector<std::string> filepaths) {
#if defined(__EMSCRIPTEN__)
    (void)filepaths;
    return;
#else
    if (headless_mode_ || filepaths.empty()) return;
    stop_music_preload();
    preload_cancel_.store(false, std::memory_order_relaxed);
    preload_thread_ = std::thread([this, paths = std::move(filepaths)]() {
        for (const std::string& path : paths) {
            if (preload_cancel_.load(std::memory_order_relaxed)) break;
            if (path.empty()) continue;
            (void)load_music_bytes(path);
        }
    });
#endif
}

bool AudioMixer::play_music(const std::string& filepath, bool loop) {
    std::string resolved = filepath;
    std::shared_ptr<const std::vector<uint8_t>> bytes = load_music_bytes(filepath, &resolved);

    if (!bytes) {
        if (headless_mode_) {
            auto next = std::make_unique<MusicStream>();
            next->is_playing = true;
            next->loop = loop;
            next->filepath = filepath;

            std::unique_ptr<MusicStream> old;
            {
                std::lock_guard<std::mutex> lock(mixer_mutex_);
                if (music_stream_) {
                    next->volume = music_stream_->volume;
                }
                old = std::move(music_stream_);
                music_stream_ = std::move(next);
            }
            return true;
        }

        auto stopped = std::make_unique<MusicStream>();
        std::unique_ptr<MusicStream> old;
        {
            std::lock_guard<std::mutex> lock(mixer_mutex_);
            if (music_stream_) {
                stopped->volume = music_stream_->volume;
                stopped->filepath = music_stream_->filepath;
            }
            old = std::move(music_stream_);
            music_stream_ = std::move(stopped);
        }
        std::cerr << "[AudioMixer] Failed to open music file: " << filepath << "\n";
        return false;
    }

    auto next = std::make_unique<MusicStream>();
    next->file_data = std::move(bytes);
    if (!drmp3_init_memory(&next->decoder,
                           next->file_data->data(),
                           next->file_data->size(),
                           nullptr)) {
        auto stopped = std::make_unique<MusicStream>();
        std::unique_ptr<MusicStream> old;
        {
            std::lock_guard<std::mutex> lock(mixer_mutex_);
            if (music_stream_) {
                stopped->volume = music_stream_->volume;
                stopped->filepath = music_stream_->filepath;
            }
            old = std::move(music_stream_);
            music_stream_ = std::move(stopped);
        }
        std::cerr << "[AudioMixer] Failed to decode MP3 header: " << resolved << "\n";
        return false;
    }

    next->is_open = true;
    next->is_playing = true;
    next->is_paused = false;
    next->loop = loop;
    next->fade_volume = 1.0f;
    next->is_fading = false;
    next->filepath = filepath;

    std::unique_ptr<MusicStream> old;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        if (music_stream_) {
            next->volume = music_stream_->volume;
        }
        old = std::move(music_stream_);
        music_stream_ = std::move(next);
    }
    return true;
}

void AudioMixer::stop_music() {
    auto stopped = std::make_unique<MusicStream>();
    std::unique_ptr<MusicStream> old;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        if (music_stream_) {
            stopped->volume = music_stream_->volume;
            stopped->filepath = music_stream_->filepath;
        }
        old = std::move(music_stream_);
        music_stream_ = std::move(stopped);
    }
}

void AudioMixer::pause_music() {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (music_stream_ && music_stream_->is_playing) {
        music_stream_->is_paused = true;
    }
}

void AudioMixer::resume_music() {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (music_stream_ && music_stream_->is_playing) {
        music_stream_->is_paused = false;
    }
}

void AudioMixer::set_music_volume(float volume) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (music_stream_) {
        music_stream_->volume = std::clamp(volume, 0.0f, 1.0f);
    }
}

float AudioMixer::get_music_volume() const noexcept {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_stream_ ? music_stream_->volume : 0.8f;
}

std::string AudioMixer::music_filepath() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_stream_ ? music_stream_->filepath : std::string();
}

bool AudioMixer::music_loops() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    return music_stream_ && music_stream_->loop;
}

bool AudioMixer::is_music_playing() const {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (!music_stream_) return false;
    return music_stream_->is_playing && !music_stream_->is_paused;
}

void AudioMixer::fade_out_music(float duration_sec) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (!music_stream_ || !music_stream_->is_playing) return;
    if (duration_sec <= 0.001f) {
        music_stream_->fade_volume = 0.0f;
        music_stream_->is_playing = false;
        music_stream_->is_fading = false;
    } else {
        music_stream_->is_fading = true;
        music_stream_->fade_duration = duration_sec;
        music_stream_->fade_timer = duration_sec;
    }
}

void AudioMixer::update_music(float dt) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (!music_stream_) return;

    if (music_stream_->is_playing && music_stream_->is_fading) {
        music_stream_->fade_timer -= dt;
        if (music_stream_->fade_timer <= 0.0f) {
            music_stream_->fade_volume = 0.0f;
            music_stream_->is_playing = false;
            music_stream_->is_fading = false;
        } else if (music_stream_->fade_duration > 0.0001f) {
            music_stream_->fade_volume = std::clamp(music_stream_->fade_timer / music_stream_->fade_duration, 0.0f, 1.0f);
        }
    }
}

void AudioMixer::set_storm_ambience(bool enabled) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (enabled && !any_ambience_active_locked()) {
        storm_.weather_gain_now = (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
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
        storm_.weather_gain_now = (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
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
    const NatureAmbience sanitized = (raw <= static_cast<uint8_t>(NatureAmbience::Overcast)) ? mode : NatureAmbience::None;
    if (sanitized != NatureAmbience::None && !any_ambience_active_locked()) {
        storm_.weather_gain_now = (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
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
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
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

void AudioMixer::mix_samples_i16(int16_t* out_stereo, size_t num_frames) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    sample_clock_ += static_cast<uint64_t>(num_frames);
    std::memset(out_stereo, 0, num_frames * 2 * sizeof(int16_t));

    // Decode music frames if music is playing
    std::vector<float> music_buf_storage;
    float* music_buf = nullptr;
    float stack_music_buf[2048 * 2];
    bool has_music = false;
    float music_gain = 0.0f;

    if (music_stream_ && music_stream_->is_open && music_stream_->is_playing && !music_stream_->is_paused) {
        music_gain = master_volume_ * music_stream_->volume * music_stream_->fade_volume;
        uint32_t mp3_channels = music_stream_->decoder.channels;
        if (mp3_channels == 1 || mp3_channels == 2) {
            if (num_frames * mp3_channels <= sizeof(stack_music_buf) / sizeof(float)) {
                music_buf = stack_music_buf;
            } else {
                music_buf_storage.resize(num_frames * mp3_channels);
                music_buf = music_buf_storage.data();
            }

            size_t total_read = 0;
            while (total_read < num_frames) {
                drmp3_uint64 need = static_cast<drmp3_uint64>(num_frames - total_read);
                drmp3_uint64 read = drmp3_read_pcm_frames_f32(&music_stream_->decoder, need, music_buf + total_read * mp3_channels);
                if (read == 0) {
                    if (music_stream_->loop) {
                        drmp3_seek_to_pcm_frame(&music_stream_->decoder, 0);
                        read = drmp3_read_pcm_frames_f32(&music_stream_->decoder, need, music_buf + total_read * mp3_channels);
                        if (read == 0) {
                            break;
                        }
                    } else {
                        music_stream_->is_playing = false;
                        break;
                    }
                }
                total_read += static_cast<size_t>(read);
            }
            if (total_read < num_frames) {
                std::memset(music_buf + total_read * mp3_channels, 0, (num_frames - total_read) * mp3_channels * sizeof(float));
            }
            has_music = (music_gain > 0.0001f);
        }
    }

    if (master_volume_ <= 0.0001f) {
        output_gain_now_ = output_gain_target_;                // (a silent block: the ramp of the menu's gain is where it was heading, not where it was before the silence)
        limiter_env_ = 0.0f;
        return;
    }
    const float ramp_step = 1000.0f / (AUDIO_GAIN_RAMP_MS * static_cast<float>(output_sample_rate_));      // the change of one output frame
    const float sfx_gain = master_volume_;                 // the Sound Volume option is inside every channel's gain (apply_law)

    // Stereo-linked bus peak limiter + soft-knee safety catcher (keeps normal <= 0.85 mixes linear 1:1 while preventing multi-voice digital clipping)
    constexpr float kLimitThreshold = 0.85f;
    constexpr float kSoftKneeStart = 0.88f;
    constexpr float kSoftKneeHeadroom = 0.11f;
    const double sr = std::max<double>(1.0, static_cast<double>(output_sample_rate_));
    const float atk_coeff = static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * sr)));
    const float rel_coeff = static_cast<float>(1.0 - std::exp(-1.0 / (0.120 * sr)));
    const bool rain_running = storm_.enabled || storm_.gain_now > 1e-5f || storm_.thunder_active;
    const bool snow_running = storm_.snow_enabled || storm_.snow_gain_now > 1e-5f;
    bool nature_running = (storm_.nature.target_mode != NatureAmbience::None);
    for (float g : storm_.nature.mode_gain) {
        if (g > 1e-6f) {
            nature_running = true;
            break;
        }
    }
    const bool weather_running = rain_running || snow_running || nature_running;
    const float storm_fade_step = 1.0f / std::max(1.0f, 0.60f * static_cast<float>(sr));
    const float weather_target = (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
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
    const float storm_dt = 1.0f / static_cast<float>(sr);
    const float snow_two_pi_dt = 6.2831853f * storm_dt;
    const float drop_r = static_cast<float>(std::exp(-3.14159265 * 420.0 / sr));
    const float drop_c1 = 2.0f * drop_r * static_cast<float>(std::cos(6.2831853 * 2400.0 / sr));
    const float drop_c2 = -(drop_r * drop_r);
    const auto storm_white = [](uint32_t& s) noexcept -> float {
        uint32_t x = s;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        s = (x != 0u) ? x : 0x6D2B79F5u;
        return static_cast<float>(static_cast<int32_t>(s)) * (1.0f / 2147483648.0f);
    };
    const auto wrap_phase = [](float& p) noexcept {
        if (p >= kTwoPi) {
            p -= kTwoPi * std::floor(p * kInvTwoPi);
        }
    };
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
    const auto soft_catch = [](float x) noexcept -> float {
        const float ax = std::fabs(x);
        if (ax <= kSoftKneeStart) return x;
        const float shaped = kSoftKneeStart + kSoftKneeHeadroom * std::tanh((ax - kSoftKneeStart) / kSoftKneeHeadroom);
        return std::copysign(shaped, x);
    };

    for (size_t f = 0; f < num_frames; ++f) {
        float mix_l = 0.0f;
        float mix_r = 0.0f;

        if (sfx_gain > 0.0001f) {
            for (auto& ch : channels_) {
                if (!ch.active || !ch.clip || ch.clip->pcm_data.empty()) continue;

                const auto& data = ch.clip->pcm_data;
                const bool is_16bit = (ch.clip->format.bits_per_sample == 16);
                const size_t total_samples = is_16bit ? (data.size() / 2u) : data.size();
                size_t idx0 = static_cast<size_t>(ch.cursor);
                double frac = ch.cursor - static_cast<double>(idx0);

                if (idx0 < total_samples) {
                    float s0 = 0.0f;
                    float s1 = 0.0f;
                    if (is_16bit) {
                        const size_t idx1 = (idx0 + 1u < total_samples) ? (idx0 + 1u) : idx0;
                        const int16_t v0 = static_cast<int16_t>(
                            static_cast<uint16_t>(data[idx0 * 2u]) |
                            (static_cast<uint16_t>(data[idx0 * 2u + 1u]) << 8u));
                        const int16_t v1 = static_cast<int16_t>(
                            static_cast<uint16_t>(data[idx1 * 2u]) |
                            (static_cast<uint16_t>(data[idx1 * 2u + 1u]) << 8u));
                        s0 = static_cast<float>(v0) / 32768.0f;
                        s1 = static_cast<float>(v1) / 32768.0f;
                    } else {
                        uint8_t b0 = data[idx0];
                        uint8_t b1 = (idx0 + 1u < total_samples) ? data[idx0 + 1u] : b0;
                        // 8-bit unsigned PCM to normalized float [-1.0f, 1.0f]
                        s0 = (static_cast<float>(b0) - 128.0f) / 128.0f;
                        s1 = (static_cast<float>(b1) - 128.0f) / 128.0f;
                    }
                    float sample = static_cast<float>((1.0 - frac) * static_cast<double>(s0) + frac * static_cast<double>(s1));

                    ch.mix_left += std::clamp(ch.vol_left - ch.mix_left, -ramp_step, ramp_step);
                    ch.mix_right += std::clamp(ch.vol_right - ch.mix_right, -ramp_step, ramp_step);
                    mix_l += sample * ch.mix_left;
                    mix_r += sample * ch.mix_right;

                    ch.cursor += ch.rate_step;
                    if (ch.cursor >= static_cast<double>(total_samples)) {
                        if (ch.loop) {
                            ch.cursor -= static_cast<double>(total_samples);
                        } else {
                            ch.active = false;
                        }
                    }
                } else {
                    ch.active = false;
                }
            }
            if (weather_running) {
                storm_.weather_gain_now += std::clamp(weather_target - storm_.weather_gain_now, -ramp_step, ramp_step);
                float sl = 0.0f;
                float sr_out = 0.0f;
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

                        const float gust_l = 0.94f + 0.10f * std::sin(storm_.gust_phase);
                        const float gust_r = 0.94f + 0.10f * std::cos(storm_.gust_phase * 0.77f + 1.1f);
                        sl += (storm_.lp_l * 0.22f + d_l * 0.06f) * gust_l * storm_.gain_now;
                        sr_out += (storm_.lp_r * 0.22f + d_r * 0.06f) * gust_r * storm_.gain_now;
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
                                const float roll = 0.52f + 0.48f * (0.5f + 0.5f * std::sin(tt * 4.8f + storm_.thunder_phase) * std::cos(tt * 2.1f));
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

                        // Decorrelated stereo pink noise bed (gentle winter breeze, zero harsh white static)
                        storm_.snow_pink_l[0] = 0.99765f * storm_.snow_pink_l[0] + swl * 0.0990460f;
                        storm_.snow_pink_l[1] = 0.96300f * storm_.snow_pink_l[1] + swl * 0.2965164f;
                        storm_.snow_pink_l[2] = 0.57000f * storm_.snow_pink_l[2] + swl * 1.0526913f;
                        const float spl = (storm_.snow_pink_l[0] + storm_.snow_pink_l[1] + storm_.snow_pink_l[2] + swl * 0.1848f) * 0.14f;

                        storm_.snow_pink_r[0] = 0.99765f * storm_.snow_pink_r[0] + swr * 0.0990460f;
                        storm_.snow_pink_r[1] = 0.96300f * storm_.snow_pink_r[1] + swr * 0.2965164f;
                        storm_.snow_pink_r[2] = 0.57000f * storm_.snow_pink_r[2] + swr * 1.0526913f;
                        const float spr = (storm_.snow_pink_r[0] + storm_.snow_pink_r[1] + storm_.snow_pink_r[2] + swr * 0.1848f) * 0.14f;

                        // Airy cold-wind body (180..920 Hz two-pole bandpass)
                        storm_.snow_hp_l += snow_hp_a * (spl - storm_.snow_hp_l);
                        const float sbl = spl - storm_.snow_hp_l;
                        storm_.snow_lp1_l += snow_lp_a * (sbl - storm_.snow_lp1_l);
                        storm_.snow_lp2_l += snow_lp_a * (storm_.snow_lp1_l - storm_.snow_lp2_l);

                        storm_.snow_hp_r += snow_hp_a * (spr - storm_.snow_hp_r);
                        const float sbr = spr - storm_.snow_hp_r;
                        storm_.snow_lp1_r += snow_lp_a * (sbr - storm_.snow_lp1_r);
                        storm_.snow_lp2_r += snow_lp_a * (storm_.snow_lp1_r - storm_.snow_lp2_r);

                        // Slow stereo gust swell + gentle sweeping SVF wind whistle (Q ~ 4.5, breathy & soft)
                        const float gust_l = 0.74f + 0.20f * std::sin(storm_.snow_gust_phase_a) + 0.10f * std::cos(storm_.snow_gust_phase_b);
                        const float gust_r = 0.74f + 0.20f * std::cos(storm_.snow_gust_phase_a * 0.85f + 1.2f) + 0.10f * std::sin(storm_.snow_gust_phase_b * 1.15f);
                        const float fc_l = 410.0f + 115.0f * std::sin(storm_.snow_whistle_phase) + 55.0f * std::sin(storm_.snow_gust_phase_a);
                        const float fc_r = 465.0f + 115.0f * std::cos(storm_.snow_whistle_phase * 0.87f + 0.9f) + 55.0f * std::cos(storm_.snow_gust_phase_b);
                        const float svf_f_l = std::clamp(fc_l * snow_two_pi_dt, 0.002f, 0.45f);
                        const float svf_f_r = std::clamp(fc_r * snow_two_pi_dt, 0.002f, 0.45f);
                        constexpr float kSnowSvfDamp = 0.22f;

                        storm_.snow_svf_lp_l += svf_f_l * storm_.snow_svf_bp_l;
                        const float svf_hp_l = sbl - storm_.snow_svf_lp_l - kSnowSvfDamp * storm_.snow_svf_bp_l;
                        storm_.snow_svf_bp_l += svf_f_l * svf_hp_l;

                        storm_.snow_svf_lp_r += svf_f_r * storm_.snow_svf_bp_r;
                        const float svf_hp_r = sbr - storm_.snow_svf_lp_r - kSnowSvfDamp * storm_.snow_svf_bp_r;
                        storm_.snow_svf_bp_r += svf_f_r * svf_hp_r;

                        // Subtle crisp cold-air snow shimmer (2.4..5.2 kHz soft filtered whisper)
                        storm_.snow_air_hp_l += snow_air_hp_a * (spl - storm_.snow_air_hp_l);
                        storm_.snow_air_lp_l += snow_air_lp_a * ((spl - storm_.snow_air_hp_l) - storm_.snow_air_lp_l);
                        storm_.snow_air_hp_r += snow_air_hp_a * (spr - storm_.snow_air_hp_r);
                        storm_.snow_air_lp_r += snow_air_lp_a * ((spr - storm_.snow_air_hp_r) - storm_.snow_air_lp_r);

                        const float whistle_l = 0.055f + 0.035f * std::max(0.0f, gust_l - 0.65f);
                        const float whistle_r = 0.055f + 0.035f * std::max(0.0f, gust_r - 0.65f);
                        sl += (storm_.snow_lp2_l * 0.24f + storm_.snow_svf_bp_l * whistle_l + storm_.snow_air_lp_l * 0.055f) * gust_l * storm_.snow_gain_now;
                        sr_out += (storm_.snow_lp2_r * 0.24f + storm_.snow_svf_bp_r * whistle_r + storm_.snow_air_lp_r * 0.055f) * gust_r * storm_.snow_gain_now;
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

                        // 1. Decorrelated 3-band stereo backyard breeze / foliage air bed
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
                        const float calm_frac = std::clamp((g_overcast + g_night) / std::max(g_total, 1e-4f), 0.0f, 1.0f);
                        const float gust_depth = 1.0f - 0.55f * calm_frac;
                        const float gust_base = 0.78f + 0.08f * calm_frac;
                        const float nat_gust_l = gust_base + gust_depth * (0.16f * std::sin(nat.gust_phase_a) + 0.08f * std::cos(nat.gust_phase_b));
                        const float nat_gust_r = gust_base + gust_depth * (0.16f * std::cos(nat.gust_phase_a * 0.83f + 1.3f) + 0.08f * std::sin(nat.gust_phase_b * 1.11f + 0.5f));

                        sl += (nat.lp520_l * b1_w + nat.lp1900_l * b2_w + nat.lp3800_l * b3_w) * nat_gust_l;
                        sr_out += (nat.lp520_r * b1_w + nat.lp1900_r * b2_w + nat.lp3800_r * b3_w) * nat_gust_r;

                        // 2. Organic distant songbirds (Day chirps/trills, Sunset mellow calls, Twilight soft chirp, Overcast muted morning birdsong)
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
                                                // Day: cheerful distant songbirds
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
                                                // Sunset: mellow winding-down birds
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
                                                // Twilight: occasional soft dusk bird chirp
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
                                                // Overcast: soft muted distant morning birdsong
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
                                        const float sin_u = std::sin(kPi * u);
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
                                        freq *= (1.0f + bv.vibrato_depth * std::sin(bv.vib_phase) * sin_u);
                                        if (freq < nyquist_safe_hz) {
                                            bv.phase += kTwoPi * freq * storm_dt;
                                            wrap_phase(bv.phase);
                                            const float env = sin_u * sin_u * (1.25f - 0.35f * u);
                                            const float h2 = (bv.mood == 0u) ? 0.12f : ((bv.mood == 1u) ? 0.07f : 0.04f);
                                            const float harmonic = (freq * 2.0f < nyquist_safe_hz) ? (h2 * std::sin(bv.phase * 2.0f)) : 0.0f;
                                            raw = (std::sin(bv.phase) + harmonic) * env * bv.amp;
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

                        // 3. Rhythmic stereo nocturnal crickets (clean pulse-train AM ~4.1..4.5 kHz, staggered L/R)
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
                                        const float pu = in_pulse / spec.pulse_on;
                                        const float pe = std::sin(kPi * pu);
                                        const float bu = cv.cycle_t / burst_dur;
                                        const float burst_env = 0.75f + 0.25f * std::sin(kPi * bu);
                                        const float freq = spec.base_hz + 22.0f * std::sin(cv.drift_phase);
                                        const float amp_mod = 0.85f + 0.15f * std::sin(cv.drift_phase * 0.73f + 0.9f);
                                        cv.carrier_phase += kTwoPi * freq * storm_dt;
                                        wrap_phase(cv.carrier_phase);
                                        const float cs = std::sin(cv.carrier_phase) * (pe * pe) * burst_env * amp_mod * spec.gain * cricket_mix;
                                        sl += cs * spec.pan_l;
                                        sr_out += cs * spec.pan_r;
                                    }
                                }
                            }
                        }

                        // 4. Subtle warm golden-hour evening cicada shimmer (Sunset & faint dusk blend in Twilight)
                        const float cicada_mix = std::clamp(g_sunset + 0.22f * g_twilight, 0.0f, 1.0f);
                        if (cicada_mix > 1e-5f && 3890.0f < nyquist_safe_hz) {
                            nat.cicada_phase_l1 += kTwoPi * 3380.0f * storm_dt;
                            nat.cicada_phase_l2 += kTwoPi * 3720.0f * storm_dt;
                            nat.cicada_phase_r1 += kTwoPi * 3510.0f * storm_dt;
                            nat.cicada_phase_r2 += kTwoPi * 3890.0f * storm_dt;
                            nat.cicada_flutter_l += kTwoPi * 18.5f * storm_dt;
                            nat.cicada_flutter_r += kTwoPi * 21.3f * storm_dt;
                            nat.cicada_swell_l += kTwoPi * 0.19f * storm_dt;
                            nat.cicada_swell_r += kTwoPi * 0.14f * storm_dt;
                            wrap_phase(nat.cicada_phase_l1);
                            wrap_phase(nat.cicada_phase_l2);
                            wrap_phase(nat.cicada_phase_r1);
                            wrap_phase(nat.cicada_phase_r2);
                            wrap_phase(nat.cicada_flutter_l);
                            wrap_phase(nat.cicada_flutter_r);
                            wrap_phase(nat.cicada_swell_l);
                            wrap_phase(nat.cicada_swell_r);

                            const float fl_l = 0.78f + 0.22f * std::sin(nat.cicada_flutter_l);
                            const float fl_r = 0.78f + 0.22f * std::sin(nat.cicada_flutter_r);
                            const float sw_l = 0.45f + 0.55f * (0.5f + 0.5f * std::sin(nat.cicada_swell_l));
                            const float sw_r = 0.45f + 0.55f * (0.5f + 0.5f * std::cos(nat.cicada_swell_r));
                            const float c_l = (0.58f * std::sin(nat.cicada_phase_l1) + 0.42f * std::sin(nat.cicada_phase_l2)) * fl_l * sw_l;
                            const float c_r = (0.58f * std::sin(nat.cicada_phase_r1) + 0.42f * std::sin(nat.cicada_phase_r2)) * fl_r * sw_r;
                            sl += c_l * (0.0068f * cicada_mix);
                            sr_out += c_r * (0.0068f * cicada_mix);
                        }

                        // 5. Occasional gentle distant low owl hoot (~370 Hz -> 310 Hz two-note hoot every ~14-22 s, Night only)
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
                                    const float su = std::sin(kPi * u);
                                    owl_freq = 372.0f - 14.0f * u + 8.0f * su;
                                    owl_env = su * su * 0.72f;
                                } else if (nat.owl_time < 0.42f) {
                                    owl_env = 0.0f;
                                } else if (nat.owl_time < 1.12f) {
                                    const float u = (nat.owl_time - 0.42f) / 0.70f;
                                    const float sm = u * u * (3.0f - 2.0f * u);
                                    const float su = std::sin(kPi * u);
                                    nat.owl_vib_phase += kTwoPi * 4.6f * storm_dt;
                                    wrap_phase(nat.owl_vib_phase);
                                    owl_freq = 344.0f - 36.0f * sm + 2.2f * std::sin(nat.owl_vib_phase);
                                    owl_env = su * su * (1.22f - 0.34f * u);
                                } else {
                                    nat.owl_active = false;
                                }
                                if (owl_env > 1e-6f && owl_freq < nyquist_safe_hz) {
                                    nat.owl_phase += kTwoPi * owl_freq * storm_dt;
                                    wrap_phase(nat.owl_phase);
                                    const float owl_s = (0.95f * std::sin(nat.owl_phase) + 0.05f * std::sin(nat.owl_phase * 2.0f)) * owl_env * 0.032f * g_night;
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
                    mix_l += sl * storm_.weather_gain_now;
                    mix_r += sr_out * storm_.weather_gain_now;
                }
            }
            mix_l *= sfx_gain;
            mix_r *= sfx_gain;
        }

        if (has_music && music_buf) {
            if (music_stream_->decoder.channels == 2) {
                mix_l += music_buf[f * 2 + 0] * music_gain;
                mix_r += music_buf[f * 2 + 1] * music_gain;
            } else {
                mix_l += music_buf[f] * music_gain;
                mix_r += music_buf[f] * music_gain;
            }
        }

        const float peak = std::max(std::fabs(mix_l), std::fabs(mix_r));
        const float env_coeff = (peak > limiter_env_) ? atk_coeff : rel_coeff;
        limiter_env_ += env_coeff * (peak - limiter_env_);
        const float bus_gain = (limiter_env_ > kLimitThreshold) ? (kLimitThreshold / limiter_env_) : 1.0f;
        mix_l = soft_catch(mix_l * bus_gain);
        mix_r = soft_catch(mix_r * bus_gain);

        output_gain_now_ += std::clamp(output_gain_target_ - output_gain_now_, -ramp_step, ramp_step);      // (the settings menu's Master volume and Mute)
        mix_l *= output_gain_now_;
        mix_r *= output_gain_now_;

        mix_l = std::clamp(mix_l, -1.0f, 1.0f);
        mix_r = std::clamp(mix_r, -1.0f, 1.0f);

        out_stereo[f * 2 + 0] = static_cast<int16_t>(mix_l * 32767.0f);
        out_stereo[f * 2 + 1] = static_cast<int16_t>(mix_r * 32767.0f);
    }
}


std::vector<int16_t> AudioMixer::render_frames(size_t num_frames) {
    std::vector<int16_t> buffer(num_frames * 2, 0);
    mix_samples_i16(buffer.data(), num_frames);
    return buffer;
}

} // namespace ants::app
