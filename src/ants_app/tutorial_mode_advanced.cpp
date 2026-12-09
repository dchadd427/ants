// Advanced Tech Track (7 authentic 1998 pro drills) for Interactive Tutorial Mode.
// Split cleanly from tutorial_mode.cpp so every source file stays compact and well below size limits:
//   Adv 1: Walk OVER Power-Ups (3-PU mud causeway chain clicks)
//   Adv 2: STAND ON a Power-Up Permanently ("Can't go there!" lock)
//   Adv 3: Guiding Ants to Eat Faster (Side-by-Side Race vs Autopilot Blue to 250 pts)
//   Adv 4: Lunchbox Duplication (4 surrounding Workers simultaneous harvest)
//   Adv 5: Islands Bomb-Jump Food Round-Trip & 20% Duds (outbound + food + return + deposit)
//   Adv 6: Advanced Combat — 2v1 Regular Worker Ping-Pong KO (10 HP) & Thief 23-Tile Mud-Humping Chase
//   Adv 7: Firing In an Enemy's Base (8-tile gate ring around Red Anthill incl. sneaky SW diagonal)

#include "ants_app/tutorial_mode.hpp"

#include "ants_app/tutorial_map_layout.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace ants::app {

namespace tmap = ants::tutorial_map;

namespace {

inline sim::TileCoord to_coord(tmap::TilePos p) noexcept {
    return sim::TileCoord{p.x, p.y};
}

inline int32_t chebyshev(int32_t ax, int32_t ay, tmap::TilePos b) noexcept {
    const int32_t dx = (ax >= b.x) ? (ax - b.x) : (b.x - ax);
    const int32_t dy = (ay >= b.y) ? (ay - b.y) : (b.y - ay);
    return std::max(dx, dy);
}

const sim::AntSnapshot* find_ant(const sim::WorldState& world, uint32_t id) noexcept {
    if (id == 0u) return nullptr;
    for (const auto& a : world.ants) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

bool ant_alive(const sim::AntSnapshot* a) noexcept {
    return a != nullptr && a->hp > 0u && !a->is_drowning && a->action != sim::AntUnit::kActionDeath;
}

}  // namespace

// ============================================================================
// Advanced Track Step Resets & Initial Setups
// ============================================================================

void TutorialDirector::setup_adv_current_step(sim::SimulationEngine& sim) {
    switch (lesson_) {
        case TutorialLessonId::AdvWalkOverPowerUp:
            setup_adv_1_walk_over(sim);
            break;
        case TutorialLessonId::AdvStandOnPowerUp:
            setup_adv_2_stand_on(sim);
            break;
        case TutorialLessonId::AdvGuideEating:
            setup_adv_3_guide_eating(sim);
            break;
        case TutorialLessonId::AdvLunchboxDup:
            setup_adv_4_lunchbox_dup(sim);
            break;
        case TutorialLessonId::AdvBombJumpFood: {
            saw_bomb_detonated_ = false;
            saw_bomb_defused_ = false;
            if (step_ == 0u) {
                sim.clear_cell_interactive_silent(to_coord(tmap::kAdv5OutBombTile));
                sim.clear_cell_interactive_silent(to_coord(tmap::kAdv5ReturnBombTile));
                adv5_bomb_planted_ = false;
                if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Bomber, to_coord(tmap::kAdv5BomberSpawn))) {
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kAdv5BomberSpawn), false);
                }
                sim.set_unit_holding_for_scenario(hero_ant_id_, 0);
                pending_select_ant_id_ = hero_ant_id_;
            } else if (step_ == 1u) {
                const auto* h = find_ant(sim.get_world_state(), hero_ant_id_);
                if (!ant_alive(h) || !tmap::kAdv5IslandRect.contains(tmap::TilePos{h->tile_x, h->tile_y})) {
                    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Bomber, to_coord(tmap::kAdv5IslandLandingTile))) {
                        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kAdv5IslandLandingTile), false);
                    }
                } else if (h->hp < 6u) {
                    sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
                }
                pending_select_ant_id_ = hero_ant_id_;
            } else if (step_ == 2u) {
                adv5_return_bomb_planted_ = sim.grid().has_bomb_at(to_coord(tmap::kAdv5ReturnBombTile));
                saw_lesson4_mid_punch_ = false;  // reused to pan camera once on mainland return
                const auto* h = find_ant(sim.get_world_state(), hero_ant_id_);
                if (!ant_alive(h)) {
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kAdv5IslandLandingTile), false);
                    sim.set_unit_holding_for_scenario(hero_ant_id_, tmap::kFoodPointsPerUnit);
                } else if (h->hp < 6u) {
                    sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
                }
                pending_select_ant_id_ = hero_ant_id_;
            }
            break;
        }
        case TutorialLessonId::AdvWorkerPingPong:
            setup_adv_6_ping_pong(sim);
            break;
        case TutorialLessonId::AdvMudHumping:
            setup_adv_7_mud_humping(sim);
            break;
        case TutorialLessonId::AdvFireEnemyBase:
            setup_adv_8_fire_base(sim);
            break;
        default:
            break;
    }
}

void TutorialDirector::setup_adv_1_walk_over(sim::SimulationEngine& sim) {
    for (size_t i = 0; i < tmap::kLesson3bCausewayTiles.size(); ++i) {
        const auto p = tmap::kLesson3bCausewayTiles[i];
        sim.clear_cell_interactive_silent(to_coord(p));
        sim.grid_mut().place_powerup(p.x, p.y, tmap::kLesson3bCausewayPuTypes[i]);
    }
    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Combat, to_coord(tmap::kLesson3bApproachSpawn))) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Combat, to_coord(tmap::kLesson3bApproachSpawn), false);
    }
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_adv_2_stand_on(sim::SimulationEngine& sim) {
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson3cPowerupTile));
    sim.grid_mut().place_powerup(tmap::kLesson3cPowerupTile.x, tmap::kLesson3cPowerupTile.y, tmap::kPuTypeThief);
    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Combat, to_coord(tmap::kLesson3cApproachSpawn))) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Combat, to_coord(tmap::kLesson3cApproachSpawn), false);
    }
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_adv_3_guide_eating(sim::SimulationEngine& sim) {
    for (uint32_t id : squad_ant_ids_) sim.remove_unit_silent(id);
    squad_ant_ids_.clear();
    for (uint32_t id : adv3_blue_ids_) sim.remove_unit_silent(id);
    adv3_blue_ids_.clear();
    if (partner_ant_id_ != 0u) {
        sim.remove_unit_silent(partner_ant_id_);
        partner_ant_id_ = 0u;
    }
    sim.set_player_score(tmap::kPlayerTeam, 0);
    sim.set_player_score(tmap::kBlueTeam, 0);
    baseline_green_score_ = 0u;
    adv3_green_score_ = 0;
    adv3_blue_score_ = 0;
    adv3_warned_ring_ = false;
    adv3_warn_cooldown_ = 0.0f;
    adv3_race_started_ = false;
    adv3_blue_active_entrant_ = 0u;
    adv3_blue_slot_owner_ = {{0u, 0u, 0u}};
    adv3_blue_enter_cooldown_ = 0.0f;

    // 3 Green Workers (Top Hill {4,4} -> Pretzel {15,6}) vs 3 mirrored Blue Workers (Bottom Hill {4,13} -> Pretzel {15,15}).
    // Both start 0 vs 0 empty-handed; Blue stays idle while you read, then runs real doorstep guiding at a calm human-beatable cadence!
    for (const auto& sp : tmap::kAdv3GreenSpawns) {
        squad_ant_ids_.push_back(sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(sp), false));
    }
    for (const auto& sp : tmap::kAdv3BlueSpawns) {
        adv3_blue_ids_.push_back(sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Worker, to_coord(sp), false));
    }
    hero_ant_id_ = squad_ant_ids_.empty() ? 0u : squad_ant_ids_.front();
    pending_clear_selection_ = true;
}

void TutorialDirector::setup_adv_4_lunchbox_dup(sim::SimulationEngine& sim) {
    for (uint32_t id : squad_ant_ids_) sim.remove_unit_silent(id);
    squad_ant_ids_.clear();
    sim.drop_lunchbox_for_scenario(to_coord(tmap::kAdv4LunchboxTile), tmap::kAdv4LunchboxPoints);
    for (const auto& sp : tmap::kAdv4WorkerSpawns) {
        squad_ant_ids_.push_back(sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(sp), false));
    }
    hero_ant_id_ = squad_ant_ids_.empty() ? 0u : squad_ant_ids_.front();
    pending_clear_selection_ = true;
}

void TutorialDirector::setup_adv_5_bomb_jump(sim::SimulationEngine& sim) {
    sim.clear_cell_interactive_silent(to_coord(tmap::kAdv5OutBombTile));
    sim.clear_cell_interactive_silent(to_coord(tmap::kAdv5ReturnBombTile));
    baseline_green_score_ = static_cast<uint32_t>(std::max(0, sim.get_player_score(tmap::kPlayerTeam)));
    adv5_bomb_planted_ = false;
    adv5_return_bomb_planted_ = false;
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kAdv5BomberSpawn), false);
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_adv_6_ping_pong(sim::SimulationEngine& sim) {
    if (target_enemy_id_ != 0u) sim.remove_unit_silent(target_enemy_id_);
    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerASpawn))) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerASpawn), false);
    }
    if (partner_ant_id_ == 0u || !sim.reset_unit_for_scenario(partner_ant_id_, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerBSpawn))) {
        partner_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerBSpawn), false);
    }
    target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aRedSpawn), false);
    adv6_last_attacker_id_ = 0u;
    adv6_last_knock_dir_ = sim::movement::kDirectionCount;
    adv6_volley_hits_ = 0u;
    adv6_last_enemy_hp_ = 10u;
    adv6_last_attack_serial_a_ = 0u;
    adv6_last_attack_serial_b_ = 0u;
    saw_enemy_drowned_ = false;
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_adv_7_mud_humping(sim::SimulationEngine& sim) {
    // Standalone Thief 23-Tile 2-Wide East-Bound Mud Humping Chase!
    // Thief (100 ms idle frame-0 -> +37% faster mud-hump, zero auto-engage) vs smooth single-move Red Worker.
    if (partner_ant_id_ != 0u) {
        sim.remove_unit_silent(partner_ant_id_);
        partner_ant_id_ = 0u;
    }
    if (target_enemy_id_ != 0u) sim.remove_unit_silent(target_enemy_id_);
    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Thief, to_coord(tmap::kAdv6bChaserSpawn))) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Thief, to_coord(tmap::kAdv6bChaserSpawn), false);
    }
    target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kAdv6bRedFleeSpawn), false);
    adv6_last_enemy_hp_ = 10u;
    adv6_mud_order_issued_ = false;
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_adv_8_fire_base(sim::SimulationEngine& sim) {
    for (const auto& p : tmap::kAdv7AllRingFireTiles) {
        sim.clear_cell_interactive_silent(to_coord(p));
    }
    for (const auto& p : tmap::kAdv7PreLitFireTiles) {
        sim.grid_mut().place_firewall(static_cast<uint32_t>(p.x), static_cast<uint32_t>(p.y), tmap::kPlayerTeam);
    }
    adv7_lit_mask_ = 0u;
    for (size_t i = 0; i < tmap::kAdv7AllRingFireTiles.size(); ++i) {
        if (sim.grid().has_fire_at(to_coord(tmap::kAdv7AllRingFireTiles[i]))) {
            adv7_lit_mask_ = static_cast<uint8_t>(adv7_lit_mask_ | (1u << i));
        }
    }
    if (target_enemy_id_ != 0u) sim.remove_unit_silent(target_enemy_id_);
    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Fire, to_coord(tmap::kAdv7FireAntSpawn))) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Fire, to_coord(tmap::kAdv7FireAntSpawn), false);
    }
    target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kAdv7TrappedEnemySpawn), false);
    pending_select_ant_id_ = hero_ant_id_;
}

// ============================================================================
// Advanced Track Evaluators (Drills 1-6)
// ============================================================================

void TutorialDirector::tick_adv_1_walk_over(sim::SimulationEngine& sim, float dt_seconds) {
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    if (!ant_alive(hero)) {
        setup_current_step(sim, true, "Respawning Combat Ant for Walk-Over drill.");
        return;
    }

    for (size_t i = 0; i < tmap::kLesson3bCausewayTiles.size(); ++i) {
        if (hero->tile_x == tmap::kLesson3bCausewayTiles[i].x &&
            hero->tile_y == tmap::kLesson3bCausewayTiles[i].y) {
            bridge_chain_progress_ = std::max<uint8_t>(bridge_chain_progress_, static_cast<uint8_t>(i + 1u));
        }
    }

    bool all_intact = true;
    for (const auto& p : tmap::kLesson3bCausewayTiles) {
        if (!sim.grid().has_powerup_at(to_coord(p))) {
            all_intact = false;
            break;
        }
    }
    if (hero->type != sim::AntType::Combat || !all_intact) {
        softlock_delay_sec_ += dt_seconds;
        if (softlock_delay_sec_ >= 0.85f) {
            setup_current_step(sim, true, "You morphed! Click the NEXT tile BEFORE stopping on a power-up.");
        }
        return;
    }
    softlock_delay_sec_ = 0.0f;

    const bool on_far_side = tmap::kLesson3bLandingPeninsula.contains(tmap::TilePos{hero->tile_x, hero->tile_y}) ||
                             chebyshev(hero->tile_x, hero->tile_y, tmap::kLesson3bFarSideBeacon) <= tmap::kLesson3bBeaconRadius;
    if (on_far_side) {
        show_toast("Clean walk-over across all 3 power-ups!", TutorialToastTone::SuccessEmerald, 2.8f);
        complete_lesson(sim);
    }
}

void TutorialDirector::tick_adv_2_stand_on(sim::SimulationEngine& sim, float dt_seconds) {
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    if (!ant_alive(hero)) {
        setup_current_step(sim, true, "Respawning Combat Ant for Stand-On drill.");
        return;
    }

    const bool pu_intact = sim.grid().has_powerup_at(to_coord(tmap::kLesson3cPowerupTile));
    if (hero->type != sim::AntType::Combat || !pu_intact) {
        softlock_delay_sec_ += dt_seconds;
        if (softlock_delay_sec_ >= 0.85f) {
            setup_current_step(sim, true, "Oops! Click the Red Island while still walking onto the power-up!");
        }
        return;
    }
    softlock_delay_sec_ = 0.0f;

    const bool on_pu = (hero->tile_x == tmap::kLesson3cPowerupTile.x &&
                        hero->tile_y == tmap::kLesson3cPowerupTile.y);
    if (!on_pu) {
        if (saw_cant_go_on_hero_) {
            saw_cant_go_on_hero_ = false;
            show_toast("Walk onto the PU first, then click the Red Island mid-step!", TutorialToastTone::InfoGold, 2.4f);
        }
        return;
    }
    if (hero->action == sim::AntUnit::kActionCantGo) {
        saw_cant_go_on_hero_ = true;
    }
    const bool hero_idle = (hero->state == sim::UnitState::Idle || hero->state == sim::UnitState::GuardIdle);
    const bool stopped_on_pu = saw_cant_go_on_hero_ ||
                               (hero_idle && hero->action == sim::AntUnit::kActionIdle && step_elapsed_sec_ > 0.6f);
    if (stopped_on_pu) {
        emit_sfx(TutorialSfx::CantGoLock);
        show_toast("Can't go there! Power-Up permanently locked!", TutorialToastTone::SuccessEmerald, 3.0f);
        complete_lesson(sim);
    }
}

void TutorialDirector::tick_adv_3_guide_eating(sim::SimulationEngine& sim, float dt_seconds) {
    if (adv3_warn_cooldown_ > 0.0f) {
        adv3_warn_cooldown_ = std::max(0.0f, adv3_warn_cooldown_ - dt_seconds);
    }

    const auto& world = sim.get_world_state();
    size_t green_alive = 0u;
    size_t blue_alive = 0u;
    bool green_active = false;
    bool hit_waiting_ring = false;

    for (size_t i = 0; i < squad_ant_ids_.size(); ++i) {
        const uint32_t id = squad_ant_ids_[i];
        const auto* a = find_ant(world, id);
        if (!ant_alive(a)) continue;
        ++green_alive;
        if (a->action == sim::AntUnit::kActionWalk || a->is_holding || sim.has_pending_path(id) ||
            (i < tmap::kAdv3GreenSpawns.size() &&
             (a->tile_x != tmap::kAdv3GreenSpawns[i].x || a->tile_y != tmap::kAdv3GreenSpawns[i].y))) {
            green_active = true;
        }
        const auto& unit = sim.get_unit(id);
        if (a->is_holding && (unit.home_state == 1u || unit.home_state == 2u)) {
            hit_waiting_ring = true;
        }
    }
    for (uint32_t bid : adv3_blue_ids_) {
        if (ant_alive(find_ant(world, bid))) ++blue_alive;
    }

    if (green_alive < tmap::kAdv3GreenSpawns.size() || blue_alive < tmap::kAdv3BlueSpawns.size()) {
        setup_current_step(sim, true, "Respawning Green & Blue race teams for the Fast-Eating Race.");
        return;
    }

    if (!adv3_race_started_ && green_active) {
        adv3_race_started_ = true;
        adv3_blue_active_entrant_ = 0u;
        adv3_blue_slot_owner_ = {{0u, 0u, 0u}};
        adv3_blue_enter_cooldown_ = 0.0f;
        for (uint32_t bid : adv3_blue_ids_) {
            sim.issue_scenario_move(bid, to_coord(tmap::kAdv3BlueFoodAnchor));
        }
        show_toast("Race on! Watch Blue guide at its doorstep — stage your 3 ants & beat Blue to 300!",
                   TutorialToastTone::InfoGold, 3.0f);
    }

    // Blue's doorstep-guiding controller: demonstrates authentic doorstep staging at a calm, human-beatable cadence
    // so unguided autopilot Green (which loops into the slow waiting ring) always loses while active guiding wins!
    if (adv3_race_started_) {
        const sim::TileCoord blue_ent = to_coord(tmap::kBlueHillEntrance);
        const sim::TileCoord blue_ramp{blue_ent.x, blue_ent.y - 1};
        const sim::TileCoord blue_food = to_coord(tmap::kAdv3BlueFoodAnchor);
        const bool blue_clear = (sim.get_active_depositing_ant(tmap::kBlueTeam) == 0u) &&
                                !sim.has_living_ant_at(blue_ent) &&
                                !sim.has_living_ant_at(blue_ramp);

        if (adv3_blue_active_entrant_ != 0u) {
            const auto& u = sim.get_unit(adv3_blue_active_entrant_);
            if ((!u.is_holding() && blue_clear) || u.home_state == 1u || u.home_state == 2u) {
                if (!u.is_holding()) {
                    adv3_blue_enter_cooldown_ = tmap::kAdv3BlueGuideCadenceSec;
                }
                adv3_blue_active_entrant_ = 0u;
            }
        }
        for (uint32_t& owner : adv3_blue_slot_owner_) {
            if (owner != 0u && (!sim.get_unit(owner).is_holding() || owner == adv3_blue_active_entrant_)) {
                owner = 0u;
            }
        }

        // Send any idle empty Blue Worker right back to Blue's Pretzel.
        for (uint32_t bid : adv3_blue_ids_) {
            const auto* b = find_ant(world, bid);
            if (!ant_alive(b) || b->is_holding) continue;
            if (b->state == sim::UnitState::Idle && b->action == sim::AntUnit::kActionIdle && !sim.has_pending_path(bid)) {
                sim.issue_scenario_move(bid, blue_food);
            }
        }

        // Admit the closest holding Blue Worker into Blue Hill after the relaxed cadence pause.
        if (adv3_blue_active_entrant_ == 0u && blue_clear) {
            if (adv3_blue_enter_cooldown_ > 0.0f) {
                adv3_blue_enter_cooldown_ = std::max(0.0f, adv3_blue_enter_cooldown_ - dt_seconds);
            }
            if (adv3_blue_enter_cooldown_ <= 0.0f) {
                uint32_t best = 0u;
                int32_t best_dist = 9999;
                for (uint32_t bid : adv3_blue_ids_) {
                    const auto& u = sim.get_unit(bid);
                    if (!u.is_holding() || u.home_state == 2u) continue;
                    const int32_t d = u.pos.chebyshev_dist(blue_ent);
                    if (d < best_dist) {
                        best_dist = d;
                        best = bid;
                    }
                }
                if (best != 0u) {
                    adv3_blue_active_entrant_ = best;
                    for (uint32_t& owner : adv3_blue_slot_owner_) {
                        if (owner == best) owner = 0u;
                    }
                    sim.issue_scenario_move(best, blue_ent);
                }
            }
        }

        // Stage all other loaded Blue Workers on Blue's doorstep slots (never hitting the slow waiting ring!).
        for (uint32_t bid : adv3_blue_ids_) {
            if (bid == adv3_blue_active_entrant_) continue;
            const auto& u = sim.get_unit(bid);
            if (!u.is_holding()) continue;
            size_t slot_idx = adv3_blue_slot_owner_.size();
            for (size_t s = 0; s < adv3_blue_slot_owner_.size(); ++s) {
                if (adv3_blue_slot_owner_[s] == bid) {
                    slot_idx = s;
                    break;
                }
            }
            if (slot_idx >= adv3_blue_slot_owner_.size()) {
                for (size_t s = 0; s < adv3_blue_slot_owner_.size(); ++s) {
                    if (adv3_blue_slot_owner_[s] == 0u) {
                        adv3_blue_slot_owner_[s] = bid;
                        sim.issue_scenario_move(bid, to_coord(tmap::kAdv3BlueDoorstepTiles[s]));
                        slot_idx = s;
                        break;
                    }
                }
            } else if (u.home_state == 1u || u.home_state == 2u) {
                sim.issue_scenario_move(bid, to_coord(tmap::kAdv3BlueDoorstepTiles[slot_idx]));
            }
        }
    }

    if (hit_waiting_ring && adv3_warn_cooldown_ <= 0.0f) {
        adv3_warned_ring_ = true;
        adv3_warn_cooldown_ = 4.0f;
        show_toast("Sent to slow waiting ring! Stage loaded ants at (4,3)/(6,3) and click Green Hill only when clear!",
                   TutorialToastTone::WarnCrimson, 3.2f);
        emit_sfx(TutorialSfx::ToastWarn);
    }

    adv3_green_score_ = std::max(0, sim.get_player_score(tmap::kPlayerTeam));
    adv3_blue_score_ = std::max(0, sim.get_player_score(tmap::kBlueTeam));

    // Tie goes to Blue: unguided autopilot loses & cleanly restarts the race!
    if (adv3_blue_score_ >= tmap::kAdv3RaceTargetScore) {
        setup_current_step(sim, true,
                           "Blue out-guided you! Stage loaded ants at your doorstep and click them in as Green Hill clears — race restarted!");
        return;
    }
    if (adv3_green_score_ >= tmap::kAdv3RaceTargetScore) {
        show_toast("You out-guided Blue (" + std::to_string(adv3_green_score_) + " vs " +
                   std::to_string(adv3_blue_score_) + ")! Doorstep guiding mastered!",
                   TutorialToastTone::SuccessEmerald, 3.4f);
        complete_lesson(sim);
    }
}

void TutorialDirector::tick_adv_4_lunchbox_dup(sim::SimulationEngine& sim, float dt_seconds) {
    const auto& world = sim.get_world_state();
    int32_t holding_count = 0;
    int32_t harvesting_count = 0;
    size_t alive = 0u;
    for (uint32_t id : squad_ant_ids_) {
        const auto* a = find_ant(world, id);
        if (!ant_alive(a)) continue;
        ++alive;
        if (a->is_holding) ++holding_count;
        if (a->action == sim::AntUnit::kActionHarvest) ++harvesting_count;
    }

    if (alive < tmap::kAdv4WorkerSpawns.size()) {
        setup_current_step(sim, true, "Respawning your 4 Workers for Lunchbox Duplication.");
        return;
    }

    // Wait briefly while sibling ants finish their 320-460 ms bite clip so we celebrate all 2-4 duplicates!
    if (holding_count >= tmap::kAdv4MinDuplicates && harvesting_count == 0) {
        show_toast("Duplicated 1 lunchbox into " + std::to_string(holding_count) + "x50 pts!",
                   TutorialToastTone::SuccessEmerald, 3.2f);
        complete_lesson(sim);
        return;
    }

    const bool lunchbox_exists = sim.grid().has_lunchbox_at(to_coord(tmap::kAdv4LunchboxTile));
    if (!lunchbox_exists && harvesting_count == 0 && holding_count < tmap::kAdv4MinDuplicates) {
        softlock_delay_sec_ += dt_seconds;
        if (softlock_delay_sec_ >= 0.6f) {
            setup_current_step(sim, true, "Only 1 ant reached it! Line your Workers up next to the lunchbox first, then drag-box & click together!");
        }
    } else {
        softlock_delay_sec_ = 0.0f;
    }
}

void TutorialDirector::tick_adv_5_bomb_jump(sim::SimulationEngine& sim, float dt_seconds) {
    (void)dt_seconds;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);

    if (step_ == 0u) {
        // 5a: Plant bomb at (9,36), stand on East shore (10,36), Shift-Drag self-bomb +4 East onto Food Island (13,36)!
        if (!ant_alive(hero)) {
            setup_current_step(sim, true, "Splash! Stand at the East shore (10,36) & Shift-Drag onto (9,36) to fly East!");
            return;
        }
        if (tmap::kAdv5IslandRect.contains(tmap::TilePos{hero->tile_x, hero->tile_y})) {
            advance_step(sim, "Landed on Food Island! Grab the Pretzel (watch the brief ~1s Can't-Go pause).");
            return;
        }
        const bool out_bomb_present = sim.grid().has_bomb_at(to_coord(tmap::kAdv5OutBombTile));
        if (out_bomb_present) adv5_bomb_planted_ = true;

        // 20% Dud detection & wrong-side recovery (never misfire while mid-flight kActionBlast / frozen)
        const bool dud_burn = (hero->burn_elapsed_ms >= 0 || hero->state == sim::UnitState::Burn);
        const bool settled_still_west = (adv5_bomb_planted_ && !out_bomb_present && saw_bomb_detonated_ &&
                                         hero->tile_x <= 10 && !hero->frozen &&
                                         hero->state == sim::UnitState::Idle &&
                                         hero->action == sim::AntUnit::kActionIdle);
        if (dud_burn && hero->hp <= 4u) {
            sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
        }
        if (dud_burn && (adv5_bomb_planted_ || saw_bomb_detonated_ || toast_timer_sec_ <= 0.5f)) {
            adv5_bomb_planted_ = false;
            saw_bomb_detonated_ = false;
            if (hero->hp <= 4u) sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
            show_toast("20% Bomb Dud! Happens in 1998 Ants - plant another bomb and jump again!",
                       TutorialToastTone::InfoGold, 3.4f);
            return;
        }
        if (settled_still_west) {
            adv5_bomb_planted_ = false;
            saw_bomb_detonated_ = false;
            if (hero->hp <= 4u) sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
            show_toast("Wrong side! Stand on East shore (10,36) facing West, then Shift-Drag onto (9,36)!",
                       TutorialToastTone::WarnCrimson, 3.4f);
            emit_sfx(TutorialSfx::ToastWarn);
            return;
        }
        if (adv5_bomb_planted_ && !out_bomb_present && saw_bomb_defused_) {
            adv5_bomb_planted_ = false;
            saw_bomb_defused_ = false;
            show_toast("Defused! Hold Shift + Drag a box around your Bomber first so it self-bombs instead of defusing.",
                       TutorialToastTone::WarnCrimson, 3.2f);
            emit_sfx(TutorialSfx::ToastWarn);
        }
        return;
    }

    if (step_ == 1u) {
        // 5b: Grab food from the island Pretzel!
        if (!ant_alive(hero)) {
            setup_current_step(sim, true, "Bomber respawned on Food Island - click the Pretzel to grab food.");
            return;
        }
        if (hero->is_holding) {
            advance_step(sim, "Food grabbed! Plant return bomb at (14,36), stand at (13,36), & Shift-Drag back!");
        }
        return;
    }

    // 5c: Plant return bomb at (14,36), Shift-Drag self-bomb -4 West back across water STILL holding food, & deposit!
    const uint32_t cur_score = static_cast<uint32_t>(std::max(0, sim.get_player_score(tmap::kPlayerTeam)));
    if (cur_score < baseline_green_score_) {
        baseline_green_score_ = cur_score;
    }
    if (cur_score >= baseline_green_score_ + static_cast<uint32_t>(tmap::kFoodPointsPerUnit)) {
        show_toast("Islands bomb-jump food round-trip banked (+50 & full heal)!", TutorialToastTone::SuccessEmerald, 3.2f);
        complete_lesson(sim);
        return;
    }

    if (!ant_alive(hero)) {
        setup_current_step(sim, true, "Splash! Stand on West shore (13,36) & Shift-Drag East onto (14,36) to fly West!");
        return;
    }

    const bool ret_bomb_present = sim.grid().has_bomb_at(to_coord(tmap::kAdv5ReturnBombTile));
    if (ret_bomb_present) adv5_return_bomb_planted_ = true;

    const bool on_island = tmap::kAdv5IslandRect.contains(tmap::TilePos{hero->tile_x, hero->tile_y});
    if (on_island) {
        const bool dud_burn = (hero->burn_elapsed_ms >= 0 || hero->state == sim::UnitState::Burn);
        const bool settled_still_island = (adv5_return_bomb_planted_ && !ret_bomb_present && saw_bomb_detonated_ &&
                                           !hero->frozen && hero->state == sim::UnitState::Idle &&
                                           hero->action == sim::AntUnit::kActionIdle);
        if (dud_burn && hero->hp <= 4u) {
            sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
        }
        if (dud_burn && (adv5_return_bomb_planted_ || saw_bomb_detonated_ || toast_timer_sec_ <= 0.5f)) {
            adv5_return_bomb_planted_ = false;
            saw_bomb_detonated_ = false;
            if (hero->hp <= 4u) sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
            show_toast("20% Bomb Dud (food still safe!) - plant another bomb at (14,36) and jump again!",
                       TutorialToastTone::InfoGold, 3.4f);
            return;
        }
        if (settled_still_island) {
            adv5_return_bomb_planted_ = false;
            saw_bomb_detonated_ = false;
            if (hero->hp <= 4u) sim.set_unit_hp_for_scenario(hero_ant_id_, 8);
            show_toast("Wrong side! Stand on West shore (13,36) facing East, then Shift-Drag onto (14,36)!",
                       TutorialToastTone::WarnCrimson, 3.4f);
            emit_sfx(TutorialSfx::ToastWarn);
            return;
        }
        if (adv5_return_bomb_planted_ && !ret_bomb_present && saw_bomb_defused_) {
            adv5_return_bomb_planted_ = false;
            saw_bomb_defused_ = false;
            show_toast("Defused! Hold Shift + Drag a box around your Bomber first, then click (14,36).",
                       TutorialToastTone::WarnCrimson, 3.2f);
            emit_sfx(TutorialSfx::ToastWarn);
        }
    } else if (hero->tile_x <= 10 && hero->is_holding && !saw_lesson4_mid_punch_) {
        saw_lesson4_mid_punch_ = true;
        emit_sfx(TutorialSfx::StepComplete);
        show_toast("Back on mainland with food! Walk into your Green Anthill to bank +50!",
                   TutorialToastTone::SuccessEmerald, 3.2f);
    }
}

void TutorialDirector::tick_adv_6_ping_pong(sim::SimulationEngine& sim, float dt_seconds) {
    (void)dt_seconds;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    const auto* partner = find_ant(world, partner_ant_id_);

    const uint32_t next_id = sim.next_ant_id();
    if (hero_ant_id_ == 0u || hero_ant_id_ >= next_id ||
        partner_ant_id_ == 0u || partner_ant_id_ >= next_id ||
        target_enemy_id_ == 0u || target_enemy_id_ >= next_id) {
        setup_current_step(sim, true, "Respawning your two regular Workers for Ping-Pong volley.");
        return;
    }

    const sim::AntUnit& hero_u = sim.get_unit(hero_ant_id_);
    const sim::AntUnit& partner_u = sim.get_unit(partner_ant_id_);
    const sim::AntUnit& enemy_u = sim.get_unit(target_enemy_id_);

    if (!ant_alive(hero) || !ant_alive(partner) || hero_u.removed || partner_u.removed) {
        setup_current_step(sim, true, "Respawning your two regular Workers for Ping-Pong volley.");
        return;
    }

    // Worker class guard: both attackers must stay un-morphed regular Workers (1 HP, 1-tile knockback).
    if (sim.ant_type(hero_u) != sim::AntType::Worker || sim.ant_type(partner_u) != sim::AntType::Worker ||
        hero_u.type != sim::AntType::Worker || partner_u.type != sim::AntType::Worker) {
        setup_current_step(sim, true, "Keep both ants as regular Workers! Power-Ups aren't allowed in Ping-Pong.");
        return;
    }

    // Drowning / non-combat death guard (both mid-clip and post-removal).
    if ((!enemy_u.removed && (enemy_u.loco_action == sim::AntUnit::kActionDrown ||
                              enemy_u.state == sim::UnitState::Drowning)) ||
        enemy_u.death_status == sim::DeathStatus::Drowned) {
        setup_current_step(sim, true, "No drowning cheese! KO Red from 10 HP to 0 HP on dry land with alternating Worker hits!");
        return;
    }

    // Full arena bounds guard for Workers (while Red still has HP) and for Red until removal.
    if (!enemy_u.removed) {
        if (enemy_u.hp > 0u &&
            (!tmap::kAdv6aArenaRect.contains(tmap::TilePos{hero_u.pos.x, hero_u.pos.y}) ||
             !tmap::kAdv6aArenaRect.contains(tmap::TilePos{partner_u.pos.x, partner_u.pos.y}))) {
            setup_current_step(sim, true, "Stay inside the Ping-Pong arena! Keep Worker A and Worker B facing Red.");
            return;
        }
        if (enemy_u.hp > adv6_last_enemy_hp_) {
            setup_current_step(sim, true, "Red escaped and healed! Tip: click the waiting Worker right as Red lands on hit 9 to finish the KO!");
            return;
        }
        if (!tmap::kAdv6aArenaRect.contains(tmap::TilePos{enemy_u.pos.x, enemy_u.pos.y})) {
            if (enemy_u.hp <= 1u && enemy_u.pos.y < tmap::kAdv6aArenaRect.y0) {
                setup_current_step(sim, true, "1-HP Red escaped the arena! Tip: click the waiting Worker right as Red lands on hit 9 to finish the KO!");
            } else {
                setup_current_step(sim, true, "Red left the Ping-Pong arena! Keep bouncing Red back and forth between Worker A and Worker B.");
            }
            return;
        }
    }

    // Evaluate every HP drop — including Hit #10 (1 -> 0 HP) BEFORE waiting on the death clip!
    if (enemy_u.hp < adv6_last_enemy_hp_) {
        const uint32_t dmg = static_cast<uint32_t>(adv6_last_enemy_hp_) - static_cast<uint32_t>(enemy_u.hp);
        if (dmg != 1u) {
            setup_current_step(sim, true, "Only 1-HP regular Worker hits count! Alternate Worker A and Worker B cleanly.");
            return;
        }

        const bool a_pending = (hero_u.pending_victim == target_enemy_id_);
        const bool b_pending = (partner_u.pending_victim == target_enemy_id_);
        uint32_t attacker_id = 0u;
        uint8_t knock_dir = sim::movement::kDirectionCount;
        uint32_t attack_serial = 0u;

        if (a_pending && !b_pending) {
            attacker_id = hero_ant_id_;
            knock_dir = hero_u.pending_dir;
            attack_serial = hero_u.loco.serial;
        } else if (b_pending && !a_pending) {
            attacker_id = partner_ant_id_;
            knock_dir = partner_u.pending_dir;
            attack_serial = partner_u.loco.serial;
        } else if (!a_pending && !b_pending) {
            // Frame-hitch fallback if deliver_pending_hit already cleared pending_victim within a stalled frame.
            const bool a_swing = (hero_u.loco_action == sim::AntUnit::kActionAttack &&
                                  hero_u.loco.serial != adv6_last_attack_serial_a_ &&
                                  hero_u.pending_dir < sim::movement::kDirectionCount &&
                                  hero_u.pos.chebyshev_dist(hero_u.pending_tile) <= 1);
            const bool b_swing = (partner_u.loco_action == sim::AntUnit::kActionAttack &&
                                  partner_u.loco.serial != adv6_last_attack_serial_b_ &&
                                  partner_u.pending_dir < sim::movement::kDirectionCount &&
                                  partner_u.pos.chebyshev_dist(partner_u.pending_tile) <= 1);
            if (a_swing && !b_swing) {
                attacker_id = hero_ant_id_;
                knock_dir = hero_u.pending_dir;
                attack_serial = hero_u.loco.serial;
            } else if (b_swing && !a_swing) {
                attacker_id = partner_ant_id_;
                knock_dir = partner_u.pending_dir;
                attack_serial = partner_u.loco.serial;
            }
        }

        if (attacker_id == 0u) {
            setup_current_step(sim, true, "Use only Worker A and Worker B to attack Red! Alternate every hit back and forth.");
            return;
        }
        if (knock_dir >= sim::movement::kDirectionCount) {
            setup_current_step(sim, true, "Red got cornered with no knockback! Keep open space behind Red and bounce A <-> B.");
            return;
        }
        if (adv6_last_attacker_id_ != 0u && attacker_id == adv6_last_attacker_id_) {
            const char* msg = (attacker_id == hero_ant_id_)
                ? "Double-hit by Worker A! Alternate every hit: bounce Red back with Worker B!"
                : "Double-hit by Worker B! Alternate every hit: bounce Red back with Worker A!";
            setup_current_step(sim, true, msg);
            return;
        }
        if (adv6_last_knock_dir_ < sim::movement::kDirectionCount) {
            const auto cur_d = sim::movement::dir_delta(knock_dir);
            const auto prev_d = sim::movement::dir_delta(adv6_last_knock_dir_);
            const int32_t dot = static_cast<int32_t>(cur_d.dcol) * static_cast<int32_t>(prev_d.dcol) +
                                static_cast<int32_t>(cur_d.drow) * static_cast<int32_t>(prev_d.drow);
            if (dot >= 0) {
                setup_current_step(sim, true, "Knockback wasn't reversed! Keep Worker A and Worker B on opposite sides to bounce Red back!");
                return;
            }
        }

        adv6_last_attacker_id_ = attacker_id;
        adv6_last_knock_dir_ = knock_dir;
        ++adv6_volley_hits_;
        adv6_last_enemy_hp_ = static_cast<uint8_t>(enemy_u.hp);
        if (attacker_id == hero_ant_id_) {
            adv6_last_attack_serial_a_ = attack_serial;
        } else {
            adv6_last_attack_serial_b_ = attack_serial;
        }

        const char* next_worker = (attacker_id == hero_ant_id_) ? "Worker B" : "Worker A";
        emit_sfx(TutorialSfx::StepComplete);
        if (adv6_volley_hits_ >= 10u || enemy_u.hp == 0u) {
            show_toast("Hit 10/10! Clean Ping-Pong KO!", TutorialToastTone::SuccessEmerald, 2.4f);
        } else if (enemy_u.hp <= 1u) {
            show_toast("Hit " + std::to_string(static_cast<int>(adv6_volley_hits_)) +
                       "/10 (1 HP) — Red is fleeing! Finish it with " + next_worker + "!",
                       TutorialToastTone::InfoGold, 2.8f);
        } else {
            show_toast("Volley " + std::to_string(static_cast<int>(adv6_volley_hits_)) +
                       "/10! Bounce Red back with " + next_worker + "!",
                       TutorialToastTone::SuccessEmerald, 2.2f);
        }
    }

    if (!enemy_u.removed) {
        return;  // Let live combat or the 0-HP knockback flight & KO death animation finish cleanly.
    }

    // Enemy removed: require genuine CombatKilled with all 10 alternating opposing Worker hits.
    if (enemy_u.death_status == sim::DeathStatus::CombatKilled &&
        adv6_volley_hits_ == 10u && adv6_last_enemy_hp_ == 0u) {
        show_toast("10-Hit Worker Ping-Pong KO! Volley mastery complete!", TutorialToastTone::SuccessEmerald, 3.0f);
        complete_lesson(sim);
    } else {
        setup_current_step(sim, true, "Use BOTH regular Workers! Alternate all 10 opposing hits between Worker A and Worker B!");
    }
}

void TutorialDirector::tick_adv_7_mud_humping(sim::SimulationEngine& sim, float dt_seconds) {
    (void)dt_seconds;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    const auto* enemy = find_ant(world, target_enemy_id_);

    if (!ant_alive(hero)) {
        setup_current_step(sim, true, "Respawning Thief Ant in the mud lane.");
        return;
    }
    if (!ant_alive(enemy) || enemy->hp < adv6_last_enemy_hp_ ||
        enemy->action == sim::AntUnit::kActionHit || enemy->action == sim::AntUnit::kActionBlown || enemy->is_stunned) {
        show_toast("Caught in the mud! Mud Humping mastered!", TutorialToastTone::SuccessEmerald, 3.2f);
        complete_lesson(sim);
        return;
    }
    if (!adv6_mud_order_issued_) {
        // Let human players read the card; Red receives strictly ONE smooth move order when Thief steps/orders!
        if (hero->action == sim::AntUnit::kActionWalk || hero->tile_x > tmap::kAdv6bChaserSpawn.x ||
            sim.has_pending_path(hero_ant_id_)) {
            sim.issue_scenario_move(target_enemy_id_, to_coord(tmap::kAdv6bFinishTile));
            adv6_mud_order_issued_ = true;
        }
        return;
    }
    if (enemy->tile_x >= tmap::kAdv6bFinishTile.x) {
        setup_current_step(sim, true, "Red escaped! Wait until your Thief steps onto each new mud tile, then alternate clicking two tiles ahead!");
        return;
    }
}

void TutorialDirector::tick_adv_8_fire_base(sim::SimulationEngine& sim, float dt_seconds) {
    (void)dt_seconds;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    if (!ant_alive(hero)) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Fire, to_coord(tmap::kAdv7FireAntSpawn), false);
        pending_select_ant_id_ = hero_ant_id_;
        show_toast("Fire Ant respawned — finish sealing Red's 8-tile gate ring!", TutorialToastTone::WarnCrimson, 2.6f);
        return;
    }

    size_t lit = 0u;
    uint8_t mask = 0u;
    for (size_t i = 0; i < tmap::kAdv7AllRingFireTiles.size(); ++i) {
        if (sim.grid().has_fire_at(to_coord(tmap::kAdv7AllRingFireTiles[i]))) {
            ++lit;
            mask = static_cast<uint8_t>(mask | (1u << i));
        }
    }
    adv7_lit_mask_ = mask;
    if (lit >= tmap::kAdv7AllRingFireTiles.size()) {
        if (ant_alive(find_ant(world, target_enemy_id_))) {
            // Demonstrate hermetic trap live: trapped Red Worker tries to leave and hits "Can't go there!"
            sim.issue_scenario_move(target_enemy_id_, to_coord(tmap::kAdv7FireAntSpawn));
        }
        show_toast("Red Anthill sealed for 3 minutes! All 8 gate ring tiles + SW corner locked!",
                   TutorialToastTone::SuccessEmerald, 3.2f);
        complete_lesson(sim);
    }
}

// ============================================================================
// Basic Track Lesson 9: Teammate Pings (Danger, Assistance, Attack) & Sandbox
// ============================================================================

void TutorialDirector::notify_tactical_ping(PingKind kind, float world_x, float world_y) {
    if (!active_ || lesson_ != TutorialLessonId::TacticalPings) return;
    if (celebrate_timer_sec_ > 0.0f || step_dwell_timer_sec_ > 0.0f) return;
    const float inv_tile = 1.0f / static_cast<float>(sim::TILE_PIXELS);
    pending_ping_ = PendingPing{true, kind, world_x * inv_tile, world_y * inv_tile};
}

void TutorialDirector::setup_lesson_9_tactical_pings(sim::SimulationEngine& sim) {
    sim.form_alliance(tmap::kPlayerTeam, tmap::kBlueTeam);
    setup_lesson_9_step(sim);
}

void TutorialDirector::setup_lesson_9_step(sim::SimulationEngine& sim) {
    pending_ping_ = PendingPing{};
    if (hero_ant_id_ != 0u) {
        sim.remove_unit_silent(hero_ant_id_);
        hero_ant_id_ = 0u;
    }
    if (partner_ant_id_ != 0u) {
        sim.remove_unit_silent(partner_ant_id_);
        partner_ant_id_ = 0u;
    }
    if (target_enemy_id_ != 0u) {
        sim.remove_unit_silent(target_enemy_id_);
        target_enemy_id_ = 0u;
    }

    if (step_ == 0u) {
        // Step 1 (Danger): Allied Blue Worker near food; enemy Red Combat Ant marches in from East.
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson9ObserverSpawn), false);
        partner_ant_id_ = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Worker, to_coord(tmap::kLesson9AllyWorkerSpawn), false);
        sim.set_unit_holding_for_scenario(partner_ant_id_, 50);
        target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Combat, to_coord(tmap::kLesson9DangerEnemySpawn), false);
        sim.issue_scenario_move(target_enemy_id_, to_coord(tmap::kLesson9DangerThreatTile));
        pending_clear_selection_ = true;
    } else if (step_ == 1u) {
        // Step 2 (Assistance): Red Worker pressures player's wounded Green Worker; Blue Combat Ant stands ready nearby.
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson9HelpPlayerSpawn), false);
        sim.set_unit_hp_for_scenario(hero_ant_id_, 6);
        partner_ant_id_ = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AllyCombatSpawn), false);
        target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kLesson9HelpEnemySpawn), false);
        sim.issue_scenario_move(target_enemy_id_, to_coord(tmap::kLesson9HelpApproachTile));
        pending_select_ant_id_ = hero_ant_id_;
    } else {
        // Step 3 (Attack): Player & Allied Blue Combat Ants coordinate on an enemy Red Combat Ant target.
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AttackPlayerSpawn), false);
        partner_ant_id_ = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AttackAllySpawn), false);
        target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AttackEnemySpawn), false);
        pending_select_ant_id_ = hero_ant_id_;
    }
}

void TutorialDirector::tick_lesson_9_tactical_pings(sim::SimulationEngine& sim, float dt_seconds) {
    if (sim.alliance_of(tmap::kPlayerTeam) != tmap::kBlueTeam) {
        sim.form_alliance(tmap::kPlayerTeam, tmap::kBlueTeam);
    }

    // Hold briefly after valid Danger / Assistance ping so player watches their Blue ally retreat or charge in!
    if (step_dwell_timer_sec_ > 0.0f) {
        step_dwell_timer_sec_ -= dt_seconds;
        pending_ping_ = PendingPing{};
        if (step_dwell_timer_sec_ <= 1e-4f) {
            step_dwell_timer_sec_ = 0.0f;
            const char* next_msg = (step_ == 0u)
                ? "Next: Drag RIGHT on the ping wheel to call your Blue ally for Assistance!"
                : "Next: Drag DOWN on the ping wheel to mark the Red target for Attack!";
            advance_step(sim, next_msg);
        }
        return;
    }

    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    const auto* ally = find_ant(world, partner_ant_id_);
    const auto* enemy = find_ant(world, target_enemy_id_);

    // Soft-lock safety nets: keep step actors alive until the ping completes.
    if (step_ == 0u) {
        if (!ant_alive(ally)) {
            partner_ant_id_ = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Worker, to_coord(tmap::kLesson9AllyWorkerSpawn), false);
            sim.set_unit_holding_for_scenario(partner_ant_id_, 50);
            ally = find_ant(sim.get_world_state(), partner_ant_id_);
        }
        if (!ant_alive(enemy)) {
            target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Combat, to_coord(tmap::kLesson9DangerEnemySpawn), false);
            sim.issue_scenario_move(target_enemy_id_, to_coord(tmap::kLesson9DangerThreatTile));
            enemy = find_ant(sim.get_world_state(), target_enemy_id_);
        }
    } else if (step_ == 1u) {
        if (!ant_alive(hero)) {
            hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson9HelpPlayerSpawn), false);
            sim.set_unit_hp_for_scenario(hero_ant_id_, 6);
            pending_select_ant_id_ = hero_ant_id_;
            hero = find_ant(sim.get_world_state(), hero_ant_id_);
        } else if (hero->hp < 4u) {
            sim.set_unit_hp_for_scenario(hero_ant_id_, 6);
        }
        if (!ant_alive(ally)) {
            partner_ant_id_ = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AllyCombatSpawn), false);
            ally = find_ant(sim.get_world_state(), partner_ant_id_);
        }
        if (!ant_alive(enemy)) {
            target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kLesson9HelpEnemySpawn), false);
            sim.issue_scenario_move(target_enemy_id_, to_coord(tmap::kLesson9HelpApproachTile));
            enemy = find_ant(sim.get_world_state(), target_enemy_id_);
        }
    } else {
        if (!ant_alive(hero)) {
            hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AttackPlayerSpawn), false);
            pending_select_ant_id_ = hero_ant_id_;
        }
        if (!ant_alive(ally)) {
            partner_ant_id_ = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AttackAllySpawn), false);
            ally = find_ant(sim.get_world_state(), partner_ant_id_);
        }
        if (!ant_alive(enemy)) {
            target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Combat, to_coord(tmap::kLesson9AttackEnemySpawn), false);
            enemy = find_ant(sim.get_world_state(), target_enemy_id_);
        }
    }

    if (!pending_ping_.valid) return;
    const PendingPing ping = pending_ping_;
    pending_ping_ = PendingPing{};

    const PingKind expected_kind = (step_ == 0u) ? PingKind::Danger
                                 : (step_ == 1u) ? PingKind::Assistance
                                                 : PingKind::Attack;
    if (ping.kind != expected_kind) {
        const std::string got = ping_label(ping.kind);
        if (step_ == 0u) {
            show_toast("Sent " + got + " — tap or drag UP for DANGER near the approaching Red ant!",
                       TutorialToastTone::WarnCrimson, 3.0f);
        } else if (step_ == 1u) {
            show_toast("Sent " + got + " — drag RIGHT on the wheel for ASSIST near your Green ant!",
                       TutorialToastTone::WarnCrimson, 3.0f);
        } else {
            show_toast("Sent " + got + " — drag DOWN on the wheel for ATTACK on the Red target!",
                       TutorialToastTone::WarnCrimson, 3.0f);
        }
        emit_sfx(TutorialSfx::ToastWarn);
        return;
    }

    tmap::TilePos target_tile = tmap::kLesson9DangerThreatTile;
    if (step_ == 0u) {
        target_tile = ant_alive(enemy) ? tmap::TilePos{enemy->tile_x, enemy->tile_y} : tmap::kLesson9DangerThreatTile;
    } else if (step_ == 1u) {
        target_tile = ant_alive(hero) ? tmap::TilePos{hero->tile_x, hero->tile_y} : tmap::kLesson9HelpPlayerSpawn;
    } else {
        target_tile = ant_alive(enemy) ? tmap::TilePos{enemy->tile_x, enemy->tile_y} : tmap::kLesson9AttackEnemySpawn;
    }

    const float dx = ping.tile_x - (static_cast<float>(target_tile.x) + 0.5f);
    const float dy = ping.tile_y - (static_cast<float>(target_tile.y) + 0.5f);
    const float dist = std::hypot(dx, dy);
    if (dist > tmap::kLesson9PingRadiusTiles) {
        if (step_ == 0u) {
            show_toast("Ping DANGER closer to the approaching Red ant!", TutorialToastTone::WarnCrimson, 2.8f);
        } else if (step_ == 1u) {
            show_toast("Ping ASSIST closer to your Green ant!", TutorialToastTone::WarnCrimson, 2.8f);
        } else {
            show_toast("Ping ATTACK closer to the Red target!", TutorialToastTone::WarnCrimson, 2.8f);
        }
        emit_sfx(TutorialSfx::ToastWarn);
        return;
    }

    // Valid ping! Trigger reactive Blue ally order immediately.
    if (step_ == 0u) {
        if (ant_alive(ally)) {
            sim.issue_scenario_move(partner_ant_id_, to_coord(tmap::kLesson9AllyRetreatTile));
        }
        show_toast("Danger ping sent! Your Blue ally retreated to safety.", TutorialToastTone::SuccessEmerald, 2.8f);
        emit_sfx(TutorialSfx::StepComplete);
        step_dwell_timer_sec_ = 1.2f;
    } else if (step_ == 1u) {
        if (ant_alive(ally)) {
            const sim::TileCoord charge_tile = ant_alive(enemy)
                ? sim::TileCoord{enemy->tile_x, enemy->tile_y}
                : to_coord(tmap::kLesson9HelpPlayerSpawn);
            if (sim.issue_group_attack_order({partner_ant_id_}, charge_tile) == 0u) {
                sim.issue_scenario_move(partner_ant_id_, charge_tile);
            }
        }
        show_toast("Assistance ping sent! Your Blue Combat Ant is rushing to rescue you!", TutorialToastTone::SuccessEmerald, 2.8f);
        emit_sfx(TutorialSfx::StepComplete);
        step_dwell_timer_sec_ = 1.4f;
    } else {
        if (ant_alive(ally)) {
            const sim::TileCoord attack_tile = ant_alive(enemy)
                ? sim::TileCoord{enemy->tile_x, enemy->tile_y}
                : to_coord(tmap::kLesson9AttackEnemySpawn);
            if (sim.issue_group_attack_order({partner_ant_id_}, attack_tile) == 0u) {
                sim.issue_scenario_move(partner_ant_id_, attack_tile);
            }
        }
        show_toast("Attack ping sent! Your Blue ally is charging the target alongside you!", TutorialToastTone::SuccessEmerald, 2.8f);
        complete_lesson(sim);
    }
}

void TutorialDirector::setup_lesson_sandbox(sim::SimulationEngine& sim) {
    sim.set_player_eggs(tmap::kPlayerTeam, tmap::kStartingEggs);
    if (sim.get_player_score(tmap::kPlayerTeam) < 400) {
        sim.set_player_score(tmap::kPlayerTeam, 400);
    }
    sim.set_player_score(tmap::kEnemyTeam, tmap::kLesson8EnemyScore);

    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson3aPowerupTile));
    sim.grid_mut().place_powerup(tmap::kLesson3aPowerupTile.x, tmap::kLesson3aPowerupTile.y, tmap::kPuTypeCombat);
    for (size_t i = 0; i < tmap::kLesson3bCausewayTiles.size(); ++i) {
        const auto p = tmap::kLesson3bCausewayTiles[i];
        sim.clear_cell_interactive_silent(to_coord(p));
        sim.grid_mut().place_powerup(p.x, p.y, tmap::kLesson3bCausewayPuTypes[i]);
    }
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson3cPowerupTile));
    sim.grid_mut().place_powerup(tmap::kLesson3cPowerupTile.x, tmap::kLesson3cPowerupTile.y, tmap::kPuTypeThief);
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson5DefuseTarget));
    sim.grid_mut().place_bomb(static_cast<uint32_t>(tmap::kLesson5DefuseTarget.x),
                              static_cast<uint32_t>(tmap::kLesson5DefuseTarget.y),
                              tmap::kEnemyTeam);
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson6ExtinguishTarget));
    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6ExtinguishTarget.x),
                                  static_cast<uint32_t>(tmap::kLesson6ExtinguishTarget.y),
                                  tmap::kEnemyTeam);

    static constexpr std::array<sim::AntType, 6> kAllClasses = {{
        sim::AntType::Worker, sim::AntType::Combat, sim::AntType::Bomber,
        sim::AntType::Fire,   sim::AntType::Swimmer, sim::AntType::Thief
    }};
    for (size_t i = 0; i < kAllClasses.size(); ++i) {
        const int32_t ox = static_cast<int32_t>(i % 3u) * 2 - 2;
        const int32_t oy = static_cast<int32_t>(i / 3u) * 2 - 1;
        const uint32_t id = sim.spawn_unit(tmap::kPlayerTeam, kAllClasses[i],
                                           sim::TileCoord{tmap::kSandboxPlayerSpawn.x + ox, tmap::kSandboxPlayerSpawn.y + oy}, false);
        if (i == 0u) hero_ant_id_ = id;
        squad_ant_ids_.push_back(id);
    }
    target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kSandboxEnemySpawn), false);
    sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kLesson4EnemySpawn), false);
    pending_clear_selection_ = true;
}

void TutorialDirector::tick_lesson_sandbox(sim::SimulationEngine& sim, float dt_seconds) {
    // Immortal Practice Dummy: keep target_enemy_id_ alive forever on dry ground so punches, knockback,
    // bombs, and burns register visibly on its HP bar; if drowned in water, immediately respawn dry!
    {
        const auto& world = sim.get_world_state();
        const auto* dummy = find_ant(world, target_enemy_id_);
        if (ant_alive(dummy)) {
            if (dummy->hp < 4u) {
                sim.set_unit_hp_for_scenario(target_enemy_id_, static_cast<int32_t>(sim::AntUnit::MAX_HP));
            }
        } else {
            target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kSandboxEnemySpawn), false);
        }
    }

    sandbox_respawn_sec_ += dt_seconds;
    if (sandbox_respawn_sec_ < 4.5f) return;
    sandbox_respawn_sec_ = 0.0f;

    const auto& world = sim.get_world_state();
    uint32_t red_targets = 0u;
    uint32_t green_alive = 0u;
    for (const auto& a : world.ants) {
        if (!ant_alive(&a)) continue;
        if (a.player_id == tmap::kEnemyTeam && a.id != anchor_red_id_) ++red_targets;
        if (a.player_id == tmap::kPlayerTeam) ++green_alive;
    }
    if (red_targets < 2u) {
        sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kLesson4EnemySpawn), false);
    }
    if (green_alive == 0u) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kSandboxPlayerSpawn), false);
    }
    if (sim.get_player_score(tmap::kEnemyTeam) < tmap::kLesson8StealAmount) {
        sim.set_player_score(tmap::kEnemyTeam, tmap::kLesson8EnemyScore);
    }
}

}  // namespace ants::app
