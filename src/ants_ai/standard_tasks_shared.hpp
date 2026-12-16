#pragma once

// What the tasks of the standard bot share: the helpers that more than one of the standard_tasks*.cpp files uses. Only those files include it.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ants_ai/bot_view.hpp"
#include "ants_ai/defence.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/movement_tables.hpp"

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

// Whether an enemy ant in state `s` can deliver a melee hit within ~1s (cancelling a vulnerable special cast).
// Non-threatening clips (Stunned, Flinch, Knockback, Burn, Drowning, Dead, EnteringBase, Infiltrating, Swimming, casts) are ignored.
inline bool threat_state(sim::UnitState s) noexcept {
    return s == sim::UnitState::Idle || s == sim::UnitState::GuardIdle || s == sim::UnitState::Walking ||
           s == sim::UnitState::Attacking || s == sim::UnitState::CantGo;
}

// Whether starting a vulnerable special cast (Fire ignite/extinguish, Bomber plant/defuse, or land-side Swimmer bridge dig)
// would hand a nearby enemy ant an uncontested free hit during the cast animation.
// Underwater Swimmer bridge digging is invulnerable (melee cannot hit water tiles) and ALWAYS returns false.
// When `active_only` is true, passive stationary non-Combat enemies are ignored (used for SabotageTask ring tiles where an idle worker may stand on ring[0]).
inline bool cast_threatened(const BotView& v, const MapInfo& map, const AntView& caster, sim::TileCoord target, bool active_only = false) noexcept {
    const bool is_swimmer = caster.type == sim::AntType::Swimmer;
    if (is_swimmer) {
        if (v.has_grid() && v.grid().in_bounds(caster.tile) &&
            v.grid().terrain_class_at(caster.tile) == sim::movement::kTerrainWater) {
            return false;
        }
        // A Swimmer farther than 1 tile from the water target swims into the water (invulnerable) to dig;
        // only a land-side dig directly from the shore tile it stands on is vulnerable to melee on the same bank.
        if (caster.tile.chebyshev_dist(target) > 1) return false;
    }
    const int32_t caster_comp = map.ant_component(v.seat(), caster.tile);
    const int32_t target_comp = map.component(v.seat(), target);
    const bool same_land = caster_comp < 0 || target_comp < 0 || caster_comp == target_comp;
    const bool near_target = !is_swimmer && same_land && caster.tile.chebyshev_dist(target) <= 6;
    const uint8_t ally = v.ally();
    for (const AntView& e : v.others()) {
        if ((ally < sim::MAX_PLAYERS && e.team == ally) || !threat_state(e.state)) continue;
        if (active_only && e.type != sim::AntType::Combat && e.state != sim::UnitState::Walking && e.state != sim::UnitState::Attacking) continue;
        // A food carrier mid-map walks on; only count carriers that are actively attacking or inside their own base.
        if (e.holding && e.state != sim::UnitState::Attacking &&
            !(e.team < sim::MAX_PLAYERS && map.hill(e.team).present && in_base(map.hill(e.team), e.tile))) {
            continue;
        }
        if (is_swimmer && caster_comp >= 0) {
            const int32_t e_comp = map.ant_component(v.seat(), e.tile);
            if (e_comp >= 0 && e_comp != caster_comp) continue;
        }
        const int32_t caster_r = (e.type == sim::AntType::Combat) ? 3 : 2;
        if (e.tile.chebyshev_dist(caster.tile) <= caster_r) return true;
        if (near_target && e.tile.chebyshev_dist(target) <= 2) return true;
    }
    return false;
}

// Whether an ant can take a user order now; under r3_tactics, UnitState::Stunned (action 3) is orderable so Hard can cancel hit-stun immediately.
inline bool orderable_r3(const AntView& a, bool r3) noexcept {
    return a.takes_orders() && (a.state != sim::UnitState::Stunned || r3);
}

inline int32_t sign_i32(int32_t v) noexcept { return v > 0 ? 1 : (v < 0 ? -1 : 0); }

// Whether `victim` is in danger of being knocked into unbridged water by `attacker` within 1-2 hits along the push axis.
inline bool water_push_danger(const BotView& v, const AntView& victim, const AntView& attacker) noexcept {
    if (victim.type == sim::AntType::Swimmer || !v.has_grid()) return false;
    const sim::Grid& grid = v.grid();
    const int32_t pdx = sign_i32(victim.tile.x - attacker.tile.x);
    const int32_t pdy = sign_i32(victim.tile.y - attacker.tile.y);
    if (pdx == 0 && pdy == 0) return false;
    const int32_t reach = attacker.type == sim::AntType::Combat ? 4 : 2;
    for (int32_t step = 1; step <= reach; ++step) {
        const sim::TileCoord land{victim.tile.x + pdx * step, victim.tile.y + pdy * step};
        if (grid.in_bounds(land) && grid.terrain_class_at(land) == sim::movement::kTerrainWater && !grid.get_cell(land).has_completed_bridge()) {
            return true;
        }
    }
    return false;
}

// Pick a safe escape tile up to 4 tiles from `from` that moves away from `threat` and away from unbridged water/mud, preferring `preferred` (e.g. own hill).
inline sim::TileCoord safe_escape_tile(const BotView& v, uint8_t seat, sim::TileCoord from, sim::TileCoord threat, sim::TileCoord preferred) {
    if (!v.has_grid()) return preferred;
    const sim::Grid& grid = v.grid();
    const int32_t pdx = sign_i32(from.x - threat.x);
    const int32_t pdy = sign_i32(from.y - threat.y);
    const bool from_mud = grid.in_bounds(from) && grid.terrain_class_at(from) == sim::movement::kTerrainMud;
    sim::TileCoord best{-1, -1};
    int32_t best_score = -100000;
    for (int32_t dy = -4; dy <= 4; ++dy) {
        for (int32_t dx = -4; dx <= 4; ++dx) {
            const int32_t dist = std::max(std::abs(dx), std::abs(dy));
            if (dist < 2 || dist > 4) continue;
            const sim::TileCoord t{from.x + dx, from.y + dy};
            if (!grid.in_bounds(t) || v.powerup_at(t) != nullptr || grid.has_fire_at(t) || occupied(v, t)) continue;
            if (grid.get_cell(t).has_completed_bridge()) continue;
            if (!MapInfo::walkable(grid, seat, t, v.walk_context())) continue;
            // Count water tiles within 2 steps of candidate (strongly penalize water edges)
            int32_t water_near = 0;
            for (int32_t wy = -2; wy <= 2; ++wy) {
                for (int32_t wx = -2; wx <= 2; ++wx) {
                    const sim::TileCoord w{t.x + wx, t.y + wy};
                    if (grid.in_bounds(w) && grid.terrain_class_at(w) == sim::movement::kTerrainWater && !grid.get_cell(w).has_completed_bridge()) ++water_near;
                }
            }
            const bool is_mud = grid.terrain_class_at(t) == sim::movement::kTerrainMud;
            const int32_t dot_push = dx * pdx + dy * pdy;      // positive means walking straight along push axis (often toward water!)
            int32_t score = 0;
            score -= water_near * 35;
            score -= is_mud ? 45 : 0;
            score += t.chebyshev_dist(threat) * 18;
            score -= t.chebyshev_dist(preferred) * 4;
            if (dot_push > 0 && water_near > 0) score -= 40;   // sidestep perpendicular instead of continuing into water
            if (from_mud && (dx == 0 || dy == 0) && dot_push <= 0) score += 20;  // cardinal step crosses mud tile ~30% faster than diagonal
            if (score > best_score) {
                best_score = score;
                best = t;
            }
        }
    }
    return best.x >= 0 ? best : preferred;
}

// Empirically measured optimal tick gap for HUD-parity rhythmic mud-humping via Orders::chain (saves 11-19% across consecutive mud tiles):
//   Non-Combat (Fire/Thief/Bomber/Worker/Swimmer): E/S = 15, W/N = 16, Diagonal = 19
//   Combat: E/S = 16, W/N = 17, Diagonal SE/NE = 20, NW/SW = 21
inline uint32_t mud_hump_gap(sim::AntType type, int32_t dx, int32_t dy) noexcept {
    const bool combat = type == sim::AntType::Combat;
    if (dx != 0 && dy != 0) {
        if (!combat) return 19u;
        return (dx < 0 || dy < 0) ? 21u : 20u;
    }
    const bool neg = dx < 0 || dy < 0;
    if (!combat) return neg ? 16u : 15u;
    return neg ? 17u : 16u;
}

// If `ant` stands on mud and has 2+ consecutive walkable mud tiles along the straight/diagonal heading toward `goal`,
// emit a 2..4-step timed Orders::chain alternating two distinct valid destination tiles (`dest_a` / `dest_b`) so go_to() snaps
// the ant forward to tile centre after each mud border crossing (100% HUD-parity GroupMove clicks, zero filtered orders).
inline bool try_mud_hump_chain(TaskContext& c, const AntView& ant, sim::TileCoord goal) {
    const BotView& v = c.view;
    if (!v.has_grid()) return false;
    const sim::Grid& grid = v.grid();
    if (!grid.in_bounds(ant.tile) || grid.terrain_class_at(ant.tile) != sim::movement::kTerrainMud) return false;
    const int32_t dx = sign_i32(goal.x - ant.tile.x);
    const int32_t dy = sign_i32(goal.y - ant.tile.y);
    if (dx == 0 && dy == 0) return false;
    const auto tile_clear = [&](sim::TileCoord t) -> bool {
        if (!grid.in_bounds(t) || v.powerup_at(t) != nullptr || grid.has_fire_at(t) || occupied(v, t)) return false;
        if (grid.has_bomb_at(t)) return false;
        return MapInfo::walkable(grid, c.seat, t, v.walk_context());
    };
    int32_t mud_steps = 0;
    sim::TileCoord last_ok = ant.tile;
    for (int32_t s = 1; s <= 4; ++s) {
        const sim::TileCoord step_tile{ant.tile.x + dx * s, ant.tile.y + dy * s};
        if (!tile_clear(step_tile)) break;
        last_ok = step_tile;
        if (grid.terrain_class_at(step_tile) == sim::movement::kTerrainMud) ++mud_steps;
        else break;
    }
    if (mud_steps < 2 || last_ok == ant.tile) return false;
    // Choose two distinct valid destination tiles along the same heading so group_click_skips never skips an alternating click.
    const sim::TileCoord dest_a = last_ok;
    sim::TileCoord dest_b{-1, -1};
    const sim::TileCoord beyond{last_ok.x + dx, last_ok.y + dy};
    if (tile_clear(beyond)) {
        dest_b = beyond;
    } else if (mud_steps >= 2) {
        const sim::TileCoord prev{last_ok.x - dx, last_ok.y - dy};
        if (prev != ant.tile && tile_clear(prev)) dest_b = prev;
    }
    if (dest_b.x < 0 || dest_b == dest_a) return false;
    const uint32_t gap = mud_hump_gap(ant.type, dx, dy);
    const size_t clicks = static_cast<size_t>(std::min<int32_t>(mud_steps, 4));
    std::vector<ChainStep> steps;
    steps.reserve(clicks);
    for (size_t i = 0; i < clicks; ++i) {
        ChainStep cs;
        cs.tile = (i % 2 == 0) ? dest_a : dest_b;
        cs.pickup = false;
        cs.gap_lo = i == 0 ? 0u : gap;
        cs.gap_hi = i == 0 ? 0u : gap + 2u;
        steps.push_back(cs);
    }
    c.orders.chain(ant.id, steps, Priority::Urgent);
    return true;
}

// (r4_tactics) Dynamic home-leash radius: half the nearest enemy hill distance (+2), clamped to [12, 20].
// Keeps SMALL skirmishes intact (floor 12) while preventing cross-map kiting on TREASURE/MEDIUM/LARGE.
inline int32_t home_leash_of(const BotView& v, const MapInfo& map, uint8_t seat) noexcept {
    const HillInfo& own = map.hill(seat);
    if (!own.present) return 16;
    const uint8_t ally = v.ally();
    int32_t nearest = 999;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const TeamRow& row = v.rows()[t];
        if (t == seat || !row.present || row.dropped || (ally < sim::MAX_PLAYERS && t == ally) || !map.hill(t).present) continue;
        nearest = std::min(nearest, own.entrance.chebyshev_dist(map.hill(t).entrance));
    }
    if (nearest >= 999) return 16;
    return std::clamp(nearest / 2 + 2, 12, 20);
}

// (r4_tactics) Whether standing on `t` as a non-Swimmer puts unbridged water behind us along the push axis from `attacker`.
inline bool water_backed(const BotView& v, sim::TileCoord t, const AntView& attacker) noexcept {
    AntView probe;
    probe.tile = t;
    probe.type = sim::AntType::Worker;
    return water_push_danger(v, probe, attacker);
}

// (r4_tactics) The tile next to `target` that `from` would naturally step onto to strike.
inline sim::TileCoord approach_tile_to(sim::TileCoord from, sim::TileCoord target) noexcept {
    if (from.chebyshev_dist(target) <= 1) return from;
    return sim::TileCoord{target.x + sign_i32(from.x - target.x), target.y + sign_i32(from.y - target.y)};
}

// (r4_tactics) Best walkable neighbor of `target.tile` that is NOT water-backed against `target` (prefers dry land and low nearby water).
inline sim::TileCoord landward_attack_tile(const BotView& v, uint8_t seat, sim::TileCoord from, const AntView& target) noexcept {
    if (!v.has_grid()) return sim::TileCoord{-1, -1};
    const sim::Grid& grid = v.grid();
    sim::TileCoord best{-1, -1};
    int32_t best_score = -100000;
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            const sim::TileCoord t{target.tile.x + dx, target.tile.y + dy};
            if (!grid.in_bounds(t) || v.powerup_at(t) != nullptr || grid.has_fire_at(t) || grid.has_bomb_at(t)) continue;
            if (grid.get_cell(t).has_completed_bridge()) continue;
            if (t != from && occupied(v, t)) continue;
            if (!MapInfo::walkable(grid, seat, t, v.walk_context())) continue;
            if (water_backed(v, t, target)) continue;
            int32_t water_near = 0;
            for (int32_t wy = -2; wy <= 2; ++wy) {
                for (int32_t wx = -2; wx <= 2; ++wx) {
                    const sim::TileCoord w{t.x + wx, t.y + wy};
                    if (grid.in_bounds(w) && grid.terrain_class_at(w) == sim::movement::kTerrainWater && !grid.get_cell(w).has_completed_bridge()) ++water_near;
                }
            }
            const bool is_mud = grid.terrain_class_at(t) == sim::movement::kTerrainMud;
            int32_t score = -water_near * 30 - (is_mud ? 35 : 0) - t.chebyshev_dist(from) * 10;
            if (score > best_score) {
                best_score = score;
                best = t;
            }
        }
    }
    return best;
}

}  // namespace ants::ai::standard_detail
