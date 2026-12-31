#include "ants_app/tutorial_mode.hpp"

#include "ants_app/tutorial_map_layout.hpp"
#include "ants_sim/game_strings.hpp"

#include <algorithm>
#include <cmath>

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

bool selection_contains(const TutorialSelectionView& sel, uint32_t id) noexcept {
    for (uint32_t sid : sel.selected_ant_ids) {
        if (sid == id) return true;
    }
    return false;
}

bool find_lunchbox_in_rect(const sim::SimulationEngine& sim,
                           tmap::TileRect rect,
                           sim::TileCoord& out) noexcept {
    const int32_t w = static_cast<int32_t>(sim.grid().width());
    const int32_t h = static_cast<int32_t>(sim.grid().height());
    const int32_t x0 = std::max<int32_t>(0, rect.x0);
    const int32_t y0 = std::max<int32_t>(1, rect.y0);
    const int32_t x1 = std::min<int32_t>(w - 1, rect.x1);
    const int32_t y1 = std::min<int32_t>(h - 1, rect.y1);
    for (int32_t y = y0; y <= y1; ++y) {
        for (int32_t x = x0; x <= x1; ++x) {
            if (sim.grid().get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y)).has_lunchbox()) {
                out = sim::TileCoord{x, y};
                return true;
            }
        }
    }
    return false;
}

void clear_rect_interactive(sim::SimulationEngine& sim, tmap::TileRect rect) {
    const int32_t x0 = std::max<int32_t>(0, rect.x0);
    const int32_t y0 = std::max<int32_t>(1, rect.y0);
    const int32_t x1 = std::min<int32_t>(static_cast<int32_t>(sim.grid().width()) - 1, rect.x1);
    const int32_t y1 = std::min<int32_t>(static_cast<int32_t>(sim.grid().height()) - 1, rect.y1);
    for (int32_t y = y0; y <= y1; ++y) {
        for (int32_t x = x0; x <= x1; ++x) {
            const auto& cell = sim.grid().get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
            if (cell.has_bomb() || cell.has_fire() || cell.has_any_bridge() || cell.has_reserved()) {
                sim.clear_cell_interactive_silent(sim::TileCoord{x, y});
            }
        }
    }
}

}  // namespace

// ============================================================================
// TutorialDirector Lifecycle & Navigation
// ============================================================================

void TutorialDirector::start(sim::SimulationEngine& sim,
                             TutorialControlScheme scheme,
                             const HotkeyMap* hotkeys) {
    hints_.set_scheme(scheme);
    hints_.set_hotkeys(hotkeys);
    active_ = true;
    graduation_mode_ = TutorialGraduationMode::None;
    completed_mask_ = 0u;
    anchor_red_id_ = 0u;
    anchor_blue_id_ = 0u;
    hero_ant_id_ = 0u;
    partner_ant_id_ = 0u;
    squad_ant_ids_.clear();
    adv3_blue_ids_.clear();
    target_enemy_id_ = 0u;
    toast_text_.clear();
    toast_timer_sec_ = 0.0f;
    step_dwell_timer_sec_ = 0.0f;
    celebrate_timer_sec_ = 0.0f;
    softlock_delay_sec_ = 0.0f;
    pending_camera_ = TutorialCameraRequest{};
    pending_sfx_ = TutorialSfx::None;
    pending_select_ant_id_ = 0u;
    pending_clear_selection_ = false;
    pending_ping_ = PendingPing{};
    last_selection_ = TutorialSelectionView{};

    ensure_anchor_and_clock(sim);
    setup_lesson(sim, TutorialLessonId::SelectAndMove, true);
}

void TutorialDirector::stop() noexcept {
    active_ = false;
    graduation_mode_ = TutorialGraduationMode::None;
    step_dwell_timer_sec_ = 0.0f;
    pending_ping_ = PendingPing{};
    snapshot_ = TutorialHudSnapshot{};
    pending_camera_ = TutorialCameraRequest{};
    pending_sfx_ = TutorialSfx::None;
    pending_select_ant_id_ = 0u;
    pending_clear_selection_ = false;
    last_selection_ = TutorialSelectionView{};
}

void TutorialDirector::jump_to_lesson(sim::SimulationEngine& sim, TutorialLessonId id, bool snap_camera) {
    if (!active_) return;
    if (static_cast<uint8_t>(id) >= kTutorialLessonCount) return;
    graduation_mode_ = TutorialGraduationMode::None;
    setup_lesson(sim, id, snap_camera);
}

void TutorialDirector::restart_lesson(sim::SimulationEngine& sim) {
    if (!active_) return;
    if (is_sandbox()) {
        graduation_mode_ = TutorialGraduationMode::None;
    }
    setup_lesson(sim, lesson_, false);
    show_toast(is_sandbox() ? "Sandbox reset!" : "Lesson restarted.", TutorialToastTone::InfoGold, 2.2f);
}

void TutorialDirector::restart_tutorial(sim::SimulationEngine& sim) {
    if (!active_) return;
    start(sim, hints_.scheme(), hints_.hotkeys());
    show_toast("Tutorial restarted from Basic 1/9!", TutorialToastTone::InfoGold, 2.6f);
}

void TutorialDirector::skip_lesson(sim::SimulationEngine& sim) {
    if (!active_) return;
    if (lesson_ == TutorialLessonId::TacticalPings) {
        graduation_mode_ = (celebrate_timer_sec_ > 0.0f || is_basic_graduated())
            ? TutorialGraduationMode::BasicComplete
            : TutorialGraduationMode::None;
        setup_lesson(sim, TutorialLessonId::GraduationSandbox, false);
        return;
    }
    if (lesson_ == TutorialLessonId::AdvFireEnemyBase) {
        graduation_mode_ = (celebrate_timer_sec_ > 0.0f || is_advanced_graduated())
            ? TutorialGraduationMode::AdvancedComplete
            : TutorialGraduationMode::None;
        setup_lesson(sim, TutorialLessonId::GraduationSandbox, false);
        return;
    }
    const uint8_t cur = static_cast<uint8_t>(lesson_);
    const uint8_t next = (cur + 1u < kTutorialLessonCount) ? static_cast<uint8_t>(cur + 1u) : cur;
    if (next != cur) {
        graduation_mode_ = TutorialGraduationMode::None;
        setup_lesson(sim, static_cast<TutorialLessonId>(next), false);
    }
}

void TutorialDirector::request_focus_camera() {
    if (!active_) return;
    tmap::TilePos target = tmap::kLesson1CameraCenter;
    switch (lesson_) {
        case TutorialLessonId::SelectAndMove:     target = tmap::kLesson1CameraCenter; break;
        case TutorialLessonId::FoodAndHatching:   target = tmap::kLesson2CameraCenter; break;
        case TutorialLessonId::PowerUpMastery:    target = tmap::kLesson3aPowerupTile; break;
        case TutorialLessonId::CombatShowcase:
            if (step_ == 0u) target = tmap::kLesson4CameraCenter;
            else if (saw_lesson4_mid_punch_) target = tmap::kGreenHillEntrance;
            else target = tmap::kLesson4bCameraCenter;
            break;
        case TutorialLessonId::BomberAnt:         target = tmap::kLesson5CameraCenter; break;
        case TutorialLessonId::FireAnt:           target = tmap::kLesson6CameraCenter; break;
        case TutorialLessonId::SwimmerAnt:        target = tmap::kLesson7CameraCenter; break;
        case TutorialLessonId::ThiefHeist:
            target = (step_ >= 1u) ? tmap::kGreenHillEntrance : tmap::kLesson8CameraCenter;
            break;
        case TutorialLessonId::TacticalPings:     target = tmap::kLesson9CameraCenter; break;
        case TutorialLessonId::AdvWalkOverPowerUp: target = tmap::kLesson3CameraCenter; break;
        case TutorialLessonId::AdvStandOnPowerUp:  target = tmap::kLesson3CameraCenter; break;
        case TutorialLessonId::AdvGuideEating:     target = tmap::kAdv3CameraCenter; break;
        case TutorialLessonId::AdvLunchboxDup:     target = tmap::kAdv4CameraCenter; break;
        case TutorialLessonId::AdvBombJumpFood:
            target = (step_ == 2u && saw_lesson4_mid_punch_) ? tmap::kGreenHillEntrance : tmap::kAdv5CameraCenter;
            break;
        case TutorialLessonId::AdvWorkerPingPong: target = tmap::kAdv6aCameraCenter; break;
        case TutorialLessonId::AdvMudHumping:     target = tmap::kAdv6bCameraCenter; break;
        case TutorialLessonId::AdvFireEnemyBase:  target = tmap::kAdv7CameraCenter; break;
        case TutorialLessonId::GraduationSandbox: target = tmap::kSandboxCameraCenter; break;
        case TutorialLessonId::Count:             break;
    }
    pending_camera_ = TutorialCameraRequest{true, static_cast<float>(target.x) + 0.5f, static_cast<float>(target.y) + 0.5f, false};
}

void TutorialDirector::observe_audio_events(const std::vector<sim::AudioEvent>& events) {
    if (!active_) return;
    for (const auto& ev : events) {
        if (ev.stop) continue;
        if (ev.sound_id == sim::SoundID::CantGo && ev.owner == hero_ant_id_ && hero_ant_id_ != 0u) {
            saw_cant_go_on_hero_ = true;
        } else if (ev.sound_id == sim::SoundID::BombDetonate) {
            saw_bomb_detonated_ = true;
        } else if (ev.sound_id == sim::SoundID::BombDefuseGrab || ev.sound_id == sim::SoundID::BombBodySquash) {
            saw_bomb_defused_ = true;
        } else if (ev.sound_id == sim::SoundID::AntDrown) {
            saw_enemy_drowned_ = true;
        } else if (ev.sound_id == sim::SoundID::ThiefEmerge) {
            saw_thief_stole_ = true;
        }
    }
}

void TutorialDirector::observe_news_events(const std::vector<sim::NewsEvent>& events) {
    if (!active_) return;
    for (const auto& ev : events) {
        const bool for_player = (ev.target_player == tmap::kPlayerTeam || ev.target_player == 255u);
        if (!for_player) continue;
        if (ev.string_id == sim::strings::kCantGoThere) {
            saw_cant_go_on_hero_ = true;
        } else if (ev.string_id == sim::strings::kBombDefused) {
            saw_bomb_defused_ = true;
        } else if (ev.string_id == sim::StringID::FoodStolenStatus) {
            saw_thief_stole_ = true;
        } else if (ev.string_id == sim::strings::kAntDrowned) {
            saw_enemy_drowned_ = true;
        }
    }
}

void TutorialDirector::observe_cant_go_feedback(uint32_t ant_id, sim::TileCoord pos) {
    (void)pos;
    if (!active_) return;
    if (ant_id == hero_ant_id_ && hero_ant_id_ != 0u) {
        saw_cant_go_on_hero_ = true;
    }
}

TutorialCameraRequest TutorialDirector::take_camera_request() noexcept {
    const TutorialCameraRequest out = pending_camera_;
    pending_camera_.requested = false;
    return out;
}

TutorialSfx TutorialDirector::take_pending_sfx() noexcept {
    const TutorialSfx out = pending_sfx_;
    pending_sfx_ = TutorialSfx::None;
    return out;
}

uint32_t TutorialDirector::take_auto_select_ant_id() noexcept {
    const uint32_t out = pending_select_ant_id_;
    pending_select_ant_id_ = 0u;
    return out;
}

bool TutorialDirector::take_clear_selection_request() noexcept {
    const bool out = pending_clear_selection_;
    pending_clear_selection_ = false;
    return out;
}

void TutorialDirector::show_toast(std::string text, TutorialToastTone tone, float duration_sec) {
    toast_text_ = std::move(text);
    toast_tone_ = tone;
    toast_duration_sec_ = std::max(0.8f, duration_sec);
    toast_timer_sec_ = toast_duration_sec_;
}

void TutorialDirector::emit_sfx(TutorialSfx sfx) noexcept {
    if (static_cast<uint8_t>(sfx) > static_cast<uint8_t>(pending_sfx_)) {
        pending_sfx_ = sfx;
    }
}

void TutorialDirector::ensure_anchor_and_clock(sim::SimulationEngine& sim) {
    if (sim.get_match_time_remaining_ms() < 50u * 60u * 1000u) {
        sim.set_match_time_remaining_ms(static_cast<uint32_t>(tmap::kDefaultMinutes) * 60000u);
    }
    if (sim.get_player_eggs(tmap::kEnemyTeam) != 0u) {
        sim.set_player_eggs(tmap::kEnemyTeam, 0u);
    }
    if (sim.get_player_eggs(tmap::kBlueTeam) != 0u) {
        sim.set_player_eggs(tmap::kBlueTeam, 0u);
    }

    const auto& world = sim.get_world_state();
    const sim::AntSnapshot* anchor = find_ant(world, anchor_red_id_);
    if (!ant_alive(anchor) || anchor->player_id != tmap::kEnemyTeam) {
        anchor_red_id_ = 0u;
        for (const auto& a : world.ants) {
            if (a.player_id == tmap::kEnemyTeam && ant_alive(&a) &&
                a.tile_x == tmap::kRedAnchorSpawn.x && a.tile_y == tmap::kRedAnchorSpawn.y) {
                anchor_red_id_ = a.id;
                break;
            }
        }
        if (anchor_red_id_ == 0u) {
            anchor_red_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kRedAnchorSpawn), false);
        }
    }

    const sim::AntSnapshot* blue_anchor = find_ant(world, anchor_blue_id_);
    if (!ant_alive(blue_anchor) || blue_anchor->player_id != tmap::kBlueTeam) {
        anchor_blue_id_ = 0u;
        for (const auto& a : world.ants) {
            if (a.player_id == tmap::kBlueTeam && ant_alive(&a) &&
                a.tile_x == tmap::kBlueAnchorSpawn.x && a.tile_y == tmap::kBlueAnchorSpawn.y) {
                anchor_blue_id_ = a.id;
                break;
            }
        }
        if (anchor_blue_id_ == 0u) {
            anchor_blue_id_ = sim.spawn_unit(tmap::kBlueTeam, sim::AntType::Worker, to_coord(tmap::kBlueAnchorSpawn), false);
        }
    }
}

void TutorialDirector::clear_training_units_and_props(sim::SimulationEngine& sim) {
    ensure_anchor_and_clock(sim);
    if (sim.alliance_of(tmap::kPlayerTeam) == tmap::kBlueTeam) {
        sim.stats_manager_mut().break_alliance(tmap::kPlayerTeam, tmap::kBlueTeam);
    }
    std::vector<uint32_t> to_remove;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.id != anchor_red_id_ && a.id != anchor_blue_id_) {
            to_remove.push_back(a.id);
        }
    }
    for (uint32_t id : to_remove) {
        sim.remove_unit_silent(id);
    }
    sim.set_player_score(tmap::kBlueTeam, 0);
    hero_ant_id_ = 0u;
    partner_ant_id_ = 0u;
    squad_ant_ids_.clear();
    adv3_blue_ids_.clear();
    target_enemy_id_ = 0u;

    const uint32_t gw = sim.grid().width();
    const uint32_t gh = sim.grid().height();
    for (uint32_t y = 1u; y < gh; ++y) {
        for (uint32_t x = 0u; x < gw; ++x) {
            const auto& cell = sim.grid().get_cell(x, y);
            if (cell.has_bomb() || cell.has_fire() || cell.has_any_bridge() ||
                cell.has_reserved() || cell.has_lunchbox()) {
                sim.clear_cell_interactive_silent(sim::TileCoord{static_cast<int32_t>(x), static_cast<int32_t>(y)});
            }
        }
    }
    sim.mark_world_state_dirty();
}

void TutorialDirector::setup_lesson(sim::SimulationEngine& sim, TutorialLessonId id, bool snap_camera) {
    lesson_ = id;
    step_ = 0u;
    step_elapsed_sec_ = 0.0f;
    step_dwell_timer_sec_ = 0.0f;
    celebrate_timer_sec_ = 0.0f;
    softlock_delay_sec_ = 0.0f;
    sandbox_respawn_sec_ = 0.0f;
    saw_cant_go_on_hero_ = false;
    saw_lesson4_mid_punch_ = false;
    saw_lunchbox_dropped_ = false;
    dropped_lunchbox_tile_ = to_coord(tmap::kLesson4bEnemyCarrierSpawn);
    saw_enemy_drowned_ = false;
    saw_bomb_detonated_ = false;
    saw_bomb_defused_ = false;
    saw_bridge_completed_ = false;
    saw_thief_stole_ = false;
    saw_multi_tile_paint_ = false;
    saw_multi_tile_box_ = false;
    saw_box_preview_ = false;
    warned_single_tile_paint_ = false;
    paint_step_progress_ = 0u;
    paint_target_mask_ = 0u;
    lesson7_bridge_tile_ = to_coord(tmap::kLesson7BridgeTarget);
    bridge_chain_progress_ = 0u;
    adv3_warned_ring_ = false;
    adv3_warn_cooldown_ = 0.0f;
    adv3_race_started_ = false;
    adv3_blue_active_entrant_ = 0u;
    adv3_blue_slot_owner_ = {{0u, 0u, 0u}};
    adv3_blue_enter_cooldown_ = 0.0f;
    adv3_green_score_ = 0;
    adv3_blue_score_ = 0;
    adv5_bomb_planted_ = false;
    adv5_return_bomb_planted_ = false;
    adv6_last_attacker_id_ = 0u;
    adv6_last_knock_dir_ = sim::movement::kDirectionCount;
    adv6_volley_hits_ = 0u;
    adv6_last_enemy_hp_ = 10u;
    adv6_last_attack_serial_a_ = 0u;
    adv6_last_attack_serial_b_ = 0u;
    adv6_mud_order_issued_ = false;
    adv7_lit_mask_ = 0u;
    lesson2_hatch_started_ = false;
    pending_ping_ = PendingPing{};
    pending_select_ant_id_ = 0u;
    pending_clear_selection_ = false;
    last_selection_ = TutorialSelectionView{};

    // Targeting the hill itself clears custom orders on restart and lesson changes.
    for (auto type : {sim::CommandType::SetRallyPoint, sim::CommandType::SetQueuePoint}) {
        sim::Command reset{};
        reset.issuer = tmap::kPlayerTeam;
        reset.type = type;
        reset.tile_x = tmap::kGreenHillEntrance.x;
        reset.tile_y = tmap::kGreenHillEntrance.y;
        sim.apply_command(reset);
    }
    clear_training_units_and_props(sim);

    switch (lesson_) {
        case TutorialLessonId::SelectAndMove:      setup_lesson_1_select_move(sim); break;
        case TutorialLessonId::FoodAndHatching:    setup_lesson_2_food_hatching(sim); break;
        case TutorialLessonId::PowerUpMastery:     setup_lesson_3_powerups(sim); break;
        case TutorialLessonId::CombatShowcase:     setup_lesson_4_combat(sim); break;
        case TutorialLessonId::BomberAnt:          setup_lesson_5_bomber(sim); break;
        case TutorialLessonId::FireAnt:            setup_lesson_6_fire(sim); break;
        case TutorialLessonId::SwimmerAnt:         setup_lesson_7_swimmer(sim); break;
        case TutorialLessonId::ThiefHeist:         setup_lesson_8_thief(sim); break;
        case TutorialLessonId::TacticalPings:      setup_lesson_9_tactical_pings(sim); break;
        case TutorialLessonId::AdvWalkOverPowerUp: setup_adv_1_walk_over(sim); break;
        case TutorialLessonId::AdvStandOnPowerUp:  setup_adv_2_stand_on(sim); break;
        case TutorialLessonId::AdvGuideEating:     setup_adv_3_guide_eating(sim); break;
        case TutorialLessonId::AdvLunchboxDup:     setup_adv_4_lunchbox_dup(sim); break;
        case TutorialLessonId::AdvBombJumpFood:    setup_adv_5_bomb_jump(sim); break;
        case TutorialLessonId::AdvWorkerPingPong:  setup_adv_6_ping_pong(sim); break;
        case TutorialLessonId::AdvMudHumping:      setup_adv_7_mud_humping(sim); break;
        case TutorialLessonId::AdvFireEnemyBase:   setup_adv_8_fire_base(sim); break;
        case TutorialLessonId::GraduationSandbox:  setup_lesson_sandbox(sim); break;
        case TutorialLessonId::Count:              break;
    }

    request_focus_camera();
    pending_camera_.snap = snap_camera;
    sim.mark_world_state_dirty();
    rebuild_snapshot(sim.get_world_state());
}

void TutorialDirector::advance_step(sim::SimulationEngine& sim, const char* toast_msg) {
    ++step_;
    step_elapsed_sec_ = 0.0f;
    step_dwell_timer_sec_ = 0.0f;
    softlock_delay_sec_ = 0.0f;
    saw_cant_go_on_hero_ = false;
    saw_lesson4_mid_punch_ = false;
    saw_lunchbox_dropped_ = false;
    saw_enemy_drowned_ = false;
    saw_bomb_detonated_ = false;
    saw_bomb_defused_ = false;
    saw_bridge_completed_ = false;
    saw_thief_stole_ = false;
    saw_multi_tile_paint_ = false;
    saw_multi_tile_box_ = false;
    saw_box_preview_ = false;
    warned_single_tile_paint_ = false;
    paint_step_progress_ = 0u;
    paint_target_mask_ = 0u;
    bridge_chain_progress_ = 0u;
    pending_ping_ = PendingPing{};

    if (toast_msg != nullptr && toast_msg[0] != '\0') {
        show_toast(toast_msg, TutorialToastTone::SuccessEmerald, 2.8f);
    }
    emit_sfx(TutorialSfx::StepComplete);
    setup_current_step(sim, false, nullptr);
}

void TutorialDirector::complete_lesson(sim::SimulationEngine& sim) {
    const bool was_basic_grad = is_basic_graduated();
    const bool was_adv_grad = is_advanced_graduated();
    completed_mask_ |= (1u << static_cast<unsigned>(lesson_));
    celebrate_timer_sec_ = 1.65f;

    const bool basic_just_finished = (lesson_ == TutorialLessonId::TacticalPings && is_basic_graduated()) ||
                                     (!was_basic_grad && is_basic_graduated());
    const bool adv_just_finished = (lesson_ == TutorialLessonId::AdvFireEnemyBase && is_advanced_graduated()) ||
                                   (!was_adv_grad && is_advanced_graduated());
    if (adv_just_finished) {
        show_toast("Advanced Tech Track Complete!", TutorialToastTone::SuccessEmerald, 3.0f);
        emit_sfx(TutorialSfx::TrackGraduated);
    } else if (basic_just_finished) {
        show_toast("Basic Training Complete!", TutorialToastTone::SuccessEmerald, 3.0f);
        emit_sfx(TutorialSfx::TrackGraduated);
    } else {
        show_toast("Lesson Complete!", TutorialToastTone::SuccessEmerald, 2.4f);
        emit_sfx(TutorialSfx::LessonComplete);
    }
    rebuild_snapshot(sim.get_world_state());
}

void TutorialDirector::setup_current_step(sim::SimulationEngine& sim, bool show_reset_toast, const char* reset_msg) {
    if (show_reset_toast && reset_msg != nullptr) {
        show_toast(reset_msg, TutorialToastTone::WarnCrimson, 3.4f);
        emit_sfx(TutorialSfx::ToastWarn);
    }
    step_elapsed_sec_ = 0.0f;
    step_dwell_timer_sec_ = 0.0f;
    softlock_delay_sec_ = 0.0f;
    saw_cant_go_on_hero_ = false;
    saw_multi_tile_paint_ = false;
    saw_multi_tile_box_ = false;
    saw_box_preview_ = false;
    warned_single_tile_paint_ = false;
    paint_step_progress_ = 0u;
    paint_target_mask_ = 0u;
    bridge_chain_progress_ = 0u;

    if (tutorial_lesson_track(lesson_) == TutorialTrack::Advanced) {
        setup_adv_current_step(sim);
        sim.mark_world_state_dirty();
        return;
    }

    switch (lesson_) {
        case TutorialLessonId::SelectAndMove:
            if (step_ == 2u) {
                if (hero_ant_id_ != 0u) {
                    sim.remove_unit_silent(hero_ant_id_);
                    hero_ant_id_ = 0u;
                }
                for (uint32_t id : squad_ant_ids_) sim.remove_unit_silent(id);
                squad_ant_ids_.clear();
                for (const auto& sp : tmap::kLesson1SquadSpawns) {
                    squad_ant_ids_.push_back(sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(sp), false));
                }
                pending_clear_selection_ = true;
            }
            break;

        case TutorialLessonId::FoodAndHatching:
            if (step_ == 3u) {
                lesson2_hatch_started_ = false;
                baseline_eggs_ = sim.get_player_eggs(tmap::kPlayerTeam);
                if (baseline_eggs_ == 0u) {
                    sim.set_player_eggs(tmap::kPlayerTeam, tmap::kStartingEggs);
                    baseline_eggs_ = tmap::kStartingEggs;
                }
                if (sim.get_player_score(tmap::kPlayerTeam) < tmap::kLesson2TargetScore) {
                    sim.set_player_score(tmap::kPlayerTeam, tmap::kLesson2TargetScore);
                }
            } else if (step_ == 4u) {
                // Step 2c: Wounded Green Worker at kBasicHealAntSpawn (2 HP -> shows red HP bar; enter Green Anthill to heal to 10 HP!).
                if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Worker, to_coord(tmap::kBasicHealAntSpawn))) {
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kBasicHealAntSpawn), false);
                }
                sim.set_unit_hp_for_scenario(hero_ant_id_, 2);
                pending_select_ant_id_ = hero_ant_id_;
            }
            break;

        case TutorialLessonId::PowerUpMastery:
            sim.clear_cell_interactive_silent(to_coord(tmap::kLesson3aPowerupTile));
            sim.grid_mut().place_powerup(tmap::kLesson3aPowerupTile.x, tmap::kLesson3aPowerupTile.y, tmap::kPuTypeCombat);
            if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Worker, to_coord(tmap::kLesson3aWorkerSpawn))) {
                hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson3aWorkerSpawn), false);
            }
            pending_select_ant_id_ = hero_ant_id_;
            break;

        case TutorialLessonId::CombatShowcase:
            if (step_ == 0u) {
                if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Combat, to_coord(tmap::kLesson4CombatSpawn))) {
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Combat, to_coord(tmap::kLesson4CombatSpawn), false);
                }
                if (target_enemy_id_ != 0u) sim.remove_unit_silent(target_enemy_id_);
                target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kLesson4EnemySpawn), false);
                saw_lesson4_mid_punch_ = false;
                saw_enemy_drowned_ = false;
                pending_select_ant_id_ = hero_ant_id_;
            } else {
                // Step 4b: Kill 2-HP food-carrying Red Worker on open dry Grass pad and haul its dropped lunchbox home!
                const uint32_t gw = sim.grid().width();
                const uint32_t gh = sim.grid().height();
                for (uint32_t y = 1u; y < gh; ++y) {
                    for (uint32_t x = 0u; x < gw; ++x) {
                        if (sim.grid().get_cell(x, y).has_lunchbox()) {
                            sim.clear_cell_interactive_silent(sim::TileCoord{static_cast<int32_t>(x), static_cast<int32_t>(y)});
                        }
                    }
                }
                if (target_enemy_id_ != 0u) sim.remove_unit_silent(target_enemy_id_);
                if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Combat, to_coord(tmap::kLesson4bCombatSpawn))) {
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Combat, to_coord(tmap::kLesson4bCombatSpawn), false);
                }
                sim.set_unit_holding_for_scenario(hero_ant_id_, 0);
                target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kLesson4bEnemyCarrierSpawn), false);
                sim.set_unit_hp_for_scenario(target_enemy_id_, tmap::kLesson4bEnemyHp);
                sim.set_unit_holding_for_scenario(target_enemy_id_, tmap::kLesson4bLunchboxPoints);
                baseline_green_score_ = static_cast<uint32_t>(std::max(0, sim.get_player_score(tmap::kPlayerTeam)));
                saw_lunchbox_dropped_ = false;
                dropped_lunchbox_tile_ = to_coord(tmap::kLesson4bEnemyCarrierSpawn);
                pending_select_ant_id_ = hero_ant_id_;
                pending_camera_ = TutorialCameraRequest{true,
                    static_cast<float>(tmap::kLesson4bCameraCenter.x) + 0.5f,
                    static_cast<float>(tmap::kLesson4bCameraCenter.y) + 0.5f, false};
            }
            break;

        case TutorialLessonId::BomberAnt:
            saw_bomb_detonated_ = false;
            saw_bomb_defused_ = false;
            baseline_bombs_defused_ = sim.stats_manager().get_player_stats(tmap::kPlayerTeam).bombs_defused;
            if (step_ == 0u) {
                if (show_reset_toast || !ant_alive(find_ant(sim.get_world_state(), hero_ant_id_))) {
                    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Bomber, to_coord(tmap::kLesson5BomberSpawn))) {
                        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kLesson5BomberSpawn), false);
                    }
                    pending_select_ant_id_ = hero_ant_id_;
                }
            } else if (step_ == 1u) {
                if (!sim.grid().has_bomb_at(to_coord(tmap::kLesson5DefuseTarget))) {
                    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson5DefuseTarget));
                    sim.grid_mut().place_bomb(static_cast<uint32_t>(tmap::kLesson5DefuseTarget.x),
                                              static_cast<uint32_t>(tmap::kLesson5DefuseTarget.y),
                                              tmap::kEnemyTeam);
                }
                if (show_reset_toast || !ant_alive(find_ant(sim.get_world_state(), hero_ant_id_))) {
                    if (hero_ant_id_ == 0u || !sim.reset_unit_for_scenario(hero_ant_id_, sim::AntType::Bomber, to_coord(tmap::kLesson5BomberSpawn))) {
                        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kLesson5BomberSpawn), false);
                    }
                    pending_select_ant_id_ = hero_ant_id_;
                }
            } else {
                clear_rect_interactive(sim, tmap::kZone4ArenaRect);
                const auto* h = find_ant(sim.get_world_state(), hero_ant_id_);
                const bool need_fresh = show_reset_toast || !ant_alive(h) ||
                                        !tmap::kZone4ArenaRect.contains(tmap::TilePos{h->tile_x, h->tile_y});
                if (need_fresh) {
                    if (hero_ant_id_ != 0u) sim.remove_unit_silent(hero_ant_id_);
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kLesson5BomberSpawn), false);
                }
                pending_select_ant_id_ = hero_ant_id_;
            }
            break;

        case TutorialLessonId::SwimmerAnt:
            if (step_ == 2u) {
                pending_clear_selection_ = true;
            } else if (step_ == 3u) {
                pending_select_ant_id_ = hero_ant_id_;
            } else if (step_ == 4u) {
                clear_rect_interactive(sim, tmap::kZone6PondRect);
                if (show_reset_toast || !ant_alive(find_ant(sim.get_world_state(), hero_ant_id_))) {
                    if (hero_ant_id_ != 0u) sim.remove_unit_silent(hero_ant_id_);
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Swimmer, to_coord(tmap::kLesson7SwimTarget), false);
                }
                pending_select_ant_id_ = hero_ant_id_;
            }
            break;

        case TutorialLessonId::FireAnt:
            if (step_ == 1u) {
                if (!sim.grid().has_fire_at(to_coord(tmap::kLesson6ExtinguishTarget))) {
                    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson6ExtinguishTarget));
                    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6ExtinguishTarget.x),
                                                  static_cast<uint32_t>(tmap::kLesson6ExtinguishTarget.y),
                                                  tmap::kEnemyTeam);
                }
                if (!ant_alive(find_ant(sim.get_world_state(), hero_ant_id_))) {
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Fire, to_coord(tmap::kLesson6FireSpawn), false);
                    pending_select_ant_id_ = hero_ant_id_;
                }
            } else if (step_ == 2u) {
                clear_rect_interactive(sim, tmap::kZone5ArenaRect);
                const auto* h = find_ant(sim.get_world_state(), hero_ant_id_);
                const bool need_fresh = show_reset_toast || !ant_alive(h) ||
                                        !tmap::kZone5ArenaRect.contains(tmap::TilePos{h->tile_x, h->tile_y});
                if (need_fresh) {
                    if (hero_ant_id_ != 0u) sim.remove_unit_silent(hero_ant_id_);
                    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Fire, to_coord(tmap::kLesson6FireSpawn), false);
                }
                pending_select_ant_id_ = hero_ant_id_;
            }
            break;

        case TutorialLessonId::ThiefHeist:
            break;

        case TutorialLessonId::TacticalPings:
            setup_lesson_9_step(sim);
            break;

        default:
            break;
    }

    sim.mark_world_state_dirty();
}

// ============================================================================
// Basic Track Setup (Lessons 1-8 + Sandbox)
// ============================================================================

void TutorialDirector::setup_lesson_1_select_move(sim::SimulationEngine& sim) {
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson1WorkerStart), false);
    pending_clear_selection_ = true;
}

void TutorialDirector::setup_lesson_2_food_hatching(sim::SimulationEngine& sim) {
    lesson2_hatch_started_ = false;
    sim.set_player_eggs(tmap::kPlayerTeam, tmap::kStartingEggs);
    sim.set_player_score(tmap::kPlayerTeam, tmap::kLesson2TargetScore - static_cast<int32_t>(tmap::kFoodPointsPerUnit));
    baseline_eggs_ = sim.get_player_eggs(tmap::kPlayerTeam);
    baseline_green_score_ = static_cast<uint32_t>(std::max(0, sim.get_player_score(tmap::kPlayerTeam)));
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson1WorkerStart), false);
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_lesson_3_powerups(sim::SimulationEngine& sim) {
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson3aPowerupTile));
    sim.grid_mut().place_powerup(tmap::kLesson3aPowerupTile.x, tmap::kLesson3aPowerupTile.y, tmap::kPuTypeCombat);
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson3aWorkerSpawn), false);
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_lesson_4_combat(sim::SimulationEngine& sim) {
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Combat, to_coord(tmap::kLesson4CombatSpawn), false);
    target_enemy_id_ = sim.spawn_unit(tmap::kEnemyTeam, sim::AntType::Worker, to_coord(tmap::kLesson4EnemySpawn), false);
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_lesson_5_bomber(sim::SimulationEngine& sim) {
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson5PlantTarget));
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson5DefuseTarget));
    sim.grid_mut().place_bomb(static_cast<uint32_t>(tmap::kLesson5DefuseTarget.x),
                              static_cast<uint32_t>(tmap::kLesson5DefuseTarget.y),
                              tmap::kEnemyTeam);
    baseline_bombs_defused_ = sim.stats_manager().get_player_stats(tmap::kPlayerTeam).bombs_defused;
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Bomber, to_coord(tmap::kLesson5BomberSpawn), false);
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_lesson_6_fire(sim::SimulationEngine& sim) {
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson6IgniteTarget));
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson6ExtinguishTarget));
    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6ExtinguishTarget.x),
                                  static_cast<uint32_t>(tmap::kLesson6ExtinguishTarget.y),
                                  tmap::kEnemyTeam);
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Fire, to_coord(tmap::kLesson6FireSpawn), false);
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_lesson_7_swimmer(sim::SimulationEngine& sim) {
    sim.clear_cell_interactive_silent(to_coord(tmap::kLesson7BridgeTarget));
    lesson7_bridge_tile_ = to_coord(tmap::kLesson7BridgeTarget);
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Swimmer, to_coord(tmap::kLesson7SwimmerSpawn), false);
    for (const auto& sp : tmap::kLesson7StrandedSpawns) {
        squad_ant_ids_.push_back(sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(sp), false));
    }
    pending_select_ant_id_ = hero_ant_id_;
}

void TutorialDirector::setup_lesson_8_thief(sim::SimulationEngine& sim) {
    sim.set_player_score(tmap::kEnemyTeam, tmap::kLesson8EnemyScore);
    baseline_green_score_ = static_cast<uint32_t>(std::max(0, sim.get_player_score(tmap::kPlayerTeam)));
    hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Thief, to_coord(tmap::kLesson8ThiefSpawn), false);
    pending_select_ant_id_ = hero_ant_id_;
}

// ============================================================================
// Per-Frame Update & Basic Track Evaluators
// ============================================================================

void TutorialDirector::update(sim::SimulationEngine& sim,
                              const TutorialSelectionView& selection,
                              float dt_seconds) {
    if (!active_) return;
    last_selection_ = selection;
    const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
    step_elapsed_sec_ += dt;
    if (toast_timer_sec_ > 0.0f) {
        toast_timer_sec_ = std::max(0.0f, toast_timer_sec_ - dt);
    }

    ensure_anchor_and_clock(sim);

    if (celebrate_timer_sec_ > 0.0f) {
        celebrate_timer_sec_ -= dt;
        if (celebrate_timer_sec_ <= 0.0f) {
            celebrate_timer_sec_ = 0.0f;
            if (lesson_ == TutorialLessonId::TacticalPings) {
                graduation_mode_ = TutorialGraduationMode::BasicComplete;
                setup_lesson(sim, TutorialLessonId::GraduationSandbox, false);
                return;
            }
            if (lesson_ == TutorialLessonId::AdvFireEnemyBase) {
                graduation_mode_ = TutorialGraduationMode::AdvancedComplete;
                setup_lesson(sim, TutorialLessonId::GraduationSandbox, false);
                return;
            }
            const uint8_t next = static_cast<uint8_t>(lesson_) + 1u;
            if (next < kTutorialLessonCount) {
                setup_lesson(sim, static_cast<TutorialLessonId>(next), false);
                return;
            }
        }
        rebuild_snapshot(sim.get_world_state());
        return;
    }

    switch (lesson_) {
        case TutorialLessonId::SelectAndMove:      tick_lesson_1(sim, selection); break;
        case TutorialLessonId::FoodAndHatching:    tick_lesson_2(sim, selection); break;
        case TutorialLessonId::PowerUpMastery:     tick_lesson_3(sim, selection); break;
        case TutorialLessonId::CombatShowcase:     tick_lesson_4(sim, selection, dt); break;
        case TutorialLessonId::BomberAnt:          tick_lesson_5(sim, selection); break;
        case TutorialLessonId::FireAnt:            tick_lesson_6(sim, selection); break;
        case TutorialLessonId::SwimmerAnt:         tick_lesson_7(sim, selection); break;
        case TutorialLessonId::ThiefHeist:         tick_lesson_8(sim, selection); break;
        case TutorialLessonId::TacticalPings:      tick_lesson_9_tactical_pings(sim, dt); break;
        case TutorialLessonId::AdvWalkOverPowerUp: tick_adv_1_walk_over(sim, dt); break;
        case TutorialLessonId::AdvStandOnPowerUp:  tick_adv_2_stand_on(sim, dt); break;
        case TutorialLessonId::AdvGuideEating:     tick_adv_3_guide_eating(sim, dt); break;
        case TutorialLessonId::AdvLunchboxDup:     tick_adv_4_lunchbox_dup(sim, dt); break;
        case TutorialLessonId::AdvBombJumpFood:    tick_adv_5_bomb_jump(sim, dt); break;
        case TutorialLessonId::AdvWorkerPingPong:  tick_adv_6_ping_pong(sim, dt); break;
        case TutorialLessonId::AdvMudHumping:      tick_adv_7_mud_humping(sim, dt); break;
        case TutorialLessonId::AdvFireEnemyBase:   tick_adv_8_fire_base(sim, dt); break;
        case TutorialLessonId::GraduationSandbox:  tick_lesson_sandbox(sim, dt); break;
        case TutorialLessonId::Count:              break;
    }

    rebuild_snapshot(sim.get_world_state());
}

void TutorialDirector::tick_lesson_1(sim::SimulationEngine& sim, const TutorialSelectionView& sel) {
    const auto& world = sim.get_world_state();
    if (step_ == 0u) {
        const auto* hero = find_ant(world, hero_ant_id_);
        if (!ant_alive(hero)) {
            hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson1WorkerStart), false);
            return;
        }
        if (selection_contains(sel, hero_ant_id_)) {
            advance_step(sim, "Nice! Now click the gold waypoint to move.");
        }
    } else if (step_ == 1u) {
        const auto* hero = find_ant(world, hero_ant_id_);
        if (!ant_alive(hero)) {
            hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson1WorkerStart), false);
            pending_select_ant_id_ = hero_ant_id_;
            return;
        }
        if (chebyshev(hero->tile_x, hero->tile_y, tmap::kLesson1MoveWaypoint) <= tmap::kLesson1WaypointRadius) {
            advance_step(sim, "Great move! Now drag-box all 3 Workers.");
        }
    } else if (step_ == 2u) {
        size_t arrived = 0u;
        size_t alive = 0u;
        for (uint32_t id : squad_ant_ids_) {
            const auto* a = find_ant(world, id);
            if (!ant_alive(a)) continue;
            ++alive;
            if (chebyshev(a->tile_x, a->tile_y, tmap::kLesson1SquadRally) <= tmap::kLesson1RallyRadius) {
                ++arrived;
            }
        }
        if (alive < 3u) {
            setup_current_step(sim, true, "Respawning your Worker squad.");
            return;
        }
        if (arrived >= 3u) {
            complete_lesson(sim);
        }
    }
}

void TutorialDirector::tick_lesson_2(sim::SimulationEngine& sim, const TutorialSelectionView& sel) {
    (void)sel;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    if (!ant_alive(hero) && step_ < 2u) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker, to_coord(tmap::kLesson1WorkerStart), false);
        pending_select_ant_id_ = hero_ant_id_;
        return;
    }
    const int32_t cur_score = sim.get_player_score(tmap::kPlayerTeam);
    if (step_ == 0u) {
        if ((hero != nullptr && hero->is_holding) || cur_score >= tmap::kLesson2TargetScore) {
            if (cur_score >= tmap::kLesson2TargetScore) {
                step_ = 1u;
                advance_step(sim, "Food banked! Select your Green Anthill.");
            } else {
                advance_step(sim, "Food grabbed! Bring it back to your Green Anthill.");
            }
        }
    } else if (step_ == 1u) {
        if (cur_score >= tmap::kLesson2TargetScore) {
            advance_step(sim, "200 pts reached! Select your Green Anthill.");
        }
    } else if (step_ == 2u) {
        const auto& orders = world.hill_orders[tmap::kPlayerTeam];
        if (orders.rally.x >= 0 && orders.queue.x >= 0) {
            advance_step(sim, "Points set! Click Hatch to send a Worker to your Rally Point.");
        }
    } else if (step_ == 3u) {
        const bool hatching_now = sim.get_pending_hatch_count(tmap::kPlayerTeam) > 0u;
        if (!lesson2_hatch_started_) {
            if (hatching_now || sim.get_player_eggs(tmap::kPlayerTeam) < baseline_eggs_) {
                lesson2_hatch_started_ = true;
                show_toast("Egg incubating! Watch your Green Anthill for your new Worker to emerge...",
                           TutorialToastTone::InfoGold, 4.2f);
            }
        } else if (!hatching_now) {
            bool still_emerging = false;
            for (const auto& a : world.ants) {
                if (a.player_id == tmap::kPlayerTeam && a.hp > 0u && a.action == sim::AntUnit::kActionHatch) {
                    still_emerging = true;
                    break;
                }
            }
            if (!still_emerging) {
                advance_step(sim, "New Worker hatched! Now send your wounded Worker (2 HP) into your Anthill to heal.");
            }
        }
    } else if (step_ == 4u) {
        if (!ant_alive(hero)) {
            setup_current_step(sim, true, "Respawning wounded Worker for healing drill.");
            return;
        }
        if (hero->hp >= sim::AntUnit::MAX_HP) {
            show_toast("Healed to 10/10 HP! At 1 HP, ants auto-retreat home (overrideable anytime).",
                       TutorialToastTone::SuccessEmerald, 3.2f);
            complete_lesson(sim);
        }
    }
}

void TutorialDirector::tick_lesson_3(sim::SimulationEngine& sim, const TutorialSelectionView& sel) {
    (void)sel;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    if (!ant_alive(hero)) {
        setup_current_step(sim, true, "Respawning training ant.");
        return;
    }
    if (hero->type == sim::AntType::Combat && hero->action != sim::AntUnit::kActionGetPow) {
        show_toast("Morphed to Combat Ant!", TutorialToastTone::SuccessEmerald, 2.6f);
        complete_lesson(sim);
    }
}

void TutorialDirector::tick_lesson_4(sim::SimulationEngine& sim, const TutorialSelectionView& sel, float dt_seconds) {
    (void)sel;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    const auto* enemy = find_ant(world, target_enemy_id_);

    if (step_ == 0u) {
        // 4a (#109): 1-punch 4-tile launch straight over 3 dry pier tiles into {40,7} deep water!
        // Hold camera parked on the pier for 2.5 s (50 ticks) on splash so players watch the full drown KO.
        if (step_dwell_timer_sec_ > 0.0f) {
            step_dwell_timer_sec_ -= dt_seconds;
            if (step_dwell_timer_sec_ <= 1e-4f) {
                step_dwell_timer_sec_ = 0.0f;
                ++step_;
                step_elapsed_sec_ = 0.0f;
                softlock_delay_sec_ = 0.0f;
                saw_cant_go_on_hero_ = false;
                saw_lesson4_mid_punch_ = false;
                saw_lunchbox_dropped_ = false;
                saw_enemy_drowned_ = false;
                show_toast("Next: KO the food carrier & retrieve its dropped lunchbox!", TutorialToastTone::InfoGold, 3.0f);
                setup_current_step(sim, false, nullptr);
            }
            return;
        }
        if (saw_enemy_drowned_ || enemy == nullptr || enemy->hp == 0u ||
            enemy->is_drowning || enemy->action == sim::AntUnit::kActionDrown ||
            enemy->action == sim::AntUnit::kActionDeath) {
            step_dwell_timer_sec_ = 2.5f;
            emit_sfx(TutorialSfx::StepComplete);
            show_toast("Splash! 4-tile drown KO!", TutorialToastTone::SuccessEmerald, 2.8f);
            return;
        }
        if (!ant_alive(hero)) {
            setup_current_step(sim, true, "Respawning Combat Ant on the pier.");
            return;
        }
        const bool enemy_idle = (enemy->state == sim::UnitState::Idle || enemy->state == sim::UnitState::GuardIdle);
        if (enemy->tile_x < 34 && enemy_idle) {
            softlock_delay_sec_ += dt_seconds;
            if (softlock_delay_sec_ >= 1.2f) {
                setup_current_step(sim, true, "Attack from the West side to launch Red East across the pier into water!");
            }
        } else {
            softlock_delay_sec_ = 0.0f;
        }
        return;
    }

    // 4b: Kill 2-HP food-carrying Red Worker on open Grass -> retrieve dropped 50-pt lunchbox -> bank at Green Hill!
    const uint32_t cur_score = static_cast<uint32_t>(std::max(0, sim.get_player_score(tmap::kPlayerTeam)));
    if (cur_score < baseline_green_score_) {
        baseline_green_score_ = cur_score;
    }
    if (cur_score >= baseline_green_score_ + static_cast<uint32_t>(tmap::kLesson4bLunchboxPoints)) {
        show_toast("Dropped lunchbox banked (+50 pts)!", TutorialToastTone::SuccessEmerald, 2.8f);
        complete_lesson(sim);
        return;
    }
    if (!ant_alive(hero)) {
        setup_current_step(sim, true, "Respawning Combat Ant for dropped-food drill.");
        return;
    }

    const bool enemy_alive = ant_alive(enemy);
    if (!enemy_alive) {
        if (hero->is_holding) {
            if (!saw_lesson4_mid_punch_) {
                saw_lesson4_mid_punch_ = true;
                emit_sfx(TutorialSfx::StepComplete);
                show_toast("Lunchbox picked up! Bring it to your Green Anthill for +50 pts.", TutorialToastTone::SuccessEmerald, 3.0f);
            }
            return;
        }
        sim::TileCoord lb{};
        const tmap::TileRect full_map{0, 1,
                                      static_cast<int32_t>(sim.grid().width()) - 1,
                                      static_cast<int32_t>(sim.grid().height()) - 1};
        if (find_lunchbox_in_rect(sim, full_map, lb)) {
            dropped_lunchbox_tile_ = lb;
            if (!saw_lunchbox_dropped_) {
                saw_lunchbox_dropped_ = true;
                emit_sfx(TutorialSfx::StepComplete);
                show_toast("Enemy dropped a 50-pt lunchbox! Left-Click it to haul it home.", TutorialToastTone::SuccessEmerald, 3.0f);
            }
            softlock_delay_sec_ = 0.0f;
        } else if (enemy == nullptr && !saw_lunchbox_dropped_) {
            // Wait until Red's death animation completely finishes & removes Red from world.ants before ever counting
            // fallback time (3.0 s / 60 ticks) — guarantees zero duplicate lunchboxes alongside the real dropped one!
            softlock_delay_sec_ += dt_seconds;
            if (softlock_delay_sec_ >= 3.0f) {
                sim.drop_lunchbox_for_scenario(to_coord(tmap::kLesson4bEnemyCarrierSpawn), tmap::kLesson4bLunchboxPoints);
                dropped_lunchbox_tile_ = to_coord(tmap::kLesson4bEnemyCarrierSpawn);
                saw_lunchbox_dropped_ = true;
                softlock_delay_sec_ = 0.0f;
            }
        } else {
            softlock_delay_sec_ = 0.0f;
        }
    }
}

void TutorialDirector::evaluate_paint_step(sim::SimulationEngine& sim,
                                           const TutorialSelectionView& sel,
                                           sim::GroupSpecialKind expected_kind,
                                           int32_t placed_count,
                                           uint8_t target_mask,
                                           int32_t min_complete,
                                           int32_t box_cap,
                                           const char* path_queue_toast,
                                           const char* box_queue_toast,
                                           const char* single_tip_toast) {
    if (sel.special_painting && sel.special_paint_preview_count >= 2u &&
        sel.special_paint_shape == sim::PaintShape::FilledRect) {
        saw_box_preview_ = true;
    }
    const bool multi_queued = (sel.special_queue_kind == expected_kind && sel.special_queue_tile_count >= 2u);
    if (multi_queued && !saw_multi_tile_paint_) {
        saw_multi_tile_paint_ = true;
        if (saw_box_preview_) saw_multi_tile_box_ = true;
        emit_sfx(TutorialSfx::StepComplete);
        show_toast(saw_multi_tile_box_ ? box_queue_toast : path_queue_toast, TutorialToastTone::SuccessEmerald, 3.6f);
    }
    paint_step_progress_ = static_cast<uint8_t>(std::clamp<int32_t>(placed_count, 0, 255));
    paint_target_mask_ = target_mask;
    if (placed_count >= 1 && placed_count < min_complete && !saw_multi_tile_paint_ &&
        !warned_single_tile_paint_ && !sel.special_painting && sel.special_queue_tile_count <= 1u) {
        warned_single_tile_paint_ = true;
        show_toast(single_tip_toast, TutorialToastTone::InfoGold, 3.6f);
    }
    const bool done = (placed_count >= box_cap) ||
                      (placed_count >= min_complete && sel.special_queue_tile_count == 0u && !sel.special_painting);
    if (done) {
        complete_lesson(sim);
    }
}

void TutorialDirector::tick_lesson_5(sim::SimulationEngine& sim, const TutorialSelectionView& sel) {
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);

    if (!ant_alive(hero) || saw_bomb_detonated_ || hero->action == sim::AntUnit::kActionBlast) {
        const char* msg = (step_ == 2u)
            ? "Boom! Paint bombs on open grass with Hold Right-Drag or Shift+Right-Drag."
            : "Boom! Click the Red bomb with your Bomber to defuse it safely.";
        setup_current_step(sim, true, msg);
        return;
    }
    if (step_ == 0u) {
        bool planted = false;
        for (int32_t y = tmap::kZone4ArenaRect.y0; y <= tmap::kZone4ArenaRect.y1 && !planted; ++y) {
            for (int32_t x = tmap::kZone4ArenaRect.x0; x <= tmap::kZone4ArenaRect.x1; ++x) {
                const auto& c = sim.grid().get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                if (c.has_bomb() && c.interactive_owner == tmap::kPlayerTeam) {
                    planted = true;
                    break;
                }
            }
        }
        if (planted) {
            advance_step(sim, "Bomb planted! Now defuse the enemy Red bomb.");
        }
    } else if (step_ == 1u) {
        const bool defused_confirmed = saw_bomb_defused_ ||
                                       (sim.stats_manager().get_player_stats(tmap::kPlayerTeam).bombs_defused > baseline_bombs_defused_);
        if (!sim.grid().has_bomb_at(to_coord(tmap::kLesson5DefuseTarget))) {
            if (defused_confirmed) {
                advance_step(sim, "Bomb defused! Now paint multiple bombs with Hold Right-Drag or Shift+Right-Drag.");
            } else {
                setup_current_step(sim, true, "Boom! Click the Red bomb with your Bomber to defuse it safely.");
            }
        }
    } else {
        int32_t bombs = 0;
        for (int32_t y = tmap::kZone4ArenaRect.y0; y <= tmap::kZone4ArenaRect.y1; ++y) {
            for (int32_t x = tmap::kZone4ArenaRect.x0; x <= tmap::kZone4ArenaRect.x1; ++x) {
                const auto& c = sim.grid().get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                if (c.has_bomb() && c.interactive_owner == tmap::kPlayerTeam) ++bombs;
            }
        }
        uint8_t mask = 0u;
        for (size_t i = 0; i < tmap::kLesson5PaintTargets.size(); ++i) {
            const auto& c = sim.grid().get_cell(to_coord(tmap::kLesson5PaintTargets[i]));
            if (c.has_bomb() && c.interactive_owner == tmap::kPlayerTeam) mask = static_cast<uint8_t>(mask | (1u << i));
        }
        evaluate_paint_step(sim, sel, sim::GroupSpecialKind::BomberPlant, bombs, mask,
                            tmap::kLesson5PaintMinBombs, static_cast<int32_t>(tmap::kLesson5PaintTargets.size()),
                            "Multi-tile bomb plan queued! Ctrl+Right adds/erases; Ctrl+Left promotes next.",
                            "Filled bomb box queued! Your Bomber peels from the back so it never traps itself!",
                            "Tip: Hold Right-Click & Drag (or Shift+Right-Drag / Ctrl+Right-Click) to paint multiple bombs!");
    }
}

void TutorialDirector::tick_lesson_6(sim::SimulationEngine& sim, const TutorialSelectionView& sel) {
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    if (!ant_alive(hero)) {
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Fire, to_coord(tmap::kLesson6FireSpawn), false);
        pending_select_ant_id_ = hero_ant_id_;
        show_toast("Fire Ant respawned.", TutorialToastTone::WarnCrimson, 2.2f);
        return;
    }

    if (step_ == 0u) {
        bool ignited = false;
        for (int32_t y = tmap::kZone5ArenaRect.y0; y <= tmap::kZone5ArenaRect.y1 && !ignited; ++y) {
            for (int32_t x = tmap::kZone5ArenaRect.x0; x <= tmap::kZone5ArenaRect.x1; ++x) {
                if (x == tmap::kLesson6ExtinguishTarget.x && y == tmap::kLesson6ExtinguishTarget.y) continue;
                if (sim.grid().has_fire_at(sim::TileCoord{x, y})) {
                    ignited = true;
                    break;
                }
            }
        }
        if (ignited) {
            advance_step(sim, "Firewall lit! Now Right-Click the highlighted flame to extinguish it.");
        }
    } else if (step_ == 1u) {
        if (!sim.grid().has_fire_at(to_coord(tmap::kLesson6ExtinguishTarget))) {
            advance_step(sim, "Firewall cleared! Now Hold Right-Click & Drag to paint a 3-tile firewall.");
        }
    } else {
        int32_t fires = 0;
        for (int32_t y = tmap::kZone5ArenaRect.y0; y <= tmap::kZone5ArenaRect.y1; ++y) {
            for (int32_t x = tmap::kZone5ArenaRect.x0; x <= tmap::kZone5ArenaRect.x1; ++x) {
                if (sim.grid().has_fire_at(sim::TileCoord{x, y})) ++fires;
            }
        }
        uint8_t mask = 0u;
        for (size_t i = 0; i < tmap::kLesson6PaintTargets.size(); ++i) {
            if (sim.grid().has_fire_at(to_coord(tmap::kLesson6PaintTargets[i]))) mask = static_cast<uint8_t>(mask | (1u << i));
        }
        evaluate_paint_step(sim, sel, sim::GroupSpecialKind::FireIgnite, fires, mask,
                            tmap::kLesson6PaintMinFires, 4,
                            "Firewall line queued! Ctrl+Right adds/erases tiles; Ctrl+Left promotes next.",
                            "Filled fire box queued! Right-Drag over flames extinguishes multiple tiles too!",
                            "Tip: Hold Right-Click & Drag (or Shift+Right-Drag / Ctrl+Right-Click) to paint multiple flames!");
    }
}

void TutorialDirector::tick_lesson_7(sim::SimulationEngine& sim, const TutorialSelectionView& sel) {
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    if (!ant_alive(hero)) {
        const tmap::TilePos sp = (step_ >= 1u) ? tmap::kLesson7SwimTarget : tmap::kLesson7SwimmerSpawn;
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Swimmer, to_coord(sp), false);
        pending_select_ant_id_ = hero_ant_id_;
        show_toast("Swimmer respawned.", TutorialToastTone::WarnCrimson, 2.2f);
        return;
    }

    if (step_ <= 2u) {
        if (squad_ant_ids_.size() < tmap::kLesson7StrandedSpawns.size()) {
            squad_ant_ids_.resize(tmap::kLesson7StrandedSpawns.size(), 0u);
        }
        for (size_t i = 0; i < tmap::kLesson7StrandedSpawns.size(); ++i) {
            if (!ant_alive(find_ant(world, squad_ant_ids_[i]))) {
                squad_ant_ids_[i] = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Worker,
                                                   to_coord(tmap::kLesson7StrandedSpawns[i]), false);
            }
        }
    }

    if (step_ == 0u) {
        if (chebyshev(hero->tile_x, hero->tile_y, tmap::kLesson7SwimTarget) <= tmap::kLesson7SwimRadius) {
            advance_step(sim, "Reached the island! Right-Click the West water gap to build a bridge.");
        }
    } else if (step_ == 1u) {
        bool built = sim.grid().get_cell(to_coord(tmap::kLesson7BridgeTarget)).has_completed_bridge();
        if (built) {
            lesson7_bridge_tile_ = to_coord(tmap::kLesson7BridgeTarget);
        } else {
            for (int32_t y = tmap::kZone6IslandRect.y0; y <= tmap::kZone6IslandRect.y1 && !built; ++y) {
                const sim::TileCoord tc{tmap::kLesson7BridgeTarget.x, y};
                if (sim.grid().get_cell(tc).has_completed_bridge()) {
                    built = true;
                    lesson7_bridge_tile_ = tc;
                }
            }
        }
        if (built) {
            saw_bridge_completed_ = true;
            advance_step(sim, "Bridge ready! Select the 2 island Workers and march them West to safety.");
        }
    } else if (step_ == 2u) {
        size_t rescued = 0u;
        for (uint32_t id : squad_ant_ids_) {
            const auto* a = find_ant(world, id);
            if (!ant_alive(a)) continue;
            if (a->tile_x <= 33 || chebyshev(a->tile_x, a->tile_y, tmap::kLesson7RescueBeacon) <= tmap::kLesson7RescueRadius) {
                ++rescued;
            }
        }
        if (rescued >= tmap::kLesson7StrandedSpawns.size()) {
            advance_step(sim, "Both Workers rescued! Now Right-Click your bridge to demolish it.");
        } else if (!sim.grid().get_cell(lesson7_bridge_tile_).has_completed_bridge()) {
            step_ = 1u;
            show_toast("Bridge removed early! Rebuild it at the West gap so your Workers can cross.", TutorialToastTone::WarnCrimson, 3.0f);
            emit_sfx(TutorialSfx::ToastWarn);
        }
    } else if (step_ == 3u) {
        bool any_bridge = false;
        for (int32_t y = tmap::kZone6PondRect.y0; y <= tmap::kZone6PondRect.y1 && !any_bridge; ++y) {
            for (int32_t x = tmap::kZone6PondRect.x0; x <= tmap::kZone6PondRect.x1; ++x) {
                if (sim.grid().has_bridge_at(sim::TileCoord{x, y})) {
                    any_bridge = true;
                    break;
                }
            }
        }
        if (!any_bridge) {
            advance_step(sim, "Bridge demolished! Now Hold Right-Click & Drag across the 2 North water tiles.");
        }
    } else {
        int32_t bridges = 0;
        for (int32_t y = tmap::kZone6PondRect.y0; y <= tmap::kZone6PondRect.y1; ++y) {
            for (int32_t x = tmap::kZone6PondRect.x0; x <= tmap::kZone6PondRect.x1; ++x) {
                if (sim.grid().get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y)).has_completed_bridge()) ++bridges;
            }
        }
        uint8_t mask = 0u;
        for (size_t i = 0; i < tmap::kLesson7PaintTargets.size(); ++i) {
            if (sim.grid().get_cell(to_coord(tmap::kLesson7PaintTargets[i])).has_completed_bridge()) {
                mask = static_cast<uint8_t>(mask | (1u << i));
            }
        }
        evaluate_paint_step(sim, sel, sim::GroupSpecialKind::SwimmerBuild, bridges, mask,
                            tmap::kLesson7PaintMinBridges, tmap::kLesson7PaintMinBridges,
                            "Multi-tile bridge queued! Your Swimmer builds shore-first across the water.",
                            "Multi-tile bridge box queued! Your Swimmer builds shore-first across the water.",
                            "Tip: Hold Right-Click & Drag (or Shift+Right-Drag / Ctrl+Right-Click) to paint multiple water tiles!");
    }
}

void TutorialDirector::tick_lesson_8(sim::SimulationEngine& sim, const TutorialSelectionView& sel) {
    (void)sel;
    const auto& world = sim.get_world_state();
    const auto* hero = find_ant(world, hero_ant_id_);
    const uint32_t cur_score = static_cast<uint32_t>(std::max(0, sim.get_player_score(tmap::kPlayerTeam)));
    if (cur_score < baseline_green_score_) {
        baseline_green_score_ = cur_score;
    }

    if (cur_score >= baseline_green_score_ + static_cast<uint32_t>(tmap::kLesson8StealAmount)) {
        show_toast("Heist complete! +50 stolen points banked!", TutorialToastTone::SuccessEmerald, 3.0f);
        complete_lesson(sim);
        return;
    }

    if (!ant_alive(hero)) {
        sim.set_player_score(tmap::kEnemyTeam, tmap::kLesson8EnemyScore);
        hero_ant_id_ = sim.spawn_unit(tmap::kPlayerTeam, sim::AntType::Thief, to_coord(tmap::kLesson8ThiefSpawn), false);
        pending_select_ant_id_ = hero_ant_id_;
        step_ = 0u;
        show_toast("Thief respawned — raid the Red Anthill bottlecap!", TutorialToastTone::WarnCrimson, 2.8f);
        return;
    }

    if (step_ == 0u) {
        if (hero->is_holding || saw_thief_stole_) {
            advance_step(sim, "Loot stolen! Bring the lunchbox back to your Green Anthill.");
        }
    }
}

}  // namespace ants::app
