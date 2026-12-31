// Unit & live OpenGL 3.3 Core verification for the modern floating 3D HUD (hud_3d.{hpp,cpp}).
// Verifies full-bleed 100% 3D layout geometry, strict input shielding on every floating panel,
// interactive button actions (Allies/Help/Options/Quit/Hatch/All/Team), minimap click & drag pan,
// strict owner exclusions (ZERO Move/Stop/PlantBomb/Attack or minimap +/- zoom widgets),
// ANTS_CLASSIC_HUD=1 escape hatch, 0-regression 2D Classic layout, and live GL 3D HUD renders.

#include "ants_app/application.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/hud_3d.hpp"
#include "ants_app/tactical_ping.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render3d/units_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <set>
#include <string>

void run_hud_3d_scorecard_tests(const ants::assets::LevelData& treasure,
                                int& out_tests,
                                int& out_asserts,
                                int& out_failures);
#include <vector>

namespace {

int g_test_count = 0;
int g_test_failures = 0;
int g_assert_count = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    ++g_test_count;
    const int before = g_test_failures;
    std::cout << "  [RUN ] " << name << " ... " << std::flush;
    fn();
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

bool is_dummy_driver_env() {
    const char* drv = std::getenv("SDL_VIDEO_DRIVER");
    return drv != nullptr && std::strcmp(drv, "dummy") == 0;
}

bool rects_overlap(const ants::app::LayoutRect& a, const ants::app::LayoutRect& b) noexcept {
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0) return false;
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

uint32_t g_fake_clock_ms = 1000u;
uint32_t fake_clock_ms() { return g_fake_clock_ms; }

/// Recording IRenderer for inspecting drawn texts, sprites, and rectangles without a window.
class RecordingRenderer final : public ants::app::IRenderer {
public:
    std::vector<std::string> texts;
    std::vector<std::string> named_sprites;
    std::vector<uint8_t> last_rgba;
    std::vector<int32_t> alpha_scales;
    std::vector<ants::assets::ColorRGBA> filled_colors;
    std::vector<ants::app::LayoutRect> lunchbox_wells;
    std::vector<std::pair<ants::app::LayoutRect, uint8_t>> powerup_icons;
    int32_t last_rgba_w{0};
    int32_t last_rgba_h{0};
    int sprite_draws{0};
    int rect_fills{0};
    int rgba_images{0};

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override { ++sprite_draws; }
    void draw_named_sprite(const std::string& name, int32_t, int32_t, bool) override { named_sprites.push_back(name); }
    void fill_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA c) override {
        ++rect_fills;
        filled_colors.push_back(c);
    }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA) override { texts.push_back(text); }
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize) override {
        texts.push_back(text);
    }
    void draw_text_squeezed(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize, int32_t) override {
        texts.push_back(text);
    }
    void set_hud_team(uint8_t) override {}
    void set_alpha_scale(int32_t alpha) override { alpha_scales.push_back(alpha); }
    void draw_hud_lunchbox_icon(const ants::app::LayoutRect& well, float) override {
        lunchbox_wells.push_back(well);
    }
    void draw_hud_powerup_icon(const ants::app::LayoutRect& well, uint8_t powerup_type, float) override {
        powerup_icons.emplace_back(well, powerup_type);
    }
    void draw_rgba_image(int32_t, int32_t, int32_t w, int32_t h, const uint8_t* rgba) override {
        ++rgba_images;
        last_rgba_w = w;
        last_rgba_h = h;
        if (rgba != nullptr && w > 0 && h > 0) {
            const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
            last_rgba.assign(rgba, rgba + n);
        } else {
            last_rgba.clear();
        }
    }

    bool has_text(const std::string& needle) const {
        for (const auto& t : texts) {
            if (t == needle) return true;
        }
        return false;
    }
    bool has_text_substr(const std::string& needle) const {
        for (const auto& t : texts) {
            if (t.find(needle) != std::string::npos) return true;
        }
        return false;
    }
    void clear() {
        texts.clear();
        named_sprites.clear();
        last_rgba.clear();
        alpha_scales.clear();
        filled_colors.clear();
        lunchbox_wells.clear();
        powerup_icons.clear();
        last_rgba_w = 0;
        last_rgba_h = 0;
        sprite_draws = 0;
        rect_fills = 0;
        rgba_images = 0;
    }
};

void click_at(ants::app::HUD& hud, int32_t x, int32_t y, uint8_t button,
              ants::sim::SimulationEngine& sim, ants::app::ViewportCamera& cam) {
    hud.handle_mouse_down(x, y, button, sim, cam);
    hud.handle_mouse_up(x, y, button, sim, cam);
}

void set_env_var(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value != nullptr ? value : "");
#else
    if (value != nullptr) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

}  // namespace

int main(int argc, char* argv[]) {
    bool require_gl = false;
    std::string dump_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--require-gl") == 0) {
            require_gl = true;
        } else if (std::strcmp(argv[i], "--dump-screenshots") == 0 && i + 1 < argc) {
            dump_dir = argv[++i];
        }
    }

    std::cout << "=== test_hud_3d ===\n";

    ants::assets::AssetArchive archive;
    if (!archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin")) {
        std::cerr << "FAIL: unable to load Original-Ants/ants.chd\n";
        return 1;
    }
    ants::assets::LevelData treasure;
    if (!treasure.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL")) {
        std::cerr << "FAIL: unable to load TREASURE.LVL\n";
        return 1;
    }

    // 1. Full-bleed layout geometry across all aspect ratios & zero overlaps
    TEST_CASE("Full-bleed 3D layout places ultra-compact LoL-style top-right widget leaving top-left/top-center 100% open") {
        using namespace ants::app;
        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1260, 540}, {1920, 540}
        }};
        for (const auto& [w, h] : sizes) {
            const ScreenLayout full = ScreenLayout::full_bleed_size(w, h);
            ASSERT_TRUE(full.full_bleed);
            ASSERT_FALSE(full.is_classic());
            ASSERT_EQ(full.view().x, 0);
            ASSERT_EQ(full.view().y, 0);
            ASSERT_EQ(full.view().w, w);
            ASSERT_EQ(full.view().h, h);

            // Modals center squarely in full-bleed canvas
            const LayoutPoint modal = full.modal_offset();
            const int32_t dlg_cx = ScreenLayout::kDialogX + modal.x + ScreenLayout::kDialogW / 2;
            const int32_t dlg_cy = ScreenLayout::kDialogY + modal.y + ScreenLayout::kDialogH / 2;
            ASSERT_EQ(dlg_cx, w / 2);
            ASSERT_EQ(dlg_cy, h / 2);

            const hud_3d::Layout l = hud_3d::Layout::compute(full, 60, 60, true, true, true, true);
            // Unified ultra-compact top-right widget: y=6, h=24, right-aligned at W - 6 (clears 5px edge-scroll strip!)
            ASSERT_EQ(l.top_bar.y, 6);
            ASSERT_EQ(l.top_bar.h, 24);
            ASSERT_EQ(l.top_bar.right(), w - 6);
            ASSERT_GT(l.top_bar.x, w / 2);  // Entire top-left & top-center stay 100% open!
            ASSERT_TRUE(l.btn_options.w >= 20 && l.btn_options.h >= 20);
            ASSERT_TRUE(l.timer_rect.w >= 34 && l.timer_rect.h >= 18);
            ASSERT_FALSE(rects_overlap(l.team_pills[3], l.timer_rect));
            ASSERT_FALSE(rects_overlap(l.timer_rect, l.btn_options));

            ASSERT_LE(l.minimap_frame.right(), w - 12);
            ASSERT_LE(l.minimap_frame.bottom(), h - 16);
            ASSERT_LE(l.chat_panel.bottom(), h - 16);
            ASSERT_LE(l.selection_card.bottom(), h - 16);
            ASSERT_LE(l.btn_hatch.bottom(), h - 16);

            // Zero overlaps between bottom panels and top-right widget
            ASSERT_FALSE(rects_overlap(l.chat_panel, l.selection_card));
            ASSERT_FALSE(rects_overlap(l.selection_card, l.btn_hatch));
            ASSERT_FALSE(rects_overlap(l.btn_hatch, l.minimap_frame));
            ASSERT_FALSE(rects_overlap(l.chat_panel, l.minimap_frame));
            ASSERT_FALSE(rects_overlap(l.top_bar, l.minimap_frame));
        }

        // Non-square map aspect fitting inside minimap well
        const LayoutRect well{0, 0, 136, 104};
        const LayoutRect wide_mini = hud_3d::Layout::fit_radar_rect(well, 120, 40);
        ASSERT_EQ(wide_mini.w, 136);
        ASSERT_LT(wide_mini.h, 104);
        const LayoutRect tall_mini = hud_3d::Layout::fit_radar_rect(well, 40, 120);
        ASSERT_EQ(tall_mini.h, 104);
        ASSERT_LT(tall_mini.w, 136);

        // Camera3D and zoom::floor_zoom: 2D max-axis fairness vs 3D whole-map zoom-out (min * 0.85)
        const ScreenLayout fb = ScreenLayout::full_bleed_size(960, 540);
        const zoom::Fit fit_cap = render3d::SmoothZoom::make_fit(fb.view(), 512, 512, 4096);
        const float min_z = zoom::floor_zoom(fit_cap);
        ASSERT_LE(static_cast<double>(fb.view().w) / static_cast<double>(min_z), 4096.0 + 1.0);

        zoom::Fit fit_2d{960, 540, 60 * 32, 60 * 32, 0, false};
        zoom::Fit fit_3d{960, 540, 60 * 32, 60 * 32, 0, true};
        const float floor_2d = zoom::floor_zoom(fit_2d);
        const float floor_3d = zoom::floor_zoom(fit_3d);
        ASSERT_NEAR(floor_2d, 0.50f, 0.01f);
        ASSERT_NEAR(floor_3d, (540.0f / 1920.0f) * 0.85f, 0.005f);
        ASSERT_LT(floor_3d, floor_2d);
        ASSERT_GT(zoom::visible(960, floor_3d), 60 * 32);
        ASSERT_GT(zoom::visible(540, floor_3d), 60 * 32);

        ViewportCamera cam;
        cam.set_view(fb.view());
        const render3d::Camera3D c3d = render3d::Camera3D::from_viewport_camera(cam);
        ASSERT_EQ(c3d.view.x, 0);
        ASSERT_EQ(c3d.view.y, 0);
        ASSERT_EQ(c3d.view.w, 960);
        ASSERT_EQ(c3d.view.h, 540);
    } TEST_END();

    // 2. Classic 2D 0-regression & ANTS_CLASSIC_HUD=1 escape hatch
    TEST_CASE("2D Classic layout stays 100% untouched and ANTS_CLASSIC_HUD env escape hatch works") {
        using namespace ants::app;
        const ScreenLayout classic = ScreenLayout::classic();
        ASSERT_TRUE(classic.is_classic());
        ASSERT_FALSE(classic.full_bleed);
        ASSERT_EQ(classic.view(), (LayoutRect{16, 21, 442, 440}));
        ASSERT_EQ(ScreenLayout::with_size(960, 540).view(), (LayoutRect{16, 21, 762, 500}));

        HUD hud;
        hud.set_layout(classic);
        hud.init(0);
        ASSERT_FALSE(hud.modern_3d_hud());
        ASSERT_EQ(hud.help_button().x, 476);
        ASSERT_EQ(hud.get_move_pedestal_button().w, 43);
        ASSERT_EQ(hud.stop_button().w, 31);
        ASSERT_EQ(hud.minimap_rect(), (LayoutRect{480, 35, 119, 91}));

        // Switch on and back off -> classic buttons restored identically
        hud.set_modern_3d_hud(true);
        ASSERT_TRUE(hud.modern_3d_hud());
        ASSERT_EQ(hud.get_move_pedestal_button().w, 0);
        ASSERT_EQ(hud.stop_button().w, 0);
        hud.set_modern_3d_hud(false);
        ASSERT_FALSE(hud.modern_3d_hud());
        ASSERT_EQ(hud.help_button().x, 476);
        ASSERT_EQ(hud.get_move_pedestal_button().w, 43);
        ASSERT_EQ(hud.stop_button().w, 31);

        // Env var escape hatch check
        set_env_var("ANTS_CLASSIC_HUD", nullptr);
        ASSERT_FALSE(hud_3d::classic_hud_env_override());
        set_env_var("ANTS_CLASSIC_HUD", "0");
        ASSERT_FALSE(hud_3d::classic_hud_env_override());
        set_env_var("ANTS_CLASSIC_HUD", "1");
        ASSERT_TRUE(hud_3d::classic_hud_env_override());
        set_env_var("ANTS_CLASSIC_HUD", nullptr);
    } TEST_END();

    // 3. Strict input shielding, selection card visibility, and ZERO forbidden order/zoom buttons
    TEST_CASE("Floating panels shield battlefield clicks, selection card hides when unselected, ZERO order/zoom buttons") {
        using namespace ants::app;
        ants::sim::SimulationEngine sim;
        sim.init(treasure, 42u);
        for (int t = 0; t < 10; ++t) sim.tick();

        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());
        const auto& world = sim.get_world_state();
        ASSERT_FALSE(world.ants.empty());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.set_map_name("Original-Ants/Maps/TREASURE.LVL");
        hud.init(0);
        hud.set_sim_query(&sim);
        ASSERT_EQ(hud.map_name(), std::string("TREASURE"));

        int click_markers = 0;
        hud.set_on_spawn_click_marker([&](int32_t, int32_t) { ++click_markers; });

        RecordingRenderer rec;
        hud.render(rec, archive, world, cam);
        // Nothing selected -> selection card MUST be hidden and bottom-center + top-left pass through to battlefield
        ASSERT_FALSE(hud.hud_3d().selection_visible());
        ASSERT_FALSE(hud.hud_3d().hatch_visible());
        ASSERT_TRUE(hud.over_map(480, 500));
        ASSERT_TRUE(hud.over_map(20, 14));   // Top-left is 100% open & unobstructed!
        ASSERT_TRUE(hud.over_map(480, 14));  // Top-center is 100% open & unobstructed!
        ASSERT_EQ(rec.sprite_draws, 0);      // ZERO 1998 shell sprites drawn!
        ASSERT_EQ(rec.rgba_images, 1);       // Live radar drawn inside bottom-right frame
        // ZERO map name, Allies, Help, Options text, or Quit buttons on the 3D HUD!
        ASSERT_FALSE(rec.has_text("TREASURE"));
        ASSERT_FALSE(rec.has_text("Allies"));
        ASSERT_FALSE(rec.has_text("Help"));
        ASSERT_FALSE(rec.has_text("Options"));
        ASSERT_FALSE(rec.has_text("Quit"));
        ASSERT_EQ(hud.help_button().w, 0);
        ASSERT_EQ(hud.quit_button().w, 0);
        ASSERT_GT(hud.options_button().w, 16);  // Procedural Gear button wired to Escape / Game Menu!
        ASSERT_FALSE(rec.has_text("Move"));
        ASSERT_FALSE(rec.has_text("Stop"));
        ASSERT_FALSE(rec.has_text("Plant Bomb"));
        ASSERT_FALSE(rec.has_text("Attack"));
        ASSERT_FALSE(rec.has_text("+"));
        ASSERT_FALSE(rec.has_text("-"));

        // Find two own ants for single & multi-select verification
        std::vector<uint32_t> own_ids;
        for (const auto& a : world.ants) {
            if (a.player_id == 0) own_ids.push_back(a.id);
        }
        ASSERT_GE(own_ids.size(), 2u);

        // Select 1 own ant -> NO bottom-center selection card (reclaimed viewport space!), NO order buttons, NO Hatch button
        hud.select_ant(own_ids[0]);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_FALSE(hud.hud_3d().selection_visible());
        ASSERT_FALSE(hud.hud_3d().hatch_visible());
        ASSERT_TRUE(hud.over_map(480, 500));  // Bottom-center stays live battlefield even with ants selected!
        ASSERT_FALSE(rec.has_text_substr("Worker"));
        ASSERT_FALSE(rec.has_text_substr("Combat"));
        ASSERT_FALSE(rec.has_text_substr("Bomber"));
        ASSERT_FALSE(rec.has_text_substr("Selected"));
        ASSERT_FALSE(rec.has_text("Move"));
        ASSERT_FALSE(rec.has_text("Stop"));
        ASSERT_FALSE(rec.has_text("Plant Bomb"));
        ASSERT_FALSE(rec.has_text("Attack"));
        ASSERT_FALSE(rec.has_text("Hatch"));

        // Strict input shielding on EVERY visible floating widget (selection preserved, zero click markers, zero drag start)
        const auto& l = hud.hud_3d().layout();
        const std::array<std::pair<int32_t, int32_t>, 3> shield_pts = {{
            {l.top_bar.x + 20, l.top_bar.y + 10},
            {l.chat_panel.x + 12, l.chat_panel.y + 12},
            {l.minimap_frame.x + 2, l.minimap_frame.y + 2},
        }};
        for (const auto& [px, py] : shield_pts) {
            ASSERT_FALSE(hud.over_map(px, py));
            ASSERT_EQ(hud.evaluate_cursor(px, py, world, sim.grid(), cam), CursorType::Normal);
            ASSERT_TRUE(hud.handle_mouse_down(px, py, SDL_BUTTON_LEFT, sim, cam));
            ASSERT_FALSE(hud.is_dragging());
            ASSERT_TRUE(hud.handle_mouse_up(px, py, SDL_BUTTON_LEFT, sim, cam));
            ASSERT_EQ(hud.get_selected_ant_id(), own_ids[0]);
            ASSERT_EQ(click_markers, 0);
            // Right click also shielded!
            ASSERT_TRUE(hud.handle_mouse_down(px, py, SDL_BUTTON_RIGHT, sim, cam));
            ASSERT_TRUE(hud.handle_mouse_up(px, py, SDL_BUTTON_RIGHT, sim, cam));
            ASSERT_EQ(click_markers, 0);
        }

        // Open reclaimed right-hand 3D region (x=760, y=240 — where 1998 sidebar used to sit) IS live battlefield!
        ASSERT_TRUE(hud.over_map(760, 240));
        click_at(hud, 760, 240, SDL_BUTTON_LEFT, sim, cam);
        ASSERT_EQ(click_markers, 1);

        // Multi-selection also keeps bottom-center completely clear (NO Squad card, NO order buttons)
        hud.set_selected_ant_ids({own_ids[0], own_ids[1]});
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_FALSE(hud.hud_3d().selection_visible());
        ASSERT_TRUE(hud.over_map(480, 500));
        ASSERT_FALSE(rec.has_text("Squad (2)"));
        ASSERT_FALSE(rec.has_text("Move"));
        ASSERT_FALSE(rec.has_text("Stop"));
        ASSERT_FALSE(rec.has_text("Plant Bomb"));
        ASSERT_FALSE(rec.has_text("Attack"));

        // Selecting own anthill shows the Anthill Hatch card and shields clicks on it; enemy anthill stays hidden
        hud.select_base(0);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().selection_visible());
        ASSERT_TRUE(hud.hud_3d().hatch_visible());
        ASSERT_FALSE(hud.over_map(hud.hud_3d().layout().selection_card.x + 20, hud.hud_3d().layout().selection_card.y + 20));
        hud.select_base(1);
        hud.update(world, 1);
        ASSERT_FALSE(hud.hud_3d().selection_visible());
        ASSERT_FALSE(hud.hud_3d().hatch_visible());
    } TEST_END();

    // 4. Procedural Gear icon button, LoL Enter/Shift+Enter/Esc chat toggle, Quick Help (0 CHD sprites), Hatch, Minimap pan
    TEST_CASE("Gear icon opens Escape menu, LoL Enter/Shift+Enter/Esc chat toggle works, Hatch & minimap pan work") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;
        ants::sim::SimulationEngine sim;
        sim.init(treasure, 99u);
        for (int t = 0; t < 5; ++t) sim.tick();

        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);
        hud.set_sim_query(&sim);

        int options_clicks = 0;
        hud.set_on_menu_request([&]() { ++options_clicks; });
        std::vector<std::pair<std::string, bool>> sent_chat;
        hud.set_on_chat_send([&](const std::string& msg, bool to_team) { sent_chat.emplace_back(msg, to_team); });

        hud.update(sim.get_world_state(), 1);
        const auto l = hud.hud_3d().layout();

        // Procedural Gear button in top-right widget -> triggers Escape / Game Menu callback
        click_at(hud, l.btn_options.x + l.btn_options.w / 2, l.btn_options.y + l.btn_options.h / 2, SDL_BUTTON_LEFT, sim, cam);
        ASSERT_EQ(options_clicks, 1);

        // Legacy Quick Help (F1) and Quick Chat (F9-F12) are disabled in 3D mode (regular Enter/Shift+Enter chat remains active)
        ASSERT_FALSE(hud.handle_key_down(SDLK_F1, sim, cam));
        ASSERT_FALSE(hud.is_quick_help_open());
        ASSERT_FALSE(hud.handle_key_down(SDLK_F9, sim, cam));
        ASSERT_FALSE(hud.handle_key_down(SDLK_F10, sim, cam));
        ASSERT_FALSE(hud.handle_key_down(SDLK_F11, sim, cam));
        ASSERT_FALSE(hud.handle_key_down(SDLK_F12, sim, cam));
        ASSERT_TRUE(sent_chat.empty());

        // LoL-Style Chat Input Toggle: starts CLOSED; typing while closed is ignored!
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_FALSE(hud.chat_takes_text());
        hud.handle_text_input("ignored");
        ASSERT_TRUE(hud.get_chat_input().empty());

        // Enter opens chat (defaults to Team when allied); Enter again on EMPTY input CLOSES it immediately!
        hud.set_on_team(true);
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        ASSERT_TRUE(hud.hud_3d().chat_target_team(true));
        ASSERT_TRUE(hud.chat_takes_text());
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_TRUE(sent_chat.empty());

        // Enter opens Team chat -> type -> Enter sends to TEAM and CLOSES chat input cleanly!
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        hud.handle_text_input("Meet at bridge");
        ASSERT_EQ(hud.get_chat_input(), std::string("Meet at bridge"));
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_TRUE(hud.get_chat_input().empty());
        ASSERT_EQ(sent_chat.size(), 1u);
        ASSERT_EQ(sent_chat[0].first, std::string("Meet at bridge"));
        ASSERT_TRUE(sent_chat[0].second);

        // Shift + Enter while CLOSED opens chat explicitly switched to ALL channel even when allied!
        hud.handle_key_down(SDLK_RETURN, sim, cam, SDL_KMOD_LSHIFT, false);
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        ASSERT_FALSE(hud.hud_3d().chat_target_team(true));
        hud.handle_text_input("GLHF everyone!");
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_EQ(sent_chat.size(), 2u);
        ASSERT_EQ(sent_chat[1].first, std::string("GLHF everyone!"));
        ASSERT_FALSE(sent_chat[1].second);

        // Shift + Enter on non-empty input opened in Team channel sends to ALL and closes cleanly!
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_TRUE(hud.hud_3d().chat_target_team(true));
        hud.handle_text_input("GG!");
        hud.handle_key_down(SDLK_RETURN, sim, cam, SDL_KMOD_RSHIFT, false);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_EQ(sent_chat.size(), 3u);
        ASSERT_EQ(sent_chat[2].first, std::string("GG!"));
        ASSERT_FALSE(sent_chat[2].second);

        // Shift + Enter on EMPTY open input closes chat cleanly; Escape clears draft & closes without opening Escape Menu!
        hud.handle_key_down(SDLK_RETURN, sim, cam, SDL_KMOD_LSHIFT, false);
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        hud.handle_key_down(SDLK_RETURN, sim, cam, SDL_KMOD_LSHIFT, false);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());

        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        hud.handle_text_input("cancel me");
        const int menu_before_esc = options_clicks;
        hud.handle_key_down(SDLK_ESCAPE, sim, cam, 0, false);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_TRUE(hud.get_chat_input().empty());
        ASSERT_EQ(options_clicks, menu_before_esc);

        // Solo game (not allied): Enter opens All chat cleanly
        hud.set_on_team(false);
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        ASSERT_FALSE(hud.hud_3d().chat_target_team(false));
        hud.handle_text_input("Attack north!");
        const auto l_open = hud.hud_3d().layout();
        click_at(hud, l_open.btn_chat_all.x + 10, l_open.btn_chat_all.y + 8, SDL_BUTTON_LEFT, sim, cam);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_EQ(sent_chat.size(), 4u);
        ASSERT_EQ(sent_chat[3].first, std::string("Attack north!"));
        ASSERT_FALSE(sent_chat[3].second);

        // Own Anthill Hatch button -> dispatches CommandType::Hatch and consumes an egg (needs >= 200 pts)
        sim.set_player_score(0, 300);
        const uint32_t eggs_before = sim.get_world_state().player_eggs[0];
        ASSERT_GT(eggs_before, 0u);
        hud.select_base(0);
        hud.update(sim.get_world_state(), 1);
        ASSERT_TRUE(hud.hud_3d().selection_visible());
        ASSERT_TRUE(hud.hud_3d().hatch_visible());
        const LayoutRect hatch_btn = hud.hud_3d().layout().btn_hatch;
        ASSERT_GT(hatch_btn.w, 0);
        click_at(hud, hatch_btn.x + hatch_btn.w / 2, hatch_btn.y + hatch_btn.h / 2, SDL_BUTTON_LEFT, sim, cam);
        ASSERT_EQ(sim.get_pending_hatch_count(0), 1u);
        sim.tick();
        ASSERT_LT(sim.get_world_state().player_eggs[0], eggs_before);

        // Bottom-Right Minimap click & drag pans ViewportCamera to opposite corner
        cam.set_origin(0.0, 0.0, treasure.width, treasure.height);
        const LayoutRect radar = hud.hud_3d().layout().minimap_radar;
        ASSERT_GT(radar.w, 50);
        ASSERT_GT(radar.h, 50);
        ASSERT_TRUE(hud.handle_mouse_down(radar.right() - 6, radar.bottom() - 6, SDL_BUTTON_LEFT, sim, cam));
        ASSERT_GT(cam.world_x, 300);
        ASSERT_GT(cam.world_y, 300);
        // Drag back toward top-left of minimap
        ASSERT_TRUE(hud.handle_mouse_motion(radar.x + 6, radar.y + 6, sim, cam));
        ASSERT_LT(cam.world_x, 200);
        ASSERT_LT(cam.world_y, 200);
        ASSERT_TRUE(hud.handle_mouse_up(radar.x + 6, radar.y + 6, SDL_BUTTON_LEFT, sim, cam));
    } TEST_END();

    // 5. Auto-hiding 3D chat feed after 8s inactivity + 600ms fade + pass-through clicks + chip & Enter open/close
    TEST_CASE("3D chat feed auto-hides after 8.6s inactivity, passes through clicks, and opens/closes cleanly via Enter or chip") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;

        ants::sim::SimulationEngine sim;
        sim.init(treasure, 55u);
        for (int t = 0; t < 5; ++t) sim.tick();
        const auto& world = sim.get_world_state();
        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);
        hud.set_sim_query(&sim);

        int click_markers = 0;
        hud.set_on_spawn_click_marker([&](int32_t, int32_t) { ++click_markers; });
        for (const auto& a : world.ants) {
            if (a.player_id == 0) { hud.select_ant(a.id); break; }
        }

        // Initially recent "Game started!" feed is visible, input bar stays CLOSED until Enter is pressed
        RecordingRenderer rec;
        hud.render(rec, archive, world, cam);
        const auto l = hud.hud_3d().layout();
        ASSERT_FALSE(hud.hud_3d().chat_auto_hidden());
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_TRUE(hud.hud_3d().chat_alpha() > 0.99f && !rec.has_text("All") && !rec.has_text("Chat [Enter]"));

        const int32_t pass_x = l.chat_panel.right() - 20, pass_y = l.chat_panel.y + 12;
        const int32_t chip_x = l.chat_chip.x + l.chat_chip.w / 2, chip_y = l.chat_chip.y + l.chat_chip.h / 2;
        ASSERT_FALSE(l.chat_chip.contains(pass_x, pass_y));
        ASSERT_FALSE(hud.over_map(pass_x, pass_y));

        // 7.9s idle -> still fully visible; 8.3s idle -> mid-fade; 8.65s idle -> auto-hidden corner chip
        g_fake_clock_ms = 8900u;
        hud.update(world, 1);
        ASSERT_TRUE(!hud.hud_3d().chat_auto_hidden() && hud.hud_3d().chat_alpha() > 0.99f);

        g_fake_clock_ms = 9300u;
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(!hud.hud_3d().chat_auto_hidden() && hud.hud_3d().chat_alpha() > 0.40f && hud.hud_3d().chat_alpha() < 0.60f);
        ASSERT_FALSE(rec.alpha_scales.empty());

        g_fake_clock_ms = 9650u;
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden() && hud.hud_3d().chat_alpha() <= 0.001f);
        ASSERT_TRUE(rec.has_text("Chat [Enter]") && !rec.has_text("All") && !rec.has_text("Team"));

        // Hidden chat box area passes clicks straight through to playfield; clicking compact corner chip opens chat input!
        int32_t click_x = pass_x;
        for (int32_t x = l.chat_chip.right() + 12; x < l.chat_panel.right() - 8; x += 8) {
            if (hud.evaluate_cursor(x, pass_y, world, sim.grid(), cam) == CursorType::Move) { click_x = x; break; }
        }
        ASSERT_TRUE(hud.over_map(click_x, pass_y));
        ASSERT_FALSE(hud.over_map(chip_x, chip_y));
        click_at(hud, click_x, pass_y, SDL_BUTTON_LEFT, sim, cam);
        ASSERT_EQ(click_markers, 1);
        click_at(hud, chip_x, chip_y, SDL_BUTTON_LEFT, sim, cam);
        ASSERT_EQ(click_markers, 1);
        ASSERT_TRUE(hud.hud_3d().chat_input_open() && !hud.hud_3d().chat_auto_hidden() && hud.hud_3d().chat_alpha() > 0.99f);

        // Pressing Enter on empty input collapses immediately back to corner chip (never stuck open!)
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());

        // Incoming chat message wakes translucent feed without opening input bar
        hud.add_chat_entry("Red", "Watch the bridge!", false, 2);
        hud.update(world, 1);
        ASSERT_FALSE(hud.hud_3d().chat_auto_hidden());
        ASSERT_FALSE(hud.hud_3d().chat_input_open());

        // Auto-hide again -> Enter opens input -> typing stays open -> Enter sends & closes input bar
        g_fake_clock_ms = 28500u;
        hud.update(world, 1);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        hud.handle_text_input("omw");
        g_fake_clock_ms = 44000u;
        hud.update(world, 1);
        ASSERT_FALSE(hud.hud_3d().chat_auto_hidden());
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        hud.handle_key_down(SDLK_RETURN, sim, cam, 0, false);
        ASSERT_TRUE(hud.get_chat_input().empty());
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        g_fake_clock_ms = 1000u;
    } TEST_END();

    // 5a. Mobile 1-tap chat: touch_ui drops "[Enter]" on corner chip; virtual_pad hides chip + hit-test + shielding (Issue #775)
    TEST_CASE("3D HUD touch_ui drops [Enter] on chat chip and virtual_pad hides bottom-left chip under thumbstick") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;

        ants::sim::SimulationEngine sim;
        sim.init(treasure, 55u);
        for (int t = 0; t < 5; ++t) sim.tick();
        const auto& world = sim.get_world_state();
        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);
        hud.set_sim_query(&sim);

        for (const auto& a : world.ants) {
            if (a.player_id == 0) { hud.select_ant(a.id); break; }
        }

        // Advance past auto-hide delay so corner chat chip is active
        RecordingRenderer rec;
        hud.render(rec, archive, world, cam);
        g_fake_clock_ms = 9650u;
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());
        ASSERT_TRUE(hud.hud_3d().chat_chip_visible());
        ASSERT_EQ(hud.hud_3d().layout().chat_chip.w, 82);
        ASSERT_TRUE(rec.has_text("Chat [Enter]"));

        // Touch UI (without virtual pad): compact "Chat" chip with NO "[Enter]" text
        hud.set_touch_ui(true, false);
        rec.clear();
        hud.render(rec, archive, world, cam);
        const LayoutRect touch_chip = hud.hud_3d().layout().chat_chip;
        ASSERT_EQ(touch_chip.w, 48);
        ASSERT_TRUE(hud.hud_3d().chat_chip_visible());
        ASSERT_TRUE(rec.has_text("Chat") && !rec.has_text("Chat [Enter]"));
        ASSERT_EQ(hud.hud_3d().chat_interactive_rect(), touch_chip);

        const int32_t chip_x = touch_chip.x + touch_chip.w / 2;
        const int32_t chip_y = touch_chip.y + touch_chip.h / 2;
        ASSERT_FALSE(hud.over_map(chip_x, chip_y));

        // Virtual Gamepad ON: bottom-left chip is completely hidden, non-interactive, and does NOT shield battlefield
        hud.set_touch_ui(true, true);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());
        ASSERT_FALSE(hud.hud_3d().chat_chip_visible());
        ASSERT_FALSE(rec.has_text("Chat") || rec.has_text("Chat [Enter]"));
        ASSERT_EQ(hud.hud_3d().chat_interactive_rect().w, 0);
        ASSERT_EQ(hud.hud_3d().chat_interactive_rect().h, 0);
        ASSERT_FALSE(hud.hud_3d().shields_point(chip_x, chip_y));
        ASSERT_TRUE(hud.over_map(chip_x, chip_y));
        click_at(hud, chip_x, chip_y, SDL_BUTTON_LEFT, sim, cam);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());

        // Programmatic 1-tap open still displays full 3D chat input bar while Virtual Gamepad is active
        hud.open_chat_input_now(false);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().chat_input_open());
        ASSERT_TRUE(rec.has_text("All"));
        ASSERT_EQ(hud.hud_3d().chat_interactive_rect(), hud.hud_3d().layout().chat_panel);

        // Programmatic close returns cleanly with corner chip still hidden under Virtual Gamepad
        hud.close_chat_input_now();
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_FALSE(hud.hud_3d().chat_input_open());
        ASSERT_FALSE(hud.hud_3d().chat_chip_visible());
        ASSERT_FALSE(rec.has_text("Chat") || rec.has_text("Chat [Enter]"));

        // Turning Virtual Gamepad off restores compact touch "Chat" chip immediately
        hud.set_touch_ui(true, false);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().chat_chip_visible());
        ASSERT_TRUE(rec.has_text("Chat") && !rec.has_text("Chat [Enter]"));
        g_fake_clock_ms = 1000u;
    } TEST_END();

    // 5b. Grouped Dual-Color Allied Team Score Pills (4p FFA, 2v2, 2v1v1, alliance break, dropped teammate, custom HSV)
    TEST_CASE("Top-bar score pills group mutually allied teams into dual-color combined pills across FFA/2v2/2v1v1/drop/break/custom") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;

        auto count_text = [](const RecordingRenderer& rec, const std::string& needle) -> size_t {
            size_t n = 0u;
            for (const auto& t : rec.texts) {
                if (t == needle) ++n;
            }
            return n;
        };
        auto saw_rgb = [](const RecordingRenderer& rec, ants::assets::ColorRGBA c) -> bool {
            for (const auto& fc : rec.filled_colors) {
                if (fc.r == c.r && fc.g == c.g && fc.b == c.b) return true;
            }
            return false;
        };

        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1260, 540}, {1920, 540}
        }};
        for (const auto& [w, h] : sizes) {
            const ScreenLayout full = ScreenLayout::full_bleed_size(w, h);

            // 5b-1. 4p FFA -> 4 solo pills
            const std::array<uint8_t, 4> ffa_allies = {4u, 4u, 4u, 4u};
            const hud_3d::Layout l_ffa = hud_3d::Layout::compute(
                full, 60, 60, true, false, false, false, false, &ffa_allies, 0x0Fu, 0u);
            ASSERT_EQ(l_ffa.score_group_count, 4u);
            for (uint8_t i = 0; i < 4u; ++i) {
                ASSERT_EQ(l_ffa.score_groups[i].team_a, i);
                ASSERT_EQ(l_ffa.score_groups[i].team_b, 255u);
                ASSERT_FALSE(l_ffa.score_groups[i].is_allied);
                ASSERT_TRUE(l_ffa.score_groups[i].active);
                ASSERT_EQ(l_ffa.team_pills[i], l_ffa.score_pills[i]);
                ASSERT_FALSE(rects_overlap(l_ffa.score_pills[i], l_ffa.timer_rect));
                ASSERT_FALSE(rects_overlap(l_ffa.score_pills[i], l_ffa.btn_options));
                if (i > 0u) ASSERT_FALSE(rects_overlap(l_ffa.score_pills[i - 1u], l_ffa.score_pills[i]));
            }

            // 5b-2. 2v2 (Green+Red vs Blue+Black) -> 2 dual-color combined pills, exact team_a/team_b, zero overlap
            const std::array<uint8_t, 4> two_v_two = {1u, 0u, 3u, 2u};
            const hud_3d::Layout l_2v2 = hud_3d::Layout::compute(
                full, 60, 60, true, false, false, false, false, &two_v_two, 0x0Fu, 0u);
            ASSERT_EQ(l_2v2.score_group_count, 2u);
            ASSERT_EQ(l_2v2.score_groups[0].team_a, 0u);
            ASSERT_EQ(l_2v2.score_groups[0].team_b, 1u);
            ASSERT_TRUE(l_2v2.score_groups[0].is_allied);
            ASSERT_TRUE(l_2v2.score_groups[0].active);
            ASSERT_EQ(l_2v2.score_groups[1].team_a, 2u);
            ASSERT_EQ(l_2v2.score_groups[1].team_b, 3u);
            ASSERT_TRUE(l_2v2.score_groups[1].is_allied);
            ASSERT_TRUE(l_2v2.score_groups[1].active);
            ASSERT_GT(l_2v2.score_pills[0].w, l_ffa.score_pills[0].w);
            ASSERT_GT(l_2v2.score_pills[1].w, l_ffa.score_pills[1].w);
            ASSERT_EQ(l_2v2.team_pills[0], l_2v2.score_pills[0]);
            ASSERT_EQ(l_2v2.team_pills[1], l_2v2.score_pills[0]);
            ASSERT_EQ(l_2v2.team_pills[2], l_2v2.score_pills[1]);
            ASSERT_EQ(l_2v2.team_pills[3], l_2v2.score_pills[1]);
            ASSERT_FALSE(rects_overlap(l_2v2.score_pills[0], l_2v2.score_pills[1]));
            ASSERT_FALSE(rects_overlap(l_2v2.score_pills[1], l_2v2.timer_rect));
            ASSERT_FALSE(rects_overlap(l_2v2.timer_rect, l_2v2.btn_options));
            // Right-anchored timer & Gear button stay rock-steady when pills contract/expand!
            ASSERT_EQ(l_2v2.top_bar.right(), l_ffa.top_bar.right());
            ASSERT_EQ(l_2v2.timer_rect, l_ffa.timer_rect);
            ASSERT_EQ(l_2v2.btn_options, l_ffa.btn_options);
            ASSERT_LT(l_2v2.top_bar.w, l_ffa.top_bar.w);
            ASSERT_GT(l_2v2.top_bar.x, w / 2);

            // 5b-3. 2v1v1 (Green+Red allied, Blue & Black solo) -> 3 pills (1 allied + 2 solo)
            const std::array<uint8_t, 4> two_v_1v1 = {1u, 0u, 4u, 4u};
            const hud_3d::Layout l_2v1v1 = hud_3d::Layout::compute(
                full, 60, 60, true, false, false, false, false, &two_v_1v1, 0x0Fu, 0u);
            ASSERT_EQ(l_2v1v1.score_group_count, 3u);
            ASSERT_TRUE(l_2v1v1.score_groups[0].is_allied);
            ASSERT_EQ(l_2v1v1.score_groups[0].team_a, 0u);
            ASSERT_EQ(l_2v1v1.score_groups[0].team_b, 1u);
            ASSERT_FALSE(l_2v1v1.score_groups[1].is_allied);
            ASSERT_EQ(l_2v1v1.score_groups[1].team_a, 2u);
            ASSERT_FALSE(l_2v1v1.score_groups[2].is_allied);
            ASSERT_EQ(l_2v1v1.score_groups[2].team_a, 3u);
            ASSERT_FALSE(rects_overlap(l_2v1v1.score_pills[0], l_2v1v1.score_pills[1]));
            ASSERT_FALSE(rects_overlap(l_2v1v1.score_pills[1], l_2v1v1.score_pills[2]));
            ASSERT_FALSE(rects_overlap(l_2v1v1.score_pills[2], l_2v1v1.timer_rect));
            ASSERT_EQ(l_2v1v1.team_pills[0], l_2v1v1.score_pills[0]);
            ASSERT_EQ(l_2v1v1.team_pills[1], l_2v1v1.score_pills[0]);
            ASSERT_EQ(l_2v1v1.team_pills[2], l_2v1v1.score_pills[1]);
            ASSERT_EQ(l_2v1v1.team_pills[3], l_2v1v1.score_pills[2]);

            // 5b-4. Cross-seat pairing (Green+Black vs Red+Blue) -> 2 allied pills, non-overlapping
            const std::array<uint8_t, 4> cross_2v2 = {3u, 2u, 1u, 0u};
            const hud_3d::Layout l_cross = hud_3d::Layout::compute(
                full, 60, 60, true, false, false, false, false, &cross_2v2, 0x0Fu, 0u);
            ASSERT_EQ(l_cross.score_group_count, 2u);
            ASSERT_EQ(l_cross.score_groups[0].team_a, 0u);
            ASSERT_EQ(l_cross.score_groups[0].team_b, 3u);
            ASSERT_EQ(l_cross.score_groups[1].team_a, 1u);
            ASSERT_EQ(l_cross.score_groups[1].team_b, 2u);
            ASSERT_EQ(l_cross.team_pills[0], l_cross.score_pills[0]);
            ASSERT_EQ(l_cross.team_pills[3], l_cross.score_pills[0]);
            ASSERT_EQ(l_cross.team_pills[1], l_cross.score_pills[1]);
            ASSERT_EQ(l_cross.team_pills[2], l_cross.score_pills[1]);
            ASSERT_FALSE(rects_overlap(l_cross.score_pills[1], l_cross.timer_rect));

            // 5b-5. One-sided non-mutual alliance is NOT grouped
            const std::array<uint8_t, 4> one_sided = {1u, 4u, 4u, 4u};
            const hud_3d::Layout l_one = hud_3d::Layout::compute(
                full, 60, 60, true, false, false, false, false, &one_sided, 0x0Fu, 0u);
            ASSERT_EQ(l_one.score_group_count, 4u);
            ASSERT_FALSE(l_one.score_groups[0].is_allied);
        }

        // 5b-6. Live HUD rendering: 2v2 combined score never double-added, dynamic alliance break, dropped teammate, custom HSV
        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());

        ants::sim::WorldState w{};
        w.width = 32u;
        w.height = 32u;
        w.cells.assign(32u * 32u, ants::sim::TileCell{});
        w.match_time_remaining_ms = 600000u;
        w.player_alliances = {1u, 0u, 3u, 2u};
        w.player_scores = {450, 450, 310, 310};
        w.dropped_mask = 0u;

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);

        // Render 2v2: combined scores appear ONCE each (NEVER double-added to 900/620 or repeated twice!)
        RecordingRenderer rec;
        hud.render(rec, archive, w, cam);
        ASSERT_EQ(hud.hud_3d().layout().score_group_count, 2u);
        ASSERT_EQ(count_text(rec, "450"), 1u);
        ASSERT_EQ(count_text(rec, "310"), 1u);
        ASSERT_FALSE(rec.has_text("900"));
        ASSERT_FALSE(rec.has_text("620"));
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(0u)));
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(1u)));
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(2u)));
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(3u)));

        // Dropped teammate (Red drops while allied with Green): Green becomes solo, Red shows "-", Blue+Black stay allied!
        w.dropped_mask = static_cast<uint8_t>(1u << 1u);
        w.player_scores = {275, 175, 310, 310};
        rec.clear();
        hud.render(rec, archive, w, cam);
        ASSERT_EQ(hud.hud_3d().layout().score_group_count, 3u);
        ASSERT_FALSE(hud.hud_3d().layout().score_groups[0].is_allied);
        ASSERT_TRUE(hud.hud_3d().layout().score_groups[0].active);
        ASSERT_EQ(hud.hud_3d().layout().score_groups[0].team_a, 0u);
        ASSERT_FALSE(hud.hud_3d().layout().score_groups[1].is_allied);
        ASSERT_FALSE(hud.hud_3d().layout().score_groups[1].active);
        ASSERT_EQ(hud.hud_3d().layout().score_groups[1].team_a, 1u);
        ASSERT_TRUE(hud.hud_3d().layout().score_groups[2].is_allied);
        ASSERT_EQ(hud.hud_3d().layout().score_groups[2].team_a, 2u);
        ASSERT_EQ(hud.hud_3d().layout().score_groups[2].team_b, 3u);
        ASSERT_EQ(count_text(rec, "275"), 1u);
        ASSERT_EQ(count_text(rec, "-"), 1u);
        ASSERT_EQ(count_text(rec, "310"), 1u);

        // Dynamic alliance break: restore Red and break all alliances -> cleanly expands back to 4 solo pills!
        w.dropped_mask = 0u;
        w.player_alliances = {4u, 4u, 4u, 4u};
        w.player_scores = {275, 175, 190, 120};
        rec.clear();
        hud.render(rec, archive, w, cam);
        ASSERT_EQ(hud.hud_3d().layout().score_group_count, 4u);
        ASSERT_EQ(count_text(rec, "275"), 1u);
        ASSERT_EQ(count_text(rec, "175"), 1u);
        ASSERT_EQ(count_text(rec, "190"), 1u);
        ASSERT_EQ(count_text(rec, "120"), 1u);

        // Direct Hud3D::render() detects mid-frame alliance change without prior sync_world() -> never stale!
        hud_3d::Hud3D direct;
        direct.sync_layout_only(full, 32, 32, 0u, true, false, false, -1, 0x0Fu);
        ASSERT_EQ(direct.layout().score_group_count, 4u);
        w.player_alliances = {1u, 0u, 3u, 2u};
        w.player_scores = {12450, 12450, 9870, 9870};
        CustomTeamColors custom{};
        ASSERT_TRUE(team_colors::parse_spec("9b59b6,f5d90b,06b6d4,ec4899", custom));
        direct.set_custom_team_colors(custom);
        hud_3d::RenderParams rp{};
        rp.local_team = 0u;
        rp.roster_mask = 0x0Fu;
        rp.now_ms = 2000u;
        rec.clear();
        direct.render(rec, w, rp, {});
        ASSERT_EQ(direct.layout().score_group_count, 2u);
        ASSERT_EQ(count_text(rec, "12450"), 1u);
        ASSERT_EQ(count_text(rec, "9870"), 1u);
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(0u, custom)));
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(1u, custom)));
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(2u, custom)));
        ASSERT_TRUE(saw_rgb(rec, team_colors::accent(3u, custom)));
    } TEST_END();

    // 5c. Individual Scores Hover Popover: WorldState individual scores, Hud3D hover tracking, popover content & modal/cancel suppression
    TEST_CASE("Score bar hover tracks pills cleanly, exposes real WorldState individual scores, and renders esports-glass popover") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;

        // 5c-1. SimulationEngine::get_world_state() populates distinct player_individual_scores alongside combined player_scores!
        ants::sim::SimulationEngine sim;
        sim.init(treasure, 123u);
        sim.set_player_score(0u, 240);
        sim.set_player_score(1u, 185);
        sim.set_player_score(2u, 190);
        sim.set_player_score(3u, 120);
        auto ally_pair = [&](uint8_t a, uint8_t b) {
            ants::sim::Command inv{};
            inv.type = ants::sim::CommandType::AllianceInvite;
            inv.issuer = a;
            inv.other_player = b;
            sim.apply_command(inv);
            ants::sim::Command acc{};
            acc.type = ants::sim::CommandType::AllianceAccept;
            acc.issuer = b;
            acc.other_player = a;
            sim.apply_command(acc);
        };
        ally_pair(0u, 1u);
        ally_pair(2u, 3u);
        const ants::sim::WorldState& live_ws = sim.get_world_state();
        ASSERT_TRUE(live_ws.has_individual_scores);
        ASSERT_EQ(live_ws.player_scores[0], 425);
        ASSERT_EQ(live_ws.player_scores[1], 425);
        ASSERT_EQ(live_ws.player_scores[2], 310);
        ASSERT_EQ(live_ws.player_scores[3], 310);
        ASSERT_EQ(live_ws.player_individual_scores[0], 240);
        ASSERT_EQ(live_ws.player_individual_scores[1], 185);
        ASSERT_EQ(live_ws.player_individual_scores[2], 190);
        ASSERT_EQ(live_ws.player_individual_scores[3], 120);

        // 5c-2. Hover tracking across 2v2, 2v1v1, and 4p FFA + continuous gap hover + instant clear on leave/cancel/reset
        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0u);
        hud.set_team_names({"Dave", "Sarah", "Alex", "Bot"});
        hud.set_on_team(true);
        hud.update(live_ws, 1u);

        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{-1});

        // 2v2 pills (0 and 1)
        const auto l2 = hud.hud_3d().layout();
        ASSERT_EQ(l2.score_group_count, 2u);
        for (uint8_t i = 0; i < 2u; ++i) {
            const LayoutRect& pr = l2.score_pills[i];
            ASSERT_TRUE(hud.handle_mouse_motion(pr.x + pr.w / 2, pr.y + pr.h / 2, sim, cam));
            ASSERT_TRUE(hud.hud_3d().is_scores_hovered());
            ASSERT_EQ(hud.hud_3d().hovered_score_group(), static_cast<int8_t>(i));
        }
        // 3 px gap between pills inside top_bar stays hovered seamlessly (group == -1, zero flicker)
        const int32_t gap_x = l2.score_pills[0].right() + 1;
        ASSERT_TRUE(hud.handle_mouse_motion(gap_x, l2.top_bar.y + l2.top_bar.h / 2, sim, cam));
        ASSERT_TRUE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{-1});

        // Moving onto timer, Gear button, or open battlefield clears hover immediately
        ASSERT_TRUE(hud.handle_mouse_motion(l2.timer_rect.x + 10, l2.timer_rect.y + 8, sim, cam));
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{-1});

        ASSERT_TRUE(hud.handle_mouse_motion(l2.btn_options.x + 8, l2.btn_options.y + 8, sim, cam));
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{-1});

        // Hover pill 0 -> popover renders below top_bar, yet battlefield clicks below top_bar remain 100% UNBLOCKED!
        ASSERT_TRUE(hud.handle_mouse_motion(l2.score_pills[0].x + 10, l2.score_pills[0].y + 8, sim, cam));
        ASSERT_TRUE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{0});
        ASSERT_TRUE(hud.over_map(l2.top_bar.right() - 40, l2.top_bar.bottom() + 40));
        ASSERT_FALSE(hud.hud_3d().shields_point(l2.top_bar.right() - 40, l2.top_bar.bottom() + 40));

        // RecordingRenderer checks: hovered 2v2 shows header, stat columns, all 4 player names + "(You)" + individual scores + Team totals
        RecordingRenderer rec;
        hud.render(rec, archive, live_ws, cam);
        ASSERT_TRUE(rec.has_text("SCORECARD"));
        ASSERT_TRUE(rec.has_text("PTS"));
        ASSERT_TRUE(rec.has_text("K"));
        ASSERT_TRUE(rec.has_text("D"));
        ASSERT_TRUE(rec.has_text("ANTS"));
        ASSERT_TRUE(rec.has_text("HATCH"));
        ASSERT_TRUE(rec.has_text("BOMB"));
        ASSERT_TRUE(rec.has_text("FIRE"));
        ASSERT_TRUE(rec.has_text("Dave (You)"));
        ASSERT_TRUE(rec.has_text("240"));
        ASSERT_TRUE(rec.has_text("Sarah"));
        ASSERT_TRUE(rec.has_text("185"));
        ASSERT_TRUE(rec.has_text("Alex"));
        ASSERT_TRUE(rec.has_text("190"));
        ASSERT_TRUE(rec.has_text("Bot"));
        ASSERT_TRUE(rec.has_text("120"));
        ASSERT_TRUE(rec.has_text("Team"));
        ASSERT_TRUE(rec.has_text("425"));
        ASSERT_TRUE(rec.has_text("310"));

        // Moving onto open battlefield hides popover completely
        ASSERT_FALSE(hud.handle_mouse_motion(400, 260, sim, cam));
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{-1});
        rec.clear();
        hud.render(rec, archive, live_ws, cam);
        ASSERT_FALSE(rec.has_text("SCORECARD"));
        ASSERT_FALSE(rec.has_text("240"));
        ASSERT_FALSE(rec.has_text("185"));
        ASSERT_TRUE(rec.has_text("425"));
        ASSERT_TRUE(rec.has_text("310"));

        // cancel_press(), clear_hover(), set_menu_latched(true), and modal open all clear & suppress popover
        ASSERT_TRUE(hud.handle_mouse_motion(l2.score_pills[0].x + 10, l2.score_pills[0].y + 8, sim, cam));
        ASSERT_TRUE(hud.hud_3d().is_scores_hovered());
        hud.cancel_press();
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{-1});

        ASSERT_TRUE(hud.handle_mouse_motion(l2.score_pills[1].x + 10, l2.score_pills[1].y + 8, sim, cam));
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{1});
        hud.clear_hover();
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{-1});

        ASSERT_TRUE(hud.handle_mouse_motion(l2.score_pills[0].x + 10, l2.score_pills[0].y + 8, sim, cam));
        hud.set_menu_latched(true);
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        rec.clear();
        hud.render(rec, archive, live_ws, cam);
        ASSERT_FALSE(rec.has_text("SCORECARD"));
        hud.set_menu_latched(false);

        // Modal / countdown blocks hover cleanly
        hud.open_quit_dialog();
        hud.handle_mouse_motion(l2.score_pills[0].x + 10, l2.score_pills[0].y + 8, sim, cam);
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        hud.close_quit_dialog();

        hud.start_match_modal(false);
        hud.handle_mouse_motion(l2.score_pills[0].x + 10, l2.score_pills[0].y + 8, sim, cam);
        ASSERT_FALSE(hud.hud_3d().is_scores_hovered());
        hud.dismiss_match_start_modal();

        // 5c-3. Direct Hud3D test across 2v1v1, 4p FFA, dropped seat, unrostered seat, fallback, spectate, and long names
        hud_3d::Hud3D direct;
        ants::sim::WorldState w{};
        w.width = 32u;
        w.height = 32u;
        w.match_time_remaining_ms = 540000u;

        // 2v1v1 (3 pills)
        w.player_alliances = {1u, 0u, 4u, 4u};
        w.player_scores = {425, 425, 190, 120};
        w.player_individual_scores = {240, 185, 190, 120};
        w.has_individual_scores = true;
        direct.sync_world(full, w, 0u, 0u, {}, -1, true, false, 32, 32, 0x0Fu);
        ASSERT_EQ(direct.layout().score_group_count, 3u);
        for (uint8_t i = 0; i < 3u; ++i) {
            const LayoutRect& pr = direct.layout().score_pills[i];
            ASSERT_TRUE(direct.handle_mouse_motion(pr.x + pr.w / 2, pr.y + pr.h / 2));
            ASSERT_TRUE(direct.is_scores_hovered());
            ASSERT_EQ(direct.hovered_score_group(), static_cast<int8_t>(i));
        }

        // 4p FFA (4 pills) + reset_match_state() clears hover
        w.player_alliances = {4u, 4u, 4u, 4u};
        w.player_scores = {240, 185, 160, 120};
        w.has_individual_scores = false;  // verifies solo fallback to player_scores!
        direct.sync_world(full, w, 0u, 0u, {}, -1, true, false, 32, 32, 0x0Fu);
        ASSERT_EQ(direct.layout().score_group_count, 4u);
        for (uint8_t i = 0; i < 4u; ++i) {
            const LayoutRect& pr = direct.layout().score_pills[i];
            ASSERT_TRUE(direct.handle_mouse_motion(pr.x + pr.w / 2, pr.y + pr.h / 2));
            ASSERT_TRUE(direct.is_scores_hovered());
            ASSERT_EQ(direct.hovered_score_group(), static_cast<int8_t>(i));
        }
        std::array<std::string, 4> ffa_names = {"Dave", "Sarah", "Alex", "Bot"};
        hud_3d::RenderParams rp{};
        rp.local_team = 0u;
        rp.roster_mask = 0x0Fu;
        rp.team_names = &ffa_names;
        rp.now_ms = 2000u;
        rec.clear();
        direct.render(rec, w, rp, {});
        ASSERT_TRUE(rec.has_text("SCORECARD"));
        ASSERT_TRUE(rec.has_text("Dave (You)"));
        ASSERT_TRUE(rec.has_text("240"));
        ASSERT_TRUE(rec.has_text("185"));
        ASSERT_TRUE(rec.has_text("160"));
        ASSERT_TRUE(rec.has_text("120"));

        // Unrostered seat 3 skipped & dropped seat 2 shows "Out"
        w.dropped_mask = static_cast<uint8_t>(1u << 2u);
        rp.roster_mask = 0x07u;
        direct.sync_world(full, w, 0u, 0u, {}, -1, true, false, 32, 32, 0x07u);
        ASSERT_TRUE(direct.handle_mouse_motion(direct.layout().score_pills[0].x + 8,
                                               direct.layout().score_pills[0].y + 8));
        rec.clear();
        direct.render(rec, w, rp, {});
        ASSERT_TRUE(rec.has_text("Out"));
        ASSERT_FALSE(rec.has_text("Bot"));

        // Allied without has_individual_scores -> falls back to "-" individual while showing combined Team total
        w.dropped_mask = 0u;
        w.player_alliances = {1u, 0u, 4u, 4u};
        w.player_scores = {425, 425, 190, 120};
        w.has_individual_scores = false;
        rp.roster_mask = 0x0Fu;
        direct.sync_world(full, w, 0u, 0u, {}, -1, true, false, 32, 32, 0x0Fu);
        ASSERT_TRUE(direct.handle_mouse_motion(direct.layout().score_pills[0].x + 8,
                                               direct.layout().score_pills[0].y + 8));
        rec.clear();
        direct.render(rec, w, rp, {});
        ASSERT_TRUE(rec.has_text("Team"));
        ASSERT_TRUE(rec.has_text("425"));
        ASSERT_TRUE(rec.has_text("-"));

        // Spectate mode omits "(You)"
        hud_3d::ReplayDockState rds{};
        rds.visible = true;
        rds.roster_mask = 0x0Fu;
        direct.set_replay_dock_state(rds);
        w.has_individual_scores = true;
        direct.sync_world(full, w, 0u, 0u, {}, -1, false, false, 32, 32, 0x0Fu);
        ASSERT_TRUE(direct.handle_mouse_motion(direct.layout().score_pills[0].x + 8,
                                               direct.layout().score_pills[0].y + 8));
        rec.clear();
        direct.render(rec, w, rp, {});
        ASSERT_TRUE(rec.has_text("Dave"));
        ASSERT_FALSE(rec.has_text("Dave (You)"));

        // Long player name with clan tag truncates cleanly with "..." while preserving " (You)"
        {
            std::array<std::string, 4> long_names = {
                "[CLAN] MaximilianTheGreatConquerorOfAllAnts",
                "[PRO] CommanderSarahOfTheNorthernRidge",
                "[APEX] TacticalAlex",
                "[BOT] Hyperion"
            };
            hud_3d::ReplayDockState off_dock{};
            direct.set_replay_dock_state(off_dock);
            rp.team_names = &long_names;
            w.has_individual_scores = true;
            w.player_individual_scores = {7120, 5330, 190, 120};
            direct.sync_world(full, w, 0u, 0u, {}, -1, true, false, 32, 32, 0x0Fu);
            ASSERT_TRUE(direct.handle_mouse_motion(direct.layout().score_pills[0].x + 8,
                                                   direct.layout().score_pills[0].y + 8));
            rec.clear();
            direct.render(rec, w, rp, {});
            ASSERT_TRUE(rec.has_text_substr("... (You)"));
            ASSERT_TRUE(rec.has_text("7120"));
            ASSERT_TRUE(rec.has_text("5330"));
        }

        // reset_match_state() clears hover
        direct.reset_match_state();
        ASSERT_FALSE(direct.is_scores_hovered());
        ASSERT_EQ(direct.hovered_score_group(), int8_t{-1});

        // 5c-4. Hold-Tab shortcut shows popover without mouse hover and clears cleanly on release/clear/chat/reset
        ASSERT_FALSE(direct.score_tab_held());
        w.player_alliances = {4u, 4u, 4u, 4u};
        w.player_scores = {240, 185, 160, 120};
        w.has_individual_scores = false;
        rp.team_names = &ffa_names;
        rp.roster_mask = 0x0Fu;
        direct.sync_world(full, w, 0u, 0u, {}, -1, true, false, 32, 32, 0x0Fu);
        direct.set_score_tab_held(true);
        ASSERT_TRUE(direct.score_tab_held());
        ASSERT_FALSE(direct.is_scores_hovered());
        rec.clear();
        direct.render(rec, w, rp, {});
        ASSERT_TRUE(rec.has_text("SCORECARD"));
        ASSERT_TRUE(rec.has_text("Dave (You)"));
        ASSERT_TRUE(rec.has_text("Sarah"));
        direct.set_score_tab_held(false);
        ASSERT_FALSE(direct.score_tab_held());
        rec.clear();
        direct.render(rec, w, rp, {});
        ASSERT_FALSE(rec.has_text("SCORECARD"));

        direct.set_score_tab_held(true);
        direct.clear_score_hover();
        ASSERT_FALSE(direct.score_tab_held());

        direct.set_score_tab_held(true);
        direct.clear_hover();
        ASSERT_FALSE(direct.score_tab_held());

        direct.set_score_tab_held(true);
        direct.open_chat_input(2000u, false, false);
        ASSERT_FALSE(direct.score_tab_held());

        direct.set_score_tab_held(true);
        direct.reset_match_state();
        ASSERT_FALSE(direct.score_tab_held());
    } TEST_END();

    // 5c-5. In-game Tab scorecard live stats columns, 187 mode, allied totals, Fog of War fairness & responsive geometry
    run_hud_3d_scorecard_tests(treasure, g_test_count, g_assert_count, g_test_failures);

    // 6. Redesigned modern 3D tactical minimap palette, Black-team legibility, and strict 1998 fog/bomb fairness
    TEST_CASE("Modern 3D tactical minimap renders sRGB terrain/markers cleanly with strict fog & bomb fairness") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;

        ants::sim::WorldState w;
        w.width = 32;
        w.height = 32;
        w.player_alliances = {255, 255, 255, 255};
        w.cells.assign(32u * 32u, ants::sim::TileCell{});
        for (auto& c : w.cells) { c.terrain_type = ants::sim::TERRAIN_WALKABLE; c.surface_type = ants::sim::SurfaceType::Grass; }
        auto cell_at = [&](int32_t tx, int32_t ty) -> ants::sim::TileCell& {
            return w.cells[static_cast<size_t>(ty) * 32u + static_cast<size_t>(tx)];
        };
        for (int32_t y = 2; y <= 11; ++y)
            for (int32_t x = 2; x <= 11; ++x) { cell_at(x, y).terrain_type = ants::sim::TERRAIN_WATER; cell_at(x, y).surface_type = ants::sim::SurfaceType::Water; }
        cell_at(6, 6).interactive_id = ants::sim::TILE_BRIDGE4;
        for (int32_t y = 4; y <= 8; ++y)
            for (int32_t x = 14; x <= 18; ++x) { cell_at(x, y).surface_type = ants::sim::SurfaceType::Mud; cell_at(x, y).is_mud = true; }
        for (int32_t y = 6; y <= 8; ++y)
            for (int32_t x = 22; x <= 24; ++x) { cell_at(x, y).interactive_id = 253u; cell_at(x, y).is_food = true; }
        cell_at(24, 16).interactive_id = ants::sim::TILE_FIREWALL;
        cell_at(16, 16).interactive_id = ants::sim::BOMB_BLACK;
        w.anthills.push_back(ants::assets::AnthillSpawn{248u, 22u, 2u, 0u, 0u});
        w.anthills.push_back(ants::assets::AnthillSpawn{245u, 24u, 24u, 3u, 0u});
        ants::sim::AntSnapshot a_green{}, a_black{}, a_red{};
        a_green.id = 1; a_green.player_id = 0; a_green.px = 5 * 32 + 16; a_green.py = 18 * 32 + 16; a_green.hp = 100;
        a_black.id = 2; a_black.player_id = 3; a_black.px = 14 * 32 + 16; a_black.py = 24 * 32 + 16; a_black.hp = 100;
        a_red.id = 3; a_red.player_id = 1; a_red.px = 26 * 32 + 16; a_red.py = 12 * 32 + 16; a_red.hp = 100;
        w.ants = {a_green, a_black, a_red};

        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());
        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);

        RecordingRenderer rec;
        hud.render(rec, archive, w, cam);
        ASSERT_EQ(rec.rgba_images, 1);
        ASSERT_TRUE(rec.has_text("TACTICAL MAP") && rec.last_rgba_w > 50 && rec.last_rgba_h > 50);

        auto pixel = [&](int32_t px, int32_t py) -> std::array<uint8_t, 3> {
            const size_t i = (static_cast<size_t>(py) * static_cast<size_t>(rec.last_rgba_w) + static_cast<size_t>(px)) * 4u;
            return {rec.last_rgba[i], rec.last_rgba[i + 1u], rec.last_rgba[i + 2u]};
        };
        auto px_at_tile = [&](int32_t tx, int32_t ty) -> std::array<uint8_t, 3> {
            const int32_t px = std::clamp((tx * 32 + 16) * rec.last_rgba_w / (32 * 32), 0, rec.last_rgba_w - 1);
            const int32_t py = std::clamp((ty * 32 + 16) * rec.last_rgba_h / (32 * 32), 0, rec.last_rgba_h - 1);
            return pixel(px, py);
        };

        const auto shore_w = px_at_tile(2, 6), deep_w = px_at_tile(8, 8);
        ASSERT_TRUE(static_cast<int>(deep_w[2]) > static_cast<int>(deep_w[0]) + 45 && shore_w[2] > deep_w[2]);
        const auto br = px_at_tile(6, 6);
        ASSERT_GT(static_cast<int>(br[0]), static_cast<int>(br[2]) + 35);
        const auto mud = px_at_tile(16, 6);
        ASSERT_TRUE(std::abs(static_cast<int>(mud[0]) - static_cast<int>(mud[2])) <= 16 && mud[0] >= 52u && mud[0] <= 102u);
        const auto earth = px_at_tile(18, 16), bomb_cell = px_at_tile(16, 16);
        ASSERT_TRUE(earth[0] > earth[2] && std::abs(static_cast<int>(bomb_cell[0]) - static_cast<int>(earth[0])) <= 20);
        const auto food = px_at_tile(23, 7), fire = px_at_tile(24, 16);
        ASSERT_TRUE(food[0] > 180u && food[1] > 130u && food[2] < 130u);
        ASSERT_TRUE(fire[0] > 210u && fire[1] > 90u && fire[2] < 90u);

        const auto green = team_colors::minimap_fill(0u);
        const std::array<uint8_t, 3> fill{green.r, green.g, green.b}, outline{9, 11, 15}, halo{7, 9, 11};
        const int32_t hx = 4 * rec.last_rgba_w / 32, hy = 24 * rec.last_rgba_h / 32;
        const int32_t ax = a_green.px * rec.last_rgba_w / 1024, ay = a_green.py * rec.last_rgba_h / 1024;
        ASSERT_TRUE(pixel(hx, hy) == fill && pixel(hx, hy) == pixel(hx + 1, hy));
        ASSERT_TRUE(pixel(hx - 3, hy - 3)[0] > pixel(hx + 3, hy + 3)[0]);
        for (int32_t dy = -4; dy <= 4; ++dy) {
            for (int32_t dx = -4; dx <= 4; ++dx) {
                const int32_t radius = std::max(std::abs(dx), std::abs(dy));
                if (radius == 4) { ASSERT_TRUE(pixel(hx + dx, hy + dy) == outline); }
                if (radius <= 2) { ASSERT_TRUE(pixel(ax + dx, ay + dy) == (radius == 2 ? halo : fill)); }
            }
        }

        // Black team ant dot has bright silver-slate rim around dark obsidian core
        const int32_t bx = (14 * 32 + 16) * rec.last_rgba_w / (32 * 32);
        const int32_t by = (24 * 32 + 16) * rec.last_rgba_h / (32 * 32);
        const size_t bi_rim = (static_cast<size_t>(by - 1) * static_cast<size_t>(rec.last_rgba_w) + static_cast<size_t>(bx)) * 4u;
        const size_t bi_core = (static_cast<size_t>(by) * static_cast<size_t>(rec.last_rgba_w) + static_cast<size_t>(bx)) * 4u;
        ASSERT_TRUE(rec.last_rgba[bi_rim] > 195u && rec.last_rgba[bi_rim + 2u] > 210u && rec.last_rgba[bi_core] < 60u);

        // A colony footprint must add neither a second square nor an object shadow.
        const auto base_only = rec.last_rgba;
        for (int32_t y = 22; y < 26; ++y)
            for (int32_t x = 2; x < 6; ++x) cell_at(x, y).interactive_id = 248u;
        rec.clear();
        hud.render(rec, archive, w, cam);
        ASSERT_TRUE(rec.last_rgba == base_only);

        // Strict 1998 Fog of War fairness: hidden food, fire wall, power-up, and enemy ant leak ZERO pixels in fog!
        cell_at(28, 18).interactive_id = ants::sim::PU_COMBAT;
        w.fog_of_war_enabled = true;
        w.fog_revealed.assign(32u * 32u, 0u);
        for (int32_t y = 0; y < 32; ++y)
            for (int32_t x = 0; x < 10; ++x) w.fog_revealed[static_cast<size_t>(y) * 32u + static_cast<size_t>(x)] = 1u;
        rec.clear();
        hud.render(rec, archive, w, cam);
        const std::vector<uint8_t> fog_with_hidden = rec.last_rgba;

        for (int32_t y = 6; y <= 8; ++y)
            for (int32_t x = 22; x <= 24; ++x) { cell_at(x, y).interactive_id = ants::sim::TILE_EMPTY; cell_at(x, y).is_food = false; }
        cell_at(24, 16).interactive_id = ants::sim::TILE_EMPTY;
        cell_at(28, 18).interactive_id = ants::sim::TILE_EMPTY;
        w.ants = {a_green, a_black};
        rec.clear();
        hud.render(rec, archive, w, cam);
        ASSERT_EQ(fog_with_hidden.size(), rec.last_rgba.size());
        size_t fog_diffs = 0u;
        for (int32_t y = 0; y < rec.last_rgba_h; ++y) {
            for (int32_t x = (rec.last_rgba_w * 60) / 100; x < rec.last_rgba_w; ++x) {
                const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(rec.last_rgba_w) + static_cast<size_t>(x)) * 4u;
                if (fog_with_hidden[i] != rec.last_rgba[i] || fog_with_hidden[i + 1u] != rec.last_rgba[i + 1u] ||
                    fog_with_hidden[i + 2u] != rec.last_rgba[i + 2u]) ++fog_diffs;
            }
        }
        ASSERT_EQ(fog_diffs, 0u);
        const auto shrouded = px_at_tile(20, 12);
        ASSERT_TRUE(shrouded[0] >= shrouded[2] && shrouded[0] < 60u && shrouded[1] < 65u && shrouded[2] < 75u);
    } TEST_END();

    // 6b. 3D smooth edge-scrolling: full 12px border + 4 corners, uninterrupted top border, and dt spike clamp
    TEST_CASE("3D input_tick_smooth scrolls full 12px band and 4 corners, clears top_bar edge, and clamps dt spikes") {
        using namespace ants::app;
        ants::sim::SimulationEngine sim;
        sim.init_test_world(60, 60, 1, 720000);
        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);
        hud.update(sim.get_world_state(), 100);
        const auto& l = hud.hud_3d().layout();

        ViewportCamera cam;
        cam.set_view(full.view());
        cam.overscroll_px = 6 * TILE_SIZE;
        cam.center_on(960, 960, 60, 60);
        const float cx0 = cam.x;
        const float cy0 = cam.y;

        // 1. All 4 edges at inner pixels 8..11 (old dead band!) scroll cleanly
        auto test_pan = [&](int32_t mx, int32_t my, float dt, float& out_dx, float& out_dy) -> bool {
            cam.set_origin(cx0, cy0, 60, 60);
            const bool moved = hud.input_tick_smooth(cam, 60, 60, mx, my, dt);
            out_dx = cam.x - cx0;
            out_dy = cam.y - cy0;
            return moved;
        };

        float dx = 0.0f, dy = 0.0f;
        ASSERT_TRUE(test_pan(480, 11, 0.016f, dx, dy));
        ASSERT_LT(dy, -10.0f);
        ASSERT_TRUE(test_pan(480, 540 - 12, 0.016f, dx, dy));
        ASSERT_GT(dy, 10.0f);
        ASSERT_TRUE(test_pan(11, 270, 0.016f, dx, dy));
        ASSERT_LT(dx, -10.0f);
        ASSERT_TRUE(test_pan(960 - 12, 270, 0.016f, dx, dy));
        ASSERT_GT(dx, 10.0f);

        // 2. All 4 corner dead-zone points scroll smoothly in BOTH X and Y
        ASSERT_TRUE(test_pan(8, 0, 0.016f, dx, dy));
        ASSERT_TRUE(dx < -10.0f && dy < -10.0f);
        ASSERT_TRUE(test_pan(960 - 8, 0, 0.016f, dx, dy));
        ASSERT_TRUE(dx > 10.0f && dy < -10.0f);
        ASSERT_TRUE(test_pan(8, 539, 0.016f, dx, dy));
        ASSERT_TRUE(dx < -10.0f && dy > 10.0f);
        ASSERT_TRUE(test_pan(960 - 8, 539, 0.016f, dx, dy));
        ASSERT_TRUE(dx > 10.0f && dy > 10.0f);

        // 3. Top border over read-only top_bar chrome (y=8) does NOT interrupt north edge-scrolling
        //    and shows ScrollN cursor, while interactive Gear button STILL pauses edge-scrolling!
        const int32_t bar_score_x = l.top_bar.x + 20;
        ASSERT_TRUE(l.top_bar.contains(bar_score_x, 8));
        ASSERT_FALSE(l.btn_options.contains(bar_score_x, 8));
        ASSERT_TRUE(test_pan(bar_score_x, 8, 0.016f, dx, dy));
        ASSERT_LT(dy, -10.0f);
        cam.set_origin(cx0, cy0, 60, 60);
        ASSERT_EQ(hud.evaluate_cursor(bar_score_x, 8, sim.get_world_state(), sim.grid(), cam), CursorType::ScrollN);

        const int32_t gear_x = l.btn_options.x + l.btn_options.w / 2;
        const int32_t gear_y = l.btn_options.y + 2;  // y=10, inside 12px band AND inside Gear button
        ASSERT_TRUE(l.btn_options.contains(gear_x, gear_y));
        ASSERT_FALSE(test_pan(gear_x, gear_y, 0.016f, dx, dy));
        cam.set_origin(cx0, cy0, 60, 60);
        ASSERT_EQ(hud.evaluate_cursor(gear_x, gear_y, sim.get_world_state(), sim.grid(), cam), CursorType::Normal);

        // 4. Single-frame dt spike clamping: huge hitch dt (0.25s) is capped identically to 0.0333s (no multi-frame lurch)
        float dx_cap = 0.0f, dy_cap = 0.0f;
        float dx_spike = 0.0f, dy_spike = 0.0f;
        ASSERT_TRUE(test_pan(480, 0, 0.0333f, dx_cap, dy_cap));
        ASSERT_TRUE(test_pan(480, 0, 0.250f, dx_spike, dy_spike));
        ASSERT_NEAR(dy_spike, dy_cap, 1e-4f);
        ASSERT_LT(std::fabs(dy_spike), 45.0f);
    } TEST_END();

    TEST_CASE("H3D.31 Spectator / Replay Clicking Any Colony Anthill Shows Read-Only Remaining Egg Count (Live Updates, Zero Overlap With Replay Dock, Touch-Pan Safe, Active Gameplay Untouched)") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;

        ants::sim::SimulationEngine engine;
        engine.init(treasure, 77u);
        engine.set_player_eggs(0, 7u);
        engine.set_player_eggs(1, 4u);
        engine.set_player_eggs(2, 12u);
        engine.set_player_eggs(3, 0u);
        for (int t = 0; t < 4; ++t) engine.tick();

        std::array<ants::sim::TileCoord, 4> hills{};
        for (const auto& h : engine.grid().anthills()) {
            if (h.team_id < 4u) hills[h.team_id] = ants::sim::TileCoord{static_cast<int32_t>(h.x) + 1, static_cast<int32_t>(h.y) + 1};
        }
        // Find a living ant not standing on an anthill tile, plus an open non-anthill tile.
        ants::sim::TileCoord ant_tile{-1, -1};
        const auto on_any_hill = [&](int32_t tx, int32_t ty) {
            for (const auto& h : engine.grid().anthills()) {
                if (tx >= static_cast<int32_t>(h.x) && tx < static_cast<int32_t>(h.x) + 4 &&
                    ty >= static_cast<int32_t>(h.y) && ty < static_cast<int32_t>(h.y) + 4) return true;
            }
            return false;
        };
        for (const auto& a : engine.get_world_state().ants) {
            if (!on_any_hill(a.tile_x, a.tile_y)) {
                ant_tile = ants::sim::TileCoord{a.tile_x, a.tile_y};
                break;
            }
        }
        ASSERT_TRUE(ant_tile.x >= 0);
        ants::sim::TileCoord empty_tile{0, 0};
        for (int32_t ty = 2; ty < static_cast<int32_t>(engine.grid().height()) - 2; ++ty) {
            bool found = false;
            for (int32_t tx = 2; tx < static_cast<int32_t>(engine.grid().width()) - 2; ++tx) {
                if (on_any_hill(tx, ty)) continue;
                bool has_ant = false;
                for (const auto& a : engine.get_world_state().ants) {
                    if (a.tile_x == tx && a.tile_y == ty) { has_ant = true; break; }
                }
                if (!has_ant) {
                    empty_tile = ants::sim::TileCoord{tx, ty};
                    found = true;
                    break;
                }
            }
            if (found) break;
        }

        const ScreenLayout full = ScreenLayout::full_bleed_size(1280, 720);
        ViewportCamera cam;
        cam.set_view(full.view());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0, false);
        hud.set_sim_query(&engine);
        hud.set_roster_mask(0x0Fu);
        hud.set_team_names(std::array<std::string, 4>{"Alice", "Bob", "", "BotHard"});
        hud.set_view_only(true);
        hud_3d::ReplayDockState dock;
        dock.visible = true;
        dock.is_live = true;
        dock.roster_mask = 0x0Fu;
        dock.team_names = {"Alice", "Bob", "", "BotHard"};
        hud.set_replay_dock_state(dock);

        struct CountingSink : ants::sim::CommandSink {
            int count{0};
            ants::sim::CommandResult submit(const ants::sim::Command&) override { ++count; return {}; }
        } cmd_sink;
        int markers = 0;
        hud.set_command_sink(&cmd_sink);
        hud.set_on_spawn_click_marker([&](int32_t, int32_t) { ++markers; });

        const auto focus_and_screen = [&](ants::sim::TileCoord t) -> std::pair<int32_t, int32_t> {
            const int32_t wx = t.x * 32 + 16;
            const int32_t wy = t.y * 32 + 16;
            cam.center_on(wx, wy, engine.grid().width(), engine.grid().height());
            return {full.view().x + (wx - cam.world_x), full.view().y + (wy - cam.world_y)};
        };
        const auto click_tile = [&](ants::sim::TileCoord t) {
            const auto [sx, sy] = focus_and_screen(t);
            const bool captured = hud.handle_mouse_down(sx, sy, SDL_BUTTON_LEFT, engine, cam);
            ASSERT_FALSE(captured);                    // never captures map press -> single-finger touch pan (#117) unaffected
            ASSERT_FALSE(hud.is_dragging());
            hud.handle_mouse_up(sx, sy, SDL_BUTTON_LEFT, engine, cam);
        };

        // Cursor: Select over anthills, Normal over ants and empty ground in view-only mode
        {
            const auto [hx, hy] = focus_and_screen(hills[2]);
            ASSERT_TRUE(hud.evaluate_cursor(hx, hy, engine.get_world_state(), engine.grid(), cam) == CursorType::Select);
            const auto [ax, ay] = focus_and_screen(ant_tile);
            ASSERT_TRUE(hud.evaluate_cursor(ax, ay, engine.get_world_state(), engine.grid(), cam) == CursorType::Normal);
            const auto [gx, gy] = focus_and_screen(empty_tile);
            ASSERT_TRUE(hud.evaluate_cursor(gx, gy, engine.get_world_state(), engine.grid(), cam) == CursorType::Normal);
        }

        // Clicking an ant in view-only mode never selects it
        click_tile(ant_tile);
        ASSERT_EQ(hud.get_selected_ant_id(), 0u);
        ASSERT_EQ(hud.get_selected_base_team_id(), -1);
        ASSERT_FALSE(hud.hud_3d().spectator_base_card_visible());

        // Dragging (>4 px) across the map and releasing over an anthill does NOT select it
        {
            const auto [hx, hy] = focus_and_screen(hills[1]);
            ASSERT_FALSE(hud.handle_mouse_down(hx - 24, hy - 24, SDL_BUTTON_LEFT, engine, cam));
            hud.handle_mouse_up(hx, hy, SDL_BUTTON_LEFT, engine, cam);
            ASSERT_EQ(hud.get_selected_base_team_id(), -1);
        }

        // Click Red's anthill (team 1, named "Bob", 4 eggs)
        click_tile(hills[1]);
        ASSERT_EQ(hud.get_selected_base_team_id(), 1);
        ASSERT_TRUE(hud.hud_3d().spectator_base_card_visible());
        ASSERT_FALSE(hud.hud_3d().hatch_visible());
        ASSERT_EQ(hud.hud_3d().inspected_base_team_id(), 1);

        RecordingRenderer rec;
        hud.render(rec, archive, engine.get_world_state(), cam);
        ASSERT_TRUE(rec.has_text_substr("Bob"));
        ASSERT_TRUE(rec.has_text_substr("Eggs Remaining: 4"));
        ASSERT_FALSE(rec.has_text_substr("Hatch"));

        // Non-overlap with Replay Dock, Chat, Minimap, and Top Bar at 1280x720 and narrow 640x480
        for (const ScreenLayout& scr : {full, ScreenLayout::full_bleed_size(640, 480)}) {
            hud.set_layout(scr);
            rec.clear();
            hud.render(rec, archive, engine.get_world_state(), cam);
            const auto& l = hud.hud_3d().layout();
            ASSERT_TRUE(l.selection_card.w > 0 && l.selection_card.h > 0);
            ASSERT_TRUE(l.btn_hatch.w == 0 && l.btn_hatch.h == 0);
            ASSERT_TRUE(l.selection_card.bottom() <= l.replay_dock.y);
            ASSERT_FALSE(rects_overlap(l.selection_card, l.replay_dock));
            ASSERT_FALSE(rects_overlap(l.selection_card, l.minimap_frame));
            ASSERT_FALSE(rects_overlap(l.selection_card, l.top_bar));
            ASSERT_FALSE(rects_overlap(l.selection_card, l.chat_panel));
        }
        hud.set_layout(full);

        // Live egg count updates while selected (4 -> 2 -> 0)
        engine.set_player_eggs(1, 2u);
        engine.tick();
        rec.clear();
        hud.render(rec, archive, engine.get_world_state(), cam);
        ASSERT_TRUE(rec.has_text_substr("Eggs Remaining: 2"));

        engine.set_player_eggs(1, 0u);
        engine.tick();
        rec.clear();
        hud.render(rec, archive, engine.get_world_state(), cam);
        ASSERT_TRUE(rec.has_text_substr("Eggs Remaining: 0"));

        // Clicking on the read-only card itself shields the map (keeps card open) and submits 0 commands
        {
            const LayoutRect card = hud.hud_3d().layout().selection_card;
            ASSERT_TRUE(hud.handle_mouse_down(card.x + card.w / 2, card.y + card.h / 2, SDL_BUTTON_LEFT, engine, cam));
            hud.handle_mouse_up(card.x + card.w / 2, card.y + card.h / 2, SDL_BUTTON_LEFT, engine, cam);
            ASSERT_EQ(hud.get_selected_base_team_id(), 1);
            ASSERT_EQ(cmd_sink.count, 0);
        }

        // Switching to another colony's anthill (team 2, unnamed -> "<Color> Anthill", 12 eggs) + Web mode (dock hidden)
        dock.visible = false;
        hud.set_replay_dock_state(dock);
        click_tile(hills[2]);
        ASSERT_EQ(hud.get_selected_base_team_id(), 2);
        rec.clear();
        hud.render(rec, archive, engine.get_world_state(), cam);
        ASSERT_TRUE(rec.has_text_substr("Anthill"));
        ASSERT_TRUE(rec.has_text_substr("Eggs Remaining: 12"));
        ASSERT_FALSE(rec.has_text_substr("Hatch"));

        // Clicking empty ground dismisses the card
        click_tile(empty_tile);
        ASSERT_EQ(hud.get_selected_base_team_id(), -1);
        ASSERT_FALSE(hud.hud_3d().spectator_base_card_visible());
        ASSERT_EQ(cmd_sink.count, 0);
        ASSERT_EQ(markers, 0);

        // Active gameplay untouched: view_only=false shows Hatch on own anthill (0), hides card on enemy anthill (1)
        hud.set_view_only(false);
        hud.select_base(1);
        rec.clear();
        hud.render(rec, archive, engine.get_world_state(), cam);
        ASSERT_FALSE(hud.hud_3d().selection_visible());
        ASSERT_FALSE(rec.has_text_substr("Eggs Remaining:"));

        hud.select_base(0);
        rec.clear();
        hud.render(rec, archive, engine.get_world_state(), cam);
        ASSERT_TRUE(hud.hud_3d().selection_visible());
        ASSERT_TRUE(hud.hud_3d().hatch_visible());
        ASSERT_TRUE(rec.has_text_substr("Eggs Ready: 7"));
        ASSERT_TRUE(rec.has_text_substr("Hatch"));
    } TEST_END();

    // 4b. Desktop 3D ReplayDock3D single player-name row + conditional Fog-of-War Vision strip (#473)
    TEST_CASE("ReplayDock3D keeps a single player-name row, omits Vision controls when FoW is off, and renders compact eye toggles when FoW is on") {
        using namespace ants::app;
        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1280, 720}, {1920, 1080}
        }};
        for (const auto& [w, h] : sizes) {
            const ScreenLayout full = ScreenLayout::full_bleed_size(w, h);
            const hud_3d::Layout l_nofog = hud_3d::Layout::compute(
                full, 60, 60, false, false, true, false, true, nullptr, 0x0Fu, 0u, nullptr, false);
            const hud_3d::Layout l_fog = hud_3d::Layout::compute(
                full, 60, 60, false, false, true, false, true, nullptr, 0x0Fu, 0u, nullptr, true);
            ASSERT_EQ(l_nofog.replay_dock.h, 100);
            ASSERT_EQ(l_fog.replay_dock.h, 116);

            for (const hud_3d::Layout* lp : {&l_nofog, &l_fog}) {
                ASSERT_TRUE(lp->selection_card.bottom() <= lp->replay_dock.y);
                ASSERT_FALSE(rects_overlap(lp->selection_card, lp->replay_dock));
                ASSERT_FALSE(rects_overlap(lp->replay_dock, lp->minimap_frame));
            }

            for (const uint8_t mask : {uint8_t{0x0Fu}, uint8_t{0x05u}, uint8_t{0x03u}, uint8_t{0x09u}}) {
                const hud_3d::ReplayDockLayout dl_off =
                    hud_3d::ReplayDockLayout::compute(l_nofog.replay_dock, mask, false, false);
                ASSERT_EQ(dl_off.vision_label.w, 0);
                ASSERT_EQ(dl_off.btn_vision_all.w, 0);
                for (uint8_t s = 0; s < 4u; ++s) {
                    ASSERT_EQ(dl_off.btn_vision_players[s].w, 0);
                }

                const hud_3d::ReplayDockLayout dl =
                    hud_3d::ReplayDockLayout::compute(l_fog.replay_dock, mask, false, true);
                ASSERT_GT(dl_off.activity_area.h, dl.activity_area.h);
                ASSERT_GT(dl.vision_label.w, 0);
                ASSERT_GT(dl.btn_vision_all.w, 0);
                ASSERT_FALSE(rects_overlap(dl.vision_label, dl.btn_vision_all));
                ASSERT_FALSE(rects_overlap(dl.badge, dl.vision_label));
                ASSERT_FALSE(rects_overlap(dl.btn_vision_all, dl.activity_area));
                ASSERT_FALSE(rects_overlap(dl.btn_vision_all, dl.scrubber_hit));
                ASSERT_FALSE(rects_overlap(dl.activity_area, dl.btn_play));
                for (uint8_t s = 0; s < 4u; ++s) {
                    if (((mask >> s) & 1u) != 0u) {
                        ASSERT_GT(dl.btn_vision_players[s].w, 0);
                        ASSERT_EQ(dl.btn_vision_players[s].x, dl.btn_players[s].x);
                        ASSERT_EQ(dl.btn_vision_players[s].w, dl.btn_players[s].w);
                        ASSERT_FALSE(rects_overlap(dl.btn_vision_all, dl.btn_vision_players[s]));
                        ASSERT_FALSE(rects_overlap(dl.btn_vision_players[s], dl.btn_players[s]));
                        ASSERT_FALSE(rects_overlap(dl.btn_vision_players[s], dl.activity_area));
                        ASSERT_FALSE(rects_overlap(dl.btn_vision_players[s], dl.scrubber_hit));
                    } else {
                        ASSERT_EQ(dl.btn_vision_players[s].w, 0);
                    }
                }
            }
        }

        // Sweep dock widths 420px..960px directly to guarantee zero overlap across all dock widths
        for (const int32_t dw : {420, 460, 500, 540, 620, 760, 960}) {
            const LayoutRect bounds{20, 400, dw, 116};
            const hud_3d::ReplayDockLayout dl_off = hud_3d::ReplayDockLayout::compute(bounds, 0x0Fu, true, false);
            const hud_3d::ReplayDockLayout dl_on = hud_3d::ReplayDockLayout::compute(bounds, 0x0Fu, true, true);
            ASSERT_GT(dl_off.activity_area.h, dl_on.activity_area.h);
            ASSERT_FALSE(rects_overlap(dl_on.badge, dl_on.btn_free));
            ASSERT_FALSE(rects_overlap(dl_on.vision_label, dl_on.btn_vision_all));
            for (uint8_t s = 0; s < 4u; ++s) {
                ASSERT_GT(dl_on.btn_players[s].w, 0);
                ASSERT_GT(dl_on.btn_vision_players[s].w, 0);
                ASSERT_LE(dl_on.btn_players[s].right(), bounds.right() - 6);
                ASSERT_FALSE(rects_overlap(dl_on.btn_players[s], dl_on.btn_vision_players[s]));
                if (s + 1u < 4u) {
                    ASSERT_FALSE(rects_overlap(dl_on.btn_players[s], dl_on.btn_players[s + 1u]));
                    ASSERT_FALSE(rects_overlap(dl_on.btn_vision_players[s], dl_on.btn_vision_players[s + 1u]));
                }
            }
        }

        auto count_text = [](const RecordingRenderer& r, const std::string& needle) {
            int n = 0;
            for (const auto& t : r.texts) {
                if (t == needle) ++n;
            }
            return n;
        };

        // 1. FoW OFF render & click check: zero VISION / All labels, single player-name row, extra graph room
        const ScreenLayout full = ScreenLayout::full_bleed_size(1280, 720);
        const hud_3d::Layout l_off = hud_3d::Layout::compute(
            full, 60, 60, false, false, false, false, true, nullptr, 0x0Fu, 0u, nullptr, false);
        hud_3d::ReplayDock3D dock;
        dock.set_bounds(l_off.replay_dock, 0x0Fu, false, false);

        hud_3d::ReplayDockState st;
        st.visible = true;
        st.roster_mask = 0x0Fu;
        st.team_names = {"Alice", "Bob", "Cara", "Dan"};
        st.vision_seat = kReplayVisionAll;
        st.fog_of_war_enabled = false;
        st.match_has_fog = false;

        RecordingRenderer rec_off;
        dock.render(rec_off, st, 2500u);
        ASSERT_FALSE(rec_off.has_text("VISION"));
        ASSERT_FALSE(rec_off.has_text("All"));
        ASSERT_EQ(count_text(rec_off, "Alice"), 1);
        ASSERT_EQ(count_text(rec_off, "Bob"), 1);
        ASSERT_EQ(count_text(rec_off, "Cara"), 1);
        ASSERT_EQ(count_text(rec_off, "Dan"), 1);

        // 2. FoW ON interactive click toggling + single player-name row (NEVER duplicated across two rows!)
        const hud_3d::Layout l_on = hud_3d::Layout::compute(
            full, 60, 60, false, false, false, false, true, nullptr, 0x0Fu, 0u, nullptr, true);
        dock.set_bounds(l_on.replay_dock, 0x0Fu, false, true);
        st.fog_of_war_enabled = true;
        st.match_has_fog = true;

        auto click_rect = [&](const LayoutRect& r, hud_3d::ReplayDockCommand& cmd) {
            cmd = hud_3d::ReplayDockCommand{};
            const int32_t cx = r.x + r.w / 2;
            const int32_t cy = r.y + r.h / 2;
            ASSERT_TRUE(dock.handle_mouse_down(cx, cy, SDL_BUTTON_LEFT, st, cmd));
            ASSERT_TRUE(dock.handle_mouse_up(cx, cy, SDL_BUTTON_LEFT, st, cmd));
        };

        hud_3d::ReplayDockCommand cmd{};
        click_rect(dock.layout().btn_vision_players[1], cmd);
        ASSERT_EQ(cmd.kind, hud_3d::ReplayDockCommandKind::SetVisionSeat);
        ASSERT_EQ(cmd.value, 1);

        st.vision_seat = 1;
        click_rect(dock.layout().btn_vision_players[1], cmd);
        ASSERT_EQ(cmd.kind, hud_3d::ReplayDockCommandKind::SetVisionSeat);
        ASSERT_EQ(cmd.value, kReplayVisionAll);

        st.vision_seat = 2;
        click_rect(dock.layout().btn_vision_all, cmd);
        ASSERT_EQ(cmd.kind, hud_3d::ReplayDockCommandKind::SetVisionSeat);
        ASSERT_EQ(cmd.value, kReplayVisionAll);

        // Render check: draws VISION label, All pill, custom team colors, and each player name EXACTLY ONCE
        CustomTeamColors custom{};
        ASSERT_TRUE(team_colors::parse_spec("9b59b6,f59e0b,06b6d4,ec4899", custom));
        dock.set_custom_team_colors(custom);
        st.vision_seat = 2;
        RecordingRenderer rec;
        dock.render(rec, st, 2500u);
        ASSERT_TRUE(rec.has_text("VISION"));
        ASSERT_TRUE(rec.has_text("All"));
        ASSERT_EQ(count_text(rec, "Alice"), 1);
        ASSERT_EQ(count_text(rec, "Bob"), 1);
        ASSERT_EQ(count_text(rec, "Cara"), 1);
        ASSERT_EQ(count_text(rec, "Dan"), 1);
        bool saw_cyan = false;
        for (const auto& c : rec.filled_colors) {
            if (c.r == 0x06u && c.g == 0xB6u && c.b == 0xD4u) { saw_cyan = true; break; }
        }
        ASSERT_TRUE(saw_cyan);

        // 3. Hud3D::sync_world wires WorldState::fog_of_war_enabled cleanly into ReplayDockState & layout
        hud_3d::Hud3D hud3d;
        hud_3d::ReplayDockState sync_ds{};
        sync_ds.visible = true;
        sync_ds.roster_mask = 0x0Fu;
        sync_ds.team_names = {"Alice", "Bob", "Cara", "Dan"};
        hud3d.set_replay_dock_state(sync_ds);

        ants::sim::WorldState world_sync{};
        world_sync.width = 60;
        world_sync.height = 60;
        world_sync.fog_of_war_enabled = false;
        hud3d.sync_world(full, world_sync, 0u, 0u, {}, -1, false, false, 60, 60, 0x0Fu, true);
        ASSERT_FALSE(hud3d.replay_dock_state().show_vision_controls());
        ASSERT_EQ(hud3d.layout().replay_dock.h, 100);
        ASSERT_EQ(hud3d.replay_dock().layout().btn_vision_all.w, 0);
        ASSERT_EQ(hud3d.replay_dock().layout().btn_vision_players[0].w, 0);
        {
            hud_3d::ReplayDockCommand nofog_cmd{};
            const LayoutRect& pr0 = hud3d.replay_dock().layout().btn_players[0];
            ASSERT_GT(pr0.w, 0);
            hud3d.handle_replay_mouse_down(pr0.x + pr0.w / 2, pr0.y + pr0.h + 8, SDL_BUTTON_LEFT, nofog_cmd);
            hud3d.handle_replay_mouse_up(pr0.x + pr0.w / 2, pr0.y + pr0.h + 8, SDL_BUTTON_LEFT, nofog_cmd);
            ASSERT_TRUE(nofog_cmd.kind != hud_3d::ReplayDockCommandKind::SetVisionSeat);
        }

        world_sync.fog_of_war_enabled = true;
        hud3d.sync_world(full, world_sync, 0u, 0u, {}, -1, false, false, 60, 60, 0x0Fu, true);
        ASSERT_TRUE(hud3d.replay_dock_state().fog_of_war_enabled);
        ASSERT_TRUE(hud3d.replay_dock_state().show_vision_controls());
        ASSERT_EQ(hud3d.layout().replay_dock.h, 116);
        ASSERT_GT(hud3d.replay_dock().layout().btn_vision_all.w, 0);
        ASSERT_GT(hud3d.replay_dock().layout().btn_vision_players[0].w, 0);
    } TEST_END();

    // 5. Real live OpenGL 3.3 Core full-bleed 3D HUD render & screenshot captures
    if (!require_gl && is_dummy_driver_env()) {
        std::cout << "  [SKIP] live OpenGL 3D HUD render test skipped under SDL_VIDEO_DRIVER=dummy\n";
        std::cout << "test_hud_3d: " << g_test_count << " tests, " << g_assert_count
                  << " assertions, " << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

    const std::string models_dir = ants::app::render3d::discover_models_3d_dir({}, {});
    if (models_dir.empty()) {
        if (require_gl) {
            std::cerr << "FAIL: --require-gl set but assets/models_3d/ was not found\n";
            return 1;
        }
        std::cout << "  [SKIP] assets/models_3d/ not present; skipping live OpenGL 3D HUD test\n";
        std::cout << "test_hud_3d: " << g_test_count << " tests, " << g_assert_count
                  << " assertions, " << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

    TEST_CASE("Live OpenGL 3.3 Core renders full-bleed floating 3D HUD on TREASURE and ISLANDS with 0 GL errors") {
        ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

        ants::app::Gl2dBackend::configure_gl_attributes();
        SDL_Window* win = SDL_CreateWindow("ants_hud3d_test",
                                           960, 540,
                                           SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
        ASSERT_TRUE(win != nullptr);
        if (win == nullptr) {
            SDL_Quit();
            return;
        }

        ants::app::Renderer renderer;
        ASSERT_TRUE(renderer.init(win, archive, ants::app::BackendKind::Gl2d));
        SDL_GL_SetSwapInterval(0);
        renderer.set_canvas_size(960, 540);
        const ants::app::ScreenLayout full = ants::app::ScreenLayout::full_bleed_size(960, 540);
        renderer.set_layout(full);
        renderer.set_level(treasure);

        std::string err_3d;
        ASSERT_TRUE(renderer.enable_view_3d(models_dir, &err_3d));
        ASSERT_TRUE(renderer.is_view_3d_active());

        ants::sim::SimulationEngine sim;
        sim.init(treasure, 42u);
        for (int t = 0; t < 24; ++t) sim.tick();
        auto snap = sim.get_world_state();
        if (!snap.ants.empty()) {
            renderer.camera().center_on(snap.ants[0].px, snap.ants[0].py, treasure.width, treasure.height);
        }

        ants::app::HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_text_metrics(&renderer);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.set_map_name("TREASURE.LVL");
        hud.init(0);
        hud.set_sim_query(&sim);
        hud.add_chat_entry("Blue", "Watch the center hill!", false, 1);

        while (ants::gl::get_error() != ants::gl::kNoError) {}

        // Capture 1: Full-bleed floating 3D HUD on TREASURE (nothing selected -> bottom-center card hidden!)
        renderer.pin_animation_clock(400u);
        renderer.begin_frame();
        renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        hud.render(renderer, archive, snap, renderer.camera());
        if (!dump_dir.empty()) {
            renderer.request_screenshot(dump_dir + "/hud_3d_treasure.png");
        }
        // Read back reclaimed right-hand 29% region (x in [780..930], y in [80..360]) to prove full-bleed 3D fill
        int32_t out_w = 0, out_h = 0;
        renderer.get_output_size(out_w, out_h);
        std::vector<uint8_t> rgba(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u, 0u);
        ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, rgba.data(), out_w * 4));
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        std::set<uint32_t> right_zone_colors;
        size_t right_non_black = 0u;
        for (int32_t y = (out_h * 18) / 100; y < (out_h * 66) / 100; y += 2) {
            for (int32_t x = (out_w * 80) / 100; x < (out_w * 96) / 100; x += 2) {
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(out_w) + static_cast<size_t>(x)) * 4u;
                const uint8_t r = rgba[idx + 0], g = rgba[idx + 1], b = rgba[idx + 2];
                if (r > 10u || g > 10u || b > 10u) ++right_non_black;
                right_zone_colors.insert((static_cast<uint32_t>(r >> 3) << 10) |
                                         (static_cast<uint32_t>(g >> 3) << 5) |
                                         static_cast<uint32_t>(b >> 3));
            }
        }
        ASSERT_GT(right_non_black, 500u);
        ASSERT_GT(right_zone_colors.size(), 24u);

        // Capture 2: Floating 3D HUD with selected ant card (+ ally badge on scoreboard)
        uint32_t sel_id = 0;
        for (auto& a : snap.ants) {
            if (a.player_id == 0) {
                sel_id = a.id;
                a.is_holding = true;
                break;
            }
        }
        snap.player_alliances[0] = 2;
        snap.player_alliances[2] = 0;
        snap.player_scores[0] = 240;
        snap.player_scores[1] = 185;
        snap.player_scores[2] = 240;
        snap.player_scores[3] = 120;
        hud.set_on_team(true);
        hud.select_ant(sel_id);
        hud.update(snap, 1);

        renderer.pin_animation_clock(650u);
        renderer.begin_frame();
        renderer.render_world(snap, sim.grid(), static_cast<int32_t>(sel_id), {sel_id}, false, false, -1, -1, -1, 0.0f);
        hud.render(renderer, archive, snap, renderer.camera());
        if (!dump_dir.empty()) {
            renderer.request_screenshot(dump_dir + "/hud_3d_treasure_selected.png");
        }
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        // Capture 2b: Live OpenGL 3.3 Core verification of all 5 3D power-up HUD class badges (1..5)
        // + simultaneous dual-badge rendering (Power-Up Class Badge cleanly shifted left of Carry Badge)
        {
            const std::array<ants::sim::AntType, 5> kSpecialistTypes = {{
                ants::sim::AntType::Bomber,
                ants::sim::AntType::Fire,
                ants::sim::AntType::Thief,
                ants::sim::AntType::Combat,
                ants::sim::AntType::Swimmer,
            }};
            for (size_t pi = 0; pi < kSpecialistTypes.size(); ++pi) {
                for (auto& a : snap.ants) {
                    if (a.id == sel_id) {
                        a.type = kSpecialistTypes[pi];
                        a.is_holding = (pi == 1u);  // Fire ant carrying food -> dual top-right badges!
                        break;
                    }
                }
                hud.update(snap, 1);
                renderer.pin_animation_clock(650u + static_cast<uint32_t>(pi) * 200u);
                renderer.begin_frame();
                renderer.render_world(snap, sim.grid(), static_cast<int32_t>(sel_id), {sel_id}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/hud_3d_powerup_badge_" + std::to_string(pi + 1u) + ".png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            }
        }

        // Capture 3: Full-bleed floating 3D HUD on ISLANDS.LVL (with water & bridges)
        ants::assets::LevelData islands;
        ASSERT_TRUE(islands.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/ISLANDS.LVL"));
        ants::sim::SimulationEngine sim_isl;
        sim_isl.init(islands, 77u);
        for (int t = 0; t < 20; ++t) sim_isl.tick();
        const auto& snap_isl = sim_isl.get_world_state();

        renderer.set_level(islands);
        renderer.camera().center_on(static_cast<int32_t>(islands.width * 16),
                                    static_cast<int32_t>(islands.height * 16),
                                    islands.width, islands.height);
        hud.set_map_name("ISLANDS.LVL");
        hud.init(0);
        hud.set_sim_query(&sim_isl);
        hud.update(snap_isl, 1);

        renderer.pin_animation_clock(900u);
        renderer.begin_frame();
        renderer.render_world(snap_isl, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        hud.render(renderer, archive, snap_isl, renderer.camera());
        if (!dump_dir.empty()) {
            renderer.request_screenshot(dump_dir + "/hud_3d_islands.png");
        }
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        // Capture 4: Auto-hidden 3D chat (compact "Chat [Enter]" corner chip) + redesigned modern tactical minimap
        g_fake_clock_ms = 12000u;
        hud.update(snap_isl, 1);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());
        renderer.pin_animation_clock(1200u);
        renderer.begin_frame();
        renderer.render_world(snap_isl, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        hud.render(renderer, archive, snap_isl, renderer.camera());
        if (!dump_dir.empty()) {
            renderer.request_screenshot(dump_dir + "/hud_3d_islands_hidden_chat.png");
        }
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        g_fake_clock_ms = 1000u;

        // Capture 5: Grouped Dual-Color Allied Score Pills (2v2, 2v1v1, 4p FFA, and 2v2 Custom HSV colors)
        {
            auto snap_scores = snap_isl;
            snap_scores.match_time_remaining_ms = 642000u;  // 10:42

            // 5a. 2v2: Green+Red (425) vs Blue+Black (310)
            snap_scores.player_alliances = {1u, 0u, 3u, 2u};
            snap_scores.player_scores = {425, 425, 310, 310};
            snap_scores.dropped_mask = 0u;
            hud.set_custom_team_colors(ants::app::CustomTeamColors{});
            hud.set_on_team(true);
            hud.update(snap_scores, 1);
            ASSERT_EQ(hud.hud_3d().layout().score_group_count, 2u);
            renderer.pin_animation_clock(1300u);
            renderer.begin_frame();
            renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap_scores, renderer.camera());
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/hud_3d_allied_2v2.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

            // 5b. 2v1v1: Green+Red (425) vs Blue (185) vs Black (120)
            snap_scores.player_alliances = {1u, 0u, 4u, 4u};
            snap_scores.player_scores = {425, 425, 185, 120};
            hud.set_on_team(true);
            hud.update(snap_scores, 1);
            ASSERT_EQ(hud.hud_3d().layout().score_group_count, 3u);
            renderer.pin_animation_clock(1400u);
            renderer.begin_frame();
            renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap_scores, renderer.camera());
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/hud_3d_allied_2v1v1.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

            // 5c. 4p FFA: Green (240) vs Red (185) vs Blue (160) vs Black (120)
            snap_scores.player_alliances = {4u, 4u, 4u, 4u};
            snap_scores.player_scores = {240, 185, 160, 120};
            hud.set_on_team(false);
            hud.update(snap_scores, 1);
            ASSERT_EQ(hud.hud_3d().layout().score_group_count, 4u);
            renderer.pin_animation_clock(1500u);
            renderer.begin_frame();
            renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap_scores, renderer.camera());
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/hud_3d_allied_4p_ffa.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

            // 5d. 2v2 Custom HSV colors (Purple+Gold 12450 vs Cyan+Pink 9870)
            ants::app::CustomTeamColors custom_2v2{};
            ASSERT_TRUE(ants::app::team_colors::parse_spec("9b59b6,f5d90b,06b6d4,ec4899", custom_2v2));
            hud.set_custom_team_colors(custom_2v2);
            snap_scores.player_alliances = {1u, 0u, 3u, 2u};
            snap_scores.player_scores = {12450, 12450, 9870, 9870};
            hud.set_on_team(true);
            hud.update(snap_scores, 1);
            ASSERT_EQ(hud.hud_3d().layout().score_group_count, 2u);
            renderer.pin_animation_clock(1600u);
            renderer.begin_frame();
            renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap_scores, renderer.camera());
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/hud_3d_allied_2v2_custom.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            hud.set_custom_team_colors(ants::app::CustomTeamColors{});

            // 5e. Individual Scores Hover Popover: live GL pixel-diff verification + visual captures
            {
                auto read_popover_region = [&](std::vector<uint8_t>& out_buf) {
                    int32_t rw = 0, rh = 0;
                    renderer.get_output_size(rw, rh);
                    out_buf.assign(static_cast<size_t>(rw) * static_cast<size_t>(rh) * 4u, 0u);
                    ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_buf.data(), rw * 4));
                };

                // 5e-1. 2v2 allied: unhovered baseline vs hovering Green+Red pill 0 (Dave 240 + Sarah 185 = 425, Alex 190 + Bot 120 = 310)
                snap_scores.player_alliances = {1u, 0u, 3u, 2u};
                snap_scores.player_scores = {425, 425, 310, 310};
                snap_scores.player_individual_scores = {240, 185, 190, 120};
                snap_scores.has_individual_scores = true;
                snap_scores.dropped_mask = 0u;
                hud.set_team_names({"Dave", "Sarah", "Alex", "Bot"});
                hud.set_custom_team_colors(ants::app::CustomTeamColors{});
                hud.set_on_team(true);
                hud.clear_hover();
                hud.update(snap_scores, 1);

                std::vector<uint8_t> unhovered_rgba;
                renderer.pin_animation_clock(1700u);
                renderer.begin_frame();
                renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap_scores, renderer.camera());
                read_popover_region(unhovered_rgba);
                renderer.end_frame();

                const auto& l_2v2 = hud.hud_3d().layout();
                ASSERT_EQ(l_2v2.score_group_count, 2u);
                ASSERT_TRUE(hud.handle_mouse_motion(l_2v2.score_pills[0].x + l_2v2.score_pills[0].w / 2,
                                                    l_2v2.score_pills[0].y + l_2v2.score_pills[0].h / 2,
                                                    sim_isl, renderer.camera()));
                ASSERT_TRUE(hud.hud_3d().is_scores_hovered());
                ASSERT_EQ(hud.hud_3d().hovered_score_group(), int8_t{0});

                std::vector<uint8_t> hovered_rgba;
                renderer.pin_animation_clock(1700u);
                renderer.begin_frame();
                renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap_scores, renderer.camera());
                read_popover_region(hovered_rgba);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/hover_2v2_allied.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                // Verify substantial distinct pixels directly below top_bar when hovered vs unhovered!
                int32_t rw = 0, rh = 0;
                renderer.get_output_size(rw, rh);
                const float sx = static_cast<float>(rw) / 960.0f;
                const float sy = static_cast<float>(rh) / 540.0f;
                const int32_t px0 = std::clamp(static_cast<int32_t>(static_cast<float>(l_2v2.top_bar.right() - 216) * sx), 0, rw - 1);
                const int32_t px1 = std::clamp(static_cast<int32_t>(static_cast<float>(l_2v2.top_bar.right()) * sx), 0, rw);
                const int32_t py0 = std::clamp(static_cast<int32_t>(static_cast<float>(l_2v2.top_bar.bottom() + 6) * sy), 0, rh - 1);
                const int32_t py1 = std::clamp(static_cast<int32_t>(static_cast<float>(l_2v2.top_bar.bottom() + 150) * sy), 0, rh);
                size_t popover_diff_px = 0u;
                for (int32_t y = py0; y < py1; ++y) {
                    for (int32_t x = px0; x < px1; ++x) {
                        const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
                        const int dr = std::abs(static_cast<int>(hovered_rgba[idx + 0]) - static_cast<int>(unhovered_rgba[idx + 0]));
                        const int dg = std::abs(static_cast<int>(hovered_rgba[idx + 1]) - static_cast<int>(unhovered_rgba[idx + 1]));
                        const int db = std::abs(static_cast<int>(hovered_rgba[idx + 2]) - static_cast<int>(unhovered_rgba[idx + 2]));
                        if (dr + dg + db > 24) ++popover_diff_px;
                    }
                }
                ASSERT_GT(popover_diff_px, 2000u);

                // 5e-2. 2v1v1: Green+Red (425: Dave 240 + Sarah 185) vs Blue (Alex 190) vs Black (Bot 120), hovering pill 0
                snap_scores.player_alliances = {1u, 0u, 4u, 4u};
                snap_scores.player_scores = {425, 425, 190, 120};
                snap_scores.player_individual_scores = {240, 185, 190, 120};
                hud.set_on_team(true);
                hud.update(snap_scores, 1);
                const auto& l_211 = hud.hud_3d().layout();
                ASSERT_TRUE(hud.handle_mouse_motion(l_211.score_pills[0].x + l_211.score_pills[0].w / 2,
                                                    l_211.score_pills[0].y + l_211.score_pills[0].h / 2,
                                                    sim_isl, renderer.camera()));
                renderer.pin_animation_clock(1750u);
                renderer.begin_frame();
                renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap_scores, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/hover_2v1v1.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                // 5e-3. 4p FFA with custom player names (Dave 240, Sarah 185, Alex 160, Bot 120), hovering pill 1 (Sarah)
                snap_scores.player_alliances = {4u, 4u, 4u, 4u};
                snap_scores.player_scores = {240, 185, 160, 120};
                snap_scores.player_individual_scores = {240, 185, 160, 120};
                hud.set_on_team(false);
                hud.update(snap_scores, 1);
                const auto& l_ffa = hud.hud_3d().layout();
                ASSERT_TRUE(hud.handle_mouse_motion(l_ffa.score_pills[1].x + l_ffa.score_pills[1].w / 2,
                                                    l_ffa.score_pills[1].y + l_ffa.score_pills[1].h / 2,
                                                    sim_isl, renderer.camera()));
                renderer.pin_animation_clock(1800u);
                renderer.begin_frame();
                renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap_scores, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/hover_4p_ffa.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                // 5e-4. 2v2 Custom HSV colors + long player names with clan tags!
                hud.set_custom_team_colors(custom_2v2);
                hud.set_team_names({"[CLAN] MaximilianTheGreat", "[PRO] CommanderSarah", "[APEX] TacticalAlex99", "[BOT] HyperionHardAI"});
                snap_scores.player_alliances = {1u, 0u, 3u, 2u};
                snap_scores.player_scores = {12450, 12450, 9870, 9870};
                snap_scores.player_individual_scores = {7120, 5330, 5420, 4450};
                hud.set_on_team(true);
                hud.update(snap_scores, 1);
                const auto& l_cust = hud.hud_3d().layout();
                ASSERT_TRUE(hud.handle_mouse_motion(l_cust.score_pills[0].x + l_cust.score_pills[0].w / 2,
                                                    l_cust.score_pills[0].y + l_cust.score_pills[0].h / 2,
                                                    sim_isl, renderer.camera()));
                renderer.pin_animation_clock(1850u);
                renderer.begin_frame();
                renderer.render_world(snap_scores, sim_isl.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap_scores, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/hover_2v2_custom_hsv.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                hud.clear_hover();
                hud.set_custom_team_colors(ants::app::CustomTeamColors{});
                hud.set_team_names({});
            }
        }

        renderer.shutdown();
        SDL_DestroyWindow(win);
        SDL_Quit();
    } TEST_END();

    // 7. LoL-style 5-way teammate tactical pings: wire encode/decode, radial slice selection, callouts, anti-spam rate limiter
    TEST_CASE("Tactical pings: encode/decode, 5-way wheel selection, callouts, and LoL anti-spam rate limiter") {
        using namespace ants::app;

        // Encode & decode round-trip for all 5 kinds
        const std::array<std::pair<PingKind, const char*>, 5> cases = {{
            {PingKind::Danger,     "~PING:D:42:18"},
            {PingKind::Missing,    "~PING:M:0:63"},
            {PingKind::Assistance, "~PING:H:19:7"},
            {PingKind::Attack,     "~PING:A:127:99"},
            {PingKind::OnMyWay,    "~PING:O:64:32"},
        }};
        for (const auto& [expected_kind, expected_wire] : cases) {
            PingKind decoded_kind = PingKind::Danger;
            int32_t tx = -1;
            int32_t ty = -1;
            ASSERT_TRUE(is_ping_wire_message(expected_wire));
            ASSERT_TRUE(decode_ping(expected_wire, &decoded_kind, &tx, &ty));
            ASSERT_EQ(static_cast<int>(decoded_kind), static_cast<int>(expected_kind));
            ASSERT_EQ(encode_ping(decoded_kind, tx, ty), std::string(expected_wire));
            ASSERT_TRUE(ping_label(expected_kind)[0] != '\0');
            ASSERT_TRUE(ping_glyph(expected_kind)[0] != '\0');
            ASSERT_FALSE(ping_callout(expected_kind, "Alice").empty());
            ASSERT_FALSE(ping_callout(expected_kind, "").empty());
            ASSERT_GT(ping_sound_id(expected_kind), 0u);
        }

        // Distinct OnMyWay color, label, glyph, and callout
        const auto omw_col = ping_color(PingKind::OnMyWay);
        ASSERT_EQ(omw_col.r, 56u);
        ASSERT_EQ(omw_col.g, 189u);
        ASSERT_EQ(omw_col.b, 248u);
        ASSERT_EQ(std::string(ping_label(PingKind::OnMyWay)), std::string("ON MY WAY"));
        ASSERT_EQ(std::string(ping_glyph(PingKind::OnMyWay)), std::string(">>"));
        ASSERT_EQ(ping_callout(PingKind::OnMyWay, "Alice"), std::string("Alice is ON MY WAY!"));
        ASSERT_EQ(ping_callout(PingKind::OnMyWay, ""), std::string("ON MY WAY!"));

        // HUD::add_tactical_ping posts the team callout to the status line
        {
            HUD hud;
            hud.add_tactical_ping(PingKind::OnMyWay, 1u, "BlueAlly", 320.0f, 192.0f);
            ASSERT_EQ(hud.tactical_pings().size(), 1u);
            ASSERT_EQ(static_cast<int>(hud.tactical_pings().back().kind), static_cast<int>(PingKind::OnMyWay));
            ASSERT_EQ(hud.status_line().text(), std::string("BlueAlly is ON MY WAY!"));
        }

        // Reject normal chat and malformed ping payloads
        ASSERT_FALSE(is_ping_wire_message("hello teammate"));
        ASSERT_FALSE(is_ping_wire_message("~PIN:D:1:2"));
        PingKind bad_kind = PingKind::Danger;
        int32_t bx = 0, by = 0;
        ASSERT_FALSE(decode_ping("hello teammate", &bad_kind, &bx, &by));
        ASSERT_FALSE(decode_ping("~PING:X:10:20", &bad_kind, &bx, &by));
        ASSERT_FALSE(decode_ping("~PING:D:10", &bad_kind, &bx, &by));
        ASSERT_FALSE(decode_ping("~PING:D:10:20:extra", &bad_kind, &bx, &by));
        ASSERT_FALSE(decode_ping("~PING:D::20", &bad_kind, &bx, &by));
        ASSERT_FALSE(decode_ping("~PING:D:abc:20", &bad_kind, &bx, &by));

        // 5-way radial wheel selection + deadzone (< 24 px)
        bool dragged = true;
        ASSERT_EQ(static_cast<int>(select_ping_slice(0, 0, &dragged)), static_cast<int>(PingKind::Danger));
        ASSERT_FALSE(dragged);
        ASSERT_EQ(static_cast<int>(select_ping_slice(10, -15, &dragged)), static_cast<int>(PingKind::Danger));
        ASSERT_FALSE(dragged);

        ASSERT_EQ(static_cast<int>(select_ping_slice(0, -40, &dragged)), static_cast<int>(PingKind::Danger));
        ASSERT_TRUE(dragged);
        ASSERT_EQ(static_cast<int>(select_ping_slice(-40, 5, &dragged)), static_cast<int>(PingKind::Missing));
        ASSERT_TRUE(dragged);
        ASSERT_EQ(static_cast<int>(select_ping_slice(-40, -14, &dragged)), static_cast<int>(PingKind::Missing));
        ASSERT_TRUE(dragged);
        ASSERT_EQ(static_cast<int>(select_ping_slice(45, -8, &dragged)), static_cast<int>(PingKind::Assistance));
        ASSERT_TRUE(dragged);
        ASSERT_EQ(static_cast<int>(select_ping_slice(35, 45, &dragged)), static_cast<int>(PingKind::OnMyWay));
        ASSERT_TRUE(dragged);
        ASSERT_EQ(static_cast<int>(select_ping_slice(0, 48, &dragged)), static_cast<int>(PingKind::Attack));
        ASSERT_TRUE(dragged);
        ASSERT_EQ(static_cast<int>(select_ping_slice(-35, 45, &dragged)), static_cast<int>(PingKind::Attack));
        ASSERT_TRUE(dragged);

        // LoL anti-spam rate limiter: 6-ping burst -> 7th triggers 5000 ms lockout -> refills cleanly after cooldown
        PingRateLimiter limiter;
        uint64_t lockout_ms = 999u;
        for (int i = 0; i < 6; ++i) {
            ASSERT_TRUE(limiter.try_consume(1000u + static_cast<uint64_t>(i) * 50u, &lockout_ms));
            ASSERT_EQ(lockout_ms, 0u);
        }
        // 7th ping at t=1400ms is blocked and starts 5000ms lockout (until t=6400ms)
        ASSERT_FALSE(limiter.try_consume(1400u, &lockout_ms));
        ASSERT_EQ(lockout_ms, 5000u);
        // Still blocked mid-lockout at t=4000ms (2400ms remaining)
        ASSERT_FALSE(limiter.try_consume(4000u, &lockout_ms));
        ASSERT_EQ(lockout_ms, 2400u);
        // After cooldown expires at t=6400ms (5400ms elapsed since t=1000ms -> 1 token refilled), allowed again!
        ASSERT_TRUE(limiter.try_consume(6400u, &lockout_ms));
        ASSERT_EQ(lockout_ms, 0u);
        // Immediate follow-up hits 0 tokens -> lockout again
        ASSERT_FALSE(limiter.try_consume(6450u, &lockout_ms));
        ASSERT_EQ(lockout_ms, 5000u);
        // Long idle (+30s) refills back to full 6-ping burst
        for (int i = 0; i < 6; ++i) {
            ASSERT_TRUE(limiter.try_consume(40000u + static_cast<uint64_t>(i) * 10u, &lockout_ms));
        }
        ASSERT_FALSE(limiter.try_consume(40100u, &lockout_ms));
    } TEST_END();

    // 9. Custom Colony Colors: --team-colors CLI parsing, UnitsRenderer3D UBO palette derivation, HUD3D/ReplayDock3D/Minimap propagation
    TEST_CASE("Custom colony colors: --team-colors CLI parsing, UnitsRenderer3D UBO derivation, and HUD3D/ReplayDock3D/Minimap propagation") {
        using namespace ants::app;

        // 9a. Valid full 4-color spec via CLI
        {
            char a0[] = "ants";
            char a1[] = "--team-colors";
            char a2[] = "9b59b6,f59e0b,06b6d4,ec4899";
            char* av[] = {a0, a1, a2};
            const ApplicationConfig cfg = Application::parse_arguments(3, av);
            ASSERT_TRUE(cfg.startup_error.empty());
            ASSERT_TRUE(cfg.custom_team_colors[0].has_value());
            ASSERT_EQ(cfg.custom_team_colors[0]->r, 0x9Bu);
            ASSERT_EQ(cfg.custom_team_colors[0]->g, 0x59u);
            ASSERT_EQ(cfg.custom_team_colors[0]->b, 0xB6u);
            ASSERT_EQ(cfg.custom_team_colors[1]->r, 0xF5u);
            ASSERT_EQ(cfg.custom_team_colors[1]->g, 0x9Eu);
            ASSERT_EQ(cfg.custom_team_colors[1]->b, 0x0Bu);
            ASSERT_EQ(cfg.custom_team_colors[2]->r, 0x06u);
            ASSERT_EQ(cfg.custom_team_colors[2]->g, 0xB6u);
            ASSERT_EQ(cfg.custom_team_colors[2]->b, 0xD4u);
            ASSERT_EQ(cfg.custom_team_colors[3]->r, 0xECu);
            ASSERT_EQ(cfg.custom_team_colors[3]->g, 0x48u);
            ASSERT_EQ(cfg.custom_team_colors[3]->b, 0x99u);
        }

        // 9b. Partial spec preserving default presets + optional '#' prefix
        {
            char a0[] = "ants";
            char a1[] = "--team-colors";
            char a2[] = ",,#9B59B6,f5b82e";
            char* av[] = {a0, a1, a2};
            const ApplicationConfig cfg = Application::parse_arguments(3, av);
            ASSERT_TRUE(cfg.startup_error.empty());
            ASSERT_FALSE(cfg.custom_team_colors[0].has_value());
            ASSERT_FALSE(cfg.custom_team_colors[1].has_value());
            ASSERT_TRUE(cfg.custom_team_colors[2].has_value());
            ASSERT_EQ(cfg.custom_team_colors[2]->r, 0x9Bu);
            ASSERT_TRUE(cfg.custom_team_colors[3].has_value());
            ASSERT_EQ(cfg.custom_team_colors[3]->r, 0xF5u);
            ASSERT_EQ(cfg.custom_team_colors[3]->g, 0xB8u);
            ASSERT_EQ(cfg.custom_team_colors[3]->b, 0x2Eu);
        }

        // 9c. Malformed specs rejected cleanly
        const std::array<const char*, 5> bad_specs = {{
            "",
            "fff",
            "zzzzzz",
            "##112233",
            "112233,445566,778899,aabbcc,ddeeff"
        }};
        for (const char* bad : bad_specs) {
            std::string why;
            CustomTeamColors parsed{};
            ASSERT_FALSE(team_colors::parse_spec(bad, parsed, &why));
            ASSERT_FALSE(why.empty());
        }
        {
            char a0[] = "ants";
            char a1[] = "--team-colors";
            char a2[] = "nothex";
            char* av[] = {a0, a1, a2};
            const ApplicationConfig cfg = Application::parse_arguments(3, av);
            ASSERT_FALSE(cfg.startup_error.empty());
        }

        // 9d. UnitsRenderer3D linear TeamColorBlock UBO derivation (chitin_team 0..3 & chitin_dark 4..7 at kDarkLuminanceFactor linear luminance)
        const auto default_ubo = render3d::UnitsRenderer3D::compute_team_ubo_data(CustomTeamColors{});
        CustomTeamColors partial{};
        ASSERT_TRUE(team_colors::parse_spec("9b59b6,,06b6d4,", partial));
        const auto custom_ubo = render3d::UnitsRenderer3D::compute_team_ubo_data(partial);
        // Seat 1 & 3 untouched -> exact match to defaults
        for (size_t c = 0u; c < 4u; ++c) {
            ASSERT_NEAR(custom_ubo[1][c], default_ubo[1][c], 1e-6f);
            ASSERT_NEAR(custom_ubo[5][c], default_ubo[5][c], 1e-6f);
            ASSERT_NEAR(custom_ubo[3][c], default_ubo[3][c], 1e-6f);
            ASSERT_NEAR(custom_ubo[7][c], default_ubo[7][c], 1e-6f);
        }
        // Seat 0 (#9b59b6) linear conversion, custom-flag (.w == 1), & kDarkLuminanceFactor dark limb/crevice contrast
        ASSERT_NEAR(custom_ubo[0][0], team_colors::srgb_to_linear(0x9B / 255.0f), 1e-5f);
        ASSERT_NEAR(custom_ubo[0][1], team_colors::srgb_to_linear(0x59 / 255.0f), 1e-5f);
        ASSERT_NEAR(custom_ubo[0][2], team_colors::srgb_to_linear(0xB6 / 255.0f), 1e-5f);
        ASSERT_NEAR(custom_ubo[0][3], 1.0f, 1e-6f);
        ASSERT_NEAR(custom_ubo[1][3], 0.0f, 1e-6f);
        ASSERT_NEAR(custom_ubo[4][0], custom_ubo[0][0] * team_colors::kDarkLuminanceFactor, 1e-5f);
        ASSERT_NEAR(custom_ubo[4][1], custom_ubo[0][1] * team_colors::kDarkLuminanceFactor, 1e-5f);
        ASSERT_NEAR(custom_ubo[4][2], custom_ubo[0][2] * team_colors::kDarkLuminanceFactor, 1e-5f);
        ASSERT_NEAR(custom_ubo[4][3], 1.0f, 1e-6f);
        // Dynamic human color names follow custom overrides instead of stale classic slot names
        ASSERT_EQ(std::string(team_colors::color_name(0, partial)), "Purple");
        ASSERT_EQ(std::string(team_colors::color_name(1, partial)), "Red");
        ASSERT_EQ(std::string(team_colors::color_name(2, partial)), "Cyan");
        ASSERT_EQ(std::string(team_colors::color_name(3, partial)), "Black");

        // 9e. HUD / Hud3D / ReplayDock3D / Minimap color propagation
        CustomTeamColors four{};
        ASSERT_TRUE(team_colors::parse_spec("9b59b6,f59e0b,06b6d4,ec4899", four));
        ants::sim::SimulationEngine sim;
        sim.init(treasure, 77u);
        for (int t = 0; t < 4; ++t) sim.tick();
        const auto& world = sim.get_world_state();
        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);
        hud.set_custom_team_colors(four);
        ASSERT_TRUE(hud.hud_3d().custom_team_colors()[0].has_value());
        ASSERT_TRUE(hud.hud_3d().replay_dock().custom_team_colors()[3].has_value());
        ASSERT_EQ(hud.hud_3d().replay_dock().custom_team_colors()[3]->r, 0xECu);

        hud_3d::ReplayDockState ds;
        ds.visible = true;
        ds.roster_mask = 0x0Fu;
        ds.team_names = {"Purple", "Gold", "Cyan", "Pink"};
        hud.set_replay_dock_state(ds);

        RecordingRenderer rec;
        hud.render(rec, archive, world, cam);
        auto saw_rgb = [&](uint8_t r, uint8_t g, uint8_t b) {
            for (const auto& c : rec.filled_colors) {
                if (c.r == r && c.g == g && c.b == b) return true;
            }
            return false;
        };
        ASSERT_TRUE(saw_rgb(0x9Bu, 0x59u, 0xB6u));  // Purple score dot & dock pill
        ASSERT_TRUE(saw_rgb(0xF5u, 0x9Eu, 0x0Bu));  // Gold score dot & dock pill
        ASSERT_TRUE(saw_rgb(0x06u, 0xB6u, 0xD4u));  // Cyan score dot & dock pill
        ASSERT_TRUE(saw_rgb(0xECu, 0x48u, 0x99u));  // Pink score dot & dock pill

        // Minimap RGBA buffer also contains custom colony pixels (e.g. Purple anthill/ant dots)
        bool minimap_has_purple = false;
        for (size_t i = 0; i + 3u < rec.last_rgba.size(); i += 4u) {
            if (rec.last_rgba[i] == 0x9Bu && rec.last_rgba[i + 1u] == 0x59u && rec.last_rgba[i + 2u] == 0xB6u) {
                minimap_has_purple = true;
                break;
            }
        }
        ASSERT_TRUE(minimap_has_purple);

        // 9f. Bottom status message toast is completely removed in 3D mode (e.g. "Ouch!", "Score going up...")
        hud.post_status("Ouch!");
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_FALSE(rec.has_text_substr("Ouch!"));
        hud.post_status("Score going up...");
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_FALSE(rec.has_text_substr("Score going up..."));
    } TEST_END();

    // 10. Ultra-compact top-right real 3D lunchbox.glb carrying indicator (zero "Carrying Food" text)
    TEST_CASE("Ultra-compact top-right carrying badge uses real 3D lunchbox.glb with zero 'Carrying Food' text") {
        using namespace ants::app;
        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1260, 540}, {1920, 540}
        }};
        for (const auto& [w, h] : sizes) {
            const ScreenLayout full = ScreenLayout::full_bleed_size(w, h);
            const hud_3d::Layout l = hud_3d::Layout::compute(full, 60, 60, true, false, false, false);
            ASSERT_EQ(l.carry_badge_single.w, 36);
            ASSERT_EQ(l.carry_badge_single.h, 34);
            ASSERT_EQ(l.carry_badge_single.right(), l.top_bar.right());
            ASSERT_EQ(l.carry_badge_single.y, l.top_bar.bottom() + 6);
            ASSERT_EQ(l.carry_badge_group.w, 70);
            ASSERT_EQ(l.carry_badge_group.h, 34);
            ASSERT_EQ(l.carry_badge_group.right(), l.top_bar.right());
            ASSERT_EQ(l.carry_badge_group.y, l.top_bar.bottom() + 6);
            ASSERT_FALSE(rects_overlap(l.carry_badge_group, l.top_bar));
            ASSERT_FALSE(rects_overlap(l.carry_badge_group, l.minimap_frame));
            // Purely informational: does not shield battlefield clicks
            ASSERT_FALSE(l.shields_point(l.carry_badge_single.x + 18, l.carry_badge_single.y + 17,
                                         true, false, false, false, false));
        }

        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        hud_3d::Hud3D hud3d;
        hud3d.sync_layout_only(full, 60, 60, 0u, true, false, false, -1);

        ants::sim::WorldState w{};
        w.width = 32u;
        w.height = 32u;
        auto make_ant = [](uint32_t id, uint8_t team, bool holding, uint16_t hp = 10u,
                           ants::sim::UnitState st = ants::sim::UnitState::Idle) {
            ants::sim::AntSnapshot a{};
            a.id = id;
            a.player_id = team;
            a.type = ants::sim::AntType::Worker;
            a.hp = hp;
            a.max_hp = 10u;
            a.state = st;
            a.is_holding = holding;
            return a;
        };
        w.ants.push_back(make_ant(101u, 0u, true));
        w.ants.push_back(make_ant(102u, 0u, true));
        w.ants.push_back(make_ant(103u, 0u, false));
        w.ants.push_back(make_ant(104u, 0u, false));
        w.ants.push_back(make_ant(105u, 0u, true, 0u, ants::sim::UnitState::Dead));
        w.ants.push_back(make_ant(201u, 1u, true));  // enemy carrying ant

        RecordingRenderer rec;
        auto render_sel = [&](const std::vector<uint32_t>& ids, uint32_t single_id, int32_t base_team) {
            rec.clear();
            hud_3d::RenderParams rp{};
            rp.local_team = 0u;
            rp.roster_mask = 0x0Fu;
            rp.selected_ant_id = single_id;
            rp.selected_ant_ids = ids.empty() ? nullptr : &ids;
            rp.selected_base_team_id = base_team;
            rp.now_ms = 2400u;
            hud3d.render(rec, w, rp, {});
        };

        // Unselected -> hidden
        render_sel({}, 0u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 0u);
        ASSERT_FALSE(rec.has_text_substr("Carrying"));
        ASSERT_FALSE(rec.has_text_substr("Food"));

        // Selected non-carrying friendly ants -> hidden
        render_sel({103u, 104u}, 103u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 0u);

        // Single selected carrying ant -> icon-only 36x34 badge, ZERO fraction / ZERO "Carrying Food" text!
        render_sel({101u}, 101u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 1u);
        ASSERT_EQ(rec.lunchbox_wells[0].x, hud3d.layout().carry_icon_single.x);
        ASSERT_EQ(rec.lunchbox_wells[0].y, hud3d.layout().carry_icon_single.y);
        ASSERT_EQ(rec.lunchbox_wells[0].w, hud3d.layout().carry_icon_single.w);
        ASSERT_FALSE(rec.has_text_substr("/"));
        ASSERT_FALSE(rec.has_text_substr("Carrying"));
        ASSERT_FALSE(rec.has_text_substr("Food"));

        // Single selected via selected_ant_id fallback (no vector) -> also works cleanly
        render_sel({}, 101u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 1u);
        ASSERT_EQ(rec.lunchbox_wells[0].w, hud3d.layout().carry_icon_single.w);

        // Multi-select 4 friendly ants with 2 carrying -> 70x34 pill with 3D lunchbox + "2/4" (zero "Carrying Food" text!)
        render_sel({101u, 102u, 103u, 104u}, 101u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 1u);
        ASSERT_EQ(rec.lunchbox_wells[0].x, hud3d.layout().carry_icon_group.x);
        ASSERT_EQ(rec.lunchbox_wells[0].w, hud3d.layout().carry_icon_group.w);
        ASSERT_TRUE(rec.has_text("2/4"));
        ASSERT_FALSE(rec.has_text_substr("Carrying"));
        ASSERT_FALSE(rec.has_text_substr("Food"));

        // Multi-select all carrying -> "2/2"
        render_sel({101u, 102u}, 101u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 1u);
        ASSERT_TRUE(rec.has_text("2/2"));

        // Enemy carrying ant -> hidden
        render_sel({201u}, 201u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 0u);

        // Dead friendly carrying ant -> hidden
        render_sel({105u}, 105u, -1);
        ASSERT_EQ(rec.lunchbox_wells.size(), 0u);

        // Selected anthill -> hidden even if stale ant id is set
        render_sel({101u}, 101u, 0);
        ASSERT_EQ(rec.lunchbox_wells.size(), 0u);
    } TEST_END();

    // 11. Settings -> Interface -> Match chat (All chat | Team only) live filtering for 3D & 2D HUD
    TEST_CASE("Match chat filter toggles All chat vs Team only live, keeps News Flashes visible, preserves history, and ignores hidden All chat for 3D auto-hide wake") {
        using namespace ants::app;
        g_fake_clock_ms = 1000u;

        ants::sim::SimulationEngine sim;
        sim.init(treasure, 77u);
        for (int t = 0; t < 4; ++t) sim.tick();
        const auto& world = sim.get_world_state();
        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(full.view());

        HUD hud;
        hud.set_ticks_function(&fake_clock_ms);
        hud.set_layout(full);
        hud.set_modern_3d_hud(true);
        hud.init(0);
        hud.set_sim_query(&sim);

        ASSERT_EQ(hud.chat_filter(), game_menu::ChatFilter::All);
        hud.add_chat_entry("Red", "All enemy push!", false, 2);
        hud.add_chat_entry("Blue", "Team defend hill", true, 1);

        RecordingRenderer rec;
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(rec.has_text_substr("Game started!"));
        ASSERT_TRUE(rec.has_text_substr("All enemy push!"));
        ASSERT_TRUE(rec.has_text_substr("Team defend hill"));

        // Switch live to Team only -> All chat hides immediately; Team chat & News Flash remain visible; transcript stays intact
        hud.set_chat_filter(game_menu::ChatFilter::TeamOnly);
        ASSERT_EQ(hud.chat_filter(), game_menu::ChatFilter::TeamOnly);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(rec.has_text_substr("Game started!"));
        ASSERT_FALSE(rec.has_text_substr("All enemy push!"));
        ASSERT_TRUE(rec.has_text_substr("Team defend hill"));
        {
            const std::string transcript = hud.chat_transcript("now");
            ASSERT_TRUE(transcript.find("All enemy push!") != std::string::npos);
            ASSERT_TRUE(transcript.find("Team defend hill") != std::string::npos);
            ASSERT_TRUE(transcript.find("Game started!") != std::string::npos);
        }

        // Advance past 8.6s idle -> 3D chat auto-hides
        g_fake_clock_ms = 10000u;
        hud.update(world, 1);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());

        // Hidden All-chat message arrives while auto-hidden in TeamOnly -> MUST NOT wake 3D chat or render!
        g_fake_clock_ms = 11000u;
        hud.add_chat_entry("Black", "Sneaky hidden all chat", false, 0);
        hud.update(world, 1);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());
        ASSERT_FALSE(rec.has_text_substr("Sneaky hidden all chat"));

        // Team-only message arrives while auto-hidden in TeamOnly -> MUST wake 3D chat and render!
        g_fake_clock_ms = 12000u;
        hud.add_chat_entry("Blue", "Ally incoming!", true, 1);
        hud.update(world, 1);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_FALSE(hud.hud_3d().chat_auto_hidden());
        ASSERT_TRUE(rec.has_text_substr("Ally incoming!"));
        ASSERT_FALSE(rec.has_text_substr("Sneaky hidden all chat"));

        // Auto-hide again, then News Flash arrives while TeamOnly -> MUST wake 3D chat and render!
        g_fake_clock_ms = 22000u;
        hud.update(world, 1);
        ASSERT_TRUE(hud.hud_3d().chat_auto_hidden());
        g_fake_clock_ms = 23000u;
        hud.add_news_flash(23000u, "Red anthill raided!");
        hud.update(world, 1);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_FALSE(hud.hud_3d().chat_auto_hidden());
        ASSERT_TRUE(rec.has_text_substr("Red anthill raided!"));
        ASSERT_FALSE(rec.has_text_substr("Sneaky hidden all chat"));

        // Toggle back to All chat -> restores all previously hidden All-chat history immediately!
        hud.set_chat_filter(game_menu::ChatFilter::All);
        rec.clear();
        hud.render(rec, archive, world, cam);
        ASSERT_TRUE(rec.has_text_substr("Sneaky hidden all chat"));
        ASSERT_TRUE(rec.has_text_substr("Ally incoming!"));
        ASSERT_TRUE(rec.has_text_substr("Red anthill raided!"));

        // Read-only HUD with ONLY hidden All-chat entries hides the 3D chat panel completely under TeamOnly
        {
            HUD ro_hud;
            ro_hud.set_ticks_function(&fake_clock_ms);
            ro_hud.set_layout(full);
            ro_hud.set_modern_3d_hud(true);
            ro_hud.init(0, false);  // no startup News Flash
            ro_hud.set_view_only(true);
            ro_hud.add_chat_entry("Red", "Only all chat", false, 2);
            ro_hud.update(world, 1);
            ASSERT_TRUE(ro_hud.hud_3d().chat_visible());
            ro_hud.set_chat_filter(game_menu::ChatFilter::TeamOnly);
            ro_hud.update(world, 1);
            ASSERT_FALSE(ro_hud.hud_3d().chat_visible());
            ro_hud.set_chat_filter(game_menu::ChatFilter::All);
            ro_hud.update(world, 1);
            ASSERT_TRUE(ro_hud.hud_3d().chat_visible());
        }

        // 2D Classic HUD live filtering: TeamOnly hides All chat while keeping Team chat & News Flash; All restores history
        {
            HUD classic_hud;
            classic_hud.set_ticks_function(&fake_clock_ms);
            classic_hud.set_layout(ScreenLayout::classic());
            classic_hud.init(0, true);
            classic_hud.add_chat_entry("Red", "Classic all msg", false, 2);
            classic_hud.add_chat_entry("Blue", "Classic team msg", true, 1);

            RecordingRenderer rec2d;
            classic_hud.render(rec2d, archive, world, cam);
            ASSERT_TRUE(rec2d.has_text_substr("Classic all msg"));
            ASSERT_TRUE(rec2d.has_text_substr("Classic team msg"));
            ASSERT_TRUE(rec2d.has_text_substr("Game started!"));

            classic_hud.set_chat_filter(game_menu::ChatFilter::TeamOnly);
            rec2d.clear();
            classic_hud.render(rec2d, archive, world, cam);
            ASSERT_FALSE(rec2d.has_text_substr("Classic all msg"));
            ASSERT_TRUE(rec2d.has_text_substr("Classic team msg"));
            ASSERT_TRUE(rec2d.has_text_substr("Game started!"));

            classic_hud.set_chat_filter(game_menu::ChatFilter::All);
            rec2d.clear();
            classic_hud.render(rec2d, archive, world, cam);
            ASSERT_TRUE(rec2d.has_text_substr("Classic all msg"));
            ASSERT_TRUE(rec2d.has_text_substr("Classic team msg"));
        }

        g_fake_clock_ms = 1000u;
    } TEST_END();

    // 12. Ultra-compact top-right real 3D Power-Up Class Badge (Issue #214)
    TEST_CASE("Ultra-compact top-right power-up class badge renders real 3D power-up GLBs with zero overlap") {
        using namespace ants::app;
        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1260, 540}, {1920, 540}
        }};
        for (const auto& [w, h] : sizes) {
            const ScreenLayout full = ScreenLayout::full_bleed_size(w, h);
            const hud_3d::Layout l = hud_3d::Layout::compute(full, 60, 60, true, false, false, false);
            ASSERT_EQ(l.powerup_badge_single.w, 36);
            ASSERT_EQ(l.powerup_badge_single.h, 34);
            ASSERT_EQ(l.powerup_badge_single.right(), l.top_bar.right());
            ASSERT_EQ(l.powerup_badge_single.y, l.top_bar.bottom() + 6);
            ASSERT_EQ(l.powerup_badge_group.w, 70);
            ASSERT_EQ(l.powerup_badge_group.h, 34);
            ASSERT_EQ(l.powerup_badge_group.right(), l.top_bar.right());
            ASSERT_EQ(l.powerup_badge_group.y, l.top_bar.bottom() + 6);
            ASSERT_FALSE(rects_overlap(l.powerup_badge_group, l.top_bar));
            ASSERT_FALSE(rects_overlap(l.powerup_badge_group, l.minimap_frame));
            // Purely informational: does not shield battlefield clicks
            ASSERT_FALSE(l.shields_point(l.powerup_badge_single.x + 18, l.powerup_badge_single.y + 17,
                                         true, false, false, false, false));
        }

        const ScreenLayout full = ScreenLayout::full_bleed_size(960, 540);
        hud_3d::Hud3D hud3d;
        hud3d.sync_layout_only(full, 60, 60, 0u, true, false, false, -1);

        ants::sim::WorldState w{};
        w.width = 32u;
        w.height = 32u;
        auto make_ant = [](uint32_t id, uint8_t team, ants::sim::AntType ty, bool holding = false,
                           uint16_t hp = 10u, ants::sim::UnitState st = ants::sim::UnitState::Idle) {
            ants::sim::AntSnapshot a{};
            a.id = id;
            a.player_id = team;
            a.type = ty;
            a.hp = hp;
            a.max_hp = 10u;
            a.state = st;
            a.is_holding = holding;
            return a;
        };
        w.ants.push_back(make_ant(301u, 0u, ants::sim::AntType::Worker, false));
        w.ants.push_back(make_ant(302u, 0u, ants::sim::AntType::Bomber, false));
        w.ants.push_back(make_ant(303u, 0u, ants::sim::AntType::Bomber, false));
        w.ants.push_back(make_ant(304u, 0u, ants::sim::AntType::Fire, false));
        w.ants.push_back(make_ant(305u, 0u, ants::sim::AntType::Thief, true));    // carrying Thief!
        w.ants.push_back(make_ant(306u, 0u, ants::sim::AntType::Combat, false));
        w.ants.push_back(make_ant(307u, 0u, ants::sim::AntType::Combat, false));
        w.ants.push_back(make_ant(308u, 0u, ants::sim::AntType::Swimmer, false));
        w.ants.push_back(make_ant(309u, 0u, ants::sim::AntType::Fire, false, 0u, ants::sim::UnitState::Dead));
        w.ants.push_back(make_ant(401u, 1u, ants::sim::AntType::Combat, false));  // enemy Combat ant

        RecordingRenderer rec;
        auto render_sel = [&](const std::vector<uint32_t>& ids, uint32_t single_id, int32_t base_team) {
            rec.clear();
            hud_3d::RenderParams rp{};
            rp.local_team = 0u;
            rp.roster_mask = 0x0Fu;
            rp.selected_ant_id = single_id;
            rp.selected_ant_ids = ids.empty() ? nullptr : &ids;
            rp.selected_base_team_id = base_team;
            rp.now_ms = 3200u;
            hud3d.render(rec, w, rp, {});
        };

        // Unselected & plain Worker -> hidden
        render_sel({}, 0u, -1);
        ASSERT_EQ(rec.powerup_icons.size(), 0u);
        render_sel({301u}, 301u, -1);
        ASSERT_EQ(rec.powerup_icons.size(), 0u);

        // Single selected specialist of each class -> exact powerup_type 1..5 at icon-only single well
        const std::array<std::pair<uint32_t, uint8_t>, 5> kSingleExpect = {{
            {302u, 1u},  // Bomber -> pu_bomb
            {304u, 2u},  // Fire -> pu_mason
            {305u, 3u},  // Thief (carrying!) -> pu_thief
            {306u, 4u},  // Combat -> pu_comb
            {308u, 5u},  // Swimmer -> pu_swim
        }};
        for (const auto& [aid, exp_type] : kSingleExpect) {
            render_sel({aid}, aid, -1);
            ASSERT_EQ(rec.powerup_icons.size(), 1u);
            ASSERT_EQ(rec.powerup_icons[0].second, exp_type);
            if (aid == 305u) {
                // Thief carrying food -> both badges visible; power-up badge shifted left of carry_badge with 6px gap!
                ASSERT_EQ(rec.lunchbox_wells.size(), 1u);
                const int32_t shift = hud3d.layout().carry_badge_single.w + 6;
                ASSERT_EQ(rec.powerup_icons[0].first.x, hud3d.layout().powerup_icon_single.x - shift);
                ASSERT_FALSE(rects_overlap(rec.powerup_icons[0].first, rec.lunchbox_wells[0]));
            } else {
                ASSERT_EQ(rec.lunchbox_wells.size(), 0u);
                ASSERT_EQ(rec.powerup_icons[0].first.x, hud3d.layout().powerup_icon_single.x);
                ASSERT_EQ(rec.powerup_icons[0].first.y, hud3d.layout().powerup_icon_single.y);
                ASSERT_EQ(rec.powerup_icons[0].first.w, hud3d.layout().powerup_icon_single.w);
            }
            ASSERT_FALSE(rec.has_text_substr("/"));
        }

        // Fallback via selected_ant_id only (no selected_ant_ids vector)
        render_sel({}, 304u, -1);
        ASSERT_EQ(rec.powerup_icons.size(), 1u);
        ASSERT_EQ(rec.powerup_icons[0].second, 2u);

        // Multi-select pure Bomber squad (2/2) -> 70x34 group pill with count "2" (no "/")
        render_sel({302u, 303u}, 302u, -1);
        ASSERT_EQ(rec.powerup_icons.size(), 1u);
        ASSERT_EQ(rec.powerup_icons[0].second, 1u);
        ASSERT_EQ(rec.powerup_icons[0].first.x, hud3d.layout().powerup_icon_group.x);
        ASSERT_TRUE(rec.has_text("2"));
        ASSERT_FALSE(rec.has_text_substr("/"));

        // Mixed groups have no shared class. Carry counts remain independent.
        render_sel({301u, 308u}, 308u, -1);
        ASSERT_TRUE(rec.powerup_icons.empty());
        render_sel({302u, 304u}, 302u, -1);
        ASSERT_TRUE(rec.powerup_icons.empty());
        render_sel({301u, 305u, 306u, 307u}, 306u, -1);
        ASSERT_TRUE(rec.powerup_icons.empty());
        ASSERT_EQ(rec.lunchbox_wells.size(), 1u);
        ASSERT_FALSE(rec.has_text("2/4"));
        ASSERT_TRUE(rec.has_text("1/4"));

        // Enemy, dead, or anthill selected -> hidden
        render_sel({401u}, 401u, -1);
        ASSERT_EQ(rec.powerup_icons.size(), 0u);
        render_sel({309u}, 309u, -1);
        ASSERT_EQ(rec.powerup_icons.size(), 0u);
        render_sel({306u}, 306u, 0);
        ASSERT_EQ(rec.powerup_icons.size(), 0u);
    } TEST_END();

    std::cout << "test_hud_3d: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
