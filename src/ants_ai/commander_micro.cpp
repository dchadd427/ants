#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>

#include "ants_ai/contact_eta.hpp"
#include "ants_ai/defence.hpp"
#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/group_fight.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/knock.hpp"

namespace ants::ai {

// Minimize the longer of the two approaches so neither squad opens alone.
bool CommanderBot::State::joint_opening(const BotView& v, Orders& out) {
    std::vector<uint32_t> pack;
    for (const auto& a : v.mine()) {
        if (a.takes_orders() && !a.holding && !a.carried_points && !v.has_pending_path(a.id) &&
            members[a.id].action != Action::Heal && pack.size() < profile.max_ants_per_command)
            pack.push_back(a.id);
    }
    if (pack.size() < 2) return false;
    const AntView* victim = nullptr;
    int best = 10000;
    for (const auto& e : v.others()) {
        if (!e.hp || e.team == v.ally() || v.powerup_at(e.tile) || on_mound(v.grid(), e.tile)) continue;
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
bool CommanderBot::State::assist(const BotView& v, Orders& out) {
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
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || v.powerup_at(e.tile)) continue;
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
        if (ready(a) && a.tile.chebyshev_dist(victim->tile) <= reach(a, radius, thief_raid) &&
            responders.size() < profile.max_ants_per_command) responders.push_back(a.id);
    }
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
bool CommanderBot::State::team_supplies(const BotView& v, Orders& out) {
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
        for (const auto& f : v.flowers()) {
            const auto* hat = v.powerup_at(f.drop);
            if (!hat || hat->standing_ant ||
                (hat->kind != Type::Thief && hat->kind != Type::Fire && hat->kind != Type::Combat)) continue;
            const AntView* worker = nullptr;
            for (const auto& a : v.mine()) {
                if (a.type != Type::Worker || !a.takes_orders() || a.holding || a.carried_points ||
                    members[a.id].action != Action::Harvest) continue;
                if (!worker || a.tile.chebyshev_dist(f.drop) < worker->tile.chebyshev_dist(f.drop)) worker = &a;
            }
            if (!worker) continue;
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
bool CommanderBot::State::utility(const BotView& v, Orders& out) {
    const AntView* worker = nullptr;
    const PowerUpView* choice = nullptr;
    int best = 1000;
    int best_rank = 100000;
    const int radius = style == CommanderStyle::Powerup ? 10 : style == CommanderStyle::Eco ? 4 : 6;
    const bool unarmed = v.tick() > 1200 && std::all_of(v.mine().begin(), v.mine().end(),
        [](const AntView& a) { return a.type == Type::Worker; });
    for (const auto& p : v.powerups()) {
        if (p.standing_ant || pickup_after[p.kind] > v.tick()) continue;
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

// Resolve contact before sending scouts back to a contested pickup.
bool CommanderBot::State::control(const BotView& v, Orders& out) {
    const auto& home = v.map()->hill(v.seat());
    const auto contest = [&](Tile site, bool withdraw) {
        const bool flower = v.flower_at(site) != nullptr;
        const int radius = flower ? 3 : 1;
        const AntView* victim = nullptr;
        int enemy = 0, friendly = 0;
        for (const auto& e : v.others()) {
            if (e.tile.chebyshev_dist(site) > radius) continue;
            const int power = e.hp * (e.type == Type::Combat ? 2 : 1);
            if (e.team == v.ally()) friendly += power;
            else {
                enemy += power;
                // Phase 20: leave an empty enemy Worker at a pile alone in coordinated team play.
                if (!flower && !params.team_worker_fights && team_on(v) && e.type == Type::Worker && !e.holding) continue;
                if (!victim || e.hp < victim->hp) victim = &e;
            }
        }
        if (!victim && !withdraw) return false;
        std::vector<uint32_t> pack;
        for (const auto& a : v.mine()) {
            if (a.tile.chebyshev_dist(site) > radius || a.holding || a.carried_points) continue;
            if (!flower && !withdraw && (assignment(a.id) == Role::Vault || assignment(a.id) == Role::Expedition)) continue;
            friendly += a.hp * (a.type == Type::Combat ? 2 : 1);
            if ((withdraw || a.idle() || flower) && a.takes_orders() && members[a.id].action != Action::Heal &&
                pack.size() < profile.max_ants_per_command) pack.push_back(a.id);
        }
        if (pack.empty()) return false;
        Orders order;
        if (withdraw || enemy > 2 * friendly) {
            order.move(pack, fallback.x >= 0 && fallback.chebyshev_dist(site) > 5 ? fallback : queue_of(v));
        } else if (victim && v.powerup_at(victim->tile)) {
            // Disengage on an occupied token. Only pickup clicks are legal there.
            order.move(pack, queue_of(v));
        } else if (victim) order.attack(pack, victim->tile, Priority::Urgent, true);
        else return false;
        if (!issue(v, out, order.intents().front())) return false;
        contest_after = v.tick() + 40;
        return true;
    };
    if (v.tick() >= contest_after) {
        for (const auto& f : v.flowers()) if (contest(f.drop, false)) return true;
        for (const auto& entry : zones) {
            const auto& z = entry.second;
            if (z.neutral && (z.open || z.conceded_until > v.tick()) && contest(z.anchor, !z.open)) return true;
        }
    }
    for (const auto& a : v.mine()) {
        if (a.holding || !a.takes_orders() || v.has_pending_path(a.id)) continue;
        uint32_t id{};
        if (harvest.assigned_pile(a.id, id) && zones.count(id) && zones.at(id).conceded_until > v.tick()) {
            const Tile away = fallback.x >= 0 ? fallback : queue_of(v);
            // Phase 20: pivot only off a pile the harvest is also barred from. Small crews clear their pile
            // limits (assess_food), so the harvest sent the ant straight back and it walked to and fro all match.
            // An ant already standing at the fallback is left to the harvest too: clicking it onto its own tile
            // every look kept it idle for thousands of ticks.
            if (team_on(v) && (a.tile.chebyshev_dist(away) <= 1 || !limits.count(id) || limits.at(id))) continue;
            Orders pivot;
            pivot.move({a.id}, away);
            if (issue(v, out, pivot.intents().front())) {
                ledger.take(a.id, reserved);
                return true;
            }
        }
    }
    if (lockout || sealed || escort.x < 0 || defend_until > v.tick() || v.tick() < march_again) return false;
    // Only escort a column actually committed to this flank.
    if (std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
        uint32_t id{};
        return harvest.assigned_pile(a.id, id) && zones.count(id) && zones.at(id).anchor.chebyshev_dist(escort) <= 3;
    })) return false;
    for (const auto& a : v.mine()) {
        if (!long_haul && (members[a.id].role != Role::Economy || assignment(a.id) != Role::Economy ||
                           a.tile.chebyshev_dist(home.entrance) <= 6)) continue;
        if (!a.idle() || a.holding || (a.type != Type::Combat && a.type != Type::Fire) ||
            a.tile.chebyshev_dist(escort) <= 2 || v.has_pending_path(a.id)) continue;
        Orders guard;
        guard.move({a.id}, escort);
        if (issue(v, out, guard.intents().front())) {
            march_again = v.tick() + 80;
            return true;
        }
    }
    return false;
}

namespace {
sim::TileCoord centroid(const std::vector<const AntView*>& pack) {
    sim::TileCoord sum{0, 0};
    for (const auto* a : pack) {
        sum.x += a->tile.x;
        sum.y += a->tile.y;
    }
    const auto n = static_cast<int32_t>(pack.size());
    return {sum.x / n, sum.y / n};
}

int strength(const AntView& a) {
    return a.hp * (a.type == sim::AntType::Combat ? 2 : 1);
}
}  // namespace

void CommanderBot::State::observe_hits(const BotView& v) {
    for (auto it = struck.begin(); it != struck.end();) {
        if (it->second.until <= v.tick()) it = struck.erase(it);
        else ++it;
    }
    for (const auto& hit : tactics.memory.hits()) {
        const auto prev = previous_tiles.find(hit.ant);
        if (!hit.hp_now || prev == previous_tiles.end()) continue;
        const auto rank = [&](const AntView& e) {
            return std::make_tuple(e.state != sim::UnitState::Attacking, e.type != Type::Combat,
                blows_to_kill(e.hp, blow_damage(hit.type)), e.tile.chebyshev_dist(prev->second), e.id);
        };
        const AntView* best = nullptr;
        for (const auto& e : v.others()) {
            if (e.team == v.ally() || !e.hp || e.tile.chebyshev_dist(prev->second) > 2) continue;
            if (!best || rank(e) < rank(*best)) best = &e;
        }
        if (best) struck[hit.ant] = {best->id, v.tick() + 40 + profile.reaction_delay};
    }
    previous_tiles.clear();
    for (const auto& a : v.mine()) previous_tiles.emplace(a.id, a.tile);
}

bool CommanderBot::State::attacking_squad(uint32_t enemy, const std::vector<const AntView*>& fighters) const {
    return std::any_of(fighters.begin(), fighters.end(), [&](const AntView* a) {
        const auto it = struck.find(a->id);
        return it != struck.end() && it->second.enemy == enemy;
    });
}

bool CommanderBot::State::retaliate(const BotView& v, Orders& out) {
    for (const auto& a : v.mine()) {
        const auto it = struck.find(a.id);
        if (it == struck.end() || a.holding || a.carried_points || pilot(a.id) || a.id == reset_ant ||
            !a.takes_orders() || members[a.id].recovering || members[a.id].action == Action::Heal) continue;
        for (const auto& e : v.others()) {
            if (e.id != it->second.enemy || !e.hp || e.team == v.ally()) continue;
            int odds = strength(a);
            for (const auto& m : v.mine())
                if (m.id != a.id && !m.holding && !m.carried_points && m.tile.chebyshev_dist(e.tile) <= 1) odds += strength(m);
            for (const auto& m : v.others()) {
                const int gap = m.tile.chebyshev_dist(e.tile);
                if (m.team != v.ally() && gap <= 2) odds -= strength(m);
                if (m.team == v.ally() && !m.holding && !m.carried_points && gap <= 1) odds += strength(m);
            }
            Orders reply;
            if (odds >= 0 && !on_mound(v.grid(), e.tile)) reply.attack({a.id}, e.tile, Priority::Urgent);
            else reply.move({a.id}, queue_of(v), Priority::Urgent);
            if (issue(v, out, reply.intents().front())) return true;
        }
    }
    return false;
}

bool CommanderBot::State::contact(const BotView& v, Orders& out) {
    // An escort formation owns the next strike while it can field a pair.
    if (v.tick() < next_contact || (can_escort && v.ally() >= sim::MAX_PLAYERS && !sealed)) return false;
    std::vector<const AntView*> targets;
    for (const auto& e : v.others()) {
        if (!e.hp || e.team == v.ally() || v.powerup_at(e.tile) || e.state == sim::UnitState::EnteringBase ||
            on_mound(v.grid(), e.tile)) continue;
        // Phase 20: an empty enemy Worker at a shared pile is not worth a harvester's time.
        if (!params.team_worker_fights && team_on(v) && e.type == Type::Worker && !e.holding) continue;
        targets.push_back(&e);
    }
    std::stable_sort(targets.begin(), targets.end(), [](const AntView* a, const AntView* b) {
        if ((a->type == Type::Thief) != (b->type == Type::Thief)) return a->type == Type::Thief;
        return a->hp < b->hp;
    });
    for (const auto* e : targets) {
        std::vector<uint32_t> ids;
        int odds = 0;
        for (const auto& a : v.mine()) {
            if (members[a.id].role != Role::Economy || a.tile.chebyshev_dist(e->tile) > 1 || a.holding || a.carried_points ||
                ledger.rank(ledger.owner(a.id)) > 1 || !a.idle() || v.has_pending_path(a.id)) continue;
            if (ids.size() >= profile.max_ants_per_command) break;
            ids.push_back(a.id);
            odds += strength(a);
        }
        if (ids.empty()) continue;
        for (const auto& a : v.others()) {
            if (a.tile.chebyshev_dist(e->tile) > 2) continue;
            if (a.team != v.ally()) odds -= strength(a);
            else if (!a.holding && !a.carried_points && a.tile.chebyshev_dist(e->tile) <= 1) odds += strength(a);
        }
        if (odds < 0 || (odds == 0 && e->type != Type::Thief && v.ally() >= sim::MAX_PLAYERS)) continue;
        Orders hit;
        hit.attack(ids, e->tile, Priority::Urgent);
        if (issue(v, out, hit.intents().front())) {
            next_contact = v.tick() + 12;
            return true;
        }
    }
    return false;
}

bool CommanderBot::State::claim_adjacent(const BotView& v, Orders& out) {
    // With an active land supply team, leave recruitment to team_supplies.
    if (v.ally() < sim::MAX_PLAYERS && !sealed && !connected && !v.piles().empty()) return false;
    for (const auto& a : v.mine()) {
        if ((!a.idle() && a.state != sim::UnitState::Walking) || a.holding || a.carried_points ||
            ledger.rank(ledger.owner(a.id)) > 1 || v.has_pending_path(a.id) ||
            members[a.id].action != Action::Harvest || members[a.id].retry > v.tick()) continue;
        // Preserve walking harvest orders until an expedition needs a pilot.
        if (!sealed && !connected && !a.idle() && (ledger.owner(a.id) == harvest.id() ||
            !v.piles().empty())) continue;
        for (const auto& p : v.powerups()) {
            const auto tile = std::make_pair(p.tile.x, p.tile.y);
            if (p.standing_ant || a.tile.chebyshev_dist(p.tile) > 2 || p.kind == a.type ||
                claims[tile] > v.tick() || std::any_of(breakouts.begin(), breakouts.end(), [&](const Breakout& r) {
                    return p.tile == r.swimmer || p.tile == r.bomber;
                })) continue;
            if (v.ally() >= sim::MAX_PLAYERS && p.kind != Type::Swimmer && !v.piles().empty() &&
                (escort_opening || long_haul || minefield || ledger.owner(a.id) == harvest.id())) continue;
            const bool swim = p.kind == Type::Swimmer && water && (sealed || connected || crossing.active());
            if (a.type != Type::Worker && !(swim && a.type == Type::Bomber && !minefield)) continue;
            if (!swim && !(p.kind == Type::Combat && demand.fighters) &&
                !(p.kind == Type::Fire && demand.fire) && !(p.kind == Type::Bomber && demand.bombers) &&
                !(p.kind == Type::Thief && demand.thieves && raid.x >= 0)) continue;
            const auto count = std::count_if(v.mine().begin(), v.mine().end(),
                [&](const AntView& other) { return other.type == p.kind; });
            if (count >= (swim ? 4 : 1)) continue;
            Orders order;
            order.pick_up(a.id, p.tile);
            if (!issue(v, out, order.intents().front())) continue;
            claims[tile] = members[a.id].retry = v.tick() + 40;
            return true;
        }
    }
    return false;
}

bool CommanderBot::State::hunt(const BotView& v, Orders& out) {
    const auto& map = *v.map();
    const bool spare_workers = !params.team_worker_fights && team_on(v);
    // Phase 23 (combat_harvest): a Combat Ant may peel off its walk to food for a valuable enemy on its leash.
    const bool leash = leash_on(v);
    const int32_t combat_reach = leash ? std::max<int32_t>(4, static_cast<int32_t>(params.combat_leash)) : 4;
    const AntView* prey = nullptr;
    std::vector<uint32_t> pack;
    int best = 100000;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || e.state == sim::UnitState::EnteringBase || v.powerup_at(e.tile) || on_mound(v.grid(), e.tile)) continue;
        const auto side = map.ant_component(v.seat(), e.tile);
        const auto& enemy_home = map.hill(e.team);
        const bool stranded = side >= 0 && enemy_home.present && map.walking_cost(e.team, e.tile) < 0 &&
            side != map.hill_component(v.seat());
        int enemy = 0, friendly = 0;
        std::vector<const AntView*> ready;
        bool adjacent = false;
        for (const auto& a : v.mine()) {
            const auto d = a.tile.chebyshev_dist(e.tile);
            if (d > 1 && (minefield || ledger.rank(ledger.owner(a.id)) > 1 || flights.count(a.id))) continue;
            if (d > 1 && (side < 0 || map.ant_component(v.seat(), a.tile) != side ||
                d > (stranded ? 8 : a.type == Type::Combat ? combat_reach : 1))) continue;
            // Phase 20: in coordinated team play a Worker leaves an empty enemy Worker alone (team_worker_fights).
            if (spare_workers && a.type != Type::Combat && e.type == Type::Worker && !e.holding) continue;
            const bool intercept = a.type == Type::Combat && d <= 1 && e.type == Type::Thief;
            const auto peel_at = peeled.find(a.id);
            const bool peel = leash && a.type == Type::Combat && a.state == sim::UnitState::Walking &&
                members[a.id].action == Action::Harvest && (peel_at == peeled.end() || v.tick() >= peel_at->second) &&
                (e.holding || e.carried_points || e.type != Type::Worker);
            if (a.holding || a.carried_points || (!a.idle() && !((intercept || peel) && a.takes_orders())) || v.has_pending_path(a.id) ||
                members[a.id].action == Action::Heal || ready.size() >= profile.max_ants_per_command) continue;
            ready.push_back(&a);
            friendly += strength(a);
            adjacent |= d <= 1;
        }
        if (ready.empty()) continue;
        for (const auto& other : v.others()) {
            if (other.team != v.ally() && other.tile.chebyshev_dist(e.tile) <= 3) enemy += strength(other);
        }
        // Phase 20: allied fighters beside the prey join the odds, and their prey goes first.
        const bool joint = team_on(v) && ally_strength(v, e.tile, 1) > 0;
        if (team_on(v)) friendly += ally_strength(v, e.tile, static_cast<int32_t>(params.team_focus_radius));
        if (!adjacent && friendly < enemy) continue;
        const int cost = 10 * centroid(ready).chebyshev_dist(e.tile) + 30 * e.hp -
            (adjacent ? 500 : 0) - (stranded && e.type == Type::Thief ? 60 : 0) - (joint ? 40 : 0);
        if (cost >= best) continue;
        best = cost;
        prey = &e;
        pack.clear();
        for (auto* a : ready) pack.push_back(a->id);
    }
    if (!prey) return false;
    Orders order;
    order.attack(pack, prey->tile, Priority::Urgent, true);
    if (!issue(v, out, order.intents().front())) return false;
    target = prey->id;
    // A peeled Combat Ant walks at its prey now: no second peel click while it does.
    if (leash) {
        for (const auto id : pack) peeled[id] = v.tick() + 60;
        for (auto it = peeled.begin(); it != peeled.end();) it = it->second + 600 < v.tick() ? peeled.erase(it) : std::next(it);
    }
    return true;
}

void CommanderBot::State::update_defense(const BotView& v) {
    const auto& home = v.map()->hill(v.seat());
    if (!home.present || v.game_mode() == sim::GameMode::Kills187) return;
    if (v.score() < last_score && std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.team != v.ally() && e.type == Type::Thief && e.tile.chebyshev_dist(home.raid) <= 2;
    })) {
        ++thefts;
        defend_until = v.tick() + (thefts >= 2 ? 900 : 300);
        next_plan = 0;
    }
    last_score = v.score();

    // Evaluate damage even while another selection owns the next click.
    // Recovery stays latched through knockback and the walk home.
    bool regroup = false;
    int ready = 0;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (m.action == Action::Ignite && m.playbook && v.grid().has_fire_at(m.site)) {
            ++stats.enemy_fires;
            m.playbook = false;
        }
        if (m.action == Action::Plant && m.playbook && v.grid().has_bomb_at(m.site)) {
            ++stats.cutoff_bombs;
            m.playbook = false;
        }
        // Phase 23: the doorway mine is in the ground.
        if (m.action == Action::Plant && base_target.x >= 0 && m.site == base_target && v.grid().has_bomb_at(m.site)) {
            ++stats.base_bombs;
            base_target = Tile{-1, -1};
        }
        if (m.action == Action::Ignite && (v.grid().has_fire_at(m.site) ||
            a.state == sim::UnitState::Knockback || a.state == sim::UnitState::CantGo ||
            (!pending && !v.has_pending_path(a.id) && a.state != sim::UnitState::Walking &&
             a.state != sim::UnitState::PlacingFire))) {
            m.action = Action::Harvest;
            m.retry = next_plan = 0;
        }
        // Phase 21: a meta Bomber thrown or blocked on its way gives the plant up instead of freezing beside a melee.
        if (m.action == Action::Plant && m.role == Role::Economy && params.bomber_meta &&
            (a.state == sim::UnitState::Knockback || a.state == sim::UnitState::CantGo)) {
            m.action = Action::Harvest;
        }
        if (a.type != Type::Combat) continue;
        if (a.hp == 10) m.recovering = false;
        if (a.hp < 10 && v.hill_enterable()) {
            int opponents = 0;
            for (const auto& e : v.others()) {
                if (e.team != v.ally() && e.hp && a.tile.chebyshev_dist(e.tile) <= 3)
                    opponents += strength(e);
            }
            int backup = 0;
            for (const auto& ally : v.mine()) {
                if (ally.id != a.id && ally.type == Type::Combat && ally.tile.chebyshev_dist(a.tile) <= 2)
                    backup += strength(ally) / 3;
            }
            const bool edge = opponents && on_hazard_edge(v.grid(), a.tile, a.type);
            m.recovering |= a.hp <= 3 || (a.hp <= 6 && opponents >= strength(a) + backup) || (edge && a.hp <= 8);
        }
        regroup |= m.recovering && m.role == Role::Assault;
        if (!m.recovering && !a.holding && !a.carried_points && a.takes_orders()) ++ready;
    }
    if (regroup && ready < 2) {
        phase = SquadPhase::Withdraw;
        target = 0;
        for (const auto& a : v.mine()) {
            auto& m = members[a.id];
            if (a.type == Type::Combat && m.role == Role::Assault) m.recovering = true;
        }
    }
    if (can_escort && ready < 2 && (v.ally() >= sim::MAX_PLAYERS || opening_crew > 4)) next_plan = 0;
    can_escort = ready >= 2;
}

bool CommanderBot::State::repair(const BotView& v, Orders& out) {
    if (!repairing) return false;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (m.role != Role::Fire || a.type != Type::Fire || !a.takes_orders() || a.holding ||
            a.carried_points || m.action != Action::Harvest || v.has_pending_path(a.id)) continue;
        for (const auto t : east_tiles(v.map()->hill(v.seat()))) {
            if (!bomb_ground(v.grid(), t)) continue;
            if (t == a.tile) {
                if (!a.idle()) continue;
                for (int dy : {0, -1, 1}) {
                    Tile step{t.x + 1, t.y + dy};
                    if (!bomb_ground(v.grid(), step)) continue;
                    Orders aside;
                    aside.move({a.id}, step, Priority::Urgent);
                    if (issue(v, out, aside.intents().front())) return true;
                }
            } else if (cast(v, out, a, m, t, Action::Ignite)) return true;
        }
    }
    return false;
}

namespace {

constexpr sim::TileCoord around[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};

// An enemy that keeps its tile long enough to be aimed at: a bite, a blow, a stun.
bool planted(const AntView& e) {
    using S = sim::UnitState;
    return e.hp && e.type != sim::AntType::Swimmer && e.state != S::Walking && e.state != S::Knockback &&
        e.state != S::Drowning && e.state != S::Dead && e.state != S::EnteringBase && e.state != S::Infiltrating &&
        e.state != S::Swimming && e.state != S::DivingInWater && e.state != S::ExitingWater;
}

bool drowns(const sim::Grid& grid, const AntView& e, sim::TileCoord stand, sim::AntType striker) {
    const auto shot = kill_shot(grid, e.tile, e.hp, e.type, stand, striker);
    return shot.kind == KillKind::Water && !grid.get_cell(shot.land).has_completed_bridge();
}

}  // namespace

CommanderBot::State::Tile CommanderBot::State::drown_stand(const BotView& v, const AntView& a, const AntView& e) const {
    const auto& grid = v.grid();
    Tile best{-1, -1};
    int distance = 1000;
    for (const auto d : around) {
        const Tile s{e.tile.x + d.x, e.tile.y + d.y};
        if (!grid.in_bounds(s) || on_mound(grid, s) || v.powerup_at(s) || is_hazard_tile(grid, s, a.type)) continue;
        if (s != a.tile && (!MapInfo::walkable(grid, v.seat(), s, v.walk_context()) ||
            std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) { return o.tile == s; }) ||
            std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) { return o.tile == s; }))) continue;
        if (!drowns(grid, e, s, a.type)) continue;
        // Never stand where another enemy's blow would throw this ant into water.
        bool exposed = false;
        for (const auto& o : v.others()) {
            if (a.type == Type::Swimmer || o.team == v.ally() || !o.hp || o.id == e.id || o.tile.chebyshev_dist(s) != 1) continue;
            const auto flight = knock_flight(grid, s, o.tile, knock_range(o.type));
            exposed = exposed || (flight.flies && grid.terrain_class_at(flight.land) == sim::movement::kTerrainWater &&
                !grid.get_cell(flight.land).has_completed_bridge());
        }
        if (exposed) continue;
        const int dist = a.tile.chebyshev_dist(s);
        if (dist < distance) {
            distance = dist;
            best = s;
        }
    }
    return best;
}

bool CommanderBot::State::drown(const BotView& v, Orders& out, const std::vector<const AntView*>& fighters) {
    // A blow from the land side throws a non-Swimmer into water and drowns it at
    // any HP. Strike from such a tile at once, or step onto one first.
    const auto& grid = v.grid();
    const AntView* mover = nullptr;
    const AntView* prey = nullptr;
    Tile stand{-1, -1};
    int best = 1 << 30;
    for (const auto* a : fighters) {
        if (!a->takes_orders() || a->holding || a->carried_points) continue;
        for (const auto& e : v.others()) {
            if (e.team == v.ally() || !planted(e) || v.powerup_at(e.tile) || on_mound(grid, e.tile)) continue;
            const int d = a->tile.chebyshev_dist(e.tile);
            if (d > 6) continue;
            if (d == 1 && drowns(grid, e, a->tile, a->type)) {
                Orders blow;
                blow.attack({a->id}, e.tile, Priority::Urgent);
                if (!issue(v, out, blow.intents().front())) continue;
                target = e.id;
                aim = Aim{};
                ++stats.drown_strikes;
                return true;
            }
            const Tile s = drown_stand(v, *a, e);
            // Only a one-step correction: longer walks rarely arrive before the
            // victim moves and cost the squad its click (Phase 16, 187 duels).
            if (s.x < 0 || a->tile.chebyshev_dist(s) > static_cast<int>(params.drown_aim_tiles)) continue;
            const int cost = 10 * a->tile.chebyshev_dist(s) + e.hp - (e.holding ? 5 : 0);
            if (cost >= best) continue;
            best = cost;
            mover = a;
            prey = &e;
            stand = s;
        }
    }
    if (!mover) return false;
    // Already on its way to the same tile: leave the walk alone.
    if (aim.ant == mover->id && aim.enemy == prey->id && aim.stand == stand && v.tick() < aim.until &&
        mover->state == sim::UnitState::Walking) return false;
    Orders step;
    step.move({mover->id}, stand, Priority::Urgent);
    if (!issue(v, out, step.intents().front())) return false;
    aim = Aim{mover->id, prey->id, stand, v.tick() + 80};
    ++stats.drown_aims;
    return true;
}

bool CommanderBot::State::pursue(const BotView& v, Orders& out, const std::vector<const AntView*>& fighters) {
    const AntView* prey = nullptr;
    int32_t best = 100000;
    // Phase 23: on the leash the squad only strikes what came near it.
    const bool leash = leash_on(v) && v.tick() >= defend_until;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || e.state == sim::UnitState::Knockback ||
            e.state == sim::UnitState::EnteringBase || e.state == sim::UnitState::Drowning) continue;
        if (plan.goal == ColonyGoal::Defend && e.tile.chebyshev_dist(v.map()->hill(v.seat()).raid) > 14) continue;
        // Phase 23.1: on the leash an enemy on a power-up hat (it cannot be hurt there) is no prey.
        if (leash && (on_mound(v.grid(), e.tile) || v.powerup_at(e.tile))) continue;
        // Knockback can split the formation. Retarget from the nearest
        // available escort, giving a carrier a six-tile head start.
        int distance = 10000;
        for (const auto* a : fighters) {
            if (a->takes_orders()) distance = std::min(distance, a->tile.chebyshev_dist(e.tile));
        }
        if (leash && distance > static_cast<int>(params.combat_leash)) continue;
        const int joint = team_on(v) && ally_strength(v, e.tile, 1) > 0 ? 40 : 0;   // Phase 20: the ally's victim first
        const int cost = (attacking_squad(e.id, fighters) ? -10000 : 0) + 10 * distance + 20 * e.hp - (e.holding ? 60 : 0) - joint;
        if (cost < best) {
            best = cost;
            prey = &e;
        }
    }
    if (!prey) {
        if (leash) phase = SquadPhase::Assemble;
        else if (v.others().empty() || plan.goal == ColonyGoal::Defend) phase = SquadPhase::Withdraw;
        return false;
    }
    std::vector<uint32_t> pack;
    // A blow interrupts the victim. Leave moving ants on their current
    // opponents while the ready group focuses a fresh target.
    for (const auto* a : fighters) {
        if (!a->takes_orders() || (!a->idle() && a->tile.chebyshev_dist(prey->tile) > 5)) continue;
        // Phase 23.1: on the leash each fighter answers only for prey on its own leash; a mate across the map stays on food.
        if (leash && a->tile.chebyshev_dist(prey->tile) > static_cast<int>(params.combat_leash)) continue;
        pack.push_back(a->id);
    }
    if (pack.size() < 2) {
        // Phase 16: a ready fighter never stands while the rest of the squad works.
        // It strikes the nearest enemy close to it, otherwise it joins the busiest mate.
        const AntView* spare = nullptr;
        for (const auto* a : fighters) if (a->takes_orders() && a->idle() && !spare) spare = a;
        if (!spare) return false;
        const AntView* foe = nullptr;
        int reach = static_cast<int>(leash ? std::min(params.rejoin_reach, params.combat_leash) : params.rejoin_reach) + 1;
        for (const auto& e : v.others()) {
            if (e.team == v.ally() || !e.hp || e.state == sim::UnitState::Knockback || e.state == sim::UnitState::EnteringBase ||
                e.state == sim::UnitState::Drowning || v.powerup_at(e.tile) || on_mound(v.grid(), e.tile)) continue;
            const int d = spare->tile.chebyshev_dist(e.tile);
            if (d < reach) {
                reach = d;
                foe = &e;
            }
        }
        Orders order;
        if (foe) order.attack({spare->id}, foe->tile, Priority::Urgent, true);
        else {
            const AntView* mate = nullptr;
            for (const auto* a : fighters) if (!a->idle() && (!mate || a->tile.chebyshev_dist(prey->tile) < mate->tile.chebyshev_dist(prey->tile))) mate = a;
            if (!mate || mate->tile.chebyshev_dist(spare->tile) <= 3) return false;
            order.move({spare->id}, mate->tile);
        }
        if (!issue(v, out, order.intents().front())) return false;
        if (foe) target = foe->id;
        ++stats.idle_rejoins;
        return true;
    }
    // Phase 23: on the leash a pack already walking at this prey keeps its walk; the clicks go to food instead.
    if (leash && prey->id == target && std::none_of(fighters.begin(), fighters.end(), [&](const AntView* a) {
        return std::find(pack.begin(), pack.end(), a->id) != pack.end() && a->idle();
    })) return false;
    Orders follow;
    follow.attack(pack, prey->tile, Priority::Urgent, true);
    if (!issue(v, out, follow.intents().front())) return false;
    target = prey->id;
    return true;
}

bool CommanderBot::State::combat(const BotView& v, Orders& out) {
    std::vector<uint32_t> pack;
    std::vector<const AntView*> fighters;
    const bool brawl = v.game_mode() == sim::GameMode::Kills187;
    for (const auto& a : v.mine()) {
        if (members[a.id].role != Role::Assault) continue;
        if (members[a.id].recovering) continue;
        if (members[a.id].action == Action::Heal || a.holding || a.carried_points) {
            continue;
        }
        // Phase 23: a Combat Ant with no enemy on its leash is on food, not in the squad.
        if (squad_free(v, a)) continue;
        fighters.push_back(&a);
        pack.push_back(a.id);
    }
    if (pack.empty()) {
        phase = SquadPhase::Assemble;
        return false;
    }
    // A fighter walking to its knockback tile keeps that walk.
    if (aim.ant && v.tick() < aim.until) {
        fighters.erase(std::remove_if(fighters.begin(), fighters.end(), [&](const AntView* a) { return a->id == aim.ant; }), fighters.end());
        pack.erase(std::remove(pack.begin(), pack.end(), aim.ant), pack.end());
        if (pack.empty()) return false;
    }
    const auto& home = v.map()->hill(v.seat());
    const Tile lead = fighters.front()->tile;
    if (!brawl && plan.goal == ColonyGoal::Defend && pack.size() == 1 && phase != SquadPhase::Withdraw) {
        for (const auto& e : v.others()) {
            if (!e.hp || e.team == v.ally() || e.tile.chebyshev_dist(home.raid) > 8 ||
                (e.type != Type::Thief && lead.chebyshev_dist(e.tile) > 3)) continue;
            if (target == e.id && !fighters.front()->idle() && lead.chebyshev_dist(e.tile) > 1) return false;
            Orders strike;
            strike.attack(pack, e.tile, Priority::Urgent, true);
            if (issue(v, out, strike.intents().front())) {
                target = e.id;
                return true;
            }
        }
    }
    // Phase 23 (combat_harvest): the squad is only the Combat Ants an enemy came near. They strike it where they stand
    // (no rally walk, no walk home); a lone one is left to the hunt and the engine's reflex, and goes back to food after.
    if (!brawl && leash_on(v) && fighters.front()->type == Type::Combat && v.tick() >= defend_until) {
        if (pack.size() < 2) {
            phase = SquadPhase::Assemble;
            return false;
        }
        phase = SquadPhase::Engage;
        return pursue(v, out, fighters);
    }
    const bool duel = brawl && fighters.size() == 1;
    if (pack.size() < 2 && !duel) phase = SquadPhase::Withdraw;
    if (v.tick() < march_again && (phase != SquadPhase::Move ||
        std::none_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
            return e.team != v.ally() && lead.chebyshev_dist(e.tile) <= 4;
        }))) return false;
    const auto move = [&](Tile t) {
        Orders order;
        order.move(pack, t);
        if (!issue(v, out, order.intents().front())) return false;
        march_again = v.tick() + 60;
        return true;
    };
    if (phase == SquadPhase::Withdraw) {
        if (home.present && lead.chebyshev_dist(queue_of(v)) > 4 && !move(queue_of(v))) return false;
        phase = SquadPhase::Assemble;
        target = 0;
        return !out.intents().empty();
    }

    const FightPlanTask::Params fight;
    if (!brawl && fighters.front()->type != Type::Combat && !v.piles().empty() && std::none_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.team != v.ally() && (e.tile.chebyshev_dist(lead) <= recruit_reach(tactics.plan) ||
            (escort.x >= 0 && escort.chebyshev_dist(e.tile) <= 5));
    })) return false;
    if (!brawl && fighters.front()->type == Type::Combat && phase == SquadPhase::Engage) {
        return pursue(v, out, fighters);
    }
    for (const auto* a : fighters) {
        if (a->tile.chebyshev_dist(lead) > fight.contact) {
            if (phase != SquadPhase::Assemble || rally.x < 0) rally = lead;
            phase = SquadPhase::Assemble;
            return move(rally);
        }
    }
    rally = Tile{-1, -1};
    if (phase == SquadPhase::Assemble) phase = SquadPhase::Move;
    const AntView* victim = nullptr;
    const auto center = centroid(fighters);
    int best = 100000;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || v.powerup_at(e.tile) || v.grid().get_cell(e.tile).base_owner_team != 255) continue;
        if (plan.goal == ColonyGoal::Defend && e.tile.chebyshev_dist(home.entrance) > recruit_reach(tactics.plan)) continue;
        const Tile anchor = plan.goal == ColonyGoal::Defend ? home.entrance : lead;
        if (attacking_squad(e.id, fighters)) {
            victim = &e;
            break;
        }
        int cost = brawl ? 10 * center.chebyshev_dist(e.tile) + 30 * e.hp : anchor.chebyshev_dist(e.tile);
        if (!brawl && team_on(v) && ally_strength(v, e.tile, 1) > 0) cost -= 3;   // Phase 20: the ally's victim first
        if (!brawl && e.id == target && cost <= fight.contact) {
            victim = &e;
            best = -1;
            continue;
        }
        if (cost < best) {
            victim = &e;
            best = cost;
        }
    }
    if (!victim) {
        phase = SquadPhase::Withdraw;
        return false;
    }
    // Phase 20: never dive one against two while an allied fighter is near; fight beside it.
    if (!brawl && team_on(v) && team_focus(v, out, fighters, *victim)) return true;
    const int32_t distance = lead.chebyshev_dist(victim->tile);
    if (brawl && distance > fight.contact && victim->state == sim::UnitState::Walking) {
        const Tile approach{center.x + (victim->tile.x - center.x) / 2, center.y + (victim->tile.y - center.y) / 2};
        if (approach != center && move(approach)) return true;
    }
    if (!brawl && distance > fight.engage && fighters.front()->type != Type::Combat) {
        // Stage short of the target, then check cohesion again before committing.
        const Tile approach{victim->tile.x + (lead.x - victim->tile.x) * 3 / distance,
                            victim->tile.y + (lead.y - victim->tile.y) * 3 / distance};
        if (!move(approach)) return false;
        target = victim->id;
        phase = SquadPhase::Move;
        return true;
    }

    // FightPlan may suggest a focus target or pull, never recruit outside this pack.
    if (!brawl && fighters.front()->type != Type::Combat && !attacking_squad(victim->id, fighters)) {
        AntLedger local;
        for (const auto& a : v.mine()) if (members[a.id].role != Role::Assault) local.claim(a.id, 2);
        local.set_rank(2, 10);
        Orders suggestions;
        TaskContext context{v, suggestions, local, profile, *v.map(), v.seat()};
        FightPlanTask contact(3, tactics);
        contact.step(context);
        for (const auto& in : suggestions.intents()) {
            if (in.command.type != sim::CommandType::GroupAttack) {
                phase = SquadPhase::Withdraw;
                return false;
            }
            for (const auto& e : v.others()) {
                if (e.tile == Tile{in.command.tile_x, in.command.tile_y}) victim = &e;
            }
            break;
        }
    }
    // A member already swinging or in hit stun still counts toward assembly.
    // Only issue to the ready group. Never peel a lone ant off a larger pack.
    pack.clear();
    for (const auto* a : fighters) if (a->takes_orders()) pack.push_back(a->id);
    if (pack.empty() || (pack.size() == 1 && !duel)) return false;
    Orders strike;
    strike.attack(pack, victim->tile);
    if (!issue(v, out, strike.intents().front())) return false;
    phase = SquadPhase::Engage;
    target = victim->id;
    return true;
}

bool CommanderBot::State::cast(const BotView& v, Orders& out, const AntView& a, Member& m, Tile site, Action action) {
    // Raid clicks name a mound, not an adjacent construction tile.
    if (site.x < 0 || (action != Action::Raid && cast_threatened(v, a, site))) {
        m.action = Action::Harvest;
        return false;
    }
    Orders order;
    order.special(a.id, site);
    if (!issue(v, out, order.intents().front())) return false;
    m.action = action;
    m.site = site;
    m.retry = v.tick() + profile.reaction_delay + 40;
    return true;
}

bool CommanderBot::State::release_thief(const BotView& v, Orders& out, const AntView& a, Member& m) {
    m.role = Role::Economy;
    m.action = Action::Harvest;
    m.retry = 0;
    for (const auto& p : v.powerups()) {
        if (p.standing_ant || p.tile.chebyshev_dist(a.tile) > 1 ||
            (p.kind != Type::Swimmer && p.kind != Type::Bomber && p.kind != Type::Fire)) continue;
        Orders order;
        order.pick_up(a.id, p.tile);
        if (issue(v, out, order.intents().front())) return true;
    }
    return false;
}

bool CommanderBot::State::thief(const BotView& v, Orders& out, const AntView& a, Member& m) {
    if (!raid_open(v, a)) return release_thief(v, out, a, m);
    if (m.action == Action::Raid) {
        m.action = Action::Harvest;
        m.retry = v.tick() + 100;
        return false;
    }
    const auto& hill = v.map()->hill(leader);
    for (const auto& t : {hill.entrance, hill.raid, hill.mouth}) {
        if (cast(v, out, a, m, t, Action::Raid)) return true;
    }
    return false;
}

bool CommanderBot::State::firefighter(const BotView& v, Orders& out, const AntView& a, Member& m) {
    if (repairing) return false;
    if (plan.goal == ColonyGoal::Breach) {
        return cast(v, out, a, m, v.grid().has_fire_at(fire) ? fire : Tile{-1, -1}, Action::Extinguish);
    }
    if (burn.x < 0 || fire != burn) return cast(v, out, a, m, bomb_ground(v.grid(), fire) ? fire : Tile{-1, -1}, Action::Ignite);
    // Phase 18: light the first burn site (scan_sites: open ground that leaves our own trips
    // alone) that no enemy is about to reach. Otherwise walk up to the best one and wait there.
    // Phase 19: a site on the enemy's half waits for the escort or a clear route (fire_covered).
    bool uncovered = false;
    for (const Tile t : sites.burns) {
        if (!site_ok(v, t) || cast_threatened(v, a, t)) continue;
        if (!fire_covered(v, a, t)) {
            uncovered = true;
            continue;
        }
        if (!cast(v, out, a, m, t, Action::Ignite)) return false;
        burn = fire = t;
        m.playbook = true;
        return true;
    }
    if (uncovered || !fire_covered(v, a, burn)) return fire_hold(v, out, a, m);
    m.action = Action::Harvest;
    const int32_t d = a.tile.chebyshev_dist(burn);
    if (d <= 6 || !a.idle() || v.has_pending_path(a.id)) return false;
    const Tile stage{burn.x + (a.tile.x - burn.x) * 5 / d, burn.y + (a.tile.y - burn.y) * 5 / d};
    Orders walk;
    walk.move({a.id}, stage);
    if (!issue(v, out, walk.intents().front())) return false;
    m.retry = v.tick() + 100;
    return true;
}

bool CommanderBot::State::swimmer(const BotView& v, Orders& out, const AntView& a, Member& m) {
    return cast(v, out, a, m, bridge, Action::Bridge);
}

bool CommanderBot::State::bomber(const BotView& v, Orders& out, const AntView& a, Member& m) {
    if (m.action == Action::Return) {
        m.action = Action::Harvest;
        return false;
    }
    if (m.action == Action::Plant) {
        const auto& home = v.map()->hill(v.seat());
        if (!home.present || a.tile.chebyshev_dist(queue_of(v)) <= 2) {
            m.action = Action::Harvest;
            return false;
        }
        Orders back;
        back.move({a.id}, queue_of(v));
        if (!issue(v, out, back.intents().front())) return false;
        m.action = Action::Return;
        return true;
    }
    if (m.action == Action::GoToSite && m.site != mine) {
        m.action = Action::Harvest;
        return false;
    }
    m.action = Action::Harvest;
    if (mine.x < 0 || (!bomb_ground(v.grid(), mine) && !v.grid().has_bomb_at(mine))) return false;
    // Phase 18: a cut site is open ground that leaves our own trips alone (scan_sites).
    const bool cutting = cut.x >= 0 && mine == cut;
    if (cutting && !site_ok(v, cut)) return false;
    if (std::abs(a.tile.x - mine.x) + std::abs(a.tile.y - mine.y) == 1) {
        if (!cast(v, out, a, m, mine, Action::Plant)) return false;
        m.playbook = cutting;
        return true;
    }
    Tile best{-1, -1};
    int32_t distance = 1000000;
    for (int32_t y = -1; y <= 1; ++y) {
        for (int32_t x = -1; x <= 1; ++x) {
            const Tile t{mine.x + x, mine.y + y};
            if (std::abs(x) + std::abs(y) != 1 || !bomb_ground(v.grid(), t) || v.map()->walking_cost(v.seat(), t) < 0) continue;
            if (a.tile.chebyshev_dist(t) < distance) {
                best = t;
                distance = a.tile.chebyshev_dist(t);
            }
        }
    }
    if (best.x < 0) return false;
    Orders walk;
    walk.move({a.id}, best);
    if (!issue(v, out, walk.intents().front())) return false;
    m.action = Action::GoToSite;
    m.site = mine;
    return true;
}

bool CommanderBot::State::pickup(const BotView& v, Orders& out) {
    if (long_haul) {
        // A ring of tokens can block a central Thief. Follow the first
        // pickup with its neighbour before releasing the ant to harvest.
        for (const auto& a : v.mine()) {
            if (!a.idle() || a.holding || a.type == Type::Thief || assignment(a.id) != Role::Economy) continue;
            for (const auto& p : v.powerups()) {
                if (p.kind != Type::Thief || p.standing_ant || a.tile.chebyshev_dist(p.tile) > 1) continue;
                Orders order;
                order.pick_up(a.id, p.tile);
                if (issue(v, out, order.intents().front())) return true;
            }
        }
    }
    const PowerUpView* choice = nullptr;
    const AntView* worker = nullptr;
    int32_t distance = 1000000;
    for (const auto& p : v.powerups()) {
        if (!escort_opening && p.kind == Type::Combat && defend_until <= v.tick() && earliest_enemy_contact_ticks(v, p.tile, 60) > 60 &&
            !std::any_of(zones.begin(), zones.end(), [](const auto& entry) {
                return entry.second.frontier || entry.second.opposition > 0;
            })) continue;
        // Phase 18: outside the Raid playbook, Combat hats wait for an actual fight.
        if (params.playbooks && book != Playbook::Raid && p.kind == Type::Combat && !escort_opening && !contested &&
            defend_until <= v.tick()) continue;
        const bool cutter = params.playbooks && book == Playbook::Cutoff && p.kind == Type::Bomber;
        const bool disarm = cutter || (p.kind == Type::Bomber && mine.x >= 0 && v.grid().has_bomb_at(mine));
        // Phase 21: on open ground too, take a near Bomber hat while we have none.
        const bool meta_hat = bomber_hat(v, p);
        // When every pile is a long trip, raid as soon as there is a bank to contest.
        const bool opportunist = style == CommanderStyle::Thief && !escort_opening && !crossing.active();
        const bool steal = p.kind == Type::Thief && (long_haul || opportunist || plan.goal == ColonyGoal::Endgame) && raid.x >= 0;
        if (p.kind != Type::Fire && p.kind != Type::Swimmer && p.kind != Type::Combat && !disarm && !steal && !meta_hat) continue;
        if ((!long_haul && pickup_after[p.kind] > v.tick()) || p.standing_team != 255 || (p.kind == Type::Swimmer && islands.channels().empty()) ||
            (p.kind == Type::Fire && fire.x < 0 && raid.x < 0)) continue;
        if (std::count_if(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.type == p.kind;
        }) >= (p.kind == Type::Swimmer ? 4 : p.kind == Type::Combat ? (v.ally() < sim::MAX_PLAYERS ? 3 : 2) : 1)) continue;
        if (long_haul && std::any_of(members.begin(), members.end(), [&](const auto& m) {
            return m.second.retry > v.tick() && m.second.site.chebyshev_dist(p.tile) <= 2;
        })) continue;
        for (const auto& a : v.mine()) {
            if ((long_haul || crossing.active()) && (v.has_pending_path(a.id) || v.tick() < members[a.id].retry)) continue;
            if (assignment(a.id) != Role::Economy || a.type != Type::Worker || !a.idle() || a.holding || members[a.id].role != Role::Economy ||
                members[a.id].action != Action::Harvest || a.tile.chebyshev_dist(p.tile) >= distance) continue;
            distance = a.tile.chebyshev_dist(p.tile);
            worker = &a;
            choice = &p;
        }
    }
    if (!worker) return false;
    Orders order;
    order.pick_up(worker->id, choice->tile);
    if (!issue(v, out, order.intents().front())) {
        if (v.tick() >= next_focus) pickup_after[choice->kind] = v.tick() + params.cadence;
        return false;
    }
    const auto tiles = static_cast<uint64_t>(distance);
    if (long_haul) members[worker->id].site = choice->tile;
    if (long_haul || crossing.active()) members[worker->id].retry = v.tick() + 120 + tiles * 12;
    pickup_after[choice->kind] = v.tick() + profile.reaction_delay + tiles * 5 + 20;
    if (bomber_hat(v, *choice)) ++stats.bomber_hats;
    return true;
}

}  // namespace ants::ai
