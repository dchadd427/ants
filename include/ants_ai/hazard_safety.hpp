#pragma once

// Post-kill and idle hazard-edge repositioning for non-Swimmer ants (Issue #100):
//
// When a non-Swimmer ant finishes a kill or stands idle within 1..2 tiles (Chebyshev) of a lethal environmental
// hazard — unbridged water (one-tap knockback drown), planted bombs/mines (2 HP + 4-tile blast), or fire walls
// (burn + knockback; Fire Ants are immune to fire) — it steps back 2..3 tiles onto nearby safe inland ground
// instead of camping on the hazard edge.
//
// Shared helpers serve both 187 mode (BrawlTask) and Highest Score mode (HazardSafetyTask in StandardBot).
// Everything is read from BotView, uses deterministic integer math and ordered containers, and issues only
// ordinary GroupMove orders.

#include <cstdint>
#include <map>
#include <set>
#include <utility>

#include "ants_ai/bot_view.hpp"
#include "ants_ai/tactics.hpp"
#include "ants_ai/tasks.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

/// Universal combat target-eligibility filter (combat_system.cpp CanBeAttackedFrom): no ant — not even a Swimmer —
/// can attack a submerged ant or initiate melee from unbridged water.
inline bool ant_submerged(const BotView& v, const AntView& a) noexcept {
    if (a.state == sim::UnitState::Swimming || a.state == sim::UnitState::DivingInWater ||
        a.state == sim::UnitState::ExitingWater || a.state == sim::UnitState::Drowning) {
        return true;
    }
    if (v.has_grid() && v.grid().in_bounds(a.tile) &&
        v.grid().terrain_class_at(a.tile) == sim::movement::kTerrainWater &&
        !v.grid().get_cell(a.tile).has_completed_bridge()) {
        return true;
    }
    return false;
}

using ReservedTiles = std::set<std::pair<int32_t, int32_t>>;

/// Chebyshev distance from a hazard tile considered a dangerous edge (1..2 tiles).
inline constexpr int32_t kHazardDangerDist = 2;
/// Target minimum Chebyshev clearance from hazards for a safe inland tile (at least 3 tiles clear when available).
inline constexpr int32_t kHazardSafeDist = 3;
/// Bounded BFS search radius (steps) around the ant when looking for a safe inland tile.
inline constexpr int32_t kHazardSearchRadius = 5;

/// True when `tile` is an environmental hazard for an ant of `ant_type`:
/// unbridged water, any bomb/mine, or (for non-Fire ants) a fire wall. Always false for Swimmers.
bool is_hazard_tile(const sim::Grid& grid, sim::TileCoord tile, sim::AntType ant_type) noexcept;

/// Minimum Chebyshev distance from `pos` to any hazard tile for `ant_type`, capped at `max_radius + 1` if none
/// lies within `max_radius`. Always returns `max_radius + 1` for Swimmers.
int32_t nearest_hazard_dist(const sim::Grid& grid, sim::TileCoord pos, sim::AntType ant_type, int32_t max_radius = kHazardSafeDist) noexcept;

/// True when a non-Swimmer ant at `pos` stands within kHazardDangerDist (1..2 tiles) of water, bombs/mines, or fire.
bool on_hazard_edge(const sim::Grid& grid, sim::TileCoord pos, sim::AntType ant_type) noexcept;

/// Bounded deterministic 8-neighbor BFS for a nearby safe inland tile for `ant` to step back onto (2..3 tiles clear
/// of water edges, bombs, and fire when reachable, or strictly safer on narrow strips). Avoids power-ups, bridges,
/// hazards, occupied tiles, and tiles in `reserved`. Returns {-1, -1} if no safer tile is reachable.
sim::TileCoord find_safe_inland_tile(const BotView& view,
                                     uint8_t seat,
                                     const AntView& ant,
                                     const ReservedTiles& reserved,
                                     int32_t search_radius = kHazardSearchRadius);

/// Strategic self-sacrifice when completely trapped behind a blocking bomb (Issue #100 / POPcOrN):
/// Runs a safe-ground flood fill (treating all bombs, fire, and water as walls) from `ant.tile`. If `ant` has
/// low HP (<= 4, too hurt to survive/clear normally), zero reachable path to its own enterable hill, any remaining
/// food pile, any non-ally enemy ant, or any power-up, and there is a non-own/non-allied bomb on the boundary of
/// its trapped pocket, returns the best blocking bomb tile to detonate (clearing the corridor and/or freeing a
/// fresh egg respawn at home). Returns {-1, -1} if not trapped or no detonable blocking bomb exists.
sim::TileCoord find_trapped_bomb_sacrifice(const BotView& view, uint8_t seat, const AntView& ant);

/// Highest-Score task: repositions post-kill and idle unclaimed non-Swimmer ants off hazard edges onto safe inland
/// ground, and breaks trapped-behind-bomb softlocks via strategic self-sacrifice. Runs after HarvestTask so it never
/// steals harvesters or active combat/utility units.
class HazardSafetyTask final : public Task {
public:
    HazardSafetyTask(TaskId id, Tactics& tactics) : Task(id), tactics_(tactics) {}
    const char* name() const noexcept override { return "hazard-safety"; }
    void step(TaskContext& context) override;
    void on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) override;
    void finish(AntLedger& ledger) override;

    // ---- for the tests and reports ----
    uint32_t repositions() const noexcept { return repositions_; }
    uint32_t post_kill_repositions() const noexcept { return post_kill_repositions_; }
    uint32_t sacrifices() const noexcept { return sacrifices_; }

private:
    static constexpr uint64_t kPending = ~uint64_t{0};
    struct Job {
        sim::TileCoord dest{-1, -1};
        uint64_t decided{0};
        uint64_t sent{kPending};
        bool post_kill{false};
        bool sacrifice{false};
    };
    struct IdleTrack {
        sim::TileCoord tile{-1, -1};
        uint64_t since{0};
    };

    void release_all(TaskContext& context);

    Tactics& tactics_;
    std::map<uint32_t, sim::TileCoord> prev_enemies_;   // enemy ant id -> last seen tile (for post-kill detection)
    std::set<uint32_t> prev_attacking_;                 // own ant ids seen in Attacking state on previous look
    std::map<uint32_t, uint64_t> post_kill_;            // own ant id -> tick when a nearby enemy died
    std::map<uint32_t, IdleTrack> idle_since_;          // unclaimed idle own ant -> where and since when (for trapped-bomb detection)
    std::map<uint32_t, Job> jobs_;                      // active step-back or sacrifice moves claimed by this task
    std::map<uint32_t, uint64_t> cooldown_;             // ant id -> earliest tick for next reposition/sacrifice attempt
    uint32_t repositions_{0};
    uint32_t post_kill_repositions_{0};
    uint32_t sacrifices_{0};
};

}  // namespace ants::ai
