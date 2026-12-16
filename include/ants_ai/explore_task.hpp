#pragma once

// Fog-of-War scouting task (Issue #74): when Fog of War is enabled, dispatches idle/spare ants to
// sweep Unexplored (0) frontier tiles and stale Shroud (1) sectors so bots discover food piles,
// power-ups, flower droppers, and enemy anthills without ever peeking past their visibility grid.
// Zero-op when BotView::fog_of_war() is false.

#include <cstdint>
#include <map>
#include <vector>

#include "ants_ai/tasks.hpp"

namespace ants::ai {

class ExploreTask {
public:
    explicit ExploreTask(TaskId id) noexcept : id_(id) {}

    void step(TaskContext& context);
    void on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick);

    uint32_t orders_issued() const noexcept { return orders_issued_; }
    size_t active_scouts() const noexcept { return scouts_.size(); }

private:
    struct ScoutJob {
        sim::TileCoord target{};
        sim::TileCoord last_tile{};
        uint64_t assigned_tick{0};
        uint64_t moved_tick{0};
        uint64_t last_order_tick{0};
    };

    sim::TileCoord pick_target(const TaskContext& context, const AntView& ant,
                               const std::vector<sim::TileCoord>& taken_targets) const;

    TaskId id_{0};
    std::map<uint32_t, ScoutJob> scouts_;                       // ant id -> active scouting target
    std::map<std::pair<int32_t, int32_t>, uint64_t> cooled_;    // (sector_x, sector_y) -> cooldown until tick
    uint32_t orders_issued_{0};
};

}  // namespace ants::ai
