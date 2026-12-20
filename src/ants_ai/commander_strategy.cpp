#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/contact_eta.hpp"

namespace ants::ai {

CommanderParams CommanderParams::for_level(Level level) noexcept {
    // The seat profile supplies reaction time and jitter.
    constexpr CommanderParams levels[] = {
        {100, 400, 18, 12, 120},
        {40, 200, 9, 40, 44},
        {20, 120, 3, 100, 16}
    };
    return levels[static_cast<size_t>(level)];
}

bool CommanderPlan::select(const Scores& scores, uint64_t tick, uint32_t minimum_hold) {
    const auto best = std::max_element(scores.begin(), scores.end());
    const auto candidate = static_cast<ColonyGoal>(best - scores.begin());
    if (initialized && (candidate == goal || tick - since < minimum_hold ||
                        4ull * *best < 5ull * scores[static_cast<size_t>(goal)])) return false;
    const bool switched = initialized;
    goal = candidate;
    since = tick;
    initialized = true;
    return switched;
}

void CommanderBot::State::command(const BotView& v) {
    const auto& map = *v.map();
    const auto& hill = map.hill(v.seat());
    const bool brawl = v.game_mode() == sim::GameMode::Kills187;
    const bool opening = !plan.initialized;
    next_plan = v.tick() + params.cadence;
    if (!brawl && (opening || v.fog_of_war() || gates.bomb_cell_count() != static_cast<int32_t>(v.bombs().size()) ||
                   gates.fire_cell_count() != static_cast<int32_t>(v.fire_walls().size()))) {
        gates = GateInfo::analyse(map, v.grid(), v.seat());
        // Keep the take-off geometry when a planted bomb covers its own site.
        if (opening || v.fog_of_war()) islands = IslandInfo::analyse(map, v.grid(), v.seat());
    }
    if (opening && !brawl) {
        sealed = gates.walled();
        long_haul = !sealed && !map.piles().empty() && std::none_of(map.piles().begin(), map.piles().end(), [&](const auto& p) {
            const auto& path = p.approach[v.seat()];
            return path.reachable() && path.cost < 700;
        });
        minefield = sealed && gates.bomb_cell_count() > 0;
        tactics.gate_map = minefield;
    }
    // A mixed map can run out of local food before its walled pockets.
    // Switch only if there is a pilot and a round trip to a live pile.
    if (!brawl && !sealed && !islands.flights().empty() && !v.piles().empty() &&
        std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Bomber; }) &&
        std::none_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
            const auto* info = map.pile(p.index);
            return !info || info->approach[v.seat()].reachable();
        })) {
        const auto home = map.hill_component(v.seat());
        for (const auto& side : islands.components()) {
            if (side.piles.empty() || side.id == home ||
                std::none_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
                    return std::find(side.piles.begin(), side.piles.end(), p.index) != side.piles.end();
                })) continue;
            if (!islands.flights_between(home, side.id).empty() && !islands.flights_between(side.id, home).empty()) {
                sealed = true;
                break;
            }
        }
    }
    bridge = mine = fire = raid = Tile{-1, -1};
    for (const auto& gate : gates.piles()) {
        if (gate.free()) continue;
        if (v.grid().has_fire_at(gate.fire_cell)) fire = gate.fire_cell;
        if (v.grid().has_bomb_at(gate.bomb_cell)) mine = gate.bomb_cell;
    }
    for (const auto& ch : islands.channels()) {
        const auto home = map.hill_component(v.seat());
        if (ch.a != home && ch.b != home) continue;
        const auto* far = islands.component(ch.a == home ? ch.b : ch.a);
        if (!far || far->piles.empty()) continue;
        for (size_t i = 0; i < ch.tiles.size(); ++i) {
            const Tile t = ch.tiles[ch.a == home ? i : ch.tiles.size() - 1 - i];
            if (bridge_water(v.grid(), t) && !v.grid().get_cell(t).has_completed_bridge()) {
                bridge = t;
                break;
            }
        }
        if (bridge.x >= 0) break;
    }
    int32_t loot = 0;
    for (uint8_t team = 0; team < sim::MAX_PLAYERS; ++team) {
        const auto& row = v.rows()[team];
        if (team == v.seat() || team == v.ally() || row.dropped || !map.hill(team).present || row.score <= loot) continue;
        loot = row.score;
        raid = map.hill(team).entrance;
    }
    const bool danger = hill.present && !brawl && (earliest_enemy_contact_ticks(v, hill.raid, 60) <= 60 ||
        std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
            return e.team != v.ally() && e.type == Type::Thief && e.tile.chebyshev_dist(hill.raid) <= 8;
        }));
    if (danger) defend_until = v.tick() + 240;
    const bool blocked = fire.x >= 0 || mine.x >= 0;
    const bool empty = v.piles().empty();
    CommanderPlan::Scores scores{
        empty ? 20u : 100u, v.tick() < defend_until ? 240u : 10u,
        brawl ? 500u : loot >= 50 ? 140u : 0u,
        blocked ? 160u : 0u, bridge.x >= 0 ? 135u : 0u,
        v.ticks_left() <= 1200 || empty ? 180u : 0u
    };
    for (auto& s : scores) if (s) s += rng.below(params.noise + 1);
    if (plan.select(scores, v.tick(), params.minimum_hold)) ++stats.goal_switches;

    Budget budget;
    switch (plan.goal) {
        case ColonyGoal::Economy: break;
        case ColonyGoal::Defend:
            budget.fighters = v.mine().size() >= 6 ? 2u : 0u;
            budget.thieves = raid.x >= 0 ? 1u : 0u;
            break;
        case ColonyGoal::Raid:
            budget.fighters = brawl ? std::min<size_t>(v.mine().size(), profile.max_ants_per_command) : 0;
            budget.thieves = brawl ? 0u : 2u;
            break;
        case ColonyGoal::Breach:
            budget.fire = fire.x >= 0 ? 1u : 0u;
            budget.bombers = mine.x >= 0 ? 1u : 0u;
            break;
        case ColonyGoal::Island: budget.swimmers = bridge.x >= 0 ? 1u : 0u; break;
        case ColonyGoal::Endgame:
            budget.thieves = 2;
            budget.fighters = empty ? 4u : 0u;
            break;
    }
    // Keep workers on food until it runs out. A pair of Combat Ants
    // can hunt carriers while Fire seals the three thief approaches.
    if (!brawl && hill.present && plan.goal != ColonyGoal::Breach) {
        if (std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Combat; }) >= 2)
            budget.fighters = 3;
        const Tile flank{hill.raid.x + 1, hill.raid.y};
        if ((raid.x >= 0 || danger) && bomb_ground(v.grid(), flank)) {
            mine = flank;
            budget.bombers = 1;
        }
        for (const auto& t : east_tiles(hill)) {
            if (bomb_ground(v.grid(), t)) {
                fire = t;
                budget.fire = 1;
                break;
            }
        }
    }

    if (long_haul) budget.thieves = 0;
    if (crossing.active() && !sealed) budget.swimmers = 0;
    allocate(v, sealed ? Budget{} : budget);
}

void CommanderBot::State::allocate(const BotView& v, Budget budget) {
    // Reserve incumbents first. New arrivals fill vacancies, never evict a member.
    std::map<uint32_t, Role> roster;
    const bool brawl = v.game_mode() == sim::GameMode::Kills187;
    auto fill = [&](Role role, Type type, size_t count, bool any) {
        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& a : v.mine()) {
                if (!count || roster.count(a.id) || (!any && type != a.type)) continue;
                const bool incumbent = members[a.id].role == role;
                if ((pass == 0) != incumbent || (!incumbent && (a.holding || a.carried_points > 0))) continue;
                roster.emplace(a.id, role);
                --count;
            }
        }
        return count;
    };
    fill(Role::Thief, Type::Thief, budget.thieves, false);
    fill(Role::Bomber, Type::Bomber, budget.bombers, false);
    fill(Role::Fire, Type::Fire, budget.fire, false);
    fill(Role::Swimmer, Type::Swimmer, budget.swimmers, false);
    // Form a complete team or keep the spare ant working until a partner is available.
    const auto vacancies = fill(Role::Assault, Type::Combat, budget.fighters, brawl);
    if (!brawl && budget.fighters && v.piles().empty())
        fill(Role::Assault, Type::Worker, vacancies, false);
    if (!brawl && std::count_if(roster.begin(), roster.end(), [](const auto& p) { return p.second == Role::Assault; }) == 1) {
        for (auto& p : roster) if (p.second == Role::Assault) p.second = Role::Economy;
    }
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        const Role wanted = roster[a.id];
        if (wanted == m.role || m.action == Action::Heal || m.action == Action::Return || m.action == Action::Plant) continue;
        if (m.role == Role::Assault && phase != SquadPhase::Assemble) {
            phase = SquadPhase::Withdraw;
            continue;
        }
        m = Member{};
        m.role = wanted;
    }
}

}  // namespace ants::ai
