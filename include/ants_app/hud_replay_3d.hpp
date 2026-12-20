#pragma once

// Modern 3D Replay & Live Spectate Control Dock + YouTube "Most Replayed"-style Activity Scrubber Graph.
// 100% procedural obsidian-and-gold glass rendering (zero 1998 sprite reuse), pure hit-testing & layout model
// so unit tests verify curve generation, peak detection, scrubbing, and player action lock pills without a window.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "ants_app/auto_camera.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/replay_view.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_replay/match_stats.hpp"
#include "ants_replay/replay.hpp"

namespace ants::app::hud_3d {

/// One time bucket of replay/live match intensity used to build the smooth activity curve.
struct ActivityBucket {
    uint32_t deaths{0};
    uint32_t bombs{0};
    uint32_t thefts{0};
    uint32_t fires{0};
    uint32_t hits{0};
    uint32_t captures{0};    // food banked / score rises
    uint32_t orders{0};      // player commands (attack/special/move/hatch)
    float raw_weight{0.0f};
    float smoothed{0.0f};
    float normalized{0.0f};  // [0.0f, 1.0f] perceptual height after smoothing + power curve
};

/// A detected peak along the activity curve (biggest skirmishes, kills, bombs, steals).
struct ActivityPeak {
    float fraction{0.0f};    // [0.0f, 1.0f] along match timeline
    float height{0.0f};      // [0.0f, 1.0f] normalized intensity
    uint32_t seconds{0};
    std::string summary;
};

/// Smooth YouTube "Most Replayed"-style activity area curve above the playhead scrubber.
/// Uses the AutoCamera event weights (death 14, bomb 10, theft 6, fire 5, hit 2, capture 2, order 1.25),
/// a [3, 2, 1] smoothing kernel, perceptual compression (pow(v/peak, 0.8)), and Fritsch-Carlson
/// monotone cubic Hermite interpolation so peaks render as lush, zero-overshoot rolling hills.
class ReplayActivityCurve {
public:
    static constexpr uint32_t kBaseBucketSeconds = 5u;
    static constexpr size_t kMaxBuckets = 240u;
    static constexpr uint32_t kTurnsPerSecond = 20u;
    static constexpr float kPower = 0.8f;

    static constexpr float kWeightDeath = AutoCamera::kDeath;     // 14.0f
    static constexpr float kWeightBomb = AutoCamera::kBomb;       // 10.0f
    static constexpr float kWeightTheft = AutoCamera::kTheft;     // 6.0f
    static constexpr float kWeightFire = AutoCamera::kFire;       // 5.0f
    static constexpr float kWeightHit = AutoCamera::kHit;         // 2.0f
    static constexpr float kWeightCapture = AutoCamera::kBank;    // 2.0f
    static constexpr float kWeightOrder = 1.25f;

    ReplayActivityCurve() = default;

    /// Builds a full-fidelity activity curve from MatchStats (combat, deaths, bombs, thefts, fires, hits, captures)
    /// optionally enriched with command/order intensity from the Replay.
    static ReplayActivityCurve from_match_stats(const replay::MatchStats& stats,
                                                const replay::Replay* replay = nullptr);

    /// Builds an instant (<1 ms) preliminary activity curve directly from Replay commands (orders) before the
    /// full StatsPlayback simulation pass completes.
    static ReplayActivityCurve from_commands(const replay::Replay& replay);

    /// Builds a normalized smooth curve directly from pre-aggregated buckets (pure factory for unit tests).
    static ReplayActivityCurve from_buckets(std::vector<ActivityBucket> buckets,
                                            uint32_t total_turns,
                                            uint32_t bucket_seconds = kBaseBucketSeconds);

    bool empty() const noexcept { return buckets_.empty() || peak_smoothed_ <= 0.0f; }
    void clear() noexcept;
    bool has_full_stats() const noexcept { return full_stats_; }
    uint32_t bucket_seconds() const noexcept { return bucket_seconds_; }
    uint32_t total_turns() const noexcept { return total_turns_; }
    uint32_t total_seconds() const noexcept { return total_seconds_; }
    uint64_t signature() const noexcept { return signature_; }
    const std::vector<ActivityBucket>& buckets() const noexcept { return buckets_; }

    /// Evaluates the smooth Fritsch-Carlson monotone cubic curve height in [0.0f, 1.0f] at `fraction` in [0, 1].
    float evaluate(float fraction) const noexcept;

    /// Finds the highest well-separated local action peaks across the timeline (for subtle peak highlights).
    std::vector<ActivityPeak> find_peaks(size_t max_peaks = 4u,
                                         float min_height = 0.62f,
                                         float min_separation = 0.08f) const;

    /// Formats a hover/scrub tooltip such as "2:41 · 3 kills, 1 bomb" or "0:45 · 6 orders" or "0:10 · quiet".
    std::string tooltip_at(float fraction) const;

    /// Formats whole seconds as "m:ss" (or "h:mm:ss" when >= 1 hour).
    static std::string format_clock(uint32_t seconds);

    /// Computes bucket duration (5s, 10s, 20s, ...) and bucket count <= kMaxBuckets matching the web activity timeline formula.
    static void compute_shape(uint32_t total_seconds, uint32_t& out_bucket_seconds, size_t& out_bucket_count) noexcept;

private:
    void finalize(uint32_t total_turns, uint32_t bucket_seconds, bool full_stats);

    std::vector<ActivityBucket> buckets_;
    std::vector<float> xs_;
    std::vector<float> ys_;
    std::vector<float> slopes_;
    uint32_t bucket_seconds_{kBaseBucketSeconds};
    uint32_t total_turns_{0};
    uint32_t total_seconds_{0};
    float peak_smoothed_{0.0f};
    uint64_t signature_{0};
    bool full_stats_{false};
};

/// Read-only snapshot handed each frame to the native 3D Replay / Live Spectate dock.
struct ReplayDockState {
    bool visible{false};
    bool is_live{false};
    bool at_live_edge{false};
    ReplayState state{ReplayState::None};
    uint32_t turn{0};
    uint32_t total_turns{0};
    uint32_t limit_turns{0};
    uint32_t jump_target{0};
    int jump_percent{0};
    int speed_100{100};
    FollowTarget follow_target{FollowTarget::Auto};
    bool camera_locked{false};
    int vision_seat{kReplayVisionAll};
    bool match_has_fog{false};
    bool fog_of_war_enabled{false};
    uint8_t roster_mask{0x0F};
    std::array<std::string, 4> team_names{};
    const ReplayActivityCurve* activity{nullptr};

    bool show_vision_controls() const noexcept {
        return fog_of_war_enabled || match_has_fog;
    }
};

/// User interaction emitted by the 3D Replay / Live Spectate dock back to Application.
enum class ReplayDockCommandKind : uint8_t {
    None = 0,
    TogglePause,
    Restart,
    SeekTurn,
    JumpRelativeSec,
    SetSpeed100,
    JumpToLive,
    SetFollowTarget,
    ToggleCameraLock,
    SetVisionSeat,
};

struct ReplayDockCommand {
    ReplayDockCommandKind kind{ReplayDockCommandKind::None};
    int value{0};
};

/// Computed pixel rectangles for every interactive element inside the 3D Replay / Live Spectate dock.
struct ReplayDockLayout {
    static constexpr std::array<int, 5> kSpeeds100 = {{50, 100, 200, 400, 800}};

    LayoutRect panel{};
    LayoutRect badge{};
    LayoutRect btn_free{};
    LayoutRect btn_auto{};
    LayoutRect btn_lock{};
    std::array<LayoutRect, 4> btn_players{};
    LayoutRect vision_label{};
    LayoutRect btn_vision_all{};
    std::array<LayoutRect, 4> btn_vision_players{};
    LayoutRect activity_area{};
    LayoutRect scrubber_rail{};
    LayoutRect scrubber_hit{};
    LayoutRect btn_rewind{};
    LayoutRect btn_play{};
    LayoutRect btn_forward{};
    LayoutRect clock_rect{};
    std::array<LayoutRect, 5> btn_speeds{};

    static ReplayDockLayout compute(const LayoutRect& dock_bounds,
                                    uint8_t roster_mask,
                                    bool is_live,
                                    bool fog_of_war_enabled = false) noexcept;
};

/// Interactive controller + 100% procedural obsidian-and-gold renderer for the 3D Replay & Live Spectate dock.
class ReplayDock3D {
public:
    ReplayDock3D() = default;

    void reset() noexcept;
    void set_custom_team_colors(const CustomTeamColors& colors) noexcept { custom_team_colors_ = colors; }
    const CustomTeamColors& custom_team_colors() const noexcept { return custom_team_colors_; }
    void set_bounds(const LayoutRect& bounds,
                    uint8_t roster_mask,
                    bool is_live,
                    bool fog_of_war_enabled = false) noexcept;
    const ReplayDockLayout& layout() const noexcept { return layout_; }

    bool shields_point(int32_t x, int32_t y) const noexcept;
    bool is_captured() const noexcept { return pressed_ != Control::None || scrubbing_; }
    bool is_scrubbing() const noexcept { return scrubbing_; }
    bool is_scrub_hovered() const noexcept { return scrub_hovered_; }
    void cancel_press() noexcept;

    /// Returns true if the pointer event was consumed by the dock; populates `out_cmd` when an action fires.
    bool handle_mouse_down(int32_t x, int32_t y, uint8_t button,
                           const ReplayDockState& state, ReplayDockCommand& out_cmd) noexcept;
    bool handle_mouse_up(int32_t x, int32_t y, uint8_t button,
                         const ReplayDockState& state, ReplayDockCommand& out_cmd) noexcept;
    bool handle_mouse_motion(int32_t x, int32_t y,
                             const ReplayDockState& state, ReplayDockCommand& out_cmd) noexcept;

    void render(IRenderer& renderer, const ReplayDockState& state, uint32_t now_ms) const;

private:
    enum class Control : uint8_t {
        None = 0,
        Free,
        Auto,
        Lock,
        Player0,
        Player1,
        Player2,
        Player3,
        VisionAll,
        VisionPlayer0,
        VisionPlayer1,
        VisionPlayer2,
        VisionPlayer3,
        Rewind,
        Play,
        Forward,
        Speed0,
        Speed1,
        Speed2,
        Speed3,
        Speed4,
        Scrubber,
    };

    Control hit_control(int32_t x, int32_t y, uint8_t roster_mask, bool show_vision) const noexcept;
    LayoutRect control_rect(Control ctrl) const noexcept;
    float fraction_for_x(int32_t x) const noexcept;
    uint32_t turn_for_fraction(float frac, const ReplayDockState& state) const noexcept;

    struct ActivityCache {
        uint64_t curve_sig{0};
        int32_t curve_w{0};
        int32_t curve_h{0};
        int32_t curve_scale{0};
        std::vector<float> y_curve;
        std::vector<float> inv_norm;
        std::vector<ActivityPeak> peaks;

        uint64_t frame_hash{0};
        uint64_t revision{0};
        int32_t tex_w{0};
        int32_t tex_h{0};
        std::vector<uint8_t> rgba;
    };
    struct IconCache {
        uint64_t key{0};
        uint64_t revision{0};
        int32_t size{0};
        std::vector<uint8_t> rgba;
    };

    ReplayDockLayout layout_{};
    CustomTeamColors custom_team_colors_{};
    Control hovered_{Control::None};
    Control pressed_{Control::None};
    bool scrubbing_{false};
    bool scrub_hovered_{false};
    float scrub_hover_frac_{0.0f};
    uint32_t scrub_preview_turn_{0u};
    mutable ActivityCache activity_cache_{};
    mutable std::array<IconCache, 18> icon_cache_{};
};

}  // namespace ants::app::hud_3d
