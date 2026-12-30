#pragma once
// Issue #701: small helpers the CommanderBot modules shared as private copies in their anonymous namespaces.
#include <algorithm>
#include <cstdint>
#include <vector>

#include "ants_ai/bot_view.hpp"

namespace ants::ai::commander_util {

// Any ant (ours or another team's) stands on t.
inline bool occupied(const BotView& v, sim::TileCoord t) {
    const auto at = [t](const AntView& a) { return a.tile == t; };
    return std::any_of(v.mine().begin(), v.mine().end(), at) || std::any_of(v.others().begin(), v.others().end(), at);
}

// An ant's fighting weight: its HP, doubled for a Combat Ant.
inline int32_t power(const AntView& a) { return a.hp * (a.type == sim::AntType::Combat ? 2 : 1); }

// The integer mean tile of a pack (never empty).
inline sim::TileCoord centroid(const std::vector<const AntView*>& pack) {
    sim::TileCoord sum{0, 0};
    for (const auto* a : pack) {
        sum.x += a->tile.x;
        sum.y += a->tile.y;
    }
    const auto n = static_cast<int32_t>(pack.size());
    return {sum.x / n, sum.y / n};
}

}  // namespace ants::ai::commander_util
