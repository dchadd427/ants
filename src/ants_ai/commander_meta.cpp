// Phase 21 (#689): the veteran Bomber and Fire Ant meta.
//
// Engine facts this file plays to (docs/GAMEPLAY.md, "Special Abilities"):
//   - a bomb is a walkable mine, not a wall: every team sees it, and the enemy's walks do NOT route
//     around it, so an enemy that walks its shortest way steps on it (2 HP and a 4 tile throw, or a dud);
//   - a fire wall IS a wall: no ant but a Fire Ant walks into it, for up to 180 s, until a Fire Ant puts it out.
//
// Bomber meta (bomber_meta, Score play on open ground only):
//   - pick-up: with no Bomber of our own, a Bomber hat within bomb_hat_reach of our hill is taken (in a duel
//     bomb_duel_hat_reach: a lone colony spares less of a walk);
//   - defusal: an enemy bomb within bomb_defuse_radius of our hill, or on one of our harvest lanes, is defused;
//   - mid-fight bombing: a Bomber within bomb_fight_reach of a melee plants on a free tile beside the enemy
//     fighters (never beside more of our ants than theirs), so a step or a throw sets it off;
//   - perimeter: up to bomb_perimeter bombs ring our hill bomb_ring tiles out, on the enemy's shortest walks
//     to our raid tile, never within bomb_lane_gap of the walks to our busiest piles, and only when masking
//     them leaves every one of those trips within 105% of its length.
// Fire Ant lockdown (torch_lock):
//   - in the last torch_window_ticks of the match, when an enemy team has no Fire Ant within torch_far of its
//     hill, our Fire Ant (escorted when an enemy Combat Ant guards it) rings the hill's exit with fire: the
//     carriers outside never bank again and the ants inside never come out. Only a ring that a path search
//     proves sealed is lit. Earlier in the match a lock only delays banking and starves our own raids;
//   - without a lock to light it burns a corridor that cuts that enemy off its main food completely;
//   - free Combat Ants strike an enemy Fire Ant within torch_hunt_reach that they outmatch; in a duel only on
//     our half of the map or while we lock (a Fire Ant at home keeping its own wall is no clean shot).
// Phase 22 (#691), from a human playtest on TREASURE that Phase 21 lost 1,675 to 2,840:
//   - thief_guard: an enemy Thief within thief_guard_radius of our raid tile is swarmed on every map while we
//     have a bank to lose, before it steals: Combat Ants first, else up to thief_guard_workers empty Workers;
//   - torch_opportunist: once an enemy team has lost its Fire Ant (or, from torch_open_tick, banks with none),
//     the lock runs mid-game too, unless a Fire hat lies within torch_hat_radius of that hill or our own Thief
//     is raiding it. Nobody there can put the wall out, so it holds for its whole 180 s. Duels only at 1; 2 adds
//     teams, where it cost MEDIUM's Thief raids;
//   - bomb_duel_near: in a duel an empty Worker already within bomb_duel_near of a Bomber hat (twice that under
//     enemy bomb, Thief or Fire pressure) takes it, up to bomb_duel_far from our hill, after bomb_duel_after.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/contact_eta.hpp"
#include "commander_paths.hpp"

namespace ants::ai {
namespace {

using Tile = sim::TileCoord;
using commander_paths::Routes;

bool occupied(const BotView& v, Tile t) {
    const auto at = [t](const AntView& a) { return a.tile == t; };
    return std::any_of(v.mine().begin(), v.mine().end(), at) || std::any_of(v.others().begin(), v.others().end(), at);
}

int32_t power(const AntView& a) { return a.hp * (a.type == sim::AntType::Combat ? 2 : 1); }

}  // namespace

bool CommanderBot::State::meta_bombs(const BotView& v) const {
    return params.bomber_meta && v.game_mode() != sim::GameMode::Kills187 && !sealed && !minefield &&
        v.map()->hill(v.seat()).present;
}

// A colony of one or two ants needs its Bomber on food: the meta starts at three.
bool CommanderBot::State::bomber_free(const BotView& v) const { return meta_bombs(v) && v.mine().size() >= 3; }

bool CommanderBot::State::bomber_hat(const BotView& v, const PowerUpView& p) const {
    if (p.kind != Type::Bomber || !meta_bombs(v)) return false;
    if (std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Bomber; })) return false;
    const auto& home = v.map()->hill(v.seat());
    const int32_t d = p.tile.chebyshev_dist(home.entrance);
    // Phase 21 duels: a hat 10 to 14 tiles out (TREASURE) cost a lone colony more harvest than its Bomber won back.
    const uint32_t reach = v.ally() < sim::MAX_PLAYERS ? params.bomb_hat_reach : params.bomb_duel_hat_reach;
    if (d > static_cast<int32_t>(reach)) return false;
    return !team_on(v) || !ally_claims(v, p.tile, d);
}

bool CommanderBot::State::on_lane(Tile t) const {
    if (lane_width == 0 || t.x < 0 || t.y < 0) return false;
    const size_t i = static_cast<size_t>(t.y) * lane_width + static_cast<size_t>(t.x);
    return i < lane_mask.size() && lane_mask[i];
}

// Our lanes (the walks to the three cheapest piles and every pile our ants work) and the perimeter sites.
void CommanderBot::State::plan_perimeter(const BotView& v) {
    perimeter.clear();
    lane_mask.clear();
    lane_width = 0;
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    if (!home.present || home.starts.empty()) return;
    Routes ours(v);
    const auto own = ours.search(home.starts, false);
    // The lanes are the walks we mean to take, so a hostile mine on one does not move the lane (it is defused).
    Routes lanes(v);
    lanes.ignore_bombs = true;
    const auto intended = lanes.search(home.starts, false);
    struct Trip { Tile click{}, end{}; int64_t cost{}, safe{}; bool worked{}; };
    std::vector<Trip> trips;
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info || !p.remaining || !info->approach[v.seat()].reachable()) continue;
        Trip trip;
        trip.click = info->approach[v.seat()].click;
        trip.cost = lanes.beside(intended, trip.click, &trip.end);
        if (trip.cost >= lanes.penalty || trip.end.x < 0) continue;
        trip.safe = ours.beside(own, trip.click);
        trip.worked = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            uint32_t pile{};
            return harvest.assigned_pile(a.id, pile) && pile == p.index;
        });
        trips.push_back(trip);
    }
    std::stable_sort(trips.begin(), trips.end(), [](const Trip& a, const Trip& b) { return a.cost < b.cost; });
    std::vector<Trip> kept;
    for (size_t i = 0; i < trips.size(); ++i)
        if (i < 3 || trips[i].worked) kept.push_back(trips[i]);
    lane_width = ours.width;
    lane_mask.assign(ours.mask.size(), 0);
    const auto gap = static_cast<int32_t>(params.bomb_lane_gap);
    const auto& grid = v.grid();
    for (const auto& trip : kept) {
        for (Tile t = trip.end; t.x >= 0; t = intended.parent[lanes.index(t)]) {
            for (int32_t dy = -gap; dy <= gap; ++dy)
                for (int32_t dx = -gap; dx <= gap; ++dx) {
                    const Tile n{t.x + dx, t.y + dy};
                    if (grid.in_bounds(n)) lane_mask[ours.index(n)] = 1;
                }
        }
    }
    if (!params.bomb_perimeter) return;
    // The enemy's walks to our raid tile: slack is how far a tile lies off its shortest one.
    std::vector<Tile> door;
    for (int32_t dy = -1; dy <= 1; ++dy)
        for (int32_t dx = -1; dx <= 1; ++dx) door.push_back({home.raid.x + dx, home.raid.y + dy});
    std::vector<int64_t> slack(ours.mask.size(), Routes::infinity);
    for (uint8_t e = 0; e < sim::MAX_PLAYERS; ++e) {
        if (e == v.seat() || e == v.ally() || !v.rows()[e].present || v.rows()[e].dropped) continue;
        const auto& their = map.hill(e);
        if (!their.present || their.starts.empty()) continue;
        Routes theirs(v, e);
        const auto out_field = theirs.search(their.starts, false);
        const auto in_field = theirs.search(door, false);
        int64_t best = Routes::infinity;
        for (const Tile t : door)
            if (grid.in_bounds(t)) best = std::min(best, out_field.cost[theirs.index(t)]);
        if (best >= theirs.penalty) continue;
        for (size_t i = 0; i < slack.size(); ++i) {
            if (out_field.cost[i] >= theirs.penalty || in_field.cost[i] >= theirs.penalty) continue;
            slack[i] = std::min(slack[i], out_field.cost[i] + in_field.cost[i] - best);
        }
    }
    const auto ring = static_cast<int32_t>(params.bomb_ring);
    // Our perimeter mines still in the ground fill their slots: a replan only replaces the ones that went
    // off (the first version picked bomb_perimeter new sites every 600 ticks and kept the Bomber off food).
    for (const auto& b : v.bombs()) {
        const int32_t d = b.tile.chebyshev_dist(home.entrance);
        if (b.owner == v.seat() && d >= ring && d <= ring + 1) perimeter.push_back(b.tile);
    }
    std::vector<std::pair<int64_t, Tile>> band;
    for (int32_t dy = -ring - 1; dy <= ring + 1; ++dy) {
        for (int32_t dx = -ring - 1; dx <= ring + 1; ++dx) {
            const Tile t{home.entrance.x + dx, home.entrance.y + dy};
            const int32_t d = t.chebyshev_dist(home.entrance);
            if (d < ring || d > ring + 1 || !grid.in_bounds(t) || !bomb_ground(grid, t) || grid.has_fire_at(t) ||
                grid.has_powerup_at(t) || lane_mask[ours.index(t)] || !ours.mask[ours.index(t)]) continue;
            const int64_t s = slack[ours.index(t)];
            if (s <= 60) band.emplace_back(s, t);
        }
    }
    std::stable_sort(band.begin(), band.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    // Greedy picks two tiles apart; each must leave our kept trips within 105%. A trip a hostile mine already
    // blocks is left to the defusal.
    const auto base = ours.mask;
    for (const auto& [s, t] : band) {
        if (perimeter.size() >= params.bomb_perimeter) break;
        if (std::any_of(perimeter.begin(), perimeter.end(), [t](Tile p) { return p.chebyshev_dist(t) < 2; })) continue;
        ours.mask[ours.index(t)] = 0;
        for (const Tile p : perimeter) ours.mask[ours.index(p)] = 0;
        const auto blocked = ours.search(home.starts, false);
        bool safe = true;
        for (const auto& trip : kept) {
            if (trip.safe >= ours.penalty) continue;
            const auto c = ours.beside(blocked, trip.click);
            if (c >= ours.penalty || c * 100 > trip.safe * 105) safe = false;
        }
        ours.mask = base;
        if (safe) perimeter.push_back(t);
    }
}

// A free tile beside enemy fighters in a melee our ants are in, nearest the Bomber.
CommanderBot::State::Tile CommanderBot::State::fight_site(const BotView& v, const AntView& a) const {
    const auto reach = static_cast<int32_t>(params.bomb_fight_reach);
    const auto& grid = v.grid();
    const auto& home = v.map()->hill(v.seat());
    Tile best{-1, -1};
    int32_t top = 0;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || a.tile.chebyshev_dist(e.tile) > reach) continue;
        const bool melee = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
            return o.id != a.id && o.hp && o.type != Type::Bomber && o.tile.chebyshev_dist(e.tile) <= (o.type == Type::Combat ? 2 : 1);
        });
        if (!melee) continue;
        // The enemy falls back toward its own hill (a 1 HP engine retreat walks straight, past BombDetour).
        const auto& their = v.map()->hill(e.team);
        const int32_t back = their.present ? e.tile.chebyshev_dist(their.entrance) : 0;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                const Tile t{e.tile.x + dx, e.tile.y + dy};
                if ((!dx && !dy) || !bomb_ground(grid, t) || grid.has_bomb_at(t) || grid.has_fire_at(t) || grid.has_powerup_at(t) ||
                    on_lane(t) || occupied(v, t) || (home.present && t.chebyshev_dist(home.entrance) < 3)) continue;
                int32_t score = 0;
                for (const auto& o : v.others()) {
                    if (!o.hp || o.tile.chebyshev_dist(t) > 1) continue;
                    score += o.team == v.ally() ? -8 : 10;      // an ally's fighter is as dear as our own
                }
                for (const auto& o : v.mine())
                    if (o.id != a.id && o.tile.chebyshev_dist(t) <= 1) score -= 8;
                score = score * 4 - a.tile.chebyshev_dist(t);
                if (score <= 0) continue;
                // Ties go to the retreat side.
                const int32_t key = score * 2 + (their.present && t.chebyshev_dist(their.entrance) < back ? 1 : 0);
                if (key > top) {
                    top = key;
                    best = t;
                }
            }
        }
    }
    return best;
}

// Phase 21: our harvesting Bomber defuses, bombs a fight or mines the perimeter, in that order.
bool CommanderBot::State::bomber_meta(const BotView& v, Orders& out) {
    // Phase 23: a Bomber walking to an enemy doorway that a threat closes on gives it up first. Phase 23.1: before
    // bomber_free, so a colony that fell below three ants mid-walk still pulls its Bomber back.
    if (params.base_bomb && base_abort(v, out)) return true;
    if (!bomber_free(v)) return false;
    if (v.tick() >= next_perimeter || v.piles().size() != perimeter_piles) {
        plan_perimeter(v);
        perimeter_piles = v.piles().size();
        next_perimeter = v.tick() + 600;
    }
    const AntView* bomber = nullptr;
    for (const auto& a : v.mine()) {
        if (a.type != Type::Bomber || a.hp < 4 || !a.takes_orders() || a.holding || a.carried_points || v.has_pending_path(a.id)) continue;
        if (!a.idle() && a.state != sim::UnitState::Walking) continue;
        const auto& m = members[a.id];
        if (assignment(a.id) != Role::Economy || m.role != Role::Economy || m.recovering || m.action == Action::Heal ||
            v.tick() < m.retry) continue;
        bomber = &a;
        break;
    }
    if (!bomber) return false;
    const AntView& a = *bomber;
    auto& m = members[a.id];
    const auto& home = v.map()->hill(v.seat());
    EngineWalks walks(v);
    // A Bomber already walking to this very site keeps its order: a fresh click would cost an order and
    // restart its path (`busy`, and the meta stops there without an order this look).
    bool busy = false;
    const auto send = [&](Tile t, Priority priority) {
        if (m.action == Action::Plant && m.site == t && a.state == sim::UnitState::Walking) {
            busy = true;
            return false;
        }
        if (walks.special(a, t) != EngineWalks::Walk::Clear) return false;
        Orders order;
        order.special(a.id, t, priority);
        if (!issue(v, out, order.intents().front())) return false;
        m.action = Action::Plant;
        m.site = t;
        m.retry = v.tick() + profile.reaction_delay + 60;
        return true;
    };
    // 1. Counter-bomber defusal: enemy bombs at our hill, at our ally's hill or on our lanes, nearest first.
    if (params.bomb_defuse_radius) {
        const auto radius = static_cast<int32_t>(params.bomb_defuse_radius);
        // The ally's hill too (2v2), unless the ally has a Bomber of its own to clear it: sending ours across the
        // map to an ally that can defuse cost us more than it saved (TREASURE 2v2, 180 games: 92 with it, 98 without).
        const HillInfo* ally_hill = nullptr;
        const bool ally_bomber = std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) {
            return o.team == v.ally() && o.hp && o.type == Type::Bomber;
        });
        if (v.ally() < sim::MAX_PLAYERS && !ally_bomber && v.map()->hill(v.ally()).present) ally_hill = &v.map()->hill(v.ally());
        std::vector<std::pair<int32_t, Tile>> threats;
        for (const auto& b : v.bombs()) {
            if (b.owner == v.seat() || b.owner == v.ally() || occupied(v, b.tile)) continue;
            const bool near_home = b.tile.chebyshev_dist(home.entrance) <= radius ||
                (ally_hill && b.tile.chebyshev_dist(ally_hill->entrance) <= radius);
            if (!near_home && !on_lane(b.tile)) continue;
            threats.emplace_back(a.tile.chebyshev_dist(b.tile), b.tile);
        }
        std::stable_sort(threats.begin(), threats.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        for (const auto& [d, t] : threats) {
            (void)d;
            if (cast_threatened(v, a, t)) continue;
            if (send(t, Priority::Normal)) {
                ++stats.defusals;
                return true;
            }
            if (busy) return false;
        }
    }
    // 2. Mid-fight bombing.
    if (params.bomb_fight_reach && v.tick() >= fight_bomb_after) {
        const Tile t = fight_site(v, a);
        if (t.x >= 0 && send(t, Priority::Urgent)) {
            ++stats.fight_bombs;
            fight_bomb_after = v.tick() + 60;
            return true;
        }
        if (busy) return false;
    }
    // 3. The perimeter, while the hill is quiet.
    if (v.tick() < defend_until) return false;
    bool laid = true;
    for (const Tile t : perimeter) {
        if (v.grid().has_bomb_at(t)) continue;
        laid = false;
        if (!bomb_ground(v.grid(), t) || occupied(v, t) || cast_threatened(v, a, t)) continue;
        if (send(t, Priority::Normal)) {
            ++stats.perimeter_bombs;
            return true;
        }
        if (busy) return false;
    }
    // 4. Phase 23: an undefended enemy doorway, once our own perimeter is laid (base_bomb). A Bomber already on its way
    // there keeps its walk.
    // base_bomb 1: 2v2 only (TREASURE duels lost the Bomber's harvest walks, see docs); 2: duels too.
    const bool offense = params.base_bomb >= 2 || (params.base_bomb == 1 && v.ally() < sim::MAX_PLAYERS);
    if (!offense || !laid || a.hp < 6 || v.tick() < base_hold_until) return false;
    if (base_target.x >= 0 && m.action == Action::Plant && m.site == base_target && a.state == sim::UnitState::Walking) return false;
    uint8_t enemy{};
    const Tile t = base_site(v, a, enemy);
    if (t.x < 0) {
        base_hold_until = v.tick() + 100;
        return false;
    }
    if (cast_threatened(v, a, t) || !send(t, Priority::Normal)) {
        if (!busy) base_hold_until = v.tick() + 100;
        return false;
    }
    base_target = t;
    return true;
}

bool CommanderBot::State::torch_absent(const BotView& v, uint8_t enemy) const {
    const auto& their = v.map()->hill(enemy);
    const auto far = static_cast<int32_t>(params.torch_far);
    return std::none_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.team != v.ally() && e.hp && e.type == Type::Fire && e.tile.chebyshev_dist(their.entrance) <= far;
    });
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
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || e.type != Type::Fire) continue;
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

// Phase 22.1 approach radar: a human reads the minimap's moving dots, not a fixed ring around the hill. Each look
// records every visible enemy ant's distance to our raid tile; an ant whose last step took it nearer is closing.
// A sideways step (same distance, new tile) or kStillTicks without a step clears the flag: a kiting Thief hovers.
void CommanderBot::State::track_approach(const BotView& v, Tile raid_tile) {
    constexpr uint64_t kStillTicks = 32;
    std::map<uint32_t, Closing> next;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || e.team == v.seat() || !e.hp) continue;
        Closing c;
        c.d = e.tile.chebyshev_dist(raid_tile);
        c.tile = e.tile;
        c.moved = v.tick();
        const auto it = radar.find(e.id);
        if (it != radar.end()) {
            if (it->second.tile == e.tile) {
                c.closing = it->second.closing && v.tick() <= it->second.moved + kStillTicks;
                c.moved = it->second.moved;
            } else {
                c.closing = c.d < it->second.d;
            }
        }
        next.emplace(e.id, c);
    }
    radar.swap(next);
}

// Phase 22: an enemy Thief closing on our hill is swarmed before it steals. Phase 21 only answered one on
// bridged maps, or after a theft; a human's Thief spam on TREASURE drained a bank whose Workers kept eating.
// Phase 22.1: the radar sees a Thief closing from 18 tiles and a pack of two or more closers closing from 20,
// so the guard stands before the front door is reached. A Thief hovering within the guard radius only gets
// Combat Ants (kiting it must not pull our Workers off food), and a gate shut by fire walls pulls no Worker
// for an empty-handed threat outside it.
bool CommanderBot::State::guard_hill(const BotView& v, Orders& out) {
    if (!params.thief_guard || v.game_mode() == sim::GameMode::Kills187) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    constexpr int32_t kThiefRadar = 18, kPackRadar = 20, kPackSpread = 8, kEmergency = 4;
    const auto radius = static_cast<int32_t>(params.thief_guard_radius);
    const auto closing = [&](const AntView& e) {
        const auto it = radar.find(e.id);
        return it != radar.end() && it->second.closing;
    };
    const AntView* thief = nullptr;
    bool incoming = false, pack = false;
    int32_t best = 1 << 20;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || e.type != Type::Thief || v.powerup_at(e.tile)) continue;
        // A Thief carrying loot drops it as a lunchbox when it dies: worth a few more tiles of chase.
        const bool loot = e.holding || e.carried_points;
        if (v.score() <= 0 && !loot) continue;
        const int32_t d = e.tile.chebyshev_dist(home.raid);
        const bool near_hill = d <= radius + (loot ? 4 : 0);
        const bool coming = (closing(e) && d <= kThiefRadar) || (near_hill && (loot || d <= kEmergency));
        if (!coming && !near_hill) continue;
        // An incoming Thief outranks a hovering one at any distance.
        const int32_t key = d + (coming ? 0 : 1 << 16);
        if (key < best) {
            best = key;
            thief = &e;
            incoming = coming;
        }
    }
    // A raid pack: two or more enemy ants closing on the hill within kPackSpread of each other. Its Thief is the
    // target, else its closest ant. In teams enemy Workers make no pack and only a bank threat (a Thief or loot in
    // the pack) pulls our Workers: on TINY 2v2 the walks of four enemy Workers to the food beside our hill read as
    // raids, and our Workers chased them off food (34 -> 10 of 40). Duels keep both (TREASURE seeds 1-60: 62 of
    // 120 so, 45 with the team rule, 57 without packs, 61 for Phase 22).
    const bool duel = v.ally() >= sim::MAX_PLAYERS;
    bool bank_threat = false;
    if (!incoming) {
        std::vector<std::pair<int32_t, const AntView*>> closers;
        for (const auto& e : v.others()) {
            if (e.team == v.ally() || e.team == v.seat() || !e.hp || (e.type == Type::Worker && !duel) || !closing(e) ||
                v.powerup_at(e.tile)) continue;
            const int32_t d = e.tile.chebyshev_dist(home.raid);
            if (d <= kPackRadar) closers.emplace_back(d, &e);
        }
        std::stable_sort(closers.begin(), closers.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        bool pack_loot = false;
        for (const auto& lead : closers) {
            size_t members_near = 0;
            const AntView* pick = lead.second;
            for (const auto& r : closers) {
                if (r.second->tile.chebyshev_dist(lead.second->tile) > kPackSpread) continue;
                ++members_near;
                if (r.second->type == Type::Thief && pick->type != Type::Thief) pick = r.second;
                pack_loot = pack_loot || r.second->type == Type::Thief || r.second->holding || r.second->carried_points;
            }
            if (members_near < 2) {
                pack_loot = false;
                continue;
            }
            thief = pick;
            incoming = pack = true;
            bank_threat = duel || (pack_loot && v.score() > 0);
            break;
        }
    }
    // Guards whose Thief is gone go back to food.
    for (auto& [id, m] : members) {
        if (m.action != Action::Guard) continue;
        if (thief && v.tick() < m.retry) continue;
        m.action = Action::Harvest;
        m.retry = 0;
    }
    if (!thief || v.tick() < guard_after) return false;
    const bool loot = thief->holding || thief->carried_points;
    bool gate_closed = true;
    for (const auto t : east_tiles(home)) {
        const auto k = classify_tile(v.grid(), t);
        gate_closed = gate_closed && k != EastTile::Open && k != EastTile::Bare;
    }
    // Workers leave their food only for a real threat to the bank: a Thief coming in (or loot) through an open gate.
    // A pack of fighters alone gets our Combat Ants.
    const bool workers_ok = incoming && (loot || !gate_closed) && (!pack || bank_threat);
    const auto reach = static_cast<int32_t>(params.thief_guard_reach);
    const auto free_ant = [&](const AntView& a) {
        const auto& m = members[a.id];
        if (!a.takes_orders() || a.holding || a.carried_points || pilot(a.id) || a.id == reset_ant || m.recovering ||
            m.action == Action::Heal || m.playbook || (repairing && m.role == Role::Fire) || v.has_pending_path(a.id)) return false;
        const auto owner = assignment(a.id);
        return owner != Role::Vault && owner != Role::Expedition && owner != Role::Ferry && owner != Role::Link;
    };
    std::vector<std::pair<int32_t, const AntView*>> fighters, workers;
    for (const auto& a : v.mine()) {
        const int32_t d = a.tile.chebyshev_dist(thief->tile);
        if (d > reach || !free_ant(a)) continue;
        if (a.type == Type::Combat) {
            if (a.hp >= 4) fighters.emplace_back(d, &a);
        } else if (a.type == Type::Worker && a.hp >= 3 &&
                   (members[a.id].action == Action::Harvest || members[a.id].action == Action::Guard)) {
            // Only plain Workers: a kited Bomber, Fire Ant, Swimmer or Thief keeps its specialist job.
            workers.emplace_back(d, &a);
        }
    }
    const auto near = [](const auto& x, const auto& y) { return x.first < y.first; };
    std::stable_sort(fighters.begin(), fighters.end(), near);
    std::stable_sort(workers.begin(), workers.end(), near);
    std::vector<const AntView*> squad;
    for (const auto& f : fighters)
        if (squad.size() < profile.max_ants_per_command) squad.push_back(f.second);
    // Combat Ants that cannot intercept quickly get help from the nearest empty Workers.
    const bool quick = !fighters.empty() && fighters.front().first <= 4;
    size_t pulled = 0;
    if (!quick && workers_ok) {
        for (const auto& w : workers) {
            if (pulled >= params.thief_guard_workers || squad.size() >= profile.max_ants_per_command) break;
            squad.push_back(w.second);
            ++pulled;
        }
    }
    if (squad.empty()) return false;
    // Workers never walk into an escort that outweighs them.
    int32_t ours = 0;
    for (const auto* a : squad) ours += power(*a);
    if (ours + ally_strength(v, thief->tile, 2) < enemy_strength(v, thief->tile, 2)) return false;
    // Every guard already striking this Thief keeps its order.
    if (std::all_of(squad.begin(), squad.end(), [&](const AntView* a) {
        return a->state == sim::UnitState::Attacking && a->tile.chebyshev_dist(thief->tile) <= 1;
    })) return false;
    std::vector<uint32_t> ids;
    for (const auto* a : squad) ids.push_back(a->id);
    Orders order;
    if (on_mound(v.grid(), thief->tile)) {
        // A mound cannot be attacked. Wait one tile east of the open exit: standing on the exit itself would shut
        // the hole and pin the Thief, and its loot, on the mound for good.
        if (thief->tile != home.raid) return false;
        for (const auto t : east_tiles(home)) {
            const auto k = classify_tile(v.grid(), t);
            if (k != EastTile::Open && k != EastTile::Bare) continue;
            Tile post{t.x + 1, t.y};
            const auto kp = classify_tile(v.grid(), post);
            if (kp != EastTile::Open && kp != EastTile::Bare) post = t;
            if (std::all_of(squad.begin(), squad.end(), [&](const AntView* a) { return a->tile.chebyshev_dist(post) <= 1; })) return false;
            order.move(ids, post, Priority::Urgent);
            break;
        }
        if (order.intents().empty()) return false;
    } else {
        order.attack(ids, thief->tile, Priority::Urgent, true);
    }
    if (!issue(v, out, order.intents().front())) return false;
    for (const auto* a : squad) {
        auto& m = members[a->id];
        // The harvest leaves a guard alone until the Thief is gone or the chase runs out.
        if (a->type != Type::Combat && m.action == Action::Harvest) {
            m.action = Action::Guard;
            m.retry = v.tick() + 200;
        }
    }
    guard_after = v.tick() + 40;
    ++(pack ? stats.raid_pack_guards : stats.thief_guards);
    stats.thief_guard_workers += pulled;
    return true;
}

// Phase 22: count every enemy team's living Fire Ants at each look; a drop is a lost Fire Ant.
// Phase 22.1: with Fog of War an ant that leaves our sight is gone from v.others() as surely as a dead one, so a
// drop proves nothing and nothing latches (torch_opening also stays shut under fog: zero seen is not zero alive).
void CommanderBot::State::watch_torches(const BotView& v) {
    std::array<uint8_t, sim::MAX_PLAYERS> now{};
    for (const auto& e : v.others()) {
        if (e.team >= sim::MAX_PLAYERS || e.team == v.ally() || e.team == v.seat() || !e.hp || e.type != Type::Fire) continue;
        if (now[e.team] < 255) ++now[e.team];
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

// Phase 22: Phase 21 duels took a Bomber hat only within 10 tiles of the hill and only with an idle Worker,
// which on TREASURE meant no Bomber at all. A Worker already near a hat during its work takes it now.
bool CommanderBot::State::grab_bomber(const BotView& v, Orders& out) {
    if (!params.bomb_duel_near || v.ally() < sim::MAX_PLAYERS || !bomber_free(v) || v.tick() < params.bomb_duel_after ||
        pickup_after[Type::Bomber] > v.tick()) return false;
    if (std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Bomber; })) return false;
    const auto& home = v.map()->hill(v.seat());
    // Enemy pressure: a hostile bomb on the map, or an enemy Thief or Fire Ant alive.
    const bool pressure = thefts || std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) {
        return b.owner != v.seat() && b.owner != v.ally();
    }) || std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.team != v.ally() && e.hp && (e.type == Type::Thief || e.type == Type::Fire);
    });
    const auto near = static_cast<int32_t>(params.bomb_duel_near) * (pressure ? 2 : 1);
    const auto far = static_cast<int32_t>(params.bomb_duel_far);
    const AntView* worker = nullptr;
    const PowerUpView* hat = nullptr;
    int32_t best = near + 1;
    for (const auto& p : v.powerups()) {
        if (p.kind != Type::Bomber || p.standing_ant || p.standing_team != 255 || p.tile.chebyshev_dist(home.entrance) > far)
            continue;
        // Phase 22.1: an enemy Combat Ant camping the hat farms the 4-HP Worker we send. Skip it unless our own
        // fighters (and the ally's) beside the hat match the campers.
        const bool camper = std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
            return e.team != v.ally() && e.hp && e.type == Type::Combat && e.tile.chebyshev_dist(p.tile) <= 2;
        });
        if (camper) {
            int32_t guard = ally_strength(v, p.tile, 2);
            for (const auto& a : v.mine())
                if (a.hp && a.type == Type::Combat && a.tile.chebyshev_dist(p.tile) <= 2) guard += power(a);
            if (enemy_strength(v, p.tile, 2) > guard) {
                ++stats.camped_hats_skipped;
                continue;
            }
        }
        for (const auto& a : v.mine()) {
            const auto& m = members[a.id];
            if (a.type != Type::Worker || !a.takes_orders() || a.holding || a.carried_points || a.hp < 4 ||
                v.has_pending_path(a.id) || (!a.idle() && a.state != sim::UnitState::Walking) ||
                assignment(a.id) != Role::Economy || m.role != Role::Economy || m.action != Action::Harvest ||
                m.recovering || v.tick() < m.retry ||
                v.map()->ant_component(v.seat(), a.tile) != v.map()->ant_component(v.seat(), p.tile)) continue;
            const int32_t d = a.tile.chebyshev_dist(p.tile);
            if (d >= best) continue;
            best = d;
            worker = &a;
            hat = &p;
        }
    }
    if (!worker) return false;
    Orders order;
    order.pick_up(worker->id, hat->tile);
    if (!issue(v, out, order.intents().front())) {
        if (v.tick() >= next_focus) pickup_after[Type::Bomber] = v.tick() + params.cadence;
        return false;
    }
    pickup_after[Type::Bomber] = v.tick() + profile.reaction_delay + static_cast<uint64_t>(best) * 5 + 20;
    ++stats.bomber_hats;
    ++stats.duel_bomber_grabs;
    return true;
}

// ---- Phase 23 (#699): offensive enemy-base mines ----
//
// Every enemy trip leaves and comes back through its hill's queue row (HillInfo::starts), and an enemy's walk does
// not route round our bomb. So once our own perimeter is laid and no melee wants a fight bomb, a healthy Bomber
// mines the tiles just outside an enemy hill's queue row that its walks to its piles cross most (the piles it works
// count three times), and second the tiles beside a pile it works. Never at a hill an enemy Combat Ant guards
// (base_bomb_guard), never on our own lanes or beside our or the ally's ants (0 self-bomb hits), never where our
// Thief raids, at most base_bomb_count of our mines at one door. A walking Bomber an enemy Combat Ant closes on
// gives the mine up and comes home (base_abort).

CommanderBot::State::Tile CommanderBot::State::base_site(const BotView& v, const AntView& a, uint8_t& enemy) const {
    enemy = sim::MAX_PLAYERS;
    Tile best{-1, -1};
    int64_t top = 0;
    const auto& map = *v.map();
    const auto& grid = v.grid();
    const auto fighter_near = [&](Tile t) { return base_threat(v, t); };
    const auto friend_near = [&](Tile t) {
        const auto close = [&](const AntView& o) { return o.id != a.id && o.hp && o.tile.chebyshev_dist(t) <= 1; };
        return std::any_of(v.mine().begin(), v.mine().end(), close) ||
            std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) { return o.team == v.ally() && close(o); });
    };
    for (uint8_t e = 0; e < sim::MAX_PLAYERS; ++e) {
        if (e == v.seat() || e == v.ally() || !v.rows()[e].present || v.rows()[e].dropped) continue;
        const auto& their = map.hill(e);
        if (!their.present || their.starts.empty()) continue;
        // Phase 23.1: under fog a shrouded doorway may hide its guards; the Bomber never walks there blind.
        if (v.fog_of_war() && !v.is_tile_visible(their.entrance)) continue;
        if (a.tile.chebyshev_dist(their.entrance) > static_cast<int32_t>(params.base_bomb_reach) || fighter_near(their.entrance)) continue;
        // Our Thief raids this hill: a mine at its door could throw it back onto our own bomb.
        if (std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
            return o.type == Type::Thief && o.tile.chebyshev_dist(their.entrance) <= 12;
        })) continue;
        const auto door = [&](Tile t) {
            int32_t d = 1000;
            for (const Tile s : their.starts) d = std::min(d, s.chebyshev_dist(t));
            return d;
        };
        const auto live = std::count_if(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) {
            return b.owner == v.seat() && door(b.tile) <= 4;
        });
        if (static_cast<uint32_t>(live) >= params.base_bomb_count) continue;
        Routes theirs(v, e);
        const auto field = theirs.search(their.starts, false);
        struct Trip { int64_t cost{}; Tile end{-1, -1}; bool worked{}; };
        std::vector<Trip> trips;
        for (const auto& p : v.piles()) {
            const auto* info = map.pile(p.index);
            if (!info || !p.remaining || !info->approach[e].reachable()) continue;
            Trip trip;
            trip.cost = theirs.beside(field, info->approach[e].click, &trip.end);
            if (trip.cost >= theirs.penalty || trip.end.x < 0) continue;
            // Phase 23.1: a carrier counts for the pile it walks from (within 6 tiles), not for every pile on the map.
            trip.worked = commander_pile_worked(v, e, p.anchor);
            trips.push_back(trip);
        }
        std::stable_sort(trips.begin(), trips.end(), [](const Trip& x, const Trip& y) { return x.cost < y.cost; });
        std::vector<int64_t> traffic(theirs.mask.size(), 0);
        std::vector<uint8_t> choke(theirs.mask.size(), 0);
        for (size_t i = 0; i < trips.size(); ++i) {
            if (i >= 3 && !trips[i].worked) continue;
            const int64_t weight = trips[i].worked ? 3 : 1;
            for (Tile t = trips[i].end; t.x >= 0; t = field.parent[theirs.index(t)]) {
                traffic[theirs.index(t)] += weight;
                if (trips[i].worked && t.chebyshev_dist(trips[i].end) <= 2) choke[theirs.index(t)] = 1;
            }
        }
        for (size_t i = 0; i < traffic.size(); ++i) {
            if (!traffic[i]) continue;
            const Tile t{static_cast<int32_t>(i % theirs.width), static_cast<int32_t>(i / theirs.width)};
            const int32_t d = door(t);
            const bool at_door = d >= 1 && d <= 3;
            if ((!at_door && !choke[i]) || on_mound(grid, t) || !bomb_ground(grid, t) || grid.has_bomb_at(t) || grid.has_fire_at(t) ||
                grid.has_powerup_at(t) || occupied(v, t) || on_lane(t) || t.chebyshev_dist(their.raid) <= 2 || friend_near(t) ||
                fighter_near(t)) continue;
            if (std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) { return b.tile.chebyshev_dist(t) <= 1; })) continue;
            // The doorway first (every trip of that hill passes it), a busy pile's choke second.
            const int64_t score = traffic[i] * (at_door ? 100 : 60) - (at_door ? 20 * d : 0) - a.tile.chebyshev_dist(t);
            if (score <= top) continue;
            top = score;
            best = t;
            enemy = e;
        }
    }
    return best;
}

bool commander_pile_worked(const BotView& v, uint8_t team, Tile anchor) {
    return std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) {
        return o.team == team && o.hp && o.tile.chebyshev_dist(anchor) <= (o.holding || o.carried_points ? 6 : 3);
    });
}

bool commander_base_threat(const BotView& v, Tile t, int32_t guard) {
    int32_t crowd = 0;
    for (const auto& o : v.others()) {
        if (o.team == v.ally() || !o.hp || o.tile.chebyshev_dist(t) > guard) continue;
        if (o.type == sim::AntType::Combat || o.type == sim::AntType::Fire) return true;
        if (o.state != sim::UnitState::EnteringBase && !o.holding && !o.carried_points && ++crowd >= 3) return true;
    }
    return false;
}

// Phase 23.1: a threat to a base-mine walk at `t` (commander_base_threat within base_bomb_guard).
bool CommanderBot::State::base_threat(const BotView& v, Tile t) const {
    return commander_base_threat(v, t, static_cast<int32_t>(params.base_bomb_guard));
}

bool CommanderBot::State::base_abort(const BotView& v, Orders& out) {
    if (base_target.x < 0) return false;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (a.type != Type::Bomber || m.action != Action::Plant || m.site != base_target) continue;
        if (!a.takes_orders()) return false;
        // Phase 23.1: only a threat at the Bomber itself sends it home. A far site that became guarded stops it where
        // it stands, and HarvestTask puts it on the nearest food (no empty-handed walk back across the map).
        const bool here = base_threat(v, a.tile);
        if (!here && !base_threat(v, base_target)) return false;
        Orders back;
        if (here) back.move({a.id}, queue_of(v), Priority::Urgent);
        else back.stop({a.id}, Priority::Urgent);
        if (!issue(v, out, back.intents().front())) return false;
        m.action = here ? Action::Return : Action::Harvest;
        m.retry = here ? v.tick() + profile.reaction_delay + 60 : 0;
        base_target = Tile{-1, -1};
        base_hold_until = v.tick() + 600;
        if (here) ++stats.base_bomb_aborts;
        else ++stats.base_bomb_redirects;
        return true;
    }
    base_target = Tile{-1, -1};   // no Bomber walks there any more
    return false;
}

// ---- Phase 23 (#699): zero-idle Combat Ants ----
//
// A Combat Ant carries food as fast as a Worker, and the engine's own reflex (auto-engage, combat_system.cpp) makes a
// walking Combat Ant strike any enemy within 2 tiles and then resume its harvest order. Phase 22.1's squad kept every
// Combat Ant off food while the map was contested (that is: while any enemy carried food), so they spent about 55% of
// a match empty-handed with no enemy within 3 tiles. With combat_harvest a squad Combat Ant harvests (contested food
// first, HarvestTask's own order) whenever no enemy is within combat_leash of it; the leash pulls it off for an enemy
// that close and lets it go back to food as soon as the fight moves off.

bool CommanderBot::State::leash_on(const BotView& v) const {
    // 1: 2v2 only (team runs: even; TREASURE duels against Standard lost the Combat Ants' kills, see docs). 2: duels too.
    const bool seat_ok = params.combat_harvest >= 2 || (params.combat_harvest == 1 && v.ally() < sim::MAX_PLAYERS);
    return seat_ok && v.game_mode() != sim::GameMode::Kills187 && !sealed && !connected && !long_haul &&
        !v.piles().empty();
}

bool CommanderBot::State::leashed(const BotView& v, const AntView& a) const {
    const auto leash = static_cast<int32_t>(params.combat_leash);
    return std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        // Phase 23.1: an enemy on a power-up hat cannot be hurt; it never holds a Combat Ant off food.
        return e.team != v.ally() && e.hp && e.state != sim::UnitState::EnteringBase && !on_mound(v.grid(), e.tile) &&
            !v.powerup_at(e.tile) && e.tile.chebyshev_dist(a.tile) <= leash;
    });
}

bool CommanderBot::State::squad_free(const BotView& v, const AntView& a) const {
    // The hill's own defense keeps its squad: a short Defend window (an enemy about to reach our raid tile).
    if (a.type != Type::Combat || !leash_on(v) || v.tick() < defend_until) return false;
    const auto it = members.find(a.id);
    if (it != members.end() && (it->second.recovering || it->second.action == Action::Heal)) return false;
    return !leashed(v, a);
}

bool CommanderBot::State::food_fighter(const BotView& v, const AntView& a) const {
    if (a.type != Type::Combat || !leash_on(v) || a.holding || a.carried_points || !a.hp) return false;
    const auto it = members.find(a.id);
    if (it == members.end() || it->second.action != Action::Harvest || it->second.recovering) return false;
    if (it->second.role == Role::Assault) return squad_free(v, a);
    return it->second.role == Role::Economy && assignment(a.id) == Role::Economy && !leashed(v, a);
}

// The pile where enemy ants harvest now (within 5 tiles of its anchor), so a Combat Ant on it scores and brawls at
// once: the most enemy ants (a carrier counts twice) per trip, never into more enemy Combat Ants than ours there.
int32_t CommanderBot::State::contest_pile(const BotView& v, const AntView& a) const {
    if (!food_fighter(v, a)) return -1;
    const auto& map = *v.map();
    const auto radius = static_cast<int32_t>(params.combat_contest_radius);
    int32_t best = -1;
    int64_t top = 0;
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info || !p.remaining || !info->approach[v.seat()].reachable()) continue;
        const auto limit = limits.find(p.index);
        if (limit != limits.end() && !limit->second) continue;   // conceded to an army, or left to the ally
        const int64_t trip = MapInfo::trip_ticks_for_cost(info->approach[v.seat()].cost);
        if (trip < 0 || trip + 200 > static_cast<int64_t>(v.ticks_left())) continue;
        int64_t prey = 0, guards = 0, ours = 1;
        for (const auto& e : v.others()) {
            if (!e.hp || e.tile.chebyshev_dist(p.anchor) > radius) continue;
            if (e.team == v.ally()) {
                if (e.type == Type::Combat) ++ours;
            } else if (e.type == Type::Combat) ++guards;
            else prey += e.holding || e.carried_points ? 2 : 1;
        }
        if (!prey) continue;
        for (const auto& o : v.mine())
            if (o.id != a.id && o.type == Type::Combat && o.tile.chebyshev_dist(p.anchor) <= radius) ++ours;
        if (guards > ours) continue;
        const int64_t score = 1000 * prey - trip - 10 * a.tile.chebyshev_dist(p.anchor);
        if (best >= 0 && score <= top) continue;
        best = static_cast<int32_t>(p.index);
        top = score;
    }
    return best;
}

bool CommanderBot::State::contest_held(const BotView& v, uint32_t ant) const {
    const auto it = contest_skip.find(ant);
    return it != contest_skip.end() && v.tick() < it->second;
}

// Phase 23: a free Combat Ant is sent to the contested pile; with none, HarvestTask takes it like a Worker. One already
// looping on a quiet pile is sent over too (at most every 200 ticks): the engine's harvest loop never makes it idle.
bool CommanderBot::State::contest_harvest(const BotView& v, Orders& out) {
    if (!leash_on(v)) return false;
    for (auto it = forage.begin(); it != forage.end();)
        it = std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) { return a.id == it->first; }) ? forage.erase(it) : std::next(it);
    for (auto it = contest_skip.begin(); it != contest_skip.end();)
        it = v.tick() >= it->second ? contest_skip.erase(it) : std::next(it);
    for (const auto& a : v.mine()) {
        if (v.has_pending_path(a.id) || !a.takes_orders()) continue;
        const bool idle = a.idle();
        if (!idle && a.state != sim::UnitState::Walking) continue;
        auto& m = members[a.id];
        if (v.tick() < m.retry || contest_held(v, a.id)) continue;
        const auto pile = contest_pile(v, a);
        if (pile < 0) continue;
        const auto index = static_cast<uint32_t>(pile);
        const auto* info = v.map()->pile(index);
        if (!info) continue;
        if (!idle) {
            const auto peel = peeled.find(a.id);
            if (peel != peeled.end() && v.tick() < peel->second) continue;      // walking at its prey
            const auto known = forage.find(a.id);
            uint32_t assigned{};
            if (known != forage.end() && (known->second.first == index || v.tick() < known->second.second)) continue;
            if (harvest.assigned_pile(a.id, assigned) && assigned == index) continue;
        }
        // Phase 23.1: a shrunk pile, a fire wall or a bomb may have moved the tick-0 click (a footprint cell no longer
        // food, or a cell behind a blocker): ask the map as it is now.
        Tile click = info->approach[v.seat()].click;
        const auto live = std::find_if(v.piles().begin(), v.piles().end(), [&](const PileView& p) { return p.index == index; });
        if (live != v.piles().end() && (live->remaining < info->units || !v.fire_walls().empty() || !v.bombs().empty())) {
            const auto now = v.map()->approach_now(v.grid(), v.seat(), index, v.walk_context());
            click = now.reachable() ? now.click : Tile{-1, -1};
        }
        Orders work;
        if (click.x >= 0 && !v.grid().has_powerup_at(click)) work.move({a.id}, click);
        if (work.intents().empty() || !issue(v, out, work.intents().front())) {
            // No click this look: HarvestTask takes the ant at once (economy() stops holding it for us).
            contest_skip[a.id] = v.tick() + 40;
            continue;
        }
        contest_skip.erase(a.id);
        m.retry = v.tick() + 40;
        forage[a.id] = {index, v.tick() + 200};
        ++stats.combat_harvests;
        return true;
    }
    return false;
}

}  // namespace ants::ai
