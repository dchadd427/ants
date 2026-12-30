// Issue #701: the bridged-map steps of State::run()'s priority table (commander_steps.cpp). Once the map is
// connected (a Swimmer bridge links our hill to the food), kConnected owns the rest of the look.
#include "commander_state.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace ants::ai {

bool CommanderBot::State::step_connected(const BotView& v, Orders& out) {
    if (!connected) return false;
    if (params.island_survival) {
        // Phase 26 (#724): keep bridge/Swimmer tempo first, then allow hatching, doorstep defense, ferry, drown, economy.
        static constexpr StepRow kConnectedV26[] = {
            {"headon", &State::step_headon},
            {"bank_connected", &State::step_bank_connected},
            {"swimmer_reinforce", &State::step_swimmer_reinforce},
            {"widen", &State::step_widen},
            {"extend_crossing", &State::step_extend_crossing},
            {"hatch", &State::step_hatch},
            {"cargo_guard", &State::step_cargo_guard},
            {"ferry", &State::step_ferry},
            {"drown", &State::step_drown},
            {"economy", &State::step_economy},
        };
        run_steps(kConnectedV26, std::size(kConnectedV26), v, out);
        return true;
    }
    // A bridged map (connected), after the common steps above.
    static constexpr StepRow kConnected[] = {
        {"headon", &State::step_headon},
        {"bank_connected", &State::step_bank_connected},
        {"swimmer_reinforce", &State::step_swimmer_reinforce},
        {"widen", &State::step_widen},
        {"extend_crossing", &State::step_extend_crossing},
        {"cargo_guard", &State::step_cargo_guard},
        {"ferry", &State::step_ferry},
        {"economy", &State::step_economy},
    };
    run_steps(kConnected, std::size(kConnected), v, out);
    return true;
}

bool CommanderBot::State::step_headon(const BotView& v, Orders& out) { return dispatch_task(headon, v, out); }

// A queue backing up across consecutive water tiles can cancel a
// worker's return loop. Allow normal gate waits and ferry trips.
bool CommanderBot::State::step_bank_connected(const BotView& v, Orders& out) {
    const auto& home = v.map()->hill(v.seat());
    for (const auto& a : v.mine()) {
        if ((!a.holding && !a.carried_points) || !ready_after_blast(a) ||
            v.has_pending_path(a.id) || !v.hill_enterable()) continue;
        auto& m = members[a.id];
        if (params.island_survival && a.type == Type::Thief && m.retry > v.tick()) continue;
        if (a.type != Type::Thief && (!long_entry() || a.type == Type::Swimmer || v.tick() < m.idle_since + 200 ||
            m.retry > v.tick() || a.tile.chebyshev_dist(queue_of(v)) < 6)) continue;
        Orders bank;
        bank.move({a.id}, home.entrance, Priority::Urgent);
        if (issue(v, out, bank.intents().front())) {
            m.retry = v.tick() + 150;
            return true;
        }
        if (params.island_survival) m.retry = v.tick() + 40;
    }
    return false;
}

namespace {
std::ptrdiff_t swimmer_count(const BotView& v) {
    return std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == sim::AntType::Swimmer; });
}
}  // namespace

bool CommanderBot::State::step_swimmer_reinforce(const BotView& v, Orders& out) {
    if (swimmer_count(v) >= 2) return false;
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = 3;
    return reinforce(v, out) || dispatch_task(tokens, v, out);
}
bool CommanderBot::State::step_widen(const BotView& v, Orders& out) { return swimmer_count(v) >= 3 && widen(v, out); }
bool CommanderBot::State::step_extend_crossing(const BotView& v, Orders& out) { return extend_crossing(v, out); }

// Protect returning cargo from intruders at the hill (Phase 26: all hostile intruder types, not just Thieves).
bool CommanderBot::State::step_cargo_guard(const BotView& v, Orders& out) {
    if (!params.island_survival && v.score() <= 0) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!params.island_survival) {
            if (e.type != Type::Thief || e.tile.chebyshev_dist(home.raid) > 5) continue;
        } else {
            if (!threat_ok(v, e, kTargetable)) continue;
            if (v.grid().terrain_class_at(e.tile) == sim::movement::kTerrainWater) continue;
            const int32_t hill_comp = v.map()->hill_component(v.seat());
            const int32_t foe_comp = v.map()->ant_component(v.seat(), e.tile);
            if (hill_comp >= 0 && foe_comp >= 0 && foe_comp != hill_comp) continue;
            const int32_t dh = std::min(e.tile.chebyshev_dist(home.raid), e.tile.chebyshev_dist(home.entrance));
            const bool thief_raiding = e.type == Type::Thief && dh <= 5 &&
                ((params.colony_hygiene ? v.individual_score() : v.score()) > 0 || e.holding || e.carried_points);
            const bool doorstep_intruder = e.type != Type::Thief && dh <= 4;
            if (!thief_raiding && !doorstep_intruder) continue;
        }
        std::vector<uint32_t> defenders;
        for (const auto& a : v.mine()) {
            const bool non_thief_intruder = params.island_survival && e.type != Type::Thief;
            if (a.takes_orders() && !a.holding && !a.carried_points && a.hp >= 3 && a.tile.chebyshev_dist(e.tile) <= 8 &&
                defenders.size() < 3) {
                if (params.island_survival && v.grid().terrain_class_at(a.tile) == sim::movement::kTerrainWater) continue;
                if (non_thief_intruder && a.type == Type::Swimmer && !a.idle()) continue;
                defenders.push_back(a.id);
            }
        }
        if (defenders.empty()) continue;
        pending_attack_anchor = home.entrance;
        pending_attack_leash = 12;
        Orders strike;
        strike.attack(defenders, e.tile, Priority::Urgent, true);
        if (issue(v, out, strike.intents().front())) return true;
    }
    return false;
}

// Let long ferry trips repeat. Staging clicks cancel the return loop.
bool CommanderBot::State::step_ferry(const BotView& v, Orders& out) {
    return haul(v, out) || reinforce(v, out) || dispatch_task(ferry, v, out) || island_orders(v, out);
}

}  // namespace ants::ai
