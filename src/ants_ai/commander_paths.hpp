#pragma once
// Cost fields over a team's walkable mask, shared by the Phase 18 playbook sites (commander_routes.cpp)
// and the Phase 21 base perimeter (commander_bomb_sites.cpp).
#include <limits>
#include <queue>
#include <vector>

#include "ants_ai/bot_view.hpp"
#include "ants_ai/island_info.hpp"
#include "ants_ai/map_info.hpp"

namespace ants::ai::commander_paths {

// A defuse is made from a cardinal neighbour. Diagonal walking is fine on
// cleared ground. One mine always costs more than the longest simple walk.
struct Routes {
    using Tile = sim::TileCoord;
    static constexpr Tile kSteps[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    static constexpr int64_t infinity = std::numeric_limits<int64_t>::max() / 4;
    const sim::Grid& grid;
    const size_t width;
    std::vector<uint8_t> mask;
    const int64_t penalty;
    // Phase 21 refinement: walk over hostile mines as open ground. The lane mask uses it, so a lane an enemy
    // mined stays a lane (and its bomb gets defused) instead of being rerouted round the bomb and forgotten.
    bool ignore_bombs{false};
    struct Field {
        std::vector<int64_t> cost;
        std::vector<Tile> parent;
    };

    explicit Routes(const BotView& v) : grid(v.grid()), width(grid.width()),
        mask(MapInfo::walkable_mask(grid, v.seat(), v.walk_context())),
        penalty(100 + 56 * static_cast<int64_t>(mask.size())) {}
    // Another team's walks (Phase 18): its own queue row is open to it.
    Routes(const BotView& v, uint8_t team) : grid(v.grid()), width(grid.width()),
        mask(MapInfo::walkable_mask(grid, team)),
        penalty(100 + 56 * static_cast<int64_t>(mask.size())) {}

    size_t index(Tile t) const { return static_cast<size_t>(t.y) * width + static_cast<size_t>(t.x); }
    bool bomb(Tile t) const { return !ignore_bombs && grid.has_bomb_at(t); }

    Field search(const std::vector<Tile>& starts, bool reverse, bool swim = false) const {
        Field f;
        f.cost.assign(mask.size(), infinity);
        f.parent.assign(mask.size(), {-1, -1});
        using Node = std::pair<int64_t, size_t>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        for (Tile t : starts) {
            if (!grid.in_bounds(t) || !mask[index(t)]) continue;
            const auto cost = reverse && bomb(t) ? penalty : 0;
            f.cost[index(t)] = cost;
            open.emplace(cost, index(t));
        }
        while (!open.empty()) {
            const auto [cost, i] = open.top();
            open.pop();
            if (cost != f.cost[i]) continue;
            Tile t{static_cast<int32_t>(i % width), static_cast<int32_t>(i / width)};
            for (Tile d : kSteps) {
                Tile n{t.x + d.x, t.y + d.y};
                if (!grid.in_bounds(n) || !mask[index(n)]) continue;
                const bool diagonal = d.x && d.y;
                if (diagonal && bomb(reverse ? t : n)) continue;
                const auto next = cost + (diagonal ? 14 : 10) + (bomb(n) ? penalty : 0) +
                    (swim && bridge_water(grid, n) ? 1000 : 0);
                if (next >= f.cost[index(n)]) continue;
                f.cost[index(n)] = next;
                f.parent[index(n)] = t;
                open.emplace(next, index(n));
            }
        }
        return f;
    }

    // The cheapest walk that ends next to `click` (a pile cell need not be walkable), and where it ends.
    int64_t beside(const Field& f, Tile click, Tile* end = nullptr) const {
        int64_t best = infinity;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                const Tile n{click.x + dx, click.y + dy};
                if (!grid.in_bounds(n) || f.cost[index(n)] >= best) continue;
                best = f.cost[index(n)];
                if (end) *end = n;
            }
        }
        return best;
    }
};

}  // namespace ants::ai::commander_paths
