#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>

#include "ants_ai/contact_eta.hpp"
#include "ants_ai/group_fight.hpp"

namespace ants::ai {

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
            order.move(pack, fallback.x >= 0 && fallback.chebyshev_dist(site) > 5 ? fallback : home.queue);
        } else if (victim && v.powerup_at(victim->tile)) {
            // Disengage on an occupied token. Only pickup clicks are legal there.
            order.move(pack, home.queue);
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
            Orders pivot;
            pivot.move({a.id}, fallback.x >= 0 ? fallback : home.queue);
            if (issue(v, out, pivot.intents().front())) {
                ledger.take(a.id, 2);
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

// Knockback scatters the pack. Retarget from the nearest ready member,
// valuing a missing hit point as two tiles and a carrier as six.
bool CommanderBot::State::pursue(const BotView& v, Orders& out, const std::vector<const AntView*>& fighters) {
    const bool brawl = v.game_mode() == sim::GameMode::Kills187;
    const bool duel = brawl && v.mine().size() == 1;
    const AntView* prey = nullptr;
    int32_t best = 100000;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || e.state == sim::UnitState::Knockback ||
            e.state == sim::UnitState::EnteringBase || e.state == sim::UnitState::Drowning) continue;
        for (const auto* a : fighters) {
            if (!a->takes_orders()) continue;
            const int32_t cost = 10 * a->tile.chebyshev_dist(e.tile) + 20 * e.hp - (e.holding ? 60 : 0);
            if (cost < best) {
                best = cost;
                prey = &e;
            }
        }
    }
    if (!prey) {
        if (v.others().empty()) phase = SquadPhase::Withdraw;
        return false;
    }
    std::vector<uint32_t> pack;
    for (const auto* a : fighters) {
        if (a->takes_orders() && (a->idle() || a->tile.chebyshev_dist(prey->tile) <= 5)) pack.push_back(a->id);
    }
    if (pack.empty()) return false;
    // A single follow-up is legal in a multi-target melee after the
    // squad has engaged. Opening attacks still require assembly.
    if (pack.size() == 1 && !duel && (!brawl || v.others().size() == 1)) return false;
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
        if (members[a.id].action == Action::Heal || a.holding) {
            phase = SquadPhase::Assemble;
            return false;
        }
        fighters.push_back(&a);
        pack.push_back(a.id);
    }
    if (pack.empty()) {
        phase = SquadPhase::Assemble;
        return false;
    }
    const auto& home = v.map()->hill(v.seat());
    const Tile lead = fighters.front()->tile;
    const bool duel = brawl && v.mine().size() == 1;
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
        if (home.present && lead.chebyshev_dist(home.queue) > 4 && !move(home.queue)) return false;
        phase = SquadPhase::Assemble;
        target = 0;
        return !out.intents().empty();
    }

    const FightPlanTask::Params fight;
    if ((brawl || fighters.front()->type == Type::Combat) && phase == SquadPhase::Engage) {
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
    const Tile anchor = plan.goal == ColonyGoal::Defend ? home.entrance : lead;
    for (const auto& e : v.others()) {
        if (e.team == v.ally() || !e.hp || v.powerup_at(e.tile) || v.grid().get_cell(e.tile).base_owner_team != 255) continue;
        const int32_t d = e.tile.chebyshev_dist(anchor);
        if (plan.goal == ColonyGoal::Defend && d > recruit_reach(tactics.plan)) continue;
        if (e.id == target && d <= fight.contact) {
            victim = &e;
            break;
        }
        if (!victim || d < victim->tile.chebyshev_dist(anchor)) victim = &e;
    }
    if (!victim) {
        phase = SquadPhase::Withdraw;
        return false;
    }
    const int32_t distance = lead.chebyshev_dist(victim->tile);
    // Let a moving enemy come into reach. Break a standoff after a minute.
    if (brawl && v.others().size() > 1 && distance > 3 && v.tick() < 1200) return false;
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
    if (!brawl && fighters.front()->type != Type::Combat) {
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

bool CommanderBot::State::thief(const BotView& v, Orders& out, const AntView& a, Member& m) {
    if (m.action == Action::Raid) {
        m.action = Action::Harvest;
        m.retry = v.tick() + 100;
        return false;
    }
    if (raid.x < 0) return false;
    // Don't loop on refused mound clicks. A thief needs an open approach.
    const auto& grid = v.grid();
    const Tile hole{raid.x + 2, raid.y + 1};
    bool open = false;
    for (int32_t dy = -1; dy <= 1; ++dy) {
        const Tile entry{hole.x + 1, hole.y + dy};
        if (MapInfo::walkable(grid, v.seat(), entry, v.walk_context()) && !grid.has_bomb_at(entry)) open = true;
    }
    if (!open) return false;
    for (const auto& t : {raid, Tile{raid.x + 1, raid.y}, Tile{raid.x, raid.y + 1}}) {
        if (cast(v, out, a, m, t, Action::Raid)) return true;
    }
    return false;
}

bool CommanderBot::State::firefighter(const BotView& v, Orders& out, const AntView& a, Member& m) {
    if (plan.goal == ColonyGoal::Breach) {
        return cast(v, out, a, m, v.grid().has_fire_at(fire) ? fire : Tile{-1, -1}, Action::Extinguish);
    }
    return cast(v, out, a, m, bomb_ground(v.grid(), fire) ? fire : Tile{-1, -1}, Action::Ignite);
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
        if (!home.present || a.tile.chebyshev_dist(home.queue) <= 2) {
            m.action = Action::Harvest;
            return false;
        }
        Orders back;
        back.move({a.id}, home.queue);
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
    if (std::abs(a.tile.x - mine.x) + std::abs(a.tile.y - mine.y) == 1) return cast(v, out, a, m, mine, Action::Plant);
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
            if (!a.idle() || a.holding || a.type == Type::Thief) continue;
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
        const bool disarm = p.kind == Type::Bomber && mine.x >= 0 && v.grid().has_bomb_at(mine);
        const bool steal = p.kind == Type::Thief && plan.goal == ColonyGoal::Endgame && raid.x >= 0;
        if (p.kind != Type::Fire && p.kind != Type::Swimmer && p.kind != Type::Combat && !disarm && !steal) continue;
        if ((!long_haul && pickup_after[p.kind] > v.tick()) || p.standing_team != 255 || (p.kind == Type::Swimmer && bridge.x < 0) ||
            (p.kind == Type::Fire && fire.x < 0 && raid.x < 0)) continue;
        if (std::count_if(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.type == p.kind;
        }) >= (p.kind == Type::Combat ? 3 : 1)) continue;
        if (long_haul && std::any_of(members.begin(), members.end(), [&](const auto& m) {
            return m.second.retry > v.tick() && m.second.site.chebyshev_dist(p.tile) <= 2;
        })) continue;
        for (const auto& a : v.mine()) {
            if ((long_haul || crossing.active()) && (v.has_pending_path(a.id) || v.tick() < members[a.id].retry)) continue;
            if (a.type != Type::Worker || !a.idle() || a.holding || members[a.id].role != Role::Economy ||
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
    return true;
}

}  // namespace ants::ai
