#include "ants_ai/hazard_safety.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <deque>
#include <vector>

#include "ants_ai/map_info.hpp"
#include "ants_sim/movement_tables.hpp"
#include "standard_tasks_shared.hpp"

namespace ants::ai {

namespace {

constexpr int32_t kDx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr int32_t kDy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
constexpr uint64_t kPostKillWindowTicks = 60;
constexpr uint64_t kRepositionTimeoutTicks = 120;
constexpr uint64_t kRepositionCooldownTicks = 40;
constexpr uint64_t kTrappedSacrificeIdleTicks = 160;   // 8 seconds trapped with zero reachable paths before triggering strategic self-sacrifice
constexpr uint8_t kTrappedSacrificeMaxHp = 4;          // too hurt to survive/clear normally (plain bomb-hit requires 8 HP; <= 2 HP is fatal)
constexpr size_t kTrappedFloodLimit = 512;             // bounded pocket size: a pocket larger than 512 safe tiles is open ground, not a trap

bool inside_own_hill(const sim::Grid& grid, uint8_t seat, sim::TileCoord tile) noexcept {
    for (const assets::AnthillSpawn& hill : grid.anthills()) {
        if (hill.team_id == seat &&
            tile.x >= static_cast<int32_t>(hill.x) && tile.x <= static_cast<int32_t>(hill.x) + 3 &&
            tile.y >= static_cast<int32_t>(hill.y) && tile.y <= static_cast<int32_t>(hill.y) + 3) {
            return true;
        }
    }
    return false;
}

bool is_ally_team(const BotView& view, uint8_t team) noexcept {
    return view.ally() < sim::MAX_PLAYERS && team == view.ally();
}

bool direct_box_bomb_fire_free(const sim::Grid& grid, sim::AntType ant_type, sim::TileCoord from, sim::TileCoord to) noexcept {
    const int32_t x0 = std::min(from.x, to.x);
    const int32_t x1 = std::max(from.x, to.x);
    const int32_t y0 = std::min(from.y, to.y);
    const int32_t y1 = std::max(from.y, to.y);
    for (int32_t y = y0; y <= y1; ++y) {
        for (int32_t x = x0; x <= x1; ++x) {
            if (x == from.x && y == from.y) continue;
            const sim::TileCoord t{x, y};
            if (!grid.in_bounds(t)) continue;
            if (grid.has_bomb_at(t)) return false;
            if (ant_type != sim::AntType::Fire && grid.has_fire_at(t)) return false;
        }
    }
    return true;
}

bool has_non_water_hazard_nearby(const sim::Grid& grid, sim::TileCoord pos, sim::AntType ant_type, int32_t radius) noexcept {
    for (int32_t dy = -radius; dy <= radius; ++dy) {
        for (int32_t dx = -radius; dx <= radius; ++dx) {
            const sim::TileCoord t{pos.x + dx, pos.y + dy};
            if (!grid.in_bounds(t)) continue;
            if (grid.has_bomb_at(t)) return true;
            if (ant_type != sim::AntType::Fire && grid.has_fire_at(t)) return true;
        }
    }
    return false;
}

bool is_dying_enemy(const BotView& view, const AntView& e) noexcept {
    if (e.hp == 0 || e.state == sim::UnitState::Dead || e.state == sim::UnitState::Drowning) return true;
    if (view.has_grid() && e.type != sim::AntType::Swimmer &&
        view.grid().terrain_class_at(e.tile) == sim::movement::kTerrainWater) {
        return true;
    }
    return false;
}

}  // namespace

bool is_hazard_tile(const sim::Grid& grid, sim::TileCoord tile, sim::AntType ant_type) noexcept {
    if (!grid.in_bounds(tile)) return false;
    // VOLCANO.LVL (#418): molten lava and a telegraphed splash target burn every ant type (no hazard on any other map).
    if (grid.volcano() && (grid.hazards().lava_at(tile.x, tile.y) || grid.hazards().warning_at(tile.x, tile.y))) return true;
    if (ant_type == sim::AntType::Swimmer) return false;
    if (grid.terrain_class_at(tile) == sim::movement::kTerrainWater) return true;
    if (grid.has_bomb_at(tile)) return true;
    if (ant_type != sim::AntType::Fire && grid.has_fire_at(tile)) return true;
    return false;
}

int32_t nearest_hazard_dist(const sim::Grid& grid, sim::TileCoord pos, sim::AntType ant_type, int32_t max_radius) noexcept {
    if ((ant_type == sim::AntType::Swimmer && !grid.volcano()) || max_radius <= 0) return max_radius + 1;
    int32_t best = max_radius + 1;
    for (int32_t dy = -max_radius; dy <= max_radius; ++dy) {
        for (int32_t dx = -max_radius; dx <= max_radius; ++dx) {
            const int32_t d = std::max(std::abs(dx), std::abs(dy));
            if (d >= best) continue;
            if (is_hazard_tile(grid, sim::TileCoord{pos.x + dx, pos.y + dy}, ant_type)) {
                best = d;
                if (best == 0) return 0;
            }
        }
    }
    return best;
}

bool on_hazard_edge(const sim::Grid& grid, sim::TileCoord pos, sim::AntType ant_type) noexcept {
    if (ant_type == sim::AntType::Swimmer) return false;
    return nearest_hazard_dist(grid, pos, ant_type, kHazardDangerDist) <= kHazardDangerDist;
}

sim::TileCoord find_safe_inland_tile(const BotView& view,
                                     uint8_t seat,
                                     const AntView& ant,
                                     const ReservedTiles& reserved,
                                     int32_t search_radius) {
    const sim::TileCoord none{-1, -1};
    if (!view.has_grid() || ant.type == sim::AntType::Swimmer || search_radius <= 0) return none;
    const sim::Grid& grid = view.grid();
    if (!on_hazard_edge(grid, ant.tile, ant.type)) return none;

    const int32_t radius = std::min<int32_t>(search_radius, 8);
    const int32_t side = 2 * radius + 1;
    std::vector<int8_t> dist(static_cast<size_t>(side) * static_cast<size_t>(side), -1);
    const auto idx_of = [&](sim::TileCoord t) -> size_t {
        const int32_t lx = t.x - ant.tile.x + radius;
        const int32_t ly = t.y - ant.tile.y + radius;
        return static_cast<size_t>(ly) * static_cast<size_t>(side) + static_cast<size_t>(lx);
    };

    const WalkContext ctx = view.walk_context();
    const int32_t cur_clearance = nearest_hazard_dist(grid, ant.tile, ant.type, kHazardSafeDist + 1);
    const bool bomb_nearby = has_non_water_hazard_nearby(grid, ant.tile, ant.type, radius);

    // Nearest visible non-ally enemy within 8 tiles (used as a gentle tie-breaker to step away from threats).
    bool has_enemy = false;
    sim::TileCoord enemy_tile{};
    int32_t enemy_d = 9;
    for (const AntView& e : view.others()) {
        if (is_ally_team(view, e.team)) continue;
        const int32_t d = ant.tile.chebyshev_dist(e.tile);
        if (d < enemy_d) {
            enemy_d = d;
            enemy_tile = e.tile;
            has_enemy = true;
        }
    }

    // Own hill center as a mild tie-breaker toward friendly ground.
    bool has_hill = false;
    sim::TileCoord hill_center{};
    if (view.map() != nullptr && view.map()->hill(seat).present) {
        const HillInfo& h = view.map()->hill(seat);
        hill_center = sim::TileCoord{h.origin.x + 2, h.origin.y + 2};
        has_hill = true;
    }

    std::deque<sim::TileCoord> q;
    dist[idx_of(ant.tile)] = 0;
    q.push_back(ant.tile);

    bool found_safe = false;       // found a tile with clearance >= kHazardSafeDist (3+ tiles clear)
    bool found_fallback = false;   // fallback for narrow strips: clearance >= 2 && clearance > cur_clearance
    sim::TileCoord best_safe = none;
    sim::TileCoord best_fallback = none;
    int32_t best_safe_score = -1000000;
    int32_t best_fallback_score = -1000000;

    while (!q.empty()) {
        const sim::TileCoord cur = q.front();
        q.pop_front();
        const int32_t cur_steps = static_cast<int32_t>(dist[idx_of(cur)]);
        if (cur_steps >= radius) continue;

        for (int dir = 0; dir < 8; ++dir) {
            const sim::TileCoord nxt{cur.x + kDx[dir], cur.y + kDy[dir]};
            if (std::abs(nxt.x - ant.tile.x) > radius || std::abs(nxt.y - ant.tile.y) > radius) continue;
            if (!grid.in_bounds(nxt)) continue;
            const size_t nidx = idx_of(nxt);
            if (dist[nidx] >= 0) continue;

            // Walkable and safe to traverse: never step through water, bombs, fire, power-ups, or bridges.
            if (!MapInfo::walkable(grid, seat, nxt, ctx)) continue;
            if (grid.has_bomb_at(nxt) || grid.has_fire_at(nxt) || grid.has_bridge_at(nxt)) continue;
            if (view.powerup_at(nxt) != nullptr) continue;

            const int32_t steps = cur_steps + 1;
            dist[nidx] = static_cast<int8_t>(steps);
            q.push_back(nxt);

            if (reserved.count({nxt.x, nxt.y}) != 0) continue;
            if (standard_detail::occupied(view, nxt)) continue;
            if (inside_own_hill(grid, seat, nxt)) continue;
            // Engine A* treats enemy bombs as walkable: never issue a step-back whose direct corridor crosses a bomb or fire.
            if (bomb_nearby && steps != ant.tile.chebyshev_dist(nxt)) continue;
            if (!direct_box_bomb_fire_free(grid, ant.type, ant.tile, nxt)) continue;

            const int32_t clearance = nearest_hazard_dist(grid, nxt, ant.type, kHazardSafeDist + 1);
            if (clearance <= cur_clearance) continue;

            int32_t score = std::min<int32_t>(clearance, kHazardSafeDist + 1) * 100 - steps * 25;
            if (has_enemy) score += std::min<int32_t>(nxt.chebyshev_dist(enemy_tile), 8) * 4;
            if (has_hill) score -= std::min<int32_t>(nxt.chebyshev_dist(hill_center), 60) / 10;

            if (clearance >= kHazardSafeDist) {
                if (!found_safe || score > best_safe_score ||
                    (score == best_safe_score && (nxt.y < best_safe.y || (nxt.y == best_safe.y && nxt.x < best_safe.x)))) {
                    found_safe = true;
                    best_safe = nxt;
                    best_safe_score = score;
                }
            } else if (clearance >= 2) {
                if (!found_fallback || score > best_fallback_score ||
                    (score == best_fallback_score && (nxt.y < best_fallback.y || (nxt.y == best_fallback.y && nxt.x < best_fallback.x)))) {
                    found_fallback = true;
                    best_fallback = nxt;
                    best_fallback_score = score;
                }
            }
        }
    }

    if (found_safe) return best_safe;
    if (found_fallback) return best_fallback;
    return none;
}

sim::TileCoord find_trapped_bomb_sacrifice(const BotView& view, uint8_t seat, const AntView& ant) {
    const sim::TileCoord none{-1, -1};
    if (!view.has_grid() || ant.type == sim::AntType::Swimmer || ant.hp > kTrappedSacrificeMaxHp) return none;
    if (view.bombs().empty()) return none;
    const sim::Grid& grid = view.grid();
    if (!grid.in_bounds(ant.tile)) return none;

    const int32_t w = static_cast<int32_t>(grid.width());
    const int32_t h = static_cast<int32_t>(grid.height());
    if (w <= 0 || h <= 0) return none;

    const std::vector<uint8_t>& walk_mask = view.walkable_mask(seat);
    if (walk_mask.size() != static_cast<size_t>(w) * static_cast<size_t>(h)) return none;

    // Precompute whether own hill queue/entrance is reachable (only matters when hill is enterable).
    const HillInfo* own_hill = (view.map() != nullptr && view.map()->hill(seat).present) ? &view.map()->hill(seat) : nullptr;
    const uint8_t ally = view.ally();

    std::vector<uint8_t> visited(walk_mask.size(), 0u);
    std::deque<sim::TileCoord> q;
    const auto cell_idx = [w](sim::TileCoord t) -> size_t {
        return static_cast<size_t>(t.y) * static_cast<size_t>(w) + static_cast<size_t>(t.x);
    };
    visited[cell_idx(ant.tile)] = 1u;
    q.push_back(ant.tile);

    std::vector<sim::TileCoord> boundary_bombs;
    size_t pocket_size = 0;

    while (!q.empty()) {
        const sim::TileCoord cur = q.front();
        q.pop_front();
        ++pocket_size;
        if (pocket_size > kTrappedFloodLimit) return none;   // large open area, not a tight trapped pocket

        // Check if this reachable tile can directly access our own enterable hill, any food pile, enemy, or power-up.
        if (own_hill != nullptr && view.hill_enterable()) {
            for (const sim::TileCoord& st : own_hill->starts) {
                if (cur == st) return none;
            }
            if (cur.chebyshev_dist(own_hill->entrance) <= 1) return none;
        }
        for (const AntView& e : view.others()) {
            if (!is_ally_team(view, e.team) && cur.chebyshev_dist(e.tile) <= 1) return none;
        }
        for (const PowerUpView& pu : view.powerups()) {
            if (cur.chebyshev_dist(pu.tile) <= 1) return none;
        }
        for (const PileView& pile : view.piles()) {
            if (cur.chebyshev_dist(pile.anchor) <= 2) return none;
            if (view.map() != nullptr) {
                const PileInfo* info = view.map()->pile(pile.index);
                if (info != nullptr) {
                    for (const sim::TileCoord& cell : info->cells) {
                        if (cur.chebyshev_dist(cell) <= 1) return none;
                    }
                }
            }
        }

        for (int dir = 0; dir < 8; ++dir) {
            const sim::TileCoord nxt{cur.x + kDx[dir], cur.y + kDy[dir]};
            if (!grid.in_bounds(nxt)) continue;
            const size_t nidx = cell_idx(nxt);
            if (visited[nidx] != 0u) continue;
            if (grid.has_bomb_at(nxt)) {
                const uint8_t owner = grid.get_cell(nxt).interactive_owner;
                // Only non-own, non-allied bombs can be detonated by stepping onto them (own/allied bombs block movement).
                if (owner != seat && !(ally < sim::MAX_PLAYERS && owner == ally)) {
                    boundary_bombs.push_back(nxt);
                }
                visited[nidx] = 1u;
                continue;
            }
            if (walk_mask[nidx] == 0u || grid.has_fire_at(nxt)) continue;
            visited[nidx] = 1u;
            q.push_back(nxt);
        }
    }

    if (boundary_bombs.empty()) return none;

    // Pick the nearest boundary bomb (ties broken toward own hill / nearest food pile / deterministic y, x).
    sim::TileCoord best = boundary_bombs.front();
    int32_t best_d = ant.tile.chebyshev_dist(best);
    for (size_t i = 1; i < boundary_bombs.size(); ++i) {
        const sim::TileCoord b = boundary_bombs[i];
        const int32_t d = ant.tile.chebyshev_dist(b);
        if (d < best_d || (d == best_d && (b.y < best.y || (b.y == best.y && b.x < best.x)))) {
            best = b;
            best_d = d;
        }
    }
    return best;
}

// ---- HazardSafetyTask ----------------------------------------------------------------------------------------------------------------------------------

void HazardSafetyTask::release_all(TaskContext& c) {
    for (const auto& entry : jobs_) c.ledger.release(entry.first, id());
    for (const AntView& a : c.view.mine()) {
        if (c.ledger.owner(a.id) == id()) c.ledger.release(a.id, id());
    }
    jobs_.clear();
}

void HazardSafetyTask::finish(AntLedger& ledger) {
    jobs_.clear();
    prev_enemies_.clear();
    prev_attacking_.clear();
    post_kill_.clear();
    idle_since_.clear();
    cooldown_.clear();
    Task::finish(ledger);
}

void HazardSafetyTask::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    if (command.type != sim::CommandType::GroupMove) return;
    for (const uint32_t ant : command.ants) {
        const auto it = jobs_.find(ant);
        if (it == jobs_.end() || it->second.sent != kPending) continue;
        if (command.tile_x != it->second.dest.x || command.tile_y != it->second.dest.y) continue;
        if (fate == Bot::Fate::Sent) it->second.sent = tick;
        else jobs_.erase(it);
    }
}

void HazardSafetyTask::step(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    if (!plan.hazard_reposition || !v.has_grid()) {
        release_all(c);
        prev_enemies_.clear();
        prev_attacking_.clear();
        post_kill_.clear();
        idle_since_.clear();
        return;
    }

    // 1. Detect enemies that died/drowned since the previous look and flag nearby own non-Swimmer ants as post-kill.
    if (!prev_enemies_.empty()) {
        for (const auto& prev : prev_enemies_) {
            const AntView* cur = standard_detail::find_ant(v.others(), prev.first);
            if (cur != nullptr && !is_dying_enemy(v, *cur)) continue;
            for (const AntView& a : v.mine()) {
                if (a.type == sim::AntType::Swimmer) continue;
                if (a.tile.chebyshev_dist(prev.second) <= 3 || prev_attacking_.count(a.id) != 0) {
                    post_kill_[a.id] = now;
                }
            }
        }
    }
    prev_enemies_.clear();
    for (const AntView& e : v.others()) {
        if (!is_ally_team(v, e.team) && !is_dying_enemy(v, e)) prev_enemies_[e.id] = e.tile;
    }
    prev_attacking_.clear();
    for (const AntView& a : v.mine()) {
        if (a.state == sim::UnitState::Attacking) prev_attacking_.insert(a.id);
    }
    for (auto it = post_kill_.begin(); it != post_kill_.end();) {
        if (now > it->second + kPostKillWindowTicks || standard_detail::find_ant(v.mine(), it->first) == nullptr) {
            it = post_kill_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = cooldown_.begin(); it != cooldown_.end();) {
        if (now >= it->second || standard_detail::find_ant(v.mine(), it->first) == nullptr) it = cooldown_.erase(it);
        else ++it;
    }

    // 2. Release any orphaned ledger claims (e.g., after on_command erased a Filtered/Expired job) and retire completed/interrupted/timed-out jobs.
    for (const AntView& a : v.mine()) {
        if (c.ledger.owner(a.id) == id() && jobs_.count(a.id) == 0u) c.ledger.release(a.id, id());
    }
    const sim::Grid& grid = v.grid();
    for (auto it = jobs_.begin(); it != jobs_.end();) {
        const AntView* a = standard_detail::find_ant(v.mine(), it->first);
        const bool owned = a != nullptr && c.ledger.owner(it->first) == id();
        const bool arrived = a != nullptr && a->tile == it->second.dest;
        const bool bomb_cleared = it->second.sacrifice && !grid.has_bomb_at(it->second.dest);
        const bool safe_idle = !it->second.sacrifice && a != nullptr && a->idle() && !on_hazard_edge(grid, a->tile, a->type) && it->second.sent != kPending;
        const bool stalled = a != nullptr && a->idle() && it->second.sent != kPending && now >= it->second.sent + 24u;
        if (!owned || arrived || bomb_cleared || safe_idle || stalled || a->holding || a->carried_points > 0 || now >= it->second.decided + kRepositionTimeoutTicks) {
            if (owned) c.ledger.release(it->first, id());
            it = jobs_.erase(it);
        } else {
            ++it;
        }
    }

    // 3. Never override orders already proposed by higher-priority or economy tasks on this look.
    std::set<uint32_t> ordered_now;
    for (const Intent& in : c.orders.intents()) {
        for (const uint32_t id_ant : in.command.ants) ordered_now.insert(id_ant);
    }
    ReservedTiles reserved;
    for (const auto& j : jobs_) reserved.insert({j.second.dest.x, j.second.dest.y});

    // Track how long unclaimed empty-handed ants have been standing idle in place (for trapped-bomb self-sacrifice).
    std::map<uint32_t, IdleTrack> next_idle;
    for (const AntView& a : v.mine()) {
        if (!a.idle() || a.holding || a.carried_points > 0 || c.ledger.owner(a.id) != kNoTask || ordered_now.count(a.id) != 0) continue;
        const auto was = idle_since_.find(a.id);
        next_idle[a.id] = (was != idle_since_.end() && was->second.tile == a.tile) ? was->second : IdleTrack{a.tile, now};
    }
    idle_since_ = std::move(next_idle);

    // 4. Reposition post-kill or idle unclaimed non-Swimmer ants standing on a hazard edge,
    //    or trigger strategic self-sacrifice when completely trapped behind a blocking bomb with low HP.
    for (const AntView& a : v.mine()) {
        if (a.type == sim::AntType::Swimmer) continue;
        if (!a.idle() || !a.takes_orders()) continue;
        if (a.holding || a.carried_points > 0) continue;
        if (v.powerup_at(a.tile) != nullptr) continue;
        if (v.has_pending_path(a.id)) continue;
        if (ordered_now.count(a.id) != 0) continue;
        if (c.ledger.owner(a.id) != kNoTask) continue;
        if (cooldown_.count(a.id) != 0 && now < cooldown_[a.id]) continue;

        // 4a. Check trapped-behind-bomb self-sacrifice before stepping back (an ant trapped inside a bomb-ringed alcove
        //     needs to detonate the blocking bomb rather than oscillate inside its tiny pocket).
        const auto idle_it = idle_since_.find(a.id);
        if (a.hp <= kTrappedSacrificeMaxHp && idle_it != idle_since_.end() && now >= idle_it->second.since + kTrappedSacrificeIdleTicks) {
            const sim::TileCoord bomb = find_trapped_bomb_sacrifice(v, c.seat, a);
            if (bomb.x >= 0 && c.ledger.claim(a.id, id())) {
                c.orders.move({a.id}, bomb, Priority::Normal);
                jobs_[a.id] = Job{bomb, now, kPending, false, true};
                cooldown_[a.id] = now + kRepositionCooldownTicks;
                ++sacrifices_;
                continue;
            }
        }

        if (grid.get_cell(a.tile).has_any_bridge()) continue;   // leave bridge staging to HeadOnTask / IslandSwarmTask / BridgeTask
        if (!on_hazard_edge(grid, a.tile, a.type)) continue;

        const bool is_post_kill = post_kill_.count(a.id) != 0;
        // On island-archipelago maps every tiny island shore is within 2 tiles of water: only step back from water
        // there after a kill or when a non-ally enemy is actually nearby on the same land component (bombs/fire still always trigger).
        if (tactics_.island_play && !is_post_kill && !has_non_water_hazard_nearby(grid, a.tile, a.type, kHazardDangerDist)) {
            bool local_threat = false;
            const int32_t my_comp = c.map.ant_component(c.seat, a.tile);
            for (const AntView& e : v.others()) {
                if (is_ally_team(v, e.team)) continue;
                if (a.tile.chebyshev_dist(e.tile) <= 10 &&
                    (my_comp < 0 || c.map.ant_component(c.seat, e.tile) == my_comp)) {
                    local_threat = true;
                    break;
                }
            }
            if (!local_threat) continue;
        }
        const sim::TileCoord dest = find_safe_inland_tile(v, c.seat, a, reserved);
        if (dest.x < 0) continue;
        if (!c.ledger.claim(a.id, id())) continue;

        c.orders.move({a.id}, dest, is_post_kill ? Priority::Urgent : Priority::Normal);
        jobs_[a.id] = Job{dest, now, kPending, is_post_kill, false};
        cooldown_[a.id] = now + kRepositionCooldownTicks;
        reserved.insert({dest.x, dest.y});
        ++repositions_;
        if (is_post_kill) {
            ++post_kill_repositions_;
            post_kill_.erase(a.id);
        }
    }
}

}  // namespace ants::ai
