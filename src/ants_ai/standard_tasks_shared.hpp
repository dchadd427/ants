#pragma once

// What the tasks of the standard bot share: the helpers that more than one of the standard_tasks*.cpp files uses. Only those files include it.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ants_ai/bot_view.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "ants_sim/grid.hpp"

namespace ants::ai::standard_detail {

constexpr uint8_t kMinFightHp = 4;            // an ant with fewer hit points than this is not sent to fight (it heals at its hill: below 2 the engine sends it there itself)
constexpr size_t kShutRingWalls = 5;          // five or more lit tiles on the gate ring shut carriers out

inline size_t ring_walls_lit_count(const BotView& v, const HillInfo& hill) noexcept {
    if (!hill.present || !v.has_grid()) return 0;
    size_t n = 0;
    for (const sim::TileCoord& t : SabotageTask::ring_of(hill)) {
        n += v.grid().in_bounds(t) && v.grid().has_fire_at(t) ? 1u : 0u;
    }
    return n;
}

// Whether any fire wall stands on the gate ring or within a wider fire box around the hill's north/west/east perimeter (excluding the 3 own east-hole walls when wall_demand is on is left to callers;
// checking fire walls on the ring or north/west/wider perimeter catches custom human fire rings like y = origin.y - 3, x = origin.x - 2 .. origin.x + 4).
inline bool has_fire_near_hill(const BotView& v, const HillInfo& hill) noexcept {
    if (!hill.present || !v.has_grid()) return false;
    const sim::Grid& grid = v.grid();
    for (const sim::TileCoord& t : SabotageTask::ring_of(hill)) {
        if (grid.in_bounds(t) && grid.has_fire_at(t)) return true;
    }
    const std::array<sim::TileCoord, 3> hole = east_tiles(hill);
    for (int32_t dy = -4; dy <= 2; ++dy) {
        for (int32_t dx = -3; dx <= 5; ++dx) {
            const sim::TileCoord t{hill.origin.x + dx, hill.origin.y + dy};
            if (!grid.in_bounds(t) || !grid.has_fire_at(t)) continue;
            if (t == hole[0] || t == hole[1] || t == hole[2]) continue;   // own east-hole thief walls are normal defense, not a gate fire-in
            return true;
        }
    }
    return false;
}

// Whether our own hill is currently sealed off by fire (either >= kShutRingWalls on the tight ring, OR fire is near the hill and at least one own ant on the hill's static land component cannot walk to our hill now).
inline bool own_hill_sealed_by_fire(const BotView& v, const MapInfo& map, uint8_t seat) {
    const HillInfo& hill = map.hill(seat);
    if (!hill.present || !v.has_grid() || !has_fire_near_hill(v, hill)) return false;
    if (ring_walls_lit_count(v, hill) >= kShutRingWalls) return true;
    const int32_t hill_comp = map.hill_component(seat);
    const MapInfo::NowField now_field = map.field_now(v.grid(), seat, v.walk_context(), v.walkable_mask(seat));
    for (const AntView& a : v.mine()) {
        if (hill_comp >= 0 && map.ant_component(seat, a.tile) != hill_comp) continue;
        if (!map.reaches_hill(now_field, a.tile, a.type)) return true;
    }
    return false;
}

inline const AntView* find_ant(const std::vector<AntView>& ants, uint32_t id) noexcept {
    const auto it = std::lower_bound(ants.begin(), ants.end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
    return it != ants.end() && it->id == id ? &*it : nullptr;
}

// Whether an ant of any team, the seat's own included, stands on the tile (one that dies on its clip too): no special order may name such a tile (BotController::allowed: a click on an ant
// selects it or attacks it, the target cursor shows only where no ant is under the pointer)
inline bool occupied(const BotView& v, sim::TileCoord tile) noexcept {
    for (const AntView& a : v.mine()) {
        if (a.tile == tile) return true;
    }
    for (const AntView& a : v.others()) {
        if (a.tile == tile) return true;
    }
    return v.dying_at(tile);
}

inline size_t tile_index(const sim::Grid& grid, sim::TileCoord t) noexcept { return static_cast<size_t>(t.y) * static_cast<size_t>(grid.width()) + static_cast<size_t>(t.x); }

}  // namespace ants::ai::standard_detail
