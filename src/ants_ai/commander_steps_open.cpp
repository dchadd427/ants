// Issue #701: the open-ground and sealed-island steps of State::run()'s priority table (commander_steps.cpp).
#include "commander_state.hpp"

#include <algorithm>

namespace ants::ai {

bool CommanderBot::State::step_team_supplies(const BotView& v, GatedOrders& out) {
    return !sealed && v.ally() < sim::MAX_PLAYERS && team_supplies(v, out);
}

// Dedicated escort and long-haul openings already recruit their own scouts.
bool CommanderBot::State::step_utility(const BotView& v, GatedOrders& out) {
    return !sealed && !minefield && ((!escort_opening && !long_haul) || v.ally() < sim::MAX_PLAYERS) && utility(v, out);
}

bool CommanderBot::State::step_reset_trapped(const BotView& v, GatedOrders& out) { return reset_trapped(v, out); }
bool CommanderBot::State::step_pocket(const BotView& v, GatedOrders& out) { return sealed && minefield && pocket(v, out); }

// Phase 16: a land-side blow drowns a non-Swimmer at any HP. Score play only:
// in 187 the extra clicks cost more brawls than the drownings won.
bool CommanderBot::State::step_drown(const BotView& v, GatedOrders& out) { return drown(v, out, drown_fighters(v)); }

// Phase 21: an enemy Fire Ant we outmatch goes first: it is the only ant that puts our walls out.
bool CommanderBot::State::step_hunt_torch(const BotView& v, GatedOrders& out) { return hunt_torch(v, out); }
bool CommanderBot::State::step_hunt(const BotView& v, GatedOrders& out) { return !escort_opening && hunt(v, out); }

// An idle Thief whose raid closed goes back to the economy (and takes a hat beside it).
bool CommanderBot::State::step_free_thieves(const BotView& v, GatedOrders& out) {
    if (raid.x < 0) return false;
    if (island_token_map && sealed) return false;
    for (const auto& a : v.mine()) {
        if (a.type != Type::Thief || a.holding || a.carried_points || !a.idle() || v.has_pending_path(a.id)) continue;
        auto& m = members[a.id];
        if ((long_haul || crossing.active() || m.action == Action::Raid) && !raid_open(v, a)) {
            ledger.release(a.id, raiders.id());
            if (release_thief(v, out, a, m)) return true;
        }
    }
    return false;
}

bool CommanderBot::State::step_finish(const BotView& v, GatedOrders& out) {
    if (island_token_map && sealed) return false;
    return (lockout || pursuit) && finish(v, out);
}

// A lockout or a pursuit: nothing but the harvest after finish().
bool CommanderBot::State::step_lockout_hold(const BotView& v, GatedOrders& out) {
    if (island_token_map && sealed) return false;
    if (!lockout && !pursuit) return false;
    if (!deposit(v, out)) economy(v, out);
    return true;
}

bool CommanderBot::State::step_route_food(const BotView& v, GatedOrders& out) {
    return std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& bomb) {
        return bomb.owner != v.seat() && bomb.owner != v.ally();
    }) && route_food(v, out);
}

// Keep a loaded pilot's route alive even after another island opens.
bool CommanderBot::State::step_loaded_pilot(const BotView& v, GatedOrders& out) {
    if (minefield || islands.flights().empty()) return false;
    for (const auto& a : v.mine()) {
        if (a.holding && a.type == Type::Bomber && ready_after_blast(a) && !v.has_pending_path(a.id) &&
            v.map()->ant_component(v.seat(), a.tile) != v.map()->hill_component(v.seat()) &&
            !serving(v, v.map()->ant_component(v.seat(), a.tile)) && vault(v, out, a)) return true;
    }
    return false;
}

// A sealed island owns the rest of the look.
bool CommanderBot::State::step_sealed(const BotView& v, GatedOrders& out) {
    if (!sealed) return false;
    if (params.island_survival && !minefield && step_hatch(v, out)) return true;
    const bool recruiting = crossing.active() && !islands.token_groups().empty();
    if (island_token_map && recruiting) {
        if (step_cargo_guard(v, out)) return true;
        if (step_unplug_powerup(v, out)) return true;
        if (island_orders(v, out)) return true;
        if (dispatch_task(tokens, v, out)) return true;
        return true;
    }
    if (step_unplug_powerup(v, out)) return true;
    if (island_orders(v, out)) return true;
    // Give the expedition first claim on pilots until the initial
    // ferry cycle is established. Then fly spare carriers to food.
    if (((!recruiting || (staffed && ferrying)) && vault_orders(v, out)) || deposit(v, out)) return true;
    if (recruiting && dispatch_task(tokens, v, out)) return true;
    if (!pickup(v, out)) economy(v, out);
    return true;
}

bool CommanderBot::State::step_deposit(const BotView& v, GatedOrders& out) {
    if (params.cage_breach && fire_caged) {
        const bool any_bankable = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return (a.holding || a.carried_points) && (a.type == Type::Fire || can_reach_home(v, a));
        });
        if (!any_bankable) return false;
    }
    return deposit(v, out);
}
bool CommanderBot::State::step_island_orders(const BotView& v, GatedOrders& out) { return island_orders(v, out); }

bool CommanderBot::State::step_long_haul(const BotView& v, GatedOrders& out) {
    if (!long_haul) return false;
    raiders.set_launching(true);
    // Give scouts six seconds to claim tokens. Keep the rest hauling
    // unless an opposing specialist makes further recruitment worthwhile.
    const bool recruiting_scouts = v.tick() < 120 || any_enemy(v, [](const AntView& e) { return e.type != Type::Worker; });
    return dispatch_task(raiders, v, out) || (recruiting_scouts && pickup(v, out));
}

bool CommanderBot::State::step_combat(const BotView& v, GatedOrders& out) { return combat(v, out); }
// Phase 23: a free Combat Ant harvests where the enemy harvests: it scores and brawls on the same trip.
bool CommanderBot::State::step_contest_harvest(const BotView& v, GatedOrders& out) { return contest_harvest(v, out); }
bool CommanderBot::State::step_playbook_guard(const BotView& v, GatedOrders& out) { return params.playbooks && playbook_guard(v, out); }
// Phase 22: a duel Worker near a Bomber hat takes it. Phase 21: put a free Bomber to work.
bool CommanderBot::State::step_bomber_meta(const BotView& v, GatedOrders& out) {
    if (trace) trace_pickup_path = "grab_bomber";            // (provenance only: the path that authorises a hat click)
    const bool grabbed = grab_bomber(v, out);
    if (trace) trace_pickup_path = nullptr;
    return grabbed || bomber_meta(v, out);
}

// Each specialist role (Bomber, Thief, Fire Ant, Swimmer, escort) works its own site.
bool CommanderBot::State::step_specialists(const BotView& v, GatedOrders& out) {
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (assignment(a.id) != m.role) continue;
        const bool dispatch = m.action == Action::Harvest && a.state == sim::UnitState::Walking;
        if ((!ready_after_blast(a) && !dispatch) || a.holding || a.carried_points || m.action == Action::Heal || v.tick() < m.retry) continue;
        switch (m.role) {
            case Role::Bomber: if (bomber(v, out, a, m)) return true; break;
            case Role::Thief: if (!long_haul && thief(v, out, a, m)) return true; break;
            case Role::Fire:
                // Phase 25: the hole ring's Fire Ant is step_ring's alone.
                if (ring_side != RingSide::None) break;
                if (locking ? torch(v, out, a, m) : firefighter(v, out, a, m)) return true;
                break;
            case Role::Swimmer: if (swimmer(v, out, a, m)) return true; break;
            case Role::Escort: if (guard_fire(v, out, a, m)) return true; break;
            default: break;
        }
    }
    return false;
}

// Phase 22: a 2v2 colony hatches its fourth Worker like StandardBot (team_hatch_cap).
// Phase 26: strategic replacement hatching down to 2400 ticks left, fire-cage bank denial, and ISLANDS hatching.
bool CommanderBot::State::step_hatch(const BotView& v, GatedOrders& out) {
    const bool ok = (params.colony_hygiene || params.island_survival || params.cage_breach)
        ? strategic_hatch(v)
        : (v.mine().size() < (v.ally() < sim::MAX_PLAYERS ? params.team_hatch_cap : 3u) &&
           v.eggs() && !v.hatching() && v.score() >= 200 && hatch_pays(hatch_case(v, *v.map(), v.seat())));
    if (ok) {
        Orders hatch;
        hatch.hatch();
        if (issue(v, out, hatch.intents().front())) {
            last_hatch_tick = v.tick();
            if (connected) ++stats.island_hatches;
            return true;
        }
    }
    return false;
}

bool CommanderBot::State::step_pickup(const BotView& v, GatedOrders& out) { return !long_haul && pickup(v, out); }

}  // namespace ants::ai
