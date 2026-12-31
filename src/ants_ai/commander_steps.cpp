// Issue #701: State::run() as an explicit priority table.
//
// A look first refreshes what every step reads (the enemy snapshot, hits, standing, refusals, the members and their
// idle clocks, defense, the rush and torch watches, the radar, the strategy), then pays the click budget, then walks
// the step table below in order. The first step that returns true ends the look: it issued the look's single click,
// or it owns the rest of the look (a 187 brawl, a pilot's launch site, a bridged map, a lockout, a sealed island).
// The tables are the old early-return chain, step for step; commander_steps_open.cpp has the open-ground steps
// and commander_steps_bridged.cpp the bridged-map ones.
#include "commander_state.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/hazard_safety.hpp"

namespace ants::ai {

bool CommanderBot::State::run_steps(const StepRow* rows, size_t count, const BotView& v, GatedOrders& out) {
    for (size_t i = 0; i < count; ++i) {
        if (trace) trace_step = rows[i].name;                // (provenance only: no step reads it)
        if ((this->*rows[i].step)(v, out)) return true;
    }
    return false;
}

void CommanderBot::State::run(const BotView& v, GatedOrders& out) {
    // Issue #701: the enemy snapshot every module reads this look.
    look_threats(v);
    tactics.memory.update(v, *v.map(), true);
    observe_hits(v);
    tactics.standing = standing_of(tactics.plan, v, *v.map());
    refusals.look(v);
    ledger.forget_missing(v.mine());
    // Temporary harvest exclusions must never block a later doorway click.
    ledger.release_all(reserved);
    breakouts.erase(std::remove_if(breakouts.begin(), breakouts.end(), [](const Breakout& r) { return !r.pilot; }), breakouts.end());
    for (const auto& job : breakouts) ledger.take(job.pilot, reserved);
    while (!recent_losses.empty() && v.tick() > recent_losses.front() + 1800u) recent_losses.pop_front();
    for (auto& dq : enemy_base_losses) {
        while (!dq.empty() && v.tick() > dq.front() + 2400u) dq.pop_front();
    }
    for (auto it = members.begin(); it != members.end();) {
        if (std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) { return a.id == it->first; })) {
            if (v.tick() > 20u && v.game_mode() != sim::GameMode::Kills187) {
                recent_losses.push_back(v.tick());
                const auto ptit = previous_tiles.find(it->first);
                if (ptit != previous_tiles.end() && v.map()) {
                    const Tile died_at = ptit->second;
                    const auto& home = v.map()->hill(v.seat());
                    const int32_t d_own = home.present ? died_at.chebyshev_dist(home.entrance) : 1000;
                    for (uint8_t et = 0; et < sim::MAX_PLAYERS; ++et) {
                        if (et == v.seat() || et == v.ally() || !v.rows()[et].present || v.rows()[et].dropped) continue;
                        const auto& eh = v.map()->hill(et);
                        if (!eh.present) continue;
                        const int32_t d_eh = died_at.chebyshev_dist(eh.entrance);
                        if (d_eh <= 16 && d_eh < d_own) {
                            enemy_base_losses[et].push_back(v.tick());
                            if (it->second.memory.last_type == Type::Bomber) {
                                base_hold_until = std::max(base_hold_until, v.tick() + 1800u);
                            }
                            if (enemy_base_losses[et].size() >= 2u) {
                                enemy_base_backoff_until[et] = std::max(enemy_base_backoff_until[et], v.tick() + 1200u);
                            }
                            break;
                        }
                    }
                }
            }
            flights.erase(it->first);
            observed.erase(it->first);
            it = members.erase(it);
        } else ++it;
    }
    reconcile_commits(v);
    for (const auto& a : v.mine()) {
        auto& member = members[a.id];
        member.memory.last_type = a.type;
        if (connected && (a.holding || a.carried_points)) {
            member.waiting = false;
            if (!a.idle() || v.has_pending_path(a.id) || !member.idle_since) member.idle_since = v.tick();
        } else if (!a.idle() || a.holding || a.carried_points || v.has_pending_path(a.id)) {
            member.waiting = false;
            member.idle_since = 0;
        } else if (!member.waiting) {
            member.waiting = true;
            member.idle_since = v.tick();
        } else if (v.tick() - member.idle_since >= 2ull * profile.reaction_delay && !guard_posted(v, a)) {
            // (Stage 1C-R2: a live HillGuard post is idle by design: its bounded lease, not idling, ends it.)
            member.action = Action::Harvest;
            member.retry = 0;
            member.waiting = false;
        }
        if (a.state == sim::UnitState::Attacking) {
            if (member.memory.attacking_since == 0) member.memory.attacking_since = v.tick();
        } else {
            member.memory.attacking_since = 0;
        }
        if (member.memory.recent_hits > 0 && v.tick() > member.memory.last_hit_tick + 80u) {
            member.memory.recent_hits = 0;
        }
        bool holding_cager = false;
        if (params.cage_breach && cage_alert && cage_caster != 0 && a.type == Type::Combat && v.has_grid()) {
            for (const AntView* e : enemies(v)) {
                if (e->id == cage_caster && v.grid().has_fire_at(e->tile) && a.tile.chebyshev_dist(e->tile) <= 1) {
                    holding_cager = true;
                    break;
                }
            }
        }
        if (holding_cager) {
            if (member.memory.cage_hold_since == 0) member.memory.cage_hold_since = v.tick();
        } else {
            member.memory.cage_hold_since = 0;
        }
        if (a.idle() && !v.has_pending_path(a.id)) {
            member.memory.chase_target = 0;
        } else if (params.chase_leash && member.memory.chase_target != 0) {
            for (const AntView* foe : enemies(v)) {
                if (foe->id != member.memory.chase_target) continue;
                if (member.memory.chase_target_hp && foe->hp < member.memory.chase_target_hp) {
                    member.memory.chase_last_hit = v.tick();
                }
                member.memory.chase_target_hp = foe->hp;
                break;
            }
        }
        if (a.type == Type::Bomber) {
            ++stats.bomber_samples;
            if (a.idle() && !a.holding && !v.has_pending_path(a.id)) ++stats.bomber_idle;
        }
        // Phase 23: a Combat Ant scores only while it carries food and fights only beside an enemy.
        if (a.type == Type::Combat && a.hp) {
            ++stats.combat_samples;
            if (a.holding || a.carried_points) ++stats.combat_carrying;
            else if (!enemy_near(v, a.tile, 3)) {
                ++stats.combat_idle;
                if (a.idle() && !v.has_pending_path(a.id)) ++stats.combat_stand;
            }
        }
    }
    update_fire_cage(v);
    update_defense(v);
    // Phase 20: an early rush replans at once (next_plan = 0).
    watch_rush(v);
    // Phase 22: note every enemy Fire Ant that dies, for the mid-game lock.
    if (params.torch_opportunist) watch_torches(v);
    // Phase 22.1: the approach radar reads every look, so a closing or hovering ant is judged on fresh steps.
    if (params.thief_guard && v.game_mode() != sim::GameMode::Kills187 && v.map()->hill(v.seat()).present)
        track_approach(v, v.map()->hill(v.seat()).raid);
    // Phase 25: thefts at the ally's hole, for its ring.
    if (params.ally_ring) watch_ally_hole(v);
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
        next_click = v.tick();
        // Phase 26.3 (#779): in Kills187, preserve human-like selection-switch pacing (focus_ticks) instead of
        // wiping next_focus every tick so CommanderBot never micro-juggles 4-5 separate ants simultaneously.
        if (!brawling || !params.smart_clicks) next_focus = v.tick();
    }
    if (pending || v.tick() < next_click || releases.size() >= params.apm) return;
    reflex = response = false;
    // Every look, in priority order (Score play and 187 alike).
    static constexpr StepRow kLook[] = {
        {"heal", &State::step_heal},                         // hurt ants walk home or bite a Cheerio
        {"lost_target", &State::step_lost_target},           // the squad's victim is gone: step off a hazard edge
        {"leash_chases", &State::step_leash_chases},         // Phase 26: recall stale/deep chases, 0x0F auto-engages, shore danger
        {"brawl", &State::step_brawl},                       // 187: the brawl owns the look
        {"hop", &State::step_hop},                           // finish an armed Bomber hop before anything else
        {"cage_breach", &State::step_cage_breach},           // Phase 26: prevent & breach dynamic fire cages before anything else
        {"repair_first", &State::step_repair_first},         // after two thefts the wall keeper goes first
        {"escort_pickup", &State::step_escort_pickup},
        {"repair", &State::step_repair},
        {"ring", &State::step_ring},                         // Phase 25: keep our (or the ally's) hole ring alive
        {"reflexes", &State::step_reflexes},                 // retaliation, then (2v2) adjacent contact
        {"rescue_ally", &State::step_rescue_ally},           // Phase 26.5: 2v1 collapse on attackers of any struck ally
        {"rush_peel", &State::step_rush_peel},               // Phase 26: Score-mode all-hands anti-rush peel & rally
        {"punish_rush", &State::step_punish_rush},
        {"guard_hill", &State::step_guard_hill},             // Phase 22: swarm a Thief closing on our hill
        {"claim_adjacent", &State::step_claim_adjacent},
        {"team_support", &State::step_team_support},
        {"ally_defense", &State::step_ally_defense},
        {"assist", &State::step_assist},
        {"breakout", &State::step_breakout},
        {"pilot_hold", &State::step_pilot_hold},             // a pilot owns the launch site: harvest only
        {"clear_bridge", &State::step_clear_bridge},
        {"unplug_powerup", &State::step_unplug_powerup},     // Phase 26.5: legal power-up chokepoint crossing
        {"connected", &State::step_connected},               // bridged maps: kConnected owns the rest of the look
        {"team_supplies", &State::step_team_supplies},
        {"utility", &State::step_utility},
        {"reset_trapped", &State::step_reset_trapped},
        {"pocket", &State::step_pocket},
        {"drown", &State::step_drown},                       // Phase 16
        {"hunt_torch", &State::step_hunt_torch},             // Phase 21
        {"hunt", &State::step_hunt},
        {"free_thieves", &State::step_free_thieves},
        {"finish", &State::step_finish},
        {"lockout_hold", &State::step_lockout_hold},         // a lockout or pursuit: harvest only
        {"route_food", &State::step_route_food},
        {"loaded_pilot", &State::step_loaded_pilot},
        {"sealed", &State::step_sealed},                     // sealed islands own the rest of the look
        {"deposit", &State::step_deposit},
        {"island_orders", &State::step_island_orders},
        {"long_haul", &State::step_long_haul},
        {"combat", &State::step_combat},
        {"contest_harvest", &State::step_contest_harvest},   // Phase 23
        {"playbook_guard", &State::step_playbook_guard},     // Phase 19
        {"bomber_meta", &State::step_bomber_meta},           // Phase 22 duel hat, Phase 21 meta
        {"specialists", &State::step_specialists},
        {"hatch", &State::step_hatch},
        {"pickup", &State::step_pickup},
        {"economy", &State::step_economy},                   // always ends the look
    };
    run_steps(kLook, std::size(kLook), v, out);
}

// ---- The common steps ----

// Hurt ants walk home (or bite a Cheerio on the way); recovering fighters regroup at the queue.
bool CommanderBot::State::step_heal(const BotView& v, GatedOrders& out) {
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
        const int effective_retreat_hp = (params.colony_hygiene && sole_fire_vip(v, a) && enemy_near(v, a.tile, 4) &&
                                          escorts_near(v, a) == 0) ? std::max(m.retreat_hp, 6) : m.retreat_hp;
        const bool finish_hit = !m.recovering && !escort_opening && any_enemy(v, [&](const AntView& e) {
            return e.hp <= 2 && a.tile.chebyshev_dist(e.tile) <= 1;
        });
        const bool retreat = !m.memory.winning_engagement && (m.recovering || (a.hp <= effective_retreat_hp && !finish_hit));
        if (!retreat && m.action == Action::Heal) m.action = Action::Harvest;
        const bool is_team = v.ally() < sim::MAX_PLAYERS;
        const bool hurt_carrier = params.peel_defense && a.holding && a.hp <= effective_retreat_hp && !finish_hit &&
            home.present && a.tile.chebyshev_dist(home.entrance) > 5 && v.tick() >= m.retry &&
            (is_team ? (a.idle() || (a.hp <= 2 && enemy_near(v, a.tile, 3)))
                     : (a.idle() || enemy_near(v, a.tile, 4)));
        if (!retreat || !a.takes_orders() || (a.holding && !hurt_carrier) || !home.present || !v.hill_enterable()) continue;
        if (((params.cage_breach && fire_caged) || (params.island_survival && (sealed || connected))) &&
            !can_reach_home(v, a)) continue;
        const bool chased = enemy_near(v, a.tile, 4);
        const bool regroup = !hurt_carrier && m.recovering && a.hp == 10;
        if (regroup && a.tile.chebyshev_dist(queue_of(v)) <= 3) continue;
        if (m.action == Action::Heal && !a.idle() && !(m.heal_bite && chased)) continue;
        if (params.island_survival && (sealed || connected) && m.action == Action::Heal && a.idle() && v.tick() < m.retry) continue;
        Tile destination = regroup ? queue_of(v) : home.entrance;
        if (params.island_survival && (sealed || connected) && a.type != Type::Swimmer &&
            a.tile.chebyshev_dist(destination) > 1 && EngineWalks(v).click(a, destination) == EngineWalks::Walk::None) continue;
        if (!v.bombs().empty() && !heal_route(v, a, destination)) continue;
        if (!hurt_carrier && !m.recovering && !chased && m.action != Action::Heal && destination == home.entrance) {
            const auto bite = heal_food(v, a);
            if (bite.x >= 0) {
                Orders nibble;
                nibble.move({a.id}, bite, Priority::Urgent);
                pending_heal_move = true;
                const bool sent_nibble = issue(v, out, nibble.intents().front());
                pending_heal_move = false;
                if (sent_nibble) {
                    m.action = Action::Heal;
                    m.heal_bite = true;
                    m.memory.snack = bite;
                    return true;
                }
            }
        }
        std::vector<uint32_t> patients{a.id};
        if (!hurt_carrier && m.recovering && v.bombs().empty()) {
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
        pending_heal_move = true;
        const bool sent_heal = issue(v, out, heal.intents().front());
        pending_heal_move = false;
        if (sent_heal) {
            for (auto id : patients) {
                members[id].action = Action::Heal;
                members[id].heal_bite = false;
                if (params.peel_defense && hurt_carrier) members[id].retry = v.tick() + 60;
                else if (params.island_survival && (sealed || connected)) members[id].retry = v.tick() + 100;
            }
            return true;
        }
    }
    return false;
}

// The squad's victim is gone: an idle member of the last selection on a hazard edge steps inland.
bool CommanderBot::State::step_lost_target(const BotView& v, GatedOrders& out) {
    if (!target || std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) { return e.id == target; })) return false;
    target = 0;
    for (const auto& a : v.mine()) {
        if (!a.idle() || a.holding || v.has_pending_path(a.id) ||
            std::find(focus.begin(), focus.end(), a.id) == focus.end() || !on_hazard_edge(v.grid(), a.tile, a.type)) continue;
        const Tile dest = find_safe_inland_tile(v, v.seat(), a, {});
        if (dest.x < 0) continue;
        Orders step;
        step.move({a.id}, dest);
        if (issue(v, out, step.intents().front())) return true;
    }
    return false;
}

// 187: the brawl owns the look.
bool CommanderBot::State::step_brawl(const BotView& v, GatedOrders& out) {
    if (v.game_mode() != sim::GameMode::Kills187) return false;
    if (v.fog_of_war() && dispatch_explore(v, out)) return true;
    const bool team = v.ally() < sim::MAX_PLAYERS;
    // Duels still assemble before their first attack. Allied packs
    // coordinate from the first look, including command refusals.
    if (team && phase == SquadPhase::Assemble && joint_opening(v, out)) {
        phase = SquadPhase::Engage;
        return true;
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
    if (team || phase == SquadPhase::Engage || scattered || v.fog_of_war()) dispatch_task(team_brawl, v, out);
    else combat(v, out);
    return true;
}

// Finish an armed hop before changing selection. Long approaches
// and the flight itself leave the click available to everyone else.
bool CommanderBot::State::step_hop(const BotView& v, GatedOrders& out) {
    for (auto& job : breakouts) {
        if (!v.grid().has_bomb_at(job.hop.bomb)) continue;
        const auto ready = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.id == job.pilot && a.tile == job.hop.from && a.type == Type::Bomber;
        });
        if (!ready) continue;
        active_pilot = job.pilot;
        const bool sent = advance(job, v, out);
        active_pilot = 0;
        if (sent || job.pilot) return true;
    }
    return false;
}

// After repeated raids the keeper gets the first click, even before recruitment.
bool CommanderBot::State::step_repair_first(const BotView& v, GatedOrders& out) { return thefts >= 2 && repair(v, out); }
bool CommanderBot::State::step_escort_pickup(const BotView& v, GatedOrders& out) {
    return escort_opening && !sealed && !can_escort && pickup(v, out);
}
bool CommanderBot::State::step_repair(const BotView& v, GatedOrders& out) { return thefts < 2 && repair(v, out); }
bool CommanderBot::State::step_ring(const BotView& v, GatedOrders& out) { return ring_side != RingSide::None && keep_ring(v, out); }

bool CommanderBot::State::step_reflexes(const BotView& v, GatedOrders& out) {
    if (stats.reflex_releases * 2 >= total) return false;
    if (retaliate(v, out)) {
        reflex = response = true;
        return true;
    }
    // Duel contact reflexes traded harvest clicks for even fights.
    if (v.ally() < sim::MAX_PLAYERS && contact(v, out)) {
        reflex = true;
        return true;
    }
    return false;
}

bool CommanderBot::State::step_punish_rush(const BotView& v, GatedOrders& out) { return punish_rush(v, out); }
// Phase 22: swarm an enemy Thief closing on our hill on every map, before it steals.
bool CommanderBot::State::step_guard_hill(const BotView& v, GatedOrders& out) { return guard_hill(v, out); }
bool CommanderBot::State::step_claim_adjacent(const BotView& v, GatedOrders& out) { return claim_adjacent(v, out); }
bool CommanderBot::State::step_team_support(const BotView& v, GatedOrders& out) {
    return v.ally() < sim::MAX_PLAYERS && (sealed || connected) && dispatch_task(support, v, out);
}
bool CommanderBot::State::step_ally_defense(const BotView& v, GatedOrders& out) { return team_on(v) && ally_defense(v, out); }
// Phase 22: Workers walking to an ally's skirmish lost the food race on open maps (TINY, GAUNTLET 2v2). On bridged
// and sealed maps assist() only answers raids on the ally's hill, and ISLANDS needs that.
bool CommanderBot::State::step_assist(const BotView& v, GatedOrders& out) {
    return v.ally() < sim::MAX_PLAYERS && (sealed || connected) && assist(v, out);
}
bool CommanderBot::State::step_breakout(const BotView& v, GatedOrders& out) { return !breakouts.empty() && breakout(v, out); }

// Avoid competing flight plans while a pilot owns the launch site.
bool CommanderBot::State::step_pilot_hold(const BotView& v, GatedOrders& out) {
    if (connected || std::none_of(breakouts.begin(), breakouts.end(), [](const Breakout& r) { return r.pilot; })) return false;
    if (!deposit(v, out)) economy(v, out);
    return true;
}

bool CommanderBot::State::step_clear_bridge(const BotView& v, GatedOrders& out) {
    return water && (connected || !minefield) && clear_bridge(v, out);
}

// The harvest step ends every look that reaches it.
bool CommanderBot::State::step_economy(const BotView& v, GatedOrders& out) {
    economy(v, out);
    return true;
}

}  // namespace ants::ai
