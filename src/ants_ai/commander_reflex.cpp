// Contact reflexes: hits we took, retaliation, adjacent strikes, hat claims and the hunt.
#include "commander_state.hpp"

#include <algorithm>
#include <tuple>

#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/knock.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_util::centroid;
using commander_util::power;

void CommanderBot::State::observe_hits(const BotView& v) {
    for (auto it = struck.begin(); it != struck.end();) {
        if (it->second.until <= v.tick()) it = struck.erase(it);
        else ++it;
    }
    for (auto it = rescue_crises.begin(); it != rescue_crises.end();) {
        const uint32_t aid = it->first;
        const auto vit = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
        if (it->second.until <= v.tick() || vit == v.mine().end() || !vit->hp || vit->hp == 10) {
            it = rescue_crises.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& hit : tactics.memory.hits()) {
        const auto prev = previous_tiles.find(hit.ant);
        if (!hit.hp_now || prev == previous_tiles.end()) continue;
        const auto rank = [&](const AntView& e) {
            return std::make_tuple(e.state != sim::UnitState::Attacking, e.type != Type::Combat,
                blows_to_kill(e.hp, blow_damage(hit.type)), e.tile.chebyshev_dist(prev->second), e.id);
        };
        const AntView* best = nullptr;
        for (const AntView* e : enemies(v)) {
            if (e->tile.chebyshev_dist(prev->second) > 2) continue;
            if (!best || rank(*e) < rank(*best)) best = e;
        }
        if (best) {
            struck[hit.ant] = {best->id, v.tick() + 40 + profile.reaction_delay};
            if (params.peel_defense) {
                rescue_crises[hit.ant] = {best->id, v.tick() + 48u};
                auto& mem = members[hit.ant].memory;
                if (mem.last_hit_tick && v.tick() <= mem.last_hit_tick + 60) {
                    if (mem.recent_hits < 255) ++mem.recent_hits;
                } else {
                    mem.recent_hits = 1;
                }
                mem.last_hit_tick = v.tick();
            }
        }
    }
    // Phase 26.5: track predicted Knockback landing tiles when an enemy enters UnitState::Knockback.
    for (auto it = enemy_flights.begin(); it != enemy_flights.end();) {
        const uint32_t eid = it->first;
        const bool still_flying = std::any_of(enemies(v).begin(), enemies(v).end(), [eid](const AntView* e) {
            return e->id == eid && e->state == sim::UnitState::Knockback;
        });
        if (!still_flying || v.tick() > it->second.seen + 35u) it = enemy_flights.erase(it);
        else ++it;
    }
    if (v.has_grid()) {
        for (const AntView* e : enemies(v)) {
            if (e->state != sim::UnitState::Knockback || enemy_flights.count(e->id) != 0) continue;
            const auto pit = previous_enemy_tiles.find(e->id);
            const Tile origin = pit != previous_enemy_tiles.end() ? pit->second : e->tile;
            const AntView* striker = nullptr;
            for (const auto& a : v.mine()) {
                if (a.tile.chebyshev_dist(origin) <= 1 &&
                    (!striker || (a.state == sim::UnitState::Attacking && striker->state != sim::UnitState::Attacking) ||
                     (a.type == Type::Combat && striker->type != Type::Combat))) {
                    striker = &a;
                }
            }
            Tile land = e->tile;
            if (striker) {
                const KnockFlight fl = knock_flight(v.grid(), origin, striker->tile, knock_range(striker->type));
                if (fl.flies) land = fl.land;
            } else if (e->tile != origin) {
                const int32_t dx = e->tile.x > origin.x ? 1 : (e->tile.x < origin.x ? -1 : 0);
                const int32_t dy = e->tile.y > origin.y ? 1 : (e->tile.y < origin.y ? -1 : 0);
                const Tile fake_striker{origin.x - dx, origin.y - dy};
                const KnockFlight fl = knock_flight(v.grid(), origin, fake_striker, 4);
                if (fl.flies) land = fl.land;
            }
            enemy_flights[e->id] = FlightTrack{land, v.tick()};
        }
    }
    previous_tiles.clear();
    for (const auto& a : v.mine()) previous_tiles.emplace(a.id, a.tile);
    previous_enemy_tiles.clear();
    for (const AntView* e : enemies(v)) previous_enemy_tiles.emplace(e->id, e->tile);
}

bool CommanderBot::State::attacking_squad(uint32_t enemy, const std::vector<const AntView*>& fighters) const {
    return std::any_of(fighters.begin(), fighters.end(), [&](const AntView* a) {
        const auto it = struck.find(a->id);
        return it != struck.end() && it->second.enemy == enemy;
    });
}

bool CommanderBot::State::retaliate(const BotView& v, Orders& out) {
    const auto& home = v.map()->hill(v.seat());
    for (const auto& a : v.mine()) {
        const auto it = struck.find(a.id);
        if (it == struck.end() || pilot(a.id) || a.id == reset_ant || !a.takes_orders()) continue;
        auto& m = members[a.id];
        const bool carrying = a.holding || a.carried_points > 0;
        const bool dribble_break = params.peel_defense && m.memory.recent_hits >= 2;
        // Never re-click an ant actively walking away in a protected retreat, unless healthy (>=6 HP) and jumped at melee.
        const bool melee_self_def = params.peel_defense && a.hp >= 6 &&
            any_enemy(v, [&](const AntView& e) { return e.id == it->second.enemy && a.tile.chebyshev_dist(e.tile) <= 1; });
        if ((params.peel_defense || params.chase_leash) && !a.idle() && v.tick() < m.memory.retreat_until &&
            !dribble_break && !melee_self_def)
            continue;
        if (!params.peel_defense) {
            if (carrying || m.recovering || m.action == Action::Heal) continue;
        } else {
            if (m.action == Action::Heal && !dribble_break) continue;
            if (m.recovering && !dribble_break) continue;
            if (carrying) {
                const bool bank_now = home.present && !fire_caged && a.tile.chebyshev_dist(home.entrance) <= 4;
                const bool multi_rush = rushing(v) && rushers.size() >= 2u;
                const bool is_team = v.ally() < sim::MAX_PLAYERS;
                const bool emergency = is_team ? (fire_caged || dribble_break)
                                               : (multi_rush || fire_caged || dribble_break || a.hp <= m.retreat_hp);
                if (bank_now || !emergency) continue;
            }
        }
        for (const AntView* hostile : enemies(v)) {
            const auto& e = *hostile;
            if (e.id != it->second.enemy || ant_submerged(v, e)) continue;
            const int32_t helper_r = params.peel_defense ? 2 : 1;
            const bool include_carriers = params.peel_defense && (rushing(v) || fire_caged);
            int odds = power(a);
            for (const auto& mate : v.mine()) {
                const int32_t dm = mate.tile.chebyshev_dist(e.tile);
                if (mate.id == a.id || dm > helper_r) continue;
                if (dm == 2 && mate.type != Type::Combat && mate.state != sim::UnitState::Attacking && !rushing(v)) continue;
                if (!include_carriers && (mate.holding || mate.carried_points)) continue;
                odds += power(mate);
            }
            for (const auto& other : v.others()) {
                const int gap = other.tile.chebyshev_dist(e.tile);
                if (other.team != v.ally() && gap <= 2) odds -= power(other);
                if (other.team == v.ally() && gap <= 1 && (include_carriers || (!other.holding && !other.carried_points)))
                    odds += power(other);
            }
            const bool single_or_kill = e.hp <= blow_damage(a.type) ||
                (a.hp >= 4 && enemy_strength(v, a.tile, 2) <= power(a) + 6);
            const bool counter_dribble = dribble_break && single_or_kill && a.tile.chebyshev_dist(e.tile) <= 1 &&
                                         (!home.present || a.tile.chebyshev_dist(home.entrance) > 5) &&
                                         !on_mound(v.grid(), e.tile) && !v.powerup_at(e.tile);
            const bool shore_bad = params.shore_safety && a.type != Type::Swimmer && e.hp > blow_damage(a.type) &&
                                   odds <= 4 && self_drown_exposed(v, a, a.tile, 2);
            const bool hill_bad = params.chase_leash &&
                ((m.memory.shun_enemy == e.id && v.tick() < m.memory.shun_until) ||
                 near_enemy_hill_danger(v, a, &e));
            Orders reply;
            bool retreating = false;
            const bool deep_retreat = (v.ally() < sim::MAX_PLAYERS)
                ? (a.hp <= 4)
                : (a.type != Type::Combat || a.hp <= 6);
            if (!hill_bad && !fire_tile_blocked(v, a, e.tile) && (counter_dribble || (odds >= 0 && !shore_bad)) && !on_mound(v.grid(), e.tile) && !v.powerup_at(e.tile)) {
                reply.attack({a.id}, e.tile, Priority::Urgent);
            } else {
                retreating = true;
                Tile dest = queue_of(v);
                if (params.peel_defense) {
                    if (deep_retreat && home.present && v.hill_enterable() && !fire_caged && can_reach_home(v, a))
                        dest = home.entrance;
                    else if (params.shore_safety && shore_bad) {
                        const Tile safe = safe_shore_tile(v, a);
                        if (safe.x >= 0) dest = safe;
                    }
                }
                reply.move({a.id}, dest, Priority::Urgent);
            }
            if (issue(v, out, reply.intents().front())) {
                if (retreating && params.peel_defense && deep_retreat) {
                    m.memory.retreat_until = v.tick() + 40;
                    struck.erase(it);
                }
                if (counter_dribble) {
                    m.recovering = false;
                    m.memory.recent_hits = 0;
                }
                return true;
            }
        }
    }
    return false;
}

bool CommanderBot::State::contact(const BotView& v, Orders& out) {
    // An escort formation owns the next strike while it can field a pair.
    if (v.tick() < next_contact || (can_escort && v.ally() >= sim::MAX_PLAYERS && !sealed)) return false;
    std::vector<const AntView*> targets;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!threat_ok(v, e, kTargetable)) continue;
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
            if (fire_tile_blocked(v, a, e->tile)) continue;
            if (params.chase_leash && members[a.id].memory.shun_enemy == e->id && v.tick() < members[a.id].memory.shun_until) continue;
            if (ids.size() >= profile.max_ants_per_command) break;
            ids.push_back(a.id);
            odds += power(a);
        }
        if (ids.empty()) continue;
        for (const auto& a : v.others()) {
            if (a.tile.chebyshev_dist(e->tile) > 2) continue;
            if (a.team != v.ally()) odds -= power(a);
            else if (!a.holding && !a.carried_points && a.tile.chebyshev_dist(e->tile) <= 1) odds += power(a);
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
            if (island_token_map && sealed && !swim) continue;
            if (a.type != Type::Worker && !(swim && a.type == Type::Bomber && !minefield)) continue;
            if (params.colony_hygiene && p.kind == Type::Combat && defend_until <= v.tick() && !fire_caged &&
                v.mine().size() >= 4u && !v.piles().empty()) {
                const size_t workers = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& u) {
                    return u.type == Type::Worker && u.hp > 0;
                }));
                const size_t combats = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& u) {
                    return u.type == Type::Combat && u.hp > 0;
                }));
                if (workers <= 1u && combats >= 1u) continue;
            }
            if (!swim && !(p.kind == Type::Combat && demand.fighters) &&
                !(p.kind == Type::Fire && demand.fire) && !(p.kind == Type::Bomber && demand.bombers) &&
                !(p.kind == Type::Thief && demand.thieves && raid.x >= 0)) continue;
            const auto count = std::count_if(v.mine().begin(), v.mine().end(),
                [&](const AntView& other) { return other.type == p.kind; });
            if (count >= (swim ? (params.island_survival ? 8 : 4) : 1)) continue;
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
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!threat_ok(v, e, kTargetable)) continue;
        const auto side = map.ant_component(v.seat(), e.tile);
        const auto& enemy_home = map.hill(e.team);
        const bool stranded = side >= 0 && enemy_home.present && map.walking_cost(e.team, e.tile) < 0 &&
            side != map.hill_component(v.seat());
        int enemy = 0, friendly = 0;
        std::vector<const AntView*> ready;
        bool adjacent = false;
        for (const auto& a : v.mine()) {
            const auto d = a.tile.chebyshev_dist(e.tile);
            const bool knock_ok = e.state != sim::UnitState::Knockback || d >= 3;
            const auto& mem = members[a.id].memory;
            const bool is_non_combat_1hp = a.type == Type::Worker || a.type == Type::Fire ||
                                           a.type == Type::Bomber || a.type == Type::Thief;
            const bool non_combat_combo = params.peel_defense && is_non_combat_1hp &&
                mem.combo_target == e.id && v.tick() < mem.combo_until && e.hp < 10 && d <= 3 && knock_ok &&
                !sole_fire_vip(v, a) && !(params.chase_leash && near_enemy_hill_danger(v, a, &e));
            const bool can_prequeue = params.peel_defense && profile.follow_up_reaction >= 3u &&
                a.state == sim::UnitState::Attacking && mem.attacking_since != 0 &&
                v.tick() >= mem.attacking_since + prequeue_min_ticks(a.type) && d >= 2 && d <= 5 &&
                (e.state == sim::UnitState::Flinch || (e.state == sim::UnitState::Knockback && d >= 3)) &&
                (a.type == Type::Combat || (non_combat_combo && d <= 3));
            const bool combat_combo = params.peel_defense && a.type == Type::Combat &&
                mem.combo_target == e.id && v.tick() < mem.combo_until && knock_ok &&
                (e.hp <= 6 || e.state == sim::UnitState::Knockback || e.state == sim::UnitState::Flinch) &&
                d <= 6 && !(params.chase_leash && near_enemy_hill_danger(v, a, &e));
            const bool combo_follow = (a.idle() || can_prequeue) && (combat_combo || non_combat_combo);
            if (e.state == sim::UnitState::Knockback && (!params.peel_defense || d < 3)) continue;
            if (fire_tile_blocked(v, a, e.tile)) continue;
            if (d > 1 && walk_held(v, a, &e)) continue;   // Stage 1C: the shared walk commit (was chasing_other)
            if (d > 1 && !combo_follow && (minefield || ledger.rank(ledger.owner(a.id)) > 1 || flights.count(a.id))) continue;
            if (d > 1 && !combo_follow && (side < 0 || map.ant_component(v.seat(), a.tile) != side ||
                d > (stranded ? 8 : a.type == Type::Combat ? combat_reach : 1))) continue;
            // Phase 20: in coordinated team play a Worker leaves an empty enemy Worker alone (team_worker_fights).
            if (spare_workers && a.type != Type::Combat && !non_combat_combo && e.type == Type::Worker && !e.holding) continue;
            const bool intercept = a.type == Type::Combat && d <= 1 && e.type == Type::Thief;
            const bool peel = leash && a.type == Type::Combat && a.state == sim::UnitState::Walking &&
                members[a.id].action == Action::Harvest && v.tick() >= mem.peel_until &&
                (e.holding || e.carried_points || e.type != Type::Worker);
            if (a.holding || a.carried_points || (!a.idle() && !((intercept || peel) && a.takes_orders()) && !can_prequeue) ||
                v.has_pending_path(a.id) || members[a.id].action == Action::Heal ||
                (params.chase_leash && mem.shun_enemy == e.id && v.tick() < mem.shun_until) ||
                !approach_safe(v, a, e) ||
                (params.colony_hygiene && sole_fire_vip(v, a) && d > 1) ||
                ready.size() >= profile.max_ants_per_command) continue;
            ready.push_back(&a);
            friendly += power(a);
            adjacent |= d <= 1;
        }
        if (ready.empty()) continue;
        if (!adjacent && base_backoff_active(v, e.team, e.tile, ready.size())) continue;
        for (const AntView* other : enemies(v))
            if (other->tile.chebyshev_dist(e.tile) <= 3) enemy += power(*other);
        // Phase 20: allied fighters beside the prey join the odds, and their prey goes first.
        const bool joint = team_on(v) && ally_strength(v, e.tile, 1) > 0;
        if (team_on(v)) friendly += ally_strength(v, e.tile, static_cast<int32_t>(params.team_focus_radius));
        if (!adjacent && friendly < enemy) continue;
        // Phase 26.4/26.5: avoid lone even coin-flip dives from d >= 4 away from home when a ready, unburdened
        // same-component Combat Ant is close enough to regroup for a 2v1 (never concede first strike at d <= 3).
        if (params.peel_defense && !adjacent && ready.size() == 1 && friendly <= enemy && e.hp > 4 && !e.holding) {
            const AntView* lone = ready.front();
            const int32_t dl = lone->tile.chebyshev_dist(e.tile);
            const auto& home = map.hill(v.seat());
            const bool near_home = home.present && e.tile.chebyshev_dist(home.entrance) <= 10;
            const bool rescuing = std::any_of(rescue_crises.begin(), rescue_crises.end(), [&](const auto& kv) {
                return kv.second.enemy == e.id;
            });
            const bool mate_near = dl >= 4 && std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& m) {
                if (m.id == lone->id || m.type != Type::Combat || m.hp < 5 || !m.takes_orders()) return false;
                if (m.holding || m.carried_points || members[m.id].recovering || v.tick() < members[m.id].memory.retreat_until) return false;
                if (side >= 0 && map.ant_component(v.seat(), m.tile) != side) return false;
                const int32_t dm = m.tile.chebyshev_dist(lone->tile);
                return dm >= 3 && dm <= 10;
            });
            if (!near_home && !rescuing && mate_near) continue;
        }
        const bool sticky_combo = params.peel_defense && (e.id == target ||
            std::any_of(ready.begin(), ready.end(), [&](const AntView* a) {
                return members[a->id].memory.combo_target == e.id && v.tick() < members[a->id].memory.combo_until;
            }));
        const int cost = 10 * centroid(ready).chebyshev_dist(e.tile) + 30 * e.hp -
            (adjacent ? 500 : 0) - (stranded && e.type == Type::Thief ? 60 : 0) - (joint ? 40 : 0) -
            (sticky_combo ? 120 : 0);
        if (cost >= best) continue;
        best = cost;
        prey = &e;
        pack.clear();
        for (auto* a : ready) pack.push_back(a->id);
    }
    if (!prey) return false;
    Orders order;
    order.attack(pack, prey->tile, Priority::Urgent, same_victim(v, pack, *prey));
    if (!issue(v, out, order.intents().front())) return false;
    commit_walks(v, prey->id);
    target = prey->id;
    pursue_tile = prey->tile;
    pursue_tick = v.tick();
    // A peeled Combat Ant walks at its prey now: no second peel click while it does (Stage 1C: admitted ants only).
    if (leash)
        for (const auto id : last_issued_ants) members[id].memory.peel_until = v.tick() + 60;
    return true;
}

}  // namespace ants::ai
