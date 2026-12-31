// The Combat squad: damage and recovery (update_defense), pursuit and the squad fight.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/fight_plan.hpp"
#include "ants_ai/group_fight.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_util::centroid;
using commander_util::power;

void CommanderBot::State::update_defense(const BotView& v) {
    const auto& home = v.map()->hill(v.seat());
    if (!home.present || v.game_mode() == sim::GameMode::Kills187) return;
    if (v.score() < last_score && any_enemy(v, [&](const AntView& e) {
        return e.type == Type::Thief && e.tile.chebyshev_dist(home.raid) <= 2;
    })) {
        ++thefts;
        defend_until = v.tick() + (thefts >= 2 ? 900 : 300);
        next_plan = 0;
    }
    last_score = v.score();

    // Evaluate damage even while another selection owns the next click.
    // Recovery stays latched through knockback and the walk home.
    bool regroup = false;
    int ready = 0;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (m.action == Action::Ignite && m.playbook && v.grid().has_fire_at(m.site)) {
            ++stats.enemy_fires;
            m.playbook = false;
        }
        if (m.action == Action::Plant && m.playbook && v.grid().has_bomb_at(m.site)) {
            ++stats.cutoff_bombs;
            m.playbook = false;
        }
        // Phase 23: the doorway mine is in the ground.
        if (m.action == Action::Plant && base_target.x >= 0 && m.site == base_target && v.grid().has_bomb_at(m.site)) {
            ++stats.base_bombs;
            base_target = Tile{-1, -1};
        }
        if (m.action == Action::Ignite && (v.grid().has_fire_at(m.site) ||
            a.state == sim::UnitState::Knockback || a.state == sim::UnitState::CantGo ||
            (!pending && !v.has_pending_path(a.id) && a.state != sim::UnitState::Walking &&
             a.state != sim::UnitState::PlacingFire))) {
            m.action = Action::Harvest;
            m.retry = next_plan = 0;
        }
        // Phase 21: a meta Bomber thrown or blocked on its way gives the plant up instead of freezing beside a melee.
        if (m.action == Action::Plant && m.role == Role::Economy && params.bomber_meta &&
            (a.state == sim::UnitState::Knockback || a.state == sim::UnitState::CantGo)) {
            m.action = Action::Harvest;
        }
        if (a.type != Type::Combat) continue;
        if (a.hp == 10) m.recovering = false;
        const bool home_ok = !params.peel_defense || can_reach_home(v, a);
        if (params.peel_defense && m.recovering && !home_ok) m.recovering = false;
        if (a.hp < 10 && v.hill_enterable() && home_ok) {
            int opponents = 0;
            int enemy_count = 0;
            int32_t nearest_enemy_d = 100;
            bool only_non_combat = true;
            bool killable_near = false;
            for (const AntView* e : enemies(v)) {
                const int32_t d = a.tile.chebyshev_dist(e->tile);
                if (d <= 4 && e->hp <= 4) killable_near = true;
                if (d <= 3) {
                    opponents += power(*e);
                    ++enemy_count;
                    nearest_enemy_d = std::min(nearest_enemy_d, d);
                    if (e->type == Type::Combat) only_non_combat = false;
                }
            }
            int backup = 0;
            for (const auto& ally : v.mine()) {
                if (ally.id != a.id && ally.type == Type::Combat && ally.tile.chebyshev_dist(a.tile) <= 2)
                    backup += power(ally) / 3;
            }
            const bool shore_exposed = params.shore_safety && self_drown_exposed(v, a, a.tile, 2);
            const bool edge = opponents && (on_hazard_edge(v.grid(), a.tile, a.type) || shore_exposed);
            const int32_t winning_hp = only_non_combat ? 4 : (v.ally() < sim::MAX_PLAYERS ? 6 : 5);
            const bool power_ok = only_non_combat ? (power(a) >= enemy_strength(v, a.tile, 5))
                                                  : (power(a) > enemy_strength(v, a.tile, 5));
            const bool winning_1v1 = params.peel_defense && a.hp >= winning_hp && enemy_count == 1 && nearest_enemy_d <= 1 &&
                power_ok && !edge;
            const bool finishing_prey = params.peel_defense && a.hp >= 5 && killable_near && !edge &&
                opponents <= power(a) + backup;
            m.memory.winning_engagement = winning_1v1 || finishing_prey;
            if (winning_1v1 || finishing_prey) {
                m.recovering = false;
            } else {
                m.recovering |= a.hp <= 3 || (a.hp <= 6 && opponents >= power(a) + backup) || (edge && a.hp <= 8);
            }
        }
        regroup |= m.recovering && m.role == Role::Assault;
        if (!m.recovering && !a.holding && !a.carried_points && a.takes_orders()) ++ready;
    }
    if (regroup && ready < 2) {
        phase = SquadPhase::Withdraw;
        target = 0;
        for (const auto& a : v.mine()) {
            auto& m = members[a.id];
            if (a.type == Type::Combat && m.role == Role::Assault && !m.memory.winning_engagement &&
                (!params.peel_defense || can_reach_home(v, a)))
                m.recovering = true;
        }
    }
    if (can_escort && ready < 2 && (v.ally() >= sim::MAX_PLAYERS || opening_crew > 4)) next_plan = 0;
    can_escort = ready >= 2;
}

bool CommanderBot::State::pursue(const BotView& v, Orders& out, const std::vector<const AntView*>& fighters) {
    const AntView* prey = nullptr;
    bool any_knockback = false;
    bool hold_knockback_target = false;
    int32_t best = 100000;
    // Phase 23: on the leash the squad only strikes what came near it.
    const bool leash = leash_on(v) && v.tick() >= defend_until;
    const auto can_prequeue = [&](const AntView& a, const AntView& e) -> bool {
        if (!params.peel_defense || profile.follow_up_reaction < 3u || a.state != sim::UnitState::Attacking) return false;
        if (pursue_tile == e.tile && v.tick() < pursue_tick + 8u) return false;
        const auto it = members.find(a.id);
        if (it == members.end() || it->second.memory.attacking_since == 0 ||
            v.tick() < it->second.memory.attacking_since + prequeue_min_ticks(a.type)) return false;
        const int32_t d = a.tile.chebyshev_dist(e.tile);
        if (e.state == sim::UnitState::Knockback) return d >= 3 && d <= 5;
        if (e.state == sim::UnitState::Flinch) return d >= 2 && d <= 5;
        return false;
    };
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (e.state == sim::UnitState::EnteringBase || e.state == sim::UnitState::Drowning) continue;
        if (plan.goal == ColonyGoal::Defend && e.tile.chebyshev_dist(v.map()->hill(v.seat()).raid) > 14) continue;
        // Phase 23.1: on the leash an enemy on a power-up hat (it cannot be hurt there) is no prey.
        // Phase 26: make kSkipMound | kSkipHats unconditional when smart_clicks is on.
        if ((leash || params.smart_clicks) && !threat_ok(v, e, kSkipMound | kSkipHats)) continue;
        // Phase 26.4: non-Fire fighters cannot enter fire walls to land melee hits; skip fire-wall enemies.
        if (v.has_grid() && v.grid().in_bounds(e.tile) && v.grid().has_fire_at(e.tile) &&
            std::all_of(fighters.begin(), fighters.end(), [](const AntView* f) { return f->type != Type::Fire; })) continue;
        if (params.chase_leash && !fighters.empty() &&
            std::all_of(fighters.begin(), fighters.end(), [&](const AntView* f) {
                const auto it = members.find(f->id);
                return it != members.end() && it->second.memory.shun_enemy == e.id && v.tick() < it->second.memory.shun_until;
            })) continue;
        // Knockback can split the formation. Retarget from the nearest eligible
        // available escort, giving a carrier a six-tile head start.
        const Tile aim_tile = e.state == sim::UnitState::Knockback ? predicted_knock_land(v, e) : e.tile;
        int distance = 10000;
        for (const auto* a : fighters) {
            if (!a->takes_orders() && !can_prequeue(*a, e)) continue;
            if (fire_tile_blocked(v, *a, e.tile) || !approach_safe(v, *a, e)) continue;
            distance = std::min(distance, a->tile.chebyshev_dist(aim_tile));
        }
        if (leash && distance > static_cast<int>(params.combat_leash)) continue;
        if (e.state == sim::UnitState::Knockback) {
            // Phase 26.5: track predicted Knockback landing tile; stage/close on landing instead of abandoning.
            if (!params.peel_defense || distance >= 10000) {
                any_knockback = true;
                if (params.peel_defense && target != 0 && e.id == target && e.hp <= 8) hold_knockback_target = true;
                continue;
            }
        }
        const int joint = team_on(v) && ally_strength(v, e.tile, 1) > 0 ? 40 : 0;   // Phase 20: the ally's victim first
        const int sticky = params.peel_defense && target != 0 && e.id == target ? 80 : 0;
        int water_kill = 0;
        if (params.shore_safety && e.type != Type::Swimmer && !e.holding) {
            for (const auto* a : fighters) {
                if (a->type != Type::Combat || a->tile.chebyshev_dist(e.tile) > 4) continue;
                const Tile ds = drown_stand(v, *a, e);
                if (ds.x >= 0 && a->tile.chebyshev_dist(ds) <= 2) {
                    water_kill = 45;
                    break;
                }
            }
        }
        const int cost = (attacking_squad(e.id, fighters) ? -10000 : 0) + 10 * distance + 20 * e.hp - (e.holding ? 60 : 0) - joint - sticky - water_kill;
        if (cost < best) {
            best = cost;
            prey = &e;
        }
    }
    if (hold_knockback_target && (!prey || (prey->id != target && !attacking_squad(prey->id, fighters) && prey->hp > 4))) {
        return false;
    }
    if (!prey) {
        // Phase 26.3: keep SquadPhase::Engage while our victim finishes knockback flight so we chain-strike on landing
        // instead of withdrawing home or issuing a mid-air GroupMove onto dropped food.
        if (params.peel_defense && any_knockback) return false;
        if (leash) phase = SquadPhase::Assemble;
        else if (v.others().empty() || plan.goal == ColonyGoal::Defend) phase = SquadPhase::Withdraw;
        return false;
    }
    const Tile prey_land = prey->state == sim::UnitState::Knockback ? predicted_knock_land(v, *prey) : prey->tile;
    const auto flight_it = prey->state == sim::UnitState::Knockback ? enemy_flights.find(prey->id) : enemy_flights.end();
    const bool mid_knock_flight = params.peel_defense && prey->state == sim::UnitState::Knockback &&
                                  prey->tile != prey_land &&
                                  (flight_it == enemy_flights.end() || v.tick() < flight_it->second.seen + 16u);
    auto best_landing_stage = [&](const std::vector<uint32_t>& ids) -> Tile {
        Tile best_t{-1, -1};
        int32_t best_d = 10000;
        if (!v.has_grid() || ids.empty()) return best_t;
        const AntView* lead_ant = nullptr;
        for (const auto* a : fighters) if (a->id == ids.front()) { lead_ant = a; break; }
        if (!lead_ant) return best_t;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy) continue;
                const Tile cand{prey_land.x + dx, prey_land.y + dy};
                if (!v.grid().in_bounds(cand) || on_mound(v.grid(), cand) || v.powerup_at(cand) ||
                    v.grid().has_bomb_at(cand) || v.grid().has_fire_at(cand) || commander_util::occupied(v, cand)) continue;
                if (!MapInfo::walkable(v.grid(), v.seat(), cand, v.walk_context())) continue;
                if (params.shore_safety && self_drown_exposed(v, *lead_ant, cand, 2)) continue;
                const int32_t d = lead_ant->tile.chebyshev_dist(cand);
                if (d < best_d) { best_d = d; best_t = cand; }
            }
        }
        return best_t;
    };
    std::vector<uint32_t> pack;
    // A blow interrupts the victim. Leave moving ants on their current
    // opponents while the ready group focuses a fresh target.
    for (const auto* a : fighters) {
        const bool pq = can_prequeue(*a, *prey);
        if (!a->takes_orders() && !pq) continue;
        const int32_t da = a->tile.chebyshev_dist(prey_land);
        if (fire_tile_blocked(v, *a, prey->tile) || !approach_safe(v, *a, *prey)) continue;
        if (prey->state == sim::UnitState::Knockback && !mid_knock_flight && a->tile.chebyshev_dist(prey->tile) < 2) continue;
        if (v.tick() < home_invasion_until && da > 1 && chasing_other(v, *a, prey->id)) continue;
        if (!a->idle() && !pq && da > (prey->state == sim::UnitState::Knockback ? 6 : 5)) continue;
        // Phase 23.1: on the leash each fighter answers only for prey on its own leash; a mate across the map stays on food.
        if (leash && da > static_cast<int>(params.combat_leash)) continue;
        pack.push_back(a->id);
    }
    if (pack.size() < 2) {
        // Phase 26.4/26.5: when 1 fighter is continuing a live combo/knockback chase on our scored prey and holds local
        // advantage, press the combo immediately (moving to the predicted landing tile mid-flight, attacking on touch-down).
        if (params.peel_defense && pack.size() == 1) {
            const AntView* solo = nullptr;
            for (const auto* a : fighters) if (a->id == pack.front()) { solo = a; break; }
            if (solo) {
                const auto& sm = members[solo->id].memory;
                const bool continuing = prey->id == target ||
                                        (sm.combo_target == prey->id && v.tick() < sm.combo_until) ||
                                        prey->state == sim::UnitState::Knockback || prey->state == sim::UnitState::Flinch;
                const int32_t d_solo = solo->tile.chebyshev_dist(prey_land);
                if (continuing && d_solo <= 6 &&
                    !base_backoff_active(v, prey->team, prey_land, 1u) &&
                    !(params.chase_leash && near_enemy_hill_danger(v, *solo, prey))) {
                    int32_t foes_near = 0;
                    for (const AntView* o : enemies(v)) {
                        if (!o->holding && !o->carried_points && o->tile.chebyshev_dist(prey_land) <= 4) foes_near += power(*o);
                    }
                    int32_t ours_near = power(*solo) + ally_strength(v, prey_land, 4);
                    for (const auto& u : v.mine()) {
                        if (u.id != solo->id && !u.holding && !u.carried_points && u.tile.chebyshev_dist(prey_land) <= 4)
                            ours_near += power(u);
                    }
                    if (ours_near >= foes_near || prey->hp <= 4) {
                        if (mid_knock_flight) {
                            const Tile stage = best_landing_stage(pack);
                            if (stage.x >= 0 && solo->tile != stage &&
                                !(solo->state == sim::UnitState::Walking && pursue_tile == stage && v.tick() < pursue_tick + 20u)) {
                                Orders stage_move;
                                stage_move.move(pack, stage, Priority::Urgent);
                                if (issue(v, out, stage_move.intents().front())) {
                                    target = prey->id;
                                    pursue_tile = stage;
                                    pursue_tick = v.tick();
                                    members[solo->id].memory.combo_target = prey->id;
                                    members[solo->id].memory.combo_until = v.tick() + 60u;
                                    return true;
                                }
                            }
                            return false;
                        }
                        const int32_t shift = pursue_tile.x >= 0 ? prey->tile.chebyshev_dist(pursue_tile) : 99;
                        const bool moved_enough = d_solo <= 3 ? (shift >= 1) : (shift >= 2);
                        const bool already_walking = solo->state == sim::UnitState::Walking && !can_prequeue(*solo, *prey) &&
                            sm.chase_target == prey->id && pursue_tile.x >= 0 &&
                            ((shift == 0 && v.tick() < pursue_tick + 32u) || (!moved_enough && v.tick() < pursue_tick + 24u));
                        if (already_walking) return false;
                        Orders cont;
                        cont.attack(pack, prey->tile, Priority::Urgent, true);
                        if (issue(v, out, cont.intents().front())) {
                            target = prey->id;
                            pursue_tile = prey->tile;
                            pursue_tick = v.tick();
                            return true;
                        }
                    }
                }
            }
        }
        // Phase 16: a ready fighter never stands while the rest of the squad works.
        // It strikes the nearest enemy close to it, otherwise it joins the busiest mate.
        const AntView* spare = nullptr;
        for (const auto* a : fighters) {
            if (params.peel_defense && v.tick() < members[a->id].memory.retreat_until) continue;
            if (a->takes_orders() && a->idle() && !spare) spare = a;
        }
        if (!spare) return false;
        const AntView* mate = nullptr;
        for (const auto* a : fighters) {
            if (a->id != spare->id && !a->idle() && !a->holding && !a->carried_points &&
                !members[a->id].recovering && v.tick() >= members[a->id].memory.retreat_until &&
                (!mate || a->tile.chebyshev_dist(prey->tile) < mate->tile.chebyshev_dist(prey->tile))) {
                mate = a;
            }
        }
        const int32_t spare_comp = v.map() ? v.map()->ant_component(v.seat(), spare->tile) : -1;
        const bool mate_joinable = mate != nullptr && mate->takes_orders() &&
                                   (spare_comp < 0 || v.map()->ant_component(v.seat(), mate->tile) == spare_comp) &&
                                   mate->tile.chebyshev_dist(spare->tile) >= 3 &&
                                   mate->tile.chebyshev_dist(spare->tile) <= 10;
        const auto& home = v.map()->hill(v.seat());
        const AntView* foe = nullptr;
        int best_foe = 100000;
        const int max_reach = static_cast<int>(leash ? std::min(params.rejoin_reach, params.combat_leash) : params.rejoin_reach);
        for (const AntView* e : enemies(v)) {
            if (e->state == sim::UnitState::Drowning || !threat_ok(v, *e, kTargetable)) continue;
            const int d = spare->tile.chebyshev_dist(e->tile);
            if (d > max_reach) continue;
            if (e->state == sim::UnitState::Knockback && (!params.peel_defense || d < 3)) continue;
            if (fire_tile_blocked(v, *spare, e->tile) || !approach_safe(v, *spare, *e)) continue;
            if (base_backoff_active(v, e->team, e->tile, 1u)) continue;
            if (params.chase_leash) {
                int32_t foes_near = 0;
                for (const AntView* o : enemies(v)) {
                    if (!o->holding && !o->carried_points && o->tile.chebyshev_dist(e->tile) <= 4) foes_near += power(*o);
                }
                int32_t ours_near = power(*spare) + ally_strength(v, e->tile, 4);
                for (const auto& u : v.mine()) {
                    if (u.id != spare->id && !u.holding && !u.carried_points && u.tile.chebyshev_dist(e->tile) <= 4)
                        ours_near += power(u);
                }
                if (foes_near > ours_near + 15 || near_enemy_hill_danger(v, *spare, e)) continue;
                // Phase 26.4/26.5: avoid solo coin-flips from d >= 4 away from home when a ready mate can regroup 2v1.
                const bool near_home = home.present && e->tile.chebyshev_dist(home.entrance) <= 10;
                const bool rescuing = std::any_of(rescue_crises.begin(), rescue_crises.end(), [&](const auto& kv) {
                    return kv.second.enemy == e->id;
                });
                if (params.peel_defense && mate_joinable && !near_home && !rescuing && e->hp > 4 &&
                    foes_near >= ours_near && d >= 4) continue;
            }
            const auto& spm = members[spare->id].memory;
            const bool keep_combo = params.peel_defense &&
                (e->id == target || (e->id == spm.combo_target && v.tick() < spm.combo_until));
            const int sc = 10 * d + 5 * e->hp - (keep_combo ? 80 : 0);
            if (sc < best_foe) {
                best_foe = sc;
                foe = e;
            }
        }
        Orders order;
        if (foe) order.attack({spare->id}, foe->tile, Priority::Urgent, true);
        else {
            if (!mate || mate->tile.chebyshev_dist(spare->tile) <= 3) return false;
            order.move({spare->id}, mate->tile);
        }
        if (!issue(v, out, order.intents().front())) return false;
        if (foe) {
            target = foe->id;
            pursue_tile = foe->tile;
            pursue_tick = v.tick();
        }
        ++stats.idle_rejoins;
        return true;
    }
    // Phase 26.5b: after repeated failed losses at a defended enemy base while open food exists, back off
    // piecemeal (<3 fighter) dives so ants pivot to food instead of trickling 1-2 at a time.
    if (base_backoff_active(v, prey->team, prey->tile, pack.size())) return false;
    // Phase 26.3: gate near-enemy-hill dives on local combat superiority (prevents 2v5 feeds at an enemy hill).
    if (params.chase_leash && v.map()) {
        const auto& map = *v.map();
        const auto& home = map.hill(v.seat());
        const int32_t dist_own = home.present ? prey->tile.chebyshev_dist(home.entrance) : 1000;
        bool near_ehill = false;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            if (t == v.seat() || t == v.ally() || !v.rows()[t].present || v.rows()[t].dropped) continue;
            const auto& eh = map.hill(t);
            if (eh.present && prey->tile.chebyshev_dist(eh.entrance) <= 8 && prey->tile.chebyshev_dist(eh.entrance) < dist_own) {
                near_ehill = true;
                break;
            }
        }
        if (near_ehill) {
            int32_t pack_power = ally_strength(v, prey->tile, 4);
            for (const auto* a : fighters) {
                if (std::find(pack.begin(), pack.end(), a->id) != pack.end()) pack_power += power(*a);
            }
            int32_t foes_near = 0;
            for (const AntView* e : enemies(v)) {
                if (!e->holding && !e->carried_points && e->tile.chebyshev_dist(prey->tile) <= 4) foes_near += power(*e);
            }
            if (foes_near > pack_power) return false;
        }
    }
    // Phase 26.5: mid-flight Knockback pack continuation moves directly to the predicted landing tile neighbor
    // instead of clicking a stale intermediate pixel tile that downgrades to kOrderMove.
    if (mid_knock_flight) {
        const Tile stage = best_landing_stage(pack);
        if (stage.x >= 0) {
            const bool already_staging = pursue_tile == stage && v.tick() < pursue_tick + 20u &&
                std::all_of(fighters.begin(), fighters.end(), [&](const AntView* a) {
                    return std::find(pack.begin(), pack.end(), a->id) == pack.end() ||
                           a->state == sim::UnitState::Walking || a->tile.chebyshev_dist(prey_land) <= 1;
                });
            if (already_staging) return false;
            Orders stage_move;
            stage_move.move(pack, stage, Priority::Urgent);
            if (issue(v, out, stage_move.intents().front())) {
                target = prey->id;
                pursue_tile = stage;
                pursue_tick = v.tick();
                for (const uint32_t id : last_issued_ants) {
                    members[id].memory.combo_target = prey->id;
                    members[id].memory.combo_until = v.tick() + 60u;
                }
                return true;
            }
        }
        return false;
    }
    // Phase 23: on the leash a pack already walking at this prey keeps its walk; the clicks go to food instead.
    if (leash && prey->id == target && std::none_of(fighters.begin(), fighters.end(), [&](const AntView* a) {
        return std::find(pack.begin(), pack.end(), a->id) != pack.end() && (a->idle() || can_prequeue(*a, *prey));
    })) return false;
    // Phase 26.4/26.5: in 1v1 duels (leash == false), throttle redundant GroupAttack re-clicks while every pack member
    // is actively Walking toward the same prey (bounded by 32t even when shift == 0 so stalled chases recover).
    if (params.smart_clicks && !leash && prey->id == target && pursue_tile.x >= 0) {
        int32_t nearest_pack = 1000;
        bool all_chasing = true;
        for (const AntView* a : fighters) {
            if (std::find(pack.begin(), pack.end(), a->id) == pack.end()) continue;
            nearest_pack = std::min(nearest_pack, a->tile.chebyshev_dist(prey->tile));
            if (a->state != sim::UnitState::Walking || can_prequeue(*a, *prey)) {
                all_chasing = false;
                break;
            }
            const auto it = members.find(a->id);
            if (it == members.end() || it->second.memory.chase_target != prey->id) {
                all_chasing = false;
                break;
            }
        }
        const int32_t shift = prey->tile.chebyshev_dist(pursue_tile);
        const bool moved_enough = nearest_pack <= 3 ? (shift >= 1) : (shift >= 2);
        if (all_chasing && ((shift == 0 && v.tick() < pursue_tick + 32u) || (!moved_enough && v.tick() < pursue_tick + 24u)))
            return false;
    }
    Orders follow;
    follow.attack(pack, prey->tile, Priority::Urgent, true);
    if (!issue(v, out, follow.intents().front())) return false;
    target = prey->id;
    pursue_tile = prey->tile;
    pursue_tick = v.tick();
    return true;
}

bool CommanderBot::State::combat(const BotView& v, Orders& out) {
    std::vector<uint32_t> pack;
    std::vector<const AntView*> fighters;
    const bool brawl = v.game_mode() == sim::GameMode::Kills187;
    for (const auto& a : v.mine()) {
        if (members[a.id].role != Role::Assault) continue;
        if (members[a.id].recovering) continue;
        if (params.peel_defense && v.tick() < members[a.id].memory.retreat_until) continue;
        if (members[a.id].action == Action::Heal || a.holding || a.carried_points) {
            continue;
        }
        // Phase 23: a Combat Ant with no enemy on its leash is on food, not in the squad.
        if (squad_free(v, a)) continue;
        fighters.push_back(&a);
        pack.push_back(a.id);
    }
    if (pack.empty()) {
        phase = SquadPhase::Assemble;
        return false;
    }
    // A fighter walking to its knockback tile keeps that walk.
    if (aim.ant && v.tick() < aim.until) {
        fighters.erase(std::remove_if(fighters.begin(), fighters.end(), [&](const AntView* a) { return a->id == aim.ant; }), fighters.end());
        pack.erase(std::remove(pack.begin(), pack.end(), aim.ant), pack.end());
        if (pack.empty()) return false;
    }
    const auto& home = v.map()->hill(v.seat());
    const Tile lead = fighters.front()->tile;
    if (!brawl && plan.goal == ColonyGoal::Defend && pack.size() == 1 && phase != SquadPhase::Withdraw) {
        const AntView& lone = *fighters.front();
        for (const AntView* hostile : enemies(v)) {
            const auto& e = *hostile;
            if (params.smart_clicks && !threat_ok(v, e, kSkipHats | kSkipMound)) continue;
            const bool expanded_home = params.peel_defense && home.present &&
                e.tile.chebyshev_dist(home.entrance) <= 10 &&
                (e.hp <= 4 || power(lone) + ally_strength(v, e.tile, 3) >= enemy_strength(v, e.tile, 3));
            if (!expanded_home && (e.tile.chebyshev_dist(home.raid) > 8 ||
                (e.type != Type::Thief && lead.chebyshev_dist(e.tile) > 3))) continue;
            if (e.state == sim::UnitState::Knockback && (!params.peel_defense || lead.chebyshev_dist(e.tile) < 3)) continue;
            if (fire_tile_blocked(v, lone, e.tile)) continue;
            if (v.tick() < home_invasion_until && lead.chebyshev_dist(e.tile) > 1 && chasing_other(v, lone, e.id)) continue;
            if (target == e.id && !lone.idle() && lead.chebyshev_dist(e.tile) > 1) return false;
            Orders strike;
            strike.attack(pack, e.tile, Priority::Urgent, true);
            if (issue(v, out, strike.intents().front())) {
                target = e.id;
                pursue_tile = e.tile;
                pursue_tick = v.tick();
                return true;
            }
        }
    }
    // Phase 23 (combat_harvest): the squad is only the Combat Ants an enemy came near. They strike it where they stand
    // (no rally walk, no walk home); a lone one is left to the hunt and the engine's reflex, and goes back to food after.
    if (!brawl && leash_on(v) && fighters.front()->type == Type::Combat && v.tick() >= defend_until) {
        if (pack.size() < 2) {
            phase = SquadPhase::Assemble;
            return false;
        }
        phase = SquadPhase::Engage;
        return pursue(v, out, fighters);
    }
    const bool duel = brawl && fighters.size() == 1;
    if (pack.size() < 2 && !duel) phase = SquadPhase::Withdraw;
    if (v.tick() < march_again && (phase != SquadPhase::Move ||
        !enemy_near(v, lead, 4))) return false;
    const auto move = [&](Tile t) {
        Orders order;
        order.move(pack, t);
        if (!issue(v, out, order.intents().front())) return false;
        march_again = v.tick() + 60;
        return true;
    };
    if (phase == SquadPhase::Withdraw) {
        if (home.present && lead.chebyshev_dist(queue_of(v)) > 4 && !move(queue_of(v))) return false;
        phase = SquadPhase::Assemble;
        target = 0;
        return !out.intents().empty();
    }

    const FightPlanTask::Params fight;
    if (!brawl && fighters.front()->type != Type::Combat && !v.piles().empty() && !any_enemy(v, [&](const AntView& e) {
        return e.tile.chebyshev_dist(lead) <= recruit_reach(tactics.plan) || (escort.x >= 0 && escort.chebyshev_dist(e.tile) <= 5);
    })) return false;
    if (!brawl && fighters.front()->type == Type::Combat && phase == SquadPhase::Engage) {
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
    const auto center = centroid(fighters);
    int best = 100000;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (v.powerup_at(e.tile) || v.grid().get_cell(e.tile).base_owner_team != 255 || ant_submerged(v, e)) continue;
        if (v.has_grid() && v.grid().in_bounds(e.tile) && v.grid().has_fire_at(e.tile) &&
            std::all_of(fighters.begin(), fighters.end(), [](const AntView* f) { return f->type != Type::Fire; })) continue;
        if (plan.goal == ColonyGoal::Defend && e.tile.chebyshev_dist(home.entrance) > recruit_reach(tactics.plan)) continue;
        const Tile anchor = plan.goal == ColonyGoal::Defend ? home.entrance : lead;
        if (attacking_squad(e.id, fighters)) {
            victim = &e;
            break;
        }
        int cost = brawl ? 10 * center.chebyshev_dist(e.tile) + 30 * e.hp : anchor.chebyshev_dist(e.tile);
        if (!brawl && team_on(v) && ally_strength(v, e.tile, 1) > 0) cost -= 3;   // Phase 20: the ally's victim first
        if (!brawl && e.id == target && cost <= fight.contact) {
            victim = &e;
            best = -1;
            continue;
        }
        if (cost < best) {
            victim = &e;
            best = cost;
        }
    }
    if (!victim) {
        phase = SquadPhase::Withdraw;
        return false;
    }
    // Phase 20: never dive one against two while an allied fighter is near; fight beside it.
    if (!brawl && team_on(v) && team_focus(v, out, fighters, *victim)) return true;
    const int32_t distance = lead.chebyshev_dist(victim->tile);
    if (brawl && distance > fight.contact && victim->state == sim::UnitState::Walking) {
        const Tile approach{center.x + (victim->tile.x - center.x) / 2, center.y + (victim->tile.y - center.y) / 2};
        if (approach != center && move(approach)) return true;
    }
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
    if (!brawl && fighters.front()->type != Type::Combat && !attacking_squad(victim->id, fighters)) {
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
    for (const auto* a : fighters) {
        if (!a->takes_orders() || fire_tile_blocked(v, *a, victim->tile)) continue;
        if (!brawl && !approach_safe(v, *a, *victim)) continue;
        pack.push_back(a->id);
    }
    if (pack.empty() || (pack.size() == 1 && !duel)) return false;
    if (!brawl && base_backoff_active(v, victim->team, victim->tile, pack.size())) return false;
    Orders strike;
    strike.attack(pack, victim->tile);
    if (!issue(v, out, strike.intents().front())) return false;
    phase = SquadPhase::Engage;
    target = victim->id;
    pursue_tile = victim->tile;
    pursue_tick = v.tick();
    return true;
}

}  // namespace ants::ai
