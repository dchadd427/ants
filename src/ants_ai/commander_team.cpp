// Phase 20 (#683): 2v2 team coordination and the early rush guard.
//
// Team coordination (team_coord, only with an ally):
//   - food: a pile the ally already works is left to it when the ally's walk is at most team_yield_percent of
//     ours, and a pile team_pile_crowd allied ants work gets at most one of ours. We always keep a pile.
//   - power-ups: a hat an allied Worker is nearer to (and close to) is the ally's; we do not race it.
//   - ally's hill: when an enemy Combat Ant or Thief raids the ally's hill and our own hill is quiet, our
//     free Combat and Fire Ants within team_defend_radius answer it.
//   - focus: allied fighters within team_focus_radius count toward a fight's odds and their victim goes first.
//     A squad that would fight one against two walks to the nearest allied fighter instead of diving in.
//   - Workers help an ally's melee only from team_assist_reach tiles away, so harvesting keeps going.
// Rush guard (rush_guard, duels and teams): before rush_window_ticks, an enemy Combat Ant or Thief closing in
// on our hill (rush_radius) or standing on the walk to our busiest pile (rush_line_radius) raises Defend at
// once with rush_defenders fighters. Workers keep harvesting. Our fighters punish a rusher they outnumber.
#include "commander_state.hpp"

#include <algorithm>

#include "commander_util.hpp"

namespace ants::ai {
namespace {

using commander_util::power;

// The shortest Chebyshev distance from t to the straight walk a -> b.
int32_t line_gap(sim::TileCoord t, sim::TileCoord a, sim::TileCoord b) {
    const int32_t steps = std::max(1, a.chebyshev_dist(b));
    int32_t best = t.chebyshev_dist(a);
    for (int32_t k = 1; k <= steps; ++k) {
        const sim::TileCoord p{a.x + (b.x - a.x) * k / steps, a.y + (b.y - a.y) * k / steps};
        best = std::min(best, t.chebyshev_dist(p));
    }
    return best;
}

}  // namespace

bool CommanderBot::State::team_on(const BotView& v) const {
    return params.team_coord && v.ally() < sim::MAX_PLAYERS && v.game_mode() != sim::GameMode::Kills187 &&
        v.map()->hill(v.ally()).present;
}

int32_t CommanderBot::State::ally_strength(const BotView& v, Tile t, int32_t radius) const {
    int32_t sum = 0;
    for (const auto& a : v.others())
        if (a.team == v.ally() && a.hp && !a.holding && a.tile.chebyshev_dist(t) <= radius) sum += power(a);
    return sum;
}

int32_t CommanderBot::State::enemy_strength(const BotView& v, Tile t, int32_t radius) const {
    int32_t sum = 0;
    for (const AntView* e : enemies(v))
        if (e->tile.chebyshev_dist(t) <= radius) sum += power(*e);
    return sum;
}

// An allied Worker within six tiles that is nearer to the hat than our ant (the lower seat wins a tie)
// takes it. Racing it only sends two ants to one hat.
bool CommanderBot::State::ally_claims(const BotView& v, Tile t, int32_t own) const {
    return std::any_of(v.others().begin(), v.others().end(), [&](const AntView& a) {
        if (a.team != v.ally() || !a.hp || a.holding || a.type != Type::Worker) return false;
        const int32_t d = a.tile.chebyshev_dist(t);
        return d <= 6 && (d < own || (d == own && v.ally() < v.seat()));
    });
}

void CommanderBot::State::yield_hat(Tile t) {
    if (yielded_hats.insert({t.x, t.y}).second) ++stats.team_hat_yields;
}

void CommanderBot::State::team_food(const BotView& v) {
    const auto& map = *v.map();
    const uint8_t mate = v.ally();
    // Never leave ourselves without a pile: count the piles still open to us.
    size_t open = 0;
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info || !info->approach[v.seat()].reachable() || !p.remaining) continue;
        const auto it = limits.find(p.index);
        if (it == limits.end() || it->second) ++open;
    }
    const auto& ally_hill = map.hill(mate);
    const auto& own_hill = map.hill(v.seat());
    bool ally_has_gatherers = !v.rows()[mate].dropped && ally_hill.present &&
        (v.tick() < 200u || std::any_of(v.others().begin(), v.others().end(), [&](const AntView& a) {
            return a.team == mate && a.hp > 0;
        }));
    if (ally_has_gatherers && !ally_hill.starts.empty() && v.has_grid()) {
        size_t ally_cage_fires = 0;
        for (const auto& f : v.fire_walls()) {
            const auto east = east_tiles(ally_hill);
            if (f.tile == east[0] || f.tile == east[1] || f.tile == east[2]) continue;
            if (f.tile.chebyshev_dist(ally_hill.entrance) <= 4) ++ally_cage_fires;
        }
        if (ally_cage_fires >= 3u) ally_has_gatherers = false;
    }
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info || !p.remaining) continue;
        const auto& own = info->approach[v.seat()];
        const auto& theirs = info->approach[mate];
        if (!own.reachable() || !theirs.reachable()) continue;
        const auto it = limits.find(p.index);
        if (it != limits.end() && !it->second) continue;
        int32_t workers = 0;
        for (const auto& a : v.others())
            if (a.team == mate && a.hp && a.tile.chebyshev_dist(p.anchor) <= 5) ++workers;
        // Phase 26/26.5 (#724): exclude ally home piles (right beside a living, uncaged ally's base) while other food
        // remains, even before an ally Worker walks onto them and without letting a passing enemy scout break etiquette.
        bool ally_home_pile = false;
        if (params.colony_hygiene && ally_has_gatherers) {
            const int32_t d_ally = p.anchor.chebyshev_dist(ally_hill.entrance);
            const int32_t d_own = own_hill.present ? p.anchor.chebyshev_dist(own_hill.entrance) : 1000;
            bool close_to_ally = (d_ally <= 10 && d_ally + 4 < d_own);
            if (!close_to_ally && int64_t{theirs.cost} * 100 <= int64_t{own.cost} * 85) {
                int32_t enemy_cost = 1 << 28;
                for (uint8_t i = 0; i < sim::MAX_PLAYERS; ++i) {
                    if (i == v.seat() || i == mate || v.rows()[i].dropped || !map.hill(i).present) continue;
                    if (info->approach[i].reachable()) enemy_cost = std::min(enemy_cost, info->approach[i].cost);
                }
                close_to_ally = int64_t{theirs.cost} * 130 < int64_t{enemy_cost} * 100;
            }
            if (close_to_ally) {
                const bool enemy_raiding_pile = enemy_near(v, p.anchor, 3);
                const bool ally_near_pile = std::any_of(v.others().begin(), v.others().end(), [&](const AntView& a) {
                    return a.team == mate && a.hp > 0 && a.tile.chebyshev_dist(p.anchor) <= 8;
                });
                ally_home_pile = !enemy_raiding_pile || ally_near_pile;
            }
        }
        // An enemy at a shared midfield pile makes it a fight, not a share: both of us stay.
        if (!ally_home_pile && enemy_near(v, p.anchor, 5)) continue;
        if (!workers && !ally_home_pile) continue;
        const bool nearer = ally_home_pile || int64_t{theirs.cost} * 100 <= int64_t{own.cost} * params.team_yield_percent;
        if (nearer && open > 1) {
            limits[p.index] = 0;
            --open;
            if (yielded_piles.insert(p.index).second) ++stats.team_yields;
        } else if (params.team_pile_crowd && workers >= static_cast<int32_t>(params.team_pile_crowd) && open > 1) {
            limits[p.index] = 1;
            if (yielded_piles.insert(p.index).second) ++stats.team_yields;
        }
    }
}

// The ally's hill is raided while ours is quiet: our free Combat and Fire Ants answer.
bool CommanderBot::State::ally_defense(const BotView& v, Orders& out) {
    if (v.tick() < ally_defend_after || v.tick() < defend_until || rushing(v) || (params.cage_breach && (fire_caged || cage_alert)))
        return false;
    const auto& hill = v.map()->hill(v.ally());
    const auto& home = v.map()->hill(v.seat());
    if (home.present && any_enemy(v, [&](const AntView& e) {
        return e.type != Type::Worker && (e.tile.chebyshev_dist(home.raid) <= 10 || e.tile.chebyshev_dist(home.entrance) <= 10);
    })) return false;
    const AntView* raider = nullptr;
    int32_t best = 1 << 20;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        const bool fire_sieger = params.colony_hygiene && e.type == Type::Fire;
        if ((e.type != Type::Combat && e.type != Type::Thief && !fire_sieger) || !threat_ok(v, e, kSkipHats)) continue;
        const int32_t d = std::min(e.tile.chebyshev_dist(hill.entrance), e.tile.chebyshev_dist(hill.raid));
        if (d > 6) continue;
        const int32_t cost = 10 * d + e.hp - (fire_sieger ? 25 : e.type == Type::Thief ? 15 : 0);
        if (cost < best) {
            best = cost;
            raider = &e;
        }
    }
    if (!raider) return ally_cage_rescue(v, out);
    const auto radius = static_cast<int32_t>(params.team_defend_radius);
    std::vector<uint32_t> responders;
    int32_t odds = ally_strength(v, raider->tile, 3) - enemy_strength(v, raider->tile, 3);
    for (const auto& a : v.mine()) {
        const auto& m = members[a.id];
        if ((a.type != Type::Combat && a.type != Type::Fire) || !a.takes_orders() || a.holding || a.carried_points ||
            a.hp < 4 || pilot(a.id) || m.recovering || m.action == Action::Heal || (repairing && m.role == Role::Fire) ||
            fire_tile_blocked(v, a, raider->tile) || !approach_safe(v, a, *raider) ||
            v.has_pending_path(a.id) || a.tile.chebyshev_dist(raider->tile) > radius ||
            responders.size() >= profile.max_ants_per_command) continue;
        const auto owner = assignment(a.id);
        if (owner == Role::Vault || owner == Role::Expedition || owner == Role::Ferry || owner == Role::Link) continue;
        // A Bomber or Fire Ant on a playbook site keeps it.
        if (m.playbook) continue;
        responders.push_back(a.id);
        odds += power(a);
    }
    // Arrive together: the ally's ants plus ours must at least match the raiders.
    if (responders.empty() || odds < 0) return false;
    Orders order;
    if (raider->type == Type::Thief && raider->tile == hill.raid) {
        // A mound cannot be attacked. Cover the exits until the Thief comes out.
        for (const auto t : east_tiles(hill)) {
            if (!bomb_ground(v.grid(), t)) continue;
            order.move(responders, t, Priority::Urgent);
            break;
        }
        if (order.intents().empty()) return false;
    } else if (on_mound(v.grid(), raider->tile)) {
        return false;
    } else {
        order.attack(responders, raider->tile, Priority::Urgent, true);
    }
    if (!issue(v, out, order.intents().front())) return false;
    ally_defend_after = v.tick() + 40;
    ++stats.ally_defenses;
    return true;
}

// The squad is about to strike `victim`. If the enemy there outweighs the squad plus the allied fighters
// beside it, walk to the nearest allied fighter and fight together instead.
bool CommanderBot::State::team_focus(const BotView& v, Orders& out, const std::vector<const AntView*>& fighters,
                                     const AntView& victim) {
    const auto radius = static_cast<int32_t>(params.team_focus_radius);
    int32_t ours = ally_strength(v, victim.tile, radius);
    Tile lead{-1, -1};
    std::vector<uint32_t> pack;
    for (const auto* a : fighters) {
        if (!a->takes_orders()) continue;
        ours += power(*a);
        pack.push_back(a->id);
        if (lead.x < 0 || a->tile.chebyshev_dist(victim.tile) < lead.chebyshev_dist(victim.tile)) lead = a->tile;
    }
    if (pack.empty() || lead.chebyshev_dist(victim.tile) <= 1) return false;
    if (ours >= enemy_strength(v, victim.tile, 3)) return false;
    const AntView* mate = nullptr;
    for (const auto& a : v.others()) {
        if (a.team != v.ally() || !a.hp || a.type != Type::Combat || a.tile.chebyshev_dist(lead) > 3 * radius) continue;
        if (!mate || a.tile.chebyshev_dist(lead) < mate->tile.chebyshev_dist(lead)) mate = &a;
    }
    if (!mate || mate->tile.chebyshev_dist(lead) <= 2) return false;
    Orders walk;
    walk.move(pack, mate->tile);
    if (!issue(v, out, walk.intents().front())) return false;
    march_again = v.tick() + 40;
    phase = SquadPhase::Assemble;
    ++stats.team_regroups;
    return true;
}

void CommanderBot::State::watch_rush(const BotView& v) {
    if (!params.rush_guard || v.game_mode() == sim::GameMode::Kills187 || sealed) return;
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    if (!home.present) return;
    for (auto it = rushers.begin(); it != rushers.end();) {
        if (std::none_of(v.others().begin(), v.others().end(), [&](const AntView& e) { return e.id == *it && e.hp; })) it = rushers.erase(it);
        else ++it;
    }
    const bool is_team = v.ally() < sim::MAX_PLAYERS;
    if ((!params.peel_defense || is_team) && v.tick() >= params.rush_window_ticks) {
        if (!params.peel_defense) {
            rush_gaps.clear();
            return;
        }
        // In 2v2 after 3:00, only alert on a true >=4-ant mass rush right at our doorstep (<=6 tiles).
        size_t doorstep_foes = 0;
        for (const AntView* hostile : enemies(v)) {
            if (hostile->tile.chebyshev_dist(home.entrance) <= 6 && !hostile->holding) ++doorstep_foes;
        }
        if (doorstep_foes < 4u) {
            rush_gaps.clear();
            return;
        }
    }
    // The busiest pile our harvesters walk to.
    std::map<uint32_t, int32_t> crews;
    for (const auto& a : v.mine()) {
        uint32_t pile{};
        if (harvest.assigned_pile(a.id, pile)) ++crews[pile];
    }
    Tile food{-1, -1};
    int32_t most = 0;
    for (const auto& c : crews) {
        const auto* info = map.pile(c.first);
        if (!info || c.second <= most) continue;
        most = c.second;
        food = info->anchor;
    }
    const auto radius = static_cast<int32_t>(params.rush_radius);
    const auto on_food = [&](Tile t) {
        return std::any_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
            return t.chebyshev_dist(p.anchor) <= 3;
        });
    };
    const int32_t mass_r = is_team ? 6 : 10;
    const int32_t close_r = is_team ? 5 : 6;
    std::vector<const AntView*> near_home_foes;
    std::vector<const AntView*> mass_home_foes;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        const int32_t d_ent = e.tile.chebyshev_dist(home.entrance);
        const int32_t d = std::min(e.tile.chebyshev_dist(home.raid), d_ent);
        if (params.peel_defense && d_ent <= mass_r) {
            const bool enemy_closer_home = !map.hill(e.team).present ||
                d_ent <= e.tile.chebyshev_dist(map.hill(e.team).entrance);
            const bool peaceful_worker = e.type == Type::Worker && (e.holding || (d_ent > close_r && on_food(e.tile)));
            const bool ally_melee = is_team && e.type == Type::Worker && d_ent > close_r &&
                ally_strength(v, e.tile, 4) > 0 &&
                std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
                    return a.tile.chebyshev_dist(e.tile) <= 4;
                });
            if (enemy_closer_home && !peaceful_worker && !ally_melee) {
                mass_home_foes.push_back(hostile);
                if (d_ent <= close_r) near_home_foes.push_back(hostile);
            }
        }
        // Phase 20 single-ant specialist rusher detection stays within the early 3:00 rush window so normal
        // mid/late-game skirmishes never lock ColonyGoal::Defend all game; Phase 26 multi-ant / home-invasion
        // detection below runs all game for all ant types (including Workers).
        const bool specialist_rusher = v.tick() < params.rush_window_ticks && (e.type == Type::Combat || e.type == Type::Thief);
        if (!specialist_rusher) continue;
        auto gap = rush_gaps.find(e.id);
        if (gap == rush_gaps.end()) gap = rush_gaps.emplace(e.id, Gap{d, v.tick()}).first;
        const bool closing = d < gap->second.distance;
        if (v.tick() >= gap->second.at + 40) gap->second = Gap{d, v.tick()};
        bool rush = d <= radius && (closing || 2 * d <= radius);
        if (!rush && food.x >= 0 && map.hill(e.team).present &&
            d_ent < e.tile.chebyshev_dist(map.hill(e.team).entrance))
            rush = line_gap(e.tile, home.entrance, food) <= static_cast<int32_t>(params.rush_line_radius);
        if (!rush) continue;
        if (rushers.insert(e.id).second) {
            ++stats.rushes;
            next_plan = 0;
        }
        rush_until = std::max(rush_until, v.tick() + params.defend_ticks);
        defend_until = std::max(defend_until, v.tick() + params.defend_ticks);
    }
    if (params.peel_defense) {
        // Trigger macro rush alarm on >=3 mass invaders within 10 tiles all game long, OR an active home attack
        // (friendly damaged within 10 tiles by outnumbered/multiple attackers).
        bool damaged_home = false;
        if (!is_team) {
            for (const auto& hit : struck) {
                const uint32_t aid = hit.first;
                const auto it = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
                if (it == v.mine().end()) continue;
                const int32_t dv = it->tile.chebyshev_dist(home.entrance);
                if (dv > 10) continue;
                const bool multi_attack = enemy_strength(v, it->tile, 4) > power(*it);
                if (!multi_attack && mass_home_foes.size() < 3u) continue;
                damaged_home = true;
                if (rushers.insert(hit.second.enemy).second) {
                    ++stats.rushes;
                    next_plan = 0;
                }
            }
        }
        if (mass_home_foes.size() >= (is_team ? 4u : 3u)) {
            for (const AntView* e : mass_home_foes) {
                if (rushers.insert(e->id).second) {
                    ++stats.rushes;
                }
            }
            rush_until = std::max(rush_until, v.tick() + params.defend_ticks);
            // In 2v2, flipping defend_until disables combat_harvest (squad_free), so reserve it for true 4+ sieges.
            const bool flip_defend = is_team ? (mass_home_foes.size() >= 4u)
                                             : (v.tick() < params.rush_window_ticks || mass_home_foes.size() >= 4u);
            if (flip_defend) {
                defend_until = std::max(defend_until, v.tick() + params.defend_ticks);
                next_plan = 0;
            }
        } else if (!is_team && damaged_home && near_home_foes.size() >= 2u) {
            for (const AntView* e : near_home_foes) {
                if (rushers.insert(e->id).second) {
                    ++stats.rushes;
                }
            }
            rush_until = std::max(rush_until, v.tick() + params.defend_ticks);
            if (!is_team && (v.tick() < params.rush_window_ticks || near_home_foes.size() >= 3u)) {
                defend_until = std::max(defend_until, v.tick() + params.defend_ticks);
                next_plan = 0;
            }
        }
    }
}

// Our fighters strike a rusher near home when they outweigh everything around it.
bool CommanderBot::State::punish_rush(const BotView& v, Orders& out) {
    if (rushers.empty() || v.tick() < punish_after || v.game_mode() == sim::GameMode::Kills187) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    const auto reach = static_cast<int32_t>(params.rush_radius) + 4;
    for (const auto& e : v.others()) {
        if (!rushers.count(e.id) || !e.hp || v.powerup_at(e.tile) || on_mound(v.grid(), e.tile) ||
            e.state == sim::UnitState::EnteringBase || e.tile.chebyshev_dist(home.entrance) > reach) continue;
        std::vector<uint32_t> pack;
        int32_t odds = ally_strength(v, e.tile, 3) - enemy_strength(v, e.tile, 3);
        for (const auto& a : v.mine()) {
            const auto& m = members[a.id];
            const int32_t d = a.tile.chebyshev_dist(e.tile);
            // Fighters come from up to eight tiles away. A Worker only answers a Thief right beside it.
            const bool fighter = a.type == Type::Combat && d <= 8;
            const bool bystander = a.type != Type::Combat && e.type == Type::Thief && d <= 1;
            if ((!fighter && !bystander) || !a.takes_orders() || a.holding || a.carried_points || m.recovering ||
                m.action == Action::Heal || pilot(a.id) || m.playbook ||
                (params.peel_defense && v.tick() < m.memory.retreat_until) ||
                fire_tile_blocked(v, a, e.tile) ||
                pack.size() >= profile.max_ants_per_command) continue;
            // An ant already walking at this rusher keeps its order; Stage 1C: so does any committed chase walk.
            if ((!a.idle() && target == e.id) || (d > 1 && walk_held(v, a, &e))) continue;
            pack.push_back(a.id);
            odds += power(a);
        }
        if (pack.empty() || odds <= 0) continue;
        Orders strike;
        strike.attack(pack, e.tile, Priority::Urgent, same_victim(v, pack, e));
        if (!issue(v, out, strike.intents().front())) continue;
        commit_walks(v, e.id);
        punish_after = v.tick() + 40;
        target = e.id;
        ++stats.rush_punishes;
        return true;
    }
    return false;
}

}  // namespace ants::ai
