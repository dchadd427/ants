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

namespace ants::ai {
namespace {

int32_t power(const AntView& a) { return a.hp * (a.type == sim::AntType::Combat ? 2 : 1); }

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
    for (const auto& e : v.others())
        if (e.team != v.ally() && e.hp && e.tile.chebyshev_dist(t) <= radius) sum += power(e);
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
        if (!workers) continue;
        // An enemy at the pile makes it a fight, not a share: both of us stay.
        if (std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
            return e.team != mate && e.hp && e.tile.chebyshev_dist(p.anchor) <= 5;
        })) continue;
        const bool nearer = int64_t{theirs.cost} * 100 <= int64_t{own.cost} * params.team_yield_percent;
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
    if (v.tick() < ally_defend_after || v.tick() < defend_until || rushing(v)) return false;
    const auto& hill = v.map()->hill(v.ally());
    const auto& home = v.map()->hill(v.seat());
    if (home.present && std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.team != v.ally() && e.hp && e.type != Type::Worker &&
            (e.tile.chebyshev_dist(home.raid) <= 10 || e.tile.chebyshev_dist(home.entrance) <= 10);
    })) return false;
    const AntView* raider = nullptr;
    int32_t best = 1 << 20;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || (e.type != Type::Combat && e.type != Type::Thief) || v.powerup_at(e.tile)) continue;
        const int32_t d = std::min(e.tile.chebyshev_dist(hill.entrance), e.tile.chebyshev_dist(hill.raid));
        if (d > 6) continue;
        const int32_t cost = 10 * d + e.hp - (e.type == Type::Thief ? 15 : 0);
        if (cost < best) {
            best = cost;
            raider = &e;
        }
    }
    if (!raider) return false;
    const auto radius = static_cast<int32_t>(params.team_defend_radius);
    std::vector<uint32_t> responders;
    int32_t odds = ally_strength(v, raider->tile, 3) - enemy_strength(v, raider->tile, 3);
    for (const auto& a : v.mine()) {
        const auto& m = members[a.id];
        if ((a.type != Type::Combat && a.type != Type::Fire) || !a.takes_orders() || a.holding || a.carried_points ||
            a.hp < 4 || pilot(a.id) || m.recovering || m.action == Action::Heal || (repairing && m.role == Role::Fire) ||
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
    if (v.tick() >= params.rush_window_ticks) {
        rush_gaps.clear();
        return;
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
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || (e.type != Type::Combat && e.type != Type::Thief)) continue;
        const int32_t d = std::min(e.tile.chebyshev_dist(home.raid), e.tile.chebyshev_dist(home.entrance));
        auto gap = rush_gaps.find(e.id);
        if (gap == rush_gaps.end()) gap = rush_gaps.emplace(e.id, Gap{d, v.tick()}).first;
        const bool closing = d < gap->second.distance;
        if (v.tick() >= gap->second.at + 40) gap->second = Gap{d, v.tick()};
        bool rush = d <= radius && (closing || 2 * d <= radius);
        if (!rush && food.x >= 0 && map.hill(e.team).present &&
            e.tile.chebyshev_dist(home.entrance) < e.tile.chebyshev_dist(map.hill(e.team).entrance))
            rush = line_gap(e.tile, home.entrance, food) <= static_cast<int32_t>(params.rush_line_radius);
        if (!rush) continue;
        if (rushers.insert(e.id).second) {
            ++stats.rushes;
            next_plan = 0;
        }
        rush_until = std::max(rush_until, v.tick() + params.defend_ticks);
        defend_until = std::max(defend_until, v.tick() + params.defend_ticks);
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
                m.action == Action::Heal || pilot(a.id) || m.playbook || pack.size() >= profile.max_ants_per_command) continue;
            // An ant already walking at this rusher keeps its order: a fresh click only restarts the walk.
            if (!a.idle() && target == e.id) continue;
            pack.push_back(a.id);
            odds += power(a);
        }
        if (pack.empty() || odds <= 0) continue;
        Orders strike;
        strike.attack(pack, e.tile, Priority::Urgent, true);
        if (!issue(v, out, strike.intents().front())) continue;
        punish_after = v.tick() + 40;
        target = e.id;
        ++stats.rush_punishes;
        return true;
    }
    return false;
}

}  // namespace ants::ai
