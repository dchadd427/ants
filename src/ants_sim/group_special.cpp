// Deterministic group special command planning for multi-selected Thieves, Fire Ants, and Bombers (Issue #79).
#include "ants_sim/group_special.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#include "ants_sim/movement_tables.hpp"

namespace ants::sim {

bool can_take_group_special(const AntSnapshot& a) noexcept {
    if (a.hp == 0 || a.is_drowning || a.frozen) return false;
    if (a.state == UnitState::Attacking || a.state == UnitState::Dead ||
        a.state == UnitState::Drowning || a.state == UnitState::Knockback || a.state == UnitState::Burn) {
        return false;
    }
    return a.action == AntUnit::kActionIdle || a.action == AntUnit::kActionWalk || a.action == AntUnit::kActionStun;
}

namespace {

const assets::AnthillSpawn* anthill_at(const Grid& grid, TileCoord tile) noexcept {
    for (const auto& ah : grid.anthills()) {
        const int32_t bx = static_cast<int32_t>(ah.x);
        const int32_t by = static_cast<int32_t>(ah.y);
        if (tile.x >= bx && tile.x <= bx + 3 && tile.y >= by && tile.y <= by + 3) {
            return &ah;
        }
    }
    return nullptr;
}

uint32_t chebyshev_key(int32_t px, int32_t py, TileCoord target) noexcept {
    const int32_t dr = std::abs(py / 32 - target.y);
    const int32_t dc = std::abs(px / 32 - target.x);
    return static_cast<uint32_t>(std::max(dr, dc)) << 4;
}

int64_t dist_sq_tiles(int32_t px, int32_t py, TileCoord target) noexcept {
    const int64_t dx = static_cast<int64_t>(px / 32) - static_cast<int64_t>(target.x);
    const int64_t dy = static_cast<int64_t>(py / 32) - static_cast<int64_t>(target.y);
    return dx * dx + dy * dy;
}

void push_unique_tile(std::vector<TileCoord>& tiles, TileCoord t, size_t max_tiles) {
    if (tiles.size() >= max_tiles) return;
    for (const TileCoord& existing : tiles) {
        if (existing == t) return;
    }
    tiles.push_back(t);
}

bool kind_matches_type(GroupSpecialKind kind, AntType type) noexcept {
    return kind != GroupSpecialKind::None && ant_type_for_group_special(kind) == type;
}

}  // namespace

bool is_homogeneous_group_special(const SimulationEngine& sim,
                                  uint8_t issuer,
                                  const std::vector<uint32_t>& selected_ant_ids,
                                  AntType& out_type) {
    if (issuer >= MAX_PLAYERS || selected_ant_ids.empty()) return false;
    const std::vector<AntSnapshot>& snaps = sim.get_ant_snapshots();
    std::unordered_map<uint32_t, const AntSnapshot*> by_id;
    by_id.reserve(snaps.size() * 2u + 1u);
    for (const AntSnapshot& s : snaps) {
        if (s.player_id == issuer && s.hp > 0 && !s.is_drowning) {
            by_id.emplace(s.id, &s);
        }
    }

    bool any = false;
    AntType common = AntType::Worker;
    std::unordered_set<uint32_t> seen;
    seen.reserve(selected_ant_ids.size() * 2u + 1u);
    for (uint32_t id : selected_ant_ids) {
        if (!seen.insert(id).second) continue;
        const auto it = by_id.find(id);
        if (it == by_id.end()) continue;
        const AntType t = it->second->type;
        if (!any) {
            common = t;
            any = true;
        } else if (t != common) {
            return false;
        }
    }
    if (!any || !supports_group_special(common)) return false;
    out_type = common;
    return true;
}

bool is_group_special_tile_valid(const SimulationEngine& sim,
                                 uint8_t issuer,
                                 GroupSpecialKind kind,
                                 TileCoord tile) {
    if (issuer >= MAX_PLAYERS || !sim.grid().in_bounds(tile)) return false;
    switch (kind) {
        case GroupSpecialKind::ThiefRaid: {
            if (!sim.is_special_target_valid(AntType::Thief, tile, true, issuer)) return false;
            const assets::AnthillSpawn* ah = anthill_at(sim.grid(), tile);
            if (ah == nullptr || ah->team_id == issuer) return false;
            if (sim.are_allies(issuer, ah->team_id)) return false;
            if (sim.is_player_dropped(ah->team_id)) return false;
            return true;
        }
        case GroupSpecialKind::FireIgnite:
            return !sim.has_fire_at(tile) && sim.is_special_target_valid(AntType::Fire, tile, false, issuer);
        case GroupSpecialKind::FireExtinguish:
            return sim.has_fire_at(tile);
        case GroupSpecialKind::SwimmerBuild:
            return !sim.grid().get_cell(tile).has_any_bridge() &&
                   sim.is_special_target_valid(AntType::Swimmer, tile, false, issuer);
        case GroupSpecialKind::BomberPlant:
            return !sim.has_bomb_at(tile) && sim.is_special_target_valid(AntType::Bomber, tile, false, issuer);
        case GroupSpecialKind::BomberDefuse:
            return sim.has_bomb_at(tile);
        case GroupSpecialKind::None:
        default:
            return false;
    }
}

bool is_group_special_tile_done(const SimulationEngine& sim,
                                GroupSpecialKind kind,
                                TileCoord tile) {
    if (!sim.grid().in_bounds(tile)) return true;
    switch (kind) {
        case GroupSpecialKind::FireIgnite:
            return sim.has_fire_at(tile);
        case GroupSpecialKind::FireExtinguish:
            return !sim.has_fire_at(tile);
        case GroupSpecialKind::BomberPlant:
            return sim.has_bomb_at(tile);
        case GroupSpecialKind::SwimmerBuild:
            return sim.grid().get_cell(tile).has_completed_bridge();
        case GroupSpecialKind::BomberDefuse:
            return !sim.has_bomb_at(tile);
        case GroupSpecialKind::ThiefRaid:
        case GroupSpecialKind::None:
        default:
            return false;
    }
}

bool is_group_special_tile_transiently_blocked(const SimulationEngine& sim,
                                               GroupSpecialKind kind,
                                               TileCoord tile) {
    if (kind == GroupSpecialKind::SwimmerBuild && sim.grid().in_bounds(tile)) {
        const auto& cell = sim.grid().get_cell(tile);
        return sim.grid().terrain_class_at(tile) == movement::kTerrainWater && cell.is_empty_overlay() &&
               !sim.grid().is_solid_object(tile) && sim.has_living_ant_at(tile);
    }
    if (kind != GroupSpecialKind::FireIgnite && kind != GroupSpecialKind::BomberPlant) return false;
    if (!sim.grid().in_bounds(tile)) return false;
    const TileCell& cell = sim.grid().get_cell(tile);
    if (cell.has_reserved()) return true;
    const uint8_t terr = sim.grid().terrain_class_at(tile);
    if (terr != movement::kTerrainGrass && terr != movement::kTerrainSand && terr != movement::kTerrainDirt) {
        return false;
    }
    if (!cell.is_empty_overlay() || sim.grid().is_solid_object(tile)) return false;
    if (anthill_at(sim.grid(), tile) != nullptr) return false;
    return sim.has_living_ant_at(tile);
}

GroupSpecialKind infer_group_special_kind(const SimulationEngine& sim,
                                          uint8_t issuer,
                                          AntType type,
                                          const std::vector<TileCoord>& candidate_tiles) {
    if (issuer >= MAX_PLAYERS || !supports_group_special(type)) return GroupSpecialKind::None;
    for (const TileCoord& tile : candidate_tiles) {
        if (!sim.grid().in_bounds(tile)) continue;
        switch (type) {
            case AntType::Thief:
                if (is_group_special_tile_valid(sim, issuer, GroupSpecialKind::ThiefRaid, tile)) {
                    return GroupSpecialKind::ThiefRaid;
                }
                break;
            case AntType::Fire:
                if (is_group_special_tile_valid(sim, issuer, GroupSpecialKind::FireExtinguish, tile)) {
                    return GroupSpecialKind::FireExtinguish;
                }
                if (is_group_special_tile_valid(sim, issuer, GroupSpecialKind::FireIgnite, tile)) {
                    return GroupSpecialKind::FireIgnite;
                }
                break;
            case AntType::Swimmer:
                if (is_group_special_tile_valid(sim, issuer, GroupSpecialKind::SwimmerBuild, tile)) {
                    return GroupSpecialKind::SwimmerBuild;
                }
                break;
            case AntType::Bomber:
                if (is_group_special_tile_valid(sim, issuer, GroupSpecialKind::BomberDefuse, tile)) {
                    return GroupSpecialKind::BomberDefuse;
                }
                if (is_group_special_tile_valid(sim, issuer, GroupSpecialKind::BomberPlant, tile)) {
                    return GroupSpecialKind::BomberPlant;
                }
                break;
            default:
                return GroupSpecialKind::None;
        }
    }
    return GroupSpecialKind::None;
}

void append_tile_segment(std::vector<TileCoord>& tiles,
                         TileCoord from,
                         TileCoord to,
                         size_t max_tiles) {
    if (max_tiles == 0u) return;
    int32_t x = from.x;
    int32_t y = from.y;
    const int32_t dx = std::abs(to.x - from.x);
    const int32_t dy = std::abs(to.y - from.y);
    const int32_t sx = (from.x < to.x) ? 1 : -1;
    const int32_t sy = (from.y < to.y) ? 1 : -1;
    int32_t err = dx - dy;

    for (;;) {
        push_unique_tile(tiles, TileCoord{x, y}, max_tiles);
        if (tiles.size() >= max_tiles) break;
        if (x == to.x && y == to.y) break;
        const int32_t e2 = err * 2;
        if (e2 > -dy) {
            err -= dy;
            x += sx;
        }
        if (e2 < dx) {
            err += dx;
            y += sy;
        }
    }
}

std::vector<TileCoord> rasterize_tile_rect(TileCoord a,
                                           TileCoord b,
                                           size_t max_tiles) {
    std::vector<TileCoord> out;
    if (max_tiles == 0u) return out;
    const int32_t min_x = std::min(a.x, b.x);
    const int32_t max_x = std::max(a.x, b.x);
    const int32_t min_y = std::min(a.y, b.y);
    const int32_t max_y = std::max(a.y, b.y);
    const int64_t width = static_cast<int64_t>(max_x) - static_cast<int64_t>(min_x) + 1;
    const int64_t height = static_cast<int64_t>(max_y) - static_cast<int64_t>(min_y) + 1;
    const int64_t cap = static_cast<int64_t>(max_tiles);
    const size_t reserve_count = static_cast<size_t>(std::min<int64_t>(cap, width * height));
    out.reserve(reserve_count);
    for (int32_t y = min_y; y <= max_y && out.size() < max_tiles; ++y) {
        for (int32_t x = min_x; x <= max_x && out.size() < max_tiles; ++x) {
            out.push_back(TileCoord{(y - min_y) % 2 == 0 ? x : max_x - (x - min_x), y});
        }
    }
    return out;
}

namespace {
constexpr TileCoord cardinal[] = {{0, 1}, {0, -1}, {-1, 0}, {1, 0}};

bool bomber_ground(const Grid& grid, TileCoord t) {
    if (!grid.in_bounds(t)) return false;
    const auto& cell = grid.get_cell(t);
    return cell.is_passable() && !grid.is_solid_object(t) && !cell.has_bomb() &&
           !cell.has_reserved() && !cell.has_fire();
}
uint32_t field_key(const Grid& grid, TileCoord t) {
    return static_cast<uint32_t>(t.y) * grid.width() + static_cast<uint32_t>(t.x);
}

// A walkable hole is not an exit. Flood only unpainted ground, stopping as
// soon as the route leads beyond the field and away from the proposed step.
template <typename Painted>
bool reaches_outside(const Grid& grid, TileCoord start, BombFieldBounds bounds, const Painted& painted) {
    if (!bomber_ground(grid, start) || painted.count(field_key(grid, start))) return false;
    std::unordered_set<uint32_t> seen{field_key(grid, start)};
    std::vector<TileCoord> path{start};
    for (size_t i = 0; i < path.size(); ++i) {
        const auto t = path[i];
        for (auto d : cardinal) {
            const TileCoord n{t.x + d.x, t.y + d.y};
            if (!bomber_ground(grid, n)) continue;
            const auto k = field_key(grid, n);
            if (painted.count(k) || !seen.insert(k).second) continue;
            if (n.x < bounds.lo.x || n.x > bounds.hi.x || n.y < bounds.lo.y || n.y > bounds.hi.y) return true;
            path.push_back(n);
        }
    }
    return false;
}
} // namespace

void BombFieldBounds::include(const std::vector<TileCoord>& tiles) {
    for (const auto t : tiles) {
        if (lo.x < 0) lo = hi = t;
        lo.x = std::min(lo.x, t.x);
        lo.y = std::min(lo.y, t.y);
        hi.x = std::max(hi.x, t.x);
        hi.y = std::max(hi.y, t.y);
    }
}

bool BombFieldBounds::has_exit(const Grid& grid, TileCoord start, const std::vector<TileCoord>& pending) const {
    std::unordered_set<uint32_t> painted;
    for (auto t : pending) painted.insert(field_key(grid, t));
    return reaches_outside(grid, start, *this, painted);
}

void order_special_tiles(const Grid& grid, GroupSpecialKind kind, std::vector<TileCoord>& tiles, TileCoord origin) {
    const bool bridge = kind == GroupSpecialKind::SwimmerBuild;
    if ((!bridge && kind != GroupSpecialKind::BomberPlant) || tiles.size() < 2u) return;

    // A full box with a clear retreat row can be swept in one continuous snake.
    // Sorting it by distance to *all* edges would split the sweep into rings.
    BombFieldBounds bounds;
    if (!bridge) {
        bounds.include(tiles);
        const auto lo = bounds.lo;
        const auto hi = bounds.hi;
        auto open_row = [&](int y) {
            for (int x = lo.x; x <= hi.x; ++x) {
                const TileCoord t{x, y};
                if (!bomber_ground(grid, t)) return false;
            }
            return true;
        };
        if (hi.x > lo.x && hi.y > lo.y &&
            static_cast<size_t>(hi.x - lo.x + 1) * static_cast<size_t>(hi.y - lo.y + 1) == tiles.size()) {
            const bool north = open_row(lo.y - 1);
            const bool south = open_row(hi.y + 1);
            if (north || south) {
                const bool retreat_north = north && (!south || (origin.y >= 0 && 2 * origin.y < lo.y + hi.y));
                tiles = rasterize_tile_rect(lo, hi, tiles.size());
                for (auto& t : tiles) {
                    if (retreat_north) t.y = hi.y - (t.y - lo.y);
                    if (origin.x > hi.x) t.x = hi.x - (t.x - lo.x);
                }
                return;
            }
        }
    }

    // Only cross painted edges. A diagonal across a wall corner is not an exit.
    auto key = [&](TileCoord t) { return field_key(grid, t); };
    std::unordered_map<uint32_t, int> depth;
    for (TileCoord t : tiles) depth.emplace(key(t), -1);
    std::vector<TileCoord> frontier;
    if (!bridge) {
        // Mark each component once, choosing a single exterior root in deterministic
        // stroke/neighbor order on ties. Never choose a hole inside the paint.
        std::vector<TileCoord> ordered;
        ordered.reserve(tiles.size());
        for (const auto seed : tiles) {
            if (depth.at(key(seed)) != -1) continue;
            depth.at(key(seed)) = 0;
            frontier = {seed};
            TileCoord root = seed;
            int64_t best = std::numeric_limits<int64_t>::max();
            for (size_t i = 0; i < frontier.size(); ++i) {
                const auto t = frontier[i];
                for (auto d : cardinal) {
                    const TileCoord n{t.x + d.x, t.y + d.y};
                    if (!grid.in_bounds(n)) continue;
                    auto it = depth.find(key(n));
                    if (it != depth.end()) {
                        if (it->second == -1) {
                            it->second = 0;
                            frontier.push_back(n);
                        }
                        continue;
                    }
                    const int64_t dx = n.x - origin.x;
                    const int64_t dy = n.y - origin.y;
                    const auto distance = dx * dx + dy * dy;
                    if (distance < best && reaches_outside(grid, n, bounds, depth)) {
                        best = distance;
                        root = n;
                    }
                }
            }
            if (best == std::numeric_limits<int64_t>::max()) {
                // Sealed component: keep every target, without inventing an exit.
                ordered.insert(ordered.end(), frontier.begin(), frontier.end());
                continue;
            }
            // Reverse discovery leaves each tile's parent unplanted until after it.
            frontier = {root};
            for (size_t i = 0; i < frontier.size(); ++i) {
                const auto t = frontier[i];
                for (auto d : cardinal) {
                    const TileCoord n{t.x + d.x, t.y + d.y};
                    if (!grid.in_bounds(n)) continue;
                    auto it = depth.find(key(n));
                    if (it == depth.end() || it->second != 0) continue;
                    it->second = 1;
                    frontier.push_back(n);
                }
            }
            ordered.insert(ordered.end(), frontier.rbegin(), frontier.rend() - 1);
        }
        tiles.swap(ordered);
        return;
    }
    for (TileCoord t : tiles) {
        for (TileCoord d : cardinal) {
            const TileCoord n{t.x + d.x, t.y + d.y};
            if (!grid.in_bounds(n) || depth.count(key(n))) continue;
            const auto& cell = grid.get_cell(n);
            if (!cell.is_passable() || grid.is_solid_object(n) || cell.has_bomb() ||
                cell.has_reserved() || cell.has_fire()) continue;
            depth.at(key(t)) = 0;
            frontier.push_back(t);
            break;
        }
    }
    for (size_t i = 0; i < frontier.size(); ++i) {
        const TileCoord t = frontier[i];
        for (TileCoord d : cardinal) {
            const TileCoord n{t.x + d.x, t.y + d.y};
            if (!grid.in_bounds(n)) continue;
            auto it = depth.find(key(n));
            if (it == depth.end() || it->second >= 0) continue;
            it->second = depth.at(key(t)) + 1;
            frontier.push_back(n);
        }
    }
    // Equal depths retain the stroke or serpentine order. Leave isolated islands last.
    std::stable_sort(tiles.begin(), tiles.end(), [&](TileCoord a, TileCoord b) {
        const int lhs = depth.at(key(a));
        const int rhs = depth.at(key(b));
        if (lhs < 0 || rhs < 0) return lhs > rhs;
        return lhs < rhs;
    });
}

GroupSpecialPlan plan_group_special_commands(const SimulationEngine& sim,
                                             uint8_t issuer,
                                             const std::vector<uint32_t>& selected_ant_ids,
                                             const std::vector<TileCoord>& candidate_tiles,
                                             GroupSpecialKind requested_kind,
                                             size_t max_commands) {
    GroupSpecialPlan plan;
    if (issuer >= MAX_PLAYERS || max_commands == 0u || sim.is_match_over() ||
        sim.is_player_dropped(issuer) || (sim.roster_mask() & static_cast<uint8_t>(1u << issuer)) == 0u) {
        return plan;
    }

    AntType common_type = AntType::Worker;
    if (!is_homogeneous_group_special(sim, issuer, selected_ant_ids, common_type)) {
        return plan;
    }

    const GroupSpecialKind kind = (requested_kind != GroupSpecialKind::None)
        ? requested_kind
        : infer_group_special_kind(sim, issuer, common_type, candidate_tiles);
    if (!kind_matches_type(kind, common_type)) {
        return plan;
    }

    // Deduplicate and filter candidate tiles against live simulation rules.
    std::vector<TileCoord> valid_tiles;
    valid_tiles.reserve(std::min(candidate_tiles.size(), kMaxGroupSpecialTiles));
    for (const TileCoord& tile : candidate_tiles) {
        if (valid_tiles.size() >= kMaxGroupSpecialTiles) break;
        if (!is_group_special_tile_valid(sim, issuer, kind, tile)) continue;
        push_unique_tile(valid_tiles, tile, kMaxGroupSpecialTiles);
    }
    if (valid_tiles.empty()) {
        return plan;
    }

    // Build lookup of ready issuer-owned ants in selection order.
    const std::vector<AntSnapshot>& snaps = sim.get_ant_snapshots();
    std::unordered_map<uint32_t, const AntSnapshot*> snap_by_id;
    snap_by_id.reserve(snaps.size() * 2u + 1u);
    for (const AntSnapshot& s : snaps) {
        if (s.player_id == issuer && s.hp > 0 && !s.is_drowning) {
            snap_by_id.emplace(s.id, &s);
        }
    }

    std::vector<const AntSnapshot*> ready_ants;
    ready_ants.reserve(selected_ant_ids.size());
    std::unordered_set<uint32_t> seen_ants;
    seen_ants.reserve(selected_ant_ids.size() * 2u + 1u);
    for (uint32_t id : selected_ant_ids) {
        if (!seen_ants.insert(id).second) continue;
        const auto it = snap_by_id.find(id);
        if (it == snap_by_id.end()) continue;
        const AntSnapshot* a = it->second;
        if (!can_take_group_special(*a)) continue;
        if (kind == GroupSpecialKind::ThiefRaid && a->raw_type != AntType::Thief) continue;
        ready_ants.push_back(a);
    }
    const TileCoord origin = ready_ants.empty() ? TileCoord{-1, -1}
                                                : TileCoord{ready_ants.front()->tile_x, ready_ants.front()->tile_y};
    order_special_tiles(sim.grid(), kind, valid_tiles, origin);
    if (ready_ants.empty()) {
        if (kind != GroupSpecialKind::ThiefRaid) {
            plan.kind = kind;
            plan.remaining_tiles = std::move(valid_tiles);
        }
        return plan;
    }

    plan.kind = kind;

    // -------------------------------------------------------------------------
    // Multi-Thief simultaneous raid: all eligible Thieves raid the enemy base
    // -------------------------------------------------------------------------
    if (kind == GroupSpecialKind::ThiefRaid) {
        const TileCoord target = valid_tiles.front();
        const assets::AnthillSpawn* ah = anthill_at(sim.grid(), target);
        const TileCoord raid_tile = (ah != nullptr)
            ? TileCoord{static_cast<int32_t>(ah->x) + 3, static_cast<int32_t>(ah->y) + 2}
            : target;

        std::vector<std::pair<uint32_t, uint32_t>> keyed;
        keyed.reserve(ready_ants.size());
        for (const AntSnapshot* a : ready_ants) {
            keyed.emplace_back(chebyshev_key(a->px, a->py, raid_tile), a->id);
        }
        std::stable_sort(keyed.begin(), keyed.end(), [](const auto& lhs, const auto& rhs) {
            return lhs.first < rhs.first;
        });

        const size_t max_ants = max_commands * kMaxCommandAnts;
        const size_t sendable = std::min(keyed.size(), max_ants);
        plan.ants_left_out = keyed.size() - sendable;
        plan.assignments.reserve(sendable);
        plan.commands.reserve((sendable + kMaxCommandAnts - 1u) / kMaxCommandAnts);

        for (size_t from = 0; from < sendable; from += kMaxCommandAnts) {
            const size_t count = std::min(sendable - from, kMaxCommandAnts);
            Command cmd;
            cmd.type = CommandType::GroupSpecial;
            cmd.issuer = issuer;
            cmd.tile_x = static_cast<int16_t>(target.x);
            cmd.tile_y = static_cast<int16_t>(target.y);
            cmd.ants.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                const uint32_t ant_id = keyed[from + i].second;
                cmd.ants.push_back(ant_id);
                plan.assignments.push_back(SpecialAssignment{ant_id, target});
            }
            plan.commands.push_back(std::move(cmd));
        }
        return plan;
    }

    // -------------------------------------------------------------------------
    // Multi-Fire / Multi-Bomber cooperative tile assignment
    // -------------------------------------------------------------------------
    const size_t wave_count = std::min({ready_ants.size(), valid_tiles.size(), max_commands});
    const auto split = valid_tiles.begin() + static_cast<std::ptrdiff_t>(wave_count);
    const std::vector<TileCoord> wave_tiles(valid_tiles.begin(), split);
    plan.remaining_tiles.assign(split, valid_tiles.end());

    // Cooperative minimum-cost matching: repeatedly pair the closest unassigned (ant, wave_tile) pair
    // by Chebyshev distance (tie-break: squared Euclidean distance, selection order, tile order)
    // so ants spread cleanly across painted tiles with minimal path crossings.
    std::vector<uint8_t> ant_used(ready_ants.size(), 0u);
    std::vector<uint8_t> tile_used(wave_tiles.size(), 0u);
    plan.assignments.reserve(wave_count);
    plan.commands.reserve(wave_count);

    for (size_t step = 0; step < wave_count; ++step) {
        size_t best_a = ready_ants.size();
        size_t best_t = wave_tiles.size();
        uint32_t best_cheb = std::numeric_limits<uint32_t>::max();
        int64_t best_d2 = std::numeric_limits<int64_t>::max();

        for (size_t ai = 0; ai < ready_ants.size(); ++ai) {
            if (ant_used[ai] != 0u) continue;
            const AntSnapshot* a = ready_ants[ai];
            for (size_t ti = 0; ti < wave_tiles.size(); ++ti) {
                if (tile_used[ti] != 0u) continue;
                const uint32_t cheb = chebyshev_key(a->px, a->py, wave_tiles[ti]);
                const int64_t d2 = dist_sq_tiles(a->px, a->py, wave_tiles[ti]);
                if (cheb < best_cheb || (cheb == best_cheb && d2 < best_d2)) {
                    best_cheb = cheb;
                    best_d2 = d2;
                    best_a = ai;
                    best_t = ti;
                }
            }
        }
        if (best_a >= ready_ants.size() || best_t >= wave_tiles.size()) break;
        ant_used[best_a] = 1u;
        tile_used[best_t] = 1u;

        const uint32_t ant_id = ready_ants[best_a]->id;
        const TileCoord tile = wave_tiles[best_t];
        plan.assignments.push_back(SpecialAssignment{ant_id, tile});

        Command cmd;
        cmd.type = CommandType::GroupSpecial;
        cmd.issuer = issuer;
        cmd.tile_x = static_cast<int16_t>(tile.x);
        cmd.tile_y = static_cast<int16_t>(tile.y);
        cmd.ants.push_back(ant_id);
        plan.commands.push_back(std::move(cmd));
    }

    return plan;
}

}  // namespace ants::sim
