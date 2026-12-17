#pragma once

// Hard-bot real mud-humping across movement tasks (Issue #242):
//
// In the original Ants engine (movement_system.cpp go_to / FUN_0101fc50), re-issuing a HUD-parity GroupMove
// click right after an ant crosses a mud tile boundary snaps the ant to the new tile's centre (up to +16 px
// forward), skipping the second half of the slow mud walk clip (~20-32% faster across mud and bridges, which
// also have terrain class kTerrainMud).
//
// MudHump runs as a post-pass at the end of StandardBot::think (after ReachGuard, RefusalMemory, BombDetour,
// and score_discipline, before SurvivalTask::veto) — and in 187 Brawl mode — emitting 100% HUD-parity
// GroupMove timed chains (Orders::chain) with empirically verified per-type/per-direction tile-crossing gaps:
//   * Newly proposed movement orders (harvesting, food hauling, raiding, chasing at range, scouting, retreating)
//     whose engine A* walk traverses consecutive mud/bridge tiles.
//   * Already-walking ants traversing mud/bridge tiles (including engine auto-haul home after a bite and engine
//     auto-return to a food pile after banking), synchronized cleanly on tile entry so click 0 never snaps back.
//   * Strictly preserves combat strikes, power-up pickups, special ability casts, GateTask staging, bridges
//     held by BridgeHeadOn/IslandTask, and SurvivalTask 1-HP vetoes, while capping concurrent chains so the
//     Hard token bucket and virtual camera are never starved.

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_view.hpp"
#include "ants_ai/tasks.hpp"
#include "ants_sim/path_planner.hpp"

namespace ants::ai {

struct LevelPlan;

/// Exact empirically verified tick gap between a GroupMove command's application and the first tick at which
/// `pixel_tile(ant)` has crossed into the next tile along `(dx, dy)` when starting from a mud (or bridge) tile
/// (`kTerrainMud`) with zero path-manager queue backlog.
/// Always >= ceil(cross_ms / 50) so the snap is strictly forward (0 premature backward snaps).
uint32_t mud_hump_gap(sim::AntType type, int32_t dx, int32_t dy, bool carrying = false) noexcept;

/// Exact empirically verified tick gap for stepping from `from_terrain` (Grass, Sand, Dirt, or Mud) into a
/// mud/bridge tile along `(dx, dy)`. Allows snapping cleanly right after entering mud from dry land too.
uint32_t mud_step_gap(sim::AntType type, uint8_t from_terrain, int32_t dx, int32_t dy, bool carrying = false) noexcept;

/// Build a 2..5-click HUD-parity timed GroupMove chain (`Orders::chain`) along consecutive mud tiles in the
/// straight/diagonal heading toward `goal` when `ant` stands on mud (used by RetreatTask / ThiefGuardTask).
bool build_straight_mud_hump_chain(const BotView& view, uint8_t seat, const AntView& ant, sim::TileCoord goal,
                                   std::vector<ChainStep>& out_steps);

class MudHump {
public:
    /// Maximum mud-tile hops packed into one timed chain.
    static constexpr size_t kMaxHops = 6;
    /// Maximum concurrent active mud-hump chains per seat so Hard's token bucket never dips into debt.
    static constexpr size_t kMaxConcurrentChains = 1;

    /// Post-pass over `orders` for StandardBot::think (HighestScore and 187 Brawl).
    /// No-op when `plan.mud_hump` is false (Easy, Medium, and `without_score_batch` legacy fixtures).
    void apply(const BotView& view, const LevelPlan& plan, const Profile& profile, const AntLedger& ledger,
               Orders& orders, bool gate_usable = false);

    /// Observe command fate from BotController::on_command and translate chain clicks back to the original
    /// task command on step 0 (so owning tasks know their order was Sent/Filtered/Expired) while suppressing
    /// duplicate task, stall-detector, and refusal-memory notifications on follow-up snap clicks.
    std::vector<sim::Command> handle_command(const sim::Command& command, Bot::Fate fate, uint64_t tick);

    /// Counters for unit tests and benchmarks.
    uint32_t chains_emitted() const noexcept { return chains_emitted_; }
    uint32_t clicks_emitted() const noexcept { return clicks_emitted_; }
    uint32_t order_chains() const noexcept { return order_chains_; }
    uint32_t walking_chains() const noexcept { return walking_chains_; }
    uint32_t carrier_chains() const noexcept { return carrier_chains_; }
    uint32_t chase_reissues() const noexcept { return chase_reissues_; }

private:
    struct Goal {
        sim::CommandType type{sim::CommandType::GroupMove};
        sim::TileCoord tile{-1, -1};
        Priority priority{Priority::Normal};
        uint64_t since{0};
        uint32_t target_ant{0};         // for GroupAttack chases: enemy ant id being pursued
        bool resume_pending{false};     // true when a non-GroupMove order (e.g. GroupAttack) should re-issue after chain
    };

    struct ActiveChain {
        uint32_t ant{0};
        std::vector<sim::TileCoord> tiles;   // expected click tiles in order
        sim::Command original;               // original task command (empty when mid-journey/carrier chain)
        bool has_original{false};
        size_t next_step{0};                 // next expected click index to report from BotController
        uint64_t created_tick{0};
        uint64_t last_sent_tick{0};
        uint64_t expires_tick{0};
        bool active{true};                   // false once broken/expired or all clicks sent
        bool drained{false};                 // true once every step has received its Fate callback
    };

    struct TileTrack {
        sim::TileCoord tile{-1, -1};
        uint64_t entered_tick{0};
    };

    size_t count_active_chains(uint64_t now) const noexcept;
    bool ant_has_active_chain(uint32_t ant, uint64_t now) const noexcept;
    void prune(const BotView& view, uint64_t now);

    std::map<uint32_t, Goal> goals_;
    std::map<uint32_t, TileTrack> tracks_;
    std::map<uint32_t, uint64_t> cooldown_until_;
    std::vector<ActiveChain> chains_;
    sim::PathGridPool pool_;

    // Client-side mirror of this seat's own sent command rate so timed chains never push BotController's bucket into debt.
    int64_t est_tokens_milli_{1000};
    uint64_t last_refill_tick_{0};
    bool budget_initialized_{false};

    uint32_t chains_emitted_{0};
    uint32_t clicks_emitted_{0};
    uint32_t order_chains_{0};
    uint32_t walking_chains_{0};
    uint32_t carrier_chains_{0};
    uint32_t chase_reissues_{0};
};

}  // namespace ants::ai
