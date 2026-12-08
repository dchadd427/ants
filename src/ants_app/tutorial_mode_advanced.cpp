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
        case TutorialLessonId::AdvCombatTech: {
            if (step_ == 0u) {
                if (target_enemy_id_ != 0u) sim.remove_unit_silent(target_enemy_id_);
                if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerASpawn))) {
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerASpawn), false);
                }
                if (partner_ant_id_ == 0u || !sim.reset_unit_for_scenario(partner_ant_id_, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerBSpawn))) {
                    partner_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerBSpawn), false);
                }
                target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aRedSpawn), false);
                adv6_last_enemy_x_ = tmap::kAdv6aRedSpawn.x;
                adv6_last_volley_dir_ = 0;
                adv6_volley_hits_ = 0u;
                adv6_last_enemy_hp_ = 10u;
                pending_select_ant_id_ = hero_ant_id_;
            } else {
                // Step 6b: Thief 23-Tile 2-Wide East-Bound Mud Humping Chase!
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
                pending_camera_ = TutorialCameraRequest{true,
                    static_cast<float>(tmap::kAdv6bCameraCenter.x) + 0.5f,
                    static_cast<float>(tmap::kAdv6bCameraCenter.y) + 0.5f, false};
            }
            break;
        }
        case TutorialLessonId::AdvFireEnemyBase:
            setup_adv_7_fire_base(sim);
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
    adv3_blue_lead_rejoined_ = false;

    // 5 Green Workers (Top Hill {4,4} -> Pretzel {12,6}) vs 5 mirrored Blue Workers (Bottom Hill {4,13} -> Pretzel {12,15}).
    // Blue stays completely idle while the player reads the card; once Green starts, Blue's lead Worker starts holding 50-pt
    // food (giving Blue a ~2 s autopilot head-start so unguided autopilot Green loses & restarts, while doorstep guiding wins!).
    for (const auto& sp : tmap::kAdv3GreenSpawns) {
        squad_ant_ids_.push_back(sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(sp), false));
    }
    for (size_t i = 0; i < tmap::kAdv3BlueSpawns.size(); ++i) {
        const uint32_t bid = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Worker, to_coord(tmap::kAdv3BlueSpawns[i]), false);
        if (i == 0u) {
            sim.set_unit_holding_for_scenario(bid, tmap::kAdv3CarrierPoints);
        }
        adv3_blue_ids_.push_back(bid);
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

void TutorialDirector::setup_adv_6_combat_tech(sim::SimulationEngine& sim) {
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerASpawn), false);
    partner_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aWorkerBSpawn), false);
    target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kAdv6aRedSpawn), false);
    adv6_last_enemy_x_ = tmap::kAdv6aRedSpawn.x;
    adv6_last_volley_dir_ = 0;
    adv6_volley_hits_ = 0u;
    adv6_last_enemy_hp_ = 10u;
    adv6_mud_order_issued_ = false;
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_adv_7_fire_base(sim::SimulationEngine& sim) {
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
        if (!adv3_blue_ids_.empty()) {
            sim.issue_scenario_move(adv3_blue_ids_[0], to_coord(tmap::kBlueHillEntrance));
            std::vector<uint32_t> harvesters(adv3_blue_ids_.begin() + 1, adv3_blue_ids_.end());
            if (!harvesters.empty()) {
                sim.issue_group_move_order(harvesters, to_coord(tmap::kAdv3BlueFoodAnchor));
            }
        }
        show_toast("Race on! Stage loaded Green ants at your doorstep & click them in to beat Autopilot Blue!",
                   TutorialToastTone::InfoGold, 3.0f);
    }

    // Rejoin Blue's lead Worker onto Blue's Pretzel once it finishes its opening deposit & steps out.
    if (adv3_race_started_ && !adv3_blue_lead_rejoined_ && !adv3_blue_ids_.empty()) {
        const uint32_t lead_id = adv3_blue_ids_[0];
        const auto* lead = find_ant(world, lead_id);
        if (ant_alive(lead) && !lead->is_holding &&
            lead->state == sim::UnitState::Idle && !sim.has_pending_path(lead_id)) {
            sim.issue_scenario_move(lead_id, to_coord(tmap::kAdv3BlueFoodAnchor));
            adv3_blue_lead_rejoined_ = true;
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
                           "Blue Autopilot beat you! Stage loaded ants on your doorstep and click them in one-by-one as the entrance clears — race restarted!");
        return;
    }
    if (adv3_green_score_ >= tmap::kAdv3RaceTargetScore) {
        show_toast("You beat Autopilot Blue (" + std::to_string(adv3_green_score_) + " vs " +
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

void TutorialDirector::tick_adv_6_combat_tech(sim::SimulationEngine& sim, float dt_seconds) {
    (void)dt_seconds;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    const auto* enemy = find_ant(world, target_enemy_id_);

    if (step_ == 0u) {
        // 6a: 2v1 Regular Worker Ant Ping-Pong Volley (Full 10 HP; 1-tile knockback, 1 HP/hit, zero auto-engage!)
        const auto* partner = find_ant(world, partner_ant_id_);
        if (!ant_alive(hero) || !ant_alive(partner)) {
            setup_current_step(sim, true, "Respawning your two regular Workers for Ping-Pong volley.");
            return;
        }
        if (ant_alive(enemy)) {
            // Soft-lock guard: if 1-HP Red escaped North toward Red Hill or healed back up, reset promptly.
            if (enemy->tile_y < 29 || (adv6_last_enemy_hp_ <= 2u && enemy->hp >= 8u)) {
                setup_current_step(sim, true, "1-HP Red escaped! Tip: click Worker B right as Red lands on hit 9 to finish the KO!");
                return;
            }
            const int32_t dx = enemy->tile_x - adv6_last_enemy_x_;
            const bool hp_dropped = (enemy->hp < adv6_last_enemy_hp_);
            const bool in_knock = (enemy->action == sim::AntUnit::kActionHit || enemy->action == sim::AntUnit::kActionBlown);
            int8_t dir = 0;
            if (dx >= 1 && (in_knock || hp_dropped)) dir = 1;
            else if (dx <= -1 && (in_knock || hp_dropped)) dir = -1;
            if (dir != 0 && dir != adv6_last_volley_dir_) {
                adv6_last_volley_dir_ = dir;
                ++adv6_volley_hits_;
                if (enemy->hp <= 1u) {
                    emit_sfx(TutorialSfx::StepComplete);
                    show_toast("1 HP — Red is fleeing home! Finish it off for the KO!", TutorialToastTone::InfoGold, 2.8f);
                } else if (adv6_volley_hits_ <= 9u) {
                    emit_sfx(TutorialSfx::StepComplete);
                    show_toast("Volley " + std::to_string(static_cast<int>(adv6_volley_hits_)) +
                               "! Bounce Red " + (dir > 0 ? "West with Worker B!" : "East with Worker A!"),
                               TutorialToastTone::SuccessEmerald, 2.2f);
                }
            } else if (hp_dropped && enemy->hp <= 1u) {
                emit_sfx(TutorialSfx::StepComplete);
                show_toast("1 HP — Red is fleeing home! Finish it off for the KO!", TutorialToastTone::InfoGold, 2.8f);
            }
            if (dx != 0) adv6_last_enemy_x_ = enemy->tile_x;
            if (hp_dropped) adv6_last_enemy_hp_ = static_cast<uint8_t>(enemy->hp);
            return;
        }
        if (enemy != nullptr) {
            return;  // Let the 0-HP knockback flight & KO death animation finish before gliding to Step 6b.
        }
        // Enemy KO'd from full 10 HP -> 0 HP!
        if (adv6_volley_hits_ >= 3u) {
            advance_step(sim, "10-Hit Worker Ping-Pong KO! Next drill: Thief Mud Humping chase!");
        } else {
            setup_current_step(sim, true, "Use BOTH Workers! Alternate attacks between A and B to bounce Red back and forth!");
        }
        return;
    }

    // 6b: Thief 23-Tile 2-Wide East-Bound Mud Humping Chase!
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

void TutorialDirector::tick_adv_7_fire_base(sim::SimulationEngine& sim, float dt_seconds) {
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

}  // namespace ants::app
