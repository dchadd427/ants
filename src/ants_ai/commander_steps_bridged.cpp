// Issue #701: the bridged-map steps of State::run()'s priority table (commander_steps.cpp). Once the map is
// connected (a Swimmer bridge links our hill to the food), kConnected owns the rest of the look.
#include "commander_state.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <set>
#include <vector>

namespace ants::ai {

bool CommanderBot::State::step_connected(const BotView& v, GatedOrders& out) {
    if (!connected) return false;
    if (params.island_survival) {
        // Phase 26 (#724): keep bridge/Swimmer tempo first, then allow hatching, doorstep defense, ferry, drown, economy.
        static constexpr StepRow kConnectedV26[] = {
            {"headon", &State::step_headon},
            {"bank_connected", &State::step_bank_connected},
            {"swimmer_reinforce", &State::step_swimmer_reinforce},
            {"widen", &State::step_widen},
            {"extend_crossing", &State::step_extend_crossing},
            {"unplug_powerup", &State::step_unplug_powerup},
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

bool CommanderBot::State::step_headon(const BotView& v, GatedOrders& out) { return dispatch_task(headon, v, out); }

// A queue backing up across consecutive water tiles can cancel a
// worker's return loop. Allow normal gate waits and ferry trips.
bool CommanderBot::State::step_bank_connected(const BotView& v, GatedOrders& out) {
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

bool CommanderBot::State::step_swimmer_reinforce(const BotView& v, GatedOrders& out) {
    if (swimmer_count(v) >= 2) return false;
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = 3;
    return reinforce(v, out) || dispatch_task(tokens, v, out);
}
bool CommanderBot::State::step_widen(const BotView& v, GatedOrders& out) { return swimmer_count(v) >= 3 && widen(v, out); }
bool CommanderBot::State::step_extend_crossing(const BotView& v, GatedOrders& out) { return extend_crossing(v, out); }

// Protect returning cargo and our hill from intruders (Phase 26.2: also guards sealed ISLANDS with Swimmers).
bool CommanderBot::State::step_cargo_guard(const BotView& v, GatedOrders& out) {
    if (!params.island_survival && v.score() <= 0) return false;
    if (params.island_survival && v.tick() < guard_after) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!params.island_survival) {
            if (e.type != Type::Thief || e.tile.chebyshev_dist(home.raid) > 5) continue;
        } else {
            if (!threat_ok(v, e, kSkipHats)) continue;
            const bool thief_enemy = e.type == Type::Thief;
            const bool loot = e.holding || e.carried_points > 0;
            if (!thief_enemy && on_mound(v.grid(), e.tile)) continue;
            if (v.grid().terrain_class_at(e.tile) == sim::movement::kTerrainWater &&
                !v.grid().get_cell(e.tile).has_completed_bridge()) continue;
            const int32_t hill_comp = v.map()->hill_component(v.seat());
            const int32_t foe_comp = v.map()->ant_component(v.seat(), e.tile);
            const int32_t dh = std::min(e.tile.chebyshev_dist(home.raid), e.tile.chebyshev_dist(home.entrance));
            const int32_t thief_r = loot ? 14 : 7;
            const bool thief_raiding = thief_enemy && dh <= thief_r &&
                ((params.colony_hygiene ? v.individual_score() : v.score()) > 0 || loot);
            const bool doorstep_intruder = !thief_enemy && dh <= 4 &&
                (hill_comp < 0 || foe_comp < 0 || foe_comp == hill_comp);
            if (!thief_raiding && !doorstep_intruder) continue;
            if (thief_raiding && !loot && hill_comp >= 0 && foe_comp >= 0 && foe_comp != hill_comp && dh > 5) continue;
        }
        const bool thief_enemy = e.type == Type::Thief;
        const bool thief_loot = thief_enemy && (e.holding || e.carried_points > 0);
        std::vector<std::pair<int32_t, uint32_t>> cand;
        for (const auto& a : v.mine()) {
            const bool non_thief_intruder = params.island_survival && !thief_enemy;
            const int32_t reach = (params.island_survival && thief_enemy && a.type == Type::Swimmer) ? (thief_loot ? 14 : 11) : 8;
            const int32_t d = a.tile.chebyshev_dist(e.tile);
            const bool can_intercept_loot = params.island_survival && thief_loot && a.type == Type::Swimmer && d <= 4;
            if (a.takes_orders() && ((!a.holding && !a.carried_points) || can_intercept_loot) && a.hp >= 3 && d <= reach) {
                if (params.island_survival && a.type != Type::Swimmer &&
                    v.grid().terrain_class_at(a.tile) == sim::movement::kTerrainWater &&
                    !v.grid().get_cell(a.tile).has_completed_bridge()) continue;
                if (non_thief_intruder && a.type == Type::Swimmer && !a.idle()) continue;
                if (params.island_survival && thief_enemy && a.state == sim::UnitState::Attacking && d <= 1) continue;
                cand.emplace_back(d, a.id);
            }
        }
        if (cand.empty()) continue;
        std::stable_sort(cand.begin(), cand.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        const size_t cap = (params.island_survival && sealed && !thief_loot) ? 2u : 3u;
        std::vector<uint32_t> defenders;
        for (const auto& [d, id] : cand) {
            (void)d;
            if (defenders.size() >= cap) break;
            defenders.push_back(id);
        }
        if (defenders.empty()) continue;
        Orders strike;
        if (params.island_survival && thief_enemy && on_mound(v.grid(), e.tile)) {
            Tile post = east_tiles(home)[1];
            const Tile outer{post.x + 1, post.y};
            if (v.grid().in_bounds(outer) && !v.grid().has_fire_at(outer) && !v.grid().has_bomb_at(outer)) post = outer;
            if (std::all_of(defenders.begin(), defenders.end(), [&](uint32_t id) {
                const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
                return it != v.mine().end() && it->tile.chebyshev_dist(post) <= 1;
            })) continue;
            strike.move(defenders, post, Priority::Urgent);
        } else {
            pending_attack_anchor = home.raid;
            pending_attack_leash = 10;
            strike.attack(defenders, e.tile, Priority::Urgent, true);
        }
        if (issue(v, out, strike.intents().front())) {
            if (params.island_survival) guard_after = v.tick() + 40;
            return true;
        }
    }
    return false;
}

// Let long ferry trips repeat. Staging clicks cancel the return loop.
bool CommanderBot::State::step_ferry(const BotView& v, GatedOrders& out) {
    return haul(v, out) || reinforce(v, out) || dispatch_task(ferry, v, out) || island_orders(v, out);
}

// Phase 26.5: Legal power-up chokepoint crossing.
// Runs PlugTask for home-touching plugs, plus a detached-island chokepoint check (e.g. a dropped hat sealing a
// 1-tile bridge/corridor on ISLANDS) using the legal engine pick-up sequence (`Orders::pick_up`) while strictly
// sparing intact island token-group Swimmer rows and enemy-camped hats.
bool CommanderBot::State::step_unplug_powerup(const BotView& v, GatedOrders& out) {
    if (v.game_mode() == sim::GameMode::Kills187 || v.tick() < 60u || v.powerups().empty() || !v.has_grid() || !v.map()) return false;
    if (dispatch_task(plugs, v, out)) return true;
    const bool any_cantgo = std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) {
        return a.state == sim::UnitState::CantGo;
    });
    if (!any_cantgo && v.tick() < next_unplug_scan) return false;
    next_unplug_scan = v.tick() + 60u;

    const auto& grid = v.grid();
    const int32_t w = static_cast<int32_t>(grid.width());
    const int32_t h = static_cast<int32_t>(grid.height());
    if (w <= 0 || h <= 0) return false;
    const std::vector<uint8_t>& mask = v.walkable_mask(v.seat());
    if (mask.size() != static_cast<size_t>(w) * static_cast<size_t>(h)) return false;

    const auto idx = [w](Tile t) -> size_t {
        return static_cast<size_t>(t.y) * static_cast<size_t>(w) + static_cast<size_t>(t.x);
    };
    std::vector<int32_t> label(mask.size(), -1);
    int32_t next_comp = 0;
    std::vector<int32_t> stack;
    constexpr int32_t kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    constexpr int32_t kDy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    for (int32_t start = 0; start < w * h; ++start) {
        if (mask[static_cast<size_t>(start)] == 0 || label[static_cast<size_t>(start)] >= 0) continue;
        label[static_cast<size_t>(start)] = next_comp;
        stack.push_back(start);
        while (!stack.empty()) {
            const int32_t cur = stack.back();
            stack.pop_back();
            const int32_t cx = cur % w;
            const int32_t cy = cur / w;
            for (int k = 0; k < 8; ++k) {
                const int32_t nx = cx + kDx[k];
                const int32_t ny = cy + kDy[k];
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                const size_t ni = static_cast<size_t>(ny) * static_cast<size_t>(w) + static_cast<size_t>(nx);
                if (mask[ni] == 0 || label[ni] >= 0) continue;
                label[ni] = next_comp;
                stack.push_back(static_cast<int32_t>(ni));
            }
        }
        ++next_comp;
    }
    if (next_comp < 2) return false;

    const auto parts_at = [&](Tile t, int32_t r) {
        std::set<int32_t> s;
        for (int32_t dy = -r; dy <= r; ++dy) {
            for (int32_t dx = -r; dx <= r; ++dx) {
                const Tile n{t.x + dx, t.y + dy};
                if (!grid.in_bounds(n)) continue;
                const int32_t l = label[idx(n)];
                if (l >= 0) s.insert(l);
            }
        }
        return s;
    };

    int32_t home_comp = -1;
    const auto& hill = v.map()->hill(v.seat());
    if (hill.present) {
        for (int32_t dx = 0; dx <= 2 && home_comp < 0; ++dx) {
            const Tile q{hill.origin.x + dx, hill.origin.y - 1};
            if (grid.in_bounds(q)) home_comp = label[idx(q)];
        }
    }

    std::map<int32_t, int> ants_in, piles_in;
    for (const auto& a : v.mine()) {
        if (grid.in_bounds(a.tile)) {
            const int32_t l = label[idx(a.tile)];
            if (l >= 0) ++ants_in[l];
        }
    }
    for (const auto& p : v.piles()) {
        for (const int32_t l : parts_at(p.anchor, 2)) ++piles_in[l];
    }

    // Never disturb an intact island corner token-group row (those belong to ExpeditionTask timed chains).
    std::set<std::pair<int32_t, int32_t>> token_row_tiles;
    for (const auto& grp : islands.token_groups()) {
        for (const uint32_t mi : grp.members) {
            if (mi < v.map()->powerups().size()) {
                const Tile pt = v.map()->powerups()[mi].tile;
                token_row_tiles.insert({pt.x, pt.y});
            }
        }
    }

    for (const auto& p : v.powerups()) {
        if (p.standing_ant != 0 || token_row_tiles.count({p.tile.x, p.tile.y}) != 0) continue;
        if (hat_camped(v, p.tile)) continue;
        const std::set<int32_t> parts = parts_at(p.tile, 1);
        if (parts.size() < 2u) continue;
        bool has_ant_side = false;
        bool has_goal_side = false;
        for (const int32_t c : parts) {
            if (ants_in[c] > 0) has_ant_side = true;
            if (c == home_comp || piles_in[c] > 0) has_goal_side = true;
        }
        if (!has_ant_side || !has_goal_side) continue;

        const std::vector<int32_t> field = MapInfo::cost_field_onto(grid, mask, v.seat(), p.tile, v.walk_context());
        if (field.empty()) continue;
        const AntView* best = nullptr;
        int32_t best_rank = 1 << 28;
        for (const auto& a : v.mine()) {
            if (!grid.in_bounds(a.tile) || a.holding || a.carried_points > 0 || a.hp < 4) continue;
            if (!a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id) || a.id == reset_ant) continue;
            if (v.powerup_at(a.tile) != nullptr || sole_fire_vip(v, a)) continue;
            const int32_t c = label[idx(a.tile)];
            if (parts.count(c) == 0) continue;
            const bool stuck_non_worker = a.type != Type::Worker && a.type != Type::Swimmer &&
                (a.state == sim::UnitState::CantGo ||
                 (a.idle() && members[a.id].idle_since != 0 && v.tick() >= members[a.id].idle_since + 60u)) &&
                c != home_comp && piles_in[c] == 0;
            if (a.type != Type::Worker && !stuck_non_worker) continue;
            const int32_t cost = field[idx(a.tile)];
            if (cost < 0 || MapInfo::walking_ticks(cost) > 1600) continue;
            // Prefer stranded non-home ants (and CantGo ants) first, then nearest Worker.
            const int32_t rank = (a.state == sim::UnitState::CantGo ? 0 : 10000) +
                                 (c != home_comp ? 0 : 5000) +
                                 (a.type == Type::Worker ? 0 : 2000) + cost;
            if (rank < best_rank) {
                best_rank = rank;
                best = &a;
            }
        }
        if (!best) continue;
        Orders clear_plug;
        clear_plug.pick_up(best->id, p.tile, Priority::Urgent);
        if (issue(v, out, clear_plug.intents().front())) return true;
    }
    return false;
}

}  // namespace ants::ai
