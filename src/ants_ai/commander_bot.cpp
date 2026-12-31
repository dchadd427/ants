#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/reach_guard.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/tactics_guards.hpp"
#include "ants_ai/team_up.hpp"
#include "commander_util.hpp"

namespace ants::ai {

// Exclusive publication gate for GatedOrders (defined only in this translation unit).
struct CommanderOrderGate {
    static void publish(GatedOrders& out, const Intent& intent) { out.raw_.edit().push_back(intent); }
    static void publish_chain(GatedOrders& out, uint32_t ant, const std::vector<ChainStep>& clicks, Priority priority) {
        out.raw_.chain(ant, clicks, priority);
    }
    static void replace_all(GatedOrders& out, Orders&& replacement) {
        out.raw_.edit() = std::move(replacement.edit());
    }
};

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
    // Phase 26.3 (#779): group 187 brawls into 1-2 cohesive human-like squads (3-4 ants) instead of 4-5 mini-packs
    // when smart_clicks is active and defaults are unchanged.
    const bool group_brawl = params.smart_clicks && params.pack_per_target == 2u && params.pack_crowd == 3u;
    packs.per_target = group_brawl ? 3u : params.pack_per_target;
    packs.crowd = group_brawl ? 4u : params.pack_crowd;
    packs.hp_weight = params.pack_hp_weight;
    packs.regap_ticks = params.pack_regap_ticks;
    packs.ring_bonus = 0;
    packs.prequeue_follow_up = params.peel_defense != 0;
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
    route.crew_spare = params.island_survival ? 2 : 1;
    route.release_spares = true;
    route.rows_after = 1300;
    tactics.plan.island_swarm_swimmers = 8;
    tactics.plan.island_swarm_hp = 2;
    tactics.plan.island_bridge_tiles = 6;
    route.rows_swimmers = params.island_survival ? 8 : 6;
    if (params.island_survival) {
        route.foot_hp = tactics.plan.island_swarm_hp;
        route.rows_idle_after = tactics.plan.island_swarm_idle;
    }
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
    if (params.island_survival) {
        crossing.attach(&harvest);
        crew.attach_swarm(&recruits);
    }
    if (params.island_survival) {
        auto sp = recruits.params();
        // Keep initial flower staging uncapped until the Swimmer fleet is built; capped to 400 once staffed (>=4).
        sp.max_stage_ticks = 0;
        recruits.set_params(sp);
    }
    ledger.set_rank(raiders.id(), 6);
    ledger.set_rank(breach.id(), 7);
    ledger.set_rank(link.id(), 5);
    ledger.set_rank(tokens.id(), 4);
    ledger.set_rank(recruits.id(), 4);
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = 2;
    ledger.set_rank(crew.id(), 5);
    ledger.set_rank(ferry.id(), 3);
    ledger.set_rank(plugs.id(), 4);
    ledger.set_rank(kExploreId, 2);
    ledger.set_rank(harvest.id(), 1);
}

void CommanderBot::start(const BotContext& context) {
    state_ = std::make_unique<State>(level_, requested_, params_, context);
}
bool CommanderBot::resetting(uint32_t id, sim::TileCoord tile, uint64_t tick) const {
    return state_->last_reset == id && state_->last_bomb == tile && tick <= state_->last_reset_until;
}

const CommanderStats& CommanderBot::stats() const { return state_->stats; }
const MudHump& CommanderBot::mud_hump() const noexcept { return state_->mud_hump; }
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
    Intent copy = intent;
    return resolve_click(v, copy, nullptr);
}

bool CommanderBot::State::resolve_click(const BotView& v, Intent& intent, bool* detoured) const {
    if (detoured) *detoured = false;
    last_static_reject_ants.clear();
    last_static_reject_reason = nullptr;
    auto& c = intent.command;
    const auto reject = [&](const char* why) {
        trace_reject = why;
        if (trace) {
            emit_bot_trace_suppress(*trace, v.tick(), v.seat(), why, c);
        }
        return false;
    };
    const auto is_static_why = [](const char* why) -> bool {
        if (why == nullptr) return false;
        return std::strcmp(why, "fire_cage") == 0 || std::strcmp(why, "no_walk") == 0 ||
               std::strcmp(why, "unreachable") == 0 || std::strcmp(why, "bomb_route") == 0;
    };
    if (pending || v.tick() < next_click) return reject("attention");
    const auto same_focus_group = [&]() -> bool {
        if (focus == c.ants) return true;
        if (!brawling || !battle_started || !params.smart_clicks || focus.empty() || c.ants.empty()) return false;
        // Same human box-selection: every ant in c.ants belongs to focus, or >= 2 ants overlap with focus.
        size_t overlap = 0;
        for (const uint32_t id : c.ants) {
            if (std::find(focus.begin(), focus.end(), id) != focus.end()) ++overlap;
        }
        return overlap == c.ants.size() || overlap >= 2u;
    };
    if (!same_focus_group() && v.tick() < next_focus) return reject("focus");
    if (c.ants.size() > std::min(kHudAntCap, profile.max_ants_per_command)) return reject("group_size");
    using Kind = sim::CommandType;
    const Tile t{c.tile_x, c.tile_y};
    const bool aimed = c.type == Kind::GroupMove || c.type == Kind::GroupSpecial || c.type == Kind::GroupAttack;
    const AntView* foe = nullptr;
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
            // Universal target eligibility: no ant (not even a Swimmer) can attack a submerged ant.
            for (const AntView& a : v.others()) {
                if (here(a) && a.team != v.ally() && a.hp && !ant_submerged(v, a)) {
                    foe = &a;
                    break;
                }
            }
            if (foe == nullptr) return reject("submerged");
            if (v.ally() < sim::MAX_PLAYERS && std::any_of(v.others().begin(), v.others().end(), [&](const AntView& a) {
                return here(a) && a.team == v.ally() && a.hp;
            })) return reject("attack_ally");
            if (on_mound(v.grid(), t)) return reject("mound");
        }
    }
    const bool gate_checked = aimed || c.type == Kind::Stop;
    if (gate_checked) {
        const bool filter_members = !intent.chain && c.ants.size() > 1 &&
                                    (c.type == Kind::GroupAttack || c.type == Kind::GroupMove || c.type == Kind::Stop) &&
                                    v.game_mode() != sim::GameMode::Kills187;
        const bool fire_tile_ok = params.smart_clicks && c.type == Kind::GroupAttack &&
                                  v.grid().has_fire_at(t) && !v.grid().has_bomb_at(t) &&
                                  (v.grid().terrain_class_at(t) != sim::movement::kTerrainWater ||
                                   v.grid().get_cell(t).has_completed_bridge());
        bool close_attack = c.type == Kind::GroupAttack;
        bool launch = false;
        std::vector<uint32_t> kept_ants;
        if (filter_members) kept_ants.reserve(c.ants.size());
        const char* last_why = "unavailable";
        InterruptReason chosen_interrupt = InterruptReason::None;
        bool any_unreasoned = false;
        for (const auto id : c.ants) {
            const auto check_ant = [&](const char*& why, InterruptReason& out_int, bool& out_unr) -> bool {
                const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
                if (it == v.mine().end()) { why = "unavailable"; return false; }
                const auto member = members.find(id);
                // Commander R5: central per-ant order-arbitration admission gate (commitments, backoff, interrupts).
                const AdmitResult ar = admit_ant(v, *it, intent, foe, false);
                if (!ar.allowed) {
                    why = ar.reject_reason != nullptr ? ar.reject_reason : "commit_walk";
                    return false;
                }
                const bool live_held = member != members.end() &&
                    member->second.memory.commit.kind != CommitKind::None &&
                    (member->second.memory.commit.kind != CommitKind::Move ||
                     member->second.memory.commit.heal || member->second.memory.commit.pickup ||
                     member->second.memory.commit.landing_stage ||
                     v.tick() < member->second.memory.commit.issued_tick + kWalkCommitTicks);
                out_int = ar.interrupt;
                out_unr = ar.unreasoned ||
                    (v.game_mode() != sim::GameMode::Kills187 && live_held &&
                     !ar.is_continuation && ar.interrupt == InterruptReason::None);
                if (!aimed) return true;
                // Same-victim Attacking prequeue (commander_bot.cpp:239-248, now keyed by foe->id via continues_victim).
                const bool prequeue_attack = params.peel_defense && intent.follow_up && foe != nullptr &&
                    continues_victim(v, id, foe->id) && c.type == Kind::GroupAttack &&
                    profile.follow_up_reaction >= 3u && it->state == sim::UnitState::Attacking &&
                    member != members.end() && member->second.memory.attacking_since != 0 &&
                    v.tick() >= member->second.memory.attacking_since + prequeue_min_ticks(it->type) &&
                    it->tile.chebyshev_dist(t) >= 2 && it->tile.chebyshev_dist(t) <= 5 &&
                    (foe->state == sim::UnitState::Flinch ||
                     (foe->state == sim::UnitState::Knockback && it->tile.chebyshev_dist(t) >= 3));
                if (!it->takes_orders() && !prequeue_attack) { why = "unavailable"; return false; }
                if (member != members.end()) {
                    const auto& m = member->second;
                    const bool dribble_ok = params.peel_defense && c.type == Kind::GroupAttack &&
                        intent.priority == Priority::Urgent && m.memory.recent_hits >= 2 && it->tile.chebyshev_dist(t) <= 1;
                    if (m.recovering && !dribble_ok && (c.type != Kind::GroupMove || intent.priority != Priority::Urgent)) {
                        why = "recovering"; return false;
                    }
                    if (repairing && m.role == Role::Fire && !it->holding && !it->carried_points &&
                        t != v.map()->hill(v.seat()).entrance && !(params.cage_breach && (fire_caged || cage_alert))) {
                        const auto ring = east_tiles(v.map()->hill(v.seat()));
                        const bool ignite = c.type == Kind::GroupSpecial && std::find(ring.begin(), ring.end(), t) != ring.end();
                        const bool aside = c.type == Kind::GroupMove && intent.priority == Priority::Urgent;
                        const bool self_def = params.peel_defense && c.type == Kind::GroupAttack &&
                            intent.priority == Priority::Urgent && it->tile.chebyshev_dist(t) <= 1;
                        if (!ignite && !aside && !self_def) { why = "wall"; return false; }
                    }
                }
                if (id != active_pilot && pilot(id)) { why = "pilot"; return false; }
                if (connected && (it->holding || it->carried_points) && it->state == sim::UnitState::Walking &&
                    !(params.peel_defense && c.type == Kind::GroupAttack && intent.priority == Priority::Urgent)) {
                    why = "returning"; return false;
                }
                if (params.cage_breach && fire_caged && it->type != Type::Fire && it->type != Type::Swimmer &&
                    (c.type == Kind::GroupMove || c.type == Kind::GroupAttack) &&
                    it->tile.chebyshev_dist(t) > 1) {
                    EngineWalks walks(v);
                    bool can_walk = walks.click(*it, t) != EngineWalks::Walk::None;
                    if (!can_walk && (c.type == Kind::GroupAttack || fire_tile_ok)) {
                        for (int32_t dy = -1; dy <= 1 && !can_walk; ++dy) {
                            for (int32_t dx = -1; dx <= 1; ++dx) {
                                if (!dx && !dy) continue;
                                const Tile adj{t.x + dx, t.y + dy};
                                if (!v.grid().in_bounds(adj) || v.grid().has_fire_at(adj)) continue;
                                if (walks.click(*it, adj) != EngineWalks::Walk::None) { can_walk = true; break; }
                            }
                        }
                    }
                    if (!can_walk) { why = "fire_cage"; return false; }
                }
                if (connected && return_lane && it->type != Type::Swimmer && !it->holding && !it->carried_points &&
                    c.type == Kind::GroupMove && v.map()->ant_component(v.seat(), it->tile) == v.map()->hill_component(v.seat()) &&
                    v.map()->ant_component(v.seat(), t) != v.map()->hill_component(v.seat()) && outbound + c.ants.size() > 2) {
                    why = "return_lane"; return false;
                }
                if (connected && it->type != Type::Swimmer && c.type == Kind::GroupMove && !intent.chain &&
                    !v.grid().has_bomb_at(t) && !v.powerup_at(t) && t != v.map()->hill(v.seat()).entrance &&
                    EngineWalks(v).click(*it, t) != EngineWalks::Walk::Clear) {
                    why = "no_walk"; return false;
                }
                if (refusals.is_blocked(id, c.type, t, v.tick())) { why = "refusal"; return false; }
                if (c.type == Kind::GroupMove && v.grid().has_bomb_at(t)) {
                    const bool reset = reset_ant == id && !reset_sent && t == reset_bomb &&
                        v.game_mode() == sim::GameMode::HighestScore && it->hp <= GateInfo::kBombHp;
                    if (c.ants.size() != 1 || (!reset && !safe_launch(v, *it, t))) { why = "unsafe_launch"; return false; }
                    launch = true;
                }
                const bool allow_fire = fire_tile_ok && (it->type == Type::Fire ||
                    (allow_cage_fire && cage_alert && it->type == Type::Combat &&
                     it->tile.chebyshev_dist(t) > 1 && has_walkable_neighbor(v, t)));
                if (c.type == Kind::GroupAttack && it->type != Type::Fire && v.grid().has_fire_at(t) && !allow_fire) {
                    why = "fire_tile"; return false;
                }
                if (c.type == Kind::GroupAttack && ant_submerged(v, *it) && it->tile.chebyshev_dist(t) <= 1) {
                    why = "attacker_submerged"; return false;
                }
                if (!launch && c.type != Kind::GroupSpecial && !allow_fire && is_hazard_tile(v.grid(), t, it->type) &&
                    !v.grid().get_cell(t).has_completed_bridge()) {
                    why = "hazard"; return false;
                }
                return true;
            };
            const char* why = nullptr;
            InterruptReason ant_int = InterruptReason::None;
            bool ant_unr = false;
            if (check_ant(why, ant_int, ant_unr)) {
                if (filter_members) kept_ants.push_back(id);
                if (chosen_interrupt == InterruptReason::None && ant_int != InterruptReason::None) chosen_interrupt = ant_int;
                if (ant_unr) any_unreasoned = true;
            } else {
                if (is_static_why(why)) {
                    last_static_reject_ants.push_back(id);
                    last_static_reject_reason = why;
                }
                if (!filter_members) return reject(why);
                last_why = why;
            }
        }
        if (filter_members) {
            if (kept_ants.empty()) return reject(last_why);
            c.ants = std::move(kept_ants);
        }
        if (any_unreasoned) trace_interrupt_reason = "unreasoned";
        else trace_interrupt_reason = interrupt_reason_name(chosen_interrupt);

        if (aimed) {
            // Ask the detour planner about just this click.
            Orders probe;
            probe.edit().push_back(intent);
            const auto gone = ReachGuard::filter(v, v.seat(), probe);
            if (!gone.empty()) {
                for (const auto& g : gone) {
                    for (const uint32_t gid : g.ants) last_static_reject_ants.push_back(gid);
                }
                last_static_reject_reason = "unreachable";
                if (!filter_members || probe.intents().empty() || probe.intents().front().command.ants.empty())
                    return reject("unreachable");
                c.ants = probe.intents().front().command.ants;
            }
            // Recalculate follow_up strictly from surviving admitted attackers (target switch never inherits follow_up).
            if (intent.follow_up && c.type == Kind::GroupAttack && v.game_mode() != sim::GameMode::Kills187 && foe != nullptr) {
                intent.follow_up = std::all_of(c.ants.begin(), c.ants.end(), [&](uint32_t id) {
                    return continues_victim(v, id, foe->id);
                });
            }
            // Recalculate surviving defender strength after filtering.
            int32_t kept_power = 0;
            for (const auto& a : v.mine()) {
                if (std::find(c.ants.begin(), c.ants.end(), a.id) == c.ants.end()) continue;
                kept_power += commander_util::power(a);
                if (a.tile.chebyshev_dist(t) > 2) close_attack = false;
            }
            if (chase_need > 0 && kept_power < chase_need) return reject("undersized");
            if (!launch && !close_attack && !bypass_detour_check && !v.bombs().empty()) {
                BombDetour detour;
                detour.apply(v, tactics.plan, profile, probe);
                if (detour.refused_long()) {
                    last_static_reject_ants = c.ants;
                    last_static_reject_reason = "bomb_route";
                    return reject("bomb_route");
                }
                if (detour.detours() || probe.intents().size() != 1) {
                    if (!params.smart_clicks || intent.chain) {
                        last_static_reject_ants = c.ants;
                        last_static_reject_reason = "bomb_route";
                        return reject("bomb_route");
                    }
                    const bool to_entrance = v.map()->hill(v.seat()).present && t == v.map()->hill(v.seat()).entrance;
                    if (to_entrance || c.type == Kind::GroupAttack) {
                        last_static_reject_ants = c.ants;
                        last_static_reject_reason = "bomb_route";
                        return reject("bomb_route");
                    }
                    const Intent* chosen = nullptr;
                    for (const auto& cand : probe.intents()) {
                        if (cand.command.type != Kind::GroupMove || cand.command.ants.empty()) continue;
                        const Tile wt{cand.command.tile_x, cand.command.tile_y};
                        if (wt == t || !v.grid().in_bounds(wt) || v.powerup_at(wt) || v.grid().has_bomb_at(wt) ||
                            v.grid().has_fire_at(wt) || on_mound(v.grid(), wt)) continue;
                        bool bad = false;
                        for (const auto aid : cand.command.ants) {
                            if (refusals.is_blocked(aid, Kind::GroupMove, wt, v.tick())) { bad = true; break; }
                            const auto ait = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
                            if (ait == v.mine().end() || ait->tile.chebyshev_dist(wt) < 2) { bad = true; break; }
                        }
                        if (bad) continue;
                        Orders check;
                        check.edit().push_back(cand);
                        if (!ReachGuard::filter(v, v.seat(), check).empty()) continue;
                        chosen = &cand;
                        break;
                    }
                    if (!chosen) {
                        last_static_reject_ants = c.ants;
                        last_static_reject_reason = "bomb_route";
                        return reject("bomb_route");
                    }
                    intent = *chosen;
                    if (detoured) *detoured = true;
                }
            }
        }
    }
    return true;
}

bool CommanderBot::State::issue(const BotView& v, GatedOrders& out, Intent intent, const Orders* batch) {
    last_issue_detoured = false;
    last_issued_ants.clear();
    bool detoured = false;
    const Tile req_anchor = pending_attack_anchor;
    const int32_t req_leash = pending_attack_leash;
    pending_attack_anchor = Tile{-1, -1};
    pending_attack_leash = 0;
    std::vector<uint32_t> proposed;                          // (Issue #794 provenance: copied only while tracing)
    trace_reject = nullptr;
    trace_interrupt_reason = "none";
    if (trace) {
        proposed = intent.command.ants;
    }
    const bool busy = !out.intents().empty();
    if (busy || !resolve_click(v, intent, &detoured)) {
        const char* why = busy ? "look_busy" : (trace_reject != nullptr ? trace_reject : "rejected");
        if (!busy && why != nullptr) {
            if (std::strcmp(why, "commit_special") == 0 || std::strcmp(why, "special_held") == 0 ||
                std::strcmp(why, "special_repeat") == 0) {
                ++stats.special_commit_rejects;
            } else if (std::strcmp(why, "fire_cage") == 0 || std::strcmp(why, "no_walk") == 0 ||
                       std::strcmp(why, "unreachable") == 0 || std::strcmp(why, "bomb_route") == 0) {
                const Tile goal{intent.command.tile_x, intent.command.tile_y};
                const std::vector<uint32_t>& failed_ants = last_static_reject_ants.empty() ? intent.command.ants : last_static_reject_ants;
                for (const uint32_t aid : failed_ants) {
                    const auto ait = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
                    if (ait == v.mine().end()) continue;
                    auto& prev = static_reject_tel[aid];
                    if (prev.reason != nullptr && prev.type == intent.command.type && prev.goal == goal &&
                        prev.ant_tile == ait->tile && std::strcmp(prev.reason, why) == 0 &&
                        v.tick() >= prev.tick && v.tick() - prev.tick < kBlockBackoffTicks) {
                        ++stats.blocked_retry;
                    }
                    prev = StaticRejectTel{v.tick(), intent.command.type, goal, ait->tile, why};
                    // Arm bounded 24-tick per-ant backoff inside the gate (multi-slot per (type, goal), invalidated on tile/route change).
                    auto& mem = members[aid].memory;
                    BlockBackoff* slot = nullptr;
                    for (auto& b : mem.backoffs) {
                        if (b.active && b.type == intent.command.type && b.goal == goal) { slot = &b; break; }
                    }
                    if (slot == nullptr) {
                        for (auto& b : mem.backoffs) {
                            if (!b.active || v.tick() >= b.until) { slot = &b; break; }
                        }
                    }
                    if (slot == nullptr) {
                        slot = &mem.backoffs[mem.backoff_next % mem.backoffs.size()];
                        ++mem.backoff_next;
                    }
                    *slot = BlockBackoff{
                        true, intent.command.type, goal, ait->tile, why, v.tick() + kBlockBackoffTicks, cur_world_sig};
                }
            }
        }
        if (trace) trace_decision(v, intent, proposed, why, detoured);
        return false;
    }
    const auto& c = intent.command;
    if (intent.chain) {
        if (!batch || intent.step || c.ants.size() != 1) {
            if (trace) trace_decision(v, intent, proposed, "chain", detoured);
            return false;
        }
        // One pilot crossing a straight token row. Validate each click at
        // this look and keep the selection locked until every fate arrives.
        std::vector<ChainStep> clicks;
        for (const auto& item : batch->intents()) {
            if (item.chain != intent.chain) continue;
            const auto& step = item.command;
            if (step.type != sim::CommandType::GroupMove || step.ants != c.ants || item.step != clicks.size() ||
                (item.step && (!item.gap_lo || !valid_click(v, item)))) {
                if (trace) trace_decision(v, intent, proposed, "chain", detoured);
                return false;
            }
            clicks.push_back({{step.tile_x, step.tile_y}, item.pickup, item.gap_lo, item.gap_hi});
        }
        if (releases.size() + clicks.size() > params.apm) {
            if (trace) trace_decision(v, intent, proposed, "chain_apm", detoured);
            return false;
        }
        CommanderOrderGate::publish_chain(out, c.ants.front(), clicks, intent.priority);
        chain_left = clicks.size();
    } else {
        CommanderOrderGate::publish(out, intent);
    }
    if (trace_interrupt_reason != nullptr && std::strcmp(trace_interrupt_reason, "unreasoned") == 0) {
        ++stats.unreasoned_interrupts;
    }
    // Issue #794 Stage 1C / R5: record pending replacement commit (live commit stays intact until matching Fate::Sent).
    last_issued_ants = c.ants;
    if (detoured) {
        last_issue_detoured = true;
        ++stats.bomb_detour_emits;
    }
    const AntView* foe = nullptr;
    if (c.type == sim::CommandType::GroupAttack) {
        pending_attack_target = 0;
        pending_attack_hp = 0;
        const Tile at{c.tile_x, c.tile_y};
        for (const AntView* e : enemies(v)) {
            if (e->tile == at) {
                foe = e;
                pending_attack_target = e->id;
                pending_attack_hp = e->hp;
                break;
            }
        }
        pending_attack_anchor = req_anchor.x >= 0 ? req_anchor : at;
        pending_attack_leash = req_leash;
    } else {
        pending_attack_target = 0;
        pending_attack_hp = 0;
    }
    if (c.type == sim::CommandType::GroupMove || c.type == sim::CommandType::GroupAttack ||
        c.type == sim::CommandType::GroupSpecial || c.type == sim::CommandType::Stop) {
        for (const uint32_t aid : c.ants) {
            const auto ait = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
            if (ait == v.mine().end()) continue;
            auto& mem = members[aid].memory;
            mem.pending_commit = build_commit(v, *ait, intent, foe);
            mem.has_pending_commit = true;
            for (auto& b : mem.backoffs) {
                if (b.active && b.type == c.type && b.goal == mem.pending_commit.goal) b.active = false;
            }
        }
    }
    // In Kills187, preserve the parent squad selection when a subset follows up while a mate is mid-swing.
    bool preserve_focus = false;
    if (brawling && battle_started && params.smart_clicks && !focus.empty() && !c.ants.empty() &&
        c.ants.size() < focus.size()) {
        preserve_focus = std::all_of(c.ants.begin(), c.ants.end(), [&](uint32_t id) {
            return std::find(focus.begin(), focus.end(), id) != focus.end();
        });
    }
    if (!preserve_focus) focus = c.ants;
    pending = true;
    if (trace) trace_decision(v, intent, proposed, nullptr, detoured);
    return true;
}

void CommanderBot::State::trace_decision(const BotView& v, const Intent& intent, const std::vector<uint32_t>& proposed, const char* reason, bool detoured) const {
    BotTraceDecision d;
    d.tick = v.tick();
    d.seat = v.seat();
    d.step = trace_step;
    d.outcome = reason == nullptr ? "admitted" : "rejected";
    d.reason = reason == nullptr ? "ok" : reason;
    d.type = intent.command.type;
    d.x = intent.command.tile_x;
    d.y = intent.command.tile_y;
    d.proposed = proposed;
    if (reason == nullptr) d.admitted = intent.command.ants;
    d.priority = static_cast<uint8_t>(intent.priority);
    d.follow_up = intent.follow_up;
    d.volley = intent.volley;
    d.chain = intent.chain;
    d.pickup = intent.pickup;
    d.pickup_path = intent.pickup ? (trace_pickup_path != nullptr ? trace_pickup_path : trace_step) : "";
    d.interrupt_reason = trace_interrupt_reason != nullptr ? trace_interrupt_reason : "none";
    d.detoured = detoured;
    d.defend_until = defend_until;
    d.defending = v.tick() < defend_until;
    emit_bot_trace_decision(*trace, d);
}

void CommanderBot::on_command(const sim::Command& c, Fate fate, uint64_t tick) {
    auto& s = *state_;
    if (s.chain_left) --s.chain_left;
    s.pending = s.chain_left != 0;
    const auto unwrapped = s.mud_hump.handle_command(c, fate, tick);
    if (s.reset_ant && !s.reset_sent) {
        if (fate == Fate::Sent) {
            s.reset_sent = true;
            s.last_reset = s.reset_ant;
            s.last_bomb = s.reset_bomb;
            s.last_reset_until = s.reset_until;
        } else s.reset_ant = 0;
    }
    for (const sim::Command& u : unwrapped) {
        s.doorway.on_command(u, fate == Fate::Sent ? fate : Fate::Filtered, tick);
        s.support.on_command(u, fate, tick);
        s.team_brawl.on_command(u, fate, tick);
        s.harvest.on_command(u, fate, tick);
        s.plugs.on_command(u, fate, tick);
        s.link.on_command(u, fate, tick);
        s.recruits.on_command(u, fate, tick);
        s.traps.on_command(u, fate, tick);
        s.tokens.on_command(u, fate, tick);
        s.crew.on_command(u, fate, tick);
        s.raiders.on_command(u, fate, tick);
        s.field_work.on_command(u, fate, tick);
        s.breach.on_command(u, fate, tick);
        s.ferry.on_command(u, fate, tick);
        s.explore.on_command(u, fate, tick);
        if (s.params.smart_clicks) s.live_detour.note(u, fate, tick);
        if (fate != Fate::Sent) {
            for (auto id : u.ants) {
                auto it = s.members.find(id);
                if (it == s.members.end()) continue;
                // Commander R5 pending-vs-sent lifecycle: clear pending replacement while preserving live commit intact!
                it->second.memory.has_pending_commit = false;
                it->second.memory.pending_commit = State::Commit{};
                if (it->second.memory.commit.kind == State::CommitKind::None) {
                    if (it->second.action == State::Action::Ignite) it->second.retry = 0;
                    it->second.action = State::Action::Harvest;
                }
            }
            s.march_again = 0;
        }
    }
    // Handle MudHump mid-journey chain steps whose unwrapped list is empty.
    if (unwrapped.empty() && !c.ants.empty()) {
        for (const auto id : c.ants) {
            auto it = s.members.find(id);
            if (it == s.members.end()) continue;
            auto& mem = it->second.memory;
            if (fate != Fate::Sent) {
                mem.has_pending_commit = false;
                mem.pending_commit = State::Commit{};
            } else if (mem.has_pending_commit && mem.pending_commit.kind == State::CommitKind::Chain) {
                mem.commit = mem.pending_commit;
                mem.commit.issued_tick = tick;
                mem.commit.last_progress = tick;
                mem.has_pending_commit = false;
            } else if (mem.commit.kind == State::CommitKind::Chain) {
                mem.commit.last_progress = tick;
            }
        }
    }
    if (fate != Fate::Sent) return;
    for (const sim::Command& u : unwrapped) {
        s.refusals.sent(u, tick);
        std::vector<uint32_t> landing;
        for (const auto id : u.ants) {
            const auto it = s.members.find(id);
            if (it == s.members.end()) continue;
            auto& mem = it->second.memory;
            if (mem.has_pending_commit) {
                const bool kind_ok =
                    (mem.pending_commit.kind == State::CommitKind::Chain && u.type == sim::CommandType::GroupMove) ||
                    (mem.pending_commit.kind == State::CommitKind::Move && u.type == sim::CommandType::GroupMove) ||
                    (mem.pending_commit.kind == State::CommitKind::Attack && u.type == sim::CommandType::GroupAttack) ||
                    (mem.pending_commit.kind == State::CommitKind::Special && u.type == sim::CommandType::GroupSpecial) ||
                    (mem.pending_commit.kind == State::CommitKind::Stop && u.type == sim::CommandType::Stop);
                if (kind_ok) {
                    mem.commit = mem.pending_commit;
                    mem.commit.issued_tick = tick;
                    mem.commit.last_progress = tick;
                    mem.has_pending_commit = false;
                }
            }
            if ((mem.commit.kind == State::CommitKind::Move || mem.commit.kind == State::CommitKind::Chain) &&
                mem.commit.landing_stage && mem.commit.victim_id != 0u) {
                landing.push_back(id);
                if (s.params.peel_defense) {
                    mem.combo_target = mem.commit.victim_id;
                    mem.combo_until = tick + 60u;
                    if (mem.chase_target != mem.commit.victim_id) mem.chase_target = mem.chase_target_hp = 0;
                }
            }
        }
        if (s.params.chase_leash || s.params.peel_defense) {
            if (u.type == sim::CommandType::GroupAttack) {
                for (const auto id : u.ants) {
                    auto& mem = s.members[id].memory;
                    if (s.params.chase_leash) {
                        if (mem.chase_target == 0 || mem.chase_target != s.pending_attack_target) {
                            mem.chase_target = s.pending_attack_target;
                            mem.chase_started = tick;
                            mem.chase_last_hit = tick;
                            mem.chase_target_hp = s.pending_attack_hp;
                            mem.chase_leash = s.pending_attack_leash;
                        } else if (s.pending_attack_leash > 0) {
                            mem.chase_leash = s.pending_attack_leash;
                        }
                        if (s.pending_attack_anchor.x >= 0) mem.chase_anchor = s.pending_attack_anchor;
                    }
                    if (s.params.peel_defense && s.pending_attack_target != 0) {
                        mem.combo_target = s.pending_attack_target;
                        mem.combo_until = tick + 60;
                    }
                }
            } else if (u.type == sim::CommandType::GroupMove || u.type == sim::CommandType::GroupSpecial ||
                       u.type == sim::CommandType::Stop) {
                for (const auto id : u.ants) {
                    auto& mem = s.members[id].memory;
                    if (u.type == sim::CommandType::GroupMove) mem.ordered_move_until = tick + 100;
                    if (std::find(landing.begin(), landing.end(), id) != landing.end()) continue;
                    mem.chase_target = 0;
                    mem.chase_started = 0;
                    mem.chase_last_hit = 0;
                    mem.chase_anchor = State::Tile{-1, -1};
                    mem.chase_leash = 0;
                    mem.chase_target_hp = 0;
                    mem.combo_target = 0;
                    mem.combo_until = 0;
                }
            }
        }
    }
    s.pending_attack_anchor = State::Tile{-1, -1};
    s.pending_attack_leash = 0;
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
    // In live Kills187 combat (battle_started), pace disjoint squad switches at half focus_ticks (400 ms on Hard,
    // 1.1 s on Medium, 3.0 s on Easy) so CommanderBot fights as 1-2 human-paced squads without 0.8s mid-fight stalls.
    const uint32_t switch_gap = (s.brawling && s.battle_started && s.params.smart_clicks)
        ? std::max<uint32_t>(1u, s.params.focus_ticks / 2u) : s.params.focus_ticks;
    s.next_focus = tick + switch_gap;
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
    auto& s = *state_;
    if (v.invite_from() < sim::MAX_PLAYERS && v.tick() >= s.deny_after) {
        if (team_up_answer(v, v.invite_from()) == TeamUpAnswer::Accept) orders.accept(v.invite_from());
        else orders.deny(v.invite_from());
        const uint64_t longest = s.profile.reaction_delay + s.profile.reaction_delay * s.profile.jitter_percent / 100u + s.profile.intent_ttl;
        s.deny_after = v.tick() + longest + 2u;
    }
    if (!v.has_grid() || !v.map()) return;
    if (s.trace) s.trace_step = "none";                      // (Issue #794 provenance only)
    GatedOrders gated(orders);
    s.run(v, gated);
    // The 187 hill is closed and its rally clicks only spent the fight budget.
    // Phase 22: a 2v2 colony on open ground spends those clicks on its ants instead. Bridged and sealed maps keep
    // them (ISLANDS 2v2, seeds 31-90: 28 of 120 with them, 21 without).
    const bool opening_island = s.island_token_map && s.sealed && v.tick() < 1200u;
    if (!opening_island && gated.empty() && !s.pending && v.tick() >= s.next_click && s.releases.size() < s.params.apm &&
        v.game_mode() != sim::GameMode::Kills187 && (v.ally() >= sim::MAX_PLAYERS || s.sealed || s.connected)) {
        if (s.trace) s.trace_step = "hill_points";
        s.hill_points(v, gated);
    }
    // Commander R5: MudHump runs strictly on temporary Orders + temporary MudHump state copy, validated through
    // admit_mud_hump() / admit_ant(), committing speculative state ONLY when all transformed/resumed intents pass.
    s.admit_mud_hump(v, gated, level_);
    // Observe the final assignment, including temporary island crews.
    for (const auto& a : v.mine()) {
        const auto role = s.assignment(a.id);
        auto& previous = s.observed.try_emplace(a.id, role).first->second;
        if (previous != role) ++s.stats.owner_flips;
        previous = role;
    }
}

void CommanderBot::State::admit_mud_hump(const BotView& v, GatedOrders& out, Level level) {
    if (level != Level::Hard || !params.smart_clicks || !tactics.plan.mud_hump ||
        brawling || fire_caged || !breakouts.empty() || crossing.active() || crew.active()) {
        return;
    }
    const bool was_empty = out.empty();
    const bool single_move = out.size() == 1u &&
        out.intents().front().command.type == sim::CommandType::GroupMove &&
        out.intents().front().command.ants.size() == 1u &&
        !out.intents().front().pickup && out.intents().front().chain == 0u;
    const auto& home_hill = v.map()->hill(v.seat());
    const uint32_t single_ant = single_move ? out.intents().front().command.ants.front() : 0u;
    const bool others_need_clicks = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
        if (a.id == single_ant) return false;
        if (a.idle() && !v.has_pending_path(a.id)) return true;
        if (a.state == sim::UnitState::Attacking || a.state == sim::UnitState::Flinch ||
            a.state == sim::UnitState::Knockback) return true;
        if (guide && doorway.usable() && home_hill.present && (a.holding || a.carried_points > 0) &&
            a.tile.chebyshev_dist(home_hill.entrance) <= 6) return true;
        return false;
    });
    const bool urgent_escape = single_move && out.intents().front().priority == Priority::Urgent;
    const bool can_mid_journey = was_empty && !pending && v.tick() >= next_click && v.tick() >= next_focus;
    const bool can_emit = chain_left == 0 && releases.size() < params.apm &&
        (!others_need_clicks || urgent_escape) &&
        (single_move || can_mid_journey);

    AntLedger mud_ledger;
    for (const auto& a : v.mine()) {
        if (!can_emit || (single_move && a.id != single_ant)) {
            mud_ledger.take(a.id, StandardBot::kGate);
            continue;
        }
        const auto mit = members.find(a.id);
        const bool gate_busy = guard_posted(v, a) ||
            is_committed_to(v, a.id, CommitKind::Special) ||
            (mit != members.end() && mit->second.memory.recent_hits >= 2) ||
            (mit != members.end() && (mit->second.action != Action::Harvest && mit->second.action != Action::Heal)) ||
            (mit != members.end() && (mit->second.role == Role::Fire || mit->second.role == Role::Bomber ||
                                      mit->second.role == Role::Escort)) ||
            pilot(a.id) || a.id == reset_ant || ledger.rank(ledger.owner(a.id)) >= 4;
        if (gate_busy) mud_ledger.take(a.id, StandardBot::kGate);
    }

    // Speculative execution on temporary Orders + temporary MudHump copy (zero side effects if rejected).
    Orders scratch;
    if (single_move) scratch.edit().push_back(out.intents().front());
    MudHump temp_mud = mud_hump;
    temp_mud.apply(v, tactics.plan, profile, mud_ledger, scratch, guide && doorway.usable());

    const bool unchanged_empty = was_empty && scratch.intents().empty();
    const bool unchanged_single = single_move && scratch.intents().size() == 1u &&
        scratch.intents().front().chain == 0u &&
        scratch.intents().front().command == out.intents().front().command;
    if (unchanged_empty || unchanged_single) {
        // Tracking-only update (tile entries / goals / prune), no new orders emitted.
        mud_hump = std::move(temp_mud);
        return;
    }

    // Validate every transformed chain click and resumed attack (mud_hump.cpp:897) through the gate.
    bool valid = can_emit && !scratch.intents().empty() && (releases.size() + scratch.intents().size() <= params.apm);
    for (size_t i = 0; valid && i < scratch.intents().size(); ++i) {
        const Intent& item = scratch.intents()[i];
        const auto& cmd = item.command;
        if (cmd.ants.size() != 1u) { valid = false; break; }
        const uint32_t aid = cmd.ants.front();
        const auto ait = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
        if (ait == v.mine().end()) { valid = false; break; }
        const Tile target_tile{cmd.tile_x, cmd.tile_y};
        if (!v.grid().in_bounds(target_tile)) { valid = false; break; }
        if (cmd.type == sim::CommandType::GroupAttack) {
            // Resumed attack from mud_hump.cpp:897 must pass full resolve_click() + admit_ant().
            const AntView* foe = nullptr;
            for (const AntView* e : enemies(v)) {
                if (e->tile == target_tile && !ant_submerged(v, *e)) { foe = e; break; }
            }
            if (foe == nullptr || !admit_ant(v, *ait, item, foe, true).allowed) { valid = false; break; }
            Intent copy = item;
            if (!resolve_click(v, copy, nullptr)) { valid = false; break; }
        } else if (cmd.type == sim::CommandType::GroupMove) {
            if (item.pickup || v.powerup_at(target_tile) != nullptr ||
                (is_hazard_tile(v.grid(), target_tile, ait->type) && !v.grid().get_cell(target_tile).has_completed_bridge())) {
                valid = false;
                break;
            }
            if (i == 0u) {
                if (!admit_ant(v, *ait, item, nullptr, true).allowed) { valid = false; break; }
                if (refusals.is_blocked(aid, cmd.type, target_tile, v.tick())) { valid = false; break; }
            } else if (item.gap_lo == 0u) {
                valid = false;
                break;
            }
        } else {
            valid = false;
            break;
        }
    }

    if (!valid) {
        // Discard rejected transformation and speculative MudHump state cleanly; preserve original authorized `out`.
        return;
    }

    // Commit speculative MudHump state and publish validated orders through CommanderOrderGate.
    const bool is_chain = scratch.intents().size() > 1u || scratch.intents().front().chain != 0u;
    const Intent first_intent = scratch.intents().front();
    const Intent final_intent = scratch.intents().back();
    mud_hump = std::move(temp_mud);
    CommanderOrderGate::replace_all(out, std::move(scratch));
    if (is_chain) chain_left = out.size();
    pending = true;
    focus = first_intent.command.ants;
    if (!first_intent.command.ants.empty()) {
        const uint32_t aid = first_intent.command.ants.front();
        const auto ait = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
        if (ait != v.mine().end()) {
            const AntView* foe = nullptr;
            if (first_intent.command.type == sim::CommandType::GroupAttack) {
                const Tile at{first_intent.command.tile_x, first_intent.command.tile_y};
                for (const AntView* e : enemies(v)) {
                    if (e->tile == at) {
                        foe = e;
                        pending_attack_target = e->id;
                        pending_attack_hp = e->hp;
                        break;
                    }
                }
            }
            auto& mem = members[aid].memory;
            const bool prev_landing = single_move && mem.has_pending_commit && mem.pending_commit.landing_stage;
            const uint32_t prev_victim = prev_landing ? mem.pending_commit.victim_id : 0u;
            const bool prev_heal = single_move && mem.has_pending_commit && mem.pending_commit.heal;
            Commit c = build_commit(v, *ait, final_intent, foe);
            if (is_chain) c.kind = CommitKind::Chain;
            if (prev_landing) {
                c.landing_stage = true;
                c.victim_id = prev_victim;
            }
            if (prev_heal) c.heal = true;
            mem.pending_commit = c;
            mem.has_pending_commit = true;
        }
    }
}

}  // namespace ants::ai
