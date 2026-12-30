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

// Custom synthesized tutorial and lobby chime sound IDs (generated at 44.1 kHz 16-bit PCM by AudioMixer).
inline constexpr uint32_t kTutorialSoundBase = 10101u;
inline constexpr uint32_t kTutorialSoundStep = 10101u;
inline constexpr uint32_t kTutorialSoundLesson = 10102u;
inline constexpr uint32_t kTutorialSoundGraduated = 10103u;
inline constexpr uint32_t kLobbyReadyReminder = 10104u;

/**
 * @brief Represents an active playback channel in the software mixer.
 */
struct MixerChannel {
    bool active{false};
    const ants::assets::SoundClip* clip{nullptr};
    double cursor{0.0};       // Fractional sample index in clip
    double rate_step{1.0};    // clip_rate / mixer_rate
    float vol_left{1.0f};     // 0.0 .. 1.0, the dB law of the original applied (see AudioMixer::apply_law): where the gain is going
    float vol_right{1.0f};    // 0.0 .. 1.0
    float mix_left{1.0f};     // the gains that are mixed now: the sound's start is at its law at once; a move of the listener takes AUDIO_GAIN_RAMP_MS to get there (no step in the wave)
    float mix_right{1.0f};
    float event_gain{1.0f};   // the `volume` argument of play_sfx / play_spatial (1.0 for everything the game plays)
    uint32_t owner{0};        // the sprite that started the sound (tracked sounds): stop_owner() cuts it; 0 = nobody
    uint8_t priority{0};      // 0..255 (255 = critical/uninterruptible)
    bool loop{false};
    bool spatial{false};
    int32_t world_x{0};
    int32_t world_y{0};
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
 * @brief 32-channel real-time software PCM audio mixer.
 *
 * Ingests 8-bit unsigned mono PCM clips (11025/22050 Hz) from AssetArchive,
 * resamples with linear interpolation, applies the original's sound law (distance percent, pan and the
 * Sound Volume option as DirectSound attenuations in hundredths of a dB, Ants.exe 0x102e8e4 / 0x102d803),
 * priority preemption, and outputs 44100 Hz 16-bit stereo PCM.
 */
class AudioMixer {
public:
    AudioMixer();
    ~AudioMixer();

    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;
    AudioMixer(AudioMixer&&) noexcept;
    AudioMixer& operator=(AudioMixer&&) noexcept;

    // Initialization
    bool init(const ants::assets::AssetArchive& archive, uint32_t output_sample_rate = AUDIO_DEFAULT_SAMPLE_RATE);
    /// Load standalone 8-bit PCM WAV files (`sound_NNN_*.wav`) directly from a directory, with zero `ants.chd` dependency.
    bool init_from_directory(const std::string& sfx_dir, uint32_t output_sample_rate = AUDIO_DEFAULT_SAMPLE_RATE);
    bool init_sdl_audio(uint16_t buffer_samples = 1024);
    void shutdown_sdl_audio();

    // Playback Controls
    int play_sfx(uint32_t sound_id, float volume = 1.0f, uint8_t priority = 128, bool loop = false, uint32_t owner = 0);
    int play_spatial(uint32_t sound_id, int32_t world_x, int32_t world_y, uint8_t priority = 128, float volume = 1.0f, bool loop = false, uint32_t owner = 0);
    void stop_all();
    /// StopTracked (FUN_0102bdab): every sound that `owner` started and that still plays is cut (the owner's clip was replaced, or the owner was removed)
    void stop_owner(uint32_t owner);

    // Queries
    bool is_channel_active(int channel_id) const;
    size_t active_channel_count() const;
    uint32_t sound_count() const noexcept;
    size_t sound_sample_count(uint32_t sound_id) const noexcept;

    // Listener / Spatial Positioning
    void set_listener_position(int32_t world_x, int32_t world_y);
    int32_t listener_x() const noexcept { return listener_x_; }
    int32_t listener_y() const noexcept { return listener_y_; }
    /// The gains of a source at a world position for the current listener and Sound Volume (the dB law below), times `base_vol`.
    void calculate_spatial_pan(int32_t world_x, int32_t world_y, float base_vol, float& out_vol_l, float& out_vol_r) const;

    // The original's sound law. Distances are world pixels; everything is integer arithmetic as in the binary.
    /// FUN_0102e8e4: the volume percent of a source (dx, dy) away from the listener: 100 - trunc(max(|dx|, |dy|) * 100 / 2500) (Chebyshev), 0 beyond the radius
    static int32_t distance_percent(int32_t dx, int32_t dy) noexcept;
    /// FUN_0102e8e4: the pan in hundredths of a dB, 25 * trunc(dx * 100 / 2500); positive = the source is right of the listener and the LEFT channel is attenuated by it
    static int32_t pan_centibels(int32_t dx) noexcept;
    /// FUN_0102d803: the DirectSound volume in hundredths of a dB: 25 * ((SV * pct / 100) - 100), SV = the Sound Volume option 0..100; SV 0 = -10000 (mute)
    static int32_t attenuation_centibels(int32_t sound_volume, int32_t pct) noexcept;
    /// DirectSound: amplitude = 10^(centibels / 2000); -10000 and below is silence
    static float gain_from_centibels(int32_t centibels) noexcept;

    // Volume Controls. The Sound Volume option is an integer 0..100 (default 100) that enters the law of EVERY sound (non-positional ones too) and is applied to the
    // sounds that are playing (FUN_0102f777); the game sets it when the options slider is released.
    void set_sound_volume(int32_t sound_volume);
    int32_t sound_volume() const noexcept { return sound_volume_; }
    void set_sfx_volume(float volume);          // volume 0.0 .. 1.0 -> Sound Volume 0 .. 100
    /// The settings menu's Master volume and Mute (game_menu.hpp): one gain, 0.0 .. 1.0, on everything that is heard (sounds and music). It is reached by a short ramp, so that a slider that is dragged makes no click.
    /// The Sound Volume and the Music Volume stay as they are; 1.0 (the start) changes nothing of the mix.
    void set_output_gain(float gain);
    float output_gain() const;                  // where it is set to (not where its ramp is)
    /// Ant "can't-go" volume (0..100, default 50): 0 mutes all simulation ant CantGo cues; 1..100 plays each unit's first cue after a >= 3.5s quiet gap at 1.0 and ducks consecutive repeats from that same unit within 3.5s by cant_go_volume / 100.
    void set_cant_go_volume(int32_t volume);
    int32_t cant_go_volume() const;
    /// Ambient sound volume (0..100, default 50): scales nature, rain, snow wind, and thunder ambience independently from SFX volume (0 mutes ambience completely), while still obeying Master volume and Mute.
    void set_weather_volume(int32_t volume);
    int32_t weather_volume() const;
    /// Deterministic sample clock (mixed output frames since init); used for repeat-ducking timing.
    uint64_t sample_clock() const;
    /// The gains of a playing channel (inspection)
    bool channel_volumes(int channel_id, float& left, float& right) const;

    // Simulation Audio Ingestion
    void ingest_simulation_events(const std::vector<ants::sim::AudioEvent>& events, uint8_t local_player_id = 0);

    // Audio Rendering / DSP
    void mix_samples_i16(int16_t* out_stereo, size_t num_frames);
    std::vector<int16_t> render_frames(size_t num_frames); // Headless testing helper

    // Background Music (Streaming MP3)
    bool play_music(const std::string& filepath, bool loop = true);
    void preload_music_async(std::vector<std::string> filepaths);
    void stop_music();
    void pause_music();
    void resume_music();
    void set_music_volume(float volume);
    float get_music_volume() const noexcept;
    bool is_music_playing() const;
    /// The file that the music stream was started with ("" when nothing was), and whether it loops (inspection)
    std::string music_filepath() const;
    bool music_loops() const;
    void fade_out_music(float duration_sec);
    void update_music(float dt);

    // Procedural Weather & Nature Ambience (Rain Storm, Snow Storm, and 5 backyard nature presets; scaled by weather_volume_, mixed pre-limiter)
    void set_storm_ambience(bool enabled);
    bool storm_ambience_enabled() const;
    void trigger_storm_thunder(float intensity = 0.75f);
    void set_snow_ambience(bool enabled);
    bool snow_ambience_enabled() const;
    void set_nature_ambience(NatureAmbience mode);
    NatureAmbience nature_ambience() const;

    // Headless / Mock Mode
    void set_headless_mode(bool headless) noexcept { headless_mode_ = headless; }

    /// Inspection (tests): every sound that is given a channel is appended to `log` (null: none). A sound that is dropped (no channel, volume 0) is not a start.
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
    void init_synth_ping_clips();
    void init_synth_chime_clips();
    void init_synth_attack_alert_clips();
    void apply_law(MixerChannel& ch, bool snap = true) const;       // the caller holds the mutex; `snap`: the mixed gains take the law's at once (a sound's start, the option), else they ramp there
    bool any_ambience_active_locked() const noexcept;               // caller holds mixer_mutex_
    std::shared_ptr<const std::vector<uint8_t>> load_music_bytes(const std::string& filepath, std::string* resolved_path = nullptr);
    void stop_music_preload() noexcept;

    const ants::assets::AssetArchive* archive_{nullptr};
    std::vector<ants::assets::SoundClip> owned_clips_;
    std::array<ants::assets::SoundClip, 5> synth_ping_clips_{};
    std::array<ants::assets::SoundClip, 4> synth_chime_clips_{};
    std::array<ants::assets::SoundClip, 1> synth_attack_alert_clips_{};
    uint32_t output_sample_rate_{AUDIO_DEFAULT_SAMPLE_RATE};
    std::array<MixerChannel, AUDIO_MIXER_MAX_CHANNELS> channels_{};

    std::vector<SoundStart>* start_log_{nullptr};  // (inspection; the caller holds the mutex when it is written)
    int32_t listener_x_{0};
    int32_t listener_y_{0};

    float master_volume_{1.0f};
    float output_gain_target_{1.0f};              // set_output_gain
    float output_gain_now_{1.0f};                 // where the ramp to it is (the mixing thread)
    float limiter_env_{0.0f};                     // stereo-linked bus peak limiter envelope (fast attack, smooth release)
    int32_t sound_volume_{100};                   // the Sound Volume option, 0 .. 100
    int32_t weather_volume_{50};                  // Ambient sound volume, 0 .. 100 (default 50; 0 = mute nature/rain/snow/thunder)
    int32_t cant_go_volume_{50};                  // ant can't-go per-unit repeat-ducking volume, 0 .. 100 (0 = mute all ant CantGo)
    uint64_t sample_clock_{0};                    // output frames mixed so far (deterministic clock for repeat-ducking)
    std::unordered_map<uint32_t, uint64_t> cant_go_last_sample_by_owner_;  // per-unit (ev.owner) sample_clock_ of previous simulation ant CantGo cue

    bool headless_mode_{false};
    SDL_AudioStream* sdl_audio_stream_{nullptr};   // SDL3's playback stream on the default device (its callback mixes; nullptr: no audio)

    struct MusicStream;
    std::unique_ptr<MusicStream> music_stream_;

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
