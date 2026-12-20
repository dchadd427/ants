#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/reach_guard.hpp"

namespace ants::ai {
namespace {

HarvestTask::Params harvesting() {
    HarvestTask::Params p;
    p.extra_types = 0x3f;
    p.cantgo_aware = true;
    p.contest_aware = true;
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
}

void CommanderBot::start(const BotContext& context) { state_ = std::make_unique<State>(level_, context); }
const CommanderStats& CommanderBot::stats() const { return state_->stats; }
SquadPhase CommanderBot::phase() const { return state_->phase; }
ColonyGoal CommanderBot::goal() const { return state_->plan.goal; }

bool CommanderBot::State::issue(const BotView& v, Orders& out, Intent intent) {
    const auto& c = intent.command;
    const auto reject = [&](const char* why) {
        if (trace) emit_bot_trace_suppress(*trace, v.tick(), v.seat(), why, c);
        return false;
    };
    if (pending || v.tick() < next_click || !out.intents().empty()) return reject("attention");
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
        for (const auto id : c.ants) {
            const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
            if (it == v.mine().end() || !it->takes_orders()) return reject("unavailable");
            if (refusals.is_blocked(id, c.type, t, v.tick())) return reject("refusal");
            if (c.type != Kind::GroupSpecial && is_hazard_tile(v.grid(), t, it->type) &&
                !v.grid().get_cell(t).has_completed_bridge()) return reject("hazard");
        }
        // Ask the detour planner about just this click. A split or waypoint is
        // not acceptance of the requested action. Let its owner replan.
        Orders probe;
        probe.edit().push_back(intent);
        if (!ReachGuard::filter(v, v.seat(), probe).empty()) return reject("unreachable");
        if (!v.bombs().empty()) {
            BombDetour detour;
            detour.apply(v, tactics.plan, profile, probe);
            if (detour.refused_long() || detour.detours() || probe.intents().size() != 1) return reject("bomb_route");
        }
    }
    focus = c.ants;
    pending = true;
    out.edit().push_back(std::move(intent));
    return true;
}

void CommanderBot::on_command(const sim::Command& c, Fate fate, uint64_t tick) {
    auto& s = *state_;
    s.pending = false;
    s.harvest.on_command(c, fate, tick);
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
    s.next_click = tick + (1200u + s.params.apm - 1u) / s.params.apm;
    s.next_focus = tick + s.params.focus_ticks;
}

void CommanderBot::think(const BotView& v, Orders& orders) {
    if (v.has_grid() && v.map()) state_->run(v, orders);
}

void CommanderBot::State::run(const BotView& v, Orders& out) {
    refusals.look(v);
    ledger.forget_missing(v.mine());
    for (auto it = members.begin(); it != members.end();) {
        if (std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) { return a.id == it->first; }))
            it = members.erase(it);
        else ++it;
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
        if (m.action == Action::Heal && a.hp > 3) m.action = Action::Harvest;
        if (!a.takes_orders() || a.holding || a.hp > 3 || !home.present || !v.hill_enterable()) continue;
        if (m.action == Action::Heal && !a.idle()) continue;
        Orders heal;
        heal.move({a.id}, home.entrance, Priority::Urgent);
        if (issue(v, out, heal.intents().front())) {
            m.action = Action::Heal;
            return;
        }
    }
    if (combat(v, out) || v.game_mode() == sim::GameMode::Kills187) return;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        const bool dispatch = m.action == Action::Harvest && a.state == sim::UnitState::Walking;
        if ((!a.idle() && !dispatch) || a.holding || a.carried_points || m.action == Action::Heal || v.tick() < m.retry) continue;
        switch (m.role) {
            case Role::Bomber: if (bomber(v, out, a, m)) return; break;
            case Role::Thief: if (thief(v, out, a, m)) return; break;
            case Role::Fire: if (firefighter(v, out, a, m)) return; break;
            case Role::Swimmer: if (swimmer(v, out, a, m)) return; break;
            default: break;
        }
    }
    if (v.mine().size() <= 1 && v.eggs() && !v.hatching() && v.score() >= 400 && v.ticks_left() > 2400) {
        Orders hatch;
        hatch.hatch();
        if (issue(v, out, hatch.intents().front())) return;
    }
    if (pickup(v, out)) return;
    economy(v, out);
}

void CommanderBot::State::economy(const BotView& v, Orders& out) {
    constexpr TaskId reserved = 2;
    ledger.release_all(reserved);
    ledger.set_rank(reserved, 10);
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (m.role == Role::Assault || m.action != Action::Harvest) ledger.take(a.id, reserved);
    }
    Orders candidates;
    TaskContext context{v, candidates, ledger, profile, *v.map(), v.seat()};
    harvest.step(context);
    for (const auto& in : candidates.intents()) {
        // A budget rejection must free the pending record without blacklisting the pile.
        if (!issue(v, out, in)) harvest.on_command(in.command, Fate::Expired, v.tick());
    }
}

}  // namespace ants::ai
