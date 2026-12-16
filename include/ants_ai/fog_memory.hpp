#pragma once

// Per-seat Fog-of-War memory for computer players (Issue #74).
//
// Maintains a strictly fog-sanitized copy of the map grid (`sim::Grid`) and its matching `MapInfo`
// derived EXCLUSIVELY from tiles that the seat's deterministic visibility grid (`SimulationEngine::tile_visibility`)
// currently shows in Active Vision (`2`) or previously observed (`1` = Explored Shroud):
//   - Unexplored (0): neutral empty walkable grass; ZERO terrain, obstacle, hill, food, power-up, bomb, or fire data is read.
//   - Active Vision (2): live terrain, obstacles, bridges, food piles/lunchboxes, power-ups, bombs, fire walls, anthills, and flowers.
//   - Explored Shroud (1): retains last-observed static terrain, bridges, anthills, and remembered food pile snapshots; clears
//     ephemeral live-only entities (power-ups, enemy/neutral bombs, enemy/neutral fire walls) and NEVER re-reads hidden enemy
//     mutations until the tile re-enters Active Vision (2). Own/allied bombs and fire walls remain tracked on Shroud.

#include <cstdint>
#include <map>
#include <vector>

#include "ants_ai/map_info.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::ai {

class FogMemory {
public:
    explicit FogMemory(uint8_t seat = 0) noexcept : seat_(seat) {}

    /// Synchronizes remembered grid, observed food table, discovered anthills, observed flowers, and
    /// fog-filtered MapInfo from `sim`, reading ONLY tiles allowed by `seat_`'s visibility grid.
    void sync(const sim::SimulationEngine& sim);

    uint8_t seat() const noexcept { return seat_; }
    bool initialized() const noexcept { return initialized_; }
    int32_t width() const noexcept { return static_cast<int32_t>(grid_.width()); }
    int32_t height() const noexcept { return static_cast<int32_t>(grid_.height()); }

    const sim::Grid& grid() const noexcept { return grid_; }
    const MapInfo& map() const noexcept { return map_; }
    const std::vector<uint8_t>& visibility() const noexcept { return vis_; }
    const std::vector<sim::FlowerDropperSnapshot>& known_flowers() const noexcept { return known_flowers_; }

    /// Tile visibility for `seat_`: 0 = Unexplored, 1 = Shroud, 2 = Active Vision.
    uint8_t tile_visibility(sim::TileCoord t) const noexcept;
    bool is_revealed(sim::TileCoord t) const noexcept {
        return tile_visibility(t) >= static_cast<uint8_t>(sim::TileVisibility::Shroud);
    }
    bool is_visible(sim::TileCoord t) const noexcept {
        return tile_visibility(t) >= static_cast<uint8_t>(sim::TileVisibility::Visible);
    }

    /// Number of tiles that have entered Active Vision at least once.
    uint32_t explored_tiles() const noexcept { return explored_tiles_; }
    uint32_t total_tiles() const noexcept { return static_cast<uint32_t>(vis_.size()); }

private:
    bool is_friendly_owner(uint8_t owner, uint8_t ally) const noexcept {
        return owner == seat_ || (ally < sim::MAX_PLAYERS && owner == ally);
    }

    uint8_t seat_{0};
    bool initialized_{false};
    sim::Grid grid_;
    MapInfo map_;
    std::vector<uint8_t> vis_;
    std::vector<uint8_t> ever_visible_;                   // 1 once tile has been copied during Active Vision
    std::map<uint32_t, uint32_t> sim_to_fog_food_;        // engine food_objects_ index -> dense fog grid_ index
    std::vector<sim::FlowerDropperSnapshot> known_flowers_;  // static plant/drop coordinates only (no live droplet clock)
    uint32_t explored_tiles_{0};
    uint8_t known_hills_mask_{0};
};

}  // namespace ants::ai
