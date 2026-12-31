#include "commander_state.hpp"

#include <algorithm>

namespace ants::ai {
namespace {

bool clear_tile(const BotView& v, sim::TileCoord t, uint32_t self) {
    for (const auto& a : v.mine()) if (a.id != self && a.tile == t) return false;
    for (const auto& a : v.others()) if (a.tile == t) return false;
    return !v.dying_at(t);
}

using Tile = sim::TileCoord;

// Only straight rows support the expedition's timed hat traversal.
bool swimmer_row(const BotView& v, const TokenGroup& group, const TokenGroup::Entrance& end,
                 std::vector<Tile>& row, Tile& swimmer) {
    const Tile first = v.map()->powerups()[group.members[end.member]].tile;
    const Tile d{first.x - end.tile.x, first.y - end.tile.y};
    if ((d.x && d.y) || first == end.tile) return false;
    std::vector<Tile> path{end.tile};
    for (auto t = first; v.grid().in_bounds(t); t = {t.x + d.x, t.y + d.y}) {
        const auto* p = v.powerup_at(t);
        if (!p || p->standing_ant) break;
        if (p->kind == sim::AntType::Swimmer) {
            swimmer = t;
            row = std::move(path);
            return true;
        }
        path.push_back(t);
    }
    return false;
}

// Match ExpeditionTask's 10-11 tick window for a cardinal step. Every
// click still passes the selection and safety checks in issue().
void traverse_row(const BotView& v, Orders& order, uint32_t ant, std::vector<Tile> path, Tile hat, bool leaving) {
    path.push_back(hat);
    if (leaving) std::reverse(path.begin(), path.end());
    std::vector<ChainStep> clicks;
    for (size_t i = 1; i < path.size(); ++i) {
        clicks.push_back({path[i], v.powerup_at(path[i]) != nullptr, i == 1 ? 0u : 10u, i == 1 ? 0u : 11u});
    }
    order.chain(ant, clicks);
}

}  // namespace

// Only a stationary, adjacent hopper may bypass route avoidance. Recompute
// the entire chain now, including clockwise rotation and neutral mines.
bool CommanderBot::State::safe_launch(const BotView& v, const AntView& a, Tile bomb) const {
    if (!ready_after_blast(a) || !clear_tile(v, bomb, a.id) || v.has_pending_path(a.id) || a.tile.chebyshev_dist(bomb) != 1) return false;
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
        // A landing can become occupied while the pilot is airborne.
        // Check the clockwise fallback at each link against the remaining HP.
        int spent = 0;
        Tile origin = bomb;
        for (auto t : hop.lands) {
            if (grid.has_bomb_at(t)) {
                spent += GateInfo::kBombHp;
                for (uint8_t d = 0; d < 8; ++d) {
                    if (origin.x + dx[d] * GateInfo::kFlightRange != t.x ||
                        origin.y + dy[d] * GateInfo::kFlightRange != t.y) continue;
                    const auto alt = GateInfo::simulate(grid, t, static_cast<uint8_t>((d + 5) % 8));
                    if (spent + alt.hp >= a.hp && std::any_of(alt.lands.begin(), alt.lands.end(), [&](Tile land) {
                        return grid.has_bomb_at(land) && grid.get_cell(land).interactive_owner == v.seat();
                    })) return false;
                }
            }
            origin = t;
        }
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
    choice.near = queue_of(v);
    const auto component = gates.component(a.tile);
    const auto hop = GateInfo::best_hop_between(gates, v.grid(), component, gates.home(), choice);
    if (!hop.bombs || hop.hp >= a.hp || !clear_tile(v, hop.land(), a.id)) return false;
    flights[a.id] = Flight{hop.from, hop.bomb, hop.land(), here, map.hill_component(v.seat())};
    return true;
}

// A worker with cargo needs a planter on this side. Keep its launch
// square reserved across the staging, plant and hop clicks.
bool CommanderBot::State::relay(const BotView& v, GatedOrders& out, const AntView& carrier) {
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
bool CommanderBot::State::pocket(const BotView& v, GatedOrders& out) {
    for (const auto& a : v.mine()) {
        if (!ready_after_blast(a) || v.has_pending_path(a.id)) continue;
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
                    choice.near = queue_of(v);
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

// Prefer a single self-launch over ferrying a crew. A satellite scout
// can be closer to the hat than the colony waiting at the hill.
void CommanderBot::State::plan_breakout(const BotView& v) {
    const auto& map = *v.map();
    const auto home = map.hill_component(v.seat());
    if (islands.channels().empty()) return;
    Breakout candidate;
    int best = 100000;
    for (const auto& f : islands.flights()) {
        if (std::any_of(breakouts.begin(), breakouts.end(), [&](const Breakout& r) {
            return r.hop.from_comp == f.from_comp || r.hop.land == f.land ||
                   r.hop.bomb.chebyshev_dist(f.bomb) <= 2 || r.hop.land.chebyshev_dist(f.bomb) <= 1 ||
                   f.land.chebyshev_dist(r.hop.bomb) <= 1;
        })) continue;
        if (f.to_comp == home || std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return map.ant_component(v.seat(), a.tile) == f.from_comp;
        })) continue;
        if (!clear_tile(v, f.land, 0) || !clear_tile(v, f.bomb, 0)) continue;
        // A stepping stone can make two short spans cheaper than one long one.
        std::vector<Tile> span;
        const auto append = [](std::vector<Tile>& path, const Channel& ch, int32_t from) {
            if (ch.a == from) path.insert(path.end(), ch.tiles.begin(), ch.tiles.end());
            else path.insert(path.end(), ch.tiles.rbegin(), ch.tiles.rend());
        };
        if (const auto* ch = islands.channel(home, f.to_comp)) append(span, *ch, f.to_comp);
        for (const auto& mid : islands.components()) {
            const auto* first = islands.channel(f.to_comp, mid.id);
            const auto* last = islands.channel(mid.id, home);
            if (!first || !last || (!span.empty() && first->tiles.size() + last->tiles.size() >= span.size())) continue;
            span.clear();
            append(span, *first, f.to_comp);
            append(span, *last, mid.id);
        }
        if (span.empty() || span.size() > tactics.plan.island_bridge_tiles) continue;
        const auto* dest = islands.component(f.to_comp);
        const auto* source = islands.component(f.from_comp);
        if (!source || !dest) continue;
        for (const auto i : dest->powerups) {
            auto hat = map.powerups()[i].tile;
            const auto* token = v.powerup_at(hat);
            if (!token || token->standing_ant) continue;
            std::vector<Tile> row;
            if (token->kind != Type::Swimmer) {
                for (const auto& group : islands.token_groups()) {
                    for (const auto& end : group.entrances) {
                        if (end.comp != f.to_comp || group.members[end.member] != i) continue;
                        if (swimmer_row(v, group, end, row, hat)) break;
                    }
                }
                if (row.empty()) continue;
            }
            if (std::any_of(breakouts.begin(), breakouts.end(), [&](const Breakout& r) {
                return r.swimmer == hat;
            })) continue;
            for (const auto& a : v.mine()) {
                if (a.hp <= GateInfo::kBombHp || a.holding || map.ant_component(v.seat(), a.tile) != f.from_comp ||
                    !clear_tile(v, f.from, a.id)) continue;
                Tile start = a.tile;
                if (a.type != Type::Bomber) {
                    if (!breakouts.empty() || a.type != v.default_ant_type()) continue;
                    int distance = 100000;
                    for (const auto j : source->powerups) {
                        const auto t = map.powerups()[j].tile;
                        const auto* p = v.powerup_at(t);
                        const int d = a.tile.chebyshev_dist(t) + t.chebyshev_dist(f.from);
                        if (p && p->kind == Type::Bomber && !p->standing_ant && d < distance) {
                            start = t;
                            distance = d;
                        }
                    }
                    if (start == a.tile) continue;
                }
                const int cost = a.tile.chebyshev_dist(start) + start.chebyshev_dist(f.from) +
                    f.land.chebyshev_dist(hat) + 5 * static_cast<int>(span.size()) + (f.diagonal() ? 8 : 0);
                if (cost >= best) continue;
                best = cost;
                candidate = {a.id, start, hat, f, span, row, v.tick() + 1600};
            }
        }
    }
    if (candidate.pilot && ledger.take(candidate.pilot, reserved)) breakouts.push_back(std::move(candidate));
}

// Keep one owner through conversion. In particular a walking pilot must
// never be reassigned by the expedition between planting and takeoff.
bool CommanderBot::State::breakout(const BotView& v, GatedOrders& out) {
    for (auto& job : breakouts) {
        if (!job.pilot) continue;
        active_pilot = job.pilot;
        const bool sent = advance(job, v, out);
        active_pilot = 0;
        if (sent) return true;
    }
    return false;
}

bool CommanderBot::State::pilot(uint32_t id) const {
    return std::any_of(breakouts.begin(), breakouts.end(), [id](const Breakout& r) { return r.pilot == id; });
}

bool CommanderBot::State::advance(Breakout& job, const BotView& v, GatedOrders& out) {
    const auto cancel = [&]() {
        ledger.release(job.pilot, reserved);
        flights.erase(job.pilot);
        job = {};
        harvest.reask_soon();
        return false;
    };
    const auto it = std::find_if(v.mine().begin(), v.mine().end(), [&](const AntView& a) { return a.id == job.pilot; });
    if (it == v.mine().end() || v.tick() >= job.deadline || it->holding) return cancel();
    const auto& a = *it;
    if (!ready_after_blast(a) || v.has_pending_path(a.id)) return false;
    Orders order;
    if (a.type == Type::Swimmer) {
        flights.erase(a.id);
        if (!job.row.empty()) {
            if (a.tile == job.swimmer) {
                traverse_row(v, order, a.id, job.row, job.swimmer, true);
                if (issue(v, out, order.intents().front(), &order)) return true;
                return cancel();
            }
            job.row.clear();
        }
        const auto next = std::find_if(job.span.begin(), job.span.end(), [&](Tile t) {
            return !v.grid().get_cell(t).has_completed_bridge();
        });
        if (next == job.span.end()) {
            if (connected) return cancel();
            connected = true;
            home_span.assign(job.span.rbegin(), job.span.rend());
            next_repair = v.tick() + 2800;
            // One short spur can open a richer pile while the first wave
            // is already walking the main span. Build from the home bank.
            const auto home = v.map()->hill_component(v.seat());
            for (const auto& ch : islands.channels()) {
                if (ch.a != home && ch.b != home) continue;
                const auto* far = islands.component(ch.a == home ? ch.b : ch.a);
                if (!far || far->piles.empty() || ch.tiles.size() > tactics.plan.island_bridge_tiles ||
                    (!relief.span.empty() && relief.span.size() <= ch.tiles.size())) continue;
                relief.span = ch.tiles;
                if (ch.a != home) std::reverse(relief.span.begin(), relief.span.end());
                relief.deadline = v.tick() + 900;
            }
            // Send spare Swimmers to separate piles once walkers share the link.
            auto trips = ferry.params();
            trips.per_pile = 1;
            ferry.set_params(trips);
            // A token row may have another entrance. Send a worker there
            // over the new bridge while the colony recruits on the far shore.
            for (const auto& group : islands.token_groups()) {
                const auto& hats = v.map()->powerups();
                if (std::none_of(group.members.begin(), group.members.end(), [&](auto i) {
                    return hats[i].tile == job.swimmer;
                })) continue;
                for (const auto& end : group.entrances) {
                    if (end.comp != job.hop.to_comp) continue;
                    if (swimmer_row(v, group, end, relief.row, relief.swimmer)) relief.deadline = v.tick() + 1200;
                }
            }
            auto settings = crew.params();
            settings.rows_after = 1;
            if (params.island_survival) settings.rows_swimmers = 8;
            crew.set_params(settings);
            return cancel();
        }
        if (!bridge_water(v.grid(), *next)) return cancel();
        order.special(a.id, *next);
    } else if (a.type == Type::Bomber && v.map()->ant_component(v.seat(), a.tile) == job.hop.from_comp) {
        if (a.hp <= GateInfo::kBombHp || !clear_tile(v, job.hop.land, a.id)) return cancel();
        for (const auto& other : v.mine()) {
            if (other.id != a.id && pilot(other.id) && other.tile.chebyshev_dist(job.hop.bomb) <= 1) return false;
        }
        flights[a.id] = job.hop;
        if (a.tile != job.hop.from) order.move({a.id}, job.hop.from);
        else if (v.grid().has_bomb_at(job.hop.bomb)) order.move({a.id}, job.hop.bomb);
        else if (bomb_ground(v.grid(), job.hop.bomb)) order.special(a.id, job.hop.bomb);
        else return cancel();
    } else {
        const bool landed = a.type == Type::Bomber;
        const auto t = landed ? job.swimmer : job.bomber;
        const auto* p = v.powerup_at(t);
        if (!p || p->standing_ant || p->kind != (landed ? Type::Swimmer : Type::Bomber)) return cancel();
        if (landed && !job.row.empty()) {
            if (a.tile != job.row.front()) order.move({a.id}, job.row.front());
            else traverse_row(v, order, a.id, job.row, t, false);
        } else order.pick_up(a.id, t);
    }
    if (issue(v, out, order.intents().front(), &order)) return true;
    if (v.tick() < next_focus) return false;
    return cancel();
}

bool CommanderBot::State::wide(const BotView& v) const {
    return !second_lane.empty() && std::all_of(second_lane.begin(), second_lane.end(),
        [&](Tile t) { return v.grid().get_cell(t).has_completed_bridge(); });
}

bool CommanderBot::State::clear_bridge(const BotView& v, GatedOrders& out) {
    const auto& grid = v.grid();
    const auto foot = [&](Tile t) {
        for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
            const Tile near{t.x + x, t.y + y};
            if (grid.in_bounds(near) && grid.get_cell(near).has_completed_bridge()) return true;
        }
        return false;
    };
    return_lane = false;
    outbound = 0;
    for (const auto& a : v.mine()) {
        if (a.type == Type::Swimmer) continue;
        if (a.holding || a.carried_points) {
            for (auto t : home_span) if (a.tile.chebyshev_dist(t) <= 6) return_lane = true;
        } else if (a.state == sim::UnitState::Walking && foot(a.tile)) ++outbound;
    }
    if (wide(v)) return_lane = false;
    for (const auto& a : v.mine()) {
        if (!a.idle() || a.holding || a.carried_points || pilot(a.id) || v.has_pending_path(a.id) ||
            !foot(a.tile) || v.tick() < members[a.id].retry) continue;
        for (const auto& other : v.mine()) {
            if ((!other.holding && !other.carried_points && other.state != sim::UnitState::CantGo) ||
                other.tile.chebyshev_dist(a.tile) > 6) continue;
            for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
                const Tile t{a.tile.x + x, a.tile.y + y};
                if (!bomb_ground(grid, t) || grid.get_cell(t).has_any_bridge() || foot(t) || !clear_tile(v, t, a.id)) continue;
                Orders step;
                step.move({a.id}, t, Priority::Urgent);
                if (!issue(v, out, step.intents().front())) continue;
                members[a.id].retry = v.tick() + 60;
                return true;
            }
        }
    }
    return false;
}

// Offset the entire chain together so each new tile joins its neighbours.
bool CommanderBot::State::widen(const BotView& v, GatedOrders& out) {
    if (home_span.empty() || wide(v) || v.tick() < next_widen || v.ticks_left() < 1200) return false;
    if (params.island_survival && std::none_of(v.mine().begin(), v.mine().end(), [](const AntView& a) {
            return a.type != Type::Swimmer && a.hp > 0;
        })) return false;
    if (second_lane.empty()) {
        const auto traffic = std::count_if(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.type != Type::Swimmer && std::any_of(home_span.begin(), home_span.end(),
                [&](Tile t) { return a.tile.chebyshev_dist(t) <= 2; });
        });
        if (traffic < 2) return false;
        const auto start = home_span.front();
        const auto end = home_span.back();
        const auto bank = v.map()->hill(v.seat()).entrance;
        const auto from = start == end ? bank : start;
        const bool horizontal = std::abs(end.x - from.x) >= std::abs(end.y - from.y);
        for (int side : {-1, 1}) {
            for (auto t : home_span) {
                if (horizontal) t.y += side;
                else t.x += side;
                if (!bridge_water(v.grid(), t) && !(v.grid().in_bounds(t) && v.grid().get_cell(t).has_completed_bridge())) break;
                second_lane.push_back(t);
            }
            if (second_lane.size() == home_span.size()) break;
            second_lane.clear();
        }
    }
    for (const auto t : second_lane) {
        if (v.grid().get_cell(t).has_completed_bridge()) continue;
        if (!bridge_water(v.grid(), t)) return false;
        for (const auto& a : v.mine()) {
            if (a.type != Type::Swimmer || a.holding || a.carried_points || !a.idle() ||
                v.has_pending_path(a.id) || ledger.rank(ledger.owner(a.id)) > 1) continue;
            Orders dig;
            dig.special(a.id, t);
            if (!issue(v, out, dig.intents().front())) continue;
            next_widen = v.tick() + 80;
            return true;
        }
        break;
    }
    return false;
}

bool CommanderBot::State::extend_crossing(const BotView& v, GatedOrders& out) {
    if (params.island_survival && std::none_of(v.mine().begin(), v.mine().end(), [](const AntView& a) {
            return a.type != Type::Swimmer && a.hp > 0;
        })) {
        relief.span.clear();
        return false;
    }
    // The homeward bridge can decay during a long harvest loop. Repair
    // from the hill when a loaded walker has stopped on the far side.
    if (v.tick() > next_repair && v.ticks_left() > 600 && relief.span.empty() && !home_span.empty()) {
        const auto home = v.map()->hill_component(v.seat());
        const bool stranded = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.type != Type::Swimmer && a.idle() && a.holding && v.map()->ant_component(v.seat(), a.tile) != home;
        });
        if (stranded && std::any_of(home_span.begin(), home_span.end(), [&](Tile t) { return bridge_water(v.grid(), t); })) {
            relief.span = home_span;
            relief.deadline = v.tick() + 800;
            next_repair = v.tick() + 2800;
        }
    }
    if (v.tick() >= relief.deadline) relief.span.clear();
    if (relief.span.empty()) return false;
    const auto next = std::find_if(relief.span.begin(), relief.span.end(), [&](Tile t) {
        return !v.grid().get_cell(t).has_completed_bridge();
    });
    if (next == relief.span.end()) {
        relief.span.clear();
        harvest.reask_soon();
        return false;
    }
    for (const auto& a : v.mine()) {
        if (a.type != Type::Swimmer || a.holding) continue;
        ledger.take(a.id, reserved);
        if (!a.idle() || v.has_pending_path(a.id) || !bridge_water(v.grid(), *next)) return false;
        Orders dig;
        dig.special(a.id, *next);
        return issue(v, out, dig.intents().front());
    }
    return false;
}

bool CommanderBot::State::haul(const BotView& v, GatedOrders& out) {
    const auto& hill = v.map()->hill(v.seat());
    // Staging a moving carrier breaks its repeat order. In the last third,
    // give the doorway a turn when a loaded walker stalls near the queue.
    if (v.tick() > 2ull * v.ticks_left() && std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
        return a.holding && a.type != Type::Swimmer && a.idle() && a.tile.chebyshev_dist(queue_of(v)) <= 5;
    }) && deposit(v, out)) return true;

    // Rescue any Swimmer stranded idle with food away from the doorway (deposit() only guides within 8 tiles).
    if (island_token_map && sealed && !connected && v.hill_enterable()) {
        for (const auto& a : v.mine()) {
            if (a.type != Type::Swimmer || !a.holding || !a.idle() || v.has_pending_path(a.id)) continue;
            if (a.tile.chebyshev_dist(queue_of(v)) <= 8) continue;
            Orders bank;
            bank.move({a.id}, hill.entrance, Priority::Urgent);
            if (issue(v, out, bank.intents().front())) return true;
        }
    }
    // The ferry discounts small piles. Send unassigned swimmers after
    // high-value bites first, breaking close calls by the round trip.
    for (const auto& a : v.mine()) {
        if (!a.idle() || a.holding || a.type != Type::Swimmer || v.has_pending_path(a.id) ||
            (ledger.owner(a.id) != kNoTask && ledger.owner(a.id) != harvest.id())) continue;
        if (island_token_map && sealed && !connected) {
            // Phase 26.2: click a live food cell (never an eaten anchor), strip high-value/contested piles first,
            // and avoid over-committing Swimmers onto nearly-empty piles or late trips that cannot bank in time.
            Tile best_click{-1, -1};
            int64_t best_score = 0;
            const auto& grid = v.grid();
            for (const auto& p : v.piles()) {
                if (!p.remaining) continue;
                Tile click{-1, -1};
                int32_t best_cell_d = 1 << 20;
                if (const auto* info = v.map()->pile(p.index)) {
                    for (const Tile cell : info->cells) {
                        const int32_t obj = grid.in_bounds(cell) ? grid.food_object_at_cell(cell) : -1;
                        if (obj < 0 || (static_cast<uint32_t>(obj) != p.index && static_cast<uint32_t>(obj) != info->bite_index)) continue;
                        if (v.powerup_at(cell) || grid.has_bomb_at(cell) || grid.has_fire_at(cell)) continue;
                        const int32_t cd = cell.chebyshev_dist(hill.entrance) + cell.chebyshev_dist(a.tile);
                        if (cd < best_cell_d) {
                            best_cell_d = cd;
                            click = cell;
                        }
                    }
                } else if (grid.in_bounds(p.anchor) && grid.food_object_at_cell(p.anchor) >= 0 &&
                           !v.powerup_at(p.anchor) && !grid.has_bomb_at(p.anchor) && !grid.has_fire_at(p.anchor)) {
                    click = p.anchor;
                }
                if (click.x < 0) continue;
                const int32_t d_home = click.chebyshev_dist(hill.entrance);
                const int32_t d_ant = click.chebyshev_dist(a.tile);
                // Swimmer round trip estimate (~10 ticks per tile + 80 tick bite/entry overhead).
                const uint64_t est_ticks = static_cast<uint64_t>((d_ant + d_home) * 10 + 80);
                if (est_ticks >= v.ticks_left()) continue;
                // Count empty friendly Swimmers already closer to this pile so we never pile 5 ants onto 2 bites.
                int32_t closer = 0;
                for (const auto& other : v.mine()) {
                    if (other.id != a.id && other.type == Type::Swimmer && !other.holding &&
                        other.tile.chebyshev_dist(click) < d_ant) {
                        ++closer;
                    }
                }
                if (closer >= static_cast<int32_t>(p.remaining)) continue;
                // True points-per-Swimmer-trip ranking: ~10 ticks/tile + ~150 ticks bite/entry overhead (live cell).
                int64_t score = static_cast<int64_t>(p.value) * 10000 / static_cast<int64_t>(15 + d_home + d_ant);
                if (closer >= 3) score = score * 75 / 100;
                if (score > best_score) {
                    best_score = score;
                    best_click = click;
                }
            }
            if (best_click.x < 0) continue;
            Orders order;
            order.move({a.id}, best_click);
            if (issue(v, out, order.intents().front())) return true;
            continue;
        }
        const PileView* food = nullptr;
        int best = 0;
        for (const auto& p : v.piles()) {
            const int distance = p.anchor.chebyshev_dist(hill.entrance) + p.anchor.chebyshev_dist(a.tile);
            // Queueing on a long approach makes small distance differences
            // unreliable. Keep near-equal yields tied in stable pile order.
            const int scale = long_entry() ? 100 : 1000;
            int score = scale * p.value / (200 + distance);
            // A distant ferry can arrive after the last bite. Estimate demand
            // from empty nestmates closer to the pile, without reading orders.
            const int range = a.tile.chebyshev_dist(p.anchor);
            // Allied crews share coverage, so our visible roster alone is insufficient.
            if (v.ally() >= sim::MAX_PLAYERS && p.remaining <= 4 && range > 6) {
                const auto closer = std::count_if(v.mine().begin(), v.mine().end(), [&](const AntView& other) {
                    return other.id != a.id && !other.holding && other.tile.chebyshev_dist(p.anchor) < range;
                });
                if (closer >= p.remaining) score /= 2;
            }
            if (score > best) {
                best = score;
                food = &p;
            }
        }
        if (!food) continue;
        Orders order;
        order.move({a.id}, food->anchor);
        if (issue(v, out, order.intents().front())) return true;
    }
    return false;
}

bool CommanderBot::State::reinforce(const BotView& v, GatedOrders& out) {
    if (relief.row.empty()) return false;
    const auto release = [&]() {
        ledger.release(relief.pilot, reserved);
        relief = {};
        return false;
    };
    if (v.tick() > relief.deadline) return release();
    for (const auto& a : v.mine()) {
        if (!relief.pilot) {
            if (a.type != Type::Worker || a.holding || !a.idle() ||
                v.map()->ant_component(v.seat(), a.tile) != v.map()->hill_component(v.seat())) continue;
            relief.pilot = a.id;
        }
        if (a.id != relief.pilot) continue;
        ledger.take(a.id, reserved);
        if (!a.idle() || v.has_pending_path(a.id)) return false;
        Orders order;
        const bool leaving = a.type == Type::Swimmer;
        if (leaving && a.tile != relief.swimmer) return release();
        const auto* token = v.powerup_at(relief.swimmer);
        if (!leaving && (!token || token->kind != Type::Swimmer)) return release();
        if (!leaving && a.tile != relief.row.front()) order.move({a.id}, relief.row.front());
        else traverse_row(v, order, a.id, relief.row, relief.swimmer, leaving);
        if (issue(v, out, order.intents().front(), &order)) return true;
        if (v.tick() < next_focus) return false;
        return release();
    }
    return release();
}

bool CommanderBot::State::vault_orders(const BotView& v, GatedOrders& out) {
    if (params.cage_breach && fire_caged) return false;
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
            if (!a.holding || !ready_after_blast(a) || a.type == Type::Bomber || a.type == Type::Swimmer ||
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
        const size_t swimmers_now = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& u) {
            return u.type == Type::Swimmer && u.hp > 0;
        }));
        const bool skip_island_bomber_hop = island_token_map && params.island_survival && !a.holding &&
            (connected || swimmers_now >= 2u);
        if (!skip_island_bomber_hop && a.type == Type::Bomber && ledger.owner(a.id) != breach.id() &&
            ledger.owner(a.id) != field_work.id() &&
            (!minefield || flights.count(a.id) || regroup(v, a)) && vault(v, out, a)) return true;
        const auto side = v.map()->ant_component(v.seat(), a.tile);
        const bool outer = side >= 0 && side != v.map()->hill_component(v.seat());
        if (crossing.active() && side == v.map()->hill_component(v.seat()) && !islands.token_groups().empty()) continue;
        const bool fire_need = params.cage_breach && !v.fire_walls().empty() && fire.x >= 0 &&
            std::none_of(v.mine().begin(), v.mine().end(), [](const AntView& x) { return x.type == Type::Fire && x.hp > 0; });
        const bool type_ok = a.type == v.default_ant_type() || (fire_need && a.type != Type::Fire);
        if (!type_ok || a.holding || ledger.rank(ledger.owner(a.id)) > 1) continue;
        const auto need = fire_need ? Type::Fire : (minefield && breach.goal().active() ? breach.goal().need : Type::Bomber);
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

bool CommanderBot::State::vault(const BotView& v, GatedOrders& out, const AntView& a) {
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
            const int distance = (f.diagonal() ? 8 : 0) + a.tile.chebyshev_dist(f.from) + (a.holding ? f.land.chebyshev_dist(queue_of(v)) : 0);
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
