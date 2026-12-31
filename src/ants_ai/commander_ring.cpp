// Phase 25 (#711): hole rings kept alive, from David's review of Phase 24.1's 2v2 replays.
//
// Engine facts this file plays to (src/ants_sim/ability_system.cpp, sim_engine_impl.hpp, docs/BOT_TACTICS.md):
//   - a Thief reaches a hill's raid tile only from the three tiles east of it (east_tiles), so a fire wall on each
//     stops every raid, while the owner's own ants still bank and hatch through the hill's entrance as before;
//   - a wall burns 3,600 ticks, or for good when it is lit with 180 s or less of the match left;
//   - a Fire Ant's special order on a burning tile puts it out (a 1.2 s clip: the wall stands until the clip ends),
//     and on empty grass, sand or dirt it lights one (the clip's placeholder is solid from its first tick). No order
//     may name a tile an ant stands on.
// The plays:
//   - ring_keep: a dying wall of our own hole ring is put out and lit again at once by the Fire Ant standing beside
//     it, while no enemy ant is within ring_clear of it: the hole is open for a look, not for a burn-out plus the
//     Fire Ant's walk back. The Fire Ant is sent ring_refresh_ticks (plus its walk) before the first wall would go
//     out; once there it refreshes every wall past a third of its life (kSyncLife), so the three walls die together
//     and one visit serves them all; then it goes back to food. An active lock keeps its Fire Ant: our own ring
//     waits (it still gets repair()'s burn-out re-light). 1 acts in 2v2, 2 in duels too.
//   - ring_lock: a shut enemy-hill lock (torch_standby) is refreshed the same way. 1 acts in 2v2, 2 in duels too.
//   - ally_ring (2v2): once the ally was robbed at its hole ring_thefts times, our Fire Ant lights its open walls and
//     refreshes its dying ones while no ally Fire Ant stands within ally_ring_far of that hill. It never takes the
//     Fire Ant off our own ring, a repair, a breach, a lock or a playbook site.
//   - ring_thefts: both hole rings are kept only once Thieves got through that hole that often. Measured against
//     Standard on TREASURE (2v2, 80 games): our own ring kept shut from the first wall won 50 where Phase 24.1 won
//     58, the ally's 49. The burn-out gaps are bait: enemy Thieves walk in, thief_guard kills them, and the Thief
//     hats they drop feed our own raids (our steals fell from 179 and 198 points a match to 129 and 47). A hole
//     robbed again and again is bait that does not work: that one is shut for good. 4 thefts tie Phase 24.1 over
//     480 2v2 games; 2 cost 6 points.
#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>

#include "commander_util.hpp"

namespace ants::ai {

using commander_util::occupied;
using commander_util::power;

namespace {

constexpr uint32_t kTicksPerTile = 16;      // the walk lead a tile (grass is 8 to 10 ticks, mud and detours cost more)
constexpr int32_t kAllyThiefReach = 2;      // the ally's score drops with an enemy Thief this close to its raid tile: a theft
constexpr uint32_t kWallLife = 3600;        // a wall burns this long
constexpr uint32_t kFreshLife = 120;        // a wall lit this recently is never put out again
constexpr uint32_t kSyncLife = 2400;        // at the ring, a wall with this little life left is refreshed with the dying one

std::vector<sim::TileCoord> hole_ring(const HillInfo& hill) {
    const auto east = east_tiles(hill);
    return {east.begin(), east.end()};
}

int32_t sign(int32_t d) { return (d > 0) - (d < 0); }

}  // namespace

bool CommanderBot::State::ring_on(const BotView& v) const {
    return params.ring_keep && (params.ring_keep >= 2 || v.ally() < sim::MAX_PLAYERS) &&
           v.game_mode() != sim::GameMode::Kills187 && !sealed && !minefield;
}

bool CommanderBot::State::lock_refresh_on(const BotView& v) const {
    return params.ring_lock && (params.ring_lock >= 2 || v.ally() < sim::MAX_PLAYERS) && v.game_mode() != sim::GameMode::Kills187;
}

bool CommanderBot::State::ally_ring_on(const BotView& v) const {
    return params.ally_ring && v.ally() < sim::MAX_PLAYERS && v.game_mode() != sim::GameMode::Kills187 && !sealed && !minefield;
}

// A wall of the ring burns out within ring_refresh_ticks + lead. A wall with no timer (lit in the last 180 s, or
// the map's own) or one that outlasts the match needs nothing.
bool CommanderBot::State::ring_due(const BotView& v, const std::vector<Tile>& ring, uint32_t lead) const {
    if (!params.ring_refresh_ticks) return false;
    return std::any_of(ring.begin(), ring.end(), [&](Tile t) {
        const uint32_t life = v.grid().get_fire_timer(t);
        return life && life < v.ticks_left() && life <= params.ring_refresh_ticks + lead;
    });
}

void CommanderBot::State::plan_ring(const BotView& v, Budget& budget) {
    const RingSide before = ring_side;
    ring_side = pick_ring(v, budget);
    // A switch from one ring straight to the other never carries the first ring's sync over.
    if (before != RingSide::None && ring_side != RingSide::None && ring_side != before)
        for (auto& entry : members) entry.second.memory.ring_sync = false;
    // A visit ends with the ring's job: the next one starts its own sync. A repair() of the wall just put out (a
    // strategy look in the gap) is still part of a Home visit, never an interrupted Ally visit.
    if (ring_side == RingSide::None && (!repairing || before == RingSide::Ally))
        for (auto& entry : members) entry.second.memory.ring_sync = false;
}

CommanderBot::State::RingSide CommanderBot::State::pick_ring(const BotView& v, Budget& budget) {
    const bool home_on = ring_on(v), ally_on = ally_ring_on(v);
    if (!home_on && !ally_on) return RingSide::None;
    const auto& map = *v.map();
    const auto open = [&](Tile t) { return !v.grid().has_fire_at(t) && bomb_ground(v.grid(), t); };
    // The ally's ring is wanted once the ally was robbed at its hole ring_thefts times (at 0: once any wall of it burned).
    const bool ally_hill = ally_on && map.hill(v.ally()).present && !v.rows()[v.ally()].dropped;
    if (ally_hill && !params.ring_thefts && !ally_wall) {
        const auto ring = hole_ring(map.hill(v.ally()));
        ally_wall = std::any_of(ring.begin(), ring.end(), [&](Tile t) { return v.grid().has_fire_at(t); });
    }
    const bool ally_has_fire = ally_hill && std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) {
        return o.team == v.ally() && o.type == Type::Fire && o.hp > 0;
    });
    const bool ally_urgent = params.colony_hygiene && ally_hill && ally_thefts >= 1 && !ally_has_fire &&
        v.rows()[v.ally()].individual_score >= 50;
    const bool ally_wanted = params.ring_thefts ? (ally_thefts >= params.ring_thefts || ally_urgent)
                                                : (ally_wall || ally_thefts > 0);
    // The healthy Fire Ant's walk to a ring, -1 without one: allocate() keeps an incumbent Fire Ant, so it is asked first,
    // then the nearest.
    const auto walk_to = [&](Tile t) {
        int32_t best = -1, incumbent = -1;
        for (const auto& a : v.mine()) {
            const auto it = members.find(a.id);
            if (a.type != Type::Fire || a.hp < 5 || (it != members.end() && it->second.recovering)) continue;
            const int32_t d = a.tile.chebyshev_dist(t);
            if (best < 0 || d < best) best = d;
            if (it != members.end() && it->second.role == Role::Fire && (incumbent < 0 || d < incumbent)) incumbent = d;
        }
        return incumbent >= 0 ? incumbent : best;
    };
    const auto lead = [&](int32_t d) { return kTicksPerTile * static_cast<uint32_t>(d) + 2 * params.cadence; };
    // A Fire Ant that began refreshing a ring stays while any of its walls is past a third of its life (scoped to its side).
    const bool syncing = std::any_of(members.begin(), members.end(), [](const auto& e) { return e.second.memory.ring_sync; });
    const auto due = [&](const std::vector<Tile>& ring, int32_t d, bool side_sync) {
        return ring_due(v, ring, lead(d)) || (side_sync && std::any_of(ring.begin(), ring.end(), [&](Tile t) {
            const uint32_t life = v.grid().get_fire_timer(t);
            return life && life < v.ticks_left() && life <= kSyncLife;
        }));
    };
    // Our own ring: kept once maintain_wall latched, and only while every wall stands (repair() lights an open one).
    // Respect Phase 25's ring_thefts (4) threshold; only refresh proactively early when holding >= 1000 pts with
    // >= 2 thefts and an active enemy Thief closing within 10 tiles of our hole.
    const auto& home = map.hill(v.seat());
    const bool rich_thief_threat = params.colony_hygiene && home.present && v.individual_score() >= 1000 && thefts >= 2 &&
        any_enemy(v, [&](const AntView& e) { return e.type == Type::Thief && e.tile.chebyshev_dist(home.raid) <= 10; });
    if (home_on && home.present && maintain_wall && (thefts >= params.ring_thefts || rich_thief_threat) &&
        !repairing && !locking && plan.goal != ColonyGoal::Breach) {
        const auto ring = hole_ring(home);
        const int32_t d = walk_to(ring[1]);
        if (d >= 0 && std::none_of(ring.begin(), ring.end(), open) && due(ring, d, syncing && ring_side != RingSide::Ally)) {
            budget.fire = std::max<size_t>(budget.fire, 1);
            return RingSide::Home;
        }
    }
    // The ally's ring: only for a Fire Ant nothing else wants, and only while no ally Fire Ant is near that hill.
    if (!ally_hill || !ally_wanted || locking || budget.fire || repairing) return RingSide::None;
    if (params.colony_hygiene) {
        if (fire_caged || cage_alert) return RingSide::None;
        // Never abandon our own open/rich hill to light walls on an ally's hill.
        if (home.present && v.individual_score() >= 50 && (maintain_wall || thefts > 0)) {
            const auto own_ring = hole_ring(home);
            if (std::any_of(own_ring.begin(), own_ring.end(), open)) return RingSide::None;
        }
        // In live games (ring_thefts > 0), never light walls on a 0-point ally hill.
        if (params.ring_thefts > 0 && v.rows()[v.ally()].individual_score < 50) return RingSide::None;
    }
    const auto& theirs = map.hill(v.ally());
    const auto far = static_cast<int32_t>(params.ally_ring_far);
    if (std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) {
        return o.team == v.ally() && o.type == Type::Fire && o.hp && o.tile.chebyshev_dist(theirs.raid) <= far;
    })) return RingSide::None;
    const auto ring = hole_ring(theirs);
    // Our ants must walk there (bridged and island maps may part the hills).
    if (map.walking_cost(v.seat(), Tile{ring[1].x + 1, ring[1].y}) < 0 && map.walking_cost(v.seat(), ring[1]) < 0) return RingSide::None;
    const int32_t d = walk_to(ring[1]);
    if (d < 0 || (std::none_of(ring.begin(), ring.end(), open) && !due(ring, d, syncing && ring_side == RingSide::Ally))) return RingSide::None;
    budget.fire = 1;
    ++stats.ally_ring_plans;
    return RingSide::Ally;
}

// Every look: a drop of the ally's score with an enemy Thief at its raid tile is a theft at its hole.
void CommanderBot::State::watch_ally_hole(const BotView& v) {
    if (v.ally() >= sim::MAX_PLAYERS || v.game_mode() == sim::GameMode::Kills187) return;
    const auto& theirs = v.map()->hill(v.ally());
    const int32_t score = params.colony_hygiene ? v.rows()[v.ally()].individual_score : v.rows()[v.ally()].score;
    if (theirs.present && score < ally_last_score && any_enemy(v, [&](const AntView& e) {
        return e.type == Type::Thief && e.tile.chebyshev_dist(theirs.raid) <= kAllyThiefReach;
    })) ++ally_thefts;
    ally_last_score = score;
}

// One Fire Ant at one ring (`centre` is the tile the ring shuts in: the walls' outer side faces away from it).
bool CommanderBot::State::ring_work(const BotView& v, GatedOrders& out, const AntView& a, Member& m, const std::vector<Tile>& ring, Tile centre) {
    const auto& grid = v.grid();
    // The tile to stand on beside wall `w`: outside the ring (no nearer the shut-in centre than the wall itself), walkable,
    // cardinal to the wall before diagonal (a cast needs a cardinal neighbour), then the shortest walk.
    const auto stand_for = [&](Tile w, bool cardinal_only) {
        Tile stand{-1, -1};
        int32_t best = 1 << 20;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                if (cardinal_only && dx && dy) continue;
                const Tile s{w.x + dx, w.y + dy};
                if ((!dx && !dy) || !grid.in_bounds(s) || on_mound(grid, s) || grid.has_fire_at(s) ||
                    std::find(ring.begin(), ring.end(), s) != ring.end() || v.map()->walking_cost(v.seat(), s) < 0) continue;
                if (s.chebyshev_dist(centre) < w.chebyshev_dist(centre) ||
                    (dx && sign(dx) != sign(w.x - centre.x) && w.x != centre.x) ||
                    (dy && sign(dy) != sign(w.y - centre.y) && w.y != centre.y)) continue;
                const int32_t cost = a.tile.chebyshev_dist(s) + (dx && dy ? 1 << 10 : 0);
                if (cost < best) {
                    best = cost;
                    stand = s;
                }
            }
        }
        return stand;
    };
    const auto walk_to_stand = [&](Tile stand) {
        if (a.tile == stand || (a.state == sim::UnitState::Walking && m.memory.ring_stand == stand)) return false;
        Orders walk;
        walk.move({a.id}, stand);
        if (!issue(v, out, walk.intents().front())) return false;
        m.action = Action::Harvest;
        m.memory.ring_stand = stand;
        return true;
    };
    // 1. Light every wall that is out: right after our put-out, after a burn-out, or one never lit.
    for (const Tile t : ring) {
        if (grid.has_fire_at(t) || !bomb_ground(grid, t) || enemy_fighter_near(v, t, 2)) continue;
        if (occupied(v, t)) {
            // No order may name a tile an ant stands on: this Fire Ant stands on the open wall itself, so it steps
            // aside to the wall's outer side (else it waits on the tile for ever) and lights it at the next look.
            if (t != a.tile) {
                if (params.peel_defense && a.hp >= 5 && a.tile.chebyshev_dist(t) <= 3) {
                    const AntView* blocker = nullptr;
                    for (const AntView* e : enemies(v)) {
                        if (e->tile == t && threat_ok(v, *e, kSkipHats | kSkipMound)) {
                            blocker = e;
                            break;
                        }
                    }
                    if (blocker && (blocker->type == Type::Thief || blocker->type == Type::Worker ||
                                    power(a) + ally_strength(v, t, 2) >= enemy_strength(v, t, 2))) {
                        Orders peel;
                        peel.attack({a.id}, t, Priority::Urgent, true);
                        if (issue(v, out, peel.intents().front())) return true;
                    }
                }
                continue;
            }
            const Tile stand = stand_for(t, false);
            if (stand.x < 0) continue;
            if (a.state == sim::UnitState::Walking && m.memory.ring_stand == stand) return false;
            if (walk_to_stand(stand)) return true;
            continue;
        }
        Orders order;
        order.special(a.id, t);
        if (!issue(v, out, order.intents().front())) continue;
        m.action = Action::Ignite;
        m.site = t;
        m.retry = v.tick() + profile.reaction_delay + 40;
        m.memory.ring_stand = Tile{-1, -1};
        ++stats.ring_lights;
        return true;
    }
    // 2. The next wall to die.
    Tile next{-1, -1};
    uint32_t least = std::numeric_limits<uint32_t>::max();
    for (const Tile t : ring) {
        const uint32_t life = grid.get_fire_timer(t);
        if (!life || life >= v.ticks_left() || life >= least) continue;
        least = life;
        next = t;
    }
    if (next.x < 0 || !params.ring_refresh_ticks) return false;
    // A wall lit within the last kFreshLife ticks is never put out again (no endless refresh loop at a long ring_refresh_ticks).
    if (least >= kWallLife - kFreshLife) return false;
    // A put-out opens the hole for a moment: never with an enemy ant near it.
    if (enemy_near(v, next, static_cast<int32_t>(params.ring_clear))) return false;
    const int32_t d = a.tile.chebyshev_dist(next);
    const bool sync = ring_side != RingSide::None && m.memory.ring_sync && least <= kSyncLife;
    if (std::abs(a.tile.x - next.x) + std::abs(a.tile.y - next.y) == 1) {
        // Cardinally beside it: put it out once it is due, while every other wall stands, and light it again at the next look.
        const bool shut = std::none_of(ring.begin(), ring.end(), [&](Tile t) {
            return t != next && !grid.has_fire_at(t) && bomb_ground(grid, t);
        });
        // The dying wall, then (the same visit) every wall of the ring past a third of its life.
        if (!shut || occupied(v, next) || (least > params.ring_refresh_ticks && !sync)) return false;
        Orders order;
        order.special(a.id, next);
        if (!issue(v, out, order.intents().front())) return false;
        m.action = Action::Extinguish;
        m.site = next;
        m.memory.ring_sync = ring_side != RingSide::None;   // this visit refreshes the hole ring's other tired walls too
        m.retry = v.tick() + 1;   // the clip keeps it busy; the re-light must not wait out a cast's usual retry
        m.memory.ring_stand = Tile{-1, -1};
        ++stats.ring_refreshes;
        return true;
    }
    // 3. Walk beside it in time: on its outer cardinal side, never into a guard alone.
    if (least > params.ring_refresh_ticks + kTicksPerTile * static_cast<uint32_t>(d) + 2 * params.cadence && !sync) return false;
    const Tile stand = stand_for(next, true);
    if (stand.x < 0 || a.tile == stand || (a.state == sim::UnitState::Walking && m.memory.ring_stand == stand)) return false;
    if (escorts_near(v, a) == 0 && enemy_fighter_near(v, stand, static_cast<int32_t>(params.ring_clear) + 2)) return false;
    return walk_to_stand(stand);
}

// Phase 25: the Fire Ant plan_ring picked keeps that ring.
bool CommanderBot::State::keep_ring(const BotView& v, GatedOrders& out) {
    const auto& hill = v.map()->hill(ring_side == RingSide::Home ? v.seat() : v.ally());
    if (!hill.present) return false;
    const auto ring = hole_ring(hill);
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (m.role != Role::Fire || a.type != Type::Fire || !a.takes_orders() || a.holding || a.carried_points ||
            m.recovering || v.has_pending_path(a.id)) continue;
        // Its own put-out or light runs: wait for the clip.
        if ((m.action == Action::Ignite || m.action == Action::Extinguish) && !ready_after_blast(a)) continue;
        if (ring_work(v, out, a, m, ring, hill.raid)) return true;
    }
    return false;
}

}  // namespace ants::ai
