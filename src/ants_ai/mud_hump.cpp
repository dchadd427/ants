#include "ants_ai/mud_hump.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>
#include <unordered_map>

#include "ants_ai/standard_bot.hpp"
#include "ants_ai/tactics.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

namespace {

constexpr uint32_t kBlocked = static_cast<uint32_t>(MapInfo::kPathCostLimit);
constexpr uint64_t kGoalMemory = 1600;
constexpr uint64_t kPileGoalMemory = 6400;
constexpr uint64_t kChaseGoalMemory = 400;
constexpr uint32_t kChainWindowSlack = 3u;
constexpr int32_t kMaxAStarSlices = 64;
constexpr uint32_t kSafeBridgeMinTicks = 800u;     // never mud-hump onto/across an aging bridge that BridgePlanner is retiring
constexpr int64_t kTokenMilli = 1000;
constexpr int64_t kMinBudgetToLaunch = 5000;       // require >= 5 tokens of bucket headroom before launching a timed chain so bursts never incur debt

inline bool unsafe_bridge_tile(const sim::Grid& grid, sim::TileCoord t) noexcept {
    if (!grid.in_bounds(t) || !grid.has_bridge_at(t)) return false;
    return grid.get_cell(t).timer_ticks <= kSafeBridgeMinTicks;
}

inline int32_t sign_i32(int32_t v) noexcept { return v > 0 ? 1 : (v < 0 ? -1 : 0); }

inline bool fast_idle_type(sim::AntType type) noexcept {
    // Bomber, Fire, and Thief have 100 ms idle frame 0 (2 ticks); Worker, Combat, and Swimmer have 150 ms (3 ticks, Combat S = 125 ms).
    return type == sim::AntType::Bomber || type == sim::AntType::Fire || type == sim::AntType::Thief;
}

inline bool on_own_hill(const sim::Grid& grid, uint8_t seat, sim::TileCoord t) noexcept {
    for (const assets::AnthillSpawn& ah : grid.anthills()) {
        if (ah.team_id != seat) continue;
        const int32_t bx = static_cast<int32_t>(ah.x);
        const int32_t by = static_cast<int32_t>(ah.y);
        if (t.x >= bx && t.x <= bx + 3 && t.y >= by && t.y <= by + 3) return true;
    }
    return false;
}

inline int enemy_hill_at(const sim::Grid& grid, uint8_t seat, uint8_t ally, sim::TileCoord t) noexcept {
    for (const assets::AnthillSpawn& ah : grid.anthills()) {
        if (ah.team_id == seat || (ally < sim::MAX_PLAYERS && ah.team_id == ally)) continue;
        const int32_t bx = static_cast<int32_t>(ah.x);
        const int32_t by = static_cast<int32_t>(ah.y);
        if (t.x >= bx && t.x <= bx + 3 && t.y >= by && t.y <= by + 3) return static_cast<int>(ah.team_id);
    }
    return -1;
}

inline bool is_mud_tile(const sim::Grid& grid, sim::TileCoord t) noexcept {
    return grid.in_bounds(t) && grid.terrain_class_at(t) == sim::movement::kTerrainMud;
}

inline bool ant_occupied(const BotView& v, sim::TileCoord t, uint32_t ignore_ant = 0) noexcept {
    for (const AntView& a : v.mine()) {
        if (a.id != ignore_ant && a.tile == t) return true;
    }
    for (const AntView& e : v.others()) {
        if (e.tile == t) return true;
    }
    return false;
}

inline bool tile_clear_for_step(const BotView& v, uint8_t seat, const AntView& ant, sim::TileCoord t) noexcept {
    const sim::Grid& grid = v.grid();
    if (!grid.in_bounds(t)) return false;
    if (unsafe_bridge_tile(grid, t)) return false;
    if (v.powerup_at(t) != nullptr) return false;
    if (grid.has_bomb_at(t)) return false;
    if (grid.has_fire_at(t) && ant.type != sim::AntType::Fire) return false;
    if (ant_occupied(v, t, ant.id)) return false;
    if (ant.type == sim::AntType::Fire && grid.has_fire_at(t)) {
        return sim::movement::terrain_walkable(grid.terrain_class_at(t));
    }
    return MapInfo::walkable(grid, seat, t, v.walk_context());
}

inline bool owner_excluded(TaskId owner, const AntView& ant) noexcept {
    if (owner == StandardBot::kGate || owner == StandardBot::kGateGoals || owner == StandardBot::kField ||
        owner == StandardBot::kPlugs || owner == StandardBot::kHeadOn || owner == StandardBot::kPowerStand ||
        owner == StandardBot::kHazardSafety || owner == StandardBot::kIslands || owner == StandardBot::kExpedition ||
        owner == StandardBot::kMinerFlight || owner == StandardBot::kFlowerLink || owner == StandardBot::kFreeThief ||
        owner == StandardBot::kFerry || owner == StandardBot::kSwarm || owner == StandardBot::kWalls ||
        owner == StandardBot::kBombs || owner == StandardBot::kMines || owner == StandardBot::kSabotage) {
        return true;
    }
    if (owner == StandardBot::kSurvival && ant.hp <= 1u) return true;
    return false;
}

inline bool ant_busy_clip(sim::UnitState s) noexcept {
    return s != sim::UnitState::Idle && s != sim::UnitState::GuardIdle && s != sim::UnitState::Walking;
}

inline bool goal_is_clickable_move(const BotView& v, const AntView& ant, sim::TileCoord tile) noexcept {
    if (!v.has_grid() || !v.grid().in_bounds(tile)) return false;
    if (v.powerup_at(tile) != nullptr) return false;
    if (on_own_hill(v.grid(), v.seat(), tile)) return v.hill_enterable();
    if (enemy_hill_at(v.grid(), v.seat(), v.ally(), tile) >= 0) return ant.type == sim::AntType::Thief;
    return true;
}

inline bool goal_is_food_pile(const BotView& v, sim::TileCoord tile) noexcept {
    const MapInfo* map = v.map();
    if (map == nullptr) return false;
    for (const PileView& p : v.piles()) {
        if (p.remaining == 0) continue;
        if (tile == p.anchor || tile.chebyshev_dist(p.anchor) <= 2) return true;
        const PileInfo* info = map->pile(p.index);
        if (info == nullptr) continue;
        for (const sim::TileCoord& c : info->cells) {
            if (c == tile) return true;
        }
    }
    return false;
}

struct WalkWorld {
    const BotView& view;
    const sim::Grid& grid;
    sim::PathGridPool& pool;
    uint8_t seat;
    int32_t w;
    int32_t h;
    std::vector<uint8_t> walk;
    std::vector<uint8_t> fire;
    bool fire_ready{false};
    std::vector<uint8_t> blocking;

    WalkWorld(const BotView& v, sim::PathGridPool& p)
        : view(v),
          grid(v.grid()),
          pool(p),
          seat(v.seat()),
          w(static_cast<int32_t>(v.grid().width())),
          h(static_cast<int32_t>(v.grid().height())) {
        walk = v.walkable_mask(seat);
        const size_t n = static_cast<size_t>(std::max(w, 0)) * static_cast<size_t>(std::max(h, 0));
        blocking.assign(n, 0);
        for (const AntView& a : v.mine()) {
            if (!inside(a.tile)) continue;
            switch (a.state) {
                case sim::UnitState::Idle:
                case sim::UnitState::GuardIdle:
                case sim::UnitState::Stunned:
                case sim::UnitState::PoweringUp:
                case sim::UnitState::PlantingBomb:
                case sim::UnitState::DefusingBomb:
                case sim::UnitState::PlacingFire:
                case sim::UnitState::ExtinguishingFire:
                case sim::UnitState::HarvestingFood:
                    blocking[idx(a.tile)] = 1;
                    break;
                default:
                    break;
            }
        }
        for (const AntView& e : v.others()) {
            if (inside(e.tile)) blocking[idx(e.tile)] = 1;
        }
    }

    bool inside(sim::TileCoord t) const noexcept { return t.x >= 0 && t.y >= 0 && t.x < w && t.y < h; }
    size_t idx(sim::TileCoord t) const noexcept {
        return static_cast<size_t>(t.y) * static_cast<size_t>(w) + static_cast<size_t>(t.x);
    }

    const std::vector<uint8_t>& mask(bool fire_ant) {
        if (!fire_ant) return walk;
        if (!fire_ready) {
            fire_ready = true;
            fire = walk;
            for (const FireWallView& f : view.fire_walls()) {
                if (inside(f.tile) && sim::movement::terrain_walkable(grid.terrain_class_at(f.tile))) {
                    fire[idx(f.tile)] = 1;
                }
            }
        }
        return fire;
    }

    bool resolve_goal(const AntView& ant, sim::CommandType type, sim::TileCoord target, sim::TileCoord& goal,
                      bool& goal_ok) {
        goal_ok = false;
        if (!inside(target)) return false;
        const std::vector<uint8_t>& m = mask(ant.type == sim::AntType::Fire);
        for (const assets::AnthillSpawn& ah : grid.anthills()) {
            const int32_t bx = static_cast<int32_t>(ah.x);
            const int32_t by = static_cast<int32_t>(ah.y);
            if (target.x < bx || target.x > bx + 3 || target.y < by || target.y > by + 3) continue;
            if (ah.team_id == seat) {
                if (view.map() == nullptr) return false;
                int32_t best = -1;
                for (const sim::TileCoord& s : view.map()->hill(seat).starts) {
                    const int32_t d = ant.tile.chebyshev_dist(s);
                    if (best < 0 || d < best) {
                        best = d;
                        goal = s;
                    }
                }
                return best >= 0;
            }
            if (ant.type != sim::AntType::Thief || type == sim::CommandType::GroupAttack) return false;
            goal = sim::TileCoord{bx + 3, by + 2};
            goal_ok = true;
            return true;
        }
        const auto enterable = [&](sim::TileCoord t) { return inside(t) && m[idx(t)] != 0; };
        if (enterable(target)) {
            goal = target;
            return true;
        }
        if (MapInfo::can_step_onto(grid, seat, target, view.walk_context())) {
            const sim::TileCell& cell = grid.get_cell(target);
            if (cell.is_food) {
                goal = target;
                goal_ok = true;
                return true;
            }
        }
        for (int32_t d = 1; d < 5; ++d) {
            const auto try_t = [&](int32_t x, int32_t y) {
                if (!enterable(sim::TileCoord{x, y})) return false;
                goal = sim::TileCoord{x, y};
                return true;
            };
            if (target.x - d >= 0) {
                for (int32_t y = std::max<int32_t>(0, target.y - d); y <= target.y + d; ++y) {
                    if (try_t(target.x - d, y)) return true;
                }
            }
            for (int32_t y = std::max<int32_t>(0, target.y - d); y <= target.y + d; ++y) {
                if (try_t(target.x + d, y)) return true;
            }
            if (target.y - d >= 0) {
                for (int32_t x = std::max<int32_t>(0, target.x - d + 1); x <= target.x + d - 1; ++x) {
                    if (try_t(x, target.y - d)) return true;
                }
            }
            for (int32_t x = std::max<int32_t>(0, target.x - d + 1); x <= target.x + d - 1; ++x) {
                if (try_t(x, target.y + d)) return true;
            }
        }
        return false;
    }

    std::vector<sim::TileCoord> find_path(const AntView& ant, sim::TileCoord goal, bool goal_ok) {
        const std::vector<uint8_t>& m = mask(ant.type == sim::AntType::Fire);
        const sim::TileCoord start = ant.tile;
        const sim::PathSearch::StepCostFn cost = [&](sim::TileCoord a, sim::TileCoord b) -> uint32_t {
            if (!inside(b)) return kBlocked;
            if (b == goal && goal_ok) return MapInfo::step_cost(grid, a, b);
            if (m[idx(b)] == 0) return kBlocked;
            if (b != start && b != goal && blocking[idx(b)] != 0) return kBlocked;
            return MapInfo::step_cost(grid, a, b);
        };
        sim::PathSearch s(0, start, goal, static_cast<uint16_t>(h), static_cast<uint16_t>(w), pool,
                          grid.rules() == 0, grid.rules() == 2);
        for (int i = 0; i < kMaxAStarSlices && !s.finished(); ++i) {
            if (s.step(sim::PathSearch::kDefaultBudget, cost) == 0) break;
        }
        if (!s.finished()) return {};
        return s.path();
    }
};

// Build a timed mud-hump chain along an engine A* walk `path` (path[0] == ant.tile).
// Returns true and fills `out_steps` (2..5 clicks) when the ant crosses >= 2 mud/bridge tiles cleanly.
// `allow_dry_entry`: true for freshly issued orders (may step dry -> mud -> mud), false for already-walking ants.
// `final_click`: the clickable GroupMove tile to end the chain on (e.g. food pile, own hill entrance, enemy hill,
//                or a clear intermediate tile for GroupAttack chases).
// `extra_gap`: +1 safety tick when another timed chain or teammate path request may share pathmgr_run().
bool build_path_mud_hump_chain(const BotView& view, uint8_t seat, const AntView& ant,
                               const std::vector<sim::TileCoord>& path, bool allow_dry_entry,
                               sim::TileCoord final_click, bool end_on_final_click, bool stop_before_end,
                               uint32_t extra_gap, uint32_t max_chain_ticks, std::vector<ChainStep>& out_steps) {
    out_steps.clear();
    if (!view.has_grid() || path.size() < 3) return false;
    const sim::Grid& grid = view.grid();
    if (!grid.in_bounds(ant.tile) || path[0] != ant.tile) return false;
    if (unsafe_bridge_tile(grid, path[0])) return false;

    const bool start_mud = is_mud_tile(grid, path[0]);
    if (!start_mud && !allow_dry_entry) return false;
    if (!start_mud && !is_mud_tile(grid, path[1])) return false;

    // Count consecutive clear hops across mud/bridge tiles along `path`, capped at kMaxHops and `max_chain_ticks`
    // so live_chain_in_view in BotController never causes distant Priority::Normal orders to expire.
    const size_t max_idx = stop_before_end ? (path.size() > 3 ? path.size() - 3 : 0u) : (path.size() - 1);
    if (max_idx < 2) return false;

    const bool carrying = ant.holding || ant.carried_points > 0;
    size_t hops = 0;
    size_t mud_tiles_crossed = 0;
    uint32_t total_ticks = 0;
    for (size_t i = 1; i <= max_idx && hops < MudHump::kMaxHops; ++i) {
        const sim::TileCoord step_tile = path[i];
        const bool step_mud = is_mud_tile(grid, step_tile);
        const bool prev_mud = is_mud_tile(grid, path[i - 1]);
        if (!step_mud && !prev_mud) break;
        if (i < path.size() - 1 && !tile_clear_for_step(view, seat, ant, step_tile)) break;
        if (i == path.size() - 1 && !goal_is_clickable_move(view, ant, step_tile)) break;
        const int32_t sdx = sign_i32(step_tile.x - path[i - 1].x);
        const int32_t sdy = sign_i32(step_tile.y - path[i - 1].y);
        const uint32_t step_gap = mud_step_gap(ant.type, grid.terrain_class_at(path[i - 1]), sdx, sdy, carrying) + extra_gap;
        if (hops >= 2 && max_chain_ticks > 0 && total_ticks + step_gap > max_chain_ticks) break;
        // Stop once we step out of mud onto dry ground (include that exit snap if we already crossed >= 1 mud tile).
        if (step_mud) {
            ++mud_tiles_crossed;
            hops = i;
            total_ticks += step_gap;
        } else if (prev_mud && mud_tiles_crossed >= 1) {
            hops = i;
            total_ticks += step_gap;
            break;
        } else {
            break;
        }
    }

    // Require at least 2 mud/bridge tiles traversed (or starting on mud + crossing >= 1 mud tile + exit).
    const size_t total_mud = (start_mud ? 1u : 0u) + mud_tiles_crossed;
    if (hops < 2 || total_mud < 2) return false;

    // Choose two distinct valid destination tiles (`dest_final`, `dest_alt`) strictly ahead of steps `0..hops-1`
    // so:
    //  1) consecutive clicks alternate tiles (group_click_skips never skips a snap),
    //  2) at most one is on the own hill (kOrderHome skips any tile on own hill),
    //  3) the final click restores `final_click` when `end_on_final_click` is true.
    sim::TileCoord dest_final{-1, -1};
    sim::TileCoord dest_alt{-1, -1};
    const bool final_on_own_hill = on_own_hill(grid, seat, final_click);

    if (end_on_final_click && goal_is_clickable_move(view, ant, final_click)) {
        dest_final = final_click;
        // Prefer an alternate clear tile on `path` at index >= hops (and != final_click, not on own hill).
        for (size_t idx = hops; idx < path.size(); ++idx) {
            const sim::TileCoord cand = path[idx];
            if (cand == dest_final || cand == ant.tile) continue;
            if (final_on_own_hill && on_own_hill(grid, seat, cand)) continue;
            if (tile_clear_for_step(view, seat, ant, cand)) {
                dest_alt = cand;
                break;
            }
        }
        // If `path[hops]` was `dest_final` itself, try one tile beyond `path[hops]` in the heading direction.
        if (dest_alt.x < 0) {
            const int32_t hdx = sign_i32(path[hops].x - path[hops - 1].x);
            const int32_t hdy = sign_i32(path[hops].y - path[hops - 1].y);
            const sim::TileCoord beyond{path[hops].x + hdx, path[hops].y + hdy};
            if (beyond != dest_final && !(final_on_own_hill && on_own_hill(grid, seat, beyond)) &&
                tile_clear_for_step(view, seat, ant, beyond)) {
                dest_alt = beyond;
            }
        }
        // Fallback: shorten by 1 hop so `path[hops]` is strictly ahead of all prior steps.
        if (dest_alt.x < 0 && hops > 2) {
            --hops;
            const sim::TileCoord cand = path[hops];
            if (cand != dest_final && !(final_on_own_hill && on_own_hill(grid, seat, cand)) &&
                tile_clear_for_step(view, seat, ant, cand)) {
                dest_alt = cand;
            }
        }
    } else {
        // Chase / intermediate move: pick two clear tiles on `path` at or past `hops`.
        const sim::TileCoord cand_a = path[hops];
        if (tile_clear_for_step(view, seat, ant, cand_a)) {
            dest_final = cand_a;
            if (hops + 1 < path.size() && tile_clear_for_step(view, seat, ant, path[hops + 1]) &&
                path[hops + 1] != dest_final) {
                dest_alt = path[hops + 1];
            } else {
                const int32_t hdx = sign_i32(path[hops].x - path[hops - 1].x);
                const int32_t hdy = sign_i32(path[hops].y - path[hops - 1].y);
                const sim::TileCoord beyond{path[hops].x + hdx, path[hops].y + hdy};
                if (beyond != dest_final && tile_clear_for_step(view, seat, ant, beyond)) {
                    dest_alt = beyond;
                } else if (hops > 2 && tile_clear_for_step(view, seat, ant, path[hops - 1])) {
                    --hops;
                    dest_final = path[hops + 1];
                    dest_alt = path[hops];
                }
            }
        }
    }

    if (dest_final.x < 0 || dest_alt.x < 0 || dest_final == dest_alt) return false;

    const size_t total_clicks = hops + 1;
    out_steps.reserve(total_clicks);
    for (size_t i = 0; i < total_clicks; ++i) {
        ChainStep cs;
        // Parity ensures step `total_clicks - 1` ALWAYS lands on `dest_final`.
        const bool use_final = ((total_clicks - 1 - i) % 2 == 0);
        cs.tile = use_final ? dest_final : dest_alt;
        cs.pickup = false;
        if (i == 0) {
            cs.gap_lo = 0u;
            cs.gap_hi = 0u;
        } else {
            const sim::TileCoord prev = path[i - 1];
            const sim::TileCoord cur = path[i];
            const int32_t dx = sign_i32(cur.x - prev.x);
            const int32_t dy = sign_i32(cur.y - prev.y);
            const uint8_t from_terr = grid.terrain_class_at(prev);
            const uint32_t gap = mud_step_gap(ant.type, from_terr, dx, dy, carrying) + extra_gap;
            cs.gap_lo = gap;
            cs.gap_hi = gap + kChainWindowSlack;
        }
        out_steps.push_back(cs);
    }
    return out_steps.size() >= 2;
}

void push_chunked(std::vector<Intent>& into, Intent in) {
    const size_t cap = sim::kMaxCommandAnts;
    if (in.command.ants.size() <= cap) {
        into.push_back(std::move(in));
        return;
    }
    const std::vector<uint32_t> all = in.command.ants;
    for (size_t i = 0; i < all.size(); i += cap) {
        Intent part = in;
        part.command.ants.assign(all.begin() + static_cast<std::ptrdiff_t>(i),
                                 all.begin() + static_cast<std::ptrdiff_t>(std::min(all.size(), i + cap)));
        into.push_back(std::move(part));
    }
}

}  // namespace

uint32_t mud_hump_gap(sim::AntType type, int32_t dx, int32_t dy, bool carrying) noexcept {
    const bool diag = dx != 0 && dy != 0;
    const bool fast = fast_idle_type(type);
    if (diag) {
        const bool nw = dx < 0 && dy < 0;
        if (fast) {
            if (nw && ((type == sim::AntType::Thief && !carrying) || (type == sim::AntType::Bomber && carrying))) {
                return 19u;
            }
            return 18u;
        }
        if (nw && (type == sim::AntType::Combat || (type == sim::AntType::Worker && !carrying))) {
            return 20u;
        }
        return 19u;
    }
    const bool neg = dx < 0 || dy < 0;
    if (fast) return neg ? 15u : 14u;
    return neg ? 16u : 15u;
}

uint32_t mud_step_gap(sim::AntType type, uint8_t from_terrain, int32_t dx, int32_t dy, bool carrying) noexcept {
    if (from_terrain == sim::movement::kTerrainMud) {
        return mud_hump_gap(type, dx, dy, carrying);
    }
    const bool diag = dx != 0 && dy != 0;
    const bool neg = dx < 0 || dy < 0;
    const bool fast = fast_idle_type(type);
    switch (from_terrain) {
        case sim::movement::kTerrainSand:
            if (diag) return fast ? 9u : 10u;
            return fast ? (neg ? 8u : 7u) : (neg ? 9u : 8u);
        case sim::movement::kTerrainDirt:
            if (diag) return fast ? 12u : 13u;
            return fast ? (neg ? 11u : 9u) : (neg ? 12u : 10u);
        case sim::movement::kTerrainGrass:
        default:
            if (diag) return fast ? 10u : 11u;
            return fast ? (neg ? 9u : 8u) : (neg ? 10u : 9u);
    }
}

bool build_straight_mud_hump_chain(const BotView& view, uint8_t seat, const AntView& ant, sim::TileCoord goal,
                                   std::vector<ChainStep>& out_steps) {
    out_steps.clear();
    if (!view.has_grid()) return false;
    const sim::Grid& grid = view.grid();
    if (!is_mud_tile(grid, ant.tile)) return false;
    const int32_t dx = sign_i32(goal.x - ant.tile.x);
    const int32_t dy = sign_i32(goal.y - ant.tile.y);
    if (dx == 0 && dy == 0) return false;

    int32_t mud_steps = 0;
    sim::TileCoord last_ok = ant.tile;
    for (int32_t s = 1; s <= static_cast<int32_t>(MudHump::kMaxHops); ++s) {
        const sim::TileCoord step_tile{ant.tile.x + dx * s, ant.tile.y + dy * s};
        if (!tile_clear_for_step(view, seat, ant, step_tile)) break;
        last_ok = step_tile;
        if (is_mud_tile(grid, step_tile)) {
            ++mud_steps;
        } else {
            break;
        }
    }
    if (mud_steps < 2 || last_ok == ant.tile) return false;

    const sim::TileCoord dest_a = last_ok;
    sim::TileCoord dest_b{-1, -1};
    const sim::TileCoord beyond{last_ok.x + dx, last_ok.y + dy};
    if (tile_clear_for_step(view, seat, ant, beyond)) {
        dest_b = beyond;
    } else {
        const sim::TileCoord prev{last_ok.x - dx, last_ok.y - dy};
        if (prev != ant.tile && tile_clear_for_step(view, seat, ant, prev)) dest_b = prev;
    }
    if (dest_b.x < 0 || dest_b == dest_a) return false;

    const bool carrying = ant.holding || ant.carried_points > 0;
    const uint32_t gap = mud_hump_gap(ant.type, dx, dy, carrying);
    const size_t clicks = static_cast<size_t>(std::min<int32_t>(mud_steps, static_cast<int32_t>(MudHump::kMaxHops)));
    out_steps.reserve(clicks);
    for (size_t i = 0; i < clicks; ++i) {
        ChainStep cs;
        cs.tile = (i % 2 == 0) ? dest_a : dest_b;
        cs.pickup = false;
        cs.gap_lo = i == 0 ? 0u : gap;
        cs.gap_hi = i == 0 ? 0u : gap + kChainWindowSlack;
        out_steps.push_back(cs);
    }
    return true;
}

size_t MudHump::count_active_chains(uint64_t now) const noexcept {
    size_t n = 0;
    for (const ActiveChain& ch : chains_) {
        if (ch.active && now < ch.expires_tick) ++n;
    }
    return n;
}

bool MudHump::ant_has_active_chain(uint32_t ant, uint64_t now) const noexcept {
    for (const ActiveChain& ch : chains_) {
        if (ch.ant == ant && ch.active && now < ch.expires_tick) return true;
    }
    return false;
}

void MudHump::prune(const BotView& view, uint64_t now) {
    std::set<uint32_t> alive;
    for (const AntView& a : view.mine()) alive.insert(a.id);

    for (auto it = goals_.begin(); it != goals_.end();) {
        const uint64_t ttl = (it->second.type == sim::CommandType::GroupAttack) ? kChaseGoalMemory
                             : goal_is_food_pile(view, it->second.tile)         ? kPileGoalMemory
                                                                                : kGoalMemory;
        if (alive.count(it->first) == 0 || now > it->second.since + ttl) {
            it = goals_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = tracks_.begin(); it != tracks_.end();) {
        if (alive.count(it->first) == 0) it = tracks_.erase(it);
        else ++it;
    }
    for (auto it = cooldown_until_.begin(); it != cooldown_until_.end();) {
        if (alive.count(it->first) == 0 || now >= it->second) it = cooldown_until_.erase(it);
        else ++it;
    }
    for (size_t i = 0; i < chains_.size();) {
        const ActiveChain& ch = chains_[i];
        if (ch.drained || alive.count(ch.ant) == 0 || now >= ch.expires_tick) {
            chains_.erase(chains_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

void MudHump::apply(const BotView& view, const LevelPlan& plan, const Profile& profile, const AntLedger& ledger,
                    Orders& orders, bool gate_usable) {
    if (!plan.mud_hump || !view.has_grid() || view.map() == nullptr) {
        goals_.clear();
        tracks_.clear();
        cooldown_until_.clear();
        chains_.clear();
        return;
    }

    const uint64_t now = view.tick();
    const uint8_t seat = view.seat();
    const sim::Grid& grid = view.grid();
    prune(view, now);

    // Refill our client-side mirror of the seat's command bucket (starts at 1 token when match starts, refills at rate_milli_cps / 20 per tick).
    const int64_t max_tokens = static_cast<int64_t>(profile.burst) * kTokenMilli;
    if (!budget_initialized_) {
        budget_initialized_ = true;
        est_tokens_milli_ = std::min<int64_t>(kTokenMilli, max_tokens);
        last_refill_tick_ = now;
    } else if (now > last_refill_tick_) {
        const uint64_t dt = now - last_refill_tick_;
        const int64_t gained = static_cast<int64_t>(dt) * static_cast<int64_t>(profile.rate_milli_cps) / 20;
        est_tokens_milli_ = std::min<int64_t>(max_tokens, est_tokens_milli_ + gained);
        last_refill_tick_ = now;
    }
    const int64_t queued_cost = static_cast<int64_t>(orders.intents().size()) * kTokenMilli;
    const int64_t effective_budget = est_tokens_milli_ - queued_cost;
    const bool budget_ok = effective_budget >= std::min<int64_t>(kMinBudgetToLaunch, max_tokens - 2 * kTokenMilli);

    // Update tile-entry timestamps for every own ant so mid-journey mud-humping fires cleanly on tile entry.
    // If an ant just showed CantGo, forget its remembered goal so we never retry a refused destination.
    std::unordered_map<uint32_t, const AntView*> mine;
    mine.reserve(view.mine().size());
    bool any_pending_path = false;
    for (const AntView& a : view.mine()) {
        mine[a.id] = &a;
        if (view.has_pending_path(a.id)) any_pending_path = true;
        if (a.state == sim::UnitState::CantGo) {
            goals_.erase(a.id);
            for (ActiveChain& ch : chains_) {
                if (ch.ant == a.id && !ch.drained) {
                    ch.active = false;
                    ch.drained = true;
                }
            }
        }
        auto it = tracks_.find(a.id);
        if (it == tracks_.end() || it->second.tile != a.tile) {
            tracks_[a.id] = TileTrack{a.tile, now};
        }
    }

    // Track whether any urgent, special-ability, or pickup order is queued this look (avoid competing for camera/tokens).
    bool urgent_in_look = false;
    bool priority_chore_in_look = false;
    for (const Intent& in : orders.intents()) {
        if (in.priority == Priority::Urgent) urgent_in_look = true;
        if (in.pickup || in.command.type == sim::CommandType::GroupSpecial) priority_chore_in_look = true;
    }
    // Keep multi-ant mud-hump chains <= 52 ticks (3 full mud hops, strictly below Hard intent_ttl=60) so
    // BotController's live_chain_in_view guard never causes distant Priority::Normal orders (e.g. WallTask) to expire,
    // while single-ant / solo trenches can still chain up to kMaxHops.
    const uint32_t max_chain_ticks = view.mine().size() > 1 ? 52u : 0u;

    std::unique_ptr<WalkWorld> world;
    const auto get_world = [&]() -> WalkWorld& {
        if (!world) world = std::make_unique<WalkWorld>(view, pool_);
        return *world;
    };

    const auto register_chain = [&](uint32_t ant_id, const std::vector<ChainStep>& steps, const sim::Command* orig,
                                    Priority prio) {
        orders.chain(ant_id, steps, prio);
        ActiveChain ch;
        ch.ant = ant_id;
        ch.tiles.reserve(steps.size());
        uint64_t total_gap = 0;
        for (const ChainStep& cs : steps) {
            ch.tiles.push_back(cs.tile);
            total_gap += cs.gap_hi;
        }
        if (orig != nullptr) {
            ch.original = *orig;
            ch.has_original = true;
        }
        const uint64_t react_pad = static_cast<uint64_t>(profile.reaction_delay) * 2u + profile.intent_ttl + 20u;
        ch.created_tick = now;
        ch.expires_tick = now + total_gap + react_pad;
        chains_.push_back(std::move(ch));
        ++chains_emitted_;
        clicks_emitted_ += static_cast<uint32_t>(steps.size());
    };

    const auto cancel_chains_for = [&](uint32_t ant_id) -> bool {
        bool had_active = false;
        for (ActiveChain& ch : chains_) {
            if (ch.ant == ant_id && !ch.drained) {
                if (ch.active && now < ch.expires_tick) had_active = true;
                ch.active = false;
                ch.drained = true;
            }
        }
        if (had_active) {
            cooldown_until_[ant_id] = std::max(cooldown_until_[ant_id], now + 16u);
        }
        return had_active;
    };

    size_t active_chains = count_active_chains(now);
    const HillInfo& own_hill = view.map()->hill(seat);

    // ---- 1. Process newly proposed orders in `orders` ----
    std::set<uint32_t> named_this_look;
    std::vector<Intent> kept;
    struct PendingChain {
        uint32_t ant{0};
        std::vector<ChainStep> steps;
        sim::Command original;
        Priority priority{Priority::Normal};
    };
    std::vector<PendingChain> new_chains;

    {
        std::vector<Intent>& intents = orders.edit();
        kept.reserve(intents.size());
        for (Intent& in : intents) {
            const sim::CommandType ctype = in.command.type;
            const bool is_move = ctype == sim::CommandType::GroupMove;
            const bool is_attack = ctype == sim::CommandType::GroupAttack;
            const bool is_special = ctype == sim::CommandType::GroupSpecial;

            // Leave pickups, follow-up combat clicks, volleys, existing timed chains, stops, hatches, alliances untouched.
            if (in.command.ants.empty() || in.pickup || in.follow_up || in.volley || in.chain != 0 ||
                (!is_move && !is_attack && !is_special)) {
                for (const uint32_t id : in.command.ants) {
                    named_this_look.insert(id);
                    cancel_chains_for(id);
                    // Clear any stale remembered move goal so mid-journey mud-humping NEVER hijacks a pickup,
                    // follow-up strike, volley, stop, or another task's timed chain!
                    goals_.erase(id);
                    if (in.chain != 0) {
                        // Another task (e.g. RetreatTask) already launched a timed chain for this ant.
                        cooldown_until_[id] = now + 56u;
                    }
                }
                kept.push_back(std::move(in));
                continue;
            }

            const sim::TileCoord target{in.command.tile_x, in.command.tile_y};
            const bool thief_raid_special = is_special && enemy_hill_at(grid, seat, view.ally(), target) >= 0;

            // Never interrupt non-raid special ability casts (plant/defuse bomb, ignite/extinguish fire, bridge build/demolish).
            if (is_special && !thief_raid_special) {
                for (const uint32_t id : in.command.ants) {
                    named_this_look.insert(id);
                    cancel_chains_for(id);
                    goals_.erase(id);
                }
                kept.push_back(std::move(in));
                continue;
            }

            // Identify enemy target ant id if this is a GroupAttack chase.
            uint32_t attack_target_id = 0;
            if (is_attack) {
                for (const AntView& e : view.others()) {
                    if (e.tile == target && !(view.ally() < sim::MAX_PLAYERS && e.team == view.ally())) {
                        attack_target_id = e.id;
                        break;
                    }
                }
            }

            std::vector<uint32_t> stay;
            stay.reserve(in.command.ants.size());
            for (const uint32_t id : in.command.ants) {
                named_this_look.insert(id);
                // Any fresh task order for `id` supersedes any prior in-flight mud-hump chain in BotController;
                // drain the old chain immediately so handle_command() NEVER swallows the new order's Fate::Sent.
                cancel_chains_for(id);
                active_chains = count_active_chains(now) + new_chains.size();
                const auto mi = mine.find(id);
                if (mi == mine.end()) {
                    stay.push_back(id);
                    continue;
                }
                const AntView& a = *mi->second;

                // Record the ant's destination so mid-journey mud-humping knows where it is headed later.
                Goal g;
                g.type = ctype;
                g.tile = target;
                g.priority = in.priority;
                g.since = now;
                g.target_ant = attack_target_id;
                g.resume_pending = false;
                goals_[id] = g;

                const TaskId owner = ledger.owner(id);
                const auto cd = cooldown_until_.find(id);
                const bool on_cooldown = cd != cooldown_until_.end() && now < cd->second;
                const bool yield_to_chore = priority_chore_in_look && in.priority != Priority::Urgent;
                const bool near_own_gate = gate_usable && own_hill.present && (a.holding || a.carried_points > 0) &&
                                           a.tile.chebyshev_dist(own_hill.entrance) <= 4;
                const bool skip_swimmer = a.type == sim::AntType::Swimmer && !is_mud_tile(grid, a.tile);
                const bool too_close_attack = is_attack && a.tile.chebyshev_dist(target) <= 3;
                const bool too_close_raid = thief_raid_special && a.tile.chebyshev_dist(target) <= 3;
                const bool too_close_food = is_move && goal_is_food_pile(view, target) && a.tile.chebyshev_dist(target) <= 2;

                if (!budget_ok || active_chains >= kMaxConcurrentChains || on_cooldown || yield_to_chore ||
                    ant_has_active_chain(id, now) || a.hp <= 1u ||
                    owner_excluded(owner, a) || skip_swimmer || near_own_gate || too_close_attack || too_close_raid ||
                    too_close_food || ant_busy_clip(a.state) || unsafe_bridge_tile(grid, a.tile)) {
                    stay.push_back(id);
                    continue;
                }
                if (thief_raid_special && a.type != sim::AntType::Thief) {
                    stay.push_back(id);
                    continue;
                }

                // Quick cheap filter: only invoke A* if `a.tile` is mud OR any adjacent tile is mud.
                bool mud_near = is_mud_tile(grid, a.tile);
                if (!mud_near) {
                    for (int32_t dy = -1; dy <= 1 && !mud_near; ++dy) {
                        for (int32_t dx = -1; dx <= 1 && !mud_near; ++dx) {
                            if (dx == 0 && dy == 0) continue;
                            if (is_mud_tile(grid, sim::TileCoord{a.tile.x + dx, a.tile.y + dy})) mud_near = true;
                        }
                    }
                }
                if (!mud_near) {
                    stay.push_back(id);
                    continue;
                }

                WalkWorld& ww = get_world();
                sim::TileCoord resolved{};
                bool goal_ok = false;
                if (!ww.resolve_goal(a, ctype, target, resolved, goal_ok) || resolved == a.tile) {
                    stay.push_back(id);
                    continue;
                }
                const std::vector<sim::TileCoord> path = ww.find_path(a, resolved, goal_ok);
                if (path.size() < 3) {
                    stay.push_back(id);
                    continue;
                }

                const bool end_on_final = is_move || thief_raid_special;
                const bool stop_before = is_attack;
                const uint32_t extra_gap = (active_chains > 0 || any_pending_path) ? 1u : 0u;
                std::vector<ChainStep> steps;
                if (!build_path_mud_hump_chain(view, seat, a, path, true, target, end_on_final, stop_before, extra_gap,
                                               max_chain_ticks, steps)) {
                    stay.push_back(id);
                    continue;
                }

                if (is_attack) goals_[id].resume_pending = true;
                PendingChain pc;
                pc.ant = id;
                pc.steps = std::move(steps);
                pc.original = in.command;
                pc.original.ants = {id};
                pc.priority = in.priority;
                new_chains.push_back(std::move(pc));
                ++active_chains;
                ++order_chains_;
            }

            if (!stay.empty()) {
                in.command.ants = std::move(stay);
                push_chunked(kept, std::move(in));
            }
        }
        intents.swap(kept);
    }

    for (const PendingChain& pc : new_chains) {
        register_chain(pc.ant, pc.steps, &pc.original, pc.priority);
    }
    active_chains = count_active_chains(now);

    // ---- 2. Re-issue attack after a mud-hump chase chain finished ----
    for (auto& entry : goals_) {
        const uint32_t id = entry.first;
        Goal& g = entry.second;
        if (!g.resume_pending || g.type != sim::CommandType::GroupAttack) continue;
        if (named_this_look.count(id) != 0 || ant_has_active_chain(id, now)) continue;
        const auto mi = mine.find(id);
        if (mi == mine.end()) {
            g.resume_pending = false;
            continue;
        }
        const AntView& a = *mi->second;
        if (ant_busy_clip(a.state) || a.hp <= 1u) {
            g.resume_pending = false;
            continue;
        }
        // Locate target ant (alive, non-ally, not on hill or powerup).
        const AntView* foe = nullptr;
        for (const AntView& e : view.others()) {
            if (e.id == g.target_ant && !(view.ally() < sim::MAX_PLAYERS && e.team == view.ally())) {
                foe = &e;
                break;
            }
        }
        if (foe == nullptr || view.powerup_at(foe->tile) != nullptr ||
            on_own_hill(grid, seat, foe->tile) || enemy_hill_at(grid, seat, view.ally(), foe->tile) >= 0) {
            g.resume_pending = false;
            continue;
        }
        if (a.idle() || a.tile.chebyshev_dist(foe->tile) <= 3) {
            orders.attack({id}, foe->tile, Priority::Urgent);
            g.tile = foe->tile;
            g.since = now;
            g.resume_pending = false;
            named_this_look.insert(id);
            ++chase_reissues_;
        }
    }

    // ---- 3. Mid-journey mud-humping for already-walking ants on mud/bridges ----
    // Covers engine auto-haul home after harvesting/raiding, engine auto-return to a food pile after banking,
    // long trenches spanning multiple 4-hop chains, and ants that started on grass and just entered mud.
    if (!budget_ok || active_chains >= kMaxConcurrentChains) return;

    struct Candidate {
        const AntView* ant{nullptr};
        sim::CommandType type{sim::CommandType::GroupMove};
        sim::TileCoord target{-1, -1};
        Priority priority{Priority::Normal};
        int score{0};
        bool is_carrier{false};
        bool is_attack{false};
        bool is_raid{false};
    };
    std::vector<Candidate> cands;

    for (const AntView& a : view.mine()) {
        if (named_this_look.count(a.id) != 0) continue;
        if (a.state != sim::UnitState::Walking || a.hp <= 1u) continue;
        if (!is_mud_tile(grid, a.tile)) continue;
        if (ant_has_active_chain(a.id, now)) continue;
        const auto cd = cooldown_until_.find(a.id);
        if (cd != cooldown_until_.end() && now < cd->second) continue;

        const TaskId owner = ledger.owner(a.id);
        if (owner_excluded(owner, a)) continue;

        // Only trigger mid-journey chain right on tile entry (0..3 ticks after border crossing) so click 0 lands
        // right on or before the tile centre instead of snapping backward from the far half of the tile.
        const auto tr = tracks_.find(a.id);
        if (tr != tracks_.end() && now > tr->second.entered_tick) continue;
        // Never restart a chain on the same tick window a prior chain just ended (wait until the ant enters a fresh mud tile).
        const auto cd2 = cooldown_until_.find(a.id);
        if (cd2 != cooldown_until_.end() && tr != tracks_.end() && tr->second.entered_tick < cd2->second) continue;

        const bool carrying = a.holding || a.carried_points > 0;
        if (carrying) {
            if (!view.hill_enterable() || !own_hill.present) continue;
            if (gate_usable) {
                // GateTask manages every carrier's exact staging slot / entrance click; only mud-hump along GateTask's
                // already-ordered move goal (never inject an entrance click behind GateTask's back or unpark a carrier).
                if (a.tile.chebyshev_dist(own_hill.entrance) <= 4) continue;
                const auto gi = goals_.find(a.id);
                if (gi == goals_.end() || gi->second.type != sim::CommandType::GroupMove) continue;
                const sim::TileCoord gtile = gi->second.tile;
                if (!grid.in_bounds(gtile) || a.tile.chebyshev_dist(gtile) <= 2) continue;
                if (!goal_is_clickable_move(view, a, gtile)) continue;
                Candidate cand;
                cand.ant = &a;
                cand.type = sim::CommandType::GroupMove;
                cand.target = gtile;
                cand.priority = gi->second.priority;
                cand.score = 80;
                cand.is_carrier = true;
                cands.push_back(cand);
                continue;
            }
            if (a.tile.chebyshev_dist(own_hill.entrance) <= 2) continue;
            Candidate cand;
            cand.ant = &a;
            cand.type = sim::CommandType::GroupMove;
            cand.target = own_hill.entrance;
            cand.priority = Priority::Normal;
            cand.score = 80;
            cand.is_carrier = true;
            cands.push_back(cand);
            continue;
        }

        const auto gi = goals_.find(a.id);
        if (gi == goals_.end()) continue;
        const Goal& g = gi->second;
        if (g.tile.x < 0 || !grid.in_bounds(g.tile)) continue;
        if (g.type == sim::CommandType::GroupAttack) {
            // Update target position if the chased enemy moved.
            sim::TileCoord chase_tile = g.tile;
            bool found = false;
            for (const AntView& e : view.others()) {
                if (e.id == g.target_ant && !(view.ally() < sim::MAX_PLAYERS && e.team == view.ally())) {
                    chase_tile = e.tile;
                    found = true;
                    break;
                }
            }
            if (!found || a.tile.chebyshev_dist(chase_tile) <= 3) continue;
            Candidate cand;
            cand.ant = &a;
            cand.type = sim::CommandType::GroupAttack;
            cand.target = chase_tile;
            cand.priority = Priority::Urgent;
            cand.score = 100;
            cand.is_attack = true;
            cands.push_back(cand);
            continue;
        }

        const bool raid_goal = g.type == sim::CommandType::GroupSpecial && a.type == sim::AntType::Thief &&
                               enemy_hill_at(grid, seat, view.ally(), g.tile) >= 0;
        if (g.type != sim::CommandType::GroupMove && !raid_goal) continue;
        if (a.tile.chebyshev_dist(g.tile) <= (raid_goal ? 3 : 2)) continue;
        if (!goal_is_clickable_move(view, a, g.tile)) continue;

        Candidate cand;
        cand.ant = &a;
        cand.type = g.type;
        cand.target = g.tile;
        cand.priority = g.priority;
        cand.score = raid_goal ? 95 : (g.priority == Priority::Urgent ? 90 : 60);
        cand.is_raid = raid_goal;
        cands.push_back(cand);
    }

    if (cands.empty()) return;

    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.ant->id < b.ant->id;
    });

    for (const Candidate& cand : cands) {
        if (active_chains >= kMaxConcurrentChains) break;
        // Don't spend tokens/camera hold on routine mid-journey mud-humps on a look with urgent, pickup, or special clicks queued.
        if ((urgent_in_look || priority_chore_in_look) && cand.priority != Priority::Urgent && !cand.is_carrier && !cand.is_raid) continue;

        WalkWorld& ww = get_world();
        sim::TileCoord resolved{};
        bool goal_ok = false;
        if (!ww.resolve_goal(*cand.ant, cand.type, cand.target, resolved, goal_ok) || resolved == cand.ant->tile) {
            continue;
        }
        const std::vector<sim::TileCoord> path = ww.find_path(*cand.ant, resolved, goal_ok);
        if (path.size() < 3) continue;

        const bool end_on_final = !cand.is_attack;
        const bool stop_before = cand.is_attack;
        const uint32_t extra_gap = (active_chains > 0 || any_pending_path) ? 1u : 0u;
        std::vector<ChainStep> steps;
        if (!build_path_mud_hump_chain(view, seat, *cand.ant, path, false, cand.target, end_on_final, stop_before,
                                       extra_gap, max_chain_ticks, steps)) {
            continue;
        }

        if (cand.is_attack) {
            auto gi = goals_.find(cand.ant->id);
            if (gi != goals_.end()) gi->second.resume_pending = true;
        }
        const Priority chain_prio = cand.priority == Priority::Urgent ? Priority::Urgent : Priority::Background;
        register_chain(cand.ant->id, steps, nullptr, chain_prio);
        ++active_chains;
        ++walking_chains_;
        if (cand.is_carrier) ++carrier_chains_;
    }
}

std::vector<sim::Command> MudHump::handle_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    if (fate == Bot::Fate::Sent && budget_initialized_) {
        est_tokens_milli_ -= kTokenMilli;
    }
    std::vector<sim::Command> out;
    if (command.type != sim::CommandType::GroupMove || command.ants.size() != 1 || chains_.empty()) {
        out.push_back(command);
        return out;
    }
    const uint32_t id = command.ants[0];
    const sim::TileCoord tile{command.tile_x, command.tile_y};
    for (ActiveChain& ch : chains_) {
        if (ch.drained || ch.ant != id) continue;
        if (ch.next_step < ch.tiles.size() && ch.tiles[ch.next_step] == tile) {
            const bool is_step0 = ch.next_step == 0;
            ++ch.next_step;
            if (fate == Bot::Fate::Sent) {
                ch.last_sent_tick = tick;
                if (ch.next_step >= ch.tiles.size()) {
                    ch.active = false;
                    ch.drained = true;
                    // Wait until the ant crosses into the next tile after the final snap (~14-19 ticks) so we never
                    // fire a back-to-back chain click 0 while the ant is still halfway across the post-chain tile.
                    cooldown_until_[id] = tick + 12u;
                }
            } else {
                ch.active = false;
                if (ch.next_step >= ch.tiles.size()) ch.drained = true;
            }
            if (is_step0 && ch.has_original) out.push_back(ch.original);
            return out;
        }
    }
    out.push_back(command);
    return out;
}

}  // namespace ants::ai
