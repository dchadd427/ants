// Issue #701: the bridged-map steps of State::run()'s priority table (commander_steps.cpp). Once the map is
// connected (a Swimmer bridge links our hill to the food), kConnected owns the rest of the look.
#include "commander_state.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace ants::ai {

bool CommanderBot::State::step_connected(const BotView& v, Orders& out) {
    if (!connected) return false;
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
        if (a.type != Type::Thief && (!long_entry() || a.type == Type::Swimmer || v.tick() < m.idle_since + 200 ||
            m.retry > v.tick() || a.tile.chebyshev_dist(queue_of(v)) < 6)) continue;
        Orders bank;
        bank.move({a.id}, home.entrance, Priority::Urgent);
        if (issue(v, out, bank.intents().front())) {
            m.retry = v.tick() + 150;
            return true;
        }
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

// Protect returning cargo from a Thief at the raid entrance.
bool CommanderBot::State::step_cargo_guard(const BotView& v, Orders& out) {
    if (v.score() <= 0) return false;
    const auto& home = v.map()->hill(v.seat());
    for (const AntView* thief : enemies(v)) {
        const auto& e = *thief;
        if (e.type != Type::Thief || e.tile.chebyshev_dist(home.raid) > 5) continue;
        std::vector<uint32_t> defenders;
        for (const auto& a : v.mine()) {
            if (a.takes_orders() && !a.holding && a.hp >= 3 && a.tile.chebyshev_dist(e.tile) <= 8 &&
                defenders.size() < 3) defenders.push_back(a.id);
        }
        if (defenders.empty()) continue;
        Orders strike;
        strike.attack(defenders, e.tile);
        if (issue(v, out, strike.intents().front())) return true;
    }
    return false;
}

// Let long ferry trips repeat. Staging clicks cancel the return loop.
bool CommanderBot::State::step_ferry(const BotView& v, Orders& out) {
    return haul(v, out) || reinforce(v, out) || dispatch_task(ferry, v, out) || island_orders(v, out);
}

}  // namespace ants::ai
