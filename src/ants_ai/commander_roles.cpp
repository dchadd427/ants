// Specialist roles: the wall keeper, casts, Thief, Fire Ant, Swimmer, Bomber, and hat pickups.
#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>

#include "ants_ai/contact_eta.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_util::power;

bool CommanderBot::State::repair(const BotView& v, GatedOrders& out) {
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
            } else {
                if (params.peel_defense && a.hp >= 5 && a.tile.chebyshev_dist(t) <= 3) {
                    const AntView* blocker = nullptr;
                    for (const AntView* e : enemies(v)) {
                        if (e->tile == t && threat_ok(v, *e, kSkipHats | kSkipMound)) {
                            blocker = e;
                            break;
                        }
                    }
                    if (blocker && (blocker->type == Type::Thief || blocker->type == Type::Worker ||
                                    power(a) + ally_strength(v, t, 2) >= enemy_strength(v, t, 2))) {
                        Orders peel;
                        peel.attack({a.id}, t, Priority::Urgent, true);
                        if (issue(v, out, peel.intents().front())) return true;
                    }
                }
                if (cast(v, out, a, m, t, Action::Ignite)) return true;
            }
        }
    }
    return false;
}

bool CommanderBot::State::cast(const BotView& v, GatedOrders& out, const AntView& a, Member& m, Tile site, Action action) {
    // Raid clicks name a mound, not an adjacent construction tile.
    if (site.x < 0 || (action != Action::Raid && cast_threatened(v, a, site))) {
        m.action = Action::Harvest;
        return false;
    }
    Orders order;
    order.special(a.id, site);
    if (!issue(v, out, order.intents().front())) return false;
    if (last_issue_detoured) {
        m.action = Action::Harvest;
        m.retry = v.tick() + 15;
        return true;
    }
    m.action = action;
    m.site = site;
    m.retry = v.tick() + profile.reaction_delay + 40;
    return true;
}

bool CommanderBot::State::release_thief(const BotView& v, GatedOrders& out, const AntView& a, Member& m) {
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

bool CommanderBot::State::thief(const BotView& v, GatedOrders& out, const AntView& a, Member& m) {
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

bool CommanderBot::State::firefighter(const BotView& v, GatedOrders& out, const AntView& a, Member& m) {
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

bool CommanderBot::State::swimmer(const BotView& v, GatedOrders& out, const AntView& a, Member& m) {
    return cast(v, out, a, m, bridge, Action::Bridge);
}

bool CommanderBot::State::bomber(const BotView& v, GatedOrders& out, const AntView& a, Member& m) {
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

bool CommanderBot::State::pickup(const BotView& v, GatedOrders& out) {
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
    int64_t open_food = 0;
    for (const auto& pv : v.piles()) {
        if (!pv.lunchbox) open_food += static_cast<int64_t>(pv.remaining) * static_cast<int64_t>(pv.value);
    }
    const bool any_base_backoff = std::any_of(enemy_base_backoff_until.begin(), enemy_base_backoff_until.end(),
                                              [&](uint64_t until) { return v.tick() < until; });
    const size_t living_workers = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
        return a.type == Type::Worker && a.hp > 0;
    }));
    const size_t living_combat = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
        return a.type == Type::Combat && a.hp > 0;
    }));
    const size_t combat_cap = [&]() -> size_t {
        if (!params.colony_hygiene || v.piles().empty()) return v.ally() < sim::MAX_PLAYERS ? 3u : 2u;
        // Situational Combat valuation: cap at 2 per seat on open food maps (matching a cohesive 2-Combat pair),
        // and trim to 1 per seat while backing off a defended base / bleeding losses with abundant open food.
        if (defend_until <= v.tick() && v.tick() >= 2400u && open_food >= 1000 &&
            (any_base_backoff || recent_losses.size() >= 2u)) {
            return 1u;
        }
        return 2u;
    }();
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
        }) >= static_cast<ptrdiff_t>(p.kind == Type::Swimmer ? 4u : p.kind == Type::Combat ? combat_cap : 1u)) continue;
        // Phase 26.5: never convert the colony's last pure Worker into an extra Combat Ant while open food awaits.
        if (params.colony_hygiene && p.kind == Type::Combat && open_food >= 400 && defend_until <= v.tick() &&
            !fire_caged && v.mine().size() >= 4u && living_workers <= 1u && living_combat >= 1u) continue;
        if (long_haul && std::any_of(members.begin(), members.end(), [&](const auto& m) {
            return m.second.retry > v.tick() && m.second.site.chebyshev_dist(p.tile) <= 2;
        })) continue;
        const bool urgent_fire_hat = params.cage_breach && fire_caged && p.kind == Type::Fire;
        if (!urgent_fire_hat && hat_camped(v, p.tile)) {
            ++stats.camped_hats_skipped;
            continue;
        }
        const auto& home_hill = v.map()->hill(v.seat());
        const int32_t max_combat_dist = (defend_until > v.tick() || v.tick() < 600u) ? 26 : 24;
        for (const auto& a : v.mine()) {
            if ((long_haul || crossing.active()) && (v.has_pending_path(a.id) || v.tick() < members[a.id].retry)) continue;
            const bool type_ok = a.type == Type::Worker || (urgent_fire_hat && a.type != Type::Fire);
            if (!urgent_fire_hat && (assignment(a.id) != Role::Economy || members[a.id].role != Role::Economy || members[a.id].action != Action::Harvest)) continue;
            const int32_t d_hat = a.tile.chebyshev_dist(p.tile);
            if (!type_ok || !a.idle() || a.holding || d_hat >= distance) continue;
            if (params.colony_hygiene && p.kind == Type::Combat && open_food >= 400 && d_hat > max_combat_dist) continue;
            if (params.peel_defense && !urgent_fire_hat && v.tick() < home_invasion_until &&
                home_hill.present && a.tile.chebyshev_dist(home_hill.entrance) <= 14 && d_hat > 4) continue;
            if (trapped_in_fire_cage(v, a) && EngineWalks(v).click(a, p.tile) == EngineWalks::Walk::None) continue;
            distance = d_hat;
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
