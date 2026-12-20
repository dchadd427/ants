#include "commander_state.hpp"

#include <algorithm>

namespace ants::ai {
namespace {

bool clear_tile(const BotView& v, sim::TileCoord t, uint32_t self) {
    for (const auto& a : v.mine()) if (a.id != self && a.tile == t) return false;
    for (const auto& a : v.others()) if (a.tile == t) return false;
    return !v.dying_at(t);
}

}  // namespace

// Only a stationary, adjacent hopper may bypass route avoidance. Recompute
// the entire chain now, including clockwise rotation and neutral mines.
bool CommanderBot::State::safe_launch(const BotView& v, const AntView& a, Tile bomb) const {
    if (!a.idle() || !clear_tile(v, bomb, a.id) || v.has_pending_path(a.id) || a.tile.chebyshev_dist(bomb) != 1) return false;
    const auto route = flights.find(a.id);
    const bool gate = breach.ant() == a.id && breach.goal().kind == GoalKind::Hop;
    const bool bounce = sealed && minefield && a.holding && gates.component(a.tile) != gates.home();
    if (!gate && !bounce && ledger.owner(a.id) != crew.id() && ledger.owner(a.id) != miners.id() && route == flights.end()) return false;
    const auto& grid = v.grid();
    if (grid.get_cell(bomb).interactive_owner != v.seat() && !gate && !bounce) return false;
    constexpr int dx[]{0, 1, 1, 1, 0, -1, -1, -1};
    constexpr int dy[]{-1, -1, 0, 1, 1, 1, 0, -1};
    for (uint8_t dir = 0; dir < 8; ++dir) {
        if (a.tile.x + dx[dir] != bomb.x || a.tile.y + dy[dir] != bomb.y) continue;
        const auto hop = GateInfo::simulate(grid, bomb, dir);
        if (hop.end != HopEnd::Ground || hop.hp >= a.hp || grid.has_bomb_at(hop.land())) return false;
        for (auto t : hop.lands) if (!clear_tile(v, t, a.id)) return false;
        if (bounce) return gates.component(hop.land()) == gates.home();
        if (gate) return true;
        if (route != flights.end()) {
            const auto& f = route->second;
            return f.from == a.tile && f.bomb == bomb && f.land == hop.land() && (minefield || hop.bombs == 1);
        }
        return std::any_of(islands.flights().begin(), islands.flights().end(), [&](const Flight& f) {
            return f.from == a.tile && f.bomb == bomb && f.land == hop.land() && hop.bombs == 1;
        });
    }
    return false;
}

// Some starts put the crew across a minefield from its own hill.
// Regroup there before attempting the breach. Let the hill heal the pilot.
bool CommanderBot::State::regroup(const BotView& v, const AntView& a) {
    auto& m = members[a.id];
    if (m.retry > v.tick() || a.hp <= GateInfo::kBombHp) return false;
    const auto& map = *v.map();
    const auto here = map.ant_component(v.seat(), a.tile);
    if (here == map.hill_component(v.seat())) return false;
    m.retry = v.tick() + 200;
    auto choice = hop_choice(v);
    choice.near = map.hill(v.seat()).queue;
    const auto component = gates.component(a.tile);
    const auto hop = GateInfo::best_hop_between(gates, v.grid(), component, gates.home(), choice);
    if (!hop.bombs || hop.hp >= a.hp || !clear_tile(v, hop.land(), a.id)) return false;
    flights[a.id] = Flight{hop.from, hop.bomb, hop.land(), here, map.hill_component(v.seat())};
    return true;
}

// A worker with cargo needs a planter on this side. Keep its launch
// square reserved across the staging, plant and hop clicks.
bool CommanderBot::State::relay(const BotView& v, Orders& out, const AntView& carrier) {
    const auto& map = *v.map();
    const auto here = map.ant_component(v.seat(), carrier.tile);
    const auto home = map.hill_component(v.seat());
    auto move = [&](Tile t) {
        Orders order;
        order.move({carrier.id}, t);
        return issue(v, out, order.intents().front());
    };
    if (here == home) {
        flights.erase(carrier.id);
        return move(map.hill(v.seat()).entrance);
    }
    if (carrier.hp <= GateInfo::kBombHp) return false;
    const auto ready = [&](const AntView& b) {
        return b.type == Type::Bomber && !b.holding && map.ant_component(v.seat(), b.tile) == here &&
            assignment(b.id) == Role::Economy;
    };
    if (std::none_of(v.mine().begin(), v.mine().end(), ready)) return false;
    if (v.tick() < members[carrier.id].retry) return false;
    auto it = flights.find(carrier.id);
    if (it == flights.end()) {
        int cost = 100000;
        const Flight* best = nullptr;
        for (const auto& f : islands.flights()) {
            if (f.from_comp != here || f.to_comp != home || !bomb_ground(v.grid(), f.bomb) ||
                !clear_tile(v, f.from, carrier.id) || !clear_tile(v, f.land, carrier.id) ||
                v.powerup_at(f.from) || v.grid().has_bomb_at(f.from) || v.grid().has_bomb_at(f.land) ||
                v.grid().has_fire_at(f.land)) continue;
            const int d = carrier.tile.chebyshev_dist(f.from) + (f.diagonal() ? 8 : 0);
            if (d >= cost) continue;
            best = &f;
            cost = d;
        }
        if (best) it = flights.emplace(carrier.id, *best).first;
    }
    if (it == flights.end()) return false;
    const auto& f = it->second;
    if (carrier.tile != f.from) return move(f.from);
    if (v.grid().has_bomb_at(f.bomb)) {
        if (!move(f.bomb)) return false;
        members[carrier.id].retry = v.tick() + 50;
        return true;
    }
    for (const auto& a : v.mine()) {
        if (!ready(a) || !a.idle() || v.has_pending_path(a.id)) continue;
        Orders plant;
        plant.special(a.id, f.bomb);
        return issue(v, out, plant.intents().front());
    }
    return false;
}

// On landing, take the bite before a pickup can change the pilot's class.
// A surviving carrier may be one safe map-mine chain away from home.
bool CommanderBot::State::pocket(const BotView& v, Orders& out) {
    for (const auto& a : v.mine()) {
        if (!a.idle() || v.has_pending_path(a.id)) continue;
        if (gates.component(a.tile) == gates.home()) {
            if (a.holding && (ledger.owner(a.id) == breach.id() || a.hp <= GateInfo::kBombHp)) {
                Orders bank;
                bank.move({a.id}, v.map()->hill(v.seat()).entrance);
                if (issue(v, out, bank.intents().front())) return true;
            }
            continue;
        }
        // Leave converted specialists to finish opening the corridor.
        if (a.hp <= GateInfo::kBombHp || a.type == Type::Swimmer ||
            (a.id == breach.ant() && breach.goal().powerup && a.type != Type::Bomber)) continue;
        Orders order;
        if (a.holding) {
            const auto bounce = GateInfo::best_map_bomb_bounce(gates, v.grid(), a.tile, gates.home());
            if (bounce.bombs && bounce.hp < a.hp) order.move({a.id}, bounce.bomb);
            else {
                if (a.type == Type::Bomber && gates.component(a.tile) >= 0) {
                    auto choice = hop_choice(v);
                    choice.near = v.map()->hill(v.seat()).queue;
                    const auto back = GateInfo::best_hop_between(gates, v.grid(), gates.component(a.tile), gates.home(), choice);
                    if (back.bombs && back.hp < a.hp && clear_tile(v, back.bomb, a.id) && clear_tile(v, back.land(), a.id)) {
                        if (a.tile == back.from) order.special(a.id, back.bomb);
                        else order.move({a.id}, back.from);
                    }
                }
                // A dud or a previous crossing may have cleared a better take-off.
                for (int dy = -1; dy <= 1 && order.intents().empty(); ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const Tile t{a.tile.x + dx, a.tile.y + dy};
                        if (t == a.tile || !v.grid().in_bounds(t) || gates.component(t) < 0 || !clear_tile(v, t, a.id)) continue;
                        const auto via = GateInfo::best_map_bomb_bounce(gates, v.grid(), t, gates.home());
                        if (!via.bombs || via.hp >= a.hp) continue;
                        order.move({a.id}, t);
                        break;
                    }
                }
            }
        } else {
            for (const auto& p : v.piles()) {
                const auto* info = v.map()->pile(p.index);
                if (!info) continue;
                for (const auto t : info->cells) {
                    if (a.tile.chebyshev_dist(t) <= 1 && v.grid().food_object_at_cell(t) >= 0 && !v.powerup_at(t)) {
                        order.move({a.id}, t);
                        break;
                    }
                }
                if (!order.intents().empty()) break;
            }
        }
        if (!order.intents().empty() && issue(v, out, order.intents().front())) return true;
    }
    return false;
}

bool CommanderBot::State::serving(const BotView& v, int32_t side) const {
    const auto* island = side < 0 ? nullptr : islands.component(side);
    for (const auto& a : v.mine()) {
        uint32_t pile{};
        if (a.type != Type::Swimmer || !a.hp || (a.idle() && !a.holding && !v.has_pending_path(a.id)) ||
            !ferry.assigned_pile(a.id, pile)) continue;
        if (side < 0 || (island && std::find(island->piles.begin(), island->piles.end(), pile) != island->piles.end())) return true;
    }
    return false;
}

bool CommanderBot::State::vault_orders(const BotView& v, Orders& out) {
    if (minefield) {
        if (!v.fire_walls().empty() && dispatch_task(field_work, v, out)) return true;
        // A lost opening pilot can leave the gate waiting for a local
        // replacement that we cannot afford. Replan from surviving crews.
        if (!v.fire_walls().empty() && v.score() < 200 && v.mine().size() < opening_crew) {
            GateGoalTask::Params recovery;
            recovery.step_ticks = 500;
            recovery.retries = 6;
            recovery.goals_max = 18;
            breach.set_params(recovery);
        }
        if (dispatch_task(breach, v, out) || dispatch_task(ferry, v, out) || dispatch_task(tokens, v, out)) return true;
    }
    if (!minefield) {
        for (const auto& a : v.mine()) {
            if (!a.holding || !a.idle() || a.type == Type::Bomber || a.type == Type::Swimmer ||
                v.has_pending_path(a.id) || ledger.owner(a.id) == crew.id()) continue;
            if (relay(v, out, a)) return true;
        }
    }
    for (const auto& a : v.mine()) {
        if ((!a.idle() && a.state != sim::UnitState::Stunned) || v.has_pending_path(a.id)) continue;
        const auto role = assignment(a.id);
        if (role != Role::Economy && role != Role::Vault) continue;
        if (a.type == Type::Bomber && !a.holding && std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& b) {
            return b.type == Type::Worker && b.holding && b.hp > 2 && flights.count(b.id) &&
                v.map()->ant_component(v.seat(), b.tile) == v.map()->ant_component(v.seat(), a.tile);
        })) continue;
        if (a.type == Type::Bomber && ledger.owner(a.id) != breach.id() && ledger.owner(a.id) != field_work.id() &&
            (!minefield || flights.count(a.id) || regroup(v, a)) && vault(v, out, a)) return true;
        const auto side = v.map()->ant_component(v.seat(), a.tile);
        const bool outer = side >= 0 && side != v.map()->hill_component(v.seat());
        if (crossing.active() && side == v.map()->hill_component(v.seat()) && !islands.token_groups().empty()) continue;
        if (a.type != v.default_ant_type() || a.holding || ledger.rank(ledger.owner(a.id)) > 1) continue;
        const auto need = minefield && breach.goal().active() ? breach.goal().need : Type::Bomber;
        for (const auto& p : v.powerups()) {
            if (v.map()->ant_component(v.seat(), p.tile) != side) continue;
            const bool useful = p.kind == Type::Fire || p.kind == Type::Swimmer || p.kind == Type::Bomber;
            if ((outer ? !useful : p.kind != need) || p.standing_ant || pickup_after[p.kind] > v.tick()) continue;
            Orders order;
            order.pick_up(a.id, p.tile);
            if (!issue(v, out, order.intents().front())) continue;
            pickup_after[p.kind] = v.tick() + 100;
            return true;
        }
    }
    return false;
}

bool CommanderBot::State::vault(const BotView& v, Orders& out, const AntView& a) {
    const auto& map = *v.map();
    const auto home = map.hill_component(v.seat());
    const auto here = map.ant_component(v.seat(), a.tile);
    const auto* side = islands.component(here);
    if (!side) return false;
    auto move = [&](Tile t) {
        Orders order;
        order.move({a.id}, t);
        return issue(v, out, order.intents().front());
    };
    auto route = flights.find(a.id);
    if (route != flights.end() && route->second.from_comp != here) {
        flights.erase(route);
        route = flights.end();
    }

    if (minefield && route == flights.end()) return here == home && a.hp < 10 && move(map.hill(v.seat()).entrance);
    if (here == home && (a.holding || a.hp <= 5)) return move(map.hill(v.seat()).entrance);
    if (!a.holding && here != home && route == flights.end()) {
        for (const auto& p : v.piles()) {
            if (std::find(side->piles.begin(), side->piles.end(), p.index) != side->piles.end())
                return move(p.anchor);
        }
    }
    if (a.hp <= GateInfo::kBombHp) {
        flights.erase(a.id);
        return false;
    }
    const auto back = islands.flight_path(here, home);
    const bool retreat = a.holding || a.hp <= 5;
    // A loop serving another island cannot help this carrier.
    if (crossing.active() && a.holding && serving(v, here)) return false;
    if (retreat && back.empty()) {
        flights.erase(a.id);
        return false;
    }
    if (route == flights.end()) {
        const Flight* best = nullptr;
        int cost = 100000;
        for (const auto& f : islands.flights()) {
            if (f.from_comp != here) continue;
            const auto* dest = islands.component(f.to_comp);
            if (v.powerup_at(f.from) || v.powerup_at(f.bomb) || v.powerup_at(f.land) ||
                v.grid().has_bomb_at(f.from) || !MapInfo::walkable(v.grid(), v.seat(), f.from, v.walk_context())) continue;
            if (!dest || !bomb_ground(v.grid(), f.bomb) || !clear_tile(v, f.from, a.id) ||
                !clear_tile(v, f.bomb, a.id) || !clear_tile(v, f.land, a.id)) continue;
            if (v.grid().has_bomb_at(f.land) || v.grid().has_fire_at(f.land) ||
                !MapInfo::walkable(v.grid(), v.seat(), f.land, v.walk_context())) continue;
            if (retreat) {
                if (f.to_comp != back.front()) continue;
            } else if (std::none_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
                return std::find(dest->piles.begin(), dest->piles.end(), p.index) != dest->piles.end();
            })) {
                if (!crossing.active() || here != home) continue;
            }
            const int distance = (f.diagonal() ? 8 : 0) + a.tile.chebyshev_dist(f.from) + (a.holding ? f.land.chebyshev_dist(map.hill(v.seat()).queue) : 0);
            if (distance < cost) {
                cost = distance;
                best = &f;
            }
        }
        if (!best) return false;
        route = flights.emplace(a.id, *best).first;
    }
    const auto f = route->second;
    if (!clear_tile(v, f.from, a.id) || !clear_tile(v, f.land, a.id)) {
        flights.erase(route);
        return false;
    }
    if (a.tile != f.from) return move(f.from);
    if (v.grid().has_bomb_at(f.bomb)) {
        if (minefield && !safe_launch(v, a, f.bomb)) {
            flights.erase(route);
            return false;
        }
        return move(f.bomb);
    }
    if (!bomb_ground(v.grid(), f.bomb)) {
        flights.erase(route);
        return false;
    }
    Orders plant;
    plant.special(a.id, f.bomb);
    return issue(v, out, plant.intents().front());
}

}  // namespace ants::ai
