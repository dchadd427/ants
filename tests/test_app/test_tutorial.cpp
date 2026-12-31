// Interactive Tutorial Mode tests:
//   * CLI --tutorial parsing & conflict refusal;
//   * MenuSettings::hide_tutorial_banner persistence, GameMenu tutorial rows/facts/LeaveKind, StartMenu3D button;
//   * Pure-CPU 3D world beacons (collect_tutorial_beacons_vfx);
//   * All-New 3D two-track TutorialOverlay3D layout, Basic/Advanced(7) drawer tabs, Restart Tutorial & graduation CTAs;
//   * Full Basic Track (8 lessons + Step 2c healing + #109 1-punch pier KO + 4b dropped lunchbox + Basic Graduation) & Immortal Sandbox Dummy;
//   * Full Advanced Tech Track (7 authentic 1998 pro drills incl. 5-hit Ping-Pong, Thief Mud Humping & Adv 7 Firing In Enemy Base + Advanced Graduation);
//   * F1 pure Desktop aspect matching (best_aspect_for, aspect=auto MenuSettings persistence);
//   * Headless AudioMixer PCM rendering for custom synthesized tutorial chimes (Step, Lesson, Graduated).
// Usage: test_tutorial. Exit code 0 when every check passes.

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "ants_app/application.hpp"
#include "ants_app/audio_mixer.hpp"
#include "ants_app/canvas_layout.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/hotkeys.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/render3d/tutorial_beacons_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/start_menu.hpp"
#include "ants_app/start_menu_3d.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_app/tutorial_map_layout.hpp"
#include "ants_app/tutorial_mode.hpp"
#include "ants_app/tutorial_overlay_3d.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/command.hpp"
#include "ants_sim/game_strings.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

using namespace ants;
using namespace ants::app;
namespace gm = ants::app::game_menu;
namespace tmap = ants::tutorial_map;

namespace {

int g_assert_count = 0;
int g_test_failures = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    const int before = g_test_failures;
    std::printf("[RUN ] %s\n", name);
    fn();
    if (g_test_failures == before) {
        std::printf("[PASS] %s\n", name);
    } else {
        std::printf("[FAIL] %s\n", name);
    }
}

}  // namespace

#include "../common/test_assert.hpp"

namespace {

// Lightweight recording IRenderer for headless TutorialOverlay3D & StartMenu3D checks (zero SDL window).
class MockOverlayRenderer final : public IRenderer {
public:
    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override { ++fill_rects; }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override { ++draw_rects; }
    void draw_text(const std::string&, int32_t, int32_t, assets::ColorRGBA) override { ++texts; }
    void set_hud_team(uint8_t) override {}
    int32_t get_text_width(const std::string& text, FontSize size = FontSize::Px12) const override {
        const int32_t char_w = (size == FontSize::Px10) ? 6 : (size == FontSize::Px12) ? 7 : 9;
        return static_cast<int32_t>(text.size()) * char_w;
    }
    int32_t get_text_height(FontSize size = FontSize::Px12) const override {
        return font_cell_height(size);
    }

    int fill_rects{0};
    int draw_rects{0};
    int texts{0};
};

ApplicationConfig parse_cli(std::initializer_list<const char*> args) {
    std::vector<std::string> storage;
    storage.reserve(args.size() + 1u);
    storage.emplace_back("ants");
    for (const char* a : args) storage.emplace_back(a);
    std::vector<char*> argv;
    argv.reserve(storage.size());
    for (auto& s : storage) argv.push_back(s.data());
    return Application::parse_arguments(static_cast<int>(argv.size()), argv.data());
}

void tick_sim(sim::SimulationEngine& sim, TutorialDirector& dir,
              const TutorialSelectionView& sel, int ticks) {
    for (int i = 0; i < ticks; ++i) {
        sim.tick();
        const auto audio = sim.poll_audio_events();
        const auto news = sim.poll_news_events();
        dir.observe_audio_events(audio);
        dir.observe_news_events(news);
        dir.update(sim, sel, 0.05f);
    }
}

bool load_tutorial_sim(sim::SimulationEngine& sim) {
    const std::string path = std::string(ANTS_SOURCE_DIR) + "/" + tmap::kMapRelativePath;
    assets::LevelData lvl;
    assets::LevelValidation verdict;
    if (!lvl.load_from_file(path, &verdict, assets::LevelLimits::for_play_extended())) {
        return false;
    }
    lvl = lvl.for_roster(tmap::kRosterMask);
    sim.set_fog_of_war_enabled(false);
    sim.set_game_mode(sim::GameMode::HighestScore);
    sim.set_viewing_player_id(tmap::kPlayerTeam);
    sim.init(lvl, 1337u, tmap::kRosterMask);
    return true;
}

uint32_t find_green_ant_of_type(const sim::WorldState& world, sim::AntType type) {
    for (const auto& a : world.ants) {
        if (a.player_id == tmap::kPlayerTeam && a.type == type && a.hp > 0u) return a.id;
    }
    return 0u;
}

void test_cli_arguments() {
    {
        const ApplicationConfig cfg = parse_cli({"--tutorial"});
        ASSERT_TRUE(cfg.startup_error.empty());
        ASSERT_TRUE(cfg.tutorial);
        ASSERT_FALSE(cfg.start_menu);
        ASSERT_FALSE(cfg.start_in_map_select);
        ASSERT_EQ(cfg.start_card_seconds, 0u);
    }
    {
        const ApplicationConfig cfg = parse_cli({"--tutorial", "--headless"});
        ASSERT_TRUE(cfg.startup_error.empty());
        ASSERT_TRUE(cfg.tutorial);
        ASSERT_TRUE(cfg.headless);
    }
    // Mutually exclusive mode flags must be refused cleanly.
    ASSERT_FALSE(parse_cli({"--tutorial", "--host"}).startup_error.empty());
    ASSERT_FALSE(parse_cli({"--tutorial", "--join", "127.0.0.1"}).startup_error.empty());
    ASSERT_FALSE(parse_cli({"--tutorial", "--replay", "foo.antsrep"}).startup_error.empty());
    ASSERT_FALSE(parse_cli({"--tutorial", "--bot", "1:easy"}).startup_error.empty());
    ASSERT_FALSE(parse_cli({"--tutorial", "--start-menu"}).startup_error.empty());
    ASSERT_FALSE(parse_cli({"--tutorial", "--alone"}).startup_error.empty());
    ASSERT_FALSE(parse_cli({"--tutorial", "--play"}).startup_error.empty());
}

void test_settings_game_menu_and_start_menu() {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "ants_test_tutorial_settings.ini";
    std::error_code ec;
    fs::remove(tmp, ec);

    {
        ConfigStore store;
        store.set_location(tmp.string());
        ASSERT_TRUE(store.load());
        gm::MenuSettings ms;
        ms.load(store);
        ASSERT_FALSE(ms.hide_tutorial_banner);

        ms.hide_tutorial_banner = true;
        ms.write(store, gm::kTutorialBanner);
        ASSERT_EQ(ms.fps_limit, 0);
        ms.fps_limit = 60;
        ms.write(store, gm::kFpsLimit);
    }
    {
        ConfigStore store;
        store.set_location(tmp.string());
        ASSERT_TRUE(store.load());
        gm::MenuSettings ms;
        ms.load(store);
        ASSERT_TRUE(ms.hide_tutorial_banner);
        ASSERT_EQ(ms.fps_limit, 60);

        ms.hide_tutorial_banner = false;
        ms.write(store, gm::kTutorialBanner);
        ms.fps_limit = 0;
        ms.write(store, gm::kFpsLimit);
    }
    {
        ConfigStore store;
        store.set_location(tmp.string());
        ASSERT_TRUE(store.load());
        gm::MenuSettings ms;
        ms.load(store);
        ASSERT_FALSE(ms.hide_tutorial_banner);
        ASSERT_EQ(ms.fps_limit, 0);
    }
    fs::remove(tmp, ec);

    // F1 pure display aspect matching (matches web/shapes.js closest() + auto word parser).
    ASSERT_TRUE(is_auto_aspect_word("auto"));
    ASSERT_TRUE(is_auto_aspect_word("Auto"));
    ASSERT_FALSE(is_auto_aspect_word("16:9"));
    ASSERT_EQ(best_aspect_for(2560, 1600), Aspect::Wide16x10);
    ASSERT_EQ(best_aspect_for(1920, 1200), Aspect::Wide16x10);
    ASSERT_EQ(best_aspect_for(1920, 1080), Aspect::Wide16x9);
    ASSERT_EQ(best_aspect_for(3440, 1440), Aspect::Ultra21x9);
    ASSERT_EQ(best_aspect_for(1024, 768), Aspect::Classic4x3);

    // GameMenu schema checks: both Desktop and Web expose kTutorialBanner and kFpsLimit (39); Start tutorial (36) and desktop Aspect ratio (37) are removed from Settings.
    ASSERT_FALSE(gm::leave_needs_confirm(gm::LeaveKind::Tutorial));
    const std::string desktop_json = gm::describe_json(false, false);
    const std::string web_json = gm::describe_json(false, true);
    ASSERT_TRUE(desktop_json.find("{\"kind\":5,\"asks\":0}") != std::string::npos);
    ASSERT_TRUE(web_json.find("{\"kind\":5,\"asks\":0}") != std::string::npos);
    ASSERT_TRUE(desktop_json.find("\"id\":35") != std::string::npos);
    ASSERT_TRUE(desktop_json.find("\"id\":36") == std::string::npos);
    ASSERT_TRUE(desktop_json.find("\"id\":37") == std::string::npos);
    ASSERT_TRUE(desktop_json.find("\"id\":39") != std::string::npos);
    ASSERT_TRUE(web_json.find("\"id\":35") != std::string::npos);
    ASSERT_TRUE(web_json.find("\"id\":36") == std::string::npos);
    ASSERT_TRUE(web_json.find("\"id\":37") == std::string::npos);
    ASSERT_TRUE(web_json.find("\"id\":39") != std::string::npos);

    // StartMenu3D places Interactive Tutorial directly below Single Player (Play Offline) and emits StartTutorial.
    StartMenu model;
    ui_3d::StartMenu3D ui;
    LayoutRect logo{}, notice{}, ver{};
    std::vector<ui_3d::MainButtonLayout> buttons;
    ui.compute_main_layout(960, 540, model, logo, buttons, notice, ver);
    ASSERT_EQ(buttons.size(), 6u);
    ASSERT_EQ(buttons[0].id, ui_3d::MainButtonId::SinglePlayer);
    ASSERT_EQ(buttons[1].id, ui_3d::MainButtonId::InteractiveTutorial);
    ASSERT_EQ(buttons[1].label, std::string("Interactive Tutorial"));

    const LayoutRect& r = buttons[1].rect;
    const int32_t cx = r.x + r.w / 2;
    const int32_t cy = r.y + r.h / 2;
    ASSERT_TRUE(ui.on_mouse_down(cx, cy, SDL_BUTTON_LEFT, 960, 540, model));
    const ui_3d::StartMenuAction act = ui.on_mouse_up(cx, cy, SDL_BUTTON_LEFT, 960, 540, model);
    ASSERT_EQ(act, ui_3d::StartMenuAction::StartTutorial);
}

void test_beacons_3d_emitter() {
    render3d::VfxFrameData empty;
    render3d::collect_tutorial_beacons_vfx({}, 1.25f, empty);
    ASSERT_TRUE(empty.additive_discs.empty());
    ASSERT_TRUE(empty.overlay_discs.empty());
    ASSERT_TRUE(empty.additive_billboards.empty());
    ASSERT_TRUE(empty.glows.empty());

    std::vector<render3d::TutorialBeacon3D> beacons;
    beacons.push_back(render3d::TutorialBeacon3D{8.5f, 10.5f, 0.72f, render3d::TutorialBeaconStyle::PrimaryGold, true, 1u, "Move"});
    beacons.push_back(render3d::TutorialBeacon3D{18.5f, 8.5f, 0.56f, render3d::TutorialBeaconStyle::ChainCyan, false, 2u, "PU"});
    beacons.push_back(render3d::TutorialBeacon3D{36.5f, 12.5f, 0.72f, render3d::TutorialBeaconStyle::AlertCrimson, true, 0u, "Attack"});
    beacons.push_back(render3d::TutorialBeacon3D{6.5f, 24.5f, 1.10f, render3d::TutorialBeaconStyle::CompleteEmerald, false, 3u, "Bank"});

    render3d::VfxFrameData out;
    render3d::collect_tutorial_beacons_vfx(beacons, 2.5f, out);
    ASSERT_EQ(out.glows.size(), 4u);
    ASSERT_EQ(out.additive_billboards.size(), 4u);  // 2 beacons with pillar=true x 2 billboards each
    ASSERT_EQ(out.additive_discs.size(), 12u);      // 4 beacons x 3 additive discs each
    ASSERT_EQ(out.overlay_discs.size(), 5u);        // 4 base overlays + 1 AlertCrimson xmarks reticle

    bool saw_xmarks = false;
    for (const auto& d : out.additive_discs) {
        ASSERT_EQ(d.fog_exempt, 1.0f);
    }
    for (const auto& d : out.overlay_discs) {
        ASSERT_EQ(d.fog_exempt, 1.0f);
        if (d.kind == 2.0f) saw_xmarks = true;
    }
    for (const auto& bb : out.additive_billboards) {
        ASSERT_EQ(bb.fog_exempt, 1.0f);
    }
    ASSERT_TRUE(saw_xmarks);
}

void test_overlay_3d_layout_and_interaction() {
    TutorialOverlay3D overlay;
    TutorialHudSnapshot snap{};
    snap.active = true;
    snap.lesson = TutorialLessonId::SelectAndMove;
    snap.track = TutorialTrack::Basic;
    snap.lesson_index = 0u;
    snap.lesson_count = kTutorialLessonCount;
    snap.track_lesson_index = 0u;
    snap.track_lesson_count = kBasicLessonCount;
    snap.step_index = 1u;
    snap.step_count = 3u;
    snap.title = "Select & Move";
    snap.objective = "With your Worker selected, click the golden waypoint to march there.";
    snap.tip = "Authentic 1998 controls: Left-Click selects and moves.";
    snap.chips.push_back({"Left / Right-Click", "Move to waypoint"});
    snap.toast_text = "Nice move!";
    snap.toast_tone = TutorialToastTone::SuccessEmerald;
    snap.toast_alpha = 0.9f;
    snap.has_primary_beacon = true;
    snap.primary_beacon_tx = 46.5f;  // Off-screen to test pulsing directional edge arrow
    snap.primary_beacon_ty = 36.5f;
    snap.primary_beacon_label = "Return to Green Hill";
    snap.beacons.push_back(render3d::TutorialBeacon3D{4.5f, 4.5f, 0.7f, render3d::TutorialBeaconStyle::PrimaryGold, true, 1u, "Here"});

    const LayoutRect viewport{0, 0, 960, 540};
    ViewportCamera cam{};
    cam.set_view(viewport);
    cam.set_origin(0.0, 0.0, 56, 44);

    MockOverlayRenderer mock;
    snap.marquee_guide = TutorialMarqueeGuide{true, 7, 11, 9, 11, "Click & Hold -> Drag -> Release"};
    overlay.render(mock, viewport, cam, snap, 0.10f);  // Hold phase
    overlay.render(mock, viewport, cam, snap, 0.90f);  // Sweep phase
    overlay.render(mock, viewport, cam, snap, 1.75f);  // Release flash phase
    overlay.render(mock, viewport, cam, snap, 2.25f);  // Fade phase
    ASSERT_TRUE(mock.fill_rects > 10);
    ASSERT_TRUE(mock.texts > 5);

    const LayoutRect card = overlay.card_rect();
    // Slim translucent bottom-center bar clears Green Anthill (top-left), Chat (bottom-left), and Tactical Map (bottom-right).
    ASSERT_TRUE(card.w >= 380 && card.w <= 560);
    ASSERT_TRUE(card.h >= 58 && card.h <= 96);
    ASSERT_TRUE(card.y > viewport.h / 2);
    // Translucent text body is click-through; interactive Row-1 buttons & off-screen arrow shield clicks!
    ASSERT_FALSE(overlay.shields_point(card.x + 12, card.bottom() - 12));
    ASSERT_FALSE(overlay.shields_edge_scroll(card.x + 12, card.bottom() - 12));
    const LayoutRect bf_chk = overlay.btn_focus_rect();
    ASSERT_TRUE(bf_chk.w > 0 && bf_chk.h > 0);
    ASSERT_TRUE(overlay.shields_point(bf_chk.x + bf_chk.w / 2, bf_chk.y + bf_chk.h / 2));
    ASSERT_FALSE(overlay.shields_point(viewport.w - 40, viewport.h - 40));

    // Off-screen directional arrow pill clamps cleanly inside viewport, avoids Coach Card, and clicks to FocusCamera.
    const LayoutRect off_pill = overlay.offscreen_pill_rect();
    ASSERT_TRUE(off_pill.w >= 100 && off_pill.h >= 24);
    ASSERT_TRUE(off_pill.x >= viewport.x && off_pill.right() <= viewport.right());
    ASSERT_TRUE(off_pill.y >= viewport.y && off_pill.bottom() <= viewport.bottom());
    ASSERT_TRUE(overlay.shields_point(off_pill.x + off_pill.w / 2, off_pill.y + off_pill.h / 2));
    ASSERT_TRUE(overlay.on_mouse_down(off_pill.x + off_pill.w / 2, off_pill.y + off_pill.h / 2, SDL_BUTTON_LEFT, snap));
    ASSERT_EQ(overlay.on_mouse_up(off_pill.x + off_pill.w / 2, off_pill.y + off_pill.h / 2, SDL_BUTTON_LEFT, snap).kind,
              TutorialOverlayActionKind::FocusCamera);

    // Drag-box select starting on map and releasing over Coach Card must NOT be captured by overlay.
    ASSERT_FALSE(overlay.on_mouse_down(viewport.w - 40, viewport.h - 40, SDL_BUTTON_LEFT, snap));
    ASSERT_FALSE(overlay.has_captured_press());
    const TutorialOverlayAction drag_rel = overlay.on_mouse_up(card.x + 12, card.y + 12, SDL_BUTTON_LEFT, snap);
    ASSERT_EQ(drag_rel.kind, TutorialOverlayActionKind::None);
    ASSERT_FALSE(overlay.has_captured_press());

    auto click_btn = [&](const LayoutRect& r) {
        overlay.on_mouse_down(r.x + r.w / 2, r.y + r.h / 2, SDL_BUTTON_LEFT, snap);
        return overlay.on_mouse_up(r.x + r.w / 2, r.y + r.h / 2, SDL_BUTTON_LEFT, snap);
    };

    // Open two-track Jump-to-Lesson drawer via List button (defaults to Basic tab: 9 rows).
    // Note: LessonsToggle recomputes drawer_rect_ immediately without waiting for render().
    const LayoutRect bl = overlay.btn_lessons_rect();
    ASSERT_TRUE(bl.w > 0 && bl.h > 0);
    ASSERT_EQ(click_btn(bl).kind, TutorialOverlayActionKind::None);
    ASSERT_TRUE(overlay.is_drawer_open());
    ASSERT_EQ(overlay.drawer_track(), TutorialTrack::Basic);
    ASSERT_EQ(overlay.drawer_row_rects().size(), static_cast<size_t>(kBasicLessonCount));
    ASSERT_EQ(kBasicLessonCount, 9u);
    ASSERT_EQ(kTutorialLessonCount, 18u);
    ASSERT_EQ(kBasicCompleteMask, 0x001FFu);
    ASSERT_EQ(kAdvancedCompleteMask, 0x1FE00u);
    ASSERT_TRUE(overlay.drawer_tab_basic_rect().w > 0);
    ASSERT_TRUE(overlay.drawer_tab_advanced_rect().w > 0);
    ASSERT_TRUE(overlay.drawer_sandbox_rect().w > 0);
    ASSERT_TRUE(overlay.drawer_restart_tutorial_rect().w > 0);
    ASSERT_TRUE(overlay.drawer_187_rect().w > 0);
    ASSERT_LE(overlay.drawer_rect().bottom(), overlay.card_rect().y);
    ASSERT_GE(overlay.drawer_rect().y, viewport.y);
    ASSERT_TRUE(overlay.shields_point(overlay.drawer_rect().x + 12, overlay.drawer_rect().y + 12));

    // Clicking Basic row 9 (index 8) jumps cleanly to TacticalPings.
    const TutorialOverlayAction ping_jump = click_btn(overlay.drawer_row_rects()[8]);
    ASSERT_EQ(ping_jump.kind, TutorialOverlayActionKind::JumpToLesson);
    ASSERT_EQ(ping_jump.target_lesson, TutorialLessonId::TacticalPings);
    ASSERT_FALSE(overlay.is_drawer_open());

    // Reopen drawer and switch tab to Advanced (8 rows: Ping-Pong and Mud Humping split!) and jump to AdvFireEnemyBase (index 7).
    ASSERT_EQ(click_btn(bl).kind, TutorialOverlayActionKind::None);
    ASSERT_TRUE(overlay.is_drawer_open());
    ASSERT_EQ(click_btn(overlay.drawer_tab_advanced_rect()).kind, TutorialOverlayActionKind::None);
    ASSERT_TRUE(overlay.is_drawer_open());
    ASSERT_EQ(overlay.drawer_track(), TutorialTrack::Advanced);
    overlay.compute_layout(viewport, snap, &mock);
    ASSERT_EQ(overlay.drawer_row_rects().size(), static_cast<size_t>(kAdvancedLessonCount));
    ASSERT_EQ(kAdvancedLessonCount, 8u);
    const TutorialOverlayAction adv_jump = click_btn(overlay.drawer_row_rects()[7]);
    ASSERT_EQ(adv_jump.kind, TutorialOverlayActionKind::JumpToLesson);
    ASSERT_EQ(adv_jump.target_lesson, TutorialLessonId::AdvFireEnemyBase);
    ASSERT_FALSE(overlay.is_drawer_open());

    // Drawer Restart Tutorial button emits RestartTutorial cleanly.
    ASSERT_EQ(click_btn(bl).kind, TutorialOverlayActionKind::None);
    overlay.compute_layout(viewport, snap, &mock);
    ASSERT_EQ(click_btn(overlay.drawer_restart_tutorial_rect()).kind, TutorialOverlayActionKind::RestartTutorial);
    ASSERT_FALSE(overlay.is_drawer_open());

    // Esc closes drawer cleanly.
    ASSERT_EQ(click_btn(bl).kind, TutorialOverlayActionKind::None);
    ASSERT_TRUE(overlay.is_drawer_open());
    ASSERT_TRUE(overlay.on_escape());
    ASSERT_FALSE(overlay.is_drawer_open());
    ASSERT_FALSE(overlay.on_escape());

    // Reopen drawer on Basic tab and select Lesson 5 (BomberAnt, index 4).
    ASSERT_EQ(click_btn(bl).kind, TutorialOverlayActionKind::None);
    overlay.compute_layout(viewport, snap, &mock);
    ASSERT_EQ(overlay.drawer_track(), TutorialTrack::Basic);
    const TutorialOverlayAction jump_act = click_btn(overlay.drawer_row_rects()[4]);
    ASSERT_EQ(jump_act.kind, TutorialOverlayActionKind::JumpToLesson);
    ASSERT_EQ(jump_act.target_lesson, TutorialLessonId::BomberAnt);
    ASSERT_FALSE(overlay.is_drawer_open());

    // Drawer 187 Fight vs Easy Bots CTA works directly from List drawer.
    ASSERT_EQ(click_btn(bl).kind, TutorialOverlayActionKind::None);
    overlay.compute_layout(viewport, snap, &mock);
    ASSERT_EQ(click_btn(overlay.drawer_187_rect()).kind, TutorialOverlayActionKind::StartPractice187);
    ASSERT_FALSE(overlay.is_drawer_open());

    // Collapse & expand Coach Card (CollapseToggle updates card_rect_ immediately for shields_point).
    ASSERT_EQ(click_btn(overlay.btn_collapse_rect()).kind, TutorialOverlayActionKind::None);
    ASSERT_TRUE(overlay.is_collapsed());
    ASSERT_TRUE(overlay.card_rect().h <= 28 && overlay.card_rect().w <= 230);
    overlay.render(mock, viewport, cam, snap, 1.5f);
    ASSERT_TRUE(overlay.card_rect().h <= 28 && overlay.card_rect().w <= 230);

    ASSERT_EQ(click_btn(overlay.btn_collapse_rect()).kind, TutorialOverlayActionKind::None);
    ASSERT_FALSE(overlay.is_collapsed());
    ASSERT_TRUE(overlay.card_rect().h >= 58);

    // Focus, Restart, Skip, Exit buttons emit exact actions.
    ASSERT_EQ(click_btn(overlay.btn_focus_rect()).kind, TutorialOverlayActionKind::FocusCamera);
    ASSERT_EQ(click_btn(overlay.btn_restart_rect()).kind, TutorialOverlayActionKind::RestartLesson);
    ASSERT_EQ(click_btn(overlay.btn_skip_rect()).kind, TutorialOverlayActionKind::SkipLesson);
    ASSERT_EQ(click_btn(overlay.btn_exit_rect()).kind, TutorialOverlayActionKind::ExitTutorial);

    // Basic Graduation screen exposes "Continue to Advanced Tech", "187 Fight vs Easy Bots", and "Restart All".
    snap.is_sandbox = true;
    snap.track = TutorialTrack::Sandbox;
    snap.lesson = TutorialLessonId::GraduationSandbox;
    snap.graduation_mode = TutorialGraduationMode::BasicComplete;
    overlay.compute_layout(viewport, snap, &mock);
    ASSERT_TRUE(overlay.btn_continue_advanced_rect().w > 0 && overlay.btn_continue_advanced_rect().h > 0);
    ASSERT_TRUE(overlay.btn_practice_187_rect().w > 0 && overlay.btn_practice_187_rect().h > 0);
    ASSERT_TRUE(overlay.btn_restart_tutorial_rect().w > 0 && overlay.btn_restart_tutorial_rect().h > 0);
    const TutorialOverlayAction cont_adv = click_btn(overlay.btn_continue_advanced_rect());
    ASSERT_EQ(cont_adv.kind, TutorialOverlayActionKind::JumpToLesson);
    ASSERT_EQ(cont_adv.target_lesson, TutorialLessonId::AdvWalkOverPowerUp);
    ASSERT_EQ(click_btn(overlay.btn_practice_187_rect()).kind, TutorialOverlayActionKind::StartPractice187);
    ASSERT_EQ(click_btn(overlay.btn_restart_tutorial_rect()).kind, TutorialOverlayActionKind::RestartTutorial);

    // Advanced Graduation screen exposes "187 Fight vs Easy Bots", "Basic", and "Restart All" CTAs.
    snap.graduation_mode = TutorialGraduationMode::AdvancedComplete;
    overlay.compute_layout(viewport, snap, &mock);
    ASSERT_TRUE(overlay.btn_back_to_basic_rect().w > 0 && overlay.btn_back_to_basic_rect().h > 0);
    ASSERT_TRUE(overlay.btn_restart_tutorial_rect().w > 0 && overlay.btn_restart_tutorial_rect().h > 0);
    const TutorialOverlayAction back_basic = click_btn(overlay.btn_back_to_basic_rect());
    ASSERT_EQ(back_basic.kind, TutorialOverlayActionKind::JumpToLesson);
    ASSERT_EQ(back_basic.target_lesson, TutorialLessonId::SelectAndMove);
    ASSERT_EQ(click_btn(overlay.btn_practice_187_rect()).kind, TutorialOverlayActionKind::StartPractice187);
    ASSERT_EQ(click_btn(overlay.btn_restart_tutorial_rect()).kind, TutorialOverlayActionKind::RestartTutorial);

    // Plain Sandbox mode exposes StartPractice187 CTA, ResetSandbox, and RestartTutorial.
    snap.graduation_mode = TutorialGraduationMode::None;
    overlay.compute_layout(viewport, snap, &mock);
    ASSERT_EQ(click_btn(overlay.btn_practice_187_rect()).kind, TutorialOverlayActionKind::StartPractice187);
    ASSERT_EQ(click_btn(overlay.btn_restart_rect()).kind, TutorialOverlayActionKind::ResetSandbox);
    ASSERT_EQ(click_btn(overlay.btn_restart_tutorial_rect()).kind, TutorialOverlayActionKind::RestartTutorial);

    // F12.11: When bottom-center Own-Anthill Hatch card is visible, Coach Bar lifts cleanly above it with zero overlap.
    const LayoutRect anthill_card{330, viewport.bottom() - 70, 228, 54};
    const LayoutRect hatch_btn{564, viewport.bottom() - 70, 64, 54};
    const int32_t reserve_px = (viewport.bottom() - anthill_card.y) + 8;
    overlay.compute_layout(viewport, snap, &mock, reserve_px);
    const LayoutRect lifted = overlay.card_rect();
    ASSERT_LE(lifted.bottom(), anthill_card.y);
    ASSERT_LE(lifted.bottom(), hatch_btn.y);
    ASSERT_GE(lifted.y, viewport.y + 44);
}

void test_director_basic_track_8_lessons_and_graduation() {
    sim::SimulationEngine sim;
    ASSERT_TRUE(load_tutorial_sim(sim));

    TutorialDirector dir;
    dir.start(sim, TutorialControlScheme::Authentic1998);
    ASSERT_TRUE(dir.is_active());
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::SelectAndMove);
    ASSERT_EQ(dir.current_track(), TutorialTrack::Basic);
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_EQ(sim.get_player_eggs(tmap::kEnemyTeam), 0u);
    ASSERT_EQ(sim.get_player_eggs(tmap::kBlueTeam), 0u);

    const TutorialCameraRequest cam0 = dir.take_camera_request();
    ASSERT_TRUE(cam0.requested);
    ASSERT_TRUE(cam0.snap);
    ASSERT_TRUE(dir.take_clear_selection_request());

    // Basic 1: Select & Move (select -> move -> 3-ant drag-box marquee -> squad rally).
    const uint32_t worker_id = find_green_ant_of_type(sim.get_world_state(), sim::AntType::Worker);
    ASSERT_TRUE(worker_id != 0u);
    TutorialSelectionView sel{};
    sel.selected_ant_ids.push_back(worker_id);
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);

    sim.issue_move_order(worker_id, sim::TileCoord{tmap::kLesson1MoveWaypoint.x, tmap::kLesson1MoveWaypoint.y});
    tick_sim(sim, dir, sel, 160);
    ASSERT_EQ(dir.current_step(), 2u);

    std::vector<uint32_t> squad;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kPlayerTeam) squad.push_back(a.id);
    }
    ASSERT_EQ(squad.size(), 3u);
    TutorialSelectionView empty_sel{};
    dir.update(sim, empty_sel, 0.05f);
    ASSERT_TRUE(dir.snapshot().marquee_guide.active);

    TutorialSelectionView squad_sel{};
    squad_sel.selected_ant_ids = squad;
    squad_sel.is_multi_select = true;
    dir.update(sim, squad_sel, 0.05f);
    ASSERT_FALSE(dir.snapshot().marquee_guide.active);

    sim.issue_group_move_order(squad, sim::TileCoord{tmap::kLesson1SquadRally.x, tmap::kLesson1SquadRally.y});
    tick_sim(sim, dir, squad_sel, 220);
    ASSERT_TRUE((dir.completed_mask() & (1u << 0u)) != 0u);

    // Celebration auto-advances to Basic 2 (Food & Hatching) with dead-center 2x2 Pretzel beacon at (12.0, 6.0).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::FoodAndHatching);
    ASSERT_FALSE(dir.beacons().empty());
    ASSERT_TRUE(std::abs(dir.beacons()[0].tile_x - static_cast<float>(tmap::kLesson2FoodAnchor.x)) < 1e-3f);
    ASSERT_TRUE(std::abs(dir.beacons()[0].tile_y - static_cast<float>(tmap::kLesson2FoodAnchor.y)) < 1e-3f);
    ASSERT_EQ(sim.get_player_score(tmap::kPlayerTeam),
              tmap::kLesson2TargetScore - static_cast<int32_t>(tmap::kFoodPointsPerUnit));

    sim.set_player_score(tmap::kPlayerTeam, tmap::kLesson2TargetScore);
    tick_sim(sim, dir, sel, 2);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_TRUE(dir.snapshot().objective.find("Rally Point") != std::string::npos);
    sim::Command point{};
    point.issuer = tmap::kPlayerTeam;
    point.tile_x = 14;
    point.tile_y = 10;
    point.type = sim::CommandType::SetRallyPoint;
    sim.apply_command(point);
    tick_sim(sim, dir, sel, 2);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_TRUE(dir.snapshot().objective.find("Base Queue") != std::string::npos);
    point.type = sim::CommandType::SetQueuePoint;
    point.tile_x = 9;
    sim.apply_command(point);
    tick_sim(sim, dir, sel, 2);
    ASSERT_EQ(dir.current_step(), 3u);
    ASSERT_EQ(sim.try_hatch(tmap::kPlayerTeam, sim::AntType::Worker), sim::SimulationEngine::HatchResult::Started);
    // F12.9: Must wait during the 8s incubation AND while the newborn climbs out of the anthill hole (`kActionHatch`)!
    tick_sim(sim, dir, sel, 2);
    ASSERT_EQ(dir.current_step(), 3u);
    ASSERT_TRUE(sim.get_pending_hatch_count(tmap::kPlayerTeam) > 0u);
    ASSERT_TRUE(dir.snapshot().objective.find("incubating") != std::string::npos);
    // Tick through 8s incubation (160 ticks) -> newborn spawns in kActionHatch -> still Step 3 until emergence completes!
    tick_sim(sim, dir, sel, 159);
    ASSERT_EQ(dir.current_step(), 3u);
    for (int i = 0; i < 60 && dir.current_step() == 3u; ++i) {
        tick_sim(sim, dir, sel, 1);
    }
    // Step 2c: Healing & 1-HP Auto-Return — wounded 2-HP Worker spawns at kBasicHealAntSpawn; entering Green Hill heals to 10 HP!
    ASSERT_EQ(dir.current_step(), 4u);
    ASSERT_EQ(dir.snapshot().step_count, 5u);
    ASSERT_TRUE((dir.completed_mask() & (1u << 1u)) == 0u);
    const uint32_t hurt_worker = dir.take_auto_select_ant_id();
    ASSERT_TRUE(hurt_worker != 0u);
    ASSERT_EQ(sim.get_unit(hurt_worker).hp, 2u);
    sim.issue_group_move_order({hurt_worker}, sim::TileCoord{tmap::kGreenHillEntrance.x, tmap::kGreenHillEntrance.y});
    for (int i = 0; i < 360 && (dir.completed_mask() & (1u << 1u)) == 0u; ++i) {
        tick_sim(sim, dir, sel, 1);
    }
    ASSERT_TRUE((dir.completed_mask() & (1u << 1u)) != 0u);
    ASSERT_EQ(sim.get_unit(hurt_worker).hp, sim::AntUnit::MAX_HP);

    // Basic 3: Pick Up Power-Ups (streamlined 1-step morph from Worker to Combat Ant).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::PowerUpMastery);
    const uint32_t l3_ant = dir.take_auto_select_ant_id();
    ASSERT_TRUE(l3_ant != 0u);
    ASSERT_TRUE(sim.grid().has_powerup_at(sim::TileCoord{tmap::kLesson3aPowerupTile.x, tmap::kLesson3aPowerupTile.y}));
    sim.issue_move_order(l3_ant, sim::TileCoord{tmap::kLesson3aPowerupTile.x, tmap::kLesson3aPowerupTile.y});
    tick_sim(sim, dir, sel, 160);
    ASSERT_TRUE((dir.completed_mask() & (1u << 2u)) != 0u);

    // Basic 4: Combat & Dropped Food
    //   4a (#109): 1-punch pier KO — Red at {36,7} knocked +4 East over 3 dry pier tiles into {40,7} water!
    //              Must hold camera on pier for 2.5 s (50 ticks) so players watch the full drowning animation!
    //   4b: Kill 2-HP food-carrying Red Worker on dry Grass -> retrieve dropped 50-pt lunchbox -> bank at Green Hill!
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::CombatShowcase);
    ASSERT_EQ(dir.current_step(), 0u);
    (void)dir.take_camera_request();
    (void)dir.take_pending_sfx();
    const uint32_t combat_id = dir.take_auto_select_ant_id();
    ASSERT_TRUE(combat_id != 0u);
    sim.issue_group_attack_order({combat_id}, sim::TileCoord{tmap::kLesson4EnemySpawn.x, tmap::kLesson4EnemySpawn.y});
    bool saw_splash_sfx = false;
    for (int i = 0; i < 200; ++i) {
        tick_sim(sim, dir, sel, 1);
        if (dir.take_pending_sfx() == TutorialSfx::StepComplete) {
            saw_splash_sfx = true;
            break;
        }
    }
    ASSERT_TRUE(saw_splash_sfx);
    // Right on water contact: still Step 4a with NO premature camera glide away from the pier!
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_FALSE(dir.take_camera_request().requested);
    // Mid-dwell (1.0 s): still watching the drowning animation on Step 4a!
    tick_sim(sim, dir, sel, 20);
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_FALSE(dir.take_camera_request().requested);
    // After 2.5 s dwell (30 more ticks = 50 total): advances cleanly to Step 4b & glides camera to dry meadow!
    tick_sim(sim, dir, sel, 30);
    ASSERT_EQ(dir.current_step(), 1u);
    ASSERT_TRUE(dir.take_camera_request().requested);

    // Step 4b: attack the 2-HP Red food carrier on the dry meadow pad -> drops EXACTLY 1 real lunchbox -> haul home!
    const uint32_t combat_4b = dir.take_auto_select_ant_id();
    ASSERT_TRUE(combat_4b != 0u);
    sim.issue_group_attack_order({combat_4b}, sim::TileCoord{tmap::kLesson4bEnemyCarrierSpawn.x, tmap::kLesson4bEnemyCarrierSpawn.y});
    sim::TileCoord dropped{-1, -1};
    for (int i = 0; i < 200 && dropped.x < 0; ++i) {
        tick_sim(sim, dir, sel, 1);
        for (uint32_t y = 1u; y < sim.grid().height(); ++y) {
            for (uint32_t x = 0u; x < sim.grid().width(); ++x) {
                if (sim.grid().get_cell(x, y).has_lunchbox()) {
                    dropped = sim::TileCoord{static_cast<int32_t>(x), static_cast<int32_t>(y)};
                }
            }
        }
    }
    ASSERT_GE(dropped.x, 0);
    // Tick 25 more ticks to finish punch recovery and verify zero duplicate fallback lunchbox was spawned!
    tick_sim(sim, dir, sel, 25);
    int total_lunchboxes = 0;
    for (uint32_t y = 1u; y < sim.grid().height(); ++y) {
        for (uint32_t x = 0u; x < sim.grid().width(); ++x) {
            if (sim.grid().get_cell(x, y).has_lunchbox()) ++total_lunchboxes;
        }
    }
    ASSERT_EQ(total_lunchboxes, 1);
    ASSERT_FALSE(dir.beacons().empty());
    ASSERT_EQ(static_cast<int32_t>(std::floor(dir.beacons()[0].tile_x)), dropped.x);
    ASSERT_EQ(static_cast<int32_t>(std::floor(dir.beacons()[0].tile_y)), dropped.y);

    sim.issue_group_move_order({combat_4b}, dropped);
    (void)dir.take_camera_request();
    bool saw_holding_no_yank = false;
    for (int i = 0; i < 550 && (dir.completed_mask() & (1u << 3u)) == 0u; ++i) {
        tick_sim(sim, dir, sel, 1);
        if (!saw_holding_no_yank && sim.get_unit(combat_4b).is_holding()) {
            saw_holding_no_yank = true;
            // Picking up the dropped lunchbox must NOT yank camera away from the player's ant (directional arrow guides home!).
            ASSERT_FALSE(dir.take_camera_request().requested);
            ASSERT_EQ(dir.snapshot().primary_beacon_label, std::string("Return to Green Hill"));
        }
    }
    ASSERT_TRUE(saw_holding_no_yank);
    ASSERT_TRUE((dir.completed_mask() & (1u << 3u)) != 0u);

    // Basic 5: Bomber Ant (3-step: 5a plant Green bomb -> 5b detonation soft-lock recovery + genuine defuse -> 5c paint multiple bombs).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::BomberAnt);
    const uint32_t bomber_id = dir.take_auto_select_ant_id();
    ASSERT_TRUE(bomber_id != 0u);
    ASSERT_TRUE(sim.grid().has_bomb_at(sim::TileCoord{tmap::kLesson5DefuseTarget.x, tmap::kLesson5DefuseTarget.y}));
    sim.grid_mut().place_bomb(static_cast<uint32_t>(tmap::kLesson5PlantTarget.x),
                              static_cast<uint32_t>(tmap::kLesson5PlantTarget.y),
                              tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);

    // Detonation must restore Red bomb & NOT advance Lesson 5.
    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson5DefuseTarget.x, tmap::kLesson5DefuseTarget.y});
    sim.mark_world_state_dirty();
    sim::AudioEvent detonate{};
    detonate.sound_id = sim::SoundID::BombDetonate;
    dir.observe_audio_events({detonate});
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);
    ASSERT_TRUE(sim.grid().has_bomb_at(sim::TileCoord{tmap::kLesson5DefuseTarget.x, tmap::kLesson5DefuseTarget.y}));

    // Genuine defusal advances to Step 2 (multi-tile bomb painting).
    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson5DefuseTarget.x, tmap::kLesson5DefuseTarget.y});
    sim.mark_world_state_dirty();
    sim::NewsEvent defused{};
    defused.target_player = tmap::kPlayerTeam;
    defused.string_id = sim::strings::kBombDefused;
    dir.observe_news_events({defused});
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_TRUE(dir.snapshot().marquee_guide.active);
    ASSERT_TRUE(dir.snapshot().marquee_guide.tile_paint);
    ASSERT_TRUE((dir.completed_mask() & (1u << 4u)) == 0u);

    // Step 2: multi-tile paint queue completes Basic Lesson 5.
    TutorialSelectionView bomb_paint_sel = sel;
    bomb_paint_sel.special_queue_kind = sim::GroupSpecialKind::BomberPlant;
    bomb_paint_sel.special_queue_tile_count = 4u;
    tick_sim(sim, dir, bomb_paint_sel, 1);
    ASSERT_TRUE(dir.saw_multi_tile_paint());
    ASSERT_FALSE(dir.snapshot().marquee_guide.active);
    for (const auto& p : tmap::kLesson5PaintTargets) {
        sim.grid_mut().place_bomb(static_cast<uint32_t>(p.x), static_cast<uint32_t>(p.y), tmap::kPlayerTeam);
    }
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 4u)) != 0u);

    // Basic 6: Fire Ant (3-step: ignite -> extinguish enemy firewall -> paint 3-tile firewall).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::FireAnt);
    ASSERT_TRUE(sim.grid().has_fire_at(sim::TileCoord{tmap::kLesson6ExtinguishTarget.x, tmap::kLesson6ExtinguishTarget.y}));
    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6IgniteTarget.x),
                                  static_cast<uint32_t>(tmap::kLesson6IgniteTarget.y),
                                  tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);

    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson6ExtinguishTarget.x, tmap::kLesson6ExtinguishTarget.y});
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_TRUE(dir.snapshot().marquee_guide.active);
    ASSERT_TRUE(dir.snapshot().marquee_guide.tile_paint);
    ASSERT_TRUE((dir.completed_mask() & (1u << 5u)) == 0u);

    TutorialSelectionView fire_paint_sel = sel;
    fire_paint_sel.special_queue_kind = sim::GroupSpecialKind::FireIgnite;
    fire_paint_sel.special_queue_tile_count = 3u;
    tick_sim(sim, dir, fire_paint_sel, 1);
    ASSERT_TRUE(dir.saw_multi_tile_paint());
    for (const auto& p : tmap::kLesson6PaintTargets) {
        sim.grid_mut().place_firewall(static_cast<uint32_t>(p.x), static_cast<uint32_t>(p.y), tmap::kPlayerTeam);
    }
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 5u)) != 0u);

    // Basic 7: Swimmer Island Rescue (5-step: swim -> build bridge -> rescue 2 Workers -> demolish bridge -> paint 2-tile bridge).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::SwimmerAnt);
    const uint32_t swimmer_id = dir.take_auto_select_ant_id();
    ASSERT_TRUE(swimmer_id != 0u);
    std::vector<uint32_t> stranded;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kPlayerTeam && a.type == sim::AntType::Worker) stranded.push_back(a.id);
    }
    ASSERT_EQ(stranded.size(), 2u);

    sim.reset_unit_for_scenario(swimmer_id, sim::AntType::Swimmer,
                                sim::TileCoord{tmap::kLesson7SwimTarget.x, tmap::kLesson7SwimTarget.y});
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);

    sim.set_bridge_at(sim::TileCoord{tmap::kLesson7BridgeTarget.x, tmap::kLesson7BridgeTarget.y}, 4, sim::LIFETIME_180S_TICKS);
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_TRUE(dir.take_clear_selection_request());

    sim.issue_group_move_order(stranded, sim::TileCoord{tmap::kLesson7RescueBeacon.x, tmap::kLesson7RescueBeacon.y});
    tick_sim(sim, dir, sel, 220);
    ASSERT_EQ(dir.current_step(), 3u);
    ASSERT_EQ(dir.take_auto_select_ant_id(), swimmer_id);

    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson7BridgeTarget.x, tmap::kLesson7BridgeTarget.y});
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 4u);
    ASSERT_TRUE(dir.snapshot().marquee_guide.active);
    ASSERT_TRUE(dir.snapshot().marquee_guide.tile_paint);
    ASSERT_TRUE((dir.completed_mask() & (1u << 6u)) == 0u);

    TutorialSelectionView swim_paint_sel = sel;
    swim_paint_sel.special_queue_kind = sim::GroupSpecialKind::SwimmerBuild;
    swim_paint_sel.special_queue_tile_count = 2u;
    tick_sim(sim, dir, swim_paint_sel, 1);
    ASSERT_TRUE(dir.saw_multi_tile_paint());
    for (const auto& p : tmap::kLesson7PaintTargets) {
        sim.set_bridge_at(sim::TileCoord{p.x, p.y}, 4, sim::LIFETIME_180S_TICKS);
    }
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 6u)) != 0u);

    // Basic 8: Thief Heist -> entering lesson glides camera to Red Hill, but stealing loot does NOT yank camera
    // (pulsing directional off-screen arrow points back to Green Anthill instead!).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::ThiefHeist);
    ASSERT_TRUE(dir.take_camera_request().requested);
    ASSERT_EQ(sim.get_player_score(tmap::kEnemyTeam), tmap::kLesson8EnemyScore);
    const int32_t start_score = sim.get_player_score(tmap::kPlayerTeam);
    sim::NewsEvent stolen{};
    stolen.target_player = tmap::kPlayerTeam;
    stolen.string_id = sim::StringID::FoodStolenStatus;
    dir.observe_news_events({stolen});
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);
    ASSERT_FALSE(dir.take_camera_request().requested);
    ASSERT_EQ(dir.snapshot().primary_beacon_label, std::string("Return to Green Hill"));

    // Simulate spending 200 pts on an egg hatch during Lesson 8: baseline clamps down so banking +50 still completes!
    const int32_t post_hatch_score = std::max(0, start_score - 200);
    sim.set_player_score(tmap::kPlayerTeam, post_hatch_score);
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 7u)) == 0u);

    (void)dir.take_pending_sfx();
    sim.set_player_score(tmap::kPlayerTeam, post_hatch_score + tmap::kLesson8StealAmount);
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 7u)) != 0u);
    ASSERT_FALSE(dir.is_basic_graduated());
    ASSERT_EQ(dir.take_pending_sfx(), TutorialSfx::LessonComplete);

    // Lesson 9: Teammate Pings (Danger -> Assistance -> Attack) graduates Basic Track!
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::TacticalPings);
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_EQ(sim.alliance_of(tmap::kPlayerTeam), tmap::kBlueTeam);
    dir.notify_tactical_ping(PingKind::Danger,
                             (static_cast<float>(tmap::kLesson9DangerThreatTile.x) + 0.5f) * 32.0f,
                             (static_cast<float>(tmap::kLesson9DangerThreatTile.y) + 0.5f) * 32.0f);
    tick_sim(sim, dir, sel, 30);
    ASSERT_EQ(dir.current_step(), 1u);
    dir.notify_tactical_ping(PingKind::Assistance,
                             (static_cast<float>(tmap::kLesson9HelpPlayerSpawn.x) + 0.5f) * 32.0f,
                             (static_cast<float>(tmap::kLesson9HelpPlayerSpawn.y) + 0.5f) * 32.0f);
    tick_sim(sim, dir, sel, 35);
    ASSERT_EQ(dir.current_step(), 2u);
    (void)dir.take_pending_sfx();
    dir.notify_tactical_ping(PingKind::Attack,
                             (static_cast<float>(tmap::kLesson9AttackEnemySpawn.x) + 0.5f) * 32.0f,
                             (static_cast<float>(tmap::kLesson9AttackEnemySpawn.y) + 0.5f) * 32.0f);
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 8u)) != 0u);
    ASSERT_TRUE(dir.is_basic_graduated());
    ASSERT_FALSE(dir.is_advanced_graduated());
    ASSERT_EQ(dir.take_pending_sfx(), TutorialSfx::TrackGraduated);

    // Celebration timer auto-routes into Basic Graduation hub (NOT silently into Advanced 1!) and breaks Green-Blue alliance.
    tick_sim(sim, dir, sel, 40);
    ASSERT_TRUE(dir.is_sandbox());
    ASSERT_EQ(dir.graduation_mode(), TutorialGraduationMode::BasicComplete);
    ASSERT_EQ(dir.snapshot().title, std::string("Basic Training Complete!"));
    ASSERT_EQ(sim.alliance_of(tmap::kPlayerTeam), sim::ALLIANCE_NONE);

    const auto& w = sim.get_world_state();
    ASSERT_TRUE(find_green_ant_of_type(w, sim::AntType::Worker) != 0u);
    ASSERT_TRUE(find_green_ant_of_type(w, sim::AntType::Combat) != 0u);
    ASSERT_TRUE(find_green_ant_of_type(w, sim::AntType::Bomber) != 0u);
    ASSERT_TRUE(find_green_ant_of_type(w, sim::AntType::Fire) != 0u);
    ASSERT_TRUE(find_green_ant_of_type(w, sim::AntType::Swimmer) != 0u);
    ASSERT_TRUE(find_green_ant_of_type(w, sim::AntType::Thief) != 0u);

    // Clock & Immortal Sandbox Practice Dummy safety net (auto-heals below 4 HP & respawns immediately if killed/drowned).
    sim.set_match_time_remaining_ms(10u * 60u * 1000u);
    uint32_t dummy_id = 0u;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kEnemyTeam &&
            !(a.tile_x == tmap::kRedAnchorSpawn.x && a.tile_y == tmap::kRedAnchorSpawn.y)) {
            dummy_id = a.id;
            break;
        }
    }
    ASSERT_TRUE(dummy_id != 0u);
    sim.set_unit_hp_for_scenario(dummy_id, 2);
    tick_sim(sim, dir, sel, 2);
    ASSERT_EQ(sim.get_unit(dummy_id).hp, sim::AntUnit::MAX_HP);

    sim.remove_unit_silent(dummy_id);
    tick_sim(sim, dir, sel, 3);
    ASSERT_TRUE(sim.get_match_time_remaining_ms() >= 50u * 60u * 1000u);
    int red_count = 0;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kEnemyTeam && a.hp > 0u) ++red_count;
    }
    ASSERT_TRUE(red_count >= 2);

    // Full Restart Tutorial resets completed_mask, graduation_mode, and lesson back to Basic 1.
    dir.restart_tutorial(sim);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::SelectAndMove);
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_EQ(dir.completed_mask(), 0u);
    ASSERT_EQ(dir.graduation_mode(), TutorialGraduationMode::None);
    ASSERT_FALSE(dir.is_basic_graduated());
}

void test_director_advanced_track_7_drills_and_graduation() {
    sim::SimulationEngine sim;
    ASSERT_TRUE(load_tutorial_sim(sim));

    TutorialDirector dir;
    dir.start(sim, TutorialControlScheme::Authentic1998);
    TutorialSelectionView sel{};

    // Adv 1: Walk OVER Power-Ups (soft-lock recovery + completion across all 3 mud PUs intact).
    dir.jump_to_lesson(sim, TutorialLessonId::AdvWalkOverPowerUp, true);
    ASSERT_EQ(dir.current_track(), TutorialTrack::Advanced);
    const uint32_t adv1_ant = dir.take_auto_select_ant_id();
    ASSERT_TRUE(adv1_ant != 0u);

    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson3bCausewayTiles[0].x, tmap::kLesson3bCausewayTiles[0].y});
    sim.reset_unit_for_scenario(adv1_ant, sim::AntType::Bomber,
                                sim::TileCoord{tmap::kLesson3bCausewayTiles[0].x, tmap::kLesson3bCausewayTiles[0].y});
    tick_sim(sim, dir, sel, 22);
    ASSERT_TRUE(sim.grid().has_powerup_at(sim::TileCoord{tmap::kLesson3bCausewayTiles[0].x, tmap::kLesson3bCausewayTiles[0].y}));
    ASSERT_EQ(find_green_ant_of_type(sim.get_world_state(), sim::AntType::Combat), adv1_ant);

    sim.reset_unit_for_scenario(adv1_ant, sim::AntType::Combat,
                                sim::TileCoord{tmap::kLesson3bFarSideBeacon.x, tmap::kLesson3bFarSideBeacon.y});
    tick_sim(sim, dir, sel, 2);
    ASSERT_TRUE((dir.completed_mask() & (1u << 9u)) != 0u);

    // Adv 2: Stand ON a Power-Up Permanently (soft-lock, early-click guard, CantGo completion).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvStandOnPowerUp);
    const uint32_t adv2_ant = dir.take_auto_select_ant_id();
    ASSERT_TRUE(adv2_ant != 0u);

    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson3cPowerupTile.x, tmap::kLesson3cPowerupTile.y});
    tick_sim(sim, dir, sel, 22);
    ASSERT_TRUE(sim.grid().has_powerup_at(sim::TileCoord{tmap::kLesson3cPowerupTile.x, tmap::kLesson3cPowerupTile.y}));

    sim::NewsEvent cant_go{};
    cant_go.target_player = tmap::kPlayerTeam;
    cant_go.string_id = sim::strings::kCantGoThere;
    dir.observe_news_events({cant_go});
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 10u)) == 0u);

    sim.reset_unit_for_scenario(adv2_ant, sim::AntType::Combat,
                                sim::TileCoord{tmap::kLesson3cPowerupTile.x, tmap::kLesson3cPowerupTile.y});
    dir.observe_news_events({cant_go});
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 10u)) != 0u);

    // Adv 3: Side-by-Side Fast-Eating Race vs Autopilot Blue (250 pts = 5 deposits; autopilot loses & restarts, doorstep guiding wins!).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvGuideEating);
    ASSERT_FALSE(dir.beacons().empty());
    ASSERT_TRUE(std::abs(dir.beacons()[0].tile_x - static_cast<float>(tmap::kLesson2FoodAnchor.x)) < 1e-3f);
    ASSERT_TRUE(std::abs(dir.beacons()[0].tile_y - static_cast<float>(tmap::kLesson2FoodAnchor.y)) < 1e-3f);

    auto collect_green_racers = [&]() {
        std::vector<uint32_t> out;
        for (const auto& a : sim.get_world_state().ants) {
            if (a.player_id == tmap::kPlayerTeam && a.hp > 0u) out.push_back(a.id);
        }
        return out;
    };

    // Part A: Pure autopilot Green (single click onto Pretzel) loses to Autopilot Blue and cleanly restarts the race!
    std::vector<uint32_t> racers = collect_green_racers();
    ASSERT_EQ(racers.size(), tmap::kAdv3GreenSpawns.size());
    // Part A: Group-click autopilot Green -> Guided Blue reaches 300 first & cleanly restarts!
    sim.issue_group_move_order(racers, sim::TileCoord{tmap::kLesson2FoodAnchor.x, tmap::kLesson2FoodAnchor.y});
    bool saw_blue_win_restart = false;
    for (int t = 0; t < 1100; ++t) {
        tick_sim(sim, dir, sel, 1);
        if (dir.snapshot().toast_tone == TutorialToastTone::WarnCrimson &&
            dir.snapshot().toast_text.find("Blue out-guided you") != std::string::npos) {
            saw_blue_win_restart = true;
            break;
        }
    }
    ASSERT_TRUE(saw_blue_win_restart);
    ASSERT_TRUE((dir.completed_mask() & (1u << 11u)) == 0u);
    ASSERT_EQ(sim.get_player_score(tmap::kPlayerTeam), 0);
    ASSERT_EQ(sim.get_player_score(tmap::kBlueTeam), 0);

    // Part B: Even staggered casual autopilot clicks (no guiding!) still lose to Guided Blue & reset!
    racers = collect_green_racers();
    ASSERT_EQ(racers.size(), tmap::kAdv3GreenSpawns.size());
    for (size_t i = 0; i < racers.size(); ++i) {
        sim.issue_group_move_order({racers[i]}, sim::TileCoord{tmap::kLesson2FoodAnchor.x, tmap::kLesson2FoodAnchor.y});
        if (i + 1u < racers.size()) tick_sim(sim, dir, sel, 6);
    }
    bool saw_staggered_lose_restart = false;
    for (int t = 0; t < 1100; ++t) {
        tick_sim(sim, dir, sel, 1);
        if (dir.snapshot().toast_tone == TutorialToastTone::WarnCrimson &&
            dir.snapshot().toast_text.find("Blue out-guided you") != std::string::npos) {
            saw_staggered_lose_restart = true;
            break;
        }
    }
    ASSERT_TRUE(saw_staggered_lose_restart);
    ASSERT_TRUE((dir.completed_mask() & (1u << 11u)) == 0u);

    // Part C: Doorstep-guided 3-ant Green beats calmly Guided Blue to 300 cleanly!
    racers = collect_green_racers();
    ASSERT_EQ(racers.size(), tmap::kAdv3GreenSpawns.size());
    sim.issue_group_move_order(racers, sim::TileCoord{tmap::kLesson2FoodAnchor.x, tmap::kLesson2FoodAnchor.y});
    const sim::TileCoord hill_ent{tmap::kGreenHillEntrance.x, tmap::kGreenHillEntrance.y};
    const sim::TileCoord hill_ramp{tmap::kGreenHillEntrance.x, tmap::kGreenHillEntrance.y - 1};
    const std::array<sim::TileCoord, 3> doorstep_slots{{
        sim::TileCoord{tmap::kAdv3DoorstepTiles[0].x, tmap::kAdv3DoorstepTiles[0].y},
        sim::TileCoord{tmap::kAdv3DoorstepTiles[1].x, tmap::kAdv3DoorstepTiles[1].y},
        sim::TileCoord{tmap::kAdv3DoorstepTiles[2].x, tmap::kAdv3DoorstepTiles[2].y}
    }};
    uint32_t active_entrant = 0u;
    std::array<uint32_t, 3> slot_owner{{0u, 0u, 0u}};
    for (int t = 0; t < 1100 && (dir.completed_mask() & (1u << 11u)) == 0u; ++t) {
        tick_sim(sim, dir, sel, 1);
        if ((dir.completed_mask() & (1u << 11u)) != 0u) break;
        const bool entrance_clear = (sim.get_active_depositing_ant(tmap::kPlayerTeam) == 0u) &&
                                    !sim.has_living_ant_at(hill_ent) &&
                                    !sim.has_living_ant_at(hill_ramp);
        if (active_entrant != 0u) {
            const auto& a = sim.get_unit(active_entrant);
            if ((!a.is_holding() && entrance_clear) || a.home_state == 1u || a.home_state == 2u) {
                active_entrant = 0u;
            }
        }
        for (uint32_t& owner : slot_owner) {
            if (owner != 0u && (!sim.get_unit(owner).is_holding() || owner == active_entrant)) {
                owner = 0u;
            }
        }
        for (uint32_t gid : racers) {
            const auto& a = sim.get_unit(gid);
            if (!a.is_holding() && a.state == sim::UnitState::Idle &&
                a.loco_action == sim::AntUnit::kActionIdle && !sim.has_pending_path(gid)) {
                sim.issue_group_move_order({gid}, sim::TileCoord{tmap::kLesson2FoodAnchor.x, tmap::kLesson2FoodAnchor.y});
            }
        }
        if (active_entrant == 0u && entrance_clear) {
            uint32_t best = 0u;
            int32_t best_dist = 9999;
            for (uint32_t gid : racers) {
                const auto& a = sim.get_unit(gid);
                if (!a.is_holding() || a.home_state == 2u) continue;
                const int32_t d = a.pos.chebyshev_dist(hill_ent);
                if (d < best_dist) {
                    best_dist = d;
                    best = gid;
                }
            }
            if (best != 0u) {
                active_entrant = best;
                for (uint32_t& owner : slot_owner) {
                    if (owner == best) owner = 0u;
                }
                sim.issue_group_move_order({best}, hill_ent);
            }
        }
        for (uint32_t gid : racers) {
            if (gid == active_entrant) continue;
            const auto& a = sim.get_unit(gid);
            if (!a.is_holding()) continue;
            bool has_slot = false;
            for (uint32_t owner : slot_owner) {
                if (owner == gid) { has_slot = true; break; }
            }
            if (has_slot) continue;
            for (size_t s = 0; s < slot_owner.size(); ++s) {
                if (slot_owner[s] == 0u) {
                    slot_owner[s] = gid;
                    sim.issue_group_move_order({gid}, doorstep_slots[s]);
                    break;
                }
            }
        }
    }
    ASSERT_TRUE((dir.completed_mask() & (1u << 11u)) != 0u);
    ASSERT_GE(sim.get_player_score(tmap::kPlayerTeam), tmap::kAdv3RaceTargetScore);
    ASSERT_LT(sim.get_player_score(tmap::kBlueTeam), tmap::kAdv3RaceTargetScore);

    // Adv 4: Lunchbox Duplication (unaligned start -> naive drag-box resets -> line up 4 Workers -> marquee -> 4x duplicate!).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvLunchboxDup);
    ASSERT_FALSE(dir.snapshot().marquee_guide.active);  // Unaligned start: no premature drag-box guide yet!
    // F12.12: Only the central Lunchbox beacon carries a text label (4 staging rings are label-free so they never cover the lunchbox!).
    size_t adv4_labeled = 0u;
    for (const auto& b : dir.beacons()) {
        if (!b.label.empty()) ++adv4_labeled;
    }
    ASSERT_EQ(adv4_labeled, 1u);
    std::vector<uint32_t> dup_workers;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kPlayerTeam) dup_workers.push_back(a.id);
    }
    ASSERT_EQ(dup_workers.size(), 4u);

    // Naive simultaneous GroupMove directly from staggered spawns -> Worker 0 eats lunchbox solo & director auto-resets!
    const sim::TileCoord adv4_lb{tmap::kAdv4LunchboxTile.x, tmap::kAdv4LunchboxTile.y};
    sim.issue_group_move_order(dup_workers, adv4_lb);
    bool saw_lb_consumed = false;
    bool saw_lb_restored = false;
    for (int t = 0; t < 180; ++t) {
        tick_sim(sim, dir, sel, 1);
        if (!sim.grid().has_lunchbox_at(adv4_lb)) {
            saw_lb_consumed = true;
        } else if (saw_lb_consumed) {
            saw_lb_restored = true;
            break;
        }
    }
    ASSERT_TRUE(saw_lb_consumed);
    ASSERT_TRUE(saw_lb_restored);
    ASSERT_TRUE((dir.completed_mask() & (1u << 12u)) == 0u);
    ASSERT_TRUE(sim.grid().has_lunchbox_at(adv4_lb));

    // Line up all 4 freshly respawned Workers onto kAdv4StagingTiles until all 4 stand adjacent & idle -> marquee activates!
    dup_workers.clear();
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kPlayerTeam) dup_workers.push_back(a.id);
    }
    ASSERT_EQ(dup_workers.size(), 4u);
    constexpr std::array<size_t, 4> kStageAssign{{3u, 1u, 2u, 0u}};  // Closest ant takes East slot {14,10}; farthest takes West {12,10}
    for (size_t i = 0; i < dup_workers.size(); ++i) {
        const auto dst = tmap::kAdv4StagingTiles[kStageAssign[i]];
        sim.issue_group_move_order({dup_workers[i]}, sim::TileCoord{dst.x, dst.y});
    }
    for (int t = 0; t < 240; ++t) {
        tick_sim(sim, dir, sel, 1);
        bool all_staged_idle = true;
        for (size_t i = 0; i < dup_workers.size(); ++i) {
            const auto dst = tmap::kAdv4StagingTiles[kStageAssign[i]];
            const auto& u = sim.get_unit(dup_workers[i]);
            if (u.pos.x != dst.x || u.pos.y != dst.y ||
                u.state != sim::UnitState::Idle || u.loco_action != sim::AntUnit::kActionIdle) {
                all_staged_idle = false;
                break;
            }
        }
        if (all_staged_idle) break;
    }
    ASSERT_TRUE(dir.snapshot().marquee_guide.active);

    // Issue simultaneous GroupMove of all 4 lined-up Workers onto the lunchbox -> duplicates cleanly!
    TutorialSelectionView dup_sel{};
    dup_sel.selected_ant_ids = dup_workers;
    dup_sel.is_multi_select = true;
    sim.issue_group_move_order(dup_workers, adv4_lb);
    for (int i = 0; i < 80 && (dir.completed_mask() & (1u << 12u)) == 0u; ++i) {
        tick_sim(sim, dir, dup_sel, 1);
    }
    ASSERT_TRUE((dir.completed_mask() & (1u << 12u)) != 0u);

    // Adv 5: Islands Bomb-Jump Food Round-Trip & 20% Duds (outbound -> harvest -> return holding food -> bank!).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvBombJumpFood);
    ASSERT_EQ(dir.current_step(), 0u);
    const uint32_t bomber = dir.take_auto_select_ant_id();
    ASSERT_TRUE(bomber != 0u);

    const sim::TileCoord out_bomb{tmap::kAdv5OutBombTile.x, tmap::kAdv5OutBombTile.y};
    const sim::TileCoord out_shore{tmap::kAdv5OutLaunchShore.x, tmap::kAdv5OutLaunchShore.y};
    const sim::TileCoord island_shore{tmap::kAdv5IslandLandingTile.x, tmap::kAdv5IslandLandingTile.y};
    const sim::TileCoord ret_bomb{tmap::kAdv5ReturnBombTile.x, tmap::kAdv5ReturnBombTile.y};

    // 5a: Outbound jump (+4 East across 2 water tiles, retrying cleanly if 20% dud rolls).
    for (int attempt = 0; attempt < 12 && dir.current_step() == 0u; ++attempt) {
        if (sim.get_unit(bomber).pos != out_shore) {
            sim.issue_group_move_order({bomber}, out_shore);
            for (int t = 0; t < 100 && !(sim.get_unit(bomber).pos == out_shore && sim.get_unit(bomber).state == sim::UnitState::Idle); ++t) {
                tick_sim(sim, dir, sel, 1);
            }
        }
        if (!sim.grid().has_bomb_at(out_bomb)) {
            sim.issue_group_special_order({bomber}, out_bomb);
            for (int t = 0; t < 120 && !(sim.grid().has_bomb_at(out_bomb) && sim.get_unit(bomber).state == sim::UnitState::Idle); ++t) {
                tick_sim(sim, dir, sel, 1);
            }
        }
        TutorialSelectionView shift_sel{};
        shift_sel.selected_ant_ids = {bomber};
        shift_sel.is_multi_select = true;
        sim.issue_group_move_order({bomber}, out_bomb);
        for (int t = 0; t < 140 && dir.current_step() == 0u; ++t) {
            tick_sim(sim, dir, shift_sel, 1);
            const auto& b = sim.get_unit(bomber);
            if (!sim.grid().has_bomb_at(out_bomb) && !b.frozen && b.state == sim::UnitState::Idle &&
                b.loco_action == sim::AntUnit::kActionIdle) {
                break;
            }
        }
    }
    ASSERT_EQ(dir.current_step(), 1u);

    auto wait_bomber_idle = [&]() {
        for (int t = 0; t < 140; ++t) {
            const auto& b = sim.get_unit(bomber);
            if (!b.frozen && b.state == sim::UnitState::Idle && b.loco_action == sim::AntUnit::kActionIdle) break;
            tick_sim(sim, dir, sel, 1);
        }
    };
    wait_bomber_idle();

    // 5b: Harvest island Pretzel (verify dead-center beacon at (17.0, 36.0)) -> advances to 5c!
    ASSERT_FALSE(dir.beacons().empty());
    ASSERT_TRUE(std::abs(dir.beacons()[0].tile_x - static_cast<float>(tmap::kAdv5IslandFoodAnchor.x)) < 1e-3f);
    ASSERT_TRUE(std::abs(dir.beacons()[0].tile_y - static_cast<float>(tmap::kAdv5IslandFoodAnchor.y)) < 1e-3f);
    sim.issue_group_move_order({bomber}, sim::TileCoord{tmap::kAdv5IslandFoodAnchor.x, tmap::kAdv5IslandFoodAnchor.y});
    for (int t = 0; t < 200 && dir.current_step() == 1u; ++t) {
        tick_sim(sim, dir, sel, 1);
    }
    ASSERT_EQ(dir.current_step(), 2u);
    wait_bomber_idle();

    // 5c: Plant return bomb at (14,36), Shift-Drag jump West back to mainland holding food, and bank at Green Hill!
    for (int attempt = 0; attempt < 12 && sim.get_unit(bomber).pos.x > 10; ++attempt) {
        if (sim.get_unit(bomber).pos != island_shore) {
            sim.issue_group_move_order({bomber}, island_shore);
            for (int t = 0; t < 120 && !(sim.get_unit(bomber).pos == island_shore && sim.get_unit(bomber).state == sim::UnitState::Idle); ++t) {
                tick_sim(sim, dir, sel, 1);
            }
        }
        if (!sim.grid().has_bomb_at(ret_bomb)) {
            sim.issue_group_special_order({bomber}, ret_bomb);
            for (int t = 0; t < 120 && !(sim.grid().has_bomb_at(ret_bomb) && sim.get_unit(bomber).state == sim::UnitState::Idle); ++t) {
                tick_sim(sim, dir, sel, 1);
            }
        }
        TutorialSelectionView shift_sel{};
        shift_sel.selected_ant_ids = {bomber};
        shift_sel.is_multi_select = true;
        sim.issue_group_move_order({bomber}, ret_bomb);
        for (int t = 0; t < 140; ++t) {
            tick_sim(sim, dir, shift_sel, 1);
            const auto& b = sim.get_unit(bomber);
            if (!sim.grid().has_bomb_at(ret_bomb) && !b.frozen && b.state == sim::UnitState::Idle &&
                b.loco_action == sim::AntUnit::kActionIdle) {
                break;
            }
        }
    }
    ASSERT_LE(sim.get_unit(bomber).pos.x, 10);
    ASSERT_TRUE(sim.get_unit(bomber).is_holding());
    sim.issue_group_move_order({bomber}, sim::TileCoord{tmap::kGreenHillEntrance.x, tmap::kGreenHillEntrance.y});
    for (int t = 0; t < 600 && (dir.completed_mask() & (1u << 13u)) == 0u; ++t) {
        tick_sim(sim, dir, sel, 1);
    }
    ASSERT_TRUE((dir.completed_mask() & (1u << 13u)) != 0u);

    // Adv 6: Standalone 2v1 Regular Worker Ping-Pong KO -> advances cleanly to standalone Adv 7 (Mud Humping)!
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvWorkerPingPong);
    ASSERT_EQ(dir.current_step(), 0u);

    uint32_t worker_a = 0u;
    uint32_t worker_b = 0u;
    uint32_t red_6a = 0u;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kPlayerTeam && a.type == sim::AntType::Worker) {
            if (a.tile_x == tmap::kAdv6aWorkerASpawn.x) worker_a = a.id;
            else if (a.tile_x == tmap::kAdv6aWorkerBSpawn.x) worker_b = a.id;
        } else if (a.player_id == tmap::kEnemyTeam && a.tile_y == tmap::kAdv6aRedSpawn.y) {
            red_6a = a.id;
        }
    }
    ASSERT_TRUE(worker_a != 0u && worker_b != 0u && red_6a != 0u);
    ASSERT_EQ(sim.get_unit(red_6a).hp, 10u);

    bool saw_mid_pingpong_still_active = false;
    int hit9_flight_ticks = 0;
    bool hit10_queued = false;
    sim.issue_group_attack_order({worker_a}, sim::TileCoord{tmap::kAdv6aRedSpawn.x, tmap::kAdv6aRedSpawn.y});
    for (int t = 0; t < 650 && (dir.completed_mask() & (1u << 14u)) == 0u; ++t) {
        tick_sim(sim, dir, sel, 1);
        const auto& r = sim.get_unit(red_6a);
        if (r.removed) continue;
        if (r.hp == 5u && (dir.completed_mask() & (1u << 14u)) == 0u) saw_mid_pingpong_still_active = true;
        // On Hit #9 (1 HP flying East onto {32,34}), pre-time Worker B right as aggh901 finishes before 1-HP flee!
        if (r.hp == 1u && r.loco_action == sim::AntUnit::kActionHit &&
            r.pos.x == tmap::kAdv6aRedBounceEastTile.x && r.pos.y == tmap::kAdv6aRedBounceEastTile.y) {
            ++hit9_flight_ticks;
            if (!hit10_queued && hit9_flight_ticks >= 9) {
                hit10_queued = true;
                sim.issue_group_attack_order({worker_b}, r.pos);
            }
            continue;
        }
        const bool attackable = !r.engaged && r.loco_action != sim::AntUnit::kActionHit &&
                                r.loco_action != sim::AntUnit::kActionDeath;
        if (!attackable) continue;
        if (r.pos.x == tmap::kAdv6aRedBounceEastTile.x && r.pos.y == tmap::kAdv6aRedBounceEastTile.y &&
            sim.get_unit(worker_b).loco_action == sim::AntUnit::kActionIdle && !sim.has_pending_path(worker_b)) {
            sim.issue_group_attack_order({worker_b}, r.pos);
        } else if (r.pos.x == tmap::kAdv6aRedSpawn.x && r.pos.y == tmap::kAdv6aRedSpawn.y &&
                   sim.get_unit(worker_a).loco_action == sim::AntUnit::kActionIdle && !sim.has_pending_path(worker_a)) {
            sim.issue_group_attack_order({worker_a}, r.pos);
        } else if (r.hp == 1u && !sim.has_pending_path(worker_b)) {
            sim.issue_group_attack_order({worker_b}, r.pos);
        }
    }
    ASSERT_TRUE(saw_mid_pingpong_still_active);
    ASSERT_TRUE(sim.get_unit(red_6a).removed);
    ASSERT_EQ(sim.get_unit(red_6a).death_status, sim::DeathStatus::CombatKilled);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) != 0u);

    // Adv 7: Standalone Thief 23-Tile 2-Wide East-Bound Mud Humping Chase!
    // Verify Reset inside Mud Humping stays strictly in Mud Humping (never replaying Ping-Pong!).
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvMudHumping);
    dir.restart_lesson(sim);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvMudHumping);
    const uint32_t mud_thief = dir.take_auto_select_ant_id();
    ASSERT_TRUE(mud_thief != 0u);
    ASSERT_EQ(sim.get_unit(mud_thief).type, sim::AntType::Thief);
    uint32_t mud_red = 0u;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kEnemyTeam && a.tile_y == tmap::kAdv6bRedFleeSpawn.y) mud_red = a.id;
    }
    ASSERT_TRUE(mud_red != 0u);

    const sim::TileCoord finish{tmap::kAdv6bFinishTile.x, tmap::kAdv6bFinishTile.y};
    const sim::TileCoord alt_click{tmap::kAdv6bAltClickTile.x, tmap::kAdv6bAltClickTile.y};
    sim.issue_group_move_order({mud_thief}, finish);
    int32_t last_gx = tmap::kAdv6bChaserSpawn.x;
    bool use_alt = true;
    for (int t = 0; t < 480 && (dir.completed_mask() & (1u << 15u)) == 0u; ++t) {
        tick_sim(sim, dir, sel, 1);
        const auto& g = sim.get_unit(mud_thief);
        const auto& r = sim.get_unit(mud_red);
        if (g.pos.x > last_gx) {
            last_gx = g.pos.x;
            if (g.pos.chebyshev_dist(r.pos) <= 2) {
                sim.issue_group_attack_order({mud_thief}, r.pos);
            } else {
                sim.issue_group_move_order({mud_thief}, use_alt ? alt_click : finish);
                use_alt = !use_alt;
            }
        }
    }
    ASSERT_TRUE((dir.completed_mask() & (1u << 15u)) != 0u);
    ASSERT_FALSE(dir.is_advanced_graduated());

    // Adv 8: Firing In Enemy Base (8-tile gate ring around Red Anthill {38,16}: 5 pre-lit + ignite final 3 incl. SW corner!)
    tick_sim(sim, dir, sel, 40);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvFireEnemyBase);
    const uint32_t fire_ant = dir.take_auto_select_ant_id();
    ASSERT_TRUE(fire_ant != 0u);
    ASSERT_EQ(sim.get_unit(fire_ant).type, sim::AntType::Fire);
    for (const auto& t : tmap::kAdv7PreLitFireTiles) {
        ASSERT_TRUE(sim.grid().has_fire_at(sim::TileCoord{t.x, t.y}));
    }
    for (const auto& t : tmap::kAdv7TargetFireTiles) {
        ASSERT_FALSE(sim.grid().has_fire_at(sim::TileCoord{t.x, t.y}));
    }
    bool saw_sw_corner_beacon = false;
    for (const auto& b : dir.beacons()) {
        if (b.label == "SW Corner!") saw_sw_corner_beacon = true;
    }
    ASSERT_EQ(dir.beacons().size(), 3u);
    ASSERT_TRUE(saw_sw_corner_beacon);

    (void)dir.take_pending_sfx();
    for (const auto& t : tmap::kAdv7TargetFireTiles) {
        const sim::TileCoord tc{t.x, t.y};
        sim.issue_group_special_order({fire_ant}, tc);
        for (int tick = 0; tick < 240 && !sim.grid().has_fire_at(tc); ++tick) {
            tick_sim(sim, dir, sel, 1);
        }
        ASSERT_TRUE(sim.grid().has_fire_at(tc));
    }
    tick_sim(sim, dir, sel, 2);
    ASSERT_TRUE((dir.completed_mask() & (1u << 16u)) != 0u);
    ASSERT_EQ(dir.completed_mask() & kAdvancedCompleteMask, kAdvancedCompleteMask);
    ASSERT_TRUE(dir.is_advanced_graduated());
    ASSERT_EQ(dir.take_pending_sfx(), TutorialSfx::TrackGraduated);

    tick_sim(sim, dir, sel, 40);
    ASSERT_TRUE(dir.is_sandbox());
    ASSERT_EQ(dir.graduation_mode(), TutorialGraduationMode::AdvancedComplete);
    ASSERT_EQ(dir.snapshot().title, std::string("Advanced Tech Complete!"));
}

void test_adv_ping_pong_strict_rules() {
    sim::SimulationEngine sim;
    ASSERT_TRUE(load_tutorial_sim(sim));

    TutorialDirector dir;
    dir.start(sim, TutorialControlScheme::Authentic1998);
    TutorialSelectionView sel{};
    dir.jump_to_lesson(sim, TutorialLessonId::AdvWorkerPingPong, true);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::AdvWorkerPingPong);

    auto find_actors = [&](uint32_t& wa, uint32_t& wb, uint32_t& red) {
        wa = 0u;
        wb = 0u;
        red = 0u;
        for (const auto& a : sim.get_world_state().ants) {
            if (a.player_id == tmap::kPlayerTeam && a.hp > 0u) {
                if (a.tile_x == tmap::kAdv6aWorkerASpawn.x && a.tile_y == tmap::kAdv6aWorkerASpawn.y) wa = a.id;
                else if (a.tile_x == tmap::kAdv6aWorkerBSpawn.x && a.tile_y == tmap::kAdv6aWorkerBSpawn.y) wb = a.id;
            } else if (a.player_id == tmap::kEnemyTeam && a.hp > 0u &&
                       tmap::kAdv6aArenaRect.contains(tmap::TilePos{a.tile_x, a.tile_y})) {
                red = a.id;
            }
        }
    };

    auto has_beacon_label = [&](const std::string& needle) {
        for (const auto& b : dir.beacons()) {
            if (b.label == needle) return true;
        }
        return false;
    };

    auto wait_red_settled = [&](uint32_t red_id) {
        for (int t = 0; t < 60; ++t) {
            const auto& r = sim.get_unit(red_id);
            if (r.removed) break;
            if (!r.engaged && r.loco_action != sim::AntUnit::kActionHit &&
                r.loco_action != sim::AntUnit::kActionDeath &&
                r.loco_action != sim::AntUnit::kActionStun) {
                break;
            }
            tick_sim(sim, dir, sel, 1);
        }
    };

    auto wait_hp_drop = [&](uint32_t red_id, uint16_t from_hp) {
        for (int t = 0; t < 120; ++t) {
            tick_sim(sim, dir, sel, 1);
            const auto& r = sim.get_unit(red_id);
            if (r.removed || r.hp < from_hp) break;
        }
    };

    // 1. Initial highlight points to Worker A; after Hit #1 (A -> East), switches to Worker B.
    uint32_t wa = 0u, wb = 0u, red = 0u;
    find_actors(wa, wb, red);
    ASSERT_TRUE(wa != 0u && wb != 0u && red != 0u);
    ASSERT_TRUE(has_beacon_label("Next: Worker A"));
    ASSERT_FALSE(has_beacon_label("Next: Worker B"));

    sim.issue_group_attack_order({wa}, sim::TileCoord{tmap::kAdv6aRedSpawn.x, tmap::kAdv6aRedSpawn.y});
    wait_hp_drop(red, 10u);
    ASSERT_EQ(sim.get_unit(red).hp, 9u);
    ASSERT_TRUE(has_beacon_label("Next: Worker B"));
    ASSERT_FALSE(has_beacon_label("Next: Worker A"));

    // 2. Negative: Double-hit by Worker A -> resets immediately with WarnCrimson toast & full 10-HP Red respawn.
    wait_red_settled(red);
    ASSERT_EQ(sim.get_unit(red).pos, (sim::TileCoord{tmap::kAdv6aRedBounceEastTile.x, tmap::kAdv6aRedBounceEastTile.y}));
    sim.issue_group_attack_order({wa}, sim.get_unit(red).pos);
    bool saw_double_hit_reset = false;
    for (int t = 0; t < 120; ++t) {
        tick_sim(sim, dir, sel, 1);
        if (dir.snapshot().toast_tone == TutorialToastTone::WarnCrimson &&
            dir.snapshot().toast_text.find("Double-hit") != std::string::npos) {
            saw_double_hit_reset = true;
            break;
        }
    }
    ASSERT_TRUE(saw_double_hit_reset);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) == 0u);
    find_actors(wa, wb, red);
    ASSERT_TRUE(wa != 0u && wb != 0u && red != 0u);
    ASSERT_EQ(sim.get_unit(red).hp, 10u);
    ASSERT_TRUE(has_beacon_label("Next: Worker A"));

    // 3. Negative: Same-direction knockback (dot(dir, prev_dir) >= 0) even with alternating attackers A -> B!
    // Worker A hits Red East ({31,34} -> {32,34}), then Worker B moves to {31,34} West of Red and hits Red East again!
    sim.issue_group_attack_order({wa}, sim::TileCoord{tmap::kAdv6aRedSpawn.x, tmap::kAdv6aRedSpawn.y});
    wait_hp_drop(red, 10u);
    wait_red_settled(red);
    ASSERT_EQ(sim.get_unit(red).hp, 9u);
    ASSERT_EQ(sim.get_unit(red).pos, (sim::TileCoord{32, 34}));

    ASSERT_TRUE(sim.reset_unit_for_scenario(wb, sim::AntType::Worker, sim::TileCoord{31, 34}));
    sim.issue_group_attack_order({wb}, sim::TileCoord{32, 34});
    bool saw_same_dir_reset = false;
    for (int t = 0; t < 120; ++t) {
        tick_sim(sim, dir, sel, 1);
        if (dir.snapshot().toast_tone == TutorialToastTone::WarnCrimson &&
            dir.snapshot().toast_text.find("Knockback") != std::string::npos) {
            saw_same_dir_reset = true;
            break;
        }
    }
    ASSERT_TRUE(saw_same_dir_reset);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) == 0u);
    find_actors(wa, wb, red);
    ASSERT_TRUE(wa != 0u && wb != 0u && red != 0u);
    ASSERT_EQ(sim.get_unit(red).hp, 10u);

    // 4. Negative: Worker class morph cheese -> resets cleanly and restores Worker class.
    ASSERT_TRUE(sim.reset_unit_for_scenario(wa, sim::AntType::Combat, sim::TileCoord{tmap::kAdv6aWorkerASpawn.x, tmap::kAdv6aWorkerASpawn.y}));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);
    ASSERT_TRUE(dir.snapshot().toast_text.find("Worker") != std::string::npos);
    ASSERT_EQ(sim.get_unit(wa).type, sim::AntType::Worker);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) == 0u);
    find_actors(wa, wb, red);
    ASSERT_TRUE(wa != 0u && wb != 0u && red != 0u);

    // 5. Negative: Arena bounds escape & drowning cheese -> resets cleanly and never completes.
    ASSERT_TRUE(sim.reset_unit_for_scenario(red, sim::AntType::Worker, sim::TileCoord{31, 37}));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);
    ASSERT_TRUE(dir.snapshot().toast_text.find("arena") != std::string::npos);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) == 0u);
    find_actors(wa, wb, red);
    ASSERT_TRUE(red != 0u);

    // Simulate Red drowning inside/near water: mark drowning state on water tile {31, 38}.
    ASSERT_TRUE(sim.reset_unit_for_scenario(red, sim::AntType::Worker, sim::TileCoord{31, 38}));
    sim.get_unit(red).loco_action = sim::AntUnit::kActionDrown;
    sim.get_unit(red).state = sim::UnitState::Drowning;
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);
    ASSERT_TRUE(dir.snapshot().toast_text.find("drowning") != std::string::npos);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) == 0u);
    find_actors(wa, wb, red);
    ASSERT_TRUE(red != 0u);

    // Instant non-Worker kill cheese -> resets cleanly and never completes.
    sim.kill_unit(red);
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) == 0u);
    find_actors(wa, wb, red);
    ASSERT_TRUE(wa != 0u && wb != 0u && red != 0u);

    // 6. Negative: Double-hit on Hit #10 (1 -> 0 HP) after 9 valid alternating hits MUST NOT complete!
    // Land 9 valid alternating opposing hits (A->B->A->B->A->B->A->B->A) leaving Red at 1 HP on {32, 34}.
    for (int hit = 1; hit <= 9; ++hit) {
        const uint32_t attacker = (hit % 2 == 1) ? wa : wb;
        const uint16_t cur_hp = sim.get_unit(red).hp;
        sim.issue_group_attack_order({attacker}, sim.get_unit(red).pos);
        wait_hp_drop(red, cur_hp);
        ASSERT_EQ(sim.get_unit(red).hp, static_cast<uint16_t>(10 - hit));
        if (hit < 9) wait_red_settled(red);
    }
    ASSERT_EQ(sim.get_unit(red).hp, 1u);
    ASSERT_TRUE(has_beacon_label("Next: Worker B"));
    // Place Worker A adjacent to 1-HP Red right as hit-9 flight lands and have Worker A strike Hit #10 (double-hit!).
    for (int t = 0; t < 30; ++t) {
        const auto& r = sim.get_unit(red);
        if (!r.engaged && r.loco_action != sim::AntUnit::kActionHit) break;
        tick_sim(sim, dir, sel, 1);
    }
    ASSERT_TRUE(sim.reset_unit_for_scenario(wa, sim::AntType::Worker, sim::TileCoord{sim.get_unit(red).pos.x - 1, sim.get_unit(red).pos.y}));
    sim.execute_melee_attack(wa, red);
    ASSERT_EQ(sim.get_unit(red).hp, 0u);
    dir.update(sim, sel, 0.05f);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);
    ASSERT_TRUE(dir.snapshot().toast_text.find("Double-hit") != std::string::npos);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) == 0u);

    // 7. Positive: Valid 10-hit alternating opposing Ping-Pong kill completes cleanly!
    find_actors(wa, wb, red);
    ASSERT_TRUE(wa != 0u && wb != 0u && red != 0u);
    ASSERT_EQ(sim.get_unit(red).hp, 10u);
    int hit9_flight_ticks = 0;
    bool hit10_queued = false;
    sim.issue_group_attack_order({wa}, sim::TileCoord{tmap::kAdv6aRedSpawn.x, tmap::kAdv6aRedSpawn.y});
    for (int t = 0; t < 650 && (dir.completed_mask() & (1u << 14u)) == 0u; ++t) {
        tick_sim(sim, dir, sel, 1);
        const auto& r = sim.get_unit(red);
        if (r.removed) continue;
        if (r.hp == 1u && r.loco_action == sim::AntUnit::kActionHit &&
            r.pos.x == tmap::kAdv6aRedBounceEastTile.x && r.pos.y == tmap::kAdv6aRedBounceEastTile.y) {
            ++hit9_flight_ticks;
            if (!hit10_queued && hit9_flight_ticks >= 9) {
                hit10_queued = true;
                sim.issue_group_attack_order({wb}, r.pos);
            }
            continue;
        }
        const bool attackable = !r.engaged && r.loco_action != sim::AntUnit::kActionHit &&
                                r.loco_action != sim::AntUnit::kActionDeath;
        if (!attackable) continue;
        if (r.pos.x == tmap::kAdv6aRedBounceEastTile.x && r.pos.y == tmap::kAdv6aRedBounceEastTile.y &&
            sim.get_unit(wb).loco_action == sim::AntUnit::kActionIdle && !sim.has_pending_path(wb)) {
            sim.issue_group_attack_order({wb}, r.pos);
        } else if (r.pos.x == tmap::kAdv6aRedSpawn.x && r.pos.y == tmap::kAdv6aRedSpawn.y &&
                   sim.get_unit(wa).loco_action == sim::AntUnit::kActionIdle && !sim.has_pending_path(wa)) {
            sim.issue_group_attack_order({wa}, r.pos);
        } else if (r.hp == 1u && !sim.has_pending_path(wb)) {
            sim.issue_group_attack_order({wb}, r.pos);
        }
    }
    ASSERT_TRUE(sim.get_unit(red).removed);
    ASSERT_EQ(sim.get_unit(red).death_status, sim::DeathStatus::CombatKilled);
    ASSERT_TRUE((dir.completed_mask() & (1u << 14u)) != 0u);
}

void test_director_basic_lesson_9_tactical_pings() {
    sim::SimulationEngine sim;
    ASSERT_TRUE(load_tutorial_sim(sim));

    // Verify catalog metadata & live hotkey formatting for QuickPing.
    const auto& cat = tutorial_lesson_catalog();
    ASSERT_EQ(cat.size(), static_cast<size_t>(18u));
    ASSERT_EQ(cat[8].id, TutorialLessonId::TacticalPings);
    ASSERT_EQ(cat[8].track, TutorialTrack::Basic);
    ASSERT_EQ(cat[8].track_index, 8u);
    ASSERT_EQ(tutorial_lesson_track(TutorialLessonId::TacticalPings), TutorialTrack::Basic);
    ASSERT_EQ(tutorial_lesson_track(TutorialLessonId::AdvWalkOverPowerUp), TutorialTrack::Advanced);
    ASSERT_EQ(tutorial_lesson_track(TutorialLessonId::GraduationSandbox), TutorialTrack::Sandbox);

    HotkeyMap hk = HotkeyMap::defaults();
    TutorialDirector dir;
    dir.start(sim, TutorialControlScheme::Authentic1998, &hk);
    ASSERT_EQ(dir.hints().quick_ping_key(), std::string("G"));
    ASSERT_EQ(dir.hints().ping_wheel_key(), std::string("Alt / G + Click"));
    (void)hk.set_from_string(HotkeyAction::QuickPing, "V");
    ASSERT_EQ(dir.hints().quick_ping_key(), std::string("V"));
    ASSERT_EQ(dir.hints().ping_wheel_key(), std::string("Alt / V + Click"));

    TutorialSelectionView sel{};
    dir.jump_to_lesson(sim, TutorialLessonId::TacticalPings, true);
    ASSERT_EQ(dir.current_lesson(), TutorialLessonId::TacticalPings);
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_EQ(sim.alliance_of(tmap::kPlayerTeam), tmap::kBlueTeam);
    ASSERT_EQ(sim.alliance_of(tmap::kBlueTeam), tmap::kPlayerTeam);
    ASSERT_FALSE(dir.snapshot().chips.empty());
    ASSERT_EQ(dir.snapshot().chips.front().key_badge, std::string("Alt / V + Click"));

    auto tile_to_wx = [](int32_t tx) { return (static_cast<float>(tx) + 0.5f) * 32.0f; };
    auto tile_to_wy = [](int32_t ty) { return (static_cast<float>(ty) + 0.5f) * 32.0f; };
    auto find_blue_non_anchor = [&]() -> uint32_t {
        for (const auto& a : sim.get_world_state().ants) {
            if (a.player_id == tmap::kBlueTeam && a.hp > 0u &&
                !(a.tile_x == tmap::kBlueAnchorSpawn.x && a.tile_y == tmap::kBlueAnchorSpawn.y)) {
                return a.id;
            }
        }
        return 0u;
    };
    auto find_red_non_anchor = [&]() -> uint32_t {
        for (const auto& a : sim.get_world_state().ants) {
            if (a.player_id == tmap::kEnemyTeam && a.hp > 0u &&
                !(a.tile_x == tmap::kRedAnchorSpawn.x && a.tile_y == tmap::kRedAnchorSpawn.y)) {
                return a.id;
            }
        }
        return 0u;
    };

    // Step 0 (Danger): wrong ping kind does NOT advance and shows WarnCrimson toast.
    const uint32_t ally_worker = find_blue_non_anchor();
    const uint32_t danger_enemy = find_red_non_anchor();
    ASSERT_TRUE(ally_worker != 0u && danger_enemy != 0u);
    const auto enemy0_pos = sim.get_unit(danger_enemy).pos;
    dir.notify_tactical_ping(PingKind::Missing, tile_to_wx(enemy0_pos.x), tile_to_wy(enemy0_pos.y));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);

    // Step 0 (Danger): right kind but far away does NOT advance.
    dir.notify_tactical_ping(PingKind::Danger, tile_to_wx(2), tile_to_wy(2));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 0u);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);

    // Step 0 (Danger): valid Danger ping near enemy triggers Blue ally worker retreat and advances to Step 1.
    const int32_t ally_start_x = sim.get_unit(ally_worker).pos.x;
    const auto enemy0_live = sim.get_unit(danger_enemy).pos;
    dir.notify_tactical_ping(PingKind::Danger, tile_to_wx(enemy0_live.x), tile_to_wy(enemy0_live.y));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::SuccessEmerald);
    tick_sim(sim, dir, sel, 16);
    ASSERT_TRUE(sim.get_unit(ally_worker).pos.x < ally_start_x || sim.has_pending_path(ally_worker));
    tick_sim(sim, dir, sel, 15);
    ASSERT_EQ(dir.current_step(), 1u);

    // Step 1 (Assistance): wrong ping kind & far ping do NOT advance.
    const uint32_t green_hero = find_green_ant_of_type(sim.get_world_state(), sim::AntType::Worker);
    const uint32_t ally_combat = find_blue_non_anchor();
    ASSERT_TRUE(green_hero != 0u && ally_combat != 0u);
    ASSERT_EQ(sim.get_unit(ally_combat).type, sim::AntType::Combat);
    const auto hero1_pos = sim.get_unit(green_hero).pos;

    dir.notify_tactical_ping(PingKind::Danger, tile_to_wx(hero1_pos.x), tile_to_wy(hero1_pos.y));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);

    dir.notify_tactical_ping(PingKind::Assistance, tile_to_wx(2), tile_to_wy(2));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 1u);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);

    // Valid Assistance ping near player's ant triggers Blue Combat Ant rescue charge and advances to Step 2.
    const int32_t combat_start_x = sim.get_unit(ally_combat).pos.x;
    dir.notify_tactical_ping(PingKind::Assistance, tile_to_wx(hero1_pos.x), tile_to_wy(hero1_pos.y));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::SuccessEmerald);
    tick_sim(sim, dir, sel, 16);
    ASSERT_TRUE(sim.get_unit(ally_combat).pos.x > combat_start_x ||
                sim.get_unit(ally_combat).pos.y < tmap::kLesson9AllyCombatSpawn.y ||
                sim.has_pending_path(ally_combat));
    tick_sim(sim, dir, sel, 20);
    ASSERT_EQ(dir.current_step(), 2u);

    // Step 2 (Attack): Coach Card tip mentions Left = Missing; wrong ping kind & far ping do NOT advance.
    ASSERT_TRUE(dir.snapshot().tip.find("Missing") != std::string::npos);
    const uint32_t ally_atk = find_blue_non_anchor();
    const uint32_t enemy_atk = find_red_non_anchor();
    ASSERT_TRUE(ally_atk != 0u && enemy_atk != 0u);
    const auto enemy2_pos = sim.get_unit(enemy_atk).pos;

    dir.notify_tactical_ping(PingKind::Assistance, tile_to_wx(enemy2_pos.x), tile_to_wy(enemy2_pos.y));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_TRUE((dir.completed_mask() & (1u << 8u)) == 0u);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);

    dir.notify_tactical_ping(PingKind::Attack, tile_to_wx(2), tile_to_wy(2));
    tick_sim(sim, dir, sel, 1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_TRUE((dir.completed_mask() & (1u << 8u)) == 0u);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);

    // Valid Attack ping near Red target triggers Blue ally charge and completes Lesson 9!
    const int32_t ally_atk_start_x = sim.get_unit(ally_atk).pos.x;
    dir.notify_tactical_ping(PingKind::Attack, tile_to_wx(enemy2_pos.x), tile_to_wy(enemy2_pos.y));
    tick_sim(sim, dir, sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 8u)) != 0u);
    tick_sim(sim, dir, sel, 16);
    ASSERT_TRUE(sim.get_unit(ally_atk).pos.x > ally_atk_start_x || sim.has_pending_path(ally_atk));

    // Jumping away from TacticalPings cleanly breaks the Green-Blue alliance.
    dir.jump_to_lesson(sim, TutorialLessonId::SelectAndMove, true);
    ASSERT_EQ(sim.alliance_of(tmap::kPlayerTeam), sim::ALLIANCE_NONE);
}

void test_audio_mixer_tutorial_chimes_pcm() {
    AudioMixer mixer;
    mixer.set_headless_mode(true);
    mixer.set_sound_volume(100);
    mixer.set_output_gain(1.0f);

    auto max_abs_sample = [](const std::vector<int16_t>& pcm) {
        int peak = 0;
        for (int16_t s : pcm) {
            const int v = std::abs(static_cast<int>(s));
            if (v > peak) peak = v;
        }
        return peak;
    };

    const uint32_t kChimes[] = {kTutorialSoundStep, kTutorialSoundLesson, kTutorialSoundGraduated, kLobbyReadyReminder};
    for (uint32_t id : kChimes) {
        mixer.stop_all();
        const int ch = mixer.play_sfx(id, 0.95f, 245, false, 0);
        ASSERT_GE(ch, 0);
        const std::vector<int16_t> pcm = mixer.render_frames(4096);
        ASSERT_EQ(pcm.size(), 4096u * 2u);
        ASSERT_GT(max_abs_sample(pcm), 150);
    }

    // Sound Volume 0 mutes tutorial chimes cleanly.
    mixer.stop_all();
    mixer.set_sound_volume(0);
    mixer.play_sfx(kTutorialSoundLesson, 1.0f, 245, false, 0);
    ASSERT_EQ(max_abs_sample(mixer.render_frames(4096)), 0);

    // Master output gain 0.0 mutes tutorial chimes cleanly after ramp settles.
    mixer.stop_all();
    mixer.set_sound_volume(100);
    mixer.set_output_gain(0.0f);
    (void)mixer.render_frames(2048);  // settle 12 ms gain ramp
    mixer.play_sfx(kTutorialSoundGraduated, 1.0f, 250, false, 0);
    ASSERT_EQ(max_abs_sample(mixer.render_frames(4096)), 0);
}

void test_tutorial_resets_custom_team_colors() {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    ApplicationConfig cfg;
    cfg.headless = true;
    cfg.start_menu = true;
    cfg.start_in_map_select = true;
    cfg.lan_port = 0;
    cfg.data_root = std::string(ANTS_SOURCE_DIR) + "/";
    cfg.anim_meta_path = cfg.data_root + "assets/metadata/anim_meta.bin";
    cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
    cfg.default_map_path = cfg.data_root + "assets/maps/TINY.LVL";
    cfg.custom_team_colors[1] = assets::ColorRGBA{255, 0, 255, 255};

    Application app;
    ASSERT_TRUE(app.init(cfg));
    app.map_select_3d().set_custom_colors(cfg.custom_team_colors);
    ASSERT_TRUE(app.custom_team_colors()[1].has_value());
    ASSERT_TRUE(app.hud().custom_team_colors()[1].has_value());
    ASSERT_TRUE(app.renderer().custom_team_colors()[1].has_value());
    ASSERT_TRUE(app.map_select_3d().custom_colors()[1].has_value());

    ASSERT_TRUE(app.start_tutorial());
    ASSERT_FALSE(team_colors::has_overrides(app.custom_team_colors()));
    ASSERT_FALSE(team_colors::has_overrides(app.hud().custom_team_colors()));
    ASSERT_FALSE(team_colors::has_overrides(app.renderer().custom_team_colors()));
    ASSERT_FALSE(team_colors::has_overrides(app.map_select_3d().custom_colors()));
    app.shutdown();
}

void test_tutorial_music_switches_from_intro_to_ingame() {
    namespace fs = std::filesystem;
    const fs::path tmp_ini = fs::temp_directory_path() / "ants_test_tutorial_music.ini";
    std::error_code ec;
    fs::remove(tmp_ini, ec);

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    auto is_ingame_track = [](const std::string& path) {
        return path.find("ANTS2A") != std::string::npos ||
               path.find("ANTS2B") != std::string::npos ||
               path.find("ANTSFUN3") != std::string::npos;
    };

    // Path 1: Launched from Start Menu (where INTRO.mp3 is playing) -> must switch to gameplay music, then restore INTRO on exit!
    {
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_menu = true;
        cfg.start_in_map_select = true;
        cfg.lan_port = 0;
        cfg.data_root = std::string(ANTS_SOURCE_DIR) + "/";
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        cfg.midi_path = std::string(ANTS_SOURCE_DIR) + "/assets/audio/midi/INTRO.MID";
        cfg.default_map_path = std::string(ANTS_SOURCE_DIR) + "/assets/maps/TINY.LVL";
        cfg.settings_path = tmp_ini.string();

        Application app;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_TRUE(app.audio_mixer().music_filepath().find("INTRO") != std::string::npos);

        ASSERT_TRUE(app.start_tutorial());
        const std::string tut_music = app.audio_mixer().music_filepath();
        ASSERT_TRUE(tut_music.find("INTRO") == std::string::npos);
        ASSERT_TRUE(is_ingame_track(tut_music));

        app.exit_tutorial();
        ASSERT_TRUE(app.audio_mixer().music_filepath().find("INTRO") != std::string::npos);
        app.shutdown();
    }

    // Path 2: Launched directly via --tutorial CLI -> plays gameplay music immediately (never INTRO.mp3)!
    {
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.tutorial = true;
        cfg.start_menu = false;
        cfg.start_in_map_select = false;
        cfg.start_card_seconds = 0u;
        cfg.lan_port = 0;
        cfg.data_root = std::string(ANTS_SOURCE_DIR) + "/";
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        cfg.midi_path = std::string(ANTS_SOURCE_DIR) + "/assets/audio/midi/INTRO.MID";
        cfg.default_map_path = std::string(ANTS_SOURCE_DIR) + "/assets/maps/TINY.LVL";
        cfg.settings_path = tmp_ini.string();

        Application app;
        ASSERT_TRUE(app.init(cfg));
        const std::string cli_music = app.audio_mixer().music_filepath();
        ASSERT_TRUE(cli_music.find("INTRO") == std::string::npos);
        ASSERT_TRUE(is_ingame_track(cli_music));
        app.shutdown();
    }

    fs::remove(tmp_ini, ec);
}

void test_director_multi_tile_paint_steps_and_hud_integration() {
#if defined(SDL_MAJOR_VERSION) && SDL_MAJOR_VERSION >= 3
    constexpr uint16_t kTestModShift = SDL_KMOD_LSHIFT;
#else
    constexpr uint16_t kTestModShift = KMOD_LSHIFT;
#endif
    sim::SimulationEngine sim;
    ASSERT_TRUE(load_tutorial_sim(sim));

    TutorialDirector dir;
    dir.start(sim, TutorialControlScheme::Authentic1998);
    ASSERT_EQ(std::string(dir.hints().paint_drag()), "Hold Right-Drag");
    ASSERT_EQ(std::string(dir.hints().paint_box()), "Shift + Right-Drag");
    ASSERT_EQ(std::string(dir.hints().paint_edit()), "Ctrl + Right-Click/Drag");
    ASSERT_EQ(std::string(dir.hints().paint_promote()), "Ctrl + Left-Click");

    HUD hud;
    hud.init(tmap::kPlayerTeam, false);
    hud.set_sim_query(&sim);
    ViewportCamera cam;
    cam.set_view(hud.layout().view());

    auto sync_selection_view = [&]() -> TutorialSelectionView {
        TutorialSelectionView s{};
        s.selected_ant_ids = hud.get_selected_ant_ids();
        if (s.selected_ant_ids.empty() && hud.get_selected_ant_id() != 0u) {
            s.selected_ant_ids.push_back(hud.get_selected_ant_id());
        }
        s.selected_base_team_id = hud.get_selected_base_team_id();
        s.is_multi_select = hud.is_multi_select();
        s.special_painting = hud.is_special_painting();
        if (s.special_painting) {
            s.special_paint_shape = hud.special_paint().shape();
            s.special_paint_preview_count = static_cast<uint16_t>(
                std::min<size_t>(hud.special_paint().preview_tiles().size(), 65535u));
        }
        for (const auto& job : hud.special_queue().jobs()) {
            if (job.issuer != tmap::kPlayerTeam) continue;
            size_t cnt = job.pending_tiles.size();
            for (const auto& task : job.squad) {
                if (task.dispatched) ++cnt;
            }
            if (cnt > s.special_queue_tile_count) {
                s.special_queue_kind = job.kind;
                s.special_queue_tile_count = static_cast<uint16_t>(std::min<size_t>(cnt, 65535u));
            }
        }
        return s;
    };

    auto step_hud_sim = [&](int ticks, const std::function<bool()>& stop_pred = {}) {
        for (int i = 0; i < ticks; ++i) {
            if (stop_pred && stop_pred()) return;
            sim.tick();
            hud.update(sim.get_world_state(), 1u);
            hud.tick_special_queue(sim);
            dir.observe_audio_events(sim.poll_audio_events());
            dir.observe_news_events(sim.poll_news_events());
            dir.update(sim, sync_selection_view(), 0.05f);
            if (dir.take_clear_selection_request()) hud.clear_selection();
            if (const uint32_t sid = dir.take_auto_select_ant_id(); sid != 0u) hud.select_ant(sid);
        }
    };

    auto tile_sx = [&](int32_t tx) { return hud.layout().view().x + (tx * TILE_SIZE + TILE_SIZE / 2 - cam.world_x); };
    auto tile_sy = [&](int32_t ty) { return hud.layout().view().y + (ty * TILE_SIZE + TILE_SIZE / 2 - cam.world_y); };

    // 1. Bomber Step 2: real HUD Shift+Right-Drag filled 2x2 box + detonation soft-lock reset!
    dir.jump_to_lesson(sim, TutorialLessonId::BomberAnt, true);
    if (const uint32_t id = dir.take_auto_select_ant_id(); id != 0u) hud.select_ant(id);
    sim.grid_mut().place_bomb(static_cast<uint32_t>(tmap::kLesson5PlantTarget.x),
                              static_cast<uint32_t>(tmap::kLesson5PlantTarget.y), tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    step_hud_sim(1);
    ASSERT_EQ(dir.current_step(), 1u);
    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson5DefuseTarget.x, tmap::kLesson5DefuseTarget.y});
    sim.mark_world_state_dirty();
    sim::NewsEvent defused{};
    defused.target_player = tmap::kPlayerTeam;
    defused.string_id = sim::strings::kBombDefused;
    dir.observe_news_events({defused});
    step_hud_sim(1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_EQ(dir.snapshot().step_count, 3u);
    ASSERT_TRUE(dir.snapshot().marquee_guide.active);
    ASSERT_TRUE(dir.snapshot().marquee_guide.tile_paint);

    // Detonation during Step 2 resets cleanly & clears Zone 4 without completing Lesson 5.
    sim.grid_mut().place_bomb(static_cast<uint32_t>(tmap::kLesson5PaintTargets[0].x),
                              static_cast<uint32_t>(tmap::kLesson5PaintTargets[0].y), tmap::kPlayerTeam);
    sim::AudioEvent det{};
    det.sound_id = sim::SoundID::BombDetonate;
    dir.observe_audio_events({det});
    step_hud_sim(1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::WarnCrimson);
    ASSERT_FALSE(sim.grid().has_bomb_at(sim::TileCoord{tmap::kLesson5PaintTargets[0].x, tmap::kLesson5PaintTargets[0].y}));

    // Shift + Right-Drag 2x2 bomb box through real HUD -> detects FilledRect, hides guide during drag, plants all 4 bombs!
    cam.center_on(tmap::kLesson5CameraCenter.x * TILE_SIZE + 16,
                  tmap::kLesson5CameraCenter.y * TILE_SIZE + 16,
                  sim.grid().width(), sim.grid().height());
    hud.handle_mouse_down(tile_sx(tmap::kLesson5PaintTargets[0].x), tile_sy(tmap::kLesson5PaintTargets[0].y),
                          SDL_BUTTON_RIGHT, sim, cam, kTestModShift);
    hud.handle_mouse_motion(tile_sx(tmap::kLesson5PaintTargets[3].x), tile_sy(tmap::kLesson5PaintTargets[3].y), sim, cam);
    ASSERT_TRUE(hud.is_special_painting());
    ASSERT_EQ(hud.special_paint().shape(), sim::PaintShape::FilledRect);
    dir.update(sim, sync_selection_view(), 0.05f);
    ASSERT_FALSE(dir.snapshot().marquee_guide.active);
    hud.handle_mouse_up(tile_sx(tmap::kLesson5PaintTargets[3].x), tile_sy(tmap::kLesson5PaintTargets[3].y),
                        SDL_BUTTON_RIGHT, sim, cam, kTestModShift);
    step_hud_sim(1);
    ASSERT_TRUE(dir.saw_multi_tile_paint());
    ASSERT_TRUE(dir.saw_multi_tile_box());
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::SuccessEmerald);
    ASSERT_TRUE(dir.snapshot().toast_text.find("box") != std::string::npos);

    step_hud_sim(800, [&]() { return (dir.completed_mask() & (1u << 4u)) != 0u; });
    ASSERT_TRUE((dir.completed_mask() & (1u << 4u)) != 0u);
    for (const auto& p : tmap::kLesson5PaintTargets) {
        ASSERT_TRUE(sim.grid().has_bomb_at(sim::TileCoord{p.x, p.y}));
    }

    // 2. Fire Ant Step 2: real HUD Right-Drag 3-tile line -> detects Path multi-tile paint & lights all 3 flames!
    dir.jump_to_lesson(sim, TutorialLessonId::FireAnt, true);
    if (const uint32_t id = dir.take_auto_select_ant_id(); id != 0u) hud.select_ant(id);
    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6IgniteTarget.x),
                                  static_cast<uint32_t>(tmap::kLesson6IgniteTarget.y), tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    step_hud_sim(1);
    ASSERT_EQ(dir.current_step(), 1u);
    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson6ExtinguishTarget.x, tmap::kLesson6ExtinguishTarget.y});
    sim.mark_world_state_dirty();
    step_hud_sim(1);
    ASSERT_EQ(dir.current_step(), 2u);
    ASSERT_EQ(dir.snapshot().step_count, 3u);

    cam.center_on(tmap::kLesson6CameraCenter.x * TILE_SIZE + 16,
                  tmap::kLesson6CameraCenter.y * TILE_SIZE + 16,
                  sim.grid().width(), sim.grid().height());
    hud.handle_mouse_down(tile_sx(tmap::kLesson6PaintTargets.front().x), tile_sy(tmap::kLesson6PaintTargets.front().y),
                          SDL_BUTTON_RIGHT, sim, cam, 0u);
    hud.handle_mouse_motion(tile_sx(tmap::kLesson6PaintTargets.back().x), tile_sy(tmap::kLesson6PaintTargets.back().y), sim, cam);
    ASSERT_TRUE(hud.is_special_painting());
    hud.handle_mouse_up(tile_sx(tmap::kLesson6PaintTargets.back().x), tile_sy(tmap::kLesson6PaintTargets.back().y),
                        SDL_BUTTON_RIGHT, sim, cam, 0u);
    step_hud_sim(1);
    ASSERT_TRUE(dir.saw_multi_tile_paint());
    ASSERT_FALSE(dir.saw_multi_tile_box());
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::SuccessEmerald);

    step_hud_sim(800, [&]() { return (dir.completed_mask() & (1u << 5u)) != 0u; });
    ASSERT_TRUE((dir.completed_mask() & (1u << 5u)) != 0u);
    for (const auto& p : tmap::kLesson6PaintTargets) {
        ASSERT_TRUE(sim.grid().has_fire_at(sim::TileCoord{p.x, p.y}));
    }

    // 3. Swimmer Step 4: real HUD Right-Drag 2-tile North water bridge -> builds shore-first & completes!
    dir.jump_to_lesson(sim, TutorialLessonId::SwimmerAnt, true);
    const uint32_t swimmer = dir.take_auto_select_ant_id();
    ASSERT_TRUE(swimmer != 0u);
    hud.select_ant(swimmer);
    sim.reset_unit_for_scenario(swimmer, sim::AntType::Swimmer,
                                sim::TileCoord{tmap::kLesson7SwimTarget.x, tmap::kLesson7SwimTarget.y});
    step_hud_sim(1);
    sim.set_bridge_at(sim::TileCoord{tmap::kLesson7BridgeTarget.x, tmap::kLesson7BridgeTarget.y}, 4, sim::LIFETIME_180S_TICKS);
    sim.mark_world_state_dirty();
    step_hud_sim(1);
    std::vector<uint32_t> workers;
    for (const auto& a : sim.get_world_state().ants) {
        if (a.player_id == tmap::kPlayerTeam && a.type == sim::AntType::Worker) workers.push_back(a.id);
    }
    for (uint32_t wid : workers) {
        sim.reset_unit_for_scenario(wid, sim::AntType::Worker,
                                    sim::TileCoord{tmap::kLesson7RescueBeacon.x, tmap::kLesson7RescueBeacon.y});
    }
    step_hud_sim(1);
    ASSERT_EQ(dir.current_step(), 3u);
    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson7BridgeTarget.x, tmap::kLesson7BridgeTarget.y});
    sim.mark_world_state_dirty();
    step_hud_sim(1);
    ASSERT_EQ(dir.current_step(), 4u);
    ASSERT_EQ(dir.snapshot().step_count, 5u);

    cam.center_on(tmap::kLesson7CameraCenter.x * TILE_SIZE + 16,
                  tmap::kLesson7CameraCenter.y * TILE_SIZE + 16,
                  sim.grid().width(), sim.grid().height());
    hud.handle_mouse_down(tile_sx(tmap::kLesson7PaintTargets[0].x), tile_sy(tmap::kLesson7PaintTargets[0].y),
                          SDL_BUTTON_RIGHT, sim, cam, 0u);
    hud.handle_mouse_motion(tile_sx(tmap::kLesson7PaintTargets[1].x), tile_sy(tmap::kLesson7PaintTargets[1].y), sim, cam);
    ASSERT_TRUE(hud.is_special_painting());
    hud.handle_mouse_up(tile_sx(tmap::kLesson7PaintTargets[1].x), tile_sy(tmap::kLesson7PaintTargets[1].y),
                        SDL_BUTTON_RIGHT, sim, cam, 0u);
    step_hud_sim(1);
    ASSERT_TRUE(dir.saw_multi_tile_paint());
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::SuccessEmerald);

    step_hud_sim(1200, [&]() { return (dir.completed_mask() & (1u << 6u)) != 0u; });
    ASSERT_TRUE((dir.completed_mask() & (1u << 6u)) != 0u);
    for (const auto& p : tmap::kLesson7PaintTargets) {
        ASSERT_TRUE(sim.grid().get_cell(sim::TileCoord{p.x, p.y}).has_completed_bridge());
    }

    // 4. Single-tile placement fallback & modifier-click queue (special_painting=false, queue>=2):
    //    tile #1 without multi-tile queue shows InfoGold drag-paint nudge, and continuing still completes cleanly (zero soft-lock)!
    dir.restart_tutorial(sim);
    dir.jump_to_lesson(sim, TutorialLessonId::FireAnt, true);
    TutorialSelectionView plain_sel{};
    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6IgniteTarget.x),
                                  static_cast<uint32_t>(tmap::kLesson6IgniteTarget.y), tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, plain_sel, 1);
    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson6ExtinguishTarget.x, tmap::kLesson6ExtinguishTarget.y});
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, plain_sel, 1);
    ASSERT_EQ(dir.current_step(), 2u);

    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6PaintTargets[0].x),
                                  static_cast<uint32_t>(tmap::kLesson6PaintTargets[0].y), tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, plain_sel, 1);
    ASSERT_FALSE(dir.saw_multi_tile_paint());
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::InfoGold);
    ASSERT_TRUE(dir.snapshot().toast_text.find("Hold Right-Click & Drag") != std::string::npos);

    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6PaintTargets[1].x),
                                  static_cast<uint32_t>(tmap::kLesson6PaintTargets[1].y), tmap::kPlayerTeam);
    sim.grid_mut().place_firewall(static_cast<uint32_t>(tmap::kLesson6PaintTargets[2].x),
                                  static_cast<uint32_t>(tmap::kLesson6PaintTargets[2].y), tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, plain_sel, 1);
    ASSERT_TRUE((dir.completed_mask() & (1u << 5u)) != 0u);

    // Modifier-click queue (e.g. Ctrl+Right-Click adding tiles without drag-preview) also latches saw_multi_tile_paint.
    dir.jump_to_lesson(sim, TutorialLessonId::BomberAnt, true);
    sim.grid_mut().place_bomb(static_cast<uint32_t>(tmap::kLesson5PlantTarget.x),
                              static_cast<uint32_t>(tmap::kLesson5PlantTarget.y), tmap::kPlayerTeam);
    sim.mark_world_state_dirty();
    tick_sim(sim, dir, plain_sel, 1);
    sim.clear_cell_interactive_silent(sim::TileCoord{tmap::kLesson5DefuseTarget.x, tmap::kLesson5DefuseTarget.y});
    sim.mark_world_state_dirty();
    dir.observe_news_events({defused});
    tick_sim(sim, dir, plain_sel, 1);
    ASSERT_EQ(dir.current_step(), 2u);
    TutorialSelectionView ctrl_click_sel{};
    ctrl_click_sel.special_painting = false;
    ctrl_click_sel.special_queue_kind = sim::GroupSpecialKind::BomberPlant;
    ctrl_click_sel.special_queue_tile_count = 2u;
    tick_sim(sim, dir, ctrl_click_sel, 1);
    ASSERT_TRUE(dir.saw_multi_tile_paint());
    ASSERT_FALSE(dir.saw_multi_tile_box());
    ASSERT_EQ(dir.snapshot().toast_tone, TutorialToastTone::SuccessEmerald);

    // 5. TutorialOverlay3D renders tile_paint drag guides cleanly across box, horizontal line, and vertical bridge shapes.
    TutorialOverlay3D overlay;
    MockOverlayRenderer mock;
    const LayoutRect viewport{0, 0, 960, 540};
    ViewportCamera ocam{};
    ocam.set_view(viewport);
    ocam.set_origin(0.0, 0.0, 56, 44);
    TutorialHudSnapshot snap = dir.snapshot();
    snap.active = true;
    const TutorialMarqueeGuide shapes[3] = {
        {true, 8, 23, 9, 24, "Hold Right-Drag or Shift+Right-Drag", true},
        {true, 21, 23, 23, 23, "Hold Right-Click & Drag", true},
        {true, 36, 23, 36, 24, "Hold Right-Click & Drag", true},
    };
    for (const auto& g : shapes) {
        snap.marquee_guide = g;
        ocam.center_on(g.min_tile_x * 32 + 16, g.min_tile_y * 32 + 16, 56, 44);
        const int before = mock.fill_rects;
        overlay.render(mock, viewport, ocam, snap, 0.90f);
        overlay.render(mock, viewport, ocam, snap, 1.75f);
        ASSERT_GT(mock.fill_rects, before);
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    run_test_case("cli_arguments", test_cli_arguments);
    run_test_case("settings_game_menu_and_start_menu", test_settings_game_menu_and_start_menu);
    run_test_case("beacons_3d_emitter", test_beacons_3d_emitter);
    run_test_case("overlay_3d_layout_and_interaction", test_overlay_3d_layout_and_interaction);
    run_test_case("director_basic_track_8_lessons_and_graduation", test_director_basic_track_8_lessons_and_graduation);
    run_test_case("director_multi_tile_paint_steps_and_hud_integration", test_director_multi_tile_paint_steps_and_hud_integration);
    run_test_case("director_basic_lesson_9_tactical_pings", test_director_basic_lesson_9_tactical_pings);
    run_test_case("director_advanced_track_7_drills_and_graduation", test_director_advanced_track_7_drills_and_graduation);
    run_test_case("adv_ping_pong_strict_rules", test_adv_ping_pong_strict_rules);
    run_test_case("audio_mixer_tutorial_chimes_pcm", test_audio_mixer_tutorial_chimes_pcm);
    run_test_case("tutorial_resets_custom_team_colors", test_tutorial_resets_custom_team_colors);
    run_test_case("tutorial_music_switches_from_intro_to_ingame", test_tutorial_music_switches_from_intro_to_ingame);

    std::printf("test_tutorial: %d assertions, %d failures\n", g_assert_count, g_test_failures);
    return g_test_failures == 0 ? 0 : 1;
}
