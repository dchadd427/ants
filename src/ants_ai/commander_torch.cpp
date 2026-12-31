// Phase 21 (#689): the Fire Ant lock, and Phase 22's mid-game lock (torch_opportunist).
//
// Engine facts this file plays to (docs/GAMEPLAY.md, "Special Abilities"):
//   - a bomb is a walkable mine, not a wall: every team sees it, and the enemy's walks do NOT route
//     around it, so an enemy that walks its shortest way steps on it (2 HP and a 4 tile throw, or a dud);
//   - a fire wall IS a wall: no ant but a Fire Ant walks into it, for up to 180 s, until a Fire Ant puts it out.
// Fire Ant lockdown (torch_lock):
//   - in the last torch_window_ticks of the match, when an enemy team has no Fire Ant within torch_far of its
//     hill, our Fire Ant (escorted when an enemy Combat Ant guards it) rings the hill's exit with fire: the
//     carriers outside never bank again and the ants inside never come out. Only a ring that a path search
//     proves sealed is lit. Earlier in the match a lock only delays banking and starves our own raids;
//   - without a lock to light it burns a corridor that cuts that enemy off its main food completely;
//   - free Combat Ants strike an enemy Fire Ant within torch_hunt_reach that they outmatch; in a duel only on
//     our half of the map or while we lock (a Fire Ant at home keeping its own wall is no clean shot).
// Phase 22 (#691), from a human playtest on TREASURE that Phase 21 lost 1,675 to 2,840:
//   - torch_opportunist: once an enemy team has lost its Fire Ant (or, from torch_open_tick, banks with none),
//     the lock runs mid-game too, unless a Fire hat lies within torch_hat_radius of that hill or our own Thief
//     is raiding it. Nobody there can put the wall out, so it holds for its whole 180 s. Duels only at 1; 2 adds
//     teams, where it cost MEDIUM's Thief raids;
// Phase 24.1 (#703), from a 2v2 replay where a locked hill got out once its walls burned down:
//   - a shut ring keeps its Fire Ant. Once the ring was lit the lock used to end, so the Fire Ant went back to
//     food across the map and was nowhere near when the first wall went out. Now, from torch_relight_ticks before
//     the first wall of the ring goes out (and while an ant stands on its last open tile), the Fire Ant stands by
//     a few tiles off the ring and re-lights each wall the moment it goes out.
#include "commander_state.hpp"

#include <algorithm>
#include <limits>

#include "commander_paths.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_paths::Routes;
using commander_util::occupied;
using commander_util::power;

bool CommanderBot::State::torch_absent(const BotView& v, uint8_t enemy) const {
    const auto& their = v.map()->hill(enemy);
    const auto far = static_cast<int32_t>(params.torch_far);
    return !any_enemy(v, [&](const AntView& e) { return e.type == Type::Fire && e.tile.chebyshev_dist(their.entrance) <= far; });
}

// The tiles that shut an enemy hill: the ring one (else two) tiles round its queue row. A ring is used only
// when fire can burn on every open tile of it and, with it lit, the hill's ants reach nothing beyond it; a
// leaky lock would cost the Fire Ant's walk and stop nobody.
std::vector<CommanderBot::State::Tile> CommanderBot::State::lock_ring(const BotView& v, uint8_t enemy) const {
    const auto& grid = v.grid();
    const auto& their = v.map()->hill(enemy);
    if (their.starts.empty()) return {};
    Routes theirs(v, enemy);
    const auto gap = [&](Tile t) {
        int32_t d = 1 << 20;
        for (const Tile s : their.starts) d = std::min(d, s.chebyshev_dist(t));
        return d;
    };
    for (int32_t r = 1; r <= 2; ++r) {
        std::vector<Tile> ring;
        bool leaky = false;
        for (const Tile s : their.starts) {
            for (int32_t dy = -r; dy <= r && !leaky; ++dy) {
                for (int32_t dx = -r; dx <= r; ++dx) {
                    const Tile t{s.x + dx, s.y + dy};
                    // A lit tile is a wall in the mask but still part of the ring: skipping it made a finished
                    // r=1 ring look empty, and the lock went on to burn a needless r=2 ring.
                    if (!grid.in_bounds(t) || gap(t) != r || (!theirs.mask[theirs.index(t)] && !grid.has_fire_at(t)) ||
                        on_mound(grid, t) || std::find(ring.begin(), ring.end(), t) != ring.end()) continue;
                    if (!grid.has_fire_at(t) && !bomb_ground(grid, t)) {
                        leaky = true;
                        break;
                    }
                    ring.push_back(t);
                }
            }
        }
        if (leaky || ring.empty()) continue;
        for (const Tile t : ring) theirs.mask[theirs.index(t)] = 0;
        const auto field = theirs.search(their.starts, false);
        for (size_t i = 0; i < field.cost.size() && !leaky; ++i) {
            const Tile t{static_cast<int32_t>(i % theirs.width), static_cast<int32_t>(i / theirs.width)};
            leaky = field.cost[i] < Routes::infinity && gap(t) > r + 1;
        }
        if (!leaky) return ring;
    }
    return {};
}

void CommanderBot::State::plan_lock(const BotView& v, Budget& budget) {
    locking = false;
    enemy_hill_locked = false;
    lock.clear();
    lock_hold.clear();
    lock_burning = false;
    if (!params.torch_lock || v.game_mode() == sim::GameMode::Kills187 || sealed || minefield || repairing) return;
    // The lock outranks a wall the quiet hill does not need yet, never a defense, a repair or a breach.
    if ((budget.fire && plan.goal == ColonyGoal::Defend) || plan.goal == ColonyGoal::Breach) return;
    // A lock only delays banking that resumes once the walls go out, and it starves our raids meanwhile:
    // it pays where the clock runs out before the walls do.
    // Phase 22: a team with no Fire Ant left cannot put a wall out, so its hill may be locked mid-game too.
    const bool endgame = !params.torch_window_ticks || v.ticks_left() <= params.torch_window_ticks;
    if (!endgame && !params.torch_opportunist) return;
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    if (!home.present) return;
    if (std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
        const auto it = members.find(a.id);
        return a.type == Type::Fire && a.hp >= 5 && (it == members.end() || !it->second.recovering);
    })) return;
    std::vector<uint8_t> order;
    if (leader < sim::MAX_PLAYERS) order.push_back(leader);
    for (uint8_t e = 0; e < sim::MAX_PLAYERS; ++e)
        if (e != leader) order.push_back(e);
    bool shut = false;
    std::vector<Tile> hold;   // the ring of the first shut hill, and its entrance
    Tile hold_guard{-1, -1};
    for (const uint8_t e : order) {
        if (e == v.seat() || e == v.ally() || !v.rows()[e].present || v.rows()[e].dropped) continue;
        const auto& their = map.hill(e);
        if (!their.present || their.starts.empty() || !torch_absent(v, e)) continue;
        if (!endgame && !torch_opening(v, e)) continue;
        // A hill with no ant left out here is not worth the walk.
        if (std::none_of(v.others().begin(), v.others().end(), [e](const AntView& o) { return o.team == e && o.hp; })) continue;
        std::vector<Tile> unlit;
        const auto ring = lock_ring(v, e);
        bool blocked = false;
        for (const Tile t : ring) {
            if (v.grid().has_fire_at(t)) continue;
            if (occupied(v, t)) blocked = true;
            else unlit.push_back(t);
        }
        if (ring.empty()) continue;
        if (unlit.empty()) {
            // Phase 24.1: the Fire Ant stands by this ring to re-light it (relight_due).
            if (hold.empty()) {
                hold = ring;
                hold_guard = their.entrance;
            }
            shut = true;
            enemy_hill_locked = true;
            // A ring whose last open tile an ant stands on waits for it to move.
            if (blocked) break;
            // A shut hill needs nothing more until a wall goes out: the next enemy hill (2v2) may still be open.
            continue;
        }
        lock_burning = params.torch_relight_ticks && unlit.size() < ring.size();
        lock = std::move(unlit);
        locking = true;
        fire = lock.front();
        budget.fire = 1;
        lock_guard = their.entrance;
        if (enemy_fighter_near(v, their.entrance, 8)) budget.escorts = std::max<size_t>(1, params.fire_escort_min);
        if (!endgame) ++stats.torch_opportunist_plans;
        return;
    }
    if (!hold.empty() && relight_due(v, hold)) {
        lock_hold = std::move(hold);
        lock_burning = true;
        locking = true;
        budget.fire = 1;
        lock_guard = hold_guard;
        if (enemy_fighter_near(v, lock_guard, 8)) budget.escorts = std::max<size_t>(1, params.fire_escort_min);
        return;
    }
    // The corridor burn below stays an endgame play.
    if (shut || !endgame) return;
    // No hill to lock: burn a corridor that cuts an enemy off its main food completely.
    if (!playbooks_on(v) && v.tick() >= next_scan) {
        scan_sites(v);
        next_scan = v.tick() + 200;
    }
    if (sites.enemy >= sim::MAX_PLAYERS || sites.burn.x < 0 || sites.burn_score < 1000 || !site_ok(v, sites.burn) ||
        !torch_absent(v, sites.enemy)) return;
    lock.assign(1, sites.burn);
    lock_guard = sites.burn;
    locking = true;
    fire = sites.burn;
    budget.fire = 1;
    if (deep(v, sites.burn) && enemy_fighter_near(v, sites.burn, 8)) budget.escorts = std::max<size_t>(1, params.fire_escort_min);
}

// Phase 24.1: is a shut ring about to open? Its first wall goes out within torch_relight_ticks (the walk back and
// a margin; the timer is on the engine's grid, see bot_view.hpp), or an ant stands on its last open tile.
bool CommanderBot::State::relight_due(const BotView& v, const std::vector<Tile>& ring) const {
    if (!params.torch_relight_ticks) return false;
    uint32_t first = std::numeric_limits<uint32_t>::max();
    for (const Tile t : ring) {
        if (!v.grid().has_fire_at(t)) return true;
        const uint32_t life = v.grid().get_fire_timer(t);
        if (!life || life >= v.ticks_left()) continue;
        first = std::min(first, life);
    }
    return first <= params.torch_relight_ticks;
}

// Phase 24.1: the Fire Ant stands within reach of the lock's ring (its open tiles, or the shut ring it holds).
bool CommanderBot::State::torch_at_ring(const AntView& a) const {
    const auto near = [&](Tile t) { return a.tile.chebyshev_dist(t) <= kStandbyTiles + 1; };
    return std::any_of(lock.begin(), lock.end(), near) || std::any_of(lock_hold.begin(), lock_hold.end(), near);
}

// Phase 24.1: the Fire Ant waits a few tiles off a shut ring, on the side it comes from; torch() lights a wall
// once it goes out. Nothing else may take it meanwhile (harvest_owner: Owner::Standby).
bool CommanderBot::State::torch_standby(const BotView& v, GatedOrders& out, const AntView& a, Member& m) {
    m.action = Action::Harvest;
    // Phase 25: a dying wall with no enemy near it is put out and lit again fresh, instead of waiting for it to go out.
    if (lock_refresh_on(v) && ring_work(v, out, a, m, lock_hold, lock_guard)) return true;
    Tile post = lock_hold.front();
    for (const Tile t : lock_hold)
        if (a.tile.chebyshev_dist(t) < a.tile.chebyshev_dist(post)) post = t;
    const int32_t d = a.tile.chebyshev_dist(post);
    if (d <= kStandbyTiles + 1 || v.has_pending_path(a.id) || (a.state == sim::UnitState::Walking && m.site == post)) return false;
    const Tile stage{post.x + (a.tile.x - post.x) * kStandbyTiles / d, post.y + (a.tile.y - post.y) * kStandbyTiles / d};
    // Never walk up to a guard alone: wait where it is for the escort (budget.escorts) or for the guard to leave.
    if (escorts_near(v, a) == 0 && enemy_fighter_near(v, stage, kStandbyTiles)) return false;
    Orders walk;
    walk.move({a.id}, stage);
    if (!issue(v, out, walk.intents().front())) return false;
    m.site = post;
    m.retry = v.tick() + 40;
    ++stats.torch_standbys;
    return true;
}

// The Fire Ant on a lock: it lights the next open tile, or backs off when caught alone.
bool CommanderBot::State::torch(const BotView& v, GatedOrders& out, const AntView& a, Member& m) {
    if (repairing || plan.goal == ColonyGoal::Breach) return firefighter(v, out, a, m);
    if (a.hp <= 5 && enemy_fighter_near(v, a.tile, 3) && escorts_near(v, a) == 0) {
        m.action = Action::Harvest;
        m.playbook = false;
        if (a.tile.chebyshev_dist(queue_of(v)) <= 3) return false;
        Orders walk;
        walk.move({a.id}, queue_of(v), Priority::Urgent);
        if (!issue(v, out, walk.intents().front())) return false;
        ++stats.fire_retreats;
        m.retry = v.tick() + 60;
        return true;
    }
    // Phase 19 rule: a guarded lock waits for the escort instead of walking a lone Fire Ant in.
    // Phase 24.1: not a Fire Ant already standing at a burning ring with no enemy Combat Ant in reach of it: the
    // ants walled in cannot get at it, and waiting there would let the hill out.
    const int32_t clear = 2 * static_cast<int32_t>(params.fire_escort_radius) + 2;
    const bool at_ring = lock_burning && torch_at_ring(a) && !enemy_fighter_near(v, a.tile, kStandbyTiles);
    if (!at_ring && params.fire_escort_min && escorts_near(v, a) < params.fire_escort_min &&
        (enemy_fighter_near(v, lock_guard, clear) || enemy_fighter_near(v, a.tile, clear))) {
        ++stats.fire_escort_waits;
        m.action = Action::Harvest;
        m.playbook = false;
        m.retry = v.tick() + 30;
        return false;
    }
    if (lock.empty()) return !lock_hold.empty() && torch_standby(v, out, a, m);
    // Any enemy ant near a busy hill would fail cast_threatened: only a Combat Ant beside the tile stops the lock.
    for (const Tile t : lock) {
        if (v.grid().has_fire_at(t) || occupied(v, t) || enemy_fighter_near(v, t, 2)) continue;
        Orders order;
        order.special(a.id, t);
        if (!issue(v, out, order.intents().front())) continue;
        m.action = Action::Ignite;
        m.site = t;
        m.retry = v.tick() + profile.reaction_delay + 40;
        m.playbook = true;
        ++stats.torch_locks;
        if (std::find(lock_lit.begin(), lock_lit.end(), t) != lock_lit.end()) ++stats.torch_relights;
        else lock_lit.push_back(t);
        return true;
    }
    return false;
}

// Free Combat Ants strike an enemy Fire Ant they outmatch: it is the only ant that puts our walls out.
bool CommanderBot::State::hunt_torch(const BotView& v, GatedOrders& out) {
    if (!params.torch_lock || !params.torch_hunt_reach || v.game_mode() == sim::GameMode::Kills187 || v.tick() < torch_hunt_after)
        return false;
    const auto reach = static_cast<int32_t>(params.torch_hunt_reach);
    const auto& home = v.map()->hill(v.seat());
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (e.type != Type::Fire) continue;
        // In a duel a clean shot is a Fire Ant on our half, or one that guards a hill we are about to lock:
        // chasing one that keeps its own hill's wall pulled our fighters into the enemy base (TREASURE duels,
        // 19 of 60). In teams the deep hunt pays (2v2 Top vs Bottom, 360 games: 47.8% without it, 50.6% with).
        const auto& their = v.map()->hill(e.team);
        const bool our_half = home.present && their.present && e.tile.chebyshev_dist(home.entrance) < e.tile.chebyshev_dist(their.entrance);
        if (!our_half && !locking && v.ally() >= sim::MAX_PLAYERS) continue;
        std::vector<uint32_t> ids;
        int32_t ours = 0;
        for (const auto& a : v.mine()) {
            const int32_t d = a.tile.chebyshev_dist(e.tile);
            if (a.type != Type::Combat || a.hp < 4 || !a.takes_orders() || a.holding || a.carried_points ||
                v.has_pending_path(a.id) || d > reach) continue;
            const auto& m = members[a.id];
            if (m.recovering || m.action == Action::Heal) continue;
            if (fire_tile_blocked(v, a, e.tile) || !approach_safe(v, a, e)) continue;
            if (params.chase_leash && ((m.memory.shun_enemy == e.id && v.tick() < m.memory.shun_until) ||
                                       near_enemy_hill_danger(v, a, &e))) continue;
            // Do not hijack a Combat Ant already walking closely at a different live combat target.
            if (params.smart_clicks && a.state == sim::UnitState::Walking && m.memory.chase_target != 0 &&
                m.memory.chase_target != e.id && d > 2) continue;
            ours += power(a);
            if (a.state != sim::UnitState::Attacking && ids.size() < profile.max_ants_per_command) ids.push_back(a.id);
        }
        if (ids.empty()) continue;
        const int32_t check_r = our_half ? 3 : 8;
        if (ours + ally_strength(v, e.tile, check_r) < enemy_strength(v, e.tile, check_r)) continue;
        if (!our_half && params.peel_defense) {
            size_t ally_fighters = 0;
            for (const auto& o : v.others()) {
                if (o.team == v.ally() && o.hp > 0 && o.type == Type::Combat && o.tile.chebyshev_dist(e.tile) <= 10)
                    ++ally_fighters;
            }
            // Never trickle a lone Combat Ant deep into the enemy's half/base to chase a Fire Ant.
            if (ids.size() + ally_fighters < 2u) continue;
            if (base_backoff_active(v, e.team, e.tile, ids.size())) continue;
        }
        if (params.smart_clicks && std::all_of(ids.begin(), ids.end(), [&](uint32_t id) {
            const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& u) { return u.id == id; });
            return it != v.mine().end() && it->state == sim::UnitState::Walking &&
                   members[id].memory.chase_target == e.id && v.tick() < members[id].memory.chase_started + 40u;
        })) continue;
        Orders strike;
        strike.attack(ids, e.tile, Priority::Urgent, params.peel_defense != 0);
        if (!issue(v, out, strike.intents().front())) continue;
        target = e.id;
        pursue_tile = e.tile;
        pursue_tick = v.tick();
        ++stats.torch_hunts;
        torch_hunt_after = v.tick() + 40;
        return true;
    }
    return false;
}

// Phase 22: count every enemy team's living Fire Ants at each look; a drop is a lost Fire Ant.
// Phase 22.1: with Fog of War an ant that leaves our sight is gone from v.others() as surely as a dead one, so a
// drop proves nothing and nothing latches (torch_opening also stays shut under fog: zero seen is not zero alive).
void CommanderBot::State::watch_torches(const BotView& v) {
    std::array<uint8_t, sim::MAX_PLAYERS> now{};
    for (const AntView* e : enemies(v)) {
        if (e->team >= sim::MAX_PLAYERS || e->team == v.seat() || e->type != Type::Fire) continue;
        if (now[e->team] < 255) ++now[e->team];
    }
    for (size_t t = 0; t < now.size() && !v.fog_of_war(); ++t) {
        if (now[t] < enemy_torches[t]) {
            torch_lost[t] = true;
            ++stats.torch_kills_seen;
        }
    }
    enemy_torches = now;
}

// Phase 22: may the lock run before the endgame on this enemy's hill?
bool CommanderBot::State::torch_opening(const BotView& v, uint8_t enemy) const {
    if (!params.torch_opportunist || enemy >= sim::MAX_PLAYERS || enemy_torches[enemy] || v.fog_of_war()) return false;
    // 2v2 MEDIUM, seeds 31-90: 114 of 120 without the mid-game lock, 109.5 with it (our Thieves need those doors open).
    // Phase 26.3: allow team opportunistic mid-game lock after a confirmed enemy Fire Ant kill (torch_lost[enemy]) when
    // our team holds a spare Fire Ant (>=2 team Fire Ants) OR our own east ring is already shut.
    if (v.ally() < sim::MAX_PLAYERS && params.torch_opportunist < 2) {
        if (!params.colony_hygiene || !torch_lost[enemy]) return false;
        size_t team_fires = 0;
        for (const auto& a : v.mine()) team_fires += (a.type == Type::Fire && a.hp > 0) ? 1u : 0u;
        for (const auto& o : v.others()) team_fires += (o.team == v.ally() && o.type == Type::Fire && o.hp > 0) ? 1u : 0u;
        const auto& home = v.map()->hill(v.seat());
        const auto east = east_tiles(home);
        const bool own_ring_shut = home.present && std::all_of(east.begin(), east.end(), [&](Tile t) {
            return v.grid().in_bounds(t) && v.grid().has_fire_at(t);
        });
        if (team_fires < 2u && !own_ring_shut) return false;
    }
    // A team that never had a Fire Ant counts once it banks after torch_open_tick.
    const int32_t enemy_score = params.colony_hygiene ? v.rows()[enemy].individual_score : v.rows()[enemy].score;
    if (!torch_lost[enemy] && (!params.torch_open_tick || v.tick() < params.torch_open_tick || enemy_score <= 0))
        return false;
    const auto& their = v.map()->hill(enemy);
    const auto hats = static_cast<int32_t>(params.torch_hat_radius);
    // A Fire hat beside the hill arms the team again within seconds.
    if (std::any_of(v.powerups().begin(), v.powerups().end(), [&](const PowerUpView& p) {
        return p.kind == Type::Fire && p.tile.chebyshev_dist(their.entrance) <= hats;
    })) return false;
    // Our own or allied Thief raiding that hill needs its door open.
    if (v.ally() < sim::MAX_PLAYERS && std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) {
        return o.team == v.ally() && o.type == Type::Thief && o.hp && o.tile.chebyshev_dist(their.raid) <= 12;
    })) return false;
    return std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
        if (a.type != Type::Thief || !a.hp) return false;
        const auto it = members.find(a.id);
        return (it != members.end() && it->second.action == Action::Raid) || a.tile.chebyshev_dist(their.raid) <= 12;
    });
}

}  // namespace ants::ai
