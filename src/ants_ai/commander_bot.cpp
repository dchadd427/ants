#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/reach_guard.hpp"
#include "ants_ai/tactics_guards.hpp"

namespace ants::ai {
namespace {

HarvestTask::Params harvesting() {
    HarvestTask::Params p;
    p.extra_types = 0x3f;
    p.cantgo_aware = true;
    p.denial_order = true;
    p.fire_aware = true;
    p.bank_quiet = true;
    p.gate_gap_ticks = 47;
    p.max_ants_per_look = 8;
    return p;
}

}  // namespace

CommanderBot::CommanderBot(Level level) : level_(level) {}
CommanderBot::~CommanderBot() = default;

CommanderBot::State::State(Level level, const BotContext& c)
    : params(CommanderParams::for_level(level)), profile(c.profile), trace(c.trace), rng(c.rng_seed), harvest(1, harvesting()) {
    // All levels use the same mechanics. Profile timings come from BotController.
    profile.value_aware_piles = true;
    profile.max_ants_per_pile = 8;
    tactics.plan = plan_for(Level::Hard);
    tactics.plan.fight_plan = true;
    tactics.plan.bomb_detour = 2;
    ExpeditionTask::Params route;
    route.timed_row = true;
    route.crew_spare = 1;
    route.release_spares = true;
    route.rows_after = 1300;
    tactics.plan.island_swarm_swimmers = 8;
    tactics.plan.island_swarm_hp = 2;
    tactics.plan.island_bridge_tiles = 6;
    route.rows_swimmers = 6;
    crew.set_params(route);
    FerryTask::Params trips;
    trips.per_pile = 3;
    trips.rescue_after = 60;
    trips.fail_after = 80;
    trips.reask_ticks = 60;
    trips.reorder_hurt = true;
    trips.reorder_ended = true;
    ferry.set_params(trips);
    miners.attach(&crossing, &crew);
    ledger.set_rank(miners.id(), 4);
    ledger.set_rank(traps.id(), 3);
    crew.attach(&crossing);
    link.attach(&crossing);
    recruits.attach(&crossing);
    ledger.set_rank(raiders.id(), 6);
    ledger.set_rank(breach.id(), 7);
    ledger.set_rank(link.id(), 5);
    ledger.set_rank(tokens.id(), 4);
    ledger.set_rank(recruits.id(), 4);
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = 2;
    ledger.set_rank(crew.id(), 5);
    ledger.set_rank(ferry.id(), 3);
    ledger.set_rank(harvest.id(), 1);
}

void CommanderBot::start(const BotContext& context) { state_ = std::make_unique<State>(level_, context); }
bool CommanderBot::resetting(uint32_t id, sim::TileCoord tile, uint64_t tick) const {
    return state_->last_reset == id && state_->last_bomb == tile && tick <= state_->last_reset_until;
}

const CommanderStats& CommanderBot::stats() const { return state_->stats; }
SquadPhase CommanderBot::phase() const { return state_->phase; }
ColonyGoal CommanderBot::goal() const { return state_->plan.goal; }

bool CommanderBot::State::valid_click(const BotView& v, const Intent& intent) const {
    const auto& c = intent.command;
    const auto reject = [&](const char* why) {
        if (trace) emit_bot_trace_suppress(*trace, v.tick(), v.seat(), why, c);
        return false;
    };
    if (pending || v.tick() < next_click) return reject("attention");
    if (focus != c.ants && v.tick() < next_focus) return reject("focus");
    if (c.ants.size() > std::min(kHudAntCap, profile.max_ants_per_command)) return reject("group_size");
    using Kind = sim::CommandType;
    const Tile t{c.tile_x, c.tile_y};
    const bool aimed = c.type == Kind::GroupMove || c.type == Kind::GroupSpecial || c.type == Kind::GroupAttack;
    if (aimed) {
        if (!v.grid().in_bounds(t) || (v.powerup_at(t) != nullptr) != intent.pickup) return reject("target");
        if (!v.hill_enterable()) {
            const Tile base = v.map()->hill(v.seat()).origin;
            if (t.x >= base.x && t.x <= base.x + 3 && t.y >= base.y && t.y <= base.y + 3) return reject("closed_hill");
        }
        const auto here = [t](const AntView& a) { return a.tile == t; };
        if (c.type == Kind::GroupSpecial && (v.dying_at(t) || std::any_of(v.mine().begin(), v.mine().end(), here) ||
            std::any_of(v.others().begin(), v.others().end(), here))) return reject("occupied");
        if (c.type == Kind::GroupAttack) {
            if (std::none_of(v.others().begin(), v.others().end(), [&](const AntView& a) {
                return here(a) && a.team != v.ally() && a.hp;
            })) return reject("lost_target");
            for (const auto& h : v.grid().anthills()) {
                const auto dx = t.x - static_cast<int32_t>(h.x);
                const auto dy = t.y - static_cast<int32_t>(h.y);
                if (dx >= 0 && dx < 4 && dy >= 0 && dy < 4) return reject("mound");
            }
        }
        bool launch = false;
        for (const auto id : c.ants) {
            const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
            if (it == v.mine().end() || !it->takes_orders()) return reject("unavailable");
            if (refusals.is_blocked(id, c.type, t, v.tick())) return reject("refusal");
            if (c.type == Kind::GroupMove && v.grid().has_bomb_at(t)) {
                const bool reset = reset_ant == id && !reset_sent && t == reset_bomb &&
                    v.game_mode() == sim::GameMode::HighestScore && it->hp <= GateInfo::kBombHp;
                if (c.ants.size() != 1 || (!reset && !safe_launch(v, *it, t))) return reject("unsafe_launch");
                launch = true;
            }
            if (!launch && c.type != Kind::GroupSpecial && is_hazard_tile(v.grid(), t, it->type) &&
                !v.grid().get_cell(t).has_completed_bridge()) return reject("hazard");
        }
        // Ask the detour planner about just this click. A split or waypoint is
        // not acceptance of the requested action. Let its owner replan.
        Orders probe;
        probe.edit().push_back(intent);
        if (!ReachGuard::filter(v, v.seat(), probe).empty()) return reject("unreachable");
        if (!launch && !v.bombs().empty()) {
            BombDetour detour;
            detour.apply(v, tactics.plan, profile, probe);
            if (detour.refused_long() || detour.detours() || probe.intents().size() != 1) return reject("bomb_route");
        }
    }
    return true;
}

bool CommanderBot::State::issue(const BotView& v, Orders& out, Intent intent, const Orders* batch) {
    if (!out.intents().empty() || !valid_click(v, intent)) return false;
    const auto& c = intent.command;
    if (intent.chain) {
        if (!batch || intent.step || c.ants.size() != 1) return false;
        // One pilot crossing a straight token row. Validate each click at
        // this look and keep the selection locked until every fate arrives.
        std::vector<ChainStep> clicks;
        for (const auto& item : batch->intents()) {
            if (item.chain != intent.chain) continue;
            const auto& step = item.command;
            if (step.type != sim::CommandType::GroupMove || step.ants != c.ants || item.step != clicks.size() ||
                (item.step && (!item.gap_lo || !valid_click(v, item)))) return false;
            clicks.push_back({{step.tile_x, step.tile_y}, item.pickup, item.gap_lo, item.gap_hi});
        }
        out.chain(c.ants.front(), clicks, intent.priority);
        chain_left = clicks.size();
    } else {
        out.edit().push_back(intent);
    }
    focus = c.ants;
    pending = true;
    return true;
}

void CommanderBot::on_command(const sim::Command& c, Fate fate, uint64_t tick) {
    auto& s = *state_;
    if (s.chain_left) --s.chain_left;
    s.pending = s.chain_left != 0;
    if (s.reset_ant && !s.reset_sent) {
        if (fate == Fate::Sent) {
            s.reset_sent = true;
            s.last_reset = s.reset_ant;
            s.last_bomb = s.reset_bomb;
            s.last_reset_until = s.reset_until;
        } else s.reset_ant = 0;
    }
    s.harvest.on_command(c, fate, tick);
    s.link.on_command(c, fate, tick);
    s.recruits.on_command(c, fate, tick);
    s.traps.on_command(c, fate, tick);
    s.tokens.on_command(c, fate, tick);
    s.crew.on_command(c, fate, tick);
    s.raiders.on_command(c, fate, tick);
    s.breach.on_command(c, fate, tick);
    s.ferry.on_command(c, fate, tick);
    if (fate != Fate::Sent) {
        for (auto id : c.ants) {
            auto it = s.members.find(id);
            if (it != s.members.end()) it->second.action = State::Action::Harvest;
        }
        s.march_again = 0;
        return;
    }
    s.refusals.sent(c, tick);
    if (s.released && tick == s.last_release) ++s.stats.simultaneous_violations;
    if (c.type == sim::CommandType::GroupAttack && c.ants.size() == 1) {
        // Repeated blows by the same ant on the same victim are one engagement.
        if (!s.solo_tick || s.solo_actor != c.ants.front() || s.solo_target != s.target || tick - s.solo_tick > kFollowUpWindow)
            ++s.stats.solo_engagements;
        s.solo_actor = c.ants.front();
        s.solo_target = s.target;
        s.solo_tick = tick;
    } else if (c.type == sim::CommandType::GroupAttack) {
        s.solo_tick = 0;
    }
    s.released = true;
    s.last_release = tick;
    // A timed series keeps the same ant selected. Pay for each release
    // before admitting the next order, including short gaps within it.
    s.next_click = std::max(s.next_click, tick) + (1200u + s.params.apm - 1u) / s.params.apm;
    s.next_focus = tick + s.params.focus_ticks;
}

void CommanderBot::think(const BotView& v, Orders& orders) {
    if (!v.has_grid() || !v.map()) return;
    auto& s = *state_;
    s.run(v, orders);
    // Observe the final assignment, including temporary island crews.
    for (const auto& a : v.mine()) {
        const auto role = s.assignment(a.id);
        auto& previous = s.observed.try_emplace(a.id, role).first->second;
        if (previous != role) ++s.stats.owner_flips;
        previous = role;
    }
}

void CommanderBot::State::run(const BotView& v, Orders& out) {
    refusals.look(v);
    ledger.forget_missing(v.mine());
    for (auto it = members.begin(); it != members.end();) {
        if (std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) { return a.id == it->first; })) {
            flights.erase(it->first);
            observed.erase(it->first);
            it = members.erase(it);
        } else ++it;
    }
    for (const auto& a : v.mine()) {
        if (a.type == Type::Bomber) {
            ++stats.bomber_samples;
            if (a.idle() && !a.holding && !v.has_pending_path(a.id)) ++stats.bomber_idle;
        }
    }
    if (v.tick() >= next_plan) command(v);
    if (pending || v.tick() < next_click) return;
    const auto& home = v.map()->hill(v.seat());
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (a.idle() && v.tick() >= m.retry && (m.action == Action::Ignite || m.action == Action::Extinguish ||
            m.action == Action::Bridge)) m.action = Action::Harvest;
        if (m.action == Action::Heal && a.hp > 3) m.action = Action::Harvest;
        if (!a.takes_orders() || a.holding || a.hp > 3 || !home.present || !v.hill_enterable()) continue;
        if (m.action == Action::Heal && !a.idle()) continue;
        Tile destination = home.entrance;
        if (!v.bombs().empty() && !heal_route(v, a, destination)) continue;
        Orders heal;
        heal.move({a.id}, destination, Priority::Urgent);
        if (issue(v, out, heal.intents().front())) {
            m.action = Action::Heal;
            return;
        }
    }
    if (v.game_mode() == sim::GameMode::Kills187) {
        combat(v, out);
        return;
    }
    if (reset_trapped(v, out)) return;
    if ((lockout || pursuit) && finish(v, out)) return;
    if (control(v, out)) return;
    if (lockout || pursuit) {
        if (!deposit(v, out)) economy(v, out);
        return;
    }
    if (std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& bomb) {
        return bomb.owner != v.seat() && bomb.owner != v.ally();
    }) && route_food(v, out)) return;
    if (sealed) {
        if (island_orders(v, out)) return;
        const bool recruiting = crossing.active() && !islands.token_groups().empty();
        // Give the expedition first claim on pilots until the initial
        // ferry cycle is established. Then fly spare carriers to food.
        if (((!recruiting || v.tick() > 3400) && vault_orders(v, out)) || deposit(v, out)) return;
        if (recruiting) dispatch_task(tokens, v, out);
        else if (crossing.active()) economy(v, out);
        return;
    }
    if (deposit(v, out)) return;
    if (island_orders(v, out)) return;
    if (long_haul) {
        raiders.set_launching(true);
        // Give scouts six seconds to claim tokens. Keep the rest hauling
        // unless an opposing specialist makes further recruitment worthwhile.
        const bool recruit = v.tick() < 120 || std::any_of(v.others().begin(), v.others().end(),
            [&](const AntView& e) { return e.team != v.ally() && e.type != Type::Worker; });
        if (dispatch_task(raiders, v, out) || (recruit && pickup(v, out))) return;
    }
    if (combat(v, out)) return;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (assignment(a.id) != m.role) continue;
        const bool dispatch = m.action == Action::Harvest && a.state == sim::UnitState::Walking;
        if ((!a.idle() && !dispatch) || a.holding || a.carried_points || m.action == Action::Heal || v.tick() < m.retry) continue;
        switch (m.role) {
            case Role::Bomber: if (bomber(v, out, a, m)) return; break;
            case Role::Thief: if (!long_haul && thief(v, out, a, m)) return; break;
            case Role::Fire: if (firefighter(v, out, a, m)) return; break;
            case Role::Swimmer: if (swimmer(v, out, a, m)) return; break;
            default: break;
        }
    }
    if (v.mine().size() < 3 && v.eggs() && !v.hatching() && v.score() >= 200 && hatch_pays(hatch_case(v, *v.map(), v.seat()))) {
        Orders hatch;
        hatch.hatch();
        if (issue(v, out, hatch.intents().front())) return;
    }
    if (!long_haul && pickup(v, out)) return;
    economy(v, out);
}

CommanderBot::State::Role CommanderBot::State::assignment(uint32_t id) const {
    const auto owner = ledger.owner(id);
    if (owner == raiders.id()) return Role::Thief;
    if (owner == breach.id() || flights.count(id)) return Role::Vault;
    if (owner == miners.id() || owner == traps.id()) return Role::Bomber;
    if (owner == crew.id()) return Role::Expedition;
    if (owner == ferry.id()) return Role::Ferry;
    if (owner == link.id()) return Role::Link;
    if (owner == tokens.id() || owner == recruits.id()) return Role::Recruit;
    const auto it = members.find(id);
    return it == members.end() ? Role::Economy : it->second.role;
}

bool CommanderBot::State::island_orders(const BotView& v, Orders& out) {
    Orders scratch;
    TaskContext context{v, scratch, ledger, profile, *v.map(), v.seat()};
    if (!crossing.probe(context)) return false;
    if (!sealed) {
        // Contest the exposed land pile before committing to the lake.
        if (v.tick() < 1000) {
            for (const auto& p : v.piles()) {
                const auto* pile = v.map()->pile(p.index);
                if (!pile || (limits.count(p.index) && !limits.at(p.index))) continue;
                const auto& path = pile->approach[v.seat()];
                if (!path.reachable()) continue;
                bool contested = false;
                for (const auto& e : v.others()) {
                    if (e.team != v.ally() && e.tile.chebyshev_dist(p.anchor) < 14) contested = true;
                }
                if (!contested) continue;
                std::vector<uint32_t> ids;
                for (const auto& a : v.mine()) if (a.idle() && !a.holding && !v.has_pending_path(a.id)) ids.push_back(a.id);
                if (ids.empty()) continue;
                Orders rush;
                rush.move(ids, path.click);
                if (issue(v, out, rush.intents().front())) return true;
            }
        }
        return dispatch_task(ferry, v, out);
    }
    tactics.island_play = true;
    tactics.surplus = harvest.unplaced();
    // Leave the first digger on flower recruitment. Once ferries have
    // had time to establish their loops, open longer links for cargo.
    tactics.plan.bridge_loaded = v.tick() > 6000;
    raiders.set_launching(true);
    tactics.endraid = v.tick() >= tactics.plan.endraid_from && v.ticks_left() > 2400;
    tactics.wants[static_cast<size_t>(Type::Thief)] = tactics.endraid ? 2 : 0;
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = 2;
    // Block theft at the hill once the launch crew has finished.
    if (v.tick() > 2200 && raid.x >= 0) {
        const auto& hill = v.map()->hill(v.seat());
        for (const auto& a : v.mine()) {
            if (a.type != Type::Bomber || a.holding || !a.idle() || v.has_pending_path(a.id) ||
                v.map()->ant_component(v.seat(), a.tile) != v.map()->hill_component(v.seat()) ||
                members[a.id].retry > v.tick() || ledger.owner(a.id) == crew.id()) continue;
            for (Tile t : east_tiles(hill)) {
                if (bomb_ground(v.grid(), t) && cast(v, out, a, members[a.id], t, Action::Plant)) return true;
            }
        }
    }
    // Fly the initial crew to the token row. Spare ants can then
    // recruit at flower drops while Swimmers maintain links and ferry.
    return dispatch_task(crew, v, out) || dispatch_task(miners, v, out) || dispatch_task(recruits, v, out) ||
           dispatch_task(link, v, out) || dispatch_task(raiders, v, out) || dispatch_task(ferry, v, out) ||
           dispatch_task(traps, v, out);
}

// One doorway click instead of a sequence of staging clicks. Trade a tile
// of walking for ten points of cargo. Leave time for other jobs on busy hills.
bool CommanderBot::State::deposit(const BotView& v, Orders& out) {
    const auto& home = v.map()->hill(v.seat());
    if (v.tick() < bank_after || !home.present) return false;
    const AntView* first = nullptr;
    const auto cost = [&](const AntView& a) {
        const int32_t dx = std::abs(a.tile.x - home.queue.x);
        const int32_t dy = std::abs(a.tile.y - home.queue.y);
        return 10 * std::max(dx, dy) + 4 * std::min(dx, dy) - a.carried_points;
    };
    for (const auto& a : v.mine()) {
        if (!a.holding || !a.takes_orders() || a.tile.chebyshev_dist(home.queue) > 10) continue;
        if (!first || cost(a) < cost(*first)) first = &a;
    }
    if (first) {
        Orders deposit;
        deposit.move({first->id}, home.entrance, Priority::Urgent);
        if (issue(v, out, deposit.intents().front())) {
            // Leave longer gaps for escorts in a busy land economy.
            const auto gap = crossing.active() || long_haul ? 39u : 55u;
            bank_after = v.tick() + (v.mine().size() <= 3 ? 23u : gap);
            return true;
        }
    }
    return false;
}

bool CommanderBot::State::dispatch_task(Task& task, const BotView& v, Orders& out) {
    Orders candidates;
    TaskContext context{v, candidates, ledger, profile, *v.map(), v.seat()};
    task.step(context);
    // Release unissued proposals without teaching the task that the
    // destination was bad. Only issue() can consume the current click.
    uint32_t accepted = 0;
    for (const auto& in : candidates.intents()) {
        if (in.chain && in.chain == accepted) continue;
        if (issue(v, out, in, &candidates)) accepted = in.chain;
        else task.on_command(in.command, Fate::Expired, v.tick());
    }
    return !out.intents().empty();
}

void CommanderBot::State::economy(const BotView& v, Orders& out) {
    constexpr TaskId reserved = 2;
    ledger.release_all(reserved);
    ledger.set_rank(reserved, 10);
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (assignment(a.id) != m.role) continue;
        const bool fetching = (long_haul || crossing.active()) && v.tick() < m.retry;
        if ((lockout && (a.type == Type::Combat || a.type == Type::Fire || a.type == Type::Swimmer)) ||
            (pursuit && (a.type == Type::Thief || a.type == Type::Swimmer)) ||
            m.role == Role::Assault || m.action != Action::Harvest || fetching) ledger.take(a.id, reserved);
    }
    dispatch_task(harvest, v, out);
}

}  // namespace ants::ai
