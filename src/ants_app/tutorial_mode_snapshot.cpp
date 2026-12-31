// Snapshot & 3D world beacon builder for two-track Interactive Tutorial Mode (Basic 8 + Advanced 6 + Sandbox).
// Split from tutorial_mode.cpp to keep every source file compact and well below size limits.

#include "ants_app/tutorial_mode.hpp"

#include "ants_app/hotkeys.hpp"
#include "ants_app/tutorial_map_layout.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace ants::app {

namespace tmap = ants::tutorial_map;

namespace {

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

bool selection_has(const TutorialSelectionView& sel, uint32_t id) noexcept {
    for (uint32_t sid : sel.selected_ant_ids) {
        if (sid == id) return true;
    }
    return false;
}

render3d::TutorialBeacon3D make_beacon_at(float tx,
                                          float ty,
                                          render3d::TutorialBeaconStyle style,
                                          float radius = 0.66f,
                                          bool pillar = true,
                                          uint8_t step_num = 0u,
                                          std::string label = {}) {
    render3d::TutorialBeacon3D b{};
    b.tile_x = tx;
    b.tile_y = ty;
    b.radius = radius;
    b.style = style;
    b.pillar = pillar;
    b.step_number = step_num;
    b.label = std::move(label);
    return b;
}

render3d::TutorialBeacon3D make_beacon(tmap::TilePos p,
                                       render3d::TutorialBeaconStyle style,
                                       float radius = 0.66f,
                                       bool pillar = true,
                                       uint8_t step_num = 0u,
                                       std::string label = {}) {
    return make_beacon_at(static_cast<float>(p.x) + 0.5f, static_cast<float>(p.y) + 0.5f,
                          style, radius, pillar, step_num, std::move(label));
}

}  // namespace

// ============================================================================
// TutorialHintFormatter & Lesson Catalog
// ============================================================================

const char* TutorialHintFormatter::select_unit() const noexcept {
    switch (scheme_) {
        case TutorialControlScheme::Authentic1998: return "Left-Click";
    }
    return "Left-Click";
}

const char* TutorialHintFormatter::box_select() const noexcept {
    switch (scheme_) {
        case TutorialControlScheme::Authentic1998: return "Left-Drag";
    }
    return "Left-Drag";
}

const char* TutorialHintFormatter::move_order() const noexcept {
    switch (scheme_) {
        case TutorialControlScheme::Authentic1998: return "Left / Right-Click";
    }
    return "Left / Right-Click";
}

const char* TutorialHintFormatter::harvest_order() const noexcept {
    switch (scheme_) {
        case TutorialControlScheme::Authentic1998: return "Left-Click Food";
    }
    return "Left-Click Food";
}

const char* TutorialHintFormatter::attack_order() const noexcept {
    switch (scheme_) {
        case TutorialControlScheme::Authentic1998: return "Left / Right-Click";
    }
    return "Left / Right-Click";
}

const char* TutorialHintFormatter::special_order() const noexcept {
    switch (scheme_) {
        case TutorialControlScheme::Authentic1998: return "Right-Click";
    }
    return "Right-Click";
}

const char* TutorialHintFormatter::paint_drag() const noexcept { return "Hold Right-Drag"; }
const char* TutorialHintFormatter::paint_box() const noexcept { return "Shift + Right-Drag"; }
const char* TutorialHintFormatter::paint_edit() const noexcept { return "Ctrl + Right-Click/Drag"; }
const char* TutorialHintFormatter::paint_promote() const noexcept { return "Ctrl + Left-Click"; }

std::string TutorialHintFormatter::home_hill_key() const {
    const HotkeyMap& hk = (hotkeys_ != nullptr) ? *hotkeys_ : HotkeyMap::defaults();
    return hk.formatted(HotkeyAction::HomeHill);
}

std::string TutorialHintFormatter::select_hill() const {
    return std::string("Click Hill / ") + home_hill_key();
}

std::string TutorialHintFormatter::stop_order() const {
    const HotkeyMap& hk = (hotkeys_ != nullptr) ? *hotkeys_ : HotkeyMap::defaults();
    return hk.formatted(HotkeyAction::Stop);
}

std::string TutorialHintFormatter::health_marks_key() const {
    const HotkeyMap& hk = (hotkeys_ != nullptr) ? *hotkeys_ : HotkeyMap::defaults();
    return hk.formatted(HotkeyAction::HealthMarks);
}

std::string TutorialHintFormatter::quick_ping_key() const {
    const HotkeyMap& hk = (hotkeys_ != nullptr) ? *hotkeys_ : HotkeyMap::defaults();
    return hk.formatted(HotkeyAction::QuickPing);
}

std::string TutorialHintFormatter::ping_wheel_key() const {
    return std::string("Alt / ") + quick_ping_key() + " + Click";
}

const char* TutorialHintFormatter::deselect_key() const noexcept {
    switch (scheme_) {
        case TutorialControlScheme::Authentic1998: return "Esc";
    }
    return "Esc";
}

const std::array<TutorialLessonMeta, kTutorialLessonCount>& tutorial_lesson_catalog() noexcept {
    static const std::array<TutorialLessonMeta, kTutorialLessonCount> kCatalog = {{
        // Basic Track (9 core lessons)
        {TutorialLessonId::SelectAndMove,     TutorialTrack::Basic,    0u, "1. Select & Move",        "Click, waypoint, drag-box squad"},
        {TutorialLessonId::FoodAndHatching,   TutorialTrack::Basic,    1u, "2. Food, Hatch & Heal",   "Harvest, hatch & anthill healing"},
        {TutorialLessonId::PowerUpMastery,    TutorialTrack::Basic,    2u, "3. Pick Up Power-Ups",    "Morph Worker into Combat Ant"},
        {TutorialLessonId::CombatShowcase,    TutorialTrack::Basic,    3u, "4. Combat & Dropped Food","1-punch pier KO & dropped lunchbox"},
        {TutorialLessonId::BomberAnt,         TutorialTrack::Basic,    4u, "5. Bomber Ant",           "Plant, defuse & paint bomb fields"},
        {TutorialLessonId::FireAnt,           TutorialTrack::Basic,    5u, "6. Fire Ant",             "Ignite, extinguish & paint walls"},
        {TutorialLessonId::SwimmerAnt,        TutorialTrack::Basic,    6u, "7. Swimmer Rescue",       "Swim, bridge, rescue & paint bridges"},
        {TutorialLessonId::ThiefHeist,        TutorialTrack::Basic,    7u, "8. Thief Heist",          "Raid enemy anthill for +50 pts"},
        {TutorialLessonId::TacticalPings,     TutorialTrack::Basic,    8u, "9. Teammate Pings",       "Danger, Assist & Attack wheel"},
        // Advanced Tech Track (8 pro 1998 drills)
        {TutorialLessonId::AdvWalkOverPowerUp,TutorialTrack::Advanced, 0u, "1. Walk Over Power-Ups",  "Chain clicks across 3 mud PUs"},
        {TutorialLessonId::AdvStandOnPowerUp, TutorialTrack::Advanced, 1u, "2. Stand On Power-Up",    "Lock a PU via unreachable click"},
        {TutorialLessonId::AdvGuideEating,    TutorialTrack::Advanced, 2u, "3. Guide Ants to Eat",    "3v3 doorstep-guiding race to 300"},
        {TutorialLessonId::AdvLunchboxDup,    TutorialTrack::Advanced, 3u, "4. Lunchbox Duplication", "Line up 4 ants & grab together"},
        {TutorialLessonId::AdvBombJumpFood,   TutorialTrack::Advanced, 4u, "5. Islands Bomb-Jump",    "Shift-Drag food round-trip & duds"},
        {TutorialLessonId::AdvWorkerPingPong, TutorialTrack::Advanced, 5u, "6. 2v1 Worker Ping-Pong", "10-hit bounce volley KO"},
        {TutorialLessonId::AdvMudHumping,     TutorialTrack::Advanced, 6u, "7. Mud Humping",          "Thief alternating-click mud chase"},
        {TutorialLessonId::AdvFireEnemyBase,  TutorialTrack::Advanced, 7u, "8. Fire In Enemy Base",   "Seal 8-tile gate ring + SW corner"},
        // Free-Practice Sandbox
        {TutorialLessonId::GraduationSandbox, TutorialTrack::Sandbox,  0u, "Free-Practice Sandbox",   "All 6 classes + Immortal Dummy"},
    }};
    return kCatalog;
}

TutorialTrack tutorial_lesson_track(TutorialLessonId id) noexcept {
    const uint8_t idx = static_cast<uint8_t>(id);
    if (idx < kBasicLessonCount) return TutorialTrack::Basic;
    if (idx < kAdvancedFirstIndex + kAdvancedLessonCount) return TutorialTrack::Advanced;
    return TutorialTrack::Sandbox;
}

void TutorialDirector::rebuild_snapshot(const sim::WorldState& world) {
    using render3d::TutorialBeaconStyle;

    TutorialHudSnapshot s{};
    const auto& cat = tutorial_lesson_catalog();
    const uint8_t lidx = static_cast<uint8_t>(lesson_);
    s.active = active_;
    s.lesson = lesson_;
    s.track = tutorial_lesson_track(lesson_);
    s.lesson_index = lidx;
    s.lesson_count = kTutorialLessonCount;
    s.track_lesson_index = (lidx < kTutorialLessonCount) ? cat[lidx].track_index : 0u;
    s.track_lesson_count = (s.track == TutorialTrack::Basic)
        ? kBasicLessonCount
        : (s.track == TutorialTrack::Advanced ? kAdvancedLessonCount : 1u);
    s.step_index = step_;
    s.completed_mask = completed_mask_;
    s.is_sandbox = is_sandbox();
    s.basic_graduated = is_basic_graduated();
    s.advanced_graduated = is_advanced_graduated();
    s.graduated = s.basic_graduated || s.advanced_graduated;
    s.graduation_mode = graduation_mode_;
    s.celebrating = celebrate_timer_sec_ > 0.0f;

    s.toast_text = toast_text_;
    s.toast_tone = toast_tone_;
    if (toast_timer_sec_ > 0.0f) {
        const float fade_out = std::clamp(toast_timer_sec_ / 0.45f, 0.0f, 1.0f);
        const float elapsed = toast_duration_sec_ - toast_timer_sec_;
        const float fade_in = std::clamp(elapsed / 0.14f, 0.0f, 1.0f);
        s.toast_alpha = std::min(fade_in, fade_out);
    }

    auto set_primary_at = [&](float tx, float ty, std::string lbl = {}) {
        s.has_primary_beacon = true;
        s.primary_beacon_tx = tx;
        s.primary_beacon_ty = ty;
        s.primary_beacon_label = std::move(lbl);
    };
    auto set_primary = [&](tmap::TilePos p, std::string lbl = {}) {
        set_primary_at(static_cast<float>(p.x) + 0.5f, static_cast<float>(p.y) + 0.5f, std::move(lbl));
    };

    switch (lesson_) {
        // ====================================================================
        // BASIC TRACK (8 Core Lessons)
        // ====================================================================
        case TutorialLessonId::SelectAndMove: {
            s.step_count = 3u;
            s.title = "Select & Move";
            if (step_ == 0u) {
                s.objective = "Left-Click your glowing Green Worker ant to select it.";
                s.chips.push_back({hints_.select_unit(), "Select your ant"});
                if (const auto* h = find_ant(world, hero_ant_id_)) {
                    const tmap::TilePos p{h->tile_x, h->tile_y};
                    s.beacons.push_back(make_beacon(p, TutorialBeaconStyle::PrimaryGold, 0.65f, true, 1u, "Select"));
                    set_primary(p);
                }
            } else if (step_ == 1u) {
                s.objective = "Click the golden waypoint to march your Worker there.";
                s.chips.push_back({hints_.move_order(), "Move to waypoint"});
                s.beacons.push_back(make_beacon(tmap::kLesson1MoveWaypoint, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 0u, "Move here"));
                set_primary(tmap::kLesson1MoveWaypoint);
            } else {
                size_t selected_squad = 0u;
                int32_t min_x = 999, min_y = 999, max_x = -1, max_y = -1;
                for (uint32_t id : squad_ant_ids_) {
                    const auto* a = find_ant(world, id);
                    if (!ant_alive(a)) continue;
                    if (selection_has(last_selection_, id)) ++selected_squad;
                    min_x = std::min(min_x, a->tile_x);
                    min_y = std::min(min_y, a->tile_y);
                    max_x = std::max(max_x, a->tile_x);
                    max_y = std::max(max_y, a->tile_y);
                }
                if (selected_squad < 3u && !s.celebrating) {
                    s.objective = "Click empty ground beside your 3 Workers, hold Left-Click, drag a box around all 3, then release.";
                    s.chips.push_back({"Click & Hold", "Drag Box -> Release"});
                    if (max_x >= min_x) {
                        s.marquee_guide = TutorialMarqueeGuide{true, min_x, min_y, max_x, max_y, "Click & Hold -> Drag -> Release"};
                    }
                    s.beacons.push_back(make_beacon(tmap::kLesson1SquadSpawns[1], TutorialBeaconStyle::ChainCyan, 1.15f, false, 1u, "Box Select"));
                    s.beacons.push_back(make_beacon(tmap::kLesson1SquadRally, TutorialBeaconStyle::PrimaryGold, 1.20f, true, 2u, "Rally"));
                } else {
                    s.objective = "Great! Now Left-Click the glowing Rally beacon to march the whole squad together.";
                    s.chips.push_back({"Left-Click", "March squad to Rally"});
                    s.beacons.push_back(make_beacon(tmap::kLesson1SquadRally, TutorialBeaconStyle::PrimaryGold, 1.20f, true, 0u, "Rally Here"));
                }
                set_primary(tmap::kLesson1SquadRally);
            }
            break;
        }

        case TutorialLessonId::FoodAndHatching: {
            s.step_count = 5u;
            s.title = "Food, Hatch & Heal";
            if (step_ == 0u) {
                s.objective = "Left-Click the Pretzel to grab food and bring it back to your Green Anthill.";
                s.chips.push_back({hints_.harvest_order(), "Harvest food"});
                // 2x2 Pretzel {11..12, 5..6} renders centered at (anchor.x, anchor.y) = (12.0, 6.0) in 3D world space.
                const float fx = static_cast<float>(tmap::kLesson2FoodAnchor.x);
                const float fy = static_cast<float>(tmap::kLesson2FoodAnchor.y);
                s.beacons.push_back(make_beacon_at(fx, fy, TutorialBeaconStyle::PrimaryGold, 1.28f, true, 1u, "Food"));
                set_primary_at(fx, fy, "Food");
            } else if (step_ == 1u) {
                s.objective = "Carry the food into your Green Anthill to bank +50 pts (200 total).";
                s.chips.push_back({hints_.move_order(), "Return to Anthill"});
                s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::PrimaryGold, 1.10f, true, 2u, "Green Hill"));
                set_primary(tmap::kGreenHillEntrance);
            } else if (step_ == 2u) {
                const bool rally = world.hill_orders[tmap::kPlayerTeam].rally.x >= 0;
                s.objective = rally
                    ? "With your Anthill selected, Shift + Right-Click near it to set the Base Queue."
                    : "Select your Green Anthill. Right-Click ground, food or the minimap to set a Rally Point.";
                s.tip = rally ? "Returning ants wait here when the entrance is busy."
                              : "Newly hatched ants head to your Rally Point.";
                s.chips.push_back({hints_.select_hill(), rally ? "Base Queue" : "Rally Point"});
                s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::PrimaryGold, 1.1f, true, 3u, "Green Hill"));
                set_primary(tmap::kGreenHillEntrance);
            } else if (step_ == 3u) {
                if (lesson2_hatch_started_) {
                    s.objective = "Egg incubating... Watch your Green Anthill as your new Worker emerges!";
                    s.tip = "Each egg takes 8s to hatch; you can only incubate one egg at a time.";
                    s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::CompleteEmerald, 1.15f, false, 0u, "Hatching..."));
                } else {
                    s.objective = "Select your Green Anthill and click Hatch at the bottom card.";
                    s.tip = "Hatching spends 1 egg + up to 200 pts for a new Worker in 8s.";
                    s.chips.push_back({hints_.select_hill(), "Open hill -> Hatch"});
                    s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::CompleteEmerald, 1.15f, true, 4u, "Hatch Egg"));
                }
                set_primary(tmap::kGreenHillEntrance);
            } else {
                s.objective = "Send your wounded Worker (2 HP) into your Green Anthill to heal to 10 HP! At 1 HP, ants auto-retreat home (overrideable).";
                s.tip = "Anthills are the ONLY way to heal (not Power-Ups; closed in 187). Press " + hints_.health_marks_key() + " for Green/Amber/Red HP bars.";
                s.chips.push_back({hints_.move_order(), "Enter Anthill -> 10 HP"});
                s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::CompleteEmerald, 1.12f, true, 5u, "Heal 10 HP"));
                if (const auto* h = find_ant(world, hero_ant_id_)) {
                    if (ant_alive(h)) {
                        s.beacons.push_back(make_beacon(tmap::TilePos{h->tile_x, h->tile_y}, TutorialBeaconStyle::AlertCrimson, 0.58f, false, 0u, "2 HP"));
                    }
                }
                set_primary(tmap::kGreenHillEntrance, "Heal at Green Hill");
            }
            break;
        }

        case TutorialLessonId::PowerUpMastery: {
            s.step_count = 1u;
            s.title = "Pick Up Power-Ups";
            s.objective = "Click the Combat Power-Up to morph your Worker into a Combat Ant.";
            s.tip = "Power-Ups morph ants whenever they stop on top (Advanced teaches Walk-Over & Stand-On!).";
            s.chips.push_back({hints_.move_order(), "Pick up & morph"});
            s.beacons.push_back(make_beacon(tmap::kLesson3aPowerupTile, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 1u, "Combat PU"));
            set_primary(tmap::kLesson3aPowerupTile);
            break;
        }

        case TutorialLessonId::CombatShowcase: {
            s.step_count = 2u;
            s.title = "Combat & Dropped Food";
            if (step_ == 0u) {
                if (step_dwell_timer_sec_ > 0.0f) {
                    s.objective = "Splash! 4-tile knockback sent Red straight into deep water!";
                    s.tip = "Moving to the dropped-lunchbox drill next...";
                    s.beacons.push_back(make_beacon(tmap::kLesson4WaterSplashTile, TutorialBeaconStyle::CompleteEmerald, 0.76f, false, 0u, "Splash KO!"));
                    set_primary(tmap::kLesson4WaterSplashTile);
                } else {
                    s.objective = "Attack Red on the pier — 1 punch launches enemies 4 tiles over dry ground straight into deep water!";
                    s.tip = "Each punch throws enemies 4 tiles; idle Combat Ants auto-engage within 3 tiles.";
                    s.chips.push_back({hints_.attack_order(), "1-Punch Splash KO"});
                    tmap::TilePos ep = tmap::kLesson4EnemySpawn;
                    if (const auto* e = find_ant(world, target_enemy_id_)) {
                        if (ant_alive(e)) ep = tmap::TilePos{e->tile_x, e->tile_y};
                    }
                    s.beacons.push_back(make_beacon(ep, TutorialBeaconStyle::AlertCrimson, 0.72f, true, 1u, "Punch East!"));
                    s.beacons.push_back(make_beacon(tmap::kLesson4WaterSplashTile, TutorialBeaconStyle::ChainCyan, 0.70f, false, 0u, "4-Tile Splash"));
                    set_primary(ep);
                }
            } else {
                const auto* h = find_ant(world, hero_ant_id_);
                const auto* e = find_ant(world, target_enemy_id_);
                if (ant_alive(e)) {
                    s.objective = "Kill the food-carrying Red Worker! Fallen carriers drop a 50-pt lunchbox on dry ground.";
                    s.chips.push_back({hints_.attack_order(), "KO food carrier"});
                    const tmap::TilePos ep{e->tile_x, e->tile_y};
                    s.beacons.push_back(make_beacon(ep, TutorialBeaconStyle::AlertCrimson, 0.72f, true, 1u, "Carrier (2 HP)"));
                    set_primary(ep);
                } else if (h != nullptr && h->is_holding) {
                    s.objective = "Haul the retrieved lunchbox into your Green Anthill to bank +50 points!";
                    s.chips.push_back({hints_.move_order(), "Bank +50 at Hill"});
                    s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::CompleteEmerald, 1.10f, true, 2u, "Green Hill"));
                    set_primary(tmap::kGreenHillEntrance, "Return to Green Hill");
                } else if (saw_lunchbox_dropped_) {
                    s.objective = "Left-Click the dropped lunchbox to pick it up and bring it back to your Green Anthill!";
                    s.chips.push_back({hints_.harvest_order(), "Grab dropped food"});
                    const tmap::TilePos lp{dropped_lunchbox_tile_.x, dropped_lunchbox_tile_.y};
                    s.beacons.push_back(make_beacon(lp, TutorialBeaconStyle::PrimaryGold, 0.74f, true, 2u, "Lunchbox!"));
                    set_primary(lp);
                } else {
                    s.objective = "Enemy carrier defeated! Watch for its dropped 50-pt lunchbox...";
                    if (e != nullptr) {
                        set_primary(tmap::TilePos{e->tile_x, e->tile_y});
                    } else {
                        set_primary(tmap::kLesson4bEnemyCarrierSpawn);
                    }
                }
            }
            break;
        }

        case TutorialLessonId::BomberAnt: {
            s.step_count = 3u;
            s.title = "Bomber Ant";
            if (step_ == 0u) {
                s.objective = "Right-Click the Demolition Pad with your lone Bomber to plant a Green bomb.";
                s.chips.push_back({hints_.special_order(), "Plant bomb on pad"});
                s.beacons.push_back(make_beacon(tmap::kLesson5PlantTarget, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 1u, "Plant Bomb"));
                set_primary(tmap::kLesson5PlantTarget);
            } else if (step_ == 1u) {
                s.objective = "Click or Right-Click the enemy Red bomb with your lone Bomber to defuse it safely.";
                s.tip = "Lone Bombers defuse bombs safely; Advanced teaches Shift-Drag bomb-jumping over water!";
                s.chips.push_back({hints_.special_order(), "Defuse Red bomb"});
                s.beacons.push_back(make_beacon(tmap::kLesson5DefuseTarget, TutorialBeaconStyle::AlertCrimson, 0.74f, true, 2u, "Defuse"));
                set_primary(tmap::kLesson5DefuseTarget);
            } else {
                const bool queued = saw_multi_tile_paint_ || last_selection_.special_queue_tile_count >= 2u;
                if (queued) {
                    s.objective = "Bomb field queued (" + std::to_string(static_cast<int>(paint_step_progress_)) +
                                  " planted)! Try " + hints_.paint_edit() + " to add/erase or " +
                                  hints_.paint_promote() + " to promote next.";
                } else {
                    s.objective = "Hold Right-Click & Drag across the glowing pads to paint bombs, or Shift+Right-Drag a 2x2 box (" +
                                  std::to_string(static_cast<int>(paint_step_progress_)) + "/3+)!";
                }
                s.tip = "Ctrl+Right adds/erases tiles; Ctrl+Left promotes next (works with squads too!).";
                s.chips.push_back({hints_.paint_box(), "Box / Right-Drag"});
                if (!s.celebrating && !last_selection_.special_painting &&
                    last_selection_.special_queue_tile_count < 2u && paint_step_progress_ == 0u) {
                    s.marquee_guide = TutorialMarqueeGuide{
                        true,
                        tmap::kLesson5PaintTargets[0].x, tmap::kLesson5PaintTargets[0].y,
                        tmap::kLesson5PaintTargets[3].x, tmap::kLesson5PaintTargets[3].y,
                        "Hold Right-Drag or Shift+Right-Drag", true};
                }
                for (size_t i = 0; i < tmap::kLesson5PaintTargets.size(); ++i) {
                    const bool done_tile = ((paint_target_mask_ >> i) & 1u) != 0u;
                    s.beacons.push_back(make_beacon(
                        tmap::kLesson5PaintTargets[i],
                        done_tile ? TutorialBeaconStyle::CompleteEmerald : TutorialBeaconStyle::PrimaryGold,
                        0.56f, !done_tile && i == 0u, 0u, i == 0u ? "Paint Bombs" : ""));
                }
                set_primary(tmap::kLesson5PaintTargets[0], "Paint Bombs");
            }
            break;
        }

        case TutorialLessonId::FireAnt: {
            s.step_count = 3u;
            s.title = "Fire Ant";
            if (step_ == 0u) {
                s.objective = "Right-Click the glowing pad with your Fire Ant to ignite a blocking firewall.";
                s.chips.push_back({hints_.special_order(), "Ignite firewall"});
                s.beacons.push_back(make_beacon(tmap::kLesson6IgniteTarget, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 1u, "Ignite"));
                set_primary(tmap::kLesson6IgniteTarget);
            } else if (step_ == 1u) {
                s.objective = "Now Right-Click the highlighted flame tile to extinguish the firewall.";
                s.tip = "Firewalls block enemy lanes for 3 minutes unless a Fire Ant puts them out.";
                s.chips.push_back({hints_.special_order(), "Extinguish flame"});
                s.beacons.push_back(make_beacon(tmap::kLesson6ExtinguishTarget, TutorialBeaconStyle::AlertCrimson, 0.74f, true, 2u, "Extinguish"));
                set_primary(tmap::kLesson6ExtinguishTarget);
            } else {
                const bool queued = saw_multi_tile_paint_ || last_selection_.special_queue_tile_count >= 2u;
                if (queued) {
                    s.objective = "Firewall queued (" + std::to_string(static_cast<int>(paint_step_progress_)) +
                                  "/3 lit)! Use " + hints_.paint_edit() + " to add/erase or " +
                                  hints_.paint_promote() + " to promote next.";
                } else {
                    s.objective = "Hold Right-Click & Drag across the 3 glowing pads to paint a firewall line (" +
                                  std::to_string(static_cast<int>(paint_step_progress_)) + "/3)!";
                }
                s.tip = "Shift+Right-Drag fills a box; Right-Drag over flames extinguishes them too!";
                s.chips.push_back({hints_.paint_drag(), "Paint wall (Shift=box)"});
                if (!s.celebrating && !last_selection_.special_painting &&
                    last_selection_.special_queue_tile_count < 2u && paint_step_progress_ == 0u) {
                    s.marquee_guide = TutorialMarqueeGuide{
                        true,
                        tmap::kLesson6PaintTargets.front().x, tmap::kLesson6PaintTargets.front().y,
                        tmap::kLesson6PaintTargets.back().x, tmap::kLesson6PaintTargets.back().y,
                        "Hold Right-Click & Drag", true};
                }
                for (size_t i = 0; i < tmap::kLesson6PaintTargets.size(); ++i) {
                    const bool done_tile = ((paint_target_mask_ >> i) & 1u) != 0u;
                    s.beacons.push_back(make_beacon(
                        tmap::kLesson6PaintTargets[i],
                        done_tile ? TutorialBeaconStyle::CompleteEmerald : TutorialBeaconStyle::PrimaryGold,
                        0.56f, !done_tile && i == 0u, 0u, i == 0u ? "Paint Fire" : ""));
                }
                set_primary(tmap::kLesson6PaintTargets[1], "Paint Fire");
            }
            break;
        }

        case TutorialLessonId::SwimmerAnt: {
            s.step_count = 5u;
            s.title = "Swimmer Rescue";
            if (step_ == 0u) {
                s.objective = "Two Workers are stranded! Click the island to swim across the pond.";
                s.chips.push_back({hints_.move_order(), "Swim to island"});
                s.beacons.push_back(make_beacon(tmap::kLesson7SwimTarget, TutorialBeaconStyle::PrimaryGold, 0.78f, true, 1u, "Swim Here"));
                set_primary(tmap::kLesson7SwimTarget);
            } else if (step_ == 1u) {
                s.objective = "Right-Click the West water gap to build a dirt bridge to the mainland.";
                s.tip = "Let your Swimmer finish all 4 dig stages so land ants can walk across.";
                s.chips.push_back({hints_.special_order(), "Build rescue bridge"});
                s.beacons.push_back(make_beacon(tmap::kLesson7BridgeTarget, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 2u, "Build Bridge"));
                set_primary(tmap::kLesson7BridgeTarget);
            } else if (step_ == 2u) {
                size_t selected_unrescued = 0u;
                size_t unrescued = 0u;
                int32_t min_x = 999, min_y = 999, max_x = -1, max_y = -1;
                for (uint32_t id : squad_ant_ids_) {
                    const auto* a = find_ant(world, id);
                    if (!ant_alive(a)) continue;
                    if (a->tile_x > 33) {
                        ++unrescued;
                        if (selection_has(last_selection_, id)) ++selected_unrescued;
                        min_x = std::min(min_x, a->tile_x);
                        min_y = std::min(min_y, a->tile_y);
                        max_x = std::max(max_x, a->tile_x);
                        max_y = std::max(max_y, a->tile_y);
                    }
                }
                if (unrescued > 0u && selected_unrescued < unrescued && !s.celebrating) {
                    s.objective = "Click & hold Left-Click, drag a box around both stranded Workers, release, then Left-Click the West beacon!";
                    s.chips.push_back({"Click & Hold", "Drag Box -> Click West"});
                    if (max_x >= min_x) {
                        s.marquee_guide = TutorialMarqueeGuide{true, min_x, min_y, max_x, max_y, "Drag Box Around Stranded Ants"};
                    }
                    s.beacons.push_back(make_beacon(tmap::kLesson7SwimTarget, TutorialBeaconStyle::ChainCyan, 1.05f, false, 1u, "Stranded"));
                } else {
                    s.objective = "Workers selected! Left-Click the green West mainland beacon to march them across your bridge!";
                    s.chips.push_back({"Left-Click Beacon", "March Workers to safety"});
                }
                s.beacons.push_back(make_beacon(tmap::kLesson7RescueBeacon, TutorialBeaconStyle::CompleteEmerald, 1.10f, true, 2u, "Safety"));
                set_primary(tmap::kLesson7RescueBeacon);
            } else if (step_ == 3u) {
                const tmap::TilePos bridge_pos{lesson7_bridge_tile_.x, lesson7_bridge_tile_.y};
                s.objective = "All safe! Right-Click your bridge with your Swimmer to demolish it behind them.";
                s.chips.push_back({hints_.special_order(), "Demolish bridge"});
                s.beacons.push_back(make_beacon(bridge_pos, TutorialBeaconStyle::AlertCrimson, 0.72f, true, 4u, "Demolish"));
                set_primary(bridge_pos);
            } else {
                const bool queued = saw_multi_tile_paint_ || last_selection_.special_queue_tile_count >= 2u;
                if (queued) {
                    s.objective = "Multi-tile bridge queued (" + std::to_string(static_cast<int>(paint_step_progress_)) +
                                  "/2 built)! Swimmers automatically build shore-first across water.";
                } else {
                    s.objective = "Hold Right-Click & Drag across the 2 North water tiles to paint a multi-tile bridge (" +
                                  std::to_string(static_cast<int>(paint_step_progress_)) + "/2)!";
                }
                s.tip = "Shift+Right-Drag fills a box; Ctrl+Right adds/erases; Ctrl+Left promotes.";
                s.chips.push_back({hints_.paint_drag(), "Paint bridge (Shift=box)"});
                if (!s.celebrating && !last_selection_.special_painting &&
                    last_selection_.special_queue_tile_count < 2u && paint_step_progress_ == 0u) {
                    const int32_t min_x = std::min(tmap::kLesson7PaintTargets[0].x, tmap::kLesson7PaintTargets[1].x);
                    const int32_t min_y = std::min(tmap::kLesson7PaintTargets[0].y, tmap::kLesson7PaintTargets[1].y);
                    const int32_t max_x = std::max(tmap::kLesson7PaintTargets[0].x, tmap::kLesson7PaintTargets[1].x);
                    const int32_t max_y = std::max(tmap::kLesson7PaintTargets[0].y, tmap::kLesson7PaintTargets[1].y);
                    s.marquee_guide = TutorialMarqueeGuide{
                        true, min_x, min_y, max_x, max_y, "Hold Right-Click & Drag", true};
                }
                for (size_t i = 0; i < tmap::kLesson7PaintTargets.size(); ++i) {
                    const bool done_tile = ((paint_target_mask_ >> i) & 1u) != 0u;
                    s.beacons.push_back(make_beacon(
                        tmap::kLesson7PaintTargets[i],
                        done_tile ? TutorialBeaconStyle::CompleteEmerald : TutorialBeaconStyle::PrimaryGold,
                        0.58f, !done_tile && i == 0u, 0u, i == 0u ? "Paint Bridge" : ""));
                }
                set_primary(tmap::kLesson7PaintTargets[0], "Paint Bridge");
            }
            break;
        }

        case TutorialLessonId::ThiefHeist: {
            s.step_count = 2u;
            s.title = "Thief Heist";
            if (step_ == 0u) {
                s.objective = "Right-Click the Red Anthill bottlecap to infiltrate and steal 50 points!";
                s.chips.push_back({hints_.special_order(), "Raid Red Anthill"});
                s.beacons.push_back(make_beacon(tmap::kLesson8RaidTarget, TutorialBeaconStyle::AlertCrimson, 0.86f, true, 1u, "Raid Hill!"));
                set_primary(tmap::kLesson8RaidTarget);
            } else {
                s.objective = "Sprint the stolen lunchbox back to your Green Anthill to bank +50 points!";
                s.chips.push_back({hints_.move_order(), "Return to Green Hill"});
                s.beacons.push_back(make_beacon(tmap::kLesson8ReturnTarget, TutorialBeaconStyle::CompleteEmerald, 1.10f, true, 2u, "Bank +50!"));
                set_primary(tmap::kLesson8ReturnTarget, "Return to Green Hill");
            }
            break;
        }

        case TutorialLessonId::TacticalPings: {
            s.step_count = 3u;
            s.title = "Teammate Pings";
            if (step_ == 0u) {
                if (step_dwell_timer_sec_ > 0.0f) {
                    s.objective = "Danger ping received! Watch your Blue ally Worker retreat to safety.";
                    s.tip = "Teammate pings are team-only — enemies never see or hear them.";
                } else {
                    s.objective = "Red is approaching your Blue ally! Send a DANGER ping near the threat (tap or drag UP).";
                    s.tip = "Works on the battlefield or minimap; only allied teammates receive your pings.";
                    s.chips.push_back({hints_.ping_wheel_key(), "Tap / Drag UP -> Danger"});
                }
                tmap::TilePos threat = tmap::kLesson9DangerThreatTile;
                if (const auto* e = find_ant(world, target_enemy_id_); ant_alive(e)) {
                    threat = tmap::TilePos{e->tile_x, e->tile_y};
                }
                s.beacons.push_back(make_beacon(threat, TutorialBeaconStyle::AlertCrimson, 0.78f, true, 1u, "Ping Danger"));
                if (const auto* ally = find_ant(world, partner_ant_id_); ant_alive(ally)) {
                    s.beacons.push_back(make_beacon(tmap::TilePos{ally->tile_x, ally->tile_y},
                                                    TutorialBeaconStyle::ChainCyan, 0.62f, false, 0u, "Blue Ally"));
                }
                set_primary(threat, "Ping Danger");
            } else if (step_ == 1u) {
                if (step_dwell_timer_sec_ > 0.0f) {
                    s.objective = "Assist ping received! Your Blue Combat Ant is charging in to rescue you!";
                    s.tip = "Hold and drag Right on the 5-way ping wheel whenever you need backup.";
                } else {
                    s.objective = "Red is pressuring your Worker! Hold " + hints_.ping_wheel_key() +
                                  " near your Green ant and drag RIGHT for ASSIST!";
                    s.tip = "Your allied Blue Combat Ant is standing by nearby and will rush in when pinged.";
                    s.chips.push_back({hints_.ping_wheel_key(), "Drag RIGHT -> Assist"});
                }
                tmap::TilePos hero_pos = tmap::kLesson9HelpPlayerSpawn;
                if (const auto* h = find_ant(world, hero_ant_id_); ant_alive(h)) {
                    hero_pos = tmap::TilePos{h->tile_x, h->tile_y};
                }
                s.beacons.push_back(make_beacon(hero_pos, TutorialBeaconStyle::PrimaryGold, 0.78f, true, 2u, "Ping Assist"));
                if (const auto* ally = find_ant(world, partner_ant_id_); ant_alive(ally)) {
                    s.beacons.push_back(make_beacon(tmap::TilePos{ally->tile_x, ally->tile_y},
                                                    TutorialBeaconStyle::ChainCyan, 0.62f, false, 0u, "Blue Backup"));
                }
                set_primary(hero_pos, "Ping Assist");
            } else {
                s.objective = "Coordinate an attack! Hold " + hints_.ping_wheel_key() +
                              " on the Red target and drag DOWN for ATTACK!";
                s.tip = "5-way wheel: Up = Danger, Right = Assist, Down-Right = On My Way, Down = Attack, Left = Missing.";
                s.chips.push_back({hints_.ping_wheel_key(), "Drag DOWN -> Attack"});
                tmap::TilePos enemy_pos = tmap::kLesson9AttackEnemySpawn;
                if (const auto* e = find_ant(world, target_enemy_id_); ant_alive(e)) {
                    enemy_pos = tmap::TilePos{e->tile_x, e->tile_y};
                }
                s.beacons.push_back(make_beacon(enemy_pos, TutorialBeaconStyle::AlertCrimson, 0.80f, true, 3u, "Ping Attack"));
                set_primary(enemy_pos, "Ping Attack");
            }
            break;
        }

        // ====================================================================
        // ADVANCED TECH TRACK (6 Pro 1998 Drills)
        // ====================================================================
        case TutorialLessonId::AdvWalkOverPowerUp: {
            s.step_count = 1u;
            s.title = "Walk Over Power-Ups";
            s.objective = "Walk OVER all 3 PUs without morphing: click PU 1, then mid-step click 2 -> 3 -> Far Side!";
            s.tip = "Ants only morph if they STOP on a PU. Mud slows your walk for clean click chaining.";
            s.chips.push_back({hints_.move_order(), "Chain clicks: 1 -> 2 -> 3 -> 4"});
            for (size_t i = 0; i < tmap::kLesson3bCausewayTiles.size(); ++i) {
                const auto st = (bridge_chain_progress_ > i) ? TutorialBeaconStyle::CompleteEmerald : TutorialBeaconStyle::ChainCyan;
                s.beacons.push_back(make_beacon(tmap::kLesson3bCausewayTiles[i], st, 0.56f, false, static_cast<uint8_t>(i + 1u), "PU"));
            }
            s.beacons.push_back(make_beacon(tmap::kLesson3bFarSideBeacon, TutorialBeaconStyle::PrimaryGold, 0.85f, true, 4u, "Far Side"));
            set_primary(tmap::kLesson3bFarSideBeacon);
            break;
        }

        case TutorialLessonId::AdvStandOnPowerUp: {
            s.step_count = 1u;
            s.title = "Stand On Power-Up";
            s.objective = "STAND ON a PU to lock it: 1) Click Thief PU. 2) Mid-step, click the Red Island!";
            s.tip = hints_.stop_order() + " walks off to a neighbor tile — only an unreachable click locks you on top.";
            s.chips.push_back({hints_.move_order(), "1. Click PU -> 2. Click Island"});
            s.beacons.push_back(make_beacon(tmap::kLesson3cPowerupTile, TutorialBeaconStyle::PrimaryGold, 0.68f, true, 1u, "Step Onto"));
            s.beacons.push_back(make_beacon(tmap::kLesson3cIslandTarget, TutorialBeaconStyle::AlertCrimson, 0.78f, true, 2u, "Unreachable"));
            set_primary(tmap::kLesson3cPowerupTile);
            break;
        }

        case TutorialLessonId::AdvGuideEating: {
            s.step_count = 1u;
            s.title = "Guide Ants to Eat";
            const int32_t goal = tmap::kAdv3RaceTargetScore;
            s.objective = "3v3 Race to " + std::to_string(goal) + "! You: " +
                          std::to_string(adv3_green_score_) + "/" + std::to_string(goal) +
                          " vs Blue: " + std::to_string(adv3_blue_score_) + "/" + std::to_string(goal) +
                          " — stage loaded ants at your doorstep & click them in as Green Hill clears!";
            s.tip = "Blue guides at its doorstep so autopilot loses — park extra carriers at (4,3)/(6,3) & slip them in faster!";
            s.chips.push_back({hints_.harvest_order(), "Stage doorstep -> enter clear hill"});
            const float fx = static_cast<float>(tmap::kLesson2FoodAnchor.x);
            const float fy = static_cast<float>(tmap::kLesson2FoodAnchor.y);
            s.beacons.push_back(make_beacon_at(fx, fy, TutorialBeaconStyle::PrimaryGold, 1.28f, !adv3_race_started_, 1u, "Food"));
            s.beacons.push_back(make_beacon(tmap::kAdv3DoorstepTiles[0], TutorialBeaconStyle::ChainCyan, 0.62f, false, 2u, "Stage"));
            s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::CompleteEmerald, 1.02f, adv3_race_started_, 3u, "Enter"));
            s.beacons.push_back(make_beacon(tmap::kAdv3WaitingRingTile, TutorialBeaconStyle::AlertCrimson, 0.56f, false, 0u, "Slow Ring"));
            set_primary(tmap::kAdv3CameraCenter, "Fast-Eat Race");
            break;
        }

        case TutorialLessonId::AdvLunchboxDup: {
            s.step_count = 1u;
            s.title = "Lunchbox Duplication";
            size_t selected = 0u;
            size_t staged_adjacent = 0u;
            int32_t min_x = 999, min_y = 999, max_x = -1, max_y = -1;
            for (uint32_t id : squad_ant_ids_) {
                const auto* a = find_ant(world, id);
                if (!ant_alive(a)) continue;
                if (selection_has(last_selection_, id)) ++selected;
                const int32_t dx = std::abs(a->tile_x - tmap::kAdv4LunchboxTile.x);
                const int32_t dy = std::abs(a->tile_y - tmap::kAdv4LunchboxTile.y);
                if (std::max(dx, dy) == 1) ++staged_adjacent;
                min_x = std::min(min_x, a->tile_x);
                min_y = std::min(min_y, a->tile_y);
                max_x = std::max(max_x, a->tile_x);
                max_y = std::max(max_y, a->tile_y);
            }
            for (const auto& st : tmap::kAdv4StagingTiles) {
                bool occupied = false;
                for (uint32_t id : squad_ant_ids_) {
                    const auto* a = find_ant(world, id);
                    if (ant_alive(a) && a->tile_x == st.x && a->tile_y == st.y) {
                        occupied = true;
                        break;
                    }
                }
                s.beacons.push_back(make_beacon(
                    st,
                    occupied ? TutorialBeaconStyle::CompleteEmerald : TutorialBeaconStyle::ChainCyan,
                    0.44f, false, 0u, ""));
            }
            const bool all_staged = (staged_adjacent >= 4u);
            s.beacons.push_back(make_beacon(
                tmap::kAdv4LunchboxTile,
                TutorialBeaconStyle::PrimaryGold,
                0.56f, all_staged, 1u, all_staged ? "Duplicate!" : "Lunchbox"));
            set_primary(tmap::kAdv4LunchboxTile);

            if (!all_staged && !s.celebrating) {
                s.objective = "Line up all 4 Workers next to the lunchbox (" +
                              std::to_string(staged_adjacent) + "/4 positioned) — don't click the lunchbox yet!";
                s.tip = "Park each ant 1 tile from the lunchbox (ring or side-by-side line) so they all bite on the exact same tick!";
                s.chips.push_back({hints_.move_order(), "Line up 4 ants around lunchbox"});
            } else if (selected < 2u && !s.celebrating) {
                s.objective = "All 4 lined up! Drag-box all 4 Workers, then Left-Click the lunchbox together!";
                s.tip = "All adjacent ants bite simultaneously before the lunchbox disappears — turning 50 pts into up to 200!";
                s.chips.push_back({"Drag Box All 4", "Left-Click Lunchbox Together"});
                if (max_x >= min_x) {
                    s.marquee_guide = TutorialMarqueeGuide{true, min_x, min_y, max_x, max_y, "Drag Box Around All 4 Ants"};
                }
            } else {
                s.objective = "Workers selected! Left-Click the center lunchbox right now to duplicate it!";
                s.tip = "All selected adjacent ants finish their bite inside the 320 ms window.";
                s.chips.push_back({hints_.harvest_order(), "Duplicate 1 -> 4 lunchboxes!"});
            }
            break;
        }

        case TutorialLessonId::AdvBombJumpFood: {
            s.step_count = 3u;
            s.title = "Islands Bomb-Jump";
            const auto* h = find_ant(world, hero_ant_id_);
            const bool multi_ready = last_selection_.is_multi_select && selection_has(last_selection_, hero_ant_id_);
            if (step_ == 0u) {
                if (!adv5_bomb_planted_) {
                    s.objective = "Right-Click (9,36) to plant a bomb, then move onto the East shore (10,36) facing West!";
                    s.tip = "Bombs launch 4 tiles opposite facing (20% chance of a harmless dud burn — just replant!).";
                    s.chips.push_back({hints_.special_order(), "Plant bomb at (9,36)"});
                    s.beacons.push_back(make_beacon(tmap::kAdv5OutBombTile, TutorialBeaconStyle::PrimaryGold, 0.70f, true, 1u, "Plant"));
                    s.beacons.push_back(make_beacon(tmap::kAdv5OutLaunchShore, TutorialBeaconStyle::ChainCyan, 0.62f, false, 2u, "Shore"));
                    set_primary(tmap::kAdv5OutBombTile);
                } else if (!multi_ready && !s.celebrating) {
                    s.objective = "Stand on East shore (10,36), Hold Shift + Drag a box around your Bomber, then Left-Click (9,36)!";
                    s.tip = "Shift-Drag makes a group of 1 so you self-bomb over 2 water tiles (works for allies too!).";
                    s.chips.push_back({"Shift + Drag Box", "Click Bomb -> Fly East!"});
                    if (ant_alive(h)) {
                        s.marquee_guide = TutorialMarqueeGuide{true, h->tile_x, h->tile_y, h->tile_x, h->tile_y, "Hold Shift + Drag Box"};
                    }
                    s.beacons.push_back(make_beacon(tmap::kAdv5OutBombTile, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 1u, "Jump West->East"));
                    s.beacons.push_back(make_beacon(tmap::kAdv5IslandLandingTile, TutorialBeaconStyle::CompleteEmerald, 0.68f, false, 2u, "Land Here"));
                    set_primary(tmap::kAdv5OutBombTile);
                } else {
                    s.objective = "Group of 1 ready! Stand at shore (10,36) and Left-Click bomb (9,36) to fly East across water!";
                    s.tip = "1 in 5 bombs is a 20% dud burn — if it fizzles, plant another and jump again!";
                    s.chips.push_back({"Left-Click Bomb", "Self-bomb across water!"});
                    s.beacons.push_back(make_beacon(tmap::kAdv5OutBombTile, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 1u, "Self-Bomb!"));
                    s.beacons.push_back(make_beacon(tmap::kAdv5IslandLandingTile, TutorialBeaconStyle::CompleteEmerald, 0.68f, false, 2u, "Food Island"));
                    set_primary(tmap::kAdv5OutBombTile);
                }
            } else if (step_ == 1u) {
                s.objective = "Left-Click the island Pretzel to harvest 50 pts of food!";
                s.tip = "Expect a brief ~1s 'Can't go there' pause after grabbing — your Bomber can still plant & jump holding food!";
                s.chips.push_back({hints_.harvest_order(), "Grab island food"});
                // 2x2 Island Pretzel {16..17, 35..36} renders centered at (anchor.x, anchor.y) = (17.0, 36.0) in 3D world space.
                const float fx = static_cast<float>(tmap::kAdv5IslandFoodAnchor.x);
                const float fy = static_cast<float>(tmap::kAdv5IslandFoodAnchor.y);
                s.beacons.push_back(make_beacon_at(fx, fy, TutorialBeaconStyle::PrimaryGold, 1.28f, true, 1u, "Island Food"));
                set_primary_at(fx, fy, "Island Food");
            } else {
                const bool on_mainland = (ant_alive(h) && h->tile_x <= 10);
                if (on_mainland) {
                    s.objective = "You're back on the mainland holding food! March into your Green Anthill to bank +50 & heal!";
                    s.chips.push_back({hints_.move_order(), "Deposit at Green Hill"});
                    s.beacons.push_back(make_beacon(tmap::kGreenHillEntrance, TutorialBeaconStyle::CompleteEmerald, 1.12f, true, 3u, "Bank +50!"));
                    set_primary(tmap::kGreenHillEntrance, "Return to Green Hill");
                } else if (!adv5_return_bomb_planted_) {
                    s.objective = "Plant a return bomb at (14,36), stand on West shore (13,36), & Shift-Drag back West!";
                    s.tip = "Bomb launches and 20% dud burns NEVER drop your carried food!";
                    s.chips.push_back({hints_.special_order(), "Plant return bomb (14,36)"});
                    s.beacons.push_back(make_beacon(tmap::kAdv5ReturnBombTile, TutorialBeaconStyle::PrimaryGold, 0.70f, true, 1u, "Return Bomb"));
                    s.beacons.push_back(make_beacon(tmap::kAdv5IslandLandingTile, TutorialBeaconStyle::ChainCyan, 0.62f, false, 2u, "West Shore"));
                    set_primary(tmap::kAdv5ReturnBombTile);
                } else {
                    s.objective = "From West shore (13,36), Hold Shift + Drag your Bomber & Left-Click (14,36) to fly back West!";
                    s.tip = "Wait 1s if 'Can't go there' is playing; 20% duds keep your food safe.";
                    s.chips.push_back({"Shift + Drag Box", "Click (14,36) -> Fly West!"});
                    if (!multi_ready && !s.celebrating && ant_alive(h)) {
                        s.marquee_guide = TutorialMarqueeGuide{true, h->tile_x, h->tile_y, h->tile_x, h->tile_y, "Hold Shift + Drag Box"};
                    }
                    s.beacons.push_back(make_beacon(tmap::kAdv5ReturnBombTile, TutorialBeaconStyle::PrimaryGold, 0.72f, true, 1u, "Jump Home!"));
                    s.beacons.push_back(make_beacon(tmap::kAdv5OutLaunchShore, TutorialBeaconStyle::CompleteEmerald, 0.68f, false, 2u, "Mainland"));
                    set_primary(tmap::kAdv5ReturnBombTile);
                }
            }
            break;
        }

        case TutorialLessonId::AdvWorkerPingPong: {
            s.step_count = 1u;
            s.title = "2v1 Worker Ping-Pong";
            tmap::TilePos ep = tmap::kAdv6aRedSpawn;
            int32_t cur_hp = 10;
            bool enemy_live = false;
            if (const auto* e = find_ant(world, target_enemy_id_)) {
                if (ant_alive(e)) {
                    ep = tmap::TilePos{e->tile_x, e->tile_y};
                    cur_hp = static_cast<int32_t>(e->hp);
                    enemy_live = true;
                }
            }
            const uint32_t next_id = (adv6_last_attacker_id_ == hero_ant_id_) ? partner_ant_id_ : hero_ant_id_;
            const char* next_label = (next_id == hero_ant_id_) ? "Worker A" : "Worker B";
            const int32_t hits = static_cast<int32_t>(std::min<uint8_t>(adv6_volley_hits_, 10u));
            s.objective = "Alternate Worker A <-> B to bounce Red back & forth for all 10 hits (" +
                          std::to_string(hits) + "/10 — Next: " + next_label + ")!";
            s.tip = "Regular Workers knock 1 tile (1 HP) with zero auto-engage — double-hits, same-way pushes, or leaving the arena reset.";
            s.chips.push_back({hints_.attack_order(), std::string("Strike with ") + next_label});
            if (enemy_live) {
                s.beacons.push_back(make_beacon(ep, TutorialBeaconStyle::AlertCrimson, 0.62f, false, 0u,
                                                cur_hp <= 1 ? "KO!" : "Bounce"));
                if (const auto* nw = find_ant(world, next_id); ant_alive(nw)) {
                    const tmap::TilePos wp{nw->tile_x, nw->tile_y};
                    s.beacons.push_back(make_beacon(wp, TutorialBeaconStyle::PrimaryGold, 0.66f, true, 0u,
                                                    std::string("Next: ") + next_label));
                }
            }
            set_primary(ep);
            break;
        }

        case TutorialLessonId::AdvMudHumping: {
            s.step_count = 1u;
            s.title = "Mud Humping";
            s.objective = "Catch the fleeing Red Worker before dry ground — alternate clicking 2 tiles ahead on each new mud tile!";
            s.tip = "Re-clicking the same tile is ignored; alternating tiles snaps your Thief ~37% faster through mud!";
            s.chips.push_back({"Alternate 2 Tiles", "Click each new mud step"});
            tmap::TilePos ep = tmap::kAdv6bRedFleeSpawn;
            if (const auto* e = find_ant(world, target_enemy_id_)) {
                if (ant_alive(e)) ep = tmap::TilePos{e->tile_x, e->tile_y};
            }
            s.beacons.push_back(make_beacon(ep, TutorialBeaconStyle::AlertCrimson, 0.64f, false, 0u, "Catch!"));
            s.beacons.push_back(make_beacon(tmap::kAdv6bFinishTile, TutorialBeaconStyle::PrimaryGold, 0.58f, false, 0u, "Click 1"));
            s.beacons.push_back(make_beacon(tmap::kAdv6bAltClickTile, TutorialBeaconStyle::ChainCyan, 0.58f, false, 0u, "Click 2"));
            set_primary(ep);
            break;
        }

        case TutorialLessonId::AdvFireEnemyBase: {
            s.step_count = 1u;
            s.title = "Fire In Enemy Base";
            int lit = 0;
            uint8_t step_num = 1u;
            bool primary_set = false;
            for (size_t i = 0; i < tmap::kAdv7AllRingFireTiles.size(); ++i) {
                const bool is_lit = ((adv7_lit_mask_ >> i) & 1u) != 0u;
                if (is_lit) {
                    ++lit;
                    continue;
                }
                const auto& p = tmap::kAdv7AllRingFireTiles[i];
                const bool is_sw_corner = (p.x == tmap::kAdv7TargetFireTiles[2].x && p.y == tmap::kAdv7TargetFireTiles[2].y);
                s.beacons.push_back(make_beacon(p, is_sw_corner ? TutorialBeaconStyle::AlertCrimson : TutorialBeaconStyle::PrimaryGold,
                                                0.66f, true, step_num++, is_sw_corner ? "SW Corner!" : "Seal Ring"));
                if (!primary_set) {
                    set_primary(p, "Seal Red Base");
                    primary_set = true;
                }
            }
            if (!primary_set) {
                set_primary(tmap::kAdv7CameraCenter, "Red Base Sealed");
            }
            s.objective = "Fire in Red's base! Right-Click the remaining glowing ring tiles (" +
                          std::to_string(lit) + "/8 lit) — don't miss the sneaky SW diagonal!";
            s.tip = "4x4 mound & top queue row block fire; all 8 ring tiles trap Red inside for 180s (only Fire Ants cross fire!).";
            s.chips.push_back({hints_.special_order(), "Ignite remaining ring tiles"});
            break;
        }

        // ====================================================================
        // GRADUATION & FREE-PRACTICE SANDBOX
        // ====================================================================
        case TutorialLessonId::GraduationSandbox: {
            s.step_count = 1u;
            if (graduation_mode_ == TutorialGraduationMode::BasicComplete) {
                s.title = "Basic Training Complete!";
                s.objective = "All 9 Basic lessons cleared! Level up with 8 Pro 1998 Tech drills, fight Easy Bots, or test on the Immortal Dummy.";
                s.tip = "Click Continue to Advanced Tech to master Walk-Over, Guiding, Duplication, Bomb-Jumps, Ping-Pong, Mud Humping & Base Firing!";
            } else if (graduation_mode_ == TutorialGraduationMode::AdvancedComplete) {
                s.title = "Advanced Tech Complete!";
                s.objective = "All 8 Pro 1998 Tech drills mastered! Test your skills in a 187 Fight vs Easy Bots or practice on the Immortal Dummy.";
                s.tip = "Launch a live offline 187 skirmish on TINY.LVL, or replay any drill from List.";
            } else {
                s.title = s.graduated ? "Training Complete!" : "Free-Practice Sandbox";
                s.objective = "All 6 ant classes + an Immortal Practice Dummy ready! Practice combos, jump to Advanced Tech, or fight 187 vs Easy Bots.";
                s.tip = "The Red Practice Dummy auto-heals so you can test punches, bombs, and fire nonstop!";
            }
            if (const auto* dummy = find_ant(world, target_enemy_id_)) {
                if (ant_alive(dummy)) {
                    s.beacons.push_back(make_beacon(tmap::TilePos{dummy->tile_x, dummy->tile_y},
                                                    TutorialBeaconStyle::ChainCyan, 0.62f, false, 0u, "Immortal Dummy"));
                }
            }
            break;
        }

        case TutorialLessonId::Count:
            break;
    }

    if (s.has_primary_beacon && s.primary_beacon_label.empty()) {
        for (const auto& b : s.beacons) {
            if (!b.label.empty() &&
                std::abs(b.tile_x - s.primary_beacon_tx) < 0.25f &&
                std::abs(b.tile_y - s.primary_beacon_ty) < 0.25f) {
                s.primary_beacon_label = b.label;
                break;
            }
        }
        if (s.primary_beacon_label.empty()) {
            s.primary_beacon_label = s.title;
        }
    }

    snapshot_ = std::move(s);
}

}  // namespace ants::app
