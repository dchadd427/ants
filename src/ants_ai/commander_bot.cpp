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

GateTask::Params guiding(const BotContext& context, const CommanderParams& params) {
    GateTask::Params p;
    // Filtered staging clicks are replanned at the next look.
    p.blocked_ticks = 1;
    // A steady stream can preselect the next ant. Mixed trip lengths
    // make early entry clicks collide with the departing ant.
    int fastest = 0, slowest = 0;
    if (context.map) {
        for (const auto& pile : context.map->piles()) {
            const auto trip = MapInfo::trip_ticks_for_cost(pile.approach[context.seat].cost);
            if (trip < 0) continue;
            if (!fastest || trip < fastest) fastest = trip;
            slowest = std::max(slowest, trip);
        }
    }
    if (fastest && static_cast<uint32_t>(slowest - fastest) <= params.focus_ticks)
        p.latency_ticks = params.focus_ticks + context.profile.reaction_delay;
    p.door_yield = true;
    // Phase 16: the ant that already holds the hill queue goes in first.
    p.honor_queue = true;
    return p;
}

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

CommanderBot::CommanderBot(Level level, CommanderStyle style)
    : level_(level), requested_(style), params_(CommanderParams::for_level(level)) {}
CommanderBot::CommanderBot(Level level, CommanderStyle style, const CommanderParams& tuned)
    : CommanderBot(level, style) {
    const auto timing = params_;
    params_ = tuned;
    params_.cadence = timing.cadence;
    params_.minimum_hold = timing.minimum_hold;
    params_.noise = timing.noise;
    params_.apm = timing.apm;
    params_.focus_ticks = timing.focus_ticks;
}
CommanderStyle CommanderBot::style() const { return state_ ? state_->style : requested_; }
CommanderBot::~CommanderBot() = default;

CommanderBot::State::State(Level level, CommanderStyle requested, const CommanderParams& tuned, const BotContext& c)
    // Sample the seat seed without advancing the tactical stream. BotController
    // derives it from the match seed, seat and fixed "commander" kind.
    : style(requested == CommanderStyle::Auto ? static_cast<CommanderStyle>(1 + BotRng(c.rng_seed).below(6)) : requested),
      preference(mix64(c.rng_seed + 1)), params(tuned), profile(c.profile), trace(c.trace),
      rng(c.rng_seed), harvest(1, harvesting()), doorway(11, guiding(c, params)) {
    // All levels use the same mechanics. Profile timings come from BotController.
    profile.value_aware_piles = true;
    profile.max_ants_per_pile = 8;
    tactics.plan = plan_for(Level::Hard);
    auto packs = tactics.plan.brawl;
    packs.follow_up = true;
    // Answering each hit spent a click per blow under the single-click budget
    // and lost 187 duels (Phase 15: 87 vs 69 of 280). Packs keep their victims.
    packs.retaliate_ticks = params.retaliate_ticks;
    packs.chase_timeout_ticks = params.chase_timeout_ticks;
    packs.solo_ants = 0;
    packs.per_target = params.pack_per_target;
    packs.crowd = params.pack_crowd;
    packs.hp_weight = params.pack_hp_weight;
    packs.regap_ticks = params.pack_regap_ticks;
    packs.ring_bonus = 0;
    team_brawl.set_params(packs);
    ledger.set_rank(support.id(), 5);
    guide = level == Level::Hard;
    tactics.plan.bridge_headon = true;
    tactics.plan.strip_fight = true;
    ledger.set_rank(reserved, 10);
    ledger.set_rank(field_work.id(), 6);
    ledger.set_rank(headon.id(), 6);
    ledger.set_rank(strip.id(), 5);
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

void CommanderBot::start(const BotContext& context) {
    state_ = std::make_unique<State>(level_, requested_, params_, context);
}
bool CommanderBot::resetting(uint32_t id, sim::TileCoord tile, uint64_t tick) const {
    return state_->last_reset == id && state_->last_bomb == tile && tick <= state_->last_reset_until;
}

const CommanderStats& CommanderBot::stats() const { return state_->stats; }
SquadPhase CommanderBot::phase() const { return state_->phase; }
ColonyGoal CommanderBot::goal() const { return state_->plan.goal; }
bool CommanderBot::contested() const { return state_->contested; }

bool CommanderBot::State::on_mound(const sim::Grid& grid, Tile t) {
    for (const auto& h : grid.anthills()) {
        const auto dx = t.x - static_cast<int32_t>(h.x);
        const auto dy = t.y - static_cast<int32_t>(h.y);
        if (dx >= 0 && dx < 4 && dy >= 0 && dy < 4) return true;
    }
    return false;
}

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
            if (on_mound(v.grid(), t)) return reject("mound");
        }
        bool close_attack = c.type == Kind::GroupAttack;
        bool launch = false;
        for (const auto id : c.ants) {
            const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
            if (it == v.mine().end() || !it->takes_orders()) return reject("unavailable");
            const auto member = members.find(id);
            if (member != members.end()) {
                const auto& m = member->second;
                if (m.recovering && (c.type != Kind::GroupMove || intent.priority != Priority::Urgent)) return reject("recovering");
                if (repairing && m.role == Role::Fire && !it->holding && !it->carried_points &&
                    t != v.map()->hill(v.seat()).entrance) {
                    const auto ring = east_tiles(v.map()->hill(v.seat()));
                    const bool ignite = c.type == Kind::GroupSpecial && std::find(ring.begin(), ring.end(), t) != ring.end();
                    const bool aside = c.type == Kind::GroupMove && intent.priority == Priority::Urgent;
                    if (!ignite && !aside) return reject("wall");
                }
            }
            if (id != active_pilot && pilot(id)) return reject("pilot");
            if (connected && (it->holding || it->carried_points) && it->state == sim::UnitState::Walking)
                return reject("returning");
            if (it->tile.chebyshev_dist(t) > 2) close_attack = false;
            if (connected && return_lane && it->type != Type::Swimmer && !it->holding && !it->carried_points &&
                c.type == Kind::GroupMove && v.map()->ant_component(v.seat(), it->tile) == v.map()->hill_component(v.seat()) &&
                v.map()->ant_component(v.seat(), t) != v.map()->hill_component(v.seat()) && outbound + c.ants.size() > 2)
                return reject("return_lane");
            if (connected && it->type != Type::Swimmer && c.type == Kind::GroupMove && !intent.chain &&
                !v.grid().has_bomb_at(t) && !v.powerup_at(t) && t != v.map()->hill(v.seat()).entrance &&
                EngineWalks(v).click(*it, t) != EngineWalks::Walk::Clear) return reject("no_walk");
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
        if (!launch && !close_attack && !v.bombs().empty()) {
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
        if (releases.size() + clicks.size() > params.apm) return false;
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
    s.doorway.on_command(c, fate == Fate::Sent ? fate : Fate::Filtered, tick);
    s.support.on_command(c, fate, tick);
    s.team_brawl.on_command(c, fate, tick);
    s.harvest.on_command(c, fate, tick);
    s.link.on_command(c, fate, tick);
    s.recruits.on_command(c, fate, tick);
    s.traps.on_command(c, fate, tick);
    s.tokens.on_command(c, fate, tick);
    s.crew.on_command(c, fate, tick);
    s.raiders.on_command(c, fate, tick);
    s.field_work.on_command(c, fate, tick);
    s.breach.on_command(c, fate, tick);
    s.ferry.on_command(c, fate, tick);
    if (fate != Fate::Sent) {
        for (auto id : c.ants) {
            auto it = s.members.find(id);
            if (it == s.members.end()) continue;
            if (it->second.action == State::Action::Ignite) it->second.retry = 0;
            it->second.action = State::Action::Harvest;
        }
        s.march_again = 0;
        return;
    }
    s.refusals.sent(c, tick);
    while (!s.releases.empty() && tick - s.releases.front() >= 1200) s.releases.pop_front();
    s.releases.push_back(tick);
    s.stats.peak_releases_1200 = std::max<uint64_t>(s.stats.peak_releases_1200, s.releases.size());
    ++s.total;
    if (s.reflex) ++s.stats.reflex_releases;
    if (s.response) {
        ++s.stats.retaliations;
        for (auto id : c.ants) s.struck.erase(id);
    }
    s.stats.tunnel_breaks = s.team_brawl.tunnel_breaks();
    if (c.type == sim::CommandType::SetQueuePoint || c.type == sim::CommandType::SetRallyPoint)
        ++s.stats.hill_point_clicks;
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
    // In score play the controller already holds each click for reaction.
    // Allow aiming during that delay. The release window includes every
    // click of a timed chain regardless of jitter.
    if (!s.brawling) {
        const auto credit = std::min(s.profile.reaction_delay, 1200u / s.params.apm);
        s.next_click -= credit;
        s.next_focus -= std::min(credit, s.params.focus_ticks);
    }
}

void CommanderBot::think(const BotView& v, Orders& orders) {
    if (!v.has_grid() || !v.map()) return;
    auto& s = *state_;
    s.run(v, orders);
    // The 187 hill is closed and its rally clicks only spent the fight budget.
    // Phase 22 (team_rally): a 2v2 colony on open ground spends those clicks on its ants instead. Bridged and
    // sealed maps keep them (ISLANDS 2v2, seeds 31-90: 28 of 120 with them, 21 without).
    if (orders.intents().empty() && !s.pending && v.tick() >= s.next_click && s.releases.size() < s.params.apm &&
        v.game_mode() != sim::GameMode::Kills187 && (v.ally() >= sim::MAX_PLAYERS || s.params.team_rally || s.sealed || s.connected))
        s.hill_points(v, orders);
    // Observe the final assignment, including temporary island crews.
    for (const auto& a : v.mine()) {
        const auto role = s.assignment(a.id);
        auto& previous = s.observed.try_emplace(a.id, role).first->second;
        if (previous != role) ++s.stats.owner_flips;
        previous = role;
    }
}

void CommanderBot::State::run(const BotView& v, Orders& out) {
    tactics.memory.update(v, *v.map(), true);
    observe_hits(v);
    tactics.standing = standing_of(tactics.plan, v, *v.map());
    refusals.look(v);
    ledger.forget_missing(v.mine());
    // Temporary harvest exclusions must never block a later doorway click.
    ledger.release_all(reserved);
    breakouts.erase(std::remove_if(breakouts.begin(), breakouts.end(), [](const Breakout& r) { return !r.pilot; }), breakouts.end());
    for (const auto& job : breakouts) ledger.take(job.pilot, reserved);
    for (auto it = members.begin(); it != members.end();) {
        if (std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) { return a.id == it->first; })) {
            flights.erase(it->first);
            observed.erase(it->first);
            it = members.erase(it);
        } else ++it;
    }
    for (const auto& a : v.mine()) {
        auto& member = members[a.id];
        if (connected && (a.holding || a.carried_points)) {
            member.waiting = false;
            if (!a.idle() || v.has_pending_path(a.id) || !member.idle_since) member.idle_since = v.tick();
        } else if (!a.idle() || a.holding || a.carried_points || v.has_pending_path(a.id)) {
            member.waiting = false;
            member.idle_since = 0;
        } else if (!member.waiting) {
            member.waiting = true;
            member.idle_since = v.tick();
        } else if (v.tick() - member.idle_since >= 2ull * profile.reaction_delay) {
            member.action = Action::Harvest;
            member.retry = 0;
            member.waiting = false;
        }
        if (a.type == Type::Bomber) {
            ++stats.bomber_samples;
            if (a.idle() && !a.holding && !v.has_pending_path(a.id)) ++stats.bomber_idle;
        }
        // Phase 23: a Combat Ant scores only while it carries food and fights only beside an enemy.
        if (a.type == Type::Combat && a.hp) {
            ++stats.combat_samples;
            if (a.holding || a.carried_points) ++stats.combat_carrying;
            else if (std::none_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
                         return e.team != v.ally() && e.hp && e.tile.chebyshev_dist(a.tile) <= 3;
                     })) {
                ++stats.combat_idle;
                if (a.idle() && !v.has_pending_path(a.id)) ++stats.combat_stand;
            }
        }
    }
    update_defense(v);
    // Phase 20: an early rush replans at once (next_plan = 0).
    watch_rush(v);
    // Phase 22: note every enemy Fire Ant that dies, for the mid-game lock.
    if (params.torch_opportunist) watch_torches(v);
    // Phase 22.1: the approach radar reads every look, so a closing or hovering ant is judged on fresh steps.
    if (params.thief_guard && v.game_mode() != sim::GameMode::Kills187 && v.map()->hill(v.seat()).present)
        track_approach(v, v.map()->hill(v.seat()).raid);
    if (v.tick() >= next_plan) command(v);
    while (!releases.empty() && v.tick() - releases.front() >= 1200) releases.pop_front();
    // Once the enemy advances in a duel or strikes our team, spend the
    // remaining minute budget in bursts instead of pacing the opening.
    // Wait for every acknowledgement and the controller's own reaction delay.
    brawling = v.game_mode() == sim::GameMode::Kills187;
    if (brawling && (!struck.empty() ||
        (v.ally() >= sim::MAX_PLAYERS && std::any_of(v.others().begin(), v.others().end(),
            [](const AntView& e) { return e.state == sim::UnitState::Walking; })))) battle_started = true;
    // Score play runs at controller speed in duels and teams alike.
    // The same selection, rolling APM and single pending order limits apply.
    const bool coordinated = !brawling;
    if (!pending && (battle_started || coordinated) && released && v.tick() > last_release && releases.size() < params.apm) {
        next_click = next_focus = v.tick();
    }
    if (pending || v.tick() < next_click || releases.size() >= params.apm) return;
    reflex = response = false;
    const auto& home = v.map()->hill(v.seat());
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (a.idle() && v.tick() >= m.retry && (m.action == Action::Ignite || m.action == Action::Extinguish ||
            m.action == Action::Bridge)) m.action = Action::Harvest;
        // Phase 21: the meta Bomber (an Economy ant) goes back to food once its plant or defusal is over.
        if (a.idle() && v.tick() >= m.retry && (m.action == Action::Plant || m.action == Action::Return) && m.role == Role::Economy &&
            params.bomber_meta) m.action = Action::Harvest;
        if (escort_opening) m.retreat_hp = 3;
        else if (!m.retreat_hp) m.retreat_hp = 2 + static_cast<int>(rng.below(3));
        const bool finish_hit = !m.recovering && !escort_opening && std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
            return e.team != v.ally() && e.hp && e.hp <= 2 && a.tile.chebyshev_dist(e.tile) <= 1;
        });
        const bool retreat = m.recovering || (a.hp <= m.retreat_hp && !finish_hit);
        if (!retreat && m.action == Action::Heal) m.action = Action::Harvest;
        if (!retreat || !a.takes_orders() || a.holding || !home.present || !v.hill_enterable()) continue;
        const bool chased = std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
            return e.team != v.ally() && e.hp && a.tile.chebyshev_dist(e.tile) <= 4;
        });
        const bool regroup = m.recovering && a.hp == 10;
        if (regroup && a.tile.chebyshev_dist(queue_of(v)) <= 3) continue;
        if (m.action == Action::Heal && !a.idle() && !(m.heal_bite && chased)) continue;
        Tile destination = regroup ? queue_of(v) : home.entrance;
        if (!v.bombs().empty() && !heal_route(v, a, destination)) continue;
        if (!m.recovering && !chased && m.action != Action::Heal && destination == home.entrance) {
            const auto bite = heal_food(v, a);
            if (bite.x >= 0) {
                Orders nibble;
                nibble.move({a.id}, bite, Priority::Urgent);
                if (issue(v, out, nibble.intents().front())) {
                    m.action = Action::Heal;
                    m.heal_bite = true;
                    snack[a.id] = bite;
                    return;
                }
            }
        }
        std::vector<uint32_t> patients{a.id};
        if (m.recovering && v.bombs().empty()) {
            for (const auto& partner : v.mine()) {
                const auto& other = members[partner.id];
                if (partner.id == a.id || !other.recovering || other.action == Action::Heal ||
                    !partner.takes_orders() || partner.holding || patients.size() >= profile.max_ants_per_command) continue;
                patients.push_back(partner.id);
                destination = home.entrance;
            }
        }
        Orders heal;
        heal.move(patients, destination, Priority::Urgent);
        if (issue(v, out, heal.intents().front())) {
            for (auto id : patients) {
                members[id].action = Action::Heal;
                members[id].heal_bite = false;
            }
            return;
        }
    }
    if (target && std::none_of(v.others().begin(), v.others().end(), [&](const AntView& e) { return e.id == target; })) {
        target = 0;
        for (const auto& a : v.mine()) {
            if (!a.idle() || a.holding || v.has_pending_path(a.id) ||
                std::find(focus.begin(), focus.end(), a.id) == focus.end() || !on_hazard_edge(v.grid(), a.tile, a.type)) continue;
            const Tile dest = find_safe_inland_tile(v, v.seat(), a, {});
            if (dest.x < 0) continue;
            Orders step;
            step.move({a.id}, dest);
            if (issue(v, out, step.intents().front())) return;
        }
    }
    const bool team = v.ally() < sim::MAX_PLAYERS;
    if (v.game_mode() == sim::GameMode::Kills187) {
        // Duels still assemble before their first attack. Allied packs
        // coordinate from the first look, including command refusals.
        if (team && phase == SquadPhase::Assemble && joint_opening(v, out)) {
            phase = SquadPhase::Engage;
            return;
        }
        std::map<uint32_t, uint32_t> attackers;
        if (stats.reflex_releases * 2 < total)
            for (const auto& hit : struck) attackers.emplace(hit.first, hit.second.enemy);
        team_brawl.set_attackers(attackers);
        // A squad split across walk components can never assemble. Its rally
        // clicks were all refused, so such a duel fights pack by pack at once.
        int32_t part = -2;
        bool scattered = false;
        for (const auto& a : v.mine()) {
            if (members[a.id].role != Role::Assault) continue;
            const auto c = v.map()->ant_component(v.seat(), a.tile);
            scattered = scattered || (part != -2 && c != part);
            part = c;
        }
        if (team || phase == SquadPhase::Engage || scattered) dispatch_task(team_brawl, v, out);
        else combat(v, out);
        return;
    }
    // Finish an armed hop before changing selection. Long approaches
    // and the flight itself leave the click available to everyone else.
    for (auto& job : breakouts) {
        if (!v.grid().has_bomb_at(job.hop.bomb)) continue;
        const auto ready = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.id == job.pilot && a.tile == job.hop.from && a.type == Type::Bomber;
        });
        if (!ready) continue;
        active_pilot = job.pilot;
        const bool sent = advance(job, v, out);
        active_pilot = 0;
        if (sent || job.pilot) return;
    }
    // After repeated raids the keeper gets the first click, even before recruitment.
    if (thefts >= 2 && repair(v, out)) return;
    if (escort_opening && !sealed && !can_escort && pickup(v, out)) return;
    if (thefts < 2 && repair(v, out)) return;
    if (stats.reflex_releases * 2 < total) {
        if (retaliate(v, out)) {
            reflex = response = true;
            return;
        }
        // Duel contact reflexes traded harvest clicks for even fights.
        if (team && contact(v, out)) {
            reflex = true;
            return;
        }
    }
    if (punish_rush(v, out)) return;
    // Phase 22: swarm an enemy Thief closing on our hill on every map, before it steals.
    if (guard_hill(v, out)) return;
    if (claim_adjacent(v, out)) return;
    if (team && (sealed || connected) && dispatch_task(support, v, out)) return;
    if (team_on(v) && ally_defense(v, out)) return;
    // Phase 22 (team_assist): Workers walking to an ally's skirmish lost the food race (TINY, GAUNTLET 2v2). On
    // bridged and sealed maps assist only answers raids on the ally's hill, and ISLANDS needs that.
    if (team && (params.team_assist || sealed || connected) && assist(v, out)) return;
    if (!breakouts.empty() && breakout(v, out)) return;
    // Avoid competing flight plans while a pilot owns the launch site.
    if (!connected && std::any_of(breakouts.begin(), breakouts.end(), [](const Breakout& r) { return r.pilot; })) {
        if (!deposit(v, out)) economy(v, out);
        return;
    }
    if (water && (connected || !minefield) && clear_bridge(v, out)) return;
    if (connected) {
        if (dispatch_task(headon, v, out)) return;
        // A queue backing up across consecutive water tiles can cancel a
        // worker's return loop. Allow normal gate waits and ferry trips.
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
                return;
            }
        }
        const auto swimmers = std::count_if(v.mine().begin(), v.mine().end(),
            [](const AntView& a) { return a.type == Type::Swimmer; });
        if (swimmers < 2) {
            tactics.wants[static_cast<size_t>(Type::Swimmer)] = 3;
            if (reinforce(v, out) || dispatch_task(tokens, v, out)) return;
        }
        if (swimmers >= 3 && widen(v, out)) return;
        if (extend_crossing(v, out)) return;
        // Protect returning cargo from a Thief at the raid entrance.
        if (v.score() > 0) {
            for (const auto& e : v.others()) {
                if (e.team == v.ally() || e.type != Type::Thief || !e.hp || e.tile.chebyshev_dist(home.raid) > 5) continue;
                std::vector<uint32_t> defenders;
                for (const auto& a : v.mine()) {
                    if (a.takes_orders() && !a.holding && a.hp >= 3 && a.tile.chebyshev_dist(e.tile) <= 8 &&
                        defenders.size() < 3) defenders.push_back(a.id);
                }
                if (defenders.empty()) continue;
                Orders strike;
                strike.attack(defenders, e.tile);
                if (issue(v, out, strike.intents().front())) return;
            }
        }
        // Let long ferry trips repeat. Staging clicks cancel the return loop.
        if (haul(v, out) || reinforce(v, out) || dispatch_task(ferry, v, out) || island_orders(v, out)) return;
        economy(v, out);
        return;
    }
    if (!sealed && v.ally() < sim::MAX_PLAYERS && team_supplies(v, out)) return;
    // Dedicated escort and long-haul openings already recruit their own scouts.
    if (!sealed && !minefield && ((!escort_opening && !long_haul) || v.ally() < sim::MAX_PLAYERS) && utility(v, out)) return;
    if (reset_trapped(v, out)) return;
    if (sealed && minefield && pocket(v, out)) return;
    // Phase 16: a land-side blow drowns a non-Swimmer at any HP. Score play only:
    // in 187 the extra clicks cost more brawls than the drownings won.
    if (drown(v, out, drown_fighters(v))) return;
    // Phase 21: an enemy Fire Ant we outmatch goes first: it is the only ant that puts our walls out.
    if (hunt_torch(v, out)) return;
    if (!escort_opening && hunt(v, out)) return;
    if (raid.x >= 0) {
        for (const auto& a : v.mine()) {
            if (a.type != Type::Thief || a.holding || a.carried_points || !a.idle() || v.has_pending_path(a.id)) continue;
            auto& m = members[a.id];
            if ((long_haul || crossing.active() || m.action == Action::Raid) && !raid_open(v, a)) {
                ledger.release(a.id, raiders.id());
                if (release_thief(v, out, a, m)) return;
            }
        }
    }
    if ((lockout || pursuit) && finish(v, out)) return;
    // Contesting piles and flowers helps allied crews. In duels the same
    // clicks cost more score than they saved (Phase 15, 40 seeds).
    // Phase 22 (team_control): in 2v2 the zone contests and pivots cost more trips than they won.
    if (team && params.team_control && control(v, out)) return;
    if (lockout || pursuit) {
        if (!deposit(v, out)) economy(v, out);
        return;
    }
    if (std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& bomb) {
        return bomb.owner != v.seat() && bomb.owner != v.ally();
    }) && route_food(v, out)) return;
    // Keep a loaded pilot's route alive even after another island opens.
    if (!minefield && !islands.flights().empty()) {
        for (const auto& a : v.mine()) {
            if (a.holding && a.type == Type::Bomber && ready_after_blast(a) && !v.has_pending_path(a.id) &&
                v.map()->ant_component(v.seat(), a.tile) != v.map()->hill_component(v.seat()) &&
                !serving(v, v.map()->ant_component(v.seat(), a.tile)) && vault(v, out, a)) return;
        }
    }
    if (sealed) {
        if (island_orders(v, out)) return;
        const bool recruiting = crossing.active() && !islands.token_groups().empty();
        // Give the expedition first claim on pilots until the initial
        // ferry cycle is established. Then fly spare carriers to food.
        if (((!recruiting || (staffed && ferrying)) && vault_orders(v, out)) || deposit(v, out)) return;
        if (recruiting && dispatch_task(tokens, v, out)) return;
        if (!pickup(v, out)) economy(v, out);
        return;
    }
    if (deposit(v, out)) return;
    if (island_orders(v, out)) return;
    if (long_haul) {
        raiders.set_launching(true);
        // Give scouts six seconds to claim tokens. Keep the rest hauling
        // unless an opposing specialist makes further recruitment worthwhile.
        const bool recruiting_scouts = v.tick() < 120 || std::any_of(v.others().begin(), v.others().end(),
            [&](const AntView& e) { return e.team != v.ally() && e.type != Type::Worker; });
        if (dispatch_task(raiders, v, out) || (recruiting_scouts && pickup(v, out))) return;
    }
    if (combat(v, out)) return;
    // Phase 23: a free Combat Ant harvests where the enemy harvests: it scores and brawls on the same trip.
    if (contest_harvest(v, out)) return;
    if (params.playbooks && playbook_guard(v, out)) return;
    // Phase 22: a duel Worker near a Bomber hat takes it. Phase 21: put a free Bomber to work.
    if (grab_bomber(v, out) || bomber_meta(v, out)) return;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (assignment(a.id) != m.role) continue;
        const bool dispatch = m.action == Action::Harvest && a.state == sim::UnitState::Walking;
        if ((!ready_after_blast(a) && !dispatch) || a.holding || a.carried_points || m.action == Action::Heal || v.tick() < m.retry) continue;
        switch (m.role) {
            case Role::Bomber: if (bomber(v, out, a, m)) return; break;
            case Role::Thief: if (!long_haul && thief(v, out, a, m)) return; break;
            case Role::Fire: if (locking ? torch(v, out, a, m) : firefighter(v, out, a, m)) return; break;
            case Role::Swimmer: if (swimmer(v, out, a, m)) return; break;
            case Role::Escort: if (guard_fire(v, out, a, m)) return; break;
            default: break;
        }
    }
    // Phase 22: a 2v2 colony hatches its fourth Worker like StandardBot (team_hatch_cap).
    const size_t hatch_cap = v.ally() < sim::MAX_PLAYERS ? params.team_hatch_cap : 3u;
    if (v.mine().size() < hatch_cap && v.eggs() && !v.hatching() && v.score() >= 200 && hatch_pays(hatch_case(v, *v.map(), v.seat()))) {
        Orders hatch;
        hatch.hatch();
        if (issue(v, out, hatch.intents().front())) return;
    }
    if (!long_haul && pickup(v, out)) return;
    economy(v, out);
}

std::vector<const AntView*> CommanderBot::State::drown_fighters(const BotView& v) {
    std::vector<const AntView*> fighters;
    for (const auto& a : v.mine()) {
        if ((members[a.id].role == Role::Assault || a.type == Type::Combat) && !members[a.id].recovering &&
            members[a.id].action != Action::Heal) fighters.push_back(&a);
    }
    return fighters;
}

CommanderBot::State::Role CommanderBot::State::assignment(uint32_t id) const {
    const auto owner = ledger.owner(id);
    if (owner == raiders.id()) return Role::Thief;
    if (owner == field_work.id() || owner == breach.id() || flights.count(id)) return Role::Vault;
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
    if (!crossing.probe(context)) {
        staffed = ferrying = false;
        return false;
    }
    staffed = std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
        return a.type == Type::Swimmer && a.hp;
    }) >= 2;
    ferrying = serving(v, -1);
    const bool across = std::any_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
        const auto* info = v.map()->pile(p.index);
        return info && !info->approach[v.seat()].reachable();
    });
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = across ? 3 : 2;
    if (!connected && dispatch_task(headon, v, out)) return true;
    if (!sealed && !connected) {
        if (dispatch_task(strip, v, out)) return true;
        // Contest the exposed land pile before committing to the lake.
        if (!ferrying && !staffed) {
            for (const auto& p : v.piles()) {
                const auto* pile = v.map()->pile(p.index);
                if (!pile || (limits.count(p.index) && !limits.at(p.index))) continue;
                const auto& path = pile->approach[v.seat()];
                if (!path.reachable()) continue;
                bool threatened = false;
                for (const auto& e : v.others()) {
                    if (e.team != v.ally() && e.tile.chebyshev_dist(p.anchor) < 14) threatened = true;
                }
                if (!threatened) continue;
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
    if (connected) {
        tactics.wants[static_cast<size_t>(Type::Swimmer)] = 4;
        tactics.endraid = v.tick() >= tactics.plan.endraid_from;
        tactics.wants[static_cast<size_t>(Type::Thief)] = tactics.endraid ? 2 : 0;
        tactics.plan.bridge_loaded = staffed && ferrying;
        raiders.set_launching(true);
        if (dispatch_task(raiders, v, out) || dispatch_task(tokens, v, out) || dispatch_task(link, v, out)) return true;
        return dispatch_task(crew, v, out) || dispatch_task(miners, v, out) ||
               dispatch_task(recruits, v, out) || dispatch_task(traps, v, out);
    }
    tactics.surplus = harvest.unplaced();
    tactics.plan.bridge_loaded = staffed && ferrying && std::any_of(v.mine().begin(), v.mine().end(),
        [](const AntView& a) { return a.holding && a.type != Type::Swimmer && a.idle(); });
    raiders.set_launching(true);
    tactics.endraid = raid.x >= 0 && (scarce || (staffed && ferrying));
    tactics.wants[static_cast<size_t>(Type::Thief)] = tactics.endraid ? 2 : 0;
    if (staffed && defend_until > v.tick() && raid.x >= 0) {
        const auto site = choke(v);
        for (const auto& a : v.mine()) {
            if (a.type != Type::Bomber || a.holding || !a.idle() || v.has_pending_path(a.id) ||
                v.map()->ant_component(v.seat(), a.tile) != v.map()->hill_component(v.seat()) ||
                members[a.id].retry > v.tick() || ledger.owner(a.id) == crew.id()) continue;
            if (cast(v, out, a, members[a.id], site, Action::Plant)) return true;
        }
    }
    // Fly the initial crew to the token row. Spare ants can then
    // recruit at flower drops while Swimmers maintain links and ferry.
    return dispatch_task(crew, v, out) || dispatch_task(strip, v, out) || dispatch_task(miners, v, out) ||
           dispatch_task(recruits, v, out) || dispatch_task(link, v, out) || dispatch_task(raiders, v, out) ||
           dispatch_task(ferry, v, out) || dispatch_task(traps, v, out);
}

bool CommanderBot::State::deposit(const BotView& v, Orders& out) {
    if (!v.hill_enterable()) return false;
    if (guide) {
        if (v.tick() < next_focus) return false;
        if (crossing.active() && std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.holding && a.tile.chebyshev_dist(queue_of(v)) <= 8;
        })) return false;
        return dispatch_task(doorway, v, out);
    }
    for (const auto& a : v.mine()) {
        if (!a.holding || !ready_after_blast(a) || v.has_pending_path(a.id)) continue;
        Orders bank;
        bank.move({a.id}, v.map()->hill(v.seat()).entrance, Priority::Urgent);
        if (issue(v, out, bank.intents().front())) return true;
    }
    return false;
}

bool CommanderBot::State::dispatch_task(Task& task, const BotView& v, Orders& out) {
    Orders candidates;
    TaskContext context{v, candidates, ledger, profile, *v.map(), v.seat()};
    task.step(context);
    if (&task == &team_brawl) {
        // One adjacent fighter outweighs a short approach. Answering
        // damage is worth two adjacent fighters. Stable ties preserve order.
        auto rank = [&](const Intent& in) {
            const auto& c = in.command;
            if (c.type != sim::CommandType::GroupAttack) return -1;
            const Tile t{c.tile_x, c.tile_y};
            int score = 0;
            for (const auto& a : v.mine()) {
                if (std::find(c.ants.begin(), c.ants.end(), a.id) == c.ants.end()) continue;
                const int d = a.tile.chebyshev_dist(t);
                score += d <= 1 ? 100 : d <= 3 ? 50 : 1;
                if (team_brawl.answering(a.id)) score += 200;
            }
            return score;
        };
        auto& offers = candidates.edit();
        std::stable_sort(offers.begin(), offers.end(), [&](const Intent& a, const Intent& b) { return rank(a) > rank(b); });
        for (auto& in : offers) if (in.command.type == sim::CommandType::GroupAttack) in.follow_up = true;
    }
    // GateTask emits takeovers before entry. With one click, admit the
    // entrance first and let the task re-evaluate unissued slots.
    if (&task == &doorway) std::reverse(candidates.edit().begin(), candidates.edit().end());
    // Release unissued proposals without teaching the task that the
    // destination was bad. Only issue() can consume the current click.
    uint32_t accepted = 0;
    for (const auto& in : candidates.intents()) {
        if (in.chain && in.chain == accepted) continue;
        const bool answer = &task == &team_brawl && !in.command.ants.empty() && team_brawl.answering(in.command.ants.front());
        const bool split = !answer && &task == &team_brawl && v.ally() >= sim::MAX_PLAYERS && v.others().size() == 1 &&
            v.mine().size() > 1 && in.command.type == sim::CommandType::GroupAttack && in.command.ants.size() == 1;
        if (!split && issue(v, out, in, &candidates)) {
            accepted = in.chain;
            if (answer) reflex = response = true;
        }
        else task.on_command(in.command, &task == &doorway ? Fate::Filtered : Fate::Expired, v.tick());
    }
    return !out.intents().empty();
}

void CommanderBot::State::economy(const BotView& v, Orders& out) {
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (a.holding || a.carried_points || assignment(a.id) != m.role) continue;
        const bool fetching = (long_haul || crossing.active()) && v.tick() < m.retry;
        // Phase 23 (combat_harvest): a squad Combat Ant with no enemy on its leash goes to food instead of waiting.
        const bool squad_hold = m.role == Role::Assault && (contested || defend_until > v.tick());
        const bool freed = squad_hold && m.action == Action::Harvest && squad_free(v, a);
        // An idle one bound for a contested pile waits for contest_harvest's click. Phase 23.1: not one that
        // contest_harvest could not click this look (HarvestTask takes it at once instead of leaving it idle).
        const bool contesting = a.idle() && !contest_held(v, a.id) && contest_pile(v, a) >= 0;
        if ((repairing && m.role == Role::Fire) || m.recovering || contesting ||
            (minefield && a.hp <= GateInfo::kBombHp) || (lockout && (a.type == Type::Combat || a.type == Type::Fire || a.type == Type::Swimmer)) ||
            (pursuit && a.type == Type::Swimmer) ||
            (squad_hold && !freed) || m.role == Role::Escort ||
            m.action != Action::Harvest || fetching) ledger.take(a.id, reserved);
    }
    auto p = harvesting();
    if (race_reserves) {
        // Rank by points left / round-trip ticks. A contested bite also
        // denies its value to the rival. HarvestTask fades that bonus over time.
        p.rank_by_remaining = true;
        p.deny_one_percent = 200;
    }
    // Small allied crews need short trips more than distant contested food.
    if (opening_crew <= 3 && v.ally() < sim::MAX_PLAYERS) p.denial_order = false;
    // Refresh blocked routes sooner while temporary bridges change.
    if (connected) p.reask_ticks = 180;
    p.rescue = !guide || !doorway.usable();
    // Phase 16: drain equal contested food before the food only we reach, and
    // keep the Cheerios beside the hill for heals, a hatch or the final bank.
    p.contested_trip_percent = params.contested_trip_percent;
    // Phase 18: cheerio_situational holds the reserve case by case (hold_cheerios).
    const bool reserve = hold_cheerios(v) && !reserve_released(v);
    if (reserve && !params.cheerio_reserve) ++stats.cheerio_holds;
    p.reserve_value = reserve ? kReserveValue : uint16_t{0};
    harvest.set_params(p);
    if (reserve && keep_reserve(v, out)) return;
    dispatch_task(harvest, v, out);
}

bool CommanderBot::State::reserve_pile(const BotView& v, const PileInfo& info) const {
    // HarvestTask's Safe class: no other team reaches the pile within 130% of our walk.
    const int32_t own = info.approach[v.seat()].cost;
    if (own < 0 || info.value < kReserveValue) return false;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const auto& row = v.rows()[t];
        if (t == v.seat() || !row.present || row.dropped) continue;
        const int32_t cost = info.approach[t].cost;
        if (cost >= 0 && static_cast<int64_t>(cost) * 100 <= static_cast<int64_t>(own) * 130) return false;
    }
    return true;
}

bool CommanderBot::State::reserve_released(const BotView& v) const {
    uint32_t units = 0;
    for (const auto& p : v.piles()) {
        const auto* info = v.map()->pile(p.index);
        if (info && reserve_pile(v, *info)) units += p.remaining;
    }
    if (!units) return true;
    // Bank the reserve before the clock runs out: about three seconds a unit through one gate.
    if (static_cast<uint64_t>(v.ticks_left()) < 600ull + 60ull * units) return true;
    // A colony that cannot afford its next hatch takes the quick points.
    return v.eggs() && !v.hatching() && v.mine().size() <= 2 && v.score() < 200;
}

bool CommanderBot::State::keep_reserve(const BotView& v, Orders& out) {
    // An ant that ate a Cheerio walks back to it after banking. Stop it once,
    // so HarvestTask can send it to ordinary food.
    for (const auto& a : v.mine()) {
        auto it = snack.find(a.id);
        uint32_t pile = 0;
        Tile site{-1, -1};
        if (it != snack.end()) site = it->second;
        else if (harvest.assigned_pile(a.id, pile)) {
            const auto* info = v.map()->pile(pile);
            if (info) site = info->anchor;
        }
        if (site.x < 0) continue;
        if (a.idle() && it != snack.end()) {
            snack.erase(it);
            continue;
        }
        if (a.holding || a.carried_points || a.state != sim::UnitState::Walking || members[a.id].action == Action::Heal) continue;
        const auto food = v.grid().in_bounds(site) ? v.grid().food_object_at_cell(site) : -1;
        const PileInfo* info = nullptr;
        for (const auto& p : v.map()->piles()) {
            if (static_cast<int32_t>(p.index) == food || p.anchor == site) {
                info = &p;
                break;
            }
        }
        if (!info || !reserve_pile(v, *info)) {
            if (it != snack.end()) snack.erase(it);
            continue;
        }
        Orders hold;
        hold.stop({a.id});
        if (issue(v, out, hold.intents().front())) {
            snack.erase(a.id);
            return true;
        }
    }
    return false;
}

}  // namespace ants::ai
