// Team support: the joint opening, help for an ally, supply drops and utility hats.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/hazard_safety.hpp"

namespace ants::ai {

// Minimize the longer of the two approaches so neither squad opens alone.
bool CommanderBot::State::joint_opening(const BotView& v, GatedOrders& out) {
    std::vector<uint32_t> pack;
    for (const auto& a : v.mine()) {
        if (a.takes_orders() && !a.holding && !a.carried_points && !v.has_pending_path(a.id) &&
            members[a.id].action != Action::Heal && pack.size() < profile.max_ants_per_command)
            pack.push_back(a.id);
    }
    if (pack.size() < 2) return false;
    const AntView* victim = nullptr;
    int best = 10000;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!threat_ok(v, e, kSkipHats | kSkipMound)) continue;
        if (v.has_grid() && v.grid().in_bounds(e.tile) && v.grid().has_fire_at(e.tile)) continue;
        int own = 10000, ally = 10000;
        for (const auto& a : v.mine()) own = std::min(own, a.tile.chebyshev_dist(e.tile));
        for (const auto& a : v.others())
            if (a.team == v.ally()) ally = std::min(ally, a.tile.chebyshev_dist(e.tile));
        const int cost = std::max(own, ally) + 3 * e.hp;
        if (cost < best || (cost == best && victim && e.id < victim->id)) {
            best = cost;
            victim = &e;
        }
    }
    if (!victim) return false;
    Orders opening;
    opening.attack(pack, victim->tile, Priority::Urgent, true);
    return issue(v, out, opening.intents().front());
}

// Aid is local. Never pull a carrier, a patient or a pilot out of its trip.
bool CommanderBot::State::assist(const BotView& v, GatedOrders& out) {
    const auto& hill = v.map()->hill(v.ally());
    const auto ready = [&](const AntView& a) {
        return a.takes_orders() && !a.holding && !a.carried_points && !pilot(a.id) &&
               !(repairing && members[a.id].role == Role::Fire) && !members[a.id].recovering &&
               members[a.id].action == Action::Harvest && !v.has_pending_path(a.id);
    };
    // While a crossing needs crews, leave field fights to the local support task.
    // Keep a wider response radius for fighters at the allied doorway.
    const auto siege = [&](const AntView& enemy) {
        return hill.present && enemy.type == Type::Combat && enemy.tile.chebyshev_dist(hill.entrance) <= 5;
    };
    // Phase 20: a Worker helps from team_assist_reach tiles at most, so the harvest keeps going.
    const bool coordinated = team_on(v);
    const auto reach = [&](const AntView& a, int base, bool is_raid) {
        return coordinated && a.type == Type::Worker && !is_raid ? std::min(base, static_cast<int>(params.team_assist_reach)) : base;
    };
    const AntView* victim = nullptr;
    int best = 100000;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!threat_ok(v, e, kSkipHats)) continue;
        const bool raid_threat = hill.present && e.type == Type::Thief && e.tile.chebyshev_dist(hill.raid) <= 10;
        if (raid_threat && e.tile.chebyshev_dist(hill.raid) > 3) {
            for (const auto& a : v.mine()) {
                if (a.type != Type::Fire || !ready(a) || a.tile.chebyshev_dist(hill.raid) > 6) continue;
                for (const auto t : east_tiles(hill)) {
                    if (bomb_ground(v.grid(), t) && cast(v, out, a, members[a.id], t, Action::Ignite)) return true;
                }
            }
        }
        if (v.tick() < assist_after) continue;
        const bool defending = siege(e);
        if ((sealed || connected) && !raid_threat && !defending) continue;
        const bool melee = std::any_of(v.others().begin(), v.others().end(), [&](const AntView& ally) {
            if (ally.team != v.ally() || !ally.hp || ally.tile.chebyshev_dist(e.tile) > 3) return false;
            if (ally.tile.chebyshev_dist(e.tile) <= 1 || ally.state == sim::UnitState::Attacking ||
                ally.state == sim::UnitState::Flinch) return true;
            int balance = 0;
            for (const auto& other : v.others())
                if (other.tile.chebyshev_dist(ally.tile) <= 3) balance += other.team == v.ally() ? 1 : -1;
            return balance < 0;
        });
        if (!melee && !raid_threat && !defending) continue;
        for (const auto& a : v.mine()) {
            if (!ready(a)) continue;
            if (fire_tile_blocked(v, a, e.tile) || !approach_safe(v, a, e)) continue;
            const int d = a.tile.chebyshev_dist(e.tile);
            if (d > reach(a, defending ? 14 : 10, raid_threat)) continue;
            const int cost = d + 2 * e.hp - (raid_threat ? 40 : 0);
            if (cost < best) {
                best = cost;
                victim = &e;
            }
        }
    }
    if (!victim) return false;
    const int radius = siege(*victim) ? 14 : 10;
    const bool thief_raid = hill.present && victim->type == Type::Thief && victim->tile.chebyshev_dist(hill.raid) <= 10;
    std::vector<uint32_t> responders;
    for (const auto& a : v.mine()) {
        if (ready(a) && !fire_tile_blocked(v, a, victim->tile) && approach_safe(v, a, *victim) &&
            a.tile.chebyshev_dist(victim->tile) <= reach(a, radius, thief_raid) &&
            responders.size() < profile.max_ants_per_command) responders.push_back(a.id);
    }
    if (responders.empty()) return false;
    Orders order;
    if (victim->type == Type::Thief && hill.present && victim->tile == hill.raid) {
        // A mound cannot be attacked. Cover the exits until the thief emerges.
        for (const auto t : east_tiles(hill)) {
            if (!bomb_ground(v.grid(), t)) continue;
            order.move(responders, t, Priority::Urgent);
            break;
        }
        if (order.intents().empty()) return false;
    } else {
        order.attack(responders, victim->tile, Priority::Urgent, true);
    }
    if (!issue(v, out, order.intents().front())) return false;
    // A colony with a combat pair can follow up before workers would return.
    assist_after = v.tick() + (can_escort ? 48 : 100);
    return true;
}

// A contested drop can be gone by the next idle look. Divert just the
// nearest empty worker, then let the normal raiding and food tasks resume.
bool CommanderBot::State::team_supplies(const BotView& v, GatedOrders& out) {
    if (minefield || v.piles().empty()) return false;
    if (!islands.channels().empty()) {
        // Win a swimming lane early, then keep the other workers on land.
        if (v.tick() < 120 && !pickup_after[Type::Swimmer]) {
            const AntView* worker = nullptr;
            Tile tile{};
            int distance = 1000;
            for (const auto& p : v.powerups()) {
                if (p.kind != Type::Swimmer || p.standing_ant || claims[{p.tile.x, p.tile.y}] > v.tick()) continue;
                // Split swimming lanes even before either scout reaches a hat.
                const int own = p.tile.chebyshev_dist(v.map()->hill(v.seat()).entrance);
                const int ally = p.tile.chebyshev_dist(v.map()->hill(v.ally()).entrance);
                if (ally < own || (ally == own && v.ally() < v.seat())) continue;
                for (const auto& a : v.mine()) {
                    const int d = a.tile.chebyshev_dist(p.tile);
                    if (a.type != Type::Worker || !a.idle() || a.holding || a.carried_points || d >= distance ||
                        members[a.id].action != Action::Harvest || v.has_pending_path(a.id)) continue;
                    worker = &a;
                    tile = p.tile;
                    distance = d;
                }
            }
            if (worker) {
                Orders swim;
                swim.pick_up(worker->id, tile);
                if (issue(v, out, swim.intents().front())) {
                    claims[{tile.x, tile.y}] = pickup_after[Type::Swimmer] = v.tick() + 300;
                    return true;
                }
            }
        }
        // Phase 22 (team_supply_flow): the fight reflexes go before the harvest click. Ending the look on any
        // harvest click starved drown, hunt_torch and the Bomber meta all match long on SMALL 2v2. Letting the whole
        // look run on instead (combat, pickup, island orders) cost SMALL a third of its wins.
        if (params.team_supply_flow && (drown(v, out, drown_fighters(v)) || hunt_torch(v, out) || bomber_meta(v, out))) return true;
        if (!deposit(v, out) && !utility(v, out)) economy(v, out);
        return !out.intents().empty();
    }
    if (deposit(v, out)) return true;
    if (v.tick() >= march_again) {
        const size_t workers_now = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
            return a.type == Type::Worker && a.hp > 0;
        }));
        const size_t combats_now = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
            return a.type == Type::Combat && a.hp > 0;
        }));
        const bool backing_off = std::any_of(enemy_base_backoff_until.begin(), enemy_base_backoff_until.end(),
                                             [&](uint64_t until) { return v.tick() < until; });
        for (const auto& f : v.flowers()) {
            const auto* hat = v.powerup_at(f.drop);
            if (!hat || hat->standing_ant ||
                (hat->kind != Type::Thief && hat->kind != Type::Fire && hat->kind != Type::Combat)) continue;
            if (params.colony_hygiene && hat->kind == Type::Combat) {
                const size_t cap = (backing_off || recent_losses.size() >= 2u) && v.tick() >= 2400u ? 1u : 2u;
                if (combats_now >= cap) continue;
                if (v.mine().size() >= 4u && workers_now <= 1u && combats_now >= 1u && defend_until <= v.tick()) continue;
            }
            const AntView* worker = nullptr;
            for (const auto& a : v.mine()) {
                if (a.type != Type::Worker || !a.takes_orders() || a.holding || a.carried_points ||
                    members[a.id].action != Action::Harvest) continue;
                if (!worker || a.tile.chebyshev_dist(f.drop) < worker->tile.chebyshev_dist(f.drop)) worker = &a;
            }
            if (!worker) continue;
            if (params.colony_hygiene && hat->kind == Type::Combat && worker->tile.chebyshev_dist(f.drop) > 24) continue;
            // Phase 20: an allied Worker nearer to the hat takes it.
            if (team_on(v) && ally_claims(v, f.drop, worker->tile.chebyshev_dist(f.drop))) {
                yield_hat(f.drop);
                continue;
            }
            Orders order;
            order.pick_up(worker->id, f.drop);
            if (issue(v, out, order.intents().front())) {
                march_again = v.tick() + 120;
                return true;
            }
        }
    }
    raiders.set_launching(true);
    tactics.wants[static_cast<size_t>(Type::Thief)] = 1;
    tactics.wants[static_cast<size_t>(Type::Fire)] = 1;
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = 0;
    return dispatch_task(raiders, v, out) || dispatch_task(tokens, v, out);
}

// Fill missing utility roles from free workers. Leave the normal harvest
// assignment intact until a pickup actually clears the click filters.
bool CommanderBot::State::utility(const BotView& v, GatedOrders& out) {
    const AntView* worker = nullptr;
    const PowerUpView* choice = nullptr;
    int best = 1000;
    int best_rank = 100000;
    const int radius = style == CommanderStyle::Powerup ? 10 : style == CommanderStyle::Eco ? 4 : 6;
    const bool unarmed = v.tick() > 1200 && std::all_of(v.mine().begin(), v.mine().end(),
        [](const AntView& a) { return a.type == Type::Worker; });
    for (const auto& p : v.powerups()) {
        if (p.standing_ant || pickup_after[p.kind] > v.tick()) continue;
        if (hat_camped(v, p.tile)) {
            ++stats.camped_hats_skipped;
            continue;
        }
        const bool fighter = p.kind == Type::Combat || p.kind == Type::Bomber;
        if (!fighter && p.kind != Type::Fire && !(water && p.kind == Type::Swimmer)) continue;
        const auto count = std::count_if(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return fighter ? a.type == Type::Combat || a.type == Type::Bomber : a.type == p.kind;
        });
        if (count >= (p.kind == Type::Swimmer ? 4 : fighter && contested ? 2 : 1)) continue;
        for (const auto& a : v.mine()) {
            if (a.type != Type::Worker || a.holding || a.carried_points || v.has_pending_path(a.id) ||
                members[a.id].action != Action::Harvest || assignment(a.id) != Role::Economy) continue;
            const int d = a.tile.chebyshev_dist(p.tile);
            if (params.peel_defense && v.tick() < home_invasion_until && d > 4 &&
                v.map()->hill(v.seat()).present && a.tile.chebyshev_dist(v.map()->hill(v.seat()).entrance) <= 14) continue;
            if (trapped_in_fire_cage(v, a) && EngineWalks(v).click(a, p.tile) == EngineWalks::Walk::None) continue;
            const bool passing = a.state == sim::UnitState::Walking && d <= 1;
            const bool preferred = (style == CommanderStyle::Raider && p.kind == Type::Combat) ||
                                   (style == CommanderStyle::Siege && p.kind == Type::Bomber);
            const int tie = static_cast<int>(mix64(preference ^ static_cast<uint64_t>(p.kind)) % 16);
            const int rank = (d - (preferred ? static_cast<int>(params.siege_bomber_pickup) : 0)) * 16 + tie;
            if ((!a.idle() && !passing) || d > (unarmed ? 30 : radius) || rank >= best_rank ||
                v.map()->ant_component(v.seat(), a.tile) != v.map()->ant_component(v.seat(), p.tile)) continue;
            // Phase 20: an allied Worker nearer to the hat takes it.
            if (team_on(v) && ally_claims(v, p.tile, d)) {
                yield_hat(p.tile);
                continue;
            }
            best_rank = rank;
            best = d;
            worker = &a;
            choice = &p;
        }
    }
    if (!choice) return false;
    Orders order;
    order.pick_up(worker->id, choice->tile);
    if (!issue(v, out, order.intents().front())) return false;
    pickup_after[choice->kind] = v.tick() + 20 + static_cast<uint64_t>(best) * 10;
    return true;
}

}  // namespace ants::ai
