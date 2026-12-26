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
#include "commander_state.hpp"

#include <algorithm>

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
    lock.clear();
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
    for (const uint8_t e : order) {
        if (e == v.seat() || e == v.ally() || !v.rows()[e].present || v.rows()[e].dropped) continue;
        const auto& their = map.hill(e);
        if (!their.present || their.starts.empty() || !torch_absent(v, e)) continue;
        if (!endgame && !torch_opening(v, e)) continue;
        // A hill with no ant left out here is not worth the walk.
        if (std::none_of(v.others().begin(), v.others().end(), [e](const AntView& o) { return o.team == e && o.hp; })) continue;
        std::vector<Tile> unlit;
        bool any = false, blocked = false;
        for (const Tile t : lock_ring(v, e)) {
            any = true;
            if (v.grid().has_fire_at(t)) continue;
            if (occupied(v, t)) blocked = true;
            else unlit.push_back(t);
        }
        if (!any) continue;
        // A ring whose last open tile an ant stands on waits for it to move.
        if (unlit.empty() && blocked) return;
        // A shut hill needs nothing more until a wall goes out: the next enemy hill (2v2) may still be open.
        if (unlit.empty()) {
            shut = true;
            continue;
        }
        lock = std::move(unlit);
        locking = true;
        fire = lock.front();
        budget.fire = 1;
        lock_guard = their.entrance;
        if (enemy_fighter_near(v, their.entrance, 8)) budget.escorts = std::max<size_t>(1, params.fire_escort_min);
        if (!endgame) ++stats.torch_opportunist_plans;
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

// The Fire Ant on a lock: it lights the next open tile, or backs off when caught alone.
bool CommanderBot::State::torch(const BotView& v, Orders& out, const AntView& a, Member& m) {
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
    const int32_t clear = 2 * static_cast<int32_t>(params.fire_escort_radius) + 2;
    if (params.fire_escort_min && escorts_near(v, a) < params.fire_escort_min &&
        (enemy_fighter_near(v, lock_guard, clear) || enemy_fighter_near(v, a.tile, clear))) {
        ++stats.fire_escort_waits;
        m.action = Action::Harvest;
        m.playbook = false;
        m.retry = v.tick() + 30;
        return false;
    }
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
        return true;
    }
    return false;
}

// Free Combat Ants strike an enemy Fire Ant they outmatch: it is the only ant that puts our walls out.
bool CommanderBot::State::hunt_torch(const BotView& v, Orders& out) {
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
            if (a.type != Type::Combat || a.hp < 4 || !a.takes_orders() || a.holding || a.carried_points ||
                v.has_pending_path(a.id) || a.tile.chebyshev_dist(e.tile) > reach) continue;
            const auto& m = members[a.id];
            if (m.recovering || m.action == Action::Heal) continue;
            ours += power(a);
            if (a.state != sim::UnitState::Attacking && ids.size() < profile.max_ants_per_command) ids.push_back(a.id);
        }
        if (ids.empty() || ours + ally_strength(v, e.tile, 3) < enemy_strength(v, e.tile, 3)) continue;
        Orders strike;
        strike.attack(ids, e.tile, Priority::Urgent);
        if (!issue(v, out, strike.intents().front())) continue;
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
    if (v.ally() < sim::MAX_PLAYERS && params.torch_opportunist < 2) return false;
    // A team that never had a Fire Ant counts once it banks after torch_open_tick.
    if (!torch_lost[enemy] && (!params.torch_open_tick || v.tick() < params.torch_open_tick || v.rows()[enemy].score <= 0))
        return false;
    const auto& their = v.map()->hill(enemy);
    const auto hats = static_cast<int32_t>(params.torch_hat_radius);
    // A Fire hat beside the hill arms the team again within seconds.
    if (std::any_of(v.powerups().begin(), v.powerups().end(), [&](const PowerUpView& p) {
        return p.kind == Type::Fire && p.tile.chebyshev_dist(their.entrance) <= hats;
    })) return false;
    // Our own Thief raiding that hill needs its door open.
    return std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
        if (a.type != Type::Thief || !a.hp) return false;
        const auto it = members.find(a.id);
        return (it != members.end() && it->second.action == Action::Raid) || a.tile.chebyshev_dist(their.raid) <= 12;
    });
}

}  // namespace ants::ai
