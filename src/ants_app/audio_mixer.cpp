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

#include "audio_mixer_internal.hpp"
#include "ants_app/attack_alerts.hpp"
#include "ants_app/tactical_ping.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace ants::app {

namespace {

size_t clip_sample_count(const ants::assets::SoundClip& clip) noexcept {
    return (clip.format.bits_per_sample == 16u) ? (clip.pcm_data.size() / 2u) : clip.pcm_data.size();
}

std::string derive_v1_overlay_sfx_dir(const std::string& sfx_dir) {
    std::string norm = sfx_dir;
    for (char& c : norm) {
        if (c == '\\') c = '/';
    }
    while (norm.size() > 1u && norm.back() == '/') norm.pop_back();
    const std::string suffix = "assets/audio/sfx";
    if (norm.size() >= suffix.size() &&
        norm.compare(norm.size() - suffix.size(), suffix.size(), suffix) == 0) {
        return norm.substr(0u, norm.size() - suffix.size()) + "assets/audio_v1/sfx";
    }
    return {};
}

}  // namespace

// SDL3 asks for `additional_amount` more bytes of the stream (S16 stereo): mix that much and put it.
static void SDLCALL sdl_audio_callback(void* userdata, SDL_AudioStream* stream, int additional_amount, int /*total_amount*/) {
    auto* mixer = static_cast<AudioMixer*>(userdata);
    if (!mixer || additional_amount <= 0) return;
    constexpr size_t kFrameBytes = 2u * sizeof(int16_t);
    const size_t num_frames = static_cast<size_t>(additional_amount) / kFrameBytes;
    if (num_frames == 0u) return;
    thread_local std::vector<int16_t> buffer;
    buffer.resize(num_frames * 2u);
    mixer->mix_samples_i16(buffer.data(), num_frames);
    SDL_PutAudioStreamData(stream, buffer.data(), static_cast<int>(num_frames * kFrameBytes));
}

template <size_t N>
static void remap_moved_synth_clips(std::array<MixerChannel, AUDIO_MIXER_MAX_CHANNELS>& channels,
                                    const std::array<ants::assets::SoundClip, N>& from,
                                    const std::array<ants::assets::SoundClip, N>& to) noexcept {
    for (auto& ch : channels) {
        for (size_t k = 0u; k < N; ++k) {
            if (ch.clip == &from[k]) {
                ch.clip = &to[k];
                break;
            }
        }
    }
}

static void remap_moved_owned_clips(std::array<MixerChannel, AUDIO_MIXER_MAX_CHANNELS>& channels,
                                    const ants::assets::SoundClip* old_begin,
                                    size_t old_size,
                                    const std::vector<ants::assets::SoundClip>& now_owned) noexcept {
    if (!old_begin || old_size == 0u || now_owned.size() != old_size) return;
    for (auto& ch : channels) {
        if (ch.clip >= old_begin && ch.clip < old_begin + old_size) {
            const size_t idx = static_cast<size_t>(ch.clip - old_begin);
            ch.clip = &now_owned[idx];
        }
    }
}

AudioMixer::AudioMixer()
    : music_stream_(std::make_unique<MusicStream>()),
      biome_ambient_(std::make_unique<BiomeAmbientState>()) {
    init_synth_ping_clips();
    init_synth_tutorial_clips();
    init_synth_attack_alert_clips();
}

AudioMixer::~AudioMixer() {
    stop_music_preload();
    shutdown_sdl_audio();
    outgoing_music_stream_.reset();
    music_stream_.reset();
    biome_ambient_.reset();
}

AudioMixer::AudioMixer(AudioMixer&& other) noexcept {
    other.stop_music_preload();
    std::scoped_lock lock(other.mixer_mutex_, other.music_cache_mutex_);
    const ants::assets::SoundClip* old_owned_ptr = other.owned_clips_.empty() ? nullptr : other.owned_clips_.data();
    const size_t old_owned_len = other.owned_clips_.size();

    archive_ = other.archive_;
    owned_clips_ = std::move(other.owned_clips_);
    variant_clips_ = std::move(other.variant_clips_);
    variant_rings_ = std::move(other.variant_rings_);
    custom_variation_profiles_ = std::move(other.custom_variation_profiles_);
    variation_rng_ = other.variation_rng_;
    sfx_randomization_enabled_ = other.sfx_randomization_enabled_;
    audio_data_root_ = std::move(other.audio_data_root_);
    synth_ping_clips_ = std::move(other.synth_ping_clips_);
    synth_tutorial_clips_ = std::move(other.synth_tutorial_clips_);
    synth_attack_alert_clips_ = std::move(other.synth_attack_alert_clips_);
    output_sample_rate_ = other.output_sample_rate_;
    channels_ = other.channels_;
    remap_moved_synth_clips(channels_, other.synth_ping_clips_, synth_ping_clips_);
    remap_moved_synth_clips(channels_, other.synth_tutorial_clips_, synth_tutorial_clips_);
    remap_moved_synth_clips(channels_, other.synth_attack_alert_clips_, synth_attack_alert_clips_);
    remap_moved_owned_clips(channels_, old_owned_ptr, old_owned_len, owned_clips_);
    listener_x_ = other.listener_x_;
    listener_y_ = other.listener_y_;
    listener_3d_ = other.listener_3d_;
    spatial_3d_simulation_ = other.spatial_3d_simulation_;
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
    sdl_audio_stream_ = other.sdl_audio_stream_;
    music_stream_ = std::move(other.music_stream_);
    outgoing_music_stream_ = std::move(other.outgoing_music_stream_);
    music_director_ = other.music_director_;
    biome_ambient_ = std::move(other.biome_ambient_);
    storm_ = other.storm_;
    music_cache_ = std::move(other.music_cache_);

    other.archive_ = nullptr;
    other.sdl_audio_stream_ = nullptr;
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
        const ants::assets::SoundClip* old_owned_ptr = other.owned_clips_.empty() ? nullptr : other.owned_clips_.data();
        const size_t old_owned_len = other.owned_clips_.size();

        archive_ = other.archive_;
        owned_clips_ = std::move(other.owned_clips_);
        variant_clips_ = std::move(other.variant_clips_);
        variant_rings_ = std::move(other.variant_rings_);
        custom_variation_profiles_ = std::move(other.custom_variation_profiles_);
        variation_rng_ = other.variation_rng_;
        sfx_randomization_enabled_ = other.sfx_randomization_enabled_;
        audio_data_root_ = std::move(other.audio_data_root_);
        synth_ping_clips_ = std::move(other.synth_ping_clips_);
        synth_tutorial_clips_ = std::move(other.synth_tutorial_clips_);
        synth_attack_alert_clips_ = std::move(other.synth_attack_alert_clips_);
        output_sample_rate_ = other.output_sample_rate_;
        channels_ = other.channels_;
        remap_moved_synth_clips(channels_, other.synth_ping_clips_, synth_ping_clips_);
        remap_moved_synth_clips(channels_, other.synth_tutorial_clips_, synth_tutorial_clips_);
        remap_moved_synth_clips(channels_, other.synth_attack_alert_clips_, synth_attack_alert_clips_);
        remap_moved_owned_clips(channels_, old_owned_ptr, old_owned_len, owned_clips_);
        listener_x_ = other.listener_x_;
        listener_y_ = other.listener_y_;
        listener_3d_ = other.listener_3d_;
        spatial_3d_simulation_ = other.spatial_3d_simulation_;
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
        sdl_audio_stream_ = other.sdl_audio_stream_;
        music_stream_ = std::move(other.music_stream_);
        outgoing_music_stream_ = std::move(other.outgoing_music_stream_);
        music_director_ = other.music_director_;
        biome_ambient_ = std::move(other.biome_ambient_);
        storm_ = other.storm_;
        music_cache_ = std::move(other.music_cache_);

        other.archive_ = nullptr;
        other.sdl_audio_stream_ = nullptr;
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
    variant_clips_.clear();
    variant_rings_.clear();
    variation_rng_ = 0x9E3779B9u;
    output_sample_rate_ = output_sample_rate;
    limiter_env_ = 0.0f;
    sample_clock_ = 0u;
    cant_go_last_sample_by_owner_.clear();
    storm_ = StormSynthState{};
    storm_.weather_gain_now =
        (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
    for (auto& ch : channels_) {
        ch.active = false;
        ch.clip = nullptr;
    }
    return true;
}

bool AudioMixer::init_from_directory(const std::string& sfx_dir, uint32_t output_sample_rate) {
    const std::string auto_v1 = derive_v1_overlay_sfx_dir(sfx_dir);
    return init_with_overlay(auto_v1, sfx_dir, output_sample_rate);
}

const ants::assets::SoundClip* AudioMixer::lookup_clip(uint32_t sound_id) const noexcept {
    if (sound_id >= kPingSoundBase && sound_id < kPingSoundBase + synth_ping_clips_.size()) {
        const auto& clip = synth_ping_clips_[sound_id - kPingSoundBase];
        return clip.pcm_data.empty() ? nullptr : &clip;
    }
    if (sound_id >= kTutorialSoundBase && sound_id < kTutorialSoundBase + synth_tutorial_clips_.size()) {
        const auto& clip = synth_tutorial_clips_[sound_id - kTutorialSoundBase];
        return clip.pcm_data.empty() ? nullptr : &clip;
    }
    if (sound_id >= kAttackAlertSoundBase && sound_id < kAttackAlertSoundBase + synth_attack_alert_clips_.size()) {
        const auto& clip = synth_attack_alert_clips_[sound_id - kAttackAlertSoundBase];
        return clip.pcm_data.empty() ? nullptr : &clip;
    }
    if (sound_id < variant_clips_.size() && !variant_clips_[sound_id].empty()) {
        const auto& clip = variant_clips_[sound_id].front();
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

uint32_t AudioMixer::sound_count() const noexcept {
    if (!variant_clips_.empty()) return static_cast<uint32_t>(variant_clips_.size());
    if (!owned_clips_.empty()) return static_cast<uint32_t>(owned_clips_.size());
    return archive_ ? static_cast<uint32_t>(archive_->sound_count()) : 0u;
}

size_t AudioMixer::sound_sample_count(uint32_t sound_id) const noexcept {
    const ants::assets::SoundClip* clip = lookup_clip(sound_id);
    return clip ? clip_sample_count(*clip) : 0u;
}

bool AudioMixer::init_sdl_audio(uint16_t buffer_samples) {
    if (headless_mode_) return true;

#if defined(SDL_INIT_AUDIO)
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::cerr << "[AudioMixer] SDL_InitSubSystem(AUDIO) failed: " << SDL_GetError() << "\n";
        return false;
    }

    SDL_AudioSpec spec{};
    spec.freq = static_cast<int>(output_sample_rate_);
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, std::to_string(static_cast<unsigned>(buffer_samples)).c_str());

    sdl_audio_stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, sdl_audio_callback, this);
    if (sdl_audio_stream_ == nullptr) {
        std::cerr << "[AudioMixer] SDL_OpenAudioDeviceStream failed: " << SDL_GetError() << "\n";
        return false;
    }

    SDL_ResumeAudioStreamDevice(sdl_audio_stream_);
    return true;
#else
    (void)buffer_samples;
    return false;
#endif
}

void AudioMixer::shutdown_sdl_audio() {
    stop_music_preload();
#if defined(SDL_INIT_AUDIO)
    if (sdl_audio_stream_ != nullptr) {
        SDL_DestroyAudioStream(sdl_audio_stream_);
        sdl_audio_stream_ = nullptr;
    }
#endif
}

int AudioMixer::allocate_channel(uint8_t priority) {
    for (size_t i = 0u; i < channels_.size(); ++i) {
        if (!channels_[i].active) return static_cast<int>(i);
    }

    int lowest_idx = -1;
    uint8_t min_prio = 255u;
    double max_progress = 0.0;

    for (size_t i = 0u; i < channels_.size(); ++i) {
        if (channels_[i].priority < min_prio) {
            min_prio = channels_[i].priority;
            lowest_idx = static_cast<int>(i);
            if (channels_[i].clip && !channels_[i].clip->pcm_data.empty()) {
                const size_t sc = clip_sample_count(*channels_[i].clip);
                if (sc > 0u) max_progress = channels_[i].cursor / static_cast<double>(sc);
            }
        } else if (channels_[i].priority == min_prio && channels_[i].clip && !channels_[i].clip->pcm_data.empty()) {
            const size_t sc = clip_sample_count(*channels_[i].clip);
            const double prog = (sc > 0u) ? (channels_[i].cursor / static_cast<double>(sc)) : 1.0;
            if (prog > max_progress) {
                max_progress = prog;
                lowest_idx = static_cast<int>(i);
            }
        }
    }

    if (lowest_idx >= 0 && (priority > min_prio || (priority == min_prio && max_progress >= 0.75))) {
        return lowest_idx;
    }
    return -1;
}

int AudioMixer::play_sfx(uint32_t sound_id, float volume, uint8_t priority, bool loop, uint32_t owner) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    float pitch = 1.0f;
    float gain_jitter = 1.0f;
    const ants::assets::SoundClip* clip_ptr = select_clip_and_variation_locked(sound_id, pitch, gain_jitter);
    if (!clip_ptr) return -1;

    const int ch_idx = allocate_channel(priority);
    if (ch_idx < 0) return -1;

    MixerChannel& ch = channels_[static_cast<size_t>(ch_idx)];
    ch.active = true;
    ch.clip = clip_ptr;
    ch.cursor = 0.0;
    ch.pitch_scale = pitch;
    ch.gain_jitter = gain_jitter;
    ch.rate_step = (static_cast<double>(clip_ptr->format.samples_per_sec) /
                    static_cast<double>(output_sample_rate_)) *
                   static_cast<double>(pitch);
    ch.event_gain = std::clamp(volume, 0.0f, 1.0f) * gain_jitter;
    ch.sound_id = sound_id;
    ch.owner = owner;
    ch.priority = priority;
    ch.loop = loop;
    if (start_log_) start_log_->push_back({sound_id, owner, 0, 0, false, priority});
    ch.spatial = false;
    ch.spatial_3d = false;
    apply_law(ch);
    return ch_idx;
}

int AudioMixer::play_spatial(uint32_t sound_id, int32_t world_x, int32_t world_y, uint8_t priority, float volume, bool loop, uint32_t owner) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (sound_volume_ <= 0) return -1;

    float pitch = 1.0f;
    float gain_jitter = 1.0f;
    const ants::assets::SoundClip* clip_ptr = select_clip_and_variation_locked(sound_id, pitch, gain_jitter);
    if (!clip_ptr) return -1;

    const int ch_idx = allocate_channel(priority);
    if (ch_idx < 0) return -1;

    MixerChannel& ch = channels_[static_cast<size_t>(ch_idx)];
    ch.active = true;
    ch.clip = clip_ptr;
    ch.cursor = 0.0;
    ch.pitch_scale = pitch;
    ch.gain_jitter = gain_jitter;
    ch.rate_step = (static_cast<double>(clip_ptr->format.samples_per_sec) /
                    static_cast<double>(output_sample_rate_)) *
                   static_cast<double>(pitch);
    ch.event_gain = std::clamp(volume, 0.0f, 1.0f) * gain_jitter;
    ch.sound_id = sound_id;
    ch.owner = owner;
    ch.priority = priority;
    ch.loop = loop;
    if (start_log_) start_log_->push_back({sound_id, owner, world_x, world_y, true, priority});
    ch.spatial = true;
    ch.spatial_3d = false;
    ch.world_x = world_x;
    ch.world_y = world_y;
    ch.world_x_tiles = static_cast<float>(world_x) / 32.0f;
    ch.world_z_tiles = static_cast<float>(world_y) / 32.0f;
    apply_law(ch);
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
    if (owner == 0u) return;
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
    size_t count = 0u;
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
    listener_3d_.center_x_tiles = static_cast<float>(world_x) / 32.0f;
    listener_3d_.center_z_tiles = static_cast<float>(world_y) / 32.0f;

    for (auto& ch : channels_) {
        if (!ch.active || !ch.spatial) continue;
        if (ch.spatial_3d) apply_law_3d(ch, false);
        else apply_law(ch, false);
    }
}

int32_t AudioMixer::distance_percent(int32_t dx, int32_t dy) noexcept {
    const int32_t ax = dx < 0 ? -dx : dx;
    const int32_t ay = dy < 0 ? -dy : dy;
    const int32_t m = (ax <= ay) ? ay : ax;
    const int32_t pct = 100 - (m * 100) / AUDIO_LISTENER_RADIUS;
    return pct < 0 ? 0 : pct;
}

int32_t AudioMixer::pan_centibels(int32_t dx) noexcept {
    const int32_t steps = (dx * 100) / AUDIO_LISTENER_RADIUS;
    return (steps * 2500) / 100;
}

int32_t AudioMixer::attenuation_centibels(int32_t sound_volume, int32_t pct) noexcept {
    if (sound_volume <= 0) return -10000;
    const int32_t sv = sound_volume > 100 ? 100 : sound_volume;
    const int32_t p = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
    return ((sv * p) / 100 - 100) * 25;
}

float AudioMixer::gain_from_centibels(int32_t centibels) noexcept {
    if (centibels <= -10000) return 0.0f;
    if (centibels >= 0) return 1.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(centibels) / 2000.0));
}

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
        if (!ch.active) continue;
        if (ch.spatial_3d) apply_law_3d(ch, true);
        else apply_law(ch, true);
    }
}

void AudioMixer::set_weather_volume(int32_t volume) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    weather_volume_ = std::clamp<int32_t>(volume, 0, 100);
    if (!any_ambience_active_locked()) {
        storm_.weather_gain_now =
            (weather_volume_ <= 0) ? 0.0f : gain_from_centibels(attenuation_centibels(weather_volume_, 100));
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
        if (ev.target_player != 255u && ev.target_player != local_player_id) {
            continue;
        }
        if (ev.stop) {
            stop_owner(ev.owner);
            continue;
        }

        float combat_impulse = 0.0f;
        if (is_combat_escalation_cue(ev.sound_id, combat_impulse)) {
            notify_combat_intensity(combat_impulse);
        } else if (ev.sound_id == ants::sim::SoundID::OneMinute ||
                   ev.sound_id == ants::sim::SoundID::ThirtySeconds ||
                   ev.sound_id == ants::sim::SoundID::Countdown) {
            std::lock_guard<std::mutex> lock(mixer_mutex_);
            music_director_.final_minute_latched = true;
            music_director_.intensity_state = MusicIntensity::FinalMinute;
            music_director_.intensity_target = 1.0f;
        }

        float event_gain = 1.0f;
        if (ev.sound_id == ants::sim::SoundID::CantGo) {
            std::lock_guard<std::mutex> lock(mixer_mutex_);
            if (cant_go_volume_ <= 0) {
                continue;
            }
            const uint64_t window_frames =
                (static_cast<uint64_t>(output_sample_rate_) * AUDIO_CANT_GO_REPEAT_WINDOW_MS) / 1000ull;
            const auto it = cant_go_last_sample_by_owner_.find(ev.owner);
            const bool is_repeat = it != cant_go_last_sample_by_owner_.end() &&
                                   sample_clock_ >= it->second &&
                                   (sample_clock_ - it->second) < window_frames;
            if (it != cant_go_last_sample_by_owner_.end()) {
                it->second = sample_clock_;
            } else {
                if (cant_go_last_sample_by_owner_.size() >= 256u) {
                    for (auto prune = cant_go_last_sample_by_owner_.begin();
                         prune != cant_go_last_sample_by_owner_.end();) {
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

        uint32_t eff_sound_id = ev.sound_id;
        if (eff_sound_id >= ants::sim::SoundID::VoWorkerEmote1 &&
            eff_sound_id <= ants::sim::SoundID::VoSwimmerEmote4 &&
            sound_variant_count(eff_sound_id) == 0u) {
            // Classic-only install without assets/audio_v1/: fall back cleanly to classic class Ready/Attack/Chime cues.
            const uint32_t rel = eff_sound_id - ants::sim::SoundID::VoWorkerEmote1;
            const uint32_t cls = rel / 4u;
            const uint32_t slot = rel % 4u;
            constexpr uint32_t kReadyFallback[6] = {
                ants::sim::SoundID::GeneralReady, ants::sim::SoundID::CombatReady1,
                ants::sim::SoundID::BomberReady,  ants::sim::SoundID::FireReady,
                ants::sim::SoundID::ThiefReady,   ants::sim::SoundID::BridgeReady
            };
            constexpr uint32_t kTauntFallback[6] = {
                ants::sim::SoundID::GeneralAttack, ants::sim::SoundID::CombatAttack1,
                ants::sim::SoundID::BomberAttack,  ants::sim::SoundID::FireAttack,
                ants::sim::SoundID::ThiefAttack,   ants::sim::SoundID::BridgeAttack
            };
            if (slot == 0u) eff_sound_id = kReadyFallback[cls < 6u ? cls : 0u];
            else if (slot == 1u) eff_sound_id = ants::sim::SoundID::PowerUpChime;
            else if (slot == 2u) eff_sound_id = kTauntFallback[cls < 6u ? cls : 0u];
            else eff_sound_id = ants::sim::SoundID::BaseScoreUp;
        }

        if ((ev.world_x == 0 && ev.world_y == 0) ||
            eff_sound_id == ants::sim::SoundID::BaseScoreUp ||
            eff_sound_id == ants::sim::SoundID::BaseScoreDn) {
            const uint8_t eff_prio =
                (eff_sound_id == ants::sim::SoundID::BaseScoreUp || eff_sound_id == ants::sim::SoundID::BaseScoreDn)
                    ? std::max<uint8_t>(ev.priority, 2u)
                    : ev.priority;
            play_sfx(eff_sound_id, event_gain, eff_prio, false, ev.owner);
        } else if (spatial_3d_simulation()) {
            play_sfx_at(eff_sound_id,
                        static_cast<float>(ev.world_x) / 32.0f,
                        static_cast<float>(ev.world_y) / 32.0f,
                        event_gain,
                        ev.priority,
                        false,
                        ev.owner);
        } else {
            play_spatial(eff_sound_id, ev.world_x, ev.world_y, ev.priority, event_gain, false, ev.owner);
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

std::shared_ptr<const std::vector<uint8_t>> AudioMixer::load_music_bytes(const std::string& filepath,
                                                                         std::string* resolved_path) {
    {
        std::lock_guard<std::mutex> lock(music_cache_mutex_);
        const auto it = music_cache_.find(filepath);
        if (it != music_cache_.end()) {
            if (resolved_path) *resolved_path = filepath;
            return it->second;
        }
    }

    namespace fs = std::filesystem;
    std::string root_copy;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        root_copy = audio_data_root_;
    }

    // Build ordered candidate paths: Steam v1 `assets/audio_v1/` overlay takes priority over `assets/audio/`.
    std::vector<std::string> candidates;
    std::string norm = filepath;
    for (char& c : norm) {
        if (c == '\\') c = '/';
    }
    const std::string audio_tok = "assets/audio/";
    const size_t tok_pos = norm.find(audio_tok);
    if (tok_pos != std::string::npos) {
        const std::string v1_equiv =
            norm.substr(0u, tok_pos) + "assets/audio_v1/" + norm.substr(tok_pos + audio_tok.size());
        const fs::path v1_p = fs::u8path(v1_equiv);
        const std::string v1_no_ext = (v1_p.parent_path() / v1_p.stem()).u8string();
        candidates.push_back(v1_no_ext + ".wav");
        candidates.push_back(v1_equiv);
    }
    candidates.push_back(filepath);

    const fs::path fp = fs::u8path(filepath);
    const std::string base = fp.filename().u8string();
    const std::string stem = fp.stem().u8string();
    if (!root_copy.empty()) {
        candidates.push_back(root_copy + "assets/audio_v1/music/" + stem + ".wav");
        candidates.push_back(root_copy + "assets/audio_v1/music/" + base);
        candidates.push_back(root_copy + "assets/audio/music/" + base);
    }
    candidates.push_back(std::string("assets/audio_v1/music/") + stem + ".wav");
    candidates.push_back(std::string("assets/audio_v1/music/") + base);
    candidates.push_back(std::string("assets/audio/music/") + base);
    candidates.push_back(std::string("../assets/audio_v1/music/") + stem + ".wav");
    candidates.push_back(std::string("../assets/audio_v1/music/") + base);
    candidates.push_back(std::string("../assets/audio/music/") + base);
    candidates.push_back(std::string("../../assets/audio/music/") + base);
    candidates.push_back(std::string("../") + filepath);

    std::ifstream f;
    std::string chosen;
    for (const std::string& cand : candidates) {
        if (cand.empty()) continue;
        f.open(fs::u8path(cand), std::ios::binary | std::ios::ate);
        if (f.is_open()) {
            chosen = cand;
            break;
        }
        f.clear();
    }

    if (!f.is_open()) return nullptr;
    const std::streampos end_pos = f.tellg();
    if (end_pos < std::streampos{0}) return nullptr;
    const std::streamsize size = static_cast<std::streamsize>(end_pos);
    f.seekg(0, std::ios::beg);
    auto bytes = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(size));
    if (size > 0 && !f.read(reinterpret_cast<char*>(bytes->data()), size)) return nullptr;
    f.close();
    if (resolved_path) *resolved_path = chosen;

    std::shared_ptr<const std::vector<uint8_t>> result = std::move(bytes);
    if (!result->empty()) {
        std::lock_guard<std::mutex> lock(music_cache_mutex_);
        music_cache_[chosen] = result;
        if (chosen == filepath) {
            music_cache_[filepath] = result;
        }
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
            next->resolved_filepath = filepath;

            std::unique_ptr<MusicStream> old;
            std::unique_ptr<MusicStream> old_out;
            {
                std::lock_guard<std::mutex> lock(mixer_mutex_);
                if (music_stream_) next->volume = music_stream_->volume;
                old_out = std::move(outgoing_music_stream_);
                old = std::move(music_stream_);
                music_stream_ = std::move(next);
            }
            return true;
        }

        auto stopped = std::make_unique<MusicStream>();
        std::unique_ptr<MusicStream> old;
        std::unique_ptr<MusicStream> old_out;
        {
            std::lock_guard<std::mutex> lock(mixer_mutex_);
            if (music_stream_) {
                stopped->volume = music_stream_->volume;
                stopped->filepath = music_stream_->filepath;
                stopped->resolved_filepath = music_stream_->resolved_filepath;
            }
            old_out = std::move(outgoing_music_stream_);
            old = std::move(music_stream_);
            music_stream_ = std::move(stopped);
        }
        std::cerr << "[AudioMixer] Failed to open music file: " << filepath << "\n";
        return false;
    }

    std::string stem_path;
    std::shared_ptr<const std::vector<uint8_t>> stem_bytes = load_companion_intensity_bytes(resolved, &stem_path);

    auto next = std::make_unique<MusicStream>();
    if (!next->base.open_memory(std::move(bytes))) {
        auto stopped = std::make_unique<MusicStream>();
        std::unique_ptr<MusicStream> old;
        std::unique_ptr<MusicStream> old_out;
        {
            std::lock_guard<std::mutex> lock(mixer_mutex_);
            if (music_stream_) {
                stopped->volume = music_stream_->volume;
                stopped->filepath = music_stream_->filepath;
            }
            old_out = std::move(outgoing_music_stream_);
            old = std::move(music_stream_);
            music_stream_ = std::move(stopped);
        }
        std::cerr << "[AudioMixer] Failed to decode music header: " << resolved << "\n";
        return false;
    }
    if (stem_bytes && next->intense.open_memory(std::move(stem_bytes))) {
        next->has_intense_stem = true;
        next->intense_filepath = stem_path;
    }

    next->is_open = true;
    next->is_playing = true;
    next->is_paused = false;
    next->loop = loop;
    next->fade_volume = 1.0f;
    next->is_fading = false;
    next->filepath = filepath;
    next->resolved_filepath = resolved;

    std::unique_ptr<MusicStream> old;
    std::unique_ptr<MusicStream> old_out;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        if (music_stream_) next->volume = music_stream_->volume;
        old_out = std::move(outgoing_music_stream_);
        old = std::move(music_stream_);
        music_stream_ = std::move(next);
    }
    return true;
}

void AudioMixer::stop_music() {
    auto stopped = std::make_unique<MusicStream>();
    std::unique_ptr<MusicStream> old;
    std::unique_ptr<MusicStream> old_out;
    {
        std::lock_guard<std::mutex> lock(mixer_mutex_);
        if (music_stream_) {
            stopped->volume = music_stream_->volume;
            stopped->filepath = music_stream_->filepath;
            stopped->resolved_filepath = music_stream_->resolved_filepath;
        }
        old_out = std::move(outgoing_music_stream_);
        old = std::move(music_stream_);
        music_stream_ = std::move(stopped);
    }
}

void AudioMixer::pause_music() {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (music_stream_ && music_stream_->is_playing) {
        music_stream_->is_paused = true;
    }
    if (outgoing_music_stream_ && outgoing_music_stream_->is_playing) {
        outgoing_music_stream_->is_paused = true;
    }
}

void AudioMixer::resume_music() {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (music_stream_ && music_stream_->is_playing) {
        music_stream_->is_paused = false;
    }
    if (outgoing_music_stream_ && outgoing_music_stream_->is_playing) {
        outgoing_music_stream_->is_paused = false;
    }
}

void AudioMixer::set_music_volume(float volume) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
    if (music_stream_) music_stream_->volume = clamped;
    if (outgoing_music_stream_) outgoing_music_stream_->volume = clamped;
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
    music_stream_->begin_fade(0.0f, duration_sec, true);
    if (outgoing_music_stream_ && outgoing_music_stream_->is_playing) {
        outgoing_music_stream_->begin_fade(0.0f, duration_sec, true);
    }
}

void AudioMixer::update_music(float dt) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    if (music_stream_) {
        music_stream_->advance_fade(dt);
    }
    if (outgoing_music_stream_) {
        outgoing_music_stream_->advance_fade(dt);
    }
}

void AudioMixer::mix_music_bus_locked(float* out_stereo_f32, size_t num_frames, bool& out_has_music) {
    out_has_music = false;
    if (num_frames == 0u) return;

    const float sr = std::max(1.0f, static_cast<float>(output_sample_rate_));
    const float dt_frame = 1.0f / sr;
    const float block_dt = static_cast<float>(num_frames) * dt_frame;

    // Advance crossfade envelopes automatically during PCM mixing when an outgoing crossfade is running
    // (or when the incoming stream is fading up), leaving standalone fade_out_music() controllable via update_music(dt).
    if (music_stream_ && music_stream_->is_playing && !music_stream_->is_paused &&
        music_stream_->is_fading && !music_stream_->stop_after_fade) {
        music_stream_->advance_fade(block_dt);
    }
    if (outgoing_music_stream_ && outgoing_music_stream_->is_playing && !outgoing_music_stream_->is_paused) {
        outgoing_music_stream_->advance_fade(block_dt);
    }

    static constexpr size_t kStackFrames = 1024u;
    float stack_base[kStackFrames * 2u];
    float stack_intense[kStackFrames * 2u];
    std::vector<float> heap_base;
    std::vector<float> heap_intense;

    auto render_one_stream = [&](MusicStream& ms, bool allow_intensity_blend) {
        if (!ms.is_open || !ms.is_playing || ms.is_paused) return;
        const float gain = master_volume_ * ms.volume * ms.fade_volume;
        float* base_ptr = (num_frames <= kStackFrames) ? stack_base : nullptr;
        if (!base_ptr) {
            heap_base.resize(num_frames * 2u);
            base_ptr = heap_base.data();
        }
        bool eof_base = false;
        (void)ms.base.read_stereo_frames(base_ptr, num_frames, output_sample_rate_, ms.loop, eof_base);

        float* intense_ptr = nullptr;
        if (ms.has_intense_stem) {
            intense_ptr = (num_frames <= kStackFrames) ? stack_intense : nullptr;
            if (!intense_ptr) {
                heap_intense.resize(num_frames * 2u);
                intense_ptr = heap_intense.data();
            }
            bool eof_intense = false;
            (void)ms.intense.read_stereo_frames(intense_ptr, num_frames, output_sample_rate_, ms.loop, eof_intense);
        }

        if (eof_base && !ms.loop) {
            ms.is_playing = false;
        }
        if (gain <= 0.0001f) return;

        out_has_music = true;
        constexpr float kHalfPi = 1.5707963267948966f;
        for (size_t f = 0u; f < num_frames; ++f) {
            float l = base_ptr[f * 2u + 0u];
            float r = base_ptr[f * 2u + 1u];
            if (allow_intensity_blend) {
                const float tau = (music_director_.intensity_target > music_director_.intensity_now)
                                      ? std::max(0.005f, music_director_.attack_sec)
                                      : std::max(0.005f, music_director_.release_sec);
                const float step = dt_frame / tau;
                music_director_.intensity_now +=
                    std::clamp(music_director_.intensity_target - music_director_.intensity_now, -step, step);
            }
            if (intense_ptr != nullptr && allow_intensity_blend && music_director_.intensity_now > 1e-5f) {
                const float t = std::clamp(music_director_.intensity_now, 0.0f, 1.0f);
                const float w_base = std::cos(t * kHalfPi);
                const float w_int = std::sin(t * kHalfPi);
                l = l * w_base + intense_ptr[f * 2u + 0u] * w_int;
                r = r * w_base + intense_ptr[f * 2u + 1u] * w_int;
            }
            out_stereo_f32[f * 2u + 0u] += l * gain;
            out_stereo_f32[f * 2u + 1u] += r * gain;
        }
    };

    if (music_stream_) {
        render_one_stream(*music_stream_, true);
    }
    if (outgoing_music_stream_) {
        render_one_stream(*outgoing_music_stream_, false);
    }
}

void AudioMixer::mix_samples_i16(int16_t* out_stereo, size_t num_frames) {
    std::lock_guard<std::mutex> lock(mixer_mutex_);
    sample_clock_ += static_cast<uint64_t>(num_frames);
    std::memset(out_stereo, 0, num_frames * 2u * sizeof(int16_t));
    if (num_frames == 0u) return;

    static constexpr size_t kStackFrames = 2048u;
    float stack_music_buf[kStackFrames * 2u];
    std::vector<float> music_buf_storage;
    float* music_buf = nullptr;
    if (num_frames <= kStackFrames) {
        music_buf = stack_music_buf;
    } else {
        music_buf_storage.resize(num_frames * 2u);
        music_buf = music_buf_storage.data();
    }
    std::memset(music_buf, 0, num_frames * 2u * sizeof(float));
    bool has_music = false;
    mix_music_bus_locked(music_buf, num_frames, has_music);

    if (master_volume_ <= 0.0001f) {
        output_gain_now_ = output_gain_target_;
        limiter_env_ = 0.0f;
        return;
    }
    const float ramp_step = 1000.0f / (AUDIO_GAIN_RAMP_MS * static_cast<float>(output_sample_rate_));
    const float sfx_gain = master_volume_;

    float stack_amb_buf[kStackFrames * 2u];
    std::vector<float> amb_buf_storage;
    float* amb_buf = nullptr;
    const bool amb_running = any_ambience_active_locked();
    if (amb_running && sfx_gain > 0.0001f) {
        if (num_frames <= kStackFrames) {
            amb_buf = stack_amb_buf;
        } else {
            amb_buf_storage.resize(num_frames * 2u);
            amb_buf = amb_buf_storage.data();
        }
        std::memset(amb_buf, 0, num_frames * 2u * sizeof(float));
        mix_ambience_bus_locked(amb_buf, num_frames, ramp_step);
    }

    constexpr float kLimitThreshold = 0.85f;
    constexpr float kSoftKneeStart = 0.88f;
    constexpr float kSoftKneeHeadroom = 0.11f;
    const double sr = std::max<double>(1.0, static_cast<double>(output_sample_rate_));
    const float atk_coeff = static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * sr)));
    const float rel_coeff = static_cast<float>(1.0 - std::exp(-1.0 / (0.120 * sr)));
    const auto soft_catch = [](float x) noexcept -> float {
        const float ax = std::fabs(x);
        if (ax <= kSoftKneeStart) return x;
        const float shaped = kSoftKneeStart + kSoftKneeHeadroom * std::tanh((ax - kSoftKneeStart) / kSoftKneeHeadroom);
        return std::copysign(shaped, x);
    };

    for (size_t f = 0u; f < num_frames; ++f) {
        float mix_l = 0.0f;
        float mix_r = 0.0f;

        if (sfx_gain > 0.0001f) {
            for (auto& ch : channels_) {
                if (!ch.active || !ch.clip || ch.clip->pcm_data.empty()) continue;

                const auto& data = ch.clip->pcm_data;
                const bool is_16bit = (ch.clip->format.bits_per_sample == 16u);
                const size_t total_samples = is_16bit ? (data.size() / 2u) : data.size();
                const size_t idx0 = static_cast<size_t>(ch.cursor);
                const double frac = ch.cursor - static_cast<double>(idx0);

                if (idx0 < total_samples) {
                    float s0 = 0.0f;
                    float s1 = 0.0f;
                    if (is_16bit) {
                        const size_t idx1 = (idx0 + 1u < total_samples) ? (idx0 + 1u) : idx0;
                        const int16_t v0 = static_cast<int16_t>(
                            static_cast<uint16_t>(data[idx0 * 2u]) |
                            static_cast<uint16_t>(static_cast<uint16_t>(data[idx0 * 2u + 1u]) << 8u));
                        const int16_t v1 = static_cast<int16_t>(
                            static_cast<uint16_t>(data[idx1 * 2u]) |
                            static_cast<uint16_t>(static_cast<uint16_t>(data[idx1 * 2u + 1u]) << 8u));
                        s0 = static_cast<float>(v0) / 32768.0f;
                        s1 = static_cast<float>(v1) / 32768.0f;
                    } else {
                        const uint8_t b0 = data[idx0];
                        const uint8_t b1 = (idx0 + 1u < total_samples) ? data[idx0 + 1u] : b0;
                        s0 = (static_cast<float>(b0) - 128.0f) / 128.0f;
                        s1 = (static_cast<float>(b1) - 128.0f) / 128.0f;
                    }
                    const float sample =
                        static_cast<float>((1.0 - frac) * static_cast<double>(s0) + frac * static_cast<double>(s1));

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
            if (amb_buf != nullptr) {
                mix_l += amb_buf[f * 2u + 0u];
                mix_r += amb_buf[f * 2u + 1u];
            }
            mix_l *= sfx_gain;
            mix_r *= sfx_gain;
        }

        if (has_music) {
            mix_l += music_buf[f * 2u + 0u];
            mix_r += music_buf[f * 2u + 1u];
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

        out_stereo[f * 2u + 0u] = static_cast<int16_t>(mix_l * 32767.0f);
        out_stereo[f * 2u + 1u] = static_cast<int16_t>(mix_r * 32767.0f);
    }
}

std::vector<int16_t> AudioMixer::render_frames(size_t num_frames) {
    std::vector<int16_t> buffer(num_frames * 2u, 0);
    mix_samples_i16(buffer.data(), num_frames);
    return buffer;
}

}  // namespace ants::app
