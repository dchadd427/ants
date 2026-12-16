#pragma once

#include <cstdint>
#include <map>

#include "ants_ai/tactics.hpp"
#include "ants_ai/tasks.hpp"

namespace ants::ai {

class FightTask;

/// (r4_tactics, Issue #132) Tracks every live engine GroupAttack pursuit issued by the bot and cancels:
///  1. Orphaned "zombie" chases left running in the engine after a task released an ant without overriding its order.
///  2. Cross-map no-progress chases where a faster enemy (e.g. Thief/Fire) kites a defender past the home/anchor leash
///     without taking damage or letting the gap shrink.
class PursuitWatch final {
public:
    explicit PursuitWatch(Tactics& tactics) : tactics_(tactics) {}

    void on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick);
    void step(TaskContext& context, const FightTask& fight);

    uint32_t orphan_stops() const noexcept { return orphan_stops_; }
    uint32_t leash_aborts() const noexcept { return leash_aborts_; }
    size_t active_binds() const noexcept { return binds_.size(); }

private:
    struct Bind {
        sim::TileCoord target_tile{-1, -1};
        uint32_t target{0};
        sim::TileCoord anchor{-1, -1};
        uint64_t tick{0};
        uint8_t target_hp0{0};
        int32_t best_gap{999};
        uint64_t gap_tick{0};
        bool resolved{false};
    };

    Tactics& tactics_;
    std::map<uint32_t, Bind> binds_;
    uint32_t orphan_stops_{0};
    uint32_t leash_aborts_{0};
};

}  // namespace ants::ai
