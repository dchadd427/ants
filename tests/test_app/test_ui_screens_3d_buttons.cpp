// Unit & live GL hover capture tests for sculpted 3D Start Menu button plaques, carved icon strip,
// tactile hover nudge (+5 px), press sink (+2 px), dirt-crumb kick bursts, fallback path, and bottom-left hint pill.

#include "ants_app/application.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/map_select_3d.hpp"
#include "ants_app/menu_backdrop_3d.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/start_menu_3d.hpp"
#include "ants_app/ui_transition.hpp"
#include "ants_app/version.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int* g_btn_asserts = nullptr;
int* g_btn_failures = nullptr;
int* g_btn_tests = nullptr;

template <typename Fn>
void run_btn_case(const char* name, Fn&& fn) {
    ++(*g_btn_tests);
    const int before = *g_btn_failures;
    std::cout << "  [RUN ] " << name << " ... " << std::flush;
    fn();
    if (*g_btn_failures == before) {
        std::cout << "PASS\n";
    }
}

}  // namespace

#define ANTS_TEST_ASSERT_COUNT (*g_btn_asserts)
#define ANTS_TEST_FAILURES (*g_btn_failures)
#define ANTS_TEST_RUNNER run_btn_case
#include "test_assert.hpp"

namespace {

bool load_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamsize sz = in.tellg();
    if (sz <= 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), sz));
}

class ButtonRecordingRenderer final : public ants::app::IRenderer {
public:
    struct PngCall {
        std::string path;
        int32_t dx{0}, dy{0}, dw{0}, dh{0};
        int32_t sx{0}, sy{0}, sw{0}, sh{0};
        int32_t alpha{255};
    };
    struct BoxCall {
        int32_t x{0}, y{0}, w{0}, h{0};
        ants::assets::ColorRGBA color{};
    };

    bool allow_png{true};
    int32_t alpha_scale{255};
    std::vector<PngCall> pngs;
    std::vector<BoxCall> fills;
    std::vector<BoxCall> rects;
    std::vector<std::string> texts;

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void set_alpha_scale(int32_t a) override { alpha_scale = a; }
    void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA c) override {
        fills.push_back(BoxCall{x, y, w, h, c});
    }
    void draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA c) override {
        rects.push_back(BoxCall{x, y, w, h, c});
    }
    void draw_text(const std::string& t, int32_t, int32_t, ants::assets::ColorRGBA) override { texts.push_back(t); }
    void draw_text(const std::string& t, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize) override {
        texts.push_back(t);
    }
    void draw_text_squeezed(const std::string& t, int32_t, int32_t, ants::assets::ColorRGBA,
                            ants::app::FontSize, int32_t) override {
        texts.push_back(t);
    }
    void set_hud_team(uint8_t) override {}
    bool query_png_size(const std::string& path, int32_t& out_w, int32_t& out_h) override {
        if (!allow_png) return false;
        if (path.find("ants_logo.png") != std::string::npos) {
            out_w = 955; out_h = 327; return true;
        }
        return false;
    }
    bool draw_png_file(const std::string& path, int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                       int32_t sx, int32_t sy, int32_t sw, int32_t sh) override {
        if (!allow_png) return false;
        pngs.push_back(PngCall{path, dx, dy, dw, dh, sx, sy, sw, sh, alpha_scale});
        return true;
    }

    const PngCall* find_png(const std::string& needle, int32_t sx_match = -1) const {
        for (const auto& p : pngs) {
            if (p.path.find(needle) != std::string::npos && (sx_match < 0 || p.sx == sx_match)) return &p;
        }
        return nullptr;
    }
    bool has_text(const std::string& exact) const {
        for (const auto& t : texts) if (t == exact) return true;
        return false;
    }
    void clear() {
        pngs.clear();
        fills.clear();
        rects.clear();
        texts.clear();
    }
};

}  // namespace

void run_start_menu_button_3d_tests(int& test_count, int& assert_count, int& test_failures) {
    g_btn_tests = &test_count;
    g_btn_asserts = &assert_count;
    g_btn_failures = &test_failures;

    TEST_CASE("Sculpted 3D Start Menu button plaques and 6-slot btn_icons.png decode cleanly with transparent corners") {
        const char* plaques[] = {
            ants::app::ui_3d::kBtnPrimaryIdleAsset,
            ants::app::ui_3d::kBtnPrimaryHoverAsset,
            ants::app::ui_3d::kBtnSecondaryIdleAsset,
            ants::app::ui_3d::kBtnSecondaryHoverAsset,
            ants::app::ui_3d::kBtnRejoinIdleAsset,
        };
        std::vector<ants::app::DecodedImage> decoded;
        for (const char* p : plaques) {
            std::vector<uint8_t> bytes;
            ASSERT_TRUE(load_bytes(p, bytes));
            ants::app::DecodedImage img;
            ASSERT_TRUE(ants::app::decode_png_rgba(bytes.data(), bytes.size(), img));
            ASSERT_GT(img.width, 300);
            ASSERT_GT(img.height, 45);
            const size_t w = static_cast<size_t>(img.width);
            const size_t h = static_cast<size_t>(img.height);
            ASSERT_EQ(img.rgba[3u], uint8_t{0});
            ASSERT_EQ(img.rgba[(w - 1u) * 4u + 3u], uint8_t{0});
            ASSERT_EQ(img.rgba[(h - 1u) * w * 4u + 3u], uint8_t{0});
            ASSERT_EQ(img.rgba[(h * w - 1u) * 4u + 3u], uint8_t{0});
            size_t opaque = 0u;
            for (size_t i = 3u; i < img.rgba.size(); i += 4u) {
                if (img.rgba[i] > 200u) ++opaque;
            }
            ASSERT_GT(opaque, 10000u);
            decoded.push_back(std::move(img));
        }
        // Idle and hover plaques must be genuinely distinct images.
        ASSERT_TRUE(decoded[0].rgba != decoded[1].rgba);
        ASSERT_TRUE(decoded[2].rgba != decoded[3].rgba);

        // 6-slot 64x64 carved icon strip (384x64) with visible ink in every slot.
        std::vector<uint8_t> icon_bytes;
        ASSERT_TRUE(load_bytes(ants::app::ui_3d::kBtnIconsAsset, icon_bytes));
        ants::app::DecodedImage icons;
        ASSERT_TRUE(ants::app::decode_png_rgba(icon_bytes.data(), icon_bytes.size(), icons));
        ASSERT_EQ(icons.width, 384);
        ASSERT_EQ(icons.height, 64);
        for (int32_t slot = 0; slot < 6; ++slot) {
            size_t slot_opaque = 0u;
            for (int32_t y = 0; y < 64; ++y) {
                for (int32_t x = slot * 64; x < (slot + 1) * 64; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * 384u + static_cast<size_t>(x)) * 4u + 3u;
                    if (icons.rgba[idx] > 180u) ++slot_opaque;
                }
            }
            ASSERT_GT(slot_opaque, 120u);
        }
    } TEST_END();

    TEST_CASE("StartMenu3D draws sculpted plaques, hover crossfade, 6 carved icons, fallback, tactile nudge/sink, bursts, and hint pill") {
        ants::app::StartMenu base;
        base.set_wide_layout(true);
        base.set_rejoin(ants::app::RejoinOffer{"k7m2xq", 0, ants::app::ServerAddress{}});

        ants::app::ui_3d::StartMenu3D sm;
        sm.set_version_text(std::string(ants::VERSION_STRING));
        sm.enter(base, false);
        for (int i = 0; i < 12; ++i) sm.update(0.05f, base);

        ants::app::LayoutRect logo{}, notice{}, ver{};
        std::vector<ants::app::ui_3d::MainButtonLayout> btns;
        sm.compute_main_layout(960, 540, base, logo, btns, notice, ver);
        ASSERT_EQ(btns.size(), size_t{6});  // Rejoin + 5 main buttons

        // Render with PNG assets enabled: all 6 buttons draw plaques + matching 64x64 icon slots + hint pill.
        ButtonRecordingRenderer rec;
        sm.render(rec, 960, 540, base, true);
        ASSERT_TRUE(rec.find_png("btn_rejoin_idle.png") != nullptr);
        ASSERT_TRUE(rec.find_png("btn_primary_idle.png") != nullptr);
        ASSERT_TRUE(rec.find_png("btn_secondary_idle.png") != nullptr);
        for (int32_t slot = 0; slot < 6; ++slot) {
            const auto* ic = rec.find_png("btn_icons.png", slot * 64);
            ASSERT_TRUE(ic != nullptr);
            ASSERT_EQ(ic->sw, 64);
            ASSERT_EQ(ic->sh, 64);
        }
        // Bottom-left navigation hint pill backing exists near bottom-left.
        bool has_hint_pill = false;
        for (const auto& f : rec.fills) {
            if (f.x <= 60 && f.y >= 500 && f.w >= 80 && f.h >= 16 && f.h <= 22) has_hint_pill = true;
        }
        ASSERT_TRUE(has_hint_pill);

        // Hover Host Online -> triggers dirt-crumb burst, ramps hover_nudge_px to +5 px, crossfades btn_secondary_hover.png.
        const auto host_r = btns[2].rect;
        const int32_t idle_host_x = host_r.x;
        ASSERT_EQ(sm.logo_particles().active_burst_count(), size_t{0});
        sm.on_mouse_move(host_r.x + 12, host_r.y + 12, 960, 540, base);
        ASSERT_GE(sm.logo_particles().active_burst_count(), size_t{5});
        for (int i = 0; i < 8; ++i) sm.update(0.05f, base);
        ASSERT_EQ(sm.hover_nudge_px(ants::app::ui_3d::MainButtonId::HostOnline), 5);
        ASSERT_EQ(sm.hover_nudge_px(ants::app::ui_3d::MainButtonId::SinglePlayer), 0);

        rec.clear();
        sm.render(rec, 960, 540, base, true);
        const auto* sec_hover = rec.find_png("btn_secondary_hover.png");
        ASSERT_TRUE(sec_hover != nullptr);
        ASSERT_EQ(sec_hover->dx, idle_host_x + 5);
        ASSERT_GT(sec_hover->alpha, 200);

        // Press Host Online -> +2 px downward sink + fresh burst of crumbs!
        const uint64_t emits_before_press = sm.logo_particles().burst_emit_count();
        ASSERT_TRUE(sm.on_mouse_down(host_r.x + 12, host_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base));
        ASSERT_EQ(sm.press_sink_px(ants::app::ui_3d::MainButtonId::HostOnline), 2);
        ASSERT_GE(sm.logo_particles().burst_emit_count(), emits_before_press + uint64_t{5});

        rec.clear();
        sm.render(rec, 960, 540, base, true);
        const auto* sec_pressed = rec.find_png("btn_secondary_hover.png");
        ASSERT_TRUE(sec_pressed != nullptr);
        ASSERT_EQ(sec_pressed->dy, host_r.y + 2);

        // Release outside and step keyboard selection -> kicks crumbs & smoothly fades all burst crumbs out.
        sm.on_mouse_up(-10, -10, SDL_BUTTON_LEFT, 960, 540, base);
        ASSERT_EQ(sm.press_sink_px(ants::app::ui_3d::MainButtonId::HostOnline), 0);
        const uint64_t emits_before_key = sm.logo_particles().burst_emit_count();
        sm.on_key(SDLK_DOWN, 0, false, base);
        ASSERT_GE(sm.logo_particles().burst_emit_count(), emits_before_key + uint64_t{5});
        ASSERT_GT(sm.logo_particles().active_burst_count(), size_t{0});
        for (int i = 0; i < 20; ++i) sm.update(0.05f, base);  // +1.0 s -> all bursts dissolve cleanly
        ASSERT_EQ(sm.logo_particles().active_burst_count(), size_t{0});

        // Clean fallback when PNG files are unavailable (headless / missing assets).
        ButtonRecordingRenderer fallback_rec;
        fallback_rec.allow_png = false;
        sm.render(fallback_rec, 960, 540, base, true);
        ASSERT_EQ(fallback_rec.pngs.size(), size_t{0});
        ASSERT_TRUE(fallback_rec.has_text("Single Player"));
        ASSERT_TRUE(fallback_rec.has_text("Host Online"));
        ASSERT_TRUE(fallback_rec.has_text("Quit"));
        ASSERT_GT(fallback_rec.fills.size(), size_t{20});
    } TEST_END();

    TEST_CASE("MapSelect3D 187 Kills displays real match duration (never Unlimited)") {
        ants::assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/ants.chd"));

        ants::app::ui_3d::MapSelect3D ms3d;
        ms3d.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", "Community-Maps");
        ms3d.enter(false);

        auto has_min_label = [](const ButtonRecordingRenderer& rec) {
            for (const std::string& t : rec.texts) {
                if (t.size() >= 5 && t.compare(t.size() - 4, 4, " min") == 0) return true;
            }
            return false;
        };

        // Highest Score mode: displays "<N> min", never "Unlimited".
        ms3d.set_game_mode(0);
        ButtonRecordingRenderer rec_score;
        ms3d.render(rec_score, archive, 960, 540, true);
        ASSERT_TRUE(rec_score.has_text("Time Limit"));
        ASSERT_FALSE(rec_score.has_text("Unlimited"));
        ASSERT_TRUE(has_min_label(rec_score));

        // 187 Kills mode: runs on the exact same match clock (defaulting to 12 min), NEVER "Unlimited"!
        ms3d.set_game_mode(1);
        ButtonRecordingRenderer rec_187;
        ms3d.render(rec_187, archive, 960, 540, true);
        ASSERT_TRUE(rec_187.has_text("Time Limit"));
        ASSERT_TRUE(rec_187.has_text("187 Kills"));
        ASSERT_FALSE(rec_187.has_text("Unlimited"));
        ASSERT_TRUE(has_min_label(rec_187));

        // Fallback when map header minutes == 0 still defaults to "12 min" (matching sim_engine.cpp).
        ants::app::ui_3d::MapSelect3D empty_ms;
        empty_ms.set_game_mode(1);
        empty_ms.enter(false);
        ButtonRecordingRenderer rec_empty;
        empty_ms.render(rec_empty, archive, 960, 540, true);
        ASSERT_TRUE(rec_empty.has_text("12 min"));
        ASSERT_FALSE(rec_empty.has_text("Unlimited"));
    } TEST_END();

    TEST_CASE("Indirect MacBook trackpad touches are filtered; fine trackpad scroll and pinch zoom smoothly") {
        // Indirect trackpad touch devices must never hijack the direct touchscreen model, while
        // direct touchscreens and synthetic unit-test touch IDs (INVALID) remain supported.
        ASSERT_FALSE(ants::app::Application::counts_as_finger(7, SDL_TOUCH_DEVICE_INDIRECT_RELATIVE));
        ASSERT_FALSE(ants::app::Application::counts_as_finger(7, SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE));
        ASSERT_TRUE(ants::app::Application::counts_as_finger(7, SDL_TOUCH_DEVICE_DIRECT));
        ASSERT_TRUE(ants::app::Application::counts_as_finger(7, SDL_TOUCH_DEVICE_INVALID));

        ants::app::ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        cfg.start_menu = false;
        cfg.aspect = ants::app::Aspect::Wide16x9;
        cfg.aspect_given = true;
        cfg.zoom = 1.0f;
        cfg.zoom_given = true;
        cfg.lan_port = 0;
        cfg.chd_path = std::string(ORIGINAL_ASSETS_DIR) + "/ants.chd";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        cfg.default_map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";

        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_EQ(app.state(), ants::app::AppState::Playing);
        app.hud().dismiss_match_start_modal();
        app.note_pointer(320, 240);
        ASSERT_EQ(app.zoom(), 1.0f);

        // Fine MacBook trackpad two-finger drag UP (natural scrolling: negative preciseY + FLIPPED).
        uint32_t ts = 1000u;
        for (int i = 0; i < 5; ++i) {
            SDL_MouseWheelEvent w{};
            w.type = SDL_MOUSEWHEEL;
            w.timestamp = ts;
            w.y = 0;
            w.preciseY = -0.08f;
            w.direction = SDL_MOUSEWHEEL_FLIPPED;
            app.handle_mouse_wheel(w);
            ts += 16u;
        }
        ASSERT_GT(app.zoom(), 1.10f);

        // Two-finger drag DOWN zooms back out to 1.0x.
        for (int i = 0; i < 5; ++i) {
            SDL_MouseWheelEvent w{};
            w.type = SDL_MOUSEWHEEL;
            w.timestamp = ts;
            w.y = 0;
            w.preciseY = 0.08f;
            w.direction = SDL_MOUSEWHEEL_FLIPPED;
            app.handle_mouse_wheel(w);
            ts += 16u;
        }
        ASSERT_EQ(app.zoom(), 1.0f);

        // Trackpad pinch-to-zoom via SDL_MULTIGESTURE dDist zooms smoothly in and back out.
        for (int i = 0; i < 4; ++i) {
            SDL_Event ev{};
            ev.type = SDL_MULTIGESTURE;
            ev.mgesture.timestamp = ts;
            ev.mgesture.touchId = 42;
            ev.mgesture.dDist = 0.025f;
            ev.mgesture.numFingers = 2;
            SDL_PushEvent(&ev);
            app.run_frame_with_delta(0.016f);
            ts += 16u;
        }
        ASSERT_GT(app.zoom(), 1.10f);

        for (int i = 0; i < 4; ++i) {
            SDL_Event ev{};
            ev.type = SDL_MULTIGESTURE;
            ev.mgesture.timestamp = ts;
            ev.mgesture.touchId = 42;
            ev.mgesture.dDist = -0.025f;
            ev.mgesture.numFingers = 2;
            SDL_PushEvent(&ev);
            app.run_frame_with_delta(0.016f);
            ts += 16u;
        }
        ASSERT_EQ(app.zoom(), 1.0f);

        app.shutdown();
    } TEST_END();

    TEST_CASE("3D Leave Game returns cleanly to Map Selection lobby; OS SDL_QUIT still exits app") {
        ants::app::ApplicationConfig cfg;
        cfg.headless = true;
        cfg.view_mode = ants::app::ApplicationConfig::ViewMode::View3D;
        cfg.view_mode_given = true;
        cfg.start_menu = true;
        cfg.start_in_map_select = true;
        cfg.aspect = ants::app::Aspect::Wide16x9;
        cfg.aspect_given = true;
        cfg.lan_port = 0;
        cfg.chd_path = std::string(ORIGINAL_ASSETS_DIR) + "/ants.chd";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        const std::string treasure = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";

        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_EQ(app.state(), ants::app::AppState::StartMenu);
        ASSERT_TRUE(app.is_running());

        // 1. In-match Options -> Leave game returns to Map Selection lobby (does NOT close the app!).
        ASSERT_TRUE(app.start_game(treasure));
        ASSERT_EQ(app.state(), ants::app::AppState::Playing);
        app.hud().dismiss_match_start_modal();
        ASSERT_TRUE(app.game_menu_do(ants::app::game_menu::kActLeave));
        ASSERT_TRUE(app.is_running());
        ASSERT_EQ(app.state(), ants::app::AppState::MapSelect);

        // 2. Post-match Scorecard -> Leave Game also returns cleanly to Map Selection lobby.
        ASSERT_TRUE(app.start_game(treasure));
        ASSERT_EQ(app.state(), ants::app::AppState::Playing);
        app.hud().dismiss_match_start_modal();
        app.scorecard().show(app.sim().get_world_state().match_result, 0);
        ASSERT_TRUE(app.scorecard().is_open());
        app.scorecard().leave();
        ASSERT_TRUE(app.is_running());
        ASSERT_FALSE(app.scorecard().is_open());
        ASSERT_EQ(app.state(), ants::app::AppState::MapSelect);

        // 3. Explicit OS window close (SDL_QUIT) while in-match still terminates the app cleanly.
        ASSERT_TRUE(app.start_game(treasure));
        ASSERT_EQ(app.state(), ants::app::AppState::Playing);
        SDL_Event quit_ev{};
        quit_ev.type = SDL_QUIT;
        SDL_PushEvent(&quit_ev);
        app.run_frame_with_delta(0.016f);
        ASSERT_FALSE(app.is_running());

        app.shutdown();
    } TEST_END();
}

void capture_start_menu_hover_gl(ants::app::Renderer& renderer,
                                 ants::app::ui_3d::MenuBackdrop3D& backdrop,
                                 const std::string& dump_dir,
                                 int& assert_count,
                                 int& test_failures) {
    g_btn_asserts = &assert_count;
    g_btn_failures = &test_failures;
    if (!dump_dir.empty()) {
        ants::app::StartMenu sm;
        sm.set_wide_layout(true);
        ants::app::ui_3d::StartMenu3D sm3d;
        const std::string ver(ants::VERSION_STRING);
        sm3d.set_version_text(ver);
        sm3d.enter(sm, false);

        ants::app::LayoutRect logo{}, notice{}, ver_r{};
        std::vector<ants::app::ui_3d::MainButtonLayout> btns;
        sm3d.compute_main_layout(960, 540, sm, logo, btns, notice, ver_r);
        if (btns.size() >= 2u) {
            // Hover Host Online (index 1) so hover glow, +5 px nudge, and freshly kicked dirt crumbs are all visible!
            const auto host_r = btns[1].rect;
            sm3d.on_mouse_move(host_r.x + 24, host_r.y + 18, 960, 540, sm);
            for (int f = 0; f < 4; ++f) sm3d.update(0.05f, sm);  // 200 ms: full hover + crumbs mid-flight!
        }

        renderer.pin_animation_clock(540u);
        renderer.begin_frame();
        const bool live_bg = backdrop.render(renderer, 960, 540);
        ASSERT_TRUE(live_bg);
        sm3d.render(renderer, 960, 540, sm, live_bg);
        const int32_t vw = renderer.get_text_width(ver, ants::app::FontSize::Px12);
        renderer.draw_text(ver, 960 - 8 - vw, 540 - 14, {180, 190, 200, 220}, ants::app::FontSize::Px12);
        renderer.request_screenshot(dump_dir + "/real_3d_start_menu_hover.png");
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
    }

    // Live 3D verification of modern procedural selection brackets (ant + anthill), glowing gold
    // score bubbles, and procedural cursor fallback (zero 1998 CHD sprites in 3D mode).
    if (renderer.is_view_3d_active() && renderer.backend() != nullptr) {
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        ants::sim::SimulationEngine sim;
        sim.set_fog_of_war_enabled(false);
        sim.init(level, 42u);
        ants::sim::WorldState snap = sim.get_world_state();

        int32_t focus_x = 480;
        int32_t focus_y = 270;
        int32_t sel_ant_id = -1;
        for (const auto& a : snap.ants) {
            if (a.player_id == 0u) {
                sel_ant_id = static_cast<int32_t>(a.id);
                focus_x = a.px;
                focus_y = a.py;
                break;
            }
        }
        if (const auto* hill = sim.grid().find_anthill(0u)) {
            focus_x = (static_cast<int32_t>(hill->x) + 2) * 32;
            focus_y = (static_cast<int32_t>(hill->y) + 2) * 32;
            ants::sim::ScoreBubble sb{};
            sb.x = (static_cast<int32_t>(hill->x) + 1) * 32;
            sb.y = (static_cast<int32_t>(hill->y) + 1) * 32;
            sb.amount = 50;
            sb.elapsed_ms = 50;
            snap.score_bubbles.push_back(sb);
        }

        const auto saved_cam = renderer.camera();
        const auto saved_flyover = renderer.flyover_camera();
        renderer.clear_flyover_camera();
        renderer.camera().zoom = 1.0f;
        renderer.camera().center_on(focus_x, focus_y, level.width(), level.height());

        renderer.begin_frame();
        renderer.render_world(snap, sim.grid(), sel_ant_id, {}, false, false, -1, -1, 0, 0.0f);
        renderer.render_software_cursor(ants::app::CursorType::Normal, 300, 200, 0u, nullptr);
        renderer.render_software_cursor(ants::app::CursorType::Attack, 340, 200, 0u, nullptr);

        int32_t ow = 0;
        int32_t oh = 0;
        renderer.get_output_size(ow, oh);
        ASSERT_GT(ow, 0);
        ASSERT_GT(oh, 0);
        std::vector<uint8_t> px(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u, 0u);
        ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, px.data(), ow * 4));
        size_t emerald_px = 0u;
        size_t gold_px = 0u;
        for (size_t i = 0u; i + 3u < px.size(); i += 4u) {
            const uint8_t r = px[i];
            const uint8_t g = px[i + 1u];
            const uint8_t b = px[i + 2u];
            if (g > 180u && g > r + 40u) ++emerald_px;
            if (r > 190u && g > 140u && b < 130u) ++gold_px;
        }
        ASSERT_GT(emerald_px, size_t{200});
        ASSERT_GT(gold_px, size_t{40});

        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        // Deterministic static-bracket regression: 3D selected-ant (56,232,136) and selected-anthill
        // (76,235,152) corner brackets stay 100% pixel-identical across elapsed_ms = 0, 350, 700, 1050.
        {
            renderer.pin_animation_clock(0u);
            renderer.begin_frame();
            renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            renderer.end_frame();

            std::vector<uint32_t> base_ant_coords;
            std::vector<uint32_t> base_hill_coords;
            std::vector<uint8_t> frame_px(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u, 0u);
            const std::array<uint32_t, 4> kClockSamples = {{0u, 350u, 700u, 1050u}};

            for (size_t si = 0u; si < kClockSamples.size(); ++si) {
                const uint32_t t_ms = kClockSamples[si];
                renderer.pin_animation_clock(t_ms);
                renderer.begin_frame();
                renderer.render_world(snap, sim.grid(), sel_ant_id, {}, false, false, -1, -1, 0, 0.0f);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, frame_px.data(), ow * 4));
                renderer.end_frame();

                std::vector<uint32_t> ant_coords;
                std::vector<uint32_t> hill_coords;
                for (int32_t y = 0; y < oh; ++y) {
                    for (int32_t x = 0; x < ow; ++x) {
                        const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(ow) + static_cast<size_t>(x)) * 4u;
                        const uint8_t r = frame_px[idx];
                        const uint8_t g = frame_px[idx + 1u];
                        const uint8_t b = frame_px[idx + 2u];
                        if (r == 56u && g == 232u && b == 136u) {
                            ant_coords.push_back((static_cast<uint32_t>(y) << 16) | static_cast<uint32_t>(x));
                        } else if (r == 76u && g == 235u && b == 152u) {
                            hill_coords.push_back((static_cast<uint32_t>(y) << 16) | static_cast<uint32_t>(x));
                        }
                    }
                }
                ASSERT_GT(ant_coords.size(), size_t{40});
                ASSERT_GT(hill_coords.size(), size_t{120});
                if (si == 0u) {
                    base_ant_coords = std::move(ant_coords);
                    base_hill_coords = std::move(hill_coords);
                } else {
                    ASSERT_TRUE(ant_coords == base_ant_coords);
                    ASSERT_TRUE(hill_coords == base_hill_coords);
                }
            }
            renderer.unpin_animation_clock();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        }

        renderer.camera() = saved_cam;
        renderer.set_flyover_camera(saved_flyover);
    }
}
