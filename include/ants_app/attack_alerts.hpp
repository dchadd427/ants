#pragma once

// Client-only minimap under-attack alert tracker and Spacebar jump-to-alert state (Issue #239).
// Observes confirmed WorldState strictly through visible/allied state (zero Fog of War leak, zero
// ants_sim / replay / state-hash impact). Coalesces nearby alerts, rate-limits audio cues, keeps
// recent alerts in a bounded recency ring for Spacebar camera jumping/cycling, and drives smooth
// expanding minimap pulse animations in both 3D modern and classic 2D minimaps.

#include "ants_sim/sim_engine.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ants::app {

// Custom synthesized under-attack tactical radar alert sound ID (44.1 kHz 16-bit PCM in AudioMixer).
inline constexpr uint32_t kAttackAlertSoundBase = 10201u;
inline constexpr uint32_t kAttackAlertSoundId = kAttackAlertSoundBase + 0u;

inline constexpr size_t kMaxAttackAlerts = 4u;
inline constexpr uint64_t kAttackAlertRetentionMs = 8000u;      // Kept in Spacebar jump ring for 8s
inline constexpr uint64_t kAttackAlertPulseDurationMs = 3500u;  // Visible minimap pulse lasts 3.5s
inline constexpr uint64_t kAttackAlertAudioCooldownMs = 3000u;  // Minimum gap between audio cues
inline constexpr uint64_t kAttackAlertCycleWindowMs = 2500u;    // Repeated Spacebar within 2.5s cycles alerts
inline constexpr int32_t kAttackAlertCoalesceTiles = 6;         // Coalesce alerts within 6 tiles
inline constexpr int32_t kAttackAlertCoalescePx = kAttackAlertCoalesceTiles * 32;
inline constexpr int32_t kAttackAlertHillFireMarginTiles = 2;   // Hostile fire within 2 tiles of own/allied hill
inline constexpr uint32_t kAttackAlertJumpTicks = 10u;          // Tick-jump threshold (catch-up / rejoin reset)

/// True when screen pixel `(sx, sy)` falls inside the active camera viewport box `(view_x, view_y, view_w, view_h)`.
inline bool is_screen_point_in_viewport_box(int32_t sx, int32_t sy,
                                            int32_t view_x, int32_t view_y,
                                            int32_t view_w, int32_t view_h) noexcept {
    if (view_w <= 0 || view_h <= 0) return false;
    return sx >= view_x && sx < view_x + view_w &&
           sy >= view_y && sy < view_y + view_h;
}

enum class AttackAlertKind : uint8_t {
    UnitDamaged = 0,  // Own or allied ant took combat, fire, or bomb damage
    HillRaided = 1,   // Own or allied anthill raided by an enemy Thief
    HillFired = 2,    // Hostile fire wall ignited around an own or allied anthill
};

struct AttackAlert {
    uint64_t cluster_id{0};     // Stable ID for this coalesced alert cluster
    int32_t world_x{0};         // World pixel X for minimap pulse and camera centering
    int32_t world_y{0};         // World pixel Y for minimap pulse and camera centering
    uint64_t first_ms{0};       // Continuous wave-phase anchor (prevents stutter during sustained combat)
    uint64_t last_event_ms{0};  // Latest attack timestamp (drives 3.5s pulse fade & 8s retention)
    uint8_t team_id{0};         // Affected friendly or allied team (0..3)
    AttackAlertKind kind{AttackAlertKind::UnitDamaged};
    bool is_ally{false};        // True when alert belongs to an allied teammate rather than local player
};

class AttackAlertTracker {
public:
    void reset() noexcept {
        count_ = 0u;
        seen_ants_.clear();
        seen_hill_fires_.clear();
        next_hill_fires_.clear();
        last_tick_ = 0u;
        have_tick_ = false;
        has_last_audio_ = false;
        last_audio_ms_ = 0u;
        has_last_jump_ = false;
        last_jump_ms_ = 0u;
        last_jump_cluster_id_ = 0u;
        cycle_head_id_ = 0u;
    }

    /// Prunes alerts whose latest attack event is older than `kAttackAlertRetentionMs`.
    void prune(uint64_t now_ms) noexcept {
        size_t keep = 0u;
        for (size_t i = 0u; i < count_; ++i) {
            const AttackAlert& a = alerts_[i];
            const bool expired = (now_ms >= a.last_event_ms) &&
                                 ((now_ms - a.last_event_ms) > kAttackAlertRetentionMs);
            if (!expired) {
                if (keep != i) alerts_[keep] = a;
                ++keep;
            }
        }
        count_ = keep;
    }

    /// Records or coalesces an attack alert at `(world_x, world_y)` and returns true when the
    /// cooldown-throttled audio alert cue should be played (`allow_audio == false` still records
    /// the visual minimap pulse without playing audio or consuming the 3s audio cooldown).
    bool record_alert(int32_t world_x, int32_t world_y, uint8_t team_id, bool is_ally,
                      AttackAlertKind kind, uint64_t now_ms, bool allow_audio = true) noexcept {
        prune(now_ms);

        constexpr int64_t kCoalesceSq =
            static_cast<int64_t>(kAttackAlertCoalescePx) * static_cast<int64_t>(kAttackAlertCoalescePx);

        size_t match_idx = count_;
        int64_t best_dist_sq = kCoalesceSq + 1;
        for (size_t i = 0u; i < count_; ++i) {
            const int64_t dx = static_cast<int64_t>(world_x) - static_cast<int64_t>(alerts_[i].world_x);
            const int64_t dy = static_cast<int64_t>(world_y) - static_cast<int64_t>(alerts_[i].world_y);
            const int64_t d2 = dx * dx + dy * dy;
            if (d2 <= kCoalesceSq && d2 < best_dist_sq) {
                best_dist_sq = d2;
                match_idx = i;
            }
        }

        if (match_idx < count_) {
            AttackAlert updated = alerts_[match_idx];
            const bool pulse_finished = (now_ms < updated.last_event_ms) ||
                                        ((now_ms - updated.last_event_ms) >= kAttackAlertPulseDurationMs);
            if (pulse_finished) {
                updated.first_ms = now_ms;
            }
            updated.world_x = world_x;
            updated.world_y = world_y;
            updated.last_event_ms = now_ms;
            updated.team_id = team_id;
            updated.is_ally = is_ally;
            if (kind != AttackAlertKind::UnitDamaged || updated.kind == AttackAlertKind::UnitDamaged) {
                updated.kind = kind;
            }
            for (size_t j = match_idx; j > 0u; --j) {
                alerts_[j] = alerts_[j - 1u];
            }
            alerts_[0] = updated;
        } else {
            const size_t new_count = std::min<size_t>(count_ + 1u, kMaxAttackAlerts);
            for (size_t j = new_count - 1u; j > 0u; --j) {
                alerts_[j] = alerts_[j - 1u];
            }
            AttackAlert fresh{};
            fresh.cluster_id = ++next_cluster_id_;
            fresh.world_x = world_x;
            fresh.world_y = world_y;
            fresh.first_ms = now_ms;
            fresh.last_event_ms = now_ms;
            fresh.team_id = team_id;
            fresh.kind = kind;
            fresh.is_ally = is_ally;
            alerts_[0] = fresh;
            count_ = new_count;
        }

        if (!allow_audio) {
            return false;
        }

        const bool audio_ready = !has_last_audio_ ||
                                 (now_ms >= last_audio_ms_ &&
                                  (now_ms - last_audio_ms_) >= kAttackAlertAudioCooldownMs);
        if (audio_ready) {
            has_last_audio_ = true;
            last_audio_ms_ = now_ms;
            return true;
        }
        return false;
    }

    /// Inspects one confirmed simulation tick for attacks on own or allied ants and hills.
    /// Strictly uses visible/allied state (zero FoW peeking). Returns true if an audio alert cue should play.
    bool on_tick(const sim::WorldState& world, uint32_t tick, uint64_t now_ms, uint8_t local_team) {
        return on_tick(world, tick, now_ms, local_team, [](int32_t, int32_t) noexcept { return false; });
    }

    /// Camera-aware overload: always records visual minimap pulses when `Attack Alerts` is enabled,
    /// while suppressing the audio cue (`should_play_audio = false`) whenever `is_in_camera_viewport(wx, wy)`
    /// reports the action is already inside the player's active camera viewport box.
    template <typename InCameraFn>
    bool on_tick(const sim::WorldState& world, uint32_t tick, uint64_t now_ms, uint8_t local_team,
                 InCameraFn&& is_in_camera_viewport) {
        const bool jump = have_tick_ && (tick < last_tick_ || (tick - last_tick_) > kAttackAlertJumpTicks);
        if (jump) {
            reset();
        }
        const bool baseline = !have_tick_;
        have_tick_ = true;
        last_tick_ = tick;
        prune(now_ms);

        if (local_team >= sim::MAX_PLAYERS || world.width == 0u || world.height == 0u) {
            return false;
        }

        const auto is_friendly = [&](uint8_t team) noexcept -> bool {
            return team < sim::MAX_PLAYERS && (team == local_team || world.are_allies(local_team, team));
        };

        const int32_t map_w = static_cast<int32_t>(world.width);
        const int32_t map_h = static_cast<int32_t>(world.height);
        const int32_t max_px_x = std::max<int32_t>(0, map_w * 32 - 1);
        const int32_t max_px_y = std::max<int32_t>(0, map_h * 32 - 1);
        const auto clamp_x = [&](int32_t x) noexcept -> int32_t { return std::clamp(x, 0, max_px_x); };
        const auto clamp_y = [&](int32_t y) noexcept -> int32_t { return std::clamp(y, 0, max_px_y); };

        bool should_play_audio = false;

        // 1. Own/allied ant HP damage (combat melee, fire wall blast, bomb explosion/dud)
        //    + enemy Thief raids starting on own/allied anthills.
        for (const sim::AntSnapshot& a : world.ants) {
            if (a.id >= kMaxIds) continue;
            if (a.id >= seen_ants_.size()) {
                seen_ants_.resize(std::max<size_t>(static_cast<size_t>(a.id) + 1u, seen_ants_.size() * 2u));
            }
            SeenAnt& prev = seen_ants_[a.id];
            const bool friendly = is_friendly(a.player_id);

            if (!baseline) {
                if (friendly && prev.known && a.hp < prev.hp) {
                    const int32_t ax = clamp_x(a.px);
                    const int32_t ay = clamp_y(a.py);
                    const bool allow_audio = !is_in_camera_viewport(ax, ay);
                    if (record_alert(ax, ay, a.player_id,
                                     a.player_id != local_team, AttackAlertKind::UnitDamaged, now_ms, allow_audio)) {
                        should_play_audio = true;
                    }
                } else if (!friendly &&
                           a.action == sim::AntUnit::kActionRaid &&
                           (!prev.known || prev.action != sim::AntUnit::kActionRaid) &&
                           is_friendly(a.target_team_id) &&
                           (!world.fog_of_war_enabled || world.is_tile_visible(a.tile_x, a.tile_y))) {
                    int32_t hx = clamp_x(a.px);
                    int32_t hy = clamp_y(a.py);
                    for (const auto& hill : world.anthills) {
                        if (hill.team_id == a.target_team_id) {
                            hx = clamp_x(static_cast<int32_t>(hill.x) * 32 + 64);
                            hy = clamp_y(static_cast<int32_t>(hill.y) * 32 + 64);
                            break;
                        }
                    }
                    const bool allow_audio = !is_in_camera_viewport(hx, hy);
                    if (record_alert(hx, hy, a.target_team_id, a.target_team_id != local_team,
                                     AttackAlertKind::HillRaided, now_ms, allow_audio)) {
                        should_play_audio = true;
                    }
                }
            }

            prev = SeenAnt{a.hp, a.action, true};
        }

        // 2. Hostile fire walls newly lit around own or allied anthills (strictly visible tiles).
        next_hill_fires_.clear();
        const size_t expected_cells = static_cast<size_t>(world.width) * static_cast<size_t>(world.height);
        if (world.cells.size() == expected_cells) {
            for (const auto& hill : world.anthills) {
                if (!is_friendly(hill.team_id)) continue;
                const int32_t x0 = std::max<int32_t>(0, static_cast<int32_t>(hill.x) - kAttackAlertHillFireMarginTiles);
                const int32_t x1 = std::min<int32_t>(map_w - 1, static_cast<int32_t>(hill.x) + 3 + kAttackAlertHillFireMarginTiles);
                const int32_t y0 = std::max<int32_t>(0, static_cast<int32_t>(hill.y) - kAttackAlertHillFireMarginTiles);
                const int32_t y1 = std::min<int32_t>(map_h - 1, static_cast<int32_t>(hill.y) + 3 + kAttackAlertHillFireMarginTiles);
                for (int32_t ty = y0; ty <= y1; ++ty) {
                    const size_t row_off = static_cast<size_t>(ty) * static_cast<size_t>(world.width);
                    for (int32_t tx = x0; tx <= x1; ++tx) {
                        const sim::TileCell& cell = world.cells[row_off + static_cast<size_t>(tx)];
                        if (cell.interactive_id != sim::TILE_FIREWALL) continue;
                        if (cell.interactive_owner >= sim::MAX_PLAYERS || is_friendly(cell.interactive_owner)) continue;
                        if (world.fog_of_war_enabled && !world.is_tile_visible(tx, ty)) continue;

                        const uint32_t tile_key = static_cast<uint32_t>(ty) * world.width + static_cast<uint32_t>(tx);
                        if (std::find(next_hill_fires_.begin(), next_hill_fires_.end(), tile_key) == next_hill_fires_.end()) {
                            next_hill_fires_.push_back(tile_key);
                            if (!baseline &&
                                std::find(seen_hill_fires_.begin(), seen_hill_fires_.end(), tile_key) == seen_hill_fires_.end()) {
                                const int32_t fx = clamp_x(tx * 32 + 16);
                                const int32_t fy = clamp_y(ty * 32 + 16);
                                const bool allow_audio = !is_in_camera_viewport(fx, fy);
                                if (record_alert(fx, fy, hill.team_id, hill.team_id != local_team,
                                                 AttackAlertKind::HillFired, now_ms, allow_audio)) {
                                    should_play_audio = true;
                                }
                            }
                        }
                    }
                }
            }
        }
        seen_hill_fires_.swap(next_hill_fires_);

        return should_play_audio;
    }

    /// Picks the alert target for a Spacebar jump. Returns false if no unexpired alerts exist.
    /// First press (or after > 2.5s, or after a new alert cluster arrives at index 0) jumps to the
    /// most recent alert; repeated presses within 2.5s cycle through recent distinct alert locations.
    bool next_jump_target(uint64_t now_ms, AttackAlert& out) noexcept {
        prune(now_ms);
        if (count_ == 0u) return false;

        const bool within_cycle_window =
            has_last_jump_ &&
            now_ms >= last_jump_ms_ &&
            (now_ms - last_jump_ms_) <= kAttackAlertCycleWindowMs &&
            alerts_[0].cluster_id == cycle_head_id_;

        size_t target_idx = 0u;
        if (within_cycle_window && count_ > 1u) {
            size_t prev_idx = count_;
            for (size_t i = 0u; i < count_; ++i) {
                if (alerts_[i].cluster_id == last_jump_cluster_id_) {
                    prev_idx = i;
                    break;
                }
            }
            if (prev_idx < count_) {
                target_idx = (prev_idx + 1u) % count_;
            } else {
                target_idx = 0u;
                cycle_head_id_ = alerts_[0].cluster_id;
            }
        } else {
            target_idx = 0u;
            cycle_head_id_ = alerts_[0].cluster_id;
        }

        has_last_jump_ = true;
        last_jump_ms_ = now_ms;
        last_jump_cluster_id_ = alerts_[target_idx].cluster_id;
        out = alerts_[target_idx];
        return true;
    }

    size_t count() const noexcept { return count_; }
    bool empty() const noexcept { return count_ == 0u; }
    const AttackAlert& at(size_t i) const noexcept { return alerts_[i]; }

    /// True if any stored alert still has an active expanding minimap pulse ring (`<= 3.5s` since latest event).
    bool has_visible_pulse(uint64_t now_ms) const noexcept {
        for (size_t i = 0u; i < count_; ++i) {
            if (is_pulse_visible(alerts_[i], now_ms)) return true;
        }
        return false;
    }

    static bool is_pulse_visible(const AttackAlert& alert, uint64_t now_ms) noexcept {
        return now_ms >= alert.last_event_ms &&
               (now_ms - alert.last_event_ms) <= kAttackAlertPulseDurationMs;
    }

private:
    static constexpr uint32_t kMaxIds = 1u << 22;

    struct SeenAnt {
        uint16_t hp{0};
        uint8_t action{0};
        bool known{false};
    };

    std::array<AttackAlert, kMaxAttackAlerts> alerts_{};
    size_t count_{0u};
    uint64_t next_cluster_id_{0u};

    std::vector<SeenAnt> seen_ants_;
    std::vector<uint32_t> seen_hill_fires_;
    std::vector<uint32_t> next_hill_fires_;

    uint32_t last_tick_{0u};
    bool have_tick_{false};

    bool has_last_audio_{false};
    uint64_t last_audio_ms_{0u};

    bool has_last_jump_{false};
    uint64_t last_jump_ms_{0u};
    uint64_t last_jump_cluster_id_{0u};
    uint64_t cycle_head_id_{0u};
};

}  // namespace ants::app
