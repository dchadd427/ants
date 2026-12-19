#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <array>
#include <mutex>
#include <memory>
#include <unordered_map>
#if !defined(__EMSCRIPTEN__)
  #include <atomic>
  #include <thread>
#endif

#include "ants_app/audio_dynamic.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_sim/sim_engine.hpp"

struct SDL_AudioStream;   // (SDL3's, <SDL3/SDL_audio.h>)

namespace ants::app {

constexpr size_t AUDIO_MIXER_MAX_CHANNELS = 32;
constexpr uint32_t AUDIO_DEFAULT_SAMPLE_RATE = 44100;
constexpr int32_t AUDIO_LISTENER_RADIUS = 2500;     // world pixels: the radius of the map view's sound container (0x102f5cb), the span of the law below

/// A gain that the law changes while its sound plays (the view moves or zooms: the listener is the middle of the view) goes there in a ramp of this length for a change of the full range 0 .. 1
/// A step in the gain of a playing sound is a click, and a faint sound that gets loud in one sample is heard as played again.
constexpr float AUDIO_GAIN_RAMP_MS = 12.0f;

/// Per-unit repeat-ducking window for ant "can't-go" voice cues (SoundID::CantGo = 63) ingested from the simulation:
/// the first cue from a given unit (`ev.owner`) after a quiet gap >= this window plays at 100%; consecutive repeats
/// from that same unit within this window scale by cant_go_volume / 100 (other units still play their first cue at 100%).
constexpr uint32_t AUDIO_CANT_GO_REPEAT_WINDOW_MS = 3500u;

// Custom synthesized tutorial chime sound IDs (generated at 44.1 kHz 16-bit PCM by AudioMixer).
inline constexpr uint32_t kTutorialSoundBase = 10101u;
inline constexpr uint32_t kTutorialSoundStep = 10101u;
inline constexpr uint32_t kTutorialSoundLesson = 10102u;
inline constexpr uint32_t kTutorialSoundGraduated = 10103u;

/**
 * @brief Represents an active playback channel in the software mixer.
 */
struct MixerChannel {
    bool active{false};
    const ants::assets::SoundClip* clip{nullptr};
    double cursor{0.0};       // Fractional sample index in clip
    double rate_step{1.0};    // (clip_rate / mixer_rate) * pitch_scale
    float pitch_scale{1.0f};  // Subtle per-trigger pitch factor (~0.94 .. 1.06)
    float gain_jitter{1.0f};  // Subtle per-trigger gain variance
    float vol_left{1.0f};     // 0.0 .. 1.5, target left gain
    float vol_right{1.0f};    // 0.0 .. 1.5, target right gain
    float mix_left{1.0f};     // Ramped left gain mixed now (reaches vol_left over AUDIO_GAIN_RAMP_MS)
    float mix_right{1.0f};
    float event_gain{1.0f};   // the `volume` argument of play_sfx / play_spatial / play_sfx_at
    uint32_t sound_id{0};
    uint32_t owner{0};        // the sprite that started the sound (tracked sounds): stop_owner() cuts it; 0 = nobody
    uint8_t priority{0};      // 0..255 (255 = critical/uninterruptible)
    bool loop{false};
    bool spatial{false};
    bool spatial_3d{false};   // true: 3D Camera equal-power pan [-0.85, +0.85] + zoom/distance attenuation
    int32_t world_x{0};
    int32_t world_y{0};
    float world_x_tiles{0.0f};
    float world_z_tiles{0.0f};
};

/**
 * @brief Non-storm backyard nature ambience presets synthesized procedurally by AudioMixer.
 */
enum class NatureAmbience : uint8_t {
    None = 0,
    Day = 1,
    Sunset = 2,
    Night = 3,
    Twilight = 4,
    Overcast = 5
};

/**
 * @brief 32-channel real-time software PCM audio mixer with Steam v1 dynamic audio systems (#430):
 * - Multi-variant SFX lookup (`name_v1.wav`..`name_v4.wav`) + no-immediate-repeat ring buffer & subtle pitch/gain variation
 * - 3D Camera equal-power stereo panning `[-0.85, +0.85]` & zoom/distance attenuation (`0.05x .. 16x`)
 * - Smoothly crossfading per-biome looping ambient soundscape bus (`Backyard`, `GrandCanyon`, `Volcano`, `None`)
 * - Per-biome music routing + adaptive combat & final-60s intensity stem/crossfade transitions
 * - Steam v1 `assets/audio_v1/` overlay priority with 100% fallback to `assets/audio/` (8/16/24/32f WAV & MP3 up to 48+ kHz)
 */
class AudioMixer {
public:
    AudioMixer();
    ~AudioMixer();

    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;
    AudioMixer(AudioMixer&&) noexcept;
    AudioMixer& operator=(AudioMixer&&) noexcept;

    // Initialization & Steam v1 Overlay Hook
    void set_audio_data_root(const std::string& data_root);
    std::string audio_data_root() const;
    bool init(const ants::assets::AssetArchive& archive, uint32_t output_sample_rate = AUDIO_DEFAULT_SAMPLE_RATE);
    /// Load standalone PCM WAV files from `sfx_dir` (automatically overlaying sibling `assets/audio_v1/sfx` when present).
    bool init_from_directory(const std::string& sfx_dir, uint32_t output_sample_rate = AUDIO_DEFAULT_SAMPLE_RATE);
    /// Explicitly load SFX looking first in `primary_v1_sfx_dir` (when present) and falling back per-cue to `fallback_sfx_dir`.
    bool init_with_overlay(const std::string& primary_v1_sfx_dir,
                           const std::string& fallback_sfx_dir,
                           uint32_t output_sample_rate = AUDIO_DEFAULT_SAMPLE_RATE);
    bool init_sdl_audio(uint16_t buffer_samples = 1024);
    void shutdown_sdl_audio();

    // Playback Controls
    int play_sfx(uint32_t sound_id, float volume = 1.0f, uint8_t priority = 128, bool loop = false, uint32_t owner = 0);
    int play_spatial(uint32_t sound_id, int32_t world_x, int32_t world_y, uint8_t priority = 128, float volume = 1.0f, bool loop = false, uint32_t owner = 0);
    /// 3D world-space spatial SFX playback in world tiles (+X east, +Z south) using equal-power stereo pan [-0.85, +0.85] and zoom attenuation.
    int play_sfx_at(uint32_t sound_id, float world_x_tiles, float world_z_tiles, float volume = 1.0f, uint8_t priority = 128, bool loop = false, uint32_t owner = 0);
    void stop_all();
    /// StopTracked (FUN_0102bdab): every sound that `owner` started and that still plays is cut (the owner's clip was replaced, or the owner was removed)
    void stop_owner(uint32_t owner);

    // Multi-Variant SFX & Pitch/Gain Randomization Controls
    void register_sound_variants(uint32_t sound_id, std::vector<ants::assets::SoundClip> variants);
    size_t sound_variant_count(uint32_t sound_id) const;
    size_t last_variant_played(uint32_t sound_id) const;
    void set_sfx_randomization_enabled(bool enabled);
    bool sfx_randomization_enabled() const;
    void set_sfx_variation_profile(uint32_t sound_id, const SfxVariationProfile& profile);
    SfxVariationProfile sfx_variation_profile(uint32_t sound_id) const;
    float channel_pitch_scale(int channel_id) const;
    float channel_gain_jitter(int channel_id) const;

    // Queries
    bool is_channel_active(int channel_id) const;
    size_t active_channel_count() const;
    uint32_t sound_count() const noexcept;
    size_t sound_sample_count(uint32_t sound_id) const noexcept;
    uint32_t output_sample_rate() const noexcept { return output_sample_rate_; }

    // Listener / Spatial Positioning (2D classic pixels & 3D Camera world tiles + zoom)
    void set_listener_position(int32_t world_x, int32_t world_y);
    int32_t listener_x() const noexcept { return listener_x_; }
    int32_t listener_y() const noexcept { return listener_y_; }
    void set_listener_3d(float center_x_tiles, float center_z_tiles, float zoom, float half_w_tiles = 12.0f, float half_h_tiles = 8.0f);
    void update_listener_3d(const render3d::Camera3D& cam);
    Listener3DState listener_3d() const;
    void set_spatial_3d_simulation(bool enabled);
    bool spatial_3d_simulation() const;
    /// The gains of a source at a world position for the current listener and Sound Volume (the dB law below), times `base_vol`.
    void calculate_spatial_pan(int32_t world_x, int32_t world_y, float base_vol, float& out_vol_l, float& out_vol_r) const;
    /// Computes 3D world-tile spatial gains for the current 3D listener (equal-power pan * zoom/distance * Sound Volume * base_vol).
    void calculate_spatial_pan_3d(float world_x_tiles, float world_z_tiles, uint32_t sound_id, float base_vol, float& out_vol_l, float& out_vol_r, float* out_pan = nullptr) const;

    // The original's sound law. Distances are world pixels; everything is integer arithmetic as in the binary.
    static int32_t distance_percent(int32_t dx, int32_t dy) noexcept;
    static int32_t pan_centibels(int32_t dx) noexcept;
    static int32_t attenuation_centibels(int32_t sound_volume, int32_t pct) noexcept;
    static float gain_from_centibels(int32_t centibels) noexcept;

    // Volume Controls
    void set_sound_volume(int32_t sound_volume);
    int32_t sound_volume() const noexcept { return sound_volume_; }
    void set_sfx_volume(float volume);          // volume 0.0 .. 1.0 -> Sound Volume 0 .. 100
    void set_output_gain(float gain);
    float output_gain() const;                  // where it is set to (not where its ramp is)
    void set_cant_go_volume(int32_t volume);
    int32_t cant_go_volume() const;
    /// Persisted Ambience Volume (0..100, default 50; Settings UI "Ambient sound" / `weather_volume`):
    /// scales both the Per-Biome Ambient Soundscape bus and procedural weather/nature ambience independently from SFX,
    /// while obeying Master volume and Mute (0 mutes ambience completely).
    void set_weather_volume(int32_t volume);
    int32_t weather_volume() const;
    void set_ambience_volume(int32_t volume) { set_weather_volume(volume); }
    int32_t ambience_volume() const { return weather_volume(); }
    uint64_t sample_clock() const;
    bool channel_volumes(int channel_id, float& left, float& right) const;

    // Simulation Audio Ingestion
    void ingest_simulation_events(const std::vector<ants::sim::AudioEvent>& events, uint8_t local_player_id = 0);

    // Audio Rendering / DSP
    void mix_samples_i16(int16_t* out_stereo, size_t num_frames);
    std::vector<int16_t> render_frames(size_t num_frames); // Headless testing helper

    // Background Music & Adaptive Biome / Combat / Final-Minute Music Routing
    bool play_music(const std::string& filepath, bool loop = true);
    bool crossfade_music(const std::string& filepath, bool loop = true, float crossfade_sec = 0.8f);
    bool play_music_route(MusicRoute route, float crossfade_sec = 0.8f);
    bool has_music_route_track(MusicRoute route) const;
    std::string resolve_music_route_track(MusicRoute route, int* inout_last_index = nullptr) const;
    MusicRoute current_music_route() const;
    bool has_active_intensity_stem() const;
    void notify_combat_intensity(float impulse);
    void update_match_music_state(uint32_t match_time_remaining_ms, bool timed_match, bool match_active, float dt);
    void set_music_intensity_slew(float attack_sec, float release_sec);
    void reset_music_intensity();
    MusicIntensity music_intensity() const;
    float music_intensity_level() const;
    void preload_music_async(std::vector<std::string> filepaths);
    void stop_music();
    void pause_music();
    void resume_music();
    void set_music_volume(float volume);
    float get_music_volume() const noexcept;
    bool is_music_playing() const;
    std::string music_filepath() const;
    std::string resolved_music_filepath() const;
    bool music_loops() const;
    void fade_out_music(float duration_sec);
    void update_music(float dt);

    // Per-Biome Looping Ambient Soundscape Bus + Procedural Weather & Nature Ambience
    bool set_biome_ambience(AudioBiome biome, float crossfade_sec = 1.2f);
    AudioBiome biome_ambience() const;
    bool is_biome_ambience_file_active() const;
    std::string biome_ambience_filepath() const;
    void set_storm_ambience(bool enabled);
    bool storm_ambience_enabled() const;
    void trigger_storm_thunder(float intensity = 0.75f);
    void set_snow_ambience(bool enabled);
    bool snow_ambience_enabled() const;
    void set_nature_ambience(NatureAmbience mode);
    NatureAmbience nature_ambience() const;

    // Headless / Mock Mode
    void set_headless_mode(bool headless) noexcept { headless_mode_ = headless; }

    /// Inspection (tests): every sound that is given a channel is appended to `log` (null: none).
    struct SoundStart {
        uint32_t sound_id{0};
        uint32_t owner{0};
        int32_t world_x{0};
        int32_t world_y{0};
        bool spatial{false};
        uint8_t priority{0};
    };
    void set_start_log(std::vector<SoundStart>* log) noexcept { start_log_ = log; }

private:
    int allocate_channel(uint8_t priority);
    const ants::assets::SoundClip* lookup_clip(uint32_t sound_id) const noexcept;
    const ants::assets::SoundClip* select_clip_and_variation_locked(uint32_t sound_id,
                                                                    float& out_pitch,
                                                                    float& out_gain_jitter);
    SfxVariationProfile variation_profile_locked(uint32_t sound_id) const noexcept;
    void init_synth_ping_clips();
    void init_synth_tutorial_clips();
    void init_synth_attack_alert_clips();
    void apply_law(MixerChannel& ch, bool snap = true) const;
    void apply_law_3d(MixerChannel& ch, bool snap = true) const;
    bool any_ambience_active_locked() const noexcept;
    void mix_ambience_bus_locked(float* out_stereo_f32, size_t num_frames, float ramp_step);
    void mix_music_bus_locked(float* out_stereo_f32, size_t num_frames, bool& out_has_music);
    std::shared_ptr<const std::vector<uint8_t>> load_music_bytes(const std::string& filepath, std::string* resolved_path = nullptr);
    std::shared_ptr<const std::vector<uint8_t>> load_companion_intensity_bytes(const std::string& resolved_base_path,
                                                                               std::string* out_stem_path = nullptr);
    std::string resolve_overlay_file(const std::string& subdir,
                                     const std::vector<std::string>& stem_names,
                                     const std::string& data_root_copy) const;
    void stop_music_preload() noexcept;

    const ants::assets::AssetArchive* archive_{nullptr};
    std::vector<ants::assets::SoundClip> owned_clips_;
    std::vector<std::vector<ants::assets::SoundClip>> variant_clips_;
    mutable std::unordered_map<uint32_t, VariantRingBuffer> variant_rings_;
    std::unordered_map<uint32_t, SfxVariationProfile> custom_variation_profiles_;
    uint32_t variation_rng_{0x9E3779B9u};
    bool sfx_randomization_enabled_{true};
    std::string audio_data_root_{};

    std::array<ants::assets::SoundClip, 5> synth_ping_clips_{};
    std::array<ants::assets::SoundClip, 3> synth_tutorial_clips_{};
    std::array<ants::assets::SoundClip, 1> synth_attack_alert_clips_{};
    uint32_t output_sample_rate_{AUDIO_DEFAULT_SAMPLE_RATE};
    std::array<MixerChannel, AUDIO_MIXER_MAX_CHANNELS> channels_{};

    std::vector<SoundStart>* start_log_{nullptr};
    int32_t listener_x_{0};
    int32_t listener_y_{0};
    Listener3DState listener_3d_{};
    bool spatial_3d_simulation_{false};

    float master_volume_{1.0f};
    float output_gain_target_{1.0f};
    float output_gain_now_{1.0f};
    float limiter_env_{0.0f};
    int32_t sound_volume_{100};
    int32_t weather_volume_{50};
    int32_t cant_go_volume_{50};
    uint64_t sample_clock_{0};
    std::unordered_map<uint32_t, uint64_t> cant_go_last_sample_by_owner_;

    bool headless_mode_{false};
    SDL_AudioStream* sdl_audio_stream_{nullptr};

    struct MusicStream;
    std::unique_ptr<MusicStream> music_stream_;
    std::unique_ptr<MusicStream> outgoing_music_stream_;

    struct MusicDirectorState {
        MusicRoute current_route{MusicRoute::Menu};
        MusicIntensity intensity_state{MusicIntensity::Calm};
        float combat_heat{0.0f};
        bool final_minute_latched{false};
        float intensity_target{0.0f};
        float intensity_now{0.0f};
        float attack_sec{1.0f};
        float release_sec{3.2f};
        mutable int last_route_track_idx{-1};
    };
    MusicDirectorState music_director_{};

    struct BiomeAmbientState;
    std::unique_ptr<BiomeAmbientState> biome_ambient_;

    struct StormSynthState {
        bool enabled{false};
        float gain_now{0.0f};
        bool snow_enabled{false};
        float snow_gain_now{0.0f};
        float weather_gain_now{0.23713737f};      // matches default weather_volume_ == 50: 10^(-1250/2000)
        uint32_t rng_l{0x5A17C0DEu};
        uint32_t rng_r{0xB4D105E7u};
        uint32_t snow_rng_l{0x3C79A5E1u};
        uint32_t snow_rng_r{0x9F24D8B3u};
        float pink_l[3]{0.0f, 0.0f, 0.0f};
        float pink_r[3]{0.0f, 0.0f, 0.0f};
        float hp_l{0.0f}, hp_r{0.0f};
        float lp_l{0.0f}, lp_r{0.0f};
        float drop_y1_l{0.0f}, drop_y2_l{0.0f};
        float drop_y1_r{0.0f}, drop_y2_r{0.0f};
        float gust_phase{0.0f};
        float snow_pink_l[3]{0.0f, 0.0f, 0.0f};
        float snow_pink_r[3]{0.0f, 0.0f, 0.0f};
        float snow_hp_l{0.0f}, snow_hp_r{0.0f};
        float snow_lp1_l{0.0f}, snow_lp2_l{0.0f};
        float snow_lp1_r{0.0f}, snow_lp2_r{0.0f};
        float snow_svf_lp_l{0.0f}, snow_svf_bp_l{0.0f};
        float snow_svf_lp_r{0.0f}, snow_svf_bp_r{0.0f};
        float snow_air_hp_l{0.0f}, snow_air_lp_l{0.0f};
        float snow_air_hp_r{0.0f}, snow_air_lp_r{0.0f};
        float snow_gust_phase_a{0.0f};
        float snow_gust_phase_b{1.7f};
        float snow_whistle_phase{0.4f};
        bool thunder_active{false};
        float thunder_time{0.0f};
        float thunder_dur{4.2f};
        float thunder_amp{0.0f};
        float thunder_pan_l{0.55f};
        float thunder_pan_r{0.45f};
        float thunder_phase{0.0f};
        float th_lp1_l{0.0f}, th_lp2_l{0.0f};
        float th_lp1_r{0.0f}, th_lp2_r{0.0f};

        struct NatureBirdVoice {
            bool active{false};
            bool in_gap{false};
            uint8_t notes_total{1u};
            uint8_t note_index{0u};
            uint8_t style{0u};
            uint8_t mood{0u};
            float timer_sec{1.0f};
            float note_time{0.0f};
            float note_dur{0.10f};
            float gap_dur{0.05f};
            float base_freq{2800.0f};
            float end_freq{3300.0f};
            float vibrato_rate{28.0f};
            float vibrato_depth{0.02f};
            float phase{0.0f};
            float vib_phase{0.0f};
            float amp{0.024f};
            float pan_l{0.65f};
            float pan_r{0.45f};
            float lpf_l{0.0f};
            float lpf_r{0.0f};
        };
        struct NatureCricketVoice {
            float carrier_phase{0.0f};
            float drift_phase{0.0f};
            float cycle_t{0.0f};
        };
        struct NatureSynthState {
            NatureAmbience target_mode{NatureAmbience::None};
            std::array<float, 5> mode_gain{};
            uint32_t rng_l{0x71E5A9C3u};
            uint32_t rng_r{0xD24F8B17u};
            uint32_t rng_ev{0x4A9C2E61u};
            float pink_l[3]{0.0f, 0.0f, 0.0f};
            float pink_r[3]{0.0f, 0.0f, 0.0f};
            float hp140_l{0.0f}, hp140_r{0.0f};
            float lp520_l{0.0f}, lp520_r{0.0f};
            float lp1900_l{0.0f}, lp1900_r{0.0f};
            float lp3800_l{0.0f}, lp3800_r{0.0f};
            float gust_phase_a{0.35f};
            float gust_phase_b{1.90f};
            std::array<NatureBirdVoice, 2> birds{};
            std::array<NatureCricketVoice, 3> crickets{};
            float cicada_phase_l1{0.0f}, cicada_phase_l2{0.7f};
            float cicada_phase_r1{0.4f}, cicada_phase_r2{1.1f};
            float cicada_flutter_l{0.0f}, cicada_flutter_r{1.5f};
            float cicada_swell_l{0.6f}, cicada_swell_r{2.2f};
            bool owl_active{false};
            float owl_timer_sec{11.5f};
            float owl_time{0.0f};
            float owl_phase{0.0f};
            float owl_vib_phase{0.0f};
            float owl_pan_l{0.62f};
            float owl_pan_r{0.42f};

            NatureSynthState() noexcept {
                birds[0].timer_sec = 0.95f;
                birds[1].timer_sec = 3.85f;
                crickets[0].cycle_t = 0.04f;
                crickets[0].drift_phase = 0.20f;
                crickets[1].cycle_t = 0.44f;
                crickets[1].drift_phase = 1.90f;
                crickets[2].cycle_t = 0.72f;
                crickets[2].drift_phase = 3.70f;
            }
        };
        NatureSynthState nature{};
    };
    StormSynthState storm_{};

    mutable std::mutex mixer_mutex_;
    mutable std::mutex music_cache_mutex_;
    std::unordered_map<std::string, std::shared_ptr<const std::vector<uint8_t>>> music_cache_;
#if !defined(__EMSCRIPTEN__)
    std::atomic<bool> preload_cancel_{false};
    std::thread preload_thread_;
#endif
};

} // namespace ants::app
