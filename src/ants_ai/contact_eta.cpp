#include "ants_ai/contact_eta.hpp"

#include <queue>
#include "standard_tasks_shared.hpp"

namespace ants::ai {
namespace {
using Tile = sim::TileCoord;

struct Step {
    int32_t estimate;
    int32_t cost;
    Tile tile;
    bool operator<(const Step& other) const {
        return estimate == other.estimate ? cost < other.cost : estimate > other.estimate;
    }
};


// Multi-goal A*. Use hundredths of ticks for terrain costs, unit steps for healing thresholds.
template<class Goal>
int32_t route(const BotView& v, const AntView& a, Tile target, int32_t radius, Goal reached,
              Tile& end, bool count_steps, int32_t limit) {
    const auto& grid = v.grid();
    if (!grid.in_bounds(a.tile)) return kNoContact;
    const auto lower = [&](Tile t) {
        const int32_t gap = std::max(0, t.chebyshev_dist(target) - radius);
        const int32_t diagonal = std::max(0, std::min(std::abs(t.x - target.x), std::abs(t.y - target.y)) - radius);
        return count_steps ? gap : gap * 640 + diagonal * 224;
    };
    if (!count_steps && lower(a.tile) > limit * 100) return kNoContact;
    if (reached(a.tile)) {
        end = a.tile;
        return 0;
    }
    const auto& mask = v.walkable_mask(a.team);
    if (mask.empty()) return kNoContact;
    const bool fire = a.type == sim::AntType::Fire;
    const bool swimmer = a.type == sim::AntType::Swimmer;
    std::vector<int32_t> costs(static_cast<size_t>(grid.width()) * static_cast<size_t>(grid.height()), kNoContact);
    std::priority_queue<Step> open;
    open.push({lower(a.tile), 0, a.tile});
    costs[standard_detail::tile_index(grid, a.tile)] = 0;
    while (!open.empty()) {
        const auto step = open.top();
        open.pop();
        if (!count_steps && step.estimate > limit * 100) break;
        if (step.cost != costs[standard_detail::tile_index(grid, step.tile)]) continue;
        if (reached(step.tile)) {
            end = step.tile;
            return count_steps ? step.cost : (step.cost + 99) / 100;
        }
        for (uint8_t d = 0; d < 8; ++d) {
            const auto delta = sim::movement::dir_delta(d);
            const Tile t{step.tile.x + delta.dcol, step.tile.y + delta.drow};
            if (!grid.in_bounds(t)) continue;
            const size_t index = standard_detail::tile_index(grid, t);
            auto& best = costs[index];
            if (best <= step.cost) continue;
            if (!mask[index] && !(fire && grid.has_fire_at(t)) &&
                !(swimmer && grid.terrain_class_at(t) == sim::movement::kTerrainWater)) continue;
            int32_t weight = 800;
            switch (grid.terrain_class_at(t)) {
                case sim::movement::kTerrainSand: weight = 640; break;
                case sim::movement::kTerrainMud: weight = 1920; break;
                case sim::movement::kTerrainDirt: weight = 960; break;
                default: break;
            }
            if (delta.dcol && delta.drow) weight = weight * 135 / 100;
            if (a.holding) weight = weight * 3 / 2;
            const int32_t cost = step.cost + (count_steps ? 1 : weight);
            if (cost >= best) continue;
            best = cost;
            open.push({cost + lower(t), cost, t});
        }
    }
    return kNoContact;
}
}  // namespace

int32_t home_distance(const BotView& v, const AntView& a, const HillInfo& hill) {
    const int32_t gap = a.tile.chebyshev_dist(hill.entrance);
    if (gap <= 1 || !v.has_grid()) return gap;
    Tile end{};
    return route(v, a, hill.queue, 1, [&](Tile t) {
        return t.y == hill.queue.y && t.chebyshev_dist(hill.queue) <= 1;
    }, end, true, kNoContact);
}

int32_t busy_ticks(sim::UnitState state) noexcept {
    using S = sim::UnitState;
    switch (state) {
        case S::Flinch: return 12;
        case S::Knockback: return 16;
        case S::PlacingFire:
        case S::ExtinguishingFire:
        case S::PlantingBomb:
        case S::DefusingBomb: return 18;
        case S::EnteringBase:
        case S::Dead:
        case S::Drowning:
        case S::Infiltrating: return kNoContact;
        default: return 0;
    }
}

namespace {
// Search nearby enemies first. For a yes/no cast decision one reachable
// opponent inside the window is proof enough; exact ETA callers need the minimum.
int32_t contact(const BotView& v, Tile tile, int32_t limit, bool any) {
    int32_t best = kNoContact;
    if (!v.has_grid() || !v.grid().in_bounds(tile)) return best;
    std::vector<const AntView*> candidates;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || e.hp == 0 || (e.tile.chebyshev_dist(tile) - 1) * 6 > limit) continue;
        candidates.push_back(&e);
    }
    std::sort(candidates.begin(), candidates.end(), [&](const auto* left, const auto* right) {
        return left->tile.chebyshev_dist(tile) < right->tile.chebyshev_dist(tile);
    });
    for (const auto* candidate : candidates) {
        const auto& e = *candidate;
        if ((e.tile.chebyshev_dist(tile) - 1) * 6 >= best) break;
        const int32_t busy = busy_ticks(e.state);
        if (busy > limit || busy >= best) continue;
        if (v.grid().has_fire_at(tile) && e.type != sim::AntType::Fire) continue;
        Tile end{};
        const int32_t walk = route(v, e, tile, 1, [&](Tile t) { return t.chebyshev_dist(tile) <= 1; },
                                   end, false, std::min(best, limit) - busy);
        best = std::min(best, busy + walk);
        if (any && best <= limit) break;
    }
    return best;
}
}  // namespace

int32_t earliest_enemy_contact_ticks(const BotView& v, Tile tile, int32_t limit) {
    return contact(v, tile, limit, false);
}

bool cast_threatened(const BotView& v, const AntView& a, Tile target) {
    if (a.hp <= 3 || !v.has_grid() || !v.grid().in_bounds(target)) return true;
    if (v.others().empty()) return false;
    const auto& grid = v.grid();
    if (a.type == sim::AntType::Swimmer && grid.terrain_class_at(a.tile) == sim::movement::kTerrainWater) return false;
    Cast clip = Cast::DigLand;
    if (a.type == sim::AntType::Fire) clip = grid.has_fire_at(target) ? Cast::Extinguish : Cast::Ignite;
    if (a.type == sim::AntType::Bomber) clip = grid.has_bomb_at(target) ? Cast::Defuse : Cast::Plant;
    // Even the fastest possible walk cannot beat a guard who can
    // already cover every legal approach. Avoid a map-wide caster search.
    const int32_t min_window = 6 * std::max(0, a.tile.chebyshev_dist(target) - 1) + 6 + static_cast<int32_t>(clip);
    if (min_window >= 95) {
        bool covered = true;
        for (uint8_t dir = 0; dir < 8; dir = static_cast<uint8_t>(dir + 2)) {
            const auto delta = sim::movement::dir_delta(dir);
            const Tile side{target.x + delta.dcol, target.y + delta.drow};
            if (!grid.in_bounds(side) || (!MapInfo::walkable(grid, a.team, side, v.walk_context()) &&
                !(a.type == sim::AntType::Fire && grid.has_fire_at(side)) && a.type != sim::AntType::Swimmer)) continue;
            if (contact(v, side, 90, true) > 90) {
                covered = false;
                break;
            }
        }
        if (covered) return true;
    }
    Tile approach{};
    const int32_t walk = route(v, a, target, 1, [&](Tile t) {
        return std::abs(t.x - target.x) + std::abs(t.y - target.y) == 1;
    }, approach, false, kNoContact);
    if (walk == kNoContact) return true;
    const int32_t window = walk + 6 + static_cast<int32_t>(clip);
    return contact(v, approach, window, true) <= window;
}

bool abort_walk_in(TaskContext& c, const AntView& a, Tile target) {
    if (a.state != sim::UnitState::Walking && a.state != sim::UnitState::Idle) return false;
    if (!cast_threatened(c.view, a, target)) return false;
    c.orders.stop({a.id}, Priority::Urgent);
    return true;
}

}  // namespace ants::ai
