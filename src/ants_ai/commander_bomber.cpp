// Phase 21 (#689): the veteran Bomber meta, and Phase 22's duel Bomber hat (bomb_duel_near).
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
//   - bomb_duel_near: in a duel an empty Worker already within bomb_duel_near of a Bomber hat (twice that under
//     enemy bomb, Thief or Fire pressure) takes it, up to bomb_duel_far from our hill, after bomb_duel_after.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/contact_eta.hpp"
#include "commander_paths.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_util::occupied;
using commander_util::power;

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

// Phase 21: our harvesting Bomber defuses, bombs a fight or mines the perimeter, in that order.
bool CommanderBot::State::bomber_meta(const BotView& v, GatedOrders& out) {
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
    const auto send = [&](Tile t, Priority priority, bool fast_retry = false) {
        if (m.action == Action::Plant && m.site == t && a.state == sim::UnitState::Walking) {
            busy = true;
            return false;
        }
        if (walks.special(a, t) != EngineWalks::Walk::Clear) return false;
        Orders order;
        order.special(a.id, t, priority);
        if (!issue(v, out, order.intents().front())) return false;
        if (last_issue_detoured) {
            m.action = Action::Harvest;
            m.retry = v.tick() + 15;
            return true;
        }
        m.action = Action::Plant;
        m.site = t;
        m.retry = (params.smart_clicks && fast_retry) ? v.tick() + profile.reaction_delay + 12 : v.tick() + profile.reaction_delay + 60;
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
        std::vector<std::pair<int32_t, Tile>> hostile_mines;
        for (const auto& b : v.bombs()) {
            if (b.owner == v.seat() || b.owner == v.ally() || occupied(v, b.tile)) continue;
            const bool near_home = b.tile.chebyshev_dist(home.entrance) <= radius ||
                (ally_hill && b.tile.chebyshev_dist(ally_hill->entrance) <= radius);
            if (!near_home && !on_lane(b.tile)) continue;
            hostile_mines.emplace_back(a.tile.chebyshev_dist(b.tile), b.tile);
        }
        std::stable_sort(hostile_mines.begin(), hostile_mines.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        for (const auto& [d, t] : hostile_mines) {
            (void)d;
            if (cast_threatened(v, a, t)) continue;
            if (send(t, Priority::Normal, true)) {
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

// Phase 22: Phase 21 duels took a Bomber hat only within 10 tiles of the hill and only with an idle Worker,
// which on TREASURE meant no Bomber at all. A Worker already near a hat during its work takes it now.
bool CommanderBot::State::grab_bomber(const BotView& v, GatedOrders& out) {
    if (!params.bomb_duel_near || v.ally() < sim::MAX_PLAYERS || !bomber_free(v) || v.tick() < params.bomb_duel_after ||
        pickup_after[Type::Bomber] > v.tick()) return false;
    if (std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Bomber; })) return false;
    const auto& home = v.map()->hill(v.seat());
    // Enemy pressure: a hostile bomb on the map, or an enemy Thief or Fire Ant alive.
    const bool pressure = thefts || std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) {
        return b.owner != v.seat() && b.owner != v.ally();
    }) || any_enemy(v, [](const AntView& e) { return e.type == Type::Thief || e.type == Type::Fire; });
    const auto near = static_cast<int32_t>(params.bomb_duel_near) * (pressure ? 2 : 1);
    const auto far = static_cast<int32_t>(params.bomb_duel_far);
    const AntView* worker = nullptr;
    const PowerUpView* hat = nullptr;
    int32_t best = near + 1;
    for (const auto& p : v.powerups()) {
        if (p.kind != Type::Bomber || p.standing_ant || p.standing_team != 255 || p.tile.chebyshev_dist(home.entrance) > far)
            continue;
        // Phase 22.1 / 26.3: skip hats camped by an enemy fighter (or outnumbered/shoreline trap via hat_camped).
        const bool camper = enemy_near(v, p.tile, 2, kFighters);
        if (camper) {
            int32_t guard = ally_strength(v, p.tile, 2);
            for (const auto& a : v.mine())
                if (a.hp && a.type == Type::Combat && a.tile.chebyshev_dist(p.tile) <= 2) guard += power(a);
            if (enemy_strength(v, p.tile, 2) > guard) {
                ++stats.camped_hats_skipped;
                continue;
            }
        } else if (hat_camped(v, p.tile)) {
            ++stats.camped_hats_skipped;
            continue;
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

}  // namespace ants::ai
