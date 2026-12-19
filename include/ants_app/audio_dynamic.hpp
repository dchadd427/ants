#pragma once

// Steam v1 Dynamic Audio Engine types, pure spatial/attenuation DSP math, multi-variant
// no-repeat ring buffer, biome detection, and adaptive music routing (Issue #430).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

/// Steam v1 sound cue identifiers (mirrors ants::sim::SoundID including Steam v1 cues 91..101).
namespace SoundId {
    using namespace ants::sim::SoundID;
}

inline constexpr float kMaxStereoPan3D = 0.85f;
inline constexpr float kMinCameraZoom3D = 0.05f;
inline constexpr float kMaxCameraZoom3D = 16.0f;
inline constexpr float kDefaultPitchVariationMin = 0.94f;
inline constexpr float kDefaultPitchVariationMax = 1.06f;
inline constexpr uint32_t kFinalMinuteMusicThresholdMs = 60000u;

/// Per-cue subtle pitch resampling and gain variance bounds for organic non-robotic SFX playback.
struct SfxVariationProfile {
    float pitch_min{1.0f};
    float pitch_max{1.0f};
    float gain_min{1.0f};
    float gain_max{1.0f};

    constexpr bool has_variation() const noexcept {
        return pitch_min != 1.0f || pitch_max != 1.0f || gain_min != 1.0f || gain_max != 1.0f;
    }
};

/// Returns the default subtle pitch/gain variation profile for a sound cue.
/// Repeated gameplay actions (clicks, harvests, hits, footsteps/bumps, splashes, cliff/platform/lava/emotes)
/// vary subtly within ~0.94..1.06x pitch and ~0.93..1.04x gain, while critical alerts, countdowns, chimes,
/// fanfares, and unit voice lines default to exact 1.0x pitch and gain.
SfxVariationProfile default_sfx_variation_profile(uint32_t sound_id) noexcept;

/// Clean deterministic no-immediate-repeat ring buffer per SoundID.
/// Avoids immediate repeats for N >= 2 variants and avoids the last 2 selections for N >= 3 variants.
struct VariantRingBuffer {
    static constexpr size_t kHistoryCapacity = 4u;
    std::array<uint16_t, kHistoryCapacity> history{};
    uint8_t count{0u};
    uint8_t write_pos{0u};
    uint16_t last_picked{0u};

    void reset() noexcept {
        history.fill(0u);
        count = 0u;
        write_pos = 0u;
        last_picked = 0u;
    }

    size_t pick_next(size_t variant_count, uint32_t& rng_state) noexcept;
};

/// 3D orthographic/closeup camera listener state in world tiles (+X east, +Z south).
struct Listener3DState {
    float center_x_tiles{0.0f};
    float center_z_tiles{0.0f};
    float zoom{1.0f};
    float half_w_tiles{12.0f};
    float half_h_tiles{8.0f};
};

/// Map soundscape biome classification for ambient beds and biome music routing.
enum class AudioBiome : uint8_t {
    None = 0,
    Backyard = 1,
    GrandCanyon = 2,
    Volcano = 3
};

/// High-level music routing targets for menus, per-biome gameplay, and post-match stingers/themes.
enum class MusicRoute : uint8_t {
    Menu = 0,
    Backyard = 1,
    GrandCanyon = 2,
    Volcano = 3,
    Victory = 4,
    Defeat = 5
};

/// Adaptive match music intensity tiers.
enum class MusicIntensity : uint8_t {
    Calm = 0,
    Combat = 1,
    FinalMinute = 2
};

/// True for UI, countdown, score, fanfare, tactical ping, and critical base/volcano warning cues
/// that must remain clear and un-muffled even when the 3D camera is zoomed wide out.
bool is_critical_unattenuated_cue(uint32_t sound_id) noexcept;

/// Computes smooth C1 stereo pan in [-0.85, +0.85] from horizontal world-tile offset relative to camera view width.
float compute_stereo_pan_3d(float world_x_tiles, float listener_x_tiles, float half_w_tiles) noexcept;

/// Computes textbook equal-power stereo gains (L^2 + R^2 == 1.0) for pan clamped to [-0.85, +0.85].
void equal_power_pan_gains(float pan, float& out_left, float& out_right) noexcept;

/// Computes smooth monotonic camera zoom gain curve across [0.05x, 16.0x]:
/// gently attenuated when zoomed wide out, 1.0 at 1.0x, and crisp intimate presence up to 16x close-up.
float compute_zoom_attenuation_3d(float zoom) noexcept;

/// Computes smooth radial world-space distance attenuation in tiles around the 3D camera center.
float compute_distance_attenuation_3d(float dx_tiles, float dz_tiles, float zoom) noexcept;

/// Computes combined 3D world-space stereo channel gains (equal-power pan * zoom presence * radial distance * base_gain).
/// Critical warning cues placed in world space bypass wide-zoom muffling so tactical alerts never get lost.
void compute_spatial_3d_gains(const Listener3DState& listener,
                              float world_x_tiles,
                              float world_z_tiles,
                              uint32_t sound_id,
                              float base_gain,
                              float& out_left,
                              float& out_right,
                              float* out_pan = nullptr) noexcept;

/// Auto-detects the map biome (Backyard, GrandCanyon, Volcano) from LevelData, canyon grid flag, and map filename.
AudioBiome detect_map_biome(const ants::assets::LevelData& level,
                            bool grid_is_canyon,
                            const std::string& map_path = "") noexcept;

/// Maps an active gameplay AudioBiome to its corresponding MusicRoute.
MusicRoute music_route_for_biome(AudioBiome biome) noexcept;

/// Returns true if a simulation sound ID represents active combat/raid escalation and outputs its heat impulse.
bool is_combat_escalation_cue(uint32_t sound_id, float& out_impulse) noexcept;

/// Canonical cue name for a SoundID (e.g. "cliff_fall" for SoundId::CliffFall), or "" if unnamed.
const char* sound_cue_name(uint32_t sound_id) noexcept;

/// Looks up a SoundID by canonical or legacy cue name (case-insensitive, without extension or _vN suffix).
bool lookup_cue_sound_id(std::string_view cue_name, uint32_t& out_sound_id) noexcept;

/// Parses a standalone WAV filename ("sound_066_harvest.wav", "sound_066_harvest_v2.wav", "harvest_v3.wav",
/// "cliff_fall.wav", "cliff_fall_v1.wav", etc.) into its SoundID and variant sort order (0 = base, 1..N = _v1.._vN).
bool parse_sfx_wav_filename(const std::string& filename,
                            uint32_t& out_sound_id,
                            uint32_t& out_variant_order) noexcept;

}  // namespace ants::app
