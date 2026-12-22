// Unit & live GL hover capture tests for sculpted 3D Start Menu button plaques, carved icon strip,
// tactile hover nudge (+5 px), press sink (+2 px), dirt-crumb kick bursts, fallback path, and bottom-left hint pill.

#include "ants_app/application.hpp"
#include "ants_app/chat_mentions.hpp"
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
    struct SoftParticleCall {
        float cx{0.0f}, cy{0.0f}, rx{0.0f}, ry{0.0f};
        ants::assets::ColorRGBA color{};
        ants::app::ParticleSprite sprite{ants::app::ParticleSprite::GlowOrb};
        bool additive{false};
    };

    bool allow_png{true};
    int32_t alpha_scale{255};
    std::vector<PngCall> pngs;
    std::vector<BoxCall> fills;
    std::vector<BoxCall> rects;
    std::vector<SoftParticleCall> soft_particles;
    std::vector<std::string> texts;
    std::vector<ants::assets::ColorRGBA> squeezed_colors;

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void set_alpha_scale(int32_t a) override { alpha_scale = a; }
    void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA c) override {
        fills.push_back(BoxCall{x, y, w, h, c});
    }
    void draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA c) override {
        rects.push_back(BoxCall{x, y, w, h, c});
    }
    void draw_soft_particle(float cx, float cy, float rx, float ry,
                            ants::assets::ColorRGBA c,
                            ants::app::ParticleSprite sprite,
                            bool additive) override {
        soft_particles.push_back(SoftParticleCall{cx, cy, rx, ry, c, sprite, additive});
    }
    void draw_text(const std::string& t, int32_t, int32_t, ants::assets::ColorRGBA) override { texts.push_back(t); }
    void draw_text(const std::string& t, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize) override {
        texts.push_back(t);
    }
    void draw_text_squeezed(const std::string& t, int32_t, int32_t, ants::assets::ColorRGBA color,
                            ants::app::FontSize, int32_t) override {
        squeezed_colors.push_back(color);
        texts.push_back(t);
    }
    void set_hud_team(uint8_t) override {}
    bool has_text_substr(const std::string& needle) const {
        for (const std::string& t : texts) {
            if (t.find(needle) != std::string::npos) return true;
        }
        return false;
    }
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
        soft_particles.clear();
        texts.clear();
        squeezed_colors.clear();
    }
};

class FallbackSoftParticleRenderer final : public ants::app::IRenderer {
public:
    struct FillBox { int32_t x{0}, y{0}, w{0}, h{0}; ants::assets::ColorRGBA color{}; };
    std::vector<FillBox> fills;
    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA c) override {
        fills.push_back(FillBox{x, y, w, h, c});
    }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void draw_text(const std::string&, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void set_hud_team(uint8_t) override {}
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
        ASSERT_EQ(btns.size(), size_t{7});  // Rejoin + 6 main buttons (incl. Interactive Tutorial)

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
        const auto host_r = btns[3].rect;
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
        ASSERT_TRUE(fallback_rec.has_text("Play Offline"));
        ASSERT_TRUE(fallback_rec.has_text("Host Online"));
        ASSERT_TRUE(fallback_rec.has_text("Quit"));
        ASSERT_GT(fallback_rec.fills.size(), size_t{20});
    } TEST_END();

    TEST_CASE("MapSelect3D 187 Kills displays real match duration (never Unlimited)") {
        ants::assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));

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
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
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
        cfg.start_menu = true;
        cfg.start_in_map_select = true;
        cfg.aspect = ants::app::Aspect::Wide16x9;
        cfg.aspect_given = true;
        cfg.lan_port = 0;
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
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

    TEST_CASE("Procedural 256x64 soft-particle atlas has zero-alpha tile margins, crisp 4-pt star, shaded organic pebble, and tight ember") {
        const std::vector<uint8_t> atlas = ants::app::Renderer::build_particle_atlas_rgba();
        constexpr int32_t kTile = ants::app::Renderer::kParticleAtlasTileSize;
        constexpr int32_t kW = ants::app::Renderer::kParticleAtlasWidth;
        constexpr int32_t kH = ants::app::Renderer::kParticleAtlasHeight;
        ASSERT_EQ(kTile, 64);
        ASSERT_EQ(kW, 256);
        ASSERT_EQ(kH, 64);
        ASSERT_EQ(atlas.size(), static_cast<size_t>(kW * kH * 4));

        auto px_at = [&](int32_t slot, int32_t x, int32_t y, int32_t ch) -> uint8_t {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(kW) +
                                static_cast<size_t>(slot * kTile + x)) * 4u + static_cast<size_t>(ch);
            return atlas[idx];
        };

        // Guaranteed 2-px zero-alpha border on all 4 tiles prevents bilinear cross-tile bleeding.
        for (int32_t slot = 0; slot < 4; ++slot) {
            for (int32_t i = 0; i < kTile; ++i) {
                for (int32_t m = 0; m < 2; ++m) {
                    ASSERT_EQ(px_at(slot, i, m, 3), uint8_t{0});
                    ASSERT_EQ(px_at(slot, i, kTile - 1 - m, 3), uint8_t{0});
                    ASSERT_EQ(px_at(slot, m, i, 3), uint8_t{0});
                    ASSERT_EQ(px_at(slot, kTile - 1 - m, i, 3), uint8_t{0});
                }
            }
            // Bright core at tile center (31, 31).
            ASSERT_GT(px_at(slot, 31, 31, 3), uint8_t{240});
        }

        // GlowOrb (slot 0) vs EmberHalo (slot 3): both pure white RGB, radial decay, EmberHalo tighter than GlowOrb.
        ASSERT_EQ(px_at(0, 31, 31, 0), uint8_t{255});
        ASSERT_EQ(px_at(3, 31, 31, 0), uint8_t{255});
        ASSERT_GT(px_at(0, 31, 31, 3), px_at(0, 44, 31, 3));
        ASSERT_GT(px_at(0, 44, 31, 3), px_at(0, 56, 31, 3));
        ASSERT_GT(px_at(0, 44, 31, 3), px_at(3, 44, 31, 3));

        // SparkleStar (slot 1): horizontal & vertical spikes stay much brighter than diagonal waist at equal radius.
        const uint8_t star_axis = px_at(1, 47, 31, 3);   // dx = +15.5, dy = -0.5 -> r ~ 15.5
        const uint8_t star_diag = px_at(1, 42, 42, 3);   // dx = +10.5, dy = +10.5 -> r ~ 14.8
        ASSERT_GT(star_axis, static_cast<uint8_t>(star_diag + 40u));

        // SoftPebble (slot 2): solid opaque core with directional top-left highlight brighter than bottom-right shade.
        ASSERT_EQ(px_at(2, 31, 31, 3), uint8_t{255});
        const uint8_t peb_tl = px_at(2, 23, 23, 0);
        const uint8_t peb_br = px_at(2, 40, 40, 0);
        ASSERT_GT(peb_tl, static_cast<uint8_t>(peb_br + 15u));

        // Default IRenderer::draw_soft_particle fallback emits safe integer fill_rect calls and ignores zero-alpha/zero-radius.
        FallbackSoftParticleRenderer fb;
        fb.draw_soft_particle(100.4f, 50.6f, 4.0f, 3.0f, {255, 226, 138, 180}, ants::app::ParticleSprite::GlowOrb, true);
        fb.draw_soft_particle(100.0f, 50.0f, 0.0f, 3.0f, {255, 226, 138, 180}, ants::app::ParticleSprite::GlowOrb, true);
        fb.draw_soft_particle(100.0f, 50.0f, 4.0f, 3.0f, {255, 226, 138, 0}, ants::app::ParticleSprite::GlowOrb, true);
        ASSERT_EQ(fb.fills.size(), size_t{1});
        ASSERT_EQ(fb.fills[0].x, 96);
        ASSERT_EQ(fb.fills[0].y, 48);
        ASSERT_EQ(fb.fills[0].w, 8);
        ASSERT_EQ(fb.fills[0].h, 6);
    } TEST_END();

    TEST_CASE("LogoDirtParticles sparkle sin^4 twinkle, orb breathing, and button-themed Emerald/Gold/Terracotta bursts batch in 2 passes") {
        // Verify SparkleStar sharp sin^4 twinkle & GlowOrb breathing radius across a full twinkle cycle.
        ants::app::ui_3d::LogoDirtParticles sim;
        sim.reset(false);
        const ants::app::LayoutRect logo{40, 32, 300, 108};

        const ants::app::ui_3d::LogoParticle& orb_ref =
            sim.particles()[ants::app::ui_3d::LogoDirtParticles::kSoftPebbleCount];
        const ants::app::ui_3d::LogoParticle& star_ref =
            sim.particles()[ants::app::ui_3d::LogoDirtParticles::kSoftPebbleCount +
                            ants::app::ui_3d::LogoDirtParticles::kGlowOrbCount];
        ASSERT_EQ(orb_ref.kind, ants::app::ui_3d::LogoParticleKind::GlowOrb);
        ASSERT_EQ(star_ref.kind, ants::app::ui_3d::LogoParticleKind::SparkleStar);

        uint8_t star_min_a = 255u, star_max_a = 0u;
        float orb_min_r = 999.0f, orb_max_r = 0.0f;
        for (int step = 0; step < 40; ++step) {
            ants::app::ui_3d::LogoParticle st = star_ref;
            st.age = st.lifetime * (0.25f + 0.40f * (static_cast<float>(step) / 40.0f));
            const uint8_t sa = sim.compute_alpha(st);
            star_min_a = std::min(star_min_a, sa);
            star_max_a = std::max(star_max_a, sa);

            ants::app::ui_3d::LogoParticle ob = orb_ref;
            ob.age = ob.lifetime * (0.25f + 0.40f * (static_cast<float>(step) / 40.0f));
            ants::app::ui_3d::LogoParticleDraw od{};
            if (sim.evaluate_particle(ob, logo, 300, od)) {
                orb_min_r = std::min(orb_min_r, od.rx);
                orb_max_r = std::max(orb_max_r, od.rx);
            }
        }
        ASSERT_GT(static_cast<int32_t>(star_max_a) - static_cast<int32_t>(star_min_a), 80);
        ASSERT_GT(orb_max_r - orb_min_r, 0.4f);

        // Verify StartMenu3D themed bursts: Emerald (Single Player), Gold (Host Online), Terracotta (Quit).
        ants::app::StartMenu base;
        base.set_wide_layout(true);
        ants::app::ui_3d::StartMenu3D sm;
        sm.set_online_hub_enabled(true);
        sm.enter(base, false);

        ants::app::LayoutRect l_r{}, n_r{}, v_r{};
        std::vector<ants::app::ui_3d::MainButtonLayout> btns;
        sm.compute_main_layout(960, 540, base, l_r, btns, n_r, v_r);

        auto find_btn = [&](ants::app::ui_3d::MainButtonId id) -> ants::app::LayoutRect {
            for (const auto& b : btns) {
                if (b.id == id) return b.rect;
            }
            return ants::app::LayoutRect{};
        };

        auto check_theme_burst = [&](ants::app::ui_3d::MainButtonId id,
                                     ants::app::ui_3d::BurstTheme want_theme,
                                     bool press) {
            sm.enter(base, false);
            const auto r = find_btn(id);
            ASSERT_GT(r.w, 0);
            if (press) {
                ASSERT_TRUE(sm.on_mouse_down(r.x + 12, r.y + 12, SDL_BUTTON_LEFT, 960, 540, base));
            } else {
                sm.on_mouse_move(r.x + 12, r.y + 12, 960, 540, base);
            }
            const size_t expected = press ? size_t{13} : size_t{8};
            ASSERT_EQ(sm.logo_particles().active_burst_count(), expected);

            size_t pebbles = 0u, embers = 0u, orbs = 0u, stars = 0u;
            bool saw_theme_color = false;
            for (const auto& b : sm.logo_particles().burst_crumbs()) {
                if (!b.active) continue;
                ASSERT_EQ(b.theme, want_theme);
                if (b.kind == ants::app::ui_3d::LogoParticleKind::SoftPebble) ++pebbles;
                else if (b.kind == ants::app::ui_3d::LogoParticleKind::EmberHalo) ++embers;
                else if (b.kind == ants::app::ui_3d::LogoParticleKind::GlowOrb) ++orbs;
                else if (b.kind == ants::app::ui_3d::LogoParticleKind::SparkleStar) ++stars;

                if (b.kind != ants::app::ui_3d::LogoParticleKind::SoftPebble) {
                    if (want_theme == ants::app::ui_3d::BurstTheme::Emerald && b.g >= 220u && b.b >= 130u) {
                        saw_theme_color = true;
                    } else if (want_theme == ants::app::ui_3d::BurstTheme::Gold && b.r >= 240u && b.g >= 190u) {
                        saw_theme_color = true;
                    } else if (want_theme == ants::app::ui_3d::BurstTheme::Terracotta && b.r >= 240u && b.g <= 220u && b.b <= 180u) {
                        saw_theme_color = true;
                    }
                }
            }
            ASSERT_GT(pebbles, size_t{0});
            ASSERT_GT(embers, size_t{0});
            ASSERT_GT(orbs, size_t{0});
            ASSERT_GT(stars, size_t{0});
            ASSERT_TRUE(saw_theme_color);

            // Render with active bursts and confirm strict 2-pass batching: every alpha SoftPebble precedes every additive call.
            ButtonRecordingRenderer rec;
            sm.render(rec, 960, 540, base, true);
            bool seen_add = false;
            bool saw_ember_sprite = false;
            bool saw_star_sprite = false;
            for (const auto& sp : rec.soft_particles) {
                if (sp.additive) {
                    seen_add = true;
                    if (sp.sprite == ants::app::ParticleSprite::EmberHalo) saw_ember_sprite = true;
                    if (sp.sprite == ants::app::ParticleSprite::SparkleStar) saw_star_sprite = true;
                } else {
                    ASSERT_FALSE(seen_add);
                    ASSERT_EQ(sp.sprite, ants::app::ParticleSprite::SoftPebble);
                }
            }
            ASSERT_TRUE(seen_add);
            ASSERT_TRUE(saw_ember_sprite);
            ASSERT_TRUE(saw_star_sprite);
        };

        check_theme_burst(ants::app::ui_3d::MainButtonId::SinglePlayer, ants::app::ui_3d::BurstTheme::Emerald, true);
        check_theme_burst(ants::app::ui_3d::MainButtonId::OnlineLobbies, ants::app::ui_3d::BurstTheme::Emerald, false);
        check_theme_burst(ants::app::ui_3d::MainButtonId::HostOnline, ants::app::ui_3d::BurstTheme::Gold, false);
        check_theme_burst(ants::app::ui_3d::MainButtonId::Quit, ants::app::ui_3d::BurstTheme::Terracotta, true);
    } TEST_END();

    TEST_CASE("MapSelect3D FFA | Teams toggle hides Team 1/2 gap-free in FFA, enforces strict 2/2 cap with lock hint, and auto-expands on remote teams") {
        ants::assets::AssetArchive dummy_archive;
        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps");
        ms.enter(false);
        ms.set_local_seat(0);
        ms.set_seat_choices({ants::app::SeatChoice::Empty, ants::app::SeatChoice::Hard,
                             ants::app::SeatChoice::Hard, ants::app::SeatChoice::Hard});

        // 1. Default FFA mode: Team 1 & Team 2 completely hidden, gap-free stack straight to Time Limit & Fog of War [Off | On].
        ASSERT_FALSE(ms.teams_mode_expanded());
        const auto lay_ffa = ms.current_layout(960, 540);
        ASSERT_EQ(lay_ffa.rule_team1_row.h, 0);
        ASSERT_EQ(lay_ffa.rule_team2_row.h, 0);
        ASSERT_EQ(lay_ffa.rule_time_row.y, lay_ffa.rule_teams_row.bottom() + 4);
        ASSERT_EQ(lay_ffa.rule_fog_row.y, lay_ffa.rule_time_row.bottom() + 4);
        ASSERT_LT(lay_ffa.btn_teams_ffa.x, lay_ffa.btn_teams_mode.x);
        ASSERT_LT(lay_ffa.btn_fog_off.x, lay_ffa.btn_fog_on.x);

        ButtonRecordingRenderer rec;
        ms.render(rec, dummy_archive, 960, 540, true);
        ASSERT_TRUE(rec.has_text("FFA"));
        ASSERT_TRUE(rec.has_text("Teams"));
        ASSERT_TRUE(rec.has_text("Time Limit"));
        ASSERT_TRUE(rec.has_text("Fog of War"));
        ASSERT_FALSE(rec.has_text("Team 1"));
        ASSERT_FALSE(rec.has_text("Team 2"));
        ASSERT_FALSE(rec.has_text("Clear / FFA"));
        ASSERT_FALSE(rec.has_text_substr("active:"));

        // 2. Clicking Teams expands Team 1 & Team 2 rows cleanly without overlapping Fog / Notice / Start across 960x540..2560x1440.
        ASSERT_TRUE(ms.on_mouse_down(lay_ffa.btn_teams_mode.x + 8, lay_ffa.btn_teams_mode.y + 6, SDL_BUTTON_LEFT, 960, 540));
        ASSERT_EQ(ms.on_mouse_up(lay_ffa.btn_teams_mode.x + 8, lay_ffa.btn_teams_mode.y + 6, SDL_BUTTON_LEFT, 960, 540).kind,
                  ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_TRUE(ms.teams_mode_expanded());
        for (const auto& dim : std::array<std::pair<int32_t, int32_t>, 3>{{{960, 540}, {1280, 720}, {2560, 1440}}}) {
            const auto l = ants::app::ui_3d::MapSelect3DLayout::compute(dim.first, dim.second, true, true, true);
            ASSERT_GT(l.rule_team1_row.h, 0);
            ASSERT_GT(l.rule_team2_row.h, 0);
            // Visual swatch order: Green (0), Black (3), Red (1), Blue (2)
            ASSERT_LT(l.team1_swatches[0].x, l.team1_swatches[3].x);
            ASSERT_LT(l.team1_swatches[3].x, l.team1_swatches[1].x);
            ASSERT_LT(l.team1_swatches[1].x, l.team1_swatches[2].x);
            ASSERT_LT(l.team2_swatches[0].x, l.team2_swatches[3].x);
            ASSERT_LT(l.team2_swatches[3].x, l.team2_swatches[1].x);
            ASSERT_LT(l.team2_swatches[1].x, l.team2_swatches[2].x);
            ASSERT_LE(l.rule_fog_row.bottom(), l.notice_box.y);
            ASSERT_LE(l.notice_box.bottom(), l.btn_start.y);
            for (size_t s = 0; s < 4; ++s) {
                ASSERT_GT(l.seat_palette_btns[s].x, l.seat_color_trays[s].right());
                ASSERT_GT(l.seat_palette_btns[s].x, l.seat_pills[s].right());
                ASSERT_GT(l.seat_palette_btns[s].x, l.seat_kick_btns[s].right());
                ASSERT_LE(l.seat_palette_btns[s].right(), l.seat_rows[s].right());
            }
        }

        // 3. Max-3 Cap on Team 1 for 4-seat roster (3v1 allowed, 4v0 blocked!): pick seats 0, 1, 2 -> 3/3; clicking seat 3 MUST be blocked (no-op, never swaps!).
        const auto click_swatch = [&](bool t1, size_t seat) {
            const auto l = ms.current_layout(1280, 720);
            const auto& r = t1 ? l.team1_swatches[seat] : l.team2_swatches[seat];
            const bool down = ms.on_mouse_down(r.x + r.w / 2, r.y + r.h / 2, SDL_BUTTON_LEFT, 1280, 720);
            const auto up = ms.on_mouse_up(r.x + r.w / 2, r.y + r.h / 2, SDL_BUTTON_LEFT, 1280, 720);
            return std::make_pair(down, up);
        };
        ASSERT_TRUE(click_swatch(true, 0).second.kind == ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_TRUE(click_swatch(true, 1).second.kind == ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(ms.seat_teams(), ants::sim::pack_single_pair(0, 1));
        ASSERT_TRUE(click_swatch(true, 2).second.kind == ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        const uint8_t trio_012 = ants::sim::pack_trio(0, 1, 2, ants::sim::kSeatTeam1);
        ASSERT_EQ(ms.seat_teams(), trio_012);

        // Attempting to add a 4th seat (Black=3) to Team 1 while at 3/3 (4v0) is strictly blocked.
        const auto blocked = click_swatch(true, 3);
        ASSERT_FALSE(blocked.first);
        ASSERT_EQ(blocked.second.kind, ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_EQ(ms.seat_teams(), trio_012);

        rec.clear();
        ms.render(rec, dummy_archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("3/3"));
        ASSERT_TRUE(rec.has_text("G + R + B"));
        ASSERT_TRUE(rec.has_text_substr("Max 3 per team"));

        // Unchecking seat 1 drops Team 1 to 2/3 and unlocks seat 3 cleanly.
        ASSERT_EQ(click_swatch(true, 1).second.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(ms.seat_teams(), ants::sim::pack_single_pair(0, 2));

        // Same strict 3/3 cap holds on Team 2 (seats 1, 2, 3 -> 3v1 on Team 2; seat 0 blocked on Team 2).
        ASSERT_EQ(click_swatch(false, 1).second.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(click_swatch(false, 2).second.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(click_swatch(false, 3).second.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        const uint8_t teams_t2_full = ms.seat_teams();
        const auto blocked_t2 = click_swatch(false, 0);
        ASSERT_FALSE(blocked_t2.first);
        ASSERT_EQ(ms.seat_teams(), teams_t2_full);

        // 4. Clicking FFA clears teams to 0, emits TeamsChanged(0), and collapses Team 1 / Team 2 + summary completely.
        const auto lay_now = ms.current_layout(1280, 720);
        ASSERT_TRUE(ms.on_mouse_down(lay_now.btn_teams_ffa.x + 8, lay_now.btn_teams_ffa.y + 6, SDL_BUTTON_LEFT, 1280, 720));
        const auto ffa_act = ms.on_mouse_up(lay_now.btn_teams_ffa.x + 8, lay_now.btn_teams_ffa.y + 6, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(ffa_act.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(ffa_act.value, uint8_t{0});
        ASSERT_FALSE(ms.teams_mode_expanded());
        ASSERT_EQ(ms.seat_teams(), uint8_t{0});

        // 5. Joining/syncing a remote Teams lobby auto-expands Teams; remote clear to 0 collapses cleanly.
        ants::app::ui_3d::LobbyRoomMeta meta{};
        meta.lobby = true;
        meta.room_code = "room-3";
        meta.seat_teams = ants::sim::pack_single_pair(0, 1);
        ms.set_lobby_room_meta(meta);
        ASSERT_TRUE(ms.teams_mode_expanded());
        meta.seat_teams = 0;
        ms.set_lobby_room_meta(meta);
        ASSERT_FALSE(ms.teams_mode_expanded());
    } TEST_END();

    TEST_CASE("Native chat highlights whole mentions and marks only the local nickname") {
        ButtonRecordingRenderer rec;
        ants::app::draw_chat_line(rec, "mail@oak (@OaK), @oak_2 @Red-Ant!", 0, 0,
                                  {120, 120, 120, 170}, "Oak (Guest)", 600);
        const std::vector<std::string> expected{"mail@oak (", "@OaK", "), ", "@oak_2", " ", "@Red-Ant", "!"};
        ASSERT_TRUE(rec.texts == expected);
        ASSERT_EQ(rec.fills.size(), 1u);
        ASSERT_EQ(rec.squeezed_colors.size(), expected.size());
        if (rec.squeezed_colors.size() == expected.size()) {
            ASSERT_EQ(rec.squeezed_colors[0].r, 120);
            ASSERT_EQ(rec.squeezed_colors[1].g, 234);
            ASSERT_EQ(rec.squeezed_colors[3].g, 193);
            ASSERT_EQ(rec.squeezed_colors[5].a, 170);
        }
        rec.clear();
        ants::app::draw_chat_line(rec, "@red ant, click Ready Up!", 0, 0, {}, "[AB] Red Ant", 600);
        ASSERT_TRUE(rec.has_text("@red ant"));
        ASSERT_EQ(rec.fills.size(), 1u);
    } TEST_END();

    TEST_CASE("MapSelect3D guest readiness follows the server and locks during start") {
        using namespace ants::app::ui_3d;
        ants::assets::AssetArchive archive;
        MapSelect3D ms;
        ms.enter(false);
        ants::app::MapSelectScreen::RoomView room{};
        room.networked = true;
        room.is_host = false;
        room.my_seat = 1;
        room.seats[1] = {true, "Guest", ants::app::MapSelectScreen::Thumb::Good};
        ms.set_room_view(room);
        ms.set_local_seat(1);
        ms.set_room_slot_states({ants::net::SlotState::Client, ants::net::SlotState::Client,
                                 ants::net::SlotState::Empty, ants::net::SlotState::Empty});
        LobbyRoomMeta meta{};
        meta.lobby = true;
        meta.seats[1].needs_ready = true;
        meta.seats[1].is_desktop = true;
        ms.set_lobby_room_meta(meta);
        ButtonRecordingRenderer rec;
        ms.render(rec, archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("Ready Up"));
        ASSERT_TRUE(ms.receive_ready_reminder());
        ASSERT_TRUE(ms.ready_pulsing());
        ASSERT_FALSE(ms.receive_ready_reminder());
        for (int i = 0; i < 17; ++i) ms.update(0.25f);
        ASSERT_TRUE(ms.ready_pulsing());
        ms.render(rec, archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("Host nudged you - click READY!"));
        ms.update(0.25f);
        ASSERT_FALSE(ms.ready_pulsing());
        rec.clear();
        ms.render(rec, archive, 1280, 720, true);
        ASSERT_FALSE(rec.has_text_substr("Host nudged"));
        ASSERT_FALSE(ms.receive_ready_reminder());
        for (int i = 0; i < 14; ++i) ms.update(0.25f);
        ASSERT_FALSE(ms.ready_pulsing());
        ASSERT_TRUE(ms.receive_ready_reminder());
        ASSERT_TRUE(rec.has_text("Not Ready"));
        const auto button = ms.current_layout(1280, 720).btn_start;
        auto click = [&]() {
            ms.on_mouse_down(button.x + 10, button.y + 10, SDL_BUTTON_LEFT, 1280, 720);
            return ms.on_mouse_up(button.x + 10, button.y + 10, SDL_BUTTON_LEFT, 1280, 720);
        };
        const auto ready = click();
        ASSERT_EQ(ready.kind, MapSelect3DActionKind::SetReady);
        ASSERT_TRUE(ready.flag);
        ASSERT_FALSE(ms.lobby_room_meta().seats[1].is_ready);
        meta.seats[1].is_ready = true;
        ms.set_lobby_room_meta(meta);
        rec.clear();
        ms.render(rec, archive, 1280, 720, true);
        ASSERT_FALSE(ms.ready_pulsing());
        ASSERT_FALSE(ms.receive_ready_reminder());
        ASSERT_TRUE(rec.has_text("Ready (Click to Unready)"));
        ASSERT_TRUE(rec.has_text("Ready"));
        const auto unready = click();
        ASSERT_EQ(unready.kind, MapSelect3DActionKind::SetReady);
        ASSERT_FALSE(unready.flag);
        ASSERT_EQ(ms.on_key(SDLK_RETURN, 0, false).kind, MapSelect3DActionKind::SetReady);
        meta.starting = true;
        ms.set_lobby_room_meta(meta);
        ASSERT_EQ(click().kind, MapSelect3DActionKind::None);
        meta.starting = false;
        meta.lobby = false;
        ms.set_lobby_room_meta(meta);
        ASSERT_EQ(click().kind, MapSelect3DActionKind::None);
        room.leader = true;
        room.my_seat = 0;
        ms.set_room_view(room);
        meta.lobby = true;
        meta.seats[1].is_ready = false;
        ms.set_lobby_room_meta(meta);
        ASSERT_FALSE(ms.receive_ready_reminder());
        rec.clear();
        ms.render(rec, archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("NUDGE PLAYERS"));
        ASSERT_EQ(click().kind, MapSelect3DActionKind::StartMatch);
    } TEST_END();

    TEST_CASE("MapSelect3D Custom Colony Color popover swatches, hex typing/paste/Enter, Reset, Esc/outside dismiss, live badges & guest lockout") {
        ants::assets::AssetArchive dummy_archive;
        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps");
        ms.enter(false);
        ms.set_local_seat(0);
        ms.set_seat_choices({ants::app::SeatChoice::Empty, ants::app::SeatChoice::Hard,
                             ants::app::SeatChoice::Hard, ants::app::SeatChoice::Hard});
        ms.set_seat_teams(ants::sim::pack_single_pair(0, 1));
        ASSERT_TRUE(ms.can_edit_custom_colors());

        // Open Seat 0 (Green) popover via palette button.
        const auto lay = ms.current_layout(1280, 720);
        const auto& p0 = lay.seat_palette_btns[0];
        ASSERT_TRUE(ms.on_mouse_down(p0.x + p0.w / 2, p0.y + p0.h / 2, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(p0.x + p0.w / 2, p0.y + p0.h / 2, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_color_popover_open());
        ASSERT_EQ(ms.color_popover_seat(), 0);

        ButtonRecordingRenderer rec;
        ms.render(rec, dummy_archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("Green Colony Color"));
        ASSERT_TRUE(rec.has_text("Classic (Green)"));
        ASSERT_TRUE(rec.has_text("Reset to Green"));

        // Click Royal Purple (#9B59B6) swatch (index 0) and verify HSV sync.
        const auto pop0 = ms.compute_color_popover_layout(lay, 0);
        ASSERT_GT(pop0.sv_box.w, 60);
        ASSERT_GT(pop0.sv_box.h, 60);
        ASSERT_GT(pop0.hue_bar.w, 60);
        ASSERT_GT(pop0.hue_bar.h, 8);
        ASSERT_TRUE(pop0.card.x >= 0 && pop0.card.y >= 0 && pop0.card.right() <= 1280 && pop0.card.bottom() <= 720);
        // Also verify popover clamps cleanly inside compact 960x540 canvas!
        const auto lay_960 = ms.current_layout(960, 540);
        for (uint8_t s = 0; s < 4u; ++s) {
            const auto pop_s = ms.compute_color_popover_layout(lay_960, s);
            ASSERT_TRUE(pop_s.card.x >= 0 && pop_s.card.y >= 0 && pop_s.card.right() <= 960 && pop_s.card.bottom() <= 540);
        }
        ASSERT_TRUE(ms.on_mouse_down(pop0.swatches[0].x + 8, pop0.swatches[0].y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto sw0 = ms.on_mouse_up(pop0.swatches[0].x + 8, pop0.swatches[0].y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(sw0.kind, ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged);
        ASSERT_TRUE(ms.custom_colors()[0].has_value());
        ASSERT_EQ(ms.custom_colors()[0]->r, uint8_t{0x9B});
        ASSERT_EQ(ms.custom_colors()[0]->g, uint8_t{0x59});
        ASSERT_EQ(ms.custom_colors()[0]->b, uint8_t{0xB6});
        ASSERT_GT(ms.color_picker_hue(), 260.0f);
        ASSERT_LT(ms.color_picker_hue(), 300.0f);
        ASSERT_GT(ms.color_picker_sat(), 0.40f);
        ASSERT_GT(ms.color_picker_val(), 0.65f);

        // Interactive HSV picker drag: drag Hue bar to ~120 deg (green) and SV box to top-right (high S, high V)
        const int32_t hue_green_x = pop0.hue_bar.x + pop0.hue_bar.w / 3;
        const int32_t hue_mid_y = pop0.hue_bar.y + pop0.hue_bar.h / 2;
        ASSERT_TRUE(ms.on_mouse_down(pop0.hue_bar.x + 2, hue_mid_y, SDL_BUTTON_LEFT, 1280, 720));
        ms.on_mouse_move(hue_green_x, hue_mid_y, 1280, 720);
        ASSERT_GT(ms.color_picker_hue(), 100.0f);
        ASSERT_LT(ms.color_picker_hue(), 140.0f);
        const auto hue_act = ms.on_mouse_up(hue_green_x, hue_mid_y, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(hue_act.kind, ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged);
        ASSERT_TRUE(ms.custom_colors()[0].has_value());
        ASSERT_GT(ms.custom_colors()[0]->g, ms.custom_colors()[0]->r);
        ASSERT_GT(ms.custom_colors()[0]->g, ms.custom_colors()[0]->b);

        // Drag inside SV box from bottom-left (dark/desaturated) to top-right (vivid bright)
        ASSERT_TRUE(ms.on_mouse_down(pop0.sv_box.x + 4, pop0.sv_box.bottom() - 4, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_LT(ms.color_picker_val(), 0.25f);
        ms.on_mouse_move(pop0.sv_box.right() - 2, pop0.sv_box.y + 2, 1280, 720);
        ASSERT_GT(ms.color_picker_sat(), 0.90f);
        ASSERT_GT(ms.color_picker_val(), 0.90f);
        const std::string live_hex = ms.color_hex_input();
        ASSERT_EQ(live_hex.size(), size_t{7});
        ASSERT_EQ(live_hex[0], '#');
        const auto sv_act = ms.on_mouse_up(pop0.sv_box.right() - 2, pop0.sv_box.y + 2, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(sv_act.kind, ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged);
        ASSERT_GT(ms.custom_colors()[0]->g, uint8_t{220});

        // Re-apply Royal Purple swatch so downstream summary assertions ("Purple + Coral") match cleanly!
        ASSERT_TRUE(ms.on_mouse_down(pop0.swatches[0].x + 8, pop0.swatches[0].y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto sw0_again = ms.on_mouse_up(pop0.swatches[0].x + 8, pop0.swatches[0].y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(sw0_again.kind, ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged);
        ASSERT_EQ(ms.custom_colors()[0]->r, uint8_t{0x9B});
        ASSERT_EQ(ms.custom_colors()[0]->g, uint8_t{0x59});
        ASSERT_EQ(ms.custom_colors()[0]->b, uint8_t{0xB6});

        // Switch directly to Seat 1 (Red) popover, focus hex field, type Coral (#FF8866) + Enter.
        const auto& p1 = lay.seat_palette_btns[1];
        ASSERT_TRUE(ms.on_mouse_down(p1.x + p1.w / 2, p1.y + p1.h / 2, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(p1.x + p1.w / 2, p1.y + p1.h / 2, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(ms.color_popover_seat(), 1);
        const auto pop1 = ms.compute_color_popover_layout(lay, 1);
        ASSERT_TRUE(ms.on_mouse_down(pop1.hex_input.x + 10, pop1.hex_input.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(pop1.hex_input.x + 10, pop1.hex_input.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_color_hex_focused());
        ms.on_text("#ff8866");
        const auto hex_act = ms.on_key(SDLK_RETURN, 0, false);
        ASSERT_EQ(hex_act.kind, ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged);
        ASSERT_TRUE(ms.custom_colors()[1].has_value());
        ASSERT_EQ(ms.custom_colors()[1]->r, uint8_t{0xFF});
        ASSERT_EQ(ms.custom_colors()[1]->g, uint8_t{0x88});
        ASSERT_EQ(ms.custom_colors()[1]->b, uint8_t{0x66});

        // Live recoloring: dynamic colony name ("Coral"), Team 1 badge ("P + C"), and dynamic summary strip update immediately!
        rec.clear();
        ms.render(rec, dummy_archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("Coral"));
        ASSERT_TRUE(rec.has_text("P + C"));
        ASSERT_TRUE(rec.has_text("2v1v1 active: Team 1 (Purple + Coral) vs Blue vs Black"));

        // Ctrl+V clipboard paste applies Cyan (#06B6D4) cleanly and syncs HSV hue (~189 deg).
        ms.set_clipboard_getter([]() { return std::string("06b6d4"); });
        ASSERT_TRUE(ms.on_mouse_down(pop1.hex_input.x + 10, pop1.hex_input.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(pop1.hex_input.x + 10, pop1.hex_input.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        const auto paste_act = ms.on_key(SDLK_v, KMOD_CTRL, false);
        ASSERT_EQ(paste_act.kind, ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged);
        ASSERT_EQ(ms.custom_colors()[1]->r, uint8_t{0x06});
        ASSERT_EQ(ms.custom_colors()[1]->g, uint8_t{0xB6});
        ASSERT_EQ(ms.custom_colors()[1]->b, uint8_t{0xD4});
        ASSERT_GT(ms.color_picker_hue(), 175.0f);
        ASSERT_LT(ms.color_picker_hue(), 205.0f);
        ASSERT_GT(ms.color_picker_sat(), 0.90f);

        // Reset to Red clears override, emits CustomColorsChanged, and closes popover.
        ASSERT_TRUE(ms.on_mouse_down(pop1.btn_reset.x + 12, pop1.btn_reset.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto rst_act = ms.on_mouse_up(pop1.btn_reset.x + 12, pop1.btn_reset.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(rst_act.kind, ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged);
        ASSERT_FALSE(ms.custom_colors()[1].has_value());
        ASSERT_FALSE(ms.is_color_popover_open());

        // Esc closes popover without emitting Back; click-outside closes popover without clicking controls underneath.
        ASSERT_TRUE(ms.on_mouse_down(p0.x + p0.w / 2, p0.y + p0.h / 2, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(p0.x + p0.w / 2, p0.y + p0.h / 2, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_color_popover_open());
        const auto esc_act = ms.on_key(SDLK_ESCAPE, 0, false);
        ASSERT_EQ(esc_act.kind, ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_FALSE(ms.is_color_popover_open());

        ASSERT_TRUE(ms.on_mouse_down(p0.x + p0.w / 2, p0.y + p0.h / 2, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(p0.x + p0.w / 2, p0.y + p0.h / 2, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_color_popover_open());
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_start.x + 12, lay.btn_start.y + 12, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_FALSE(ms.is_color_popover_open());
        ASSERT_EQ(ms.on_mouse_up(lay.btn_start.x + 12, lay.btn_start.y + 12, SDL_BUTTON_LEFT, 1280, 720).kind,
                  ants::app::ui_3d::MapSelect3DActionKind::None);

        // Non-leader online guest cannot edit custom colors, but still sees host's custom colors rendered.
        ants::app::MapSelectScreen::RoomView guest{};
        guest.networked = true;
        guest.is_host = false;
        guest.leader = false;
        guest.my_seat = 1;
        ms.set_room_view(guest);
        ASSERT_FALSE(ms.can_edit_custom_colors());
        ASSERT_FALSE(ms.on_mouse_down(p0.x + p0.w / 2, p0.y + p0.h / 2, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_FALSE(ms.is_color_popover_open());

        // End-to-end Application wiring: MapSelect3D custom colors propagate live to Renderer + HUD,
        // and offline MoveSeat swaps custom colors cleanly.
        ants::app::ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        cfg.skip_intro = true;
        cfg.local_player_id = 0;
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        app.sync_map_select_3d_settings();

        ants::app::CustomTeamColors picked{};
        picked[0] = ants::assets::ColorRGBA{0x9B, 0x59, 0xB6, 255};
        app.map_select_3d().set_custom_colors(picked);
        ants::app::ui_3d::MapSelect3DAction color_act{};
        color_act.kind = ants::app::ui_3d::MapSelect3DActionKind::CustomColorsChanged;
        color_act.seat = 0;
        app.apply_map_select_3d_action(color_act);

        ASSERT_TRUE(app.renderer().custom_team_colors()[0].has_value());
        ASSERT_EQ(app.renderer().custom_team_colors()[0]->r, uint8_t{0x9B});
        ASSERT_TRUE(app.hud().custom_team_colors()[0].has_value());
        ASSERT_EQ(app.hud().custom_team_colors()[0]->b, uint8_t{0xB6});

        // Swapping Seat 0 -> Seat 2 carries the custom Royal Purple color cleanly to Seat 2.
        ants::app::ui_3d::MapSelect3DAction mv{};
        mv.kind = ants::app::ui_3d::MapSelect3DActionKind::MoveSeat;
        mv.seat = 0;
        mv.value = 2;
        app.apply_map_select_3d_action(mv);
        ASSERT_FALSE(app.renderer().custom_team_colors()[0].has_value());
        ASSERT_TRUE(app.renderer().custom_team_colors()[2].has_value());
        ASSERT_EQ(app.renderer().custom_team_colors()[2]->r, uint8_t{0x9B});
        ASSERT_TRUE(app.hud().custom_team_colors()[2].has_value());
        ASSERT_EQ(app.hud().custom_team_colors()[2]->g, uint8_t{0x59});
    } TEST_END();

    TEST_CASE("MapSelect3D Ambience selector fits all resolutions, selects Rain Storm & Snow Storm, dismisses on Esc, and syncs live to Application") {
        ants::assets::AssetArchive dummy_archive;
        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps");
        ms.enter(false);
        ASSERT_EQ(ms.lighting_preset(), ants::app::render3d::LightingPreset::Day);
        ASSERT_FALSE(ms.is_lighting_menu_open());

        // Fits cleanly above notice_box across 960x540, 1280x720, and 2560x1440 even with 2/2 Teams expanded and 7 presets!
        for (const auto& dim : std::array<std::pair<int32_t, int32_t>, 3>{{{960, 540}, {1280, 720}, {2560, 1440}}}) {
            const auto l = ants::app::ui_3d::MapSelect3DLayout::compute(dim.first, dim.second, true, true, true);
            ASSERT_GT(l.rule_lighting_row.h, 0);
            ASSERT_EQ(l.rule_lighting_row.y, l.rule_fog_row.bottom() + 4);
            ASSERT_LE(l.rule_lighting_row.bottom(), l.notice_box.y);
            ASSERT_GT(l.btn_lighting.w, 80);
            ASSERT_GT(l.lighting_menu_card.h, 120);
            ASSERT_GE(l.lighting_menu_card.y, 0);
            ASSERT_LE(l.lighting_menu_card.bottom(), dim.second);
            ASSERT_EQ(l.lighting_menu_rows.size(), size_t{7});
            for (size_t i = 0; i < l.lighting_menu_rows.size(); ++i) {
                ASSERT_GE(l.lighting_menu_rows[i].y, l.lighting_menu_card.y);
                ASSERT_LE(l.lighting_menu_rows[i].bottom(), l.lighting_menu_card.bottom());
            }
        }

        // Open Ambience dropdown, verify all 7 presets render including "Rain Storm" and "Snow Storm", then select Rain Storm (index 5) and Snow Storm (index 6).
        const auto lay = ms.current_layout(1280, 720);
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_lighting.x + 12, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_EQ(ms.on_mouse_up(lay.btn_lighting.x + 12, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720).kind,
                  ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_TRUE(ms.is_lighting_menu_open());

        ButtonRecordingRenderer rec;
        ms.render(rec, dummy_archive, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("Ambience"));
        ASSERT_TRUE(rec.has_text("Daylight"));
        ASSERT_TRUE(rec.has_text("Rain Storm"));
        ASSERT_TRUE(rec.has_text("Snow Storm"));

        const auto& storm_row = lay.lighting_menu_rows[5];
        ASSERT_TRUE(ms.on_mouse_down(storm_row.x + 16, storm_row.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto pick = ms.on_mouse_up(storm_row.x + 16, storm_row.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(pick.kind, ants::app::ui_3d::MapSelect3DActionKind::LightingChanged);
        ASSERT_EQ(pick.text, "storm");
        ASSERT_EQ(pick.value, static_cast<uint8_t>(ants::app::render3d::LightingPreset::Storm));
        ASSERT_EQ(ms.lighting_preset(), ants::app::render3d::LightingPreset::Storm);
        ASSERT_FALSE(ms.is_lighting_menu_open());

        // Re-open and select Snow Storm (index 6).
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_lighting.x + 12, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(lay.btn_lighting.x + 12, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_lighting_menu_open());
        const auto& snow_row = lay.lighting_menu_rows[6];
        ASSERT_TRUE(ms.on_mouse_down(snow_row.x + 16, snow_row.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto pick_snow = ms.on_mouse_up(snow_row.x + 16, snow_row.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(pick_snow.kind, ants::app::ui_3d::MapSelect3DActionKind::LightingChanged);
        ASSERT_EQ(pick_snow.text, "snow");
        ASSERT_EQ(pick_snow.value, static_cast<uint8_t>(ants::app::render3d::LightingPreset::Snow));
        ASSERT_EQ(ms.lighting_preset(), ants::app::render3d::LightingPreset::Snow);
        ASSERT_FALSE(ms.is_lighting_menu_open());

        // Re-open and verify Escape dismisses dropdown without leaving MapSelect.
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_lighting.x + 12, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        (void)ms.on_mouse_up(lay.btn_lighting.x + 12, lay.btn_lighting.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_lighting_menu_open());
        const auto esc = ms.on_key(SDLK_ESCAPE, 0, false);
        ASSERT_EQ(esc.kind, ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_FALSE(ms.is_lighting_menu_open());

        // End-to-end Application wiring: LightingChanged updates Renderer lighting preset live for both Storm and Snow.
        ants::app::ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        cfg.skip_intro = true;
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        app.sync_map_select_3d_settings();
        ASSERT_EQ(app.renderer().lighting_preset_3d(), ants::app::render3d::LightingPreset::Day);
        ants::app::ui_3d::MapSelect3DAction light_act{};
        light_act.kind = ants::app::ui_3d::MapSelect3DActionKind::LightingChanged;
        light_act.value = static_cast<uint8_t>(ants::app::render3d::LightingPreset::Storm);
        light_act.text = "storm";
        app.apply_map_select_3d_action(light_act);
        ASSERT_EQ(app.renderer().lighting_preset_3d(), ants::app::render3d::LightingPreset::Storm);
        light_act.value = static_cast<uint8_t>(ants::app::render3d::LightingPreset::Snow);
        light_act.text = "snow";
        app.apply_map_select_3d_action(light_act);
        ASSERT_EQ(app.renderer().lighting_preset_3d(), ants::app::render3d::LightingPreset::Snow);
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

        // Also capture MapSelect3D in Teams mode + Custom Colony Colors + Green Colony Color popover (Preview 7).
        ants::assets::AssetArchive dummy_arc;
        ants::app::ui_3d::MapSelect3D ms_p7;
        ms_p7.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps");
        ms_p7.enter(false);
        ms_p7.set_local_seat(0);
        ms_p7.set_player_name("Player");
        ms_p7.set_seat_choices({ants::app::SeatChoice::Empty, ants::app::SeatChoice::Hard,
                                ants::app::SeatChoice::Hard, ants::app::SeatChoice::Hard});
        ants::app::CustomTeamColors p7_colors{};
        p7_colors[0] = ants::assets::ColorRGBA{0x9B, 0x59, 0xB6, 255};  // Royal Purple
        p7_colors[1] = ants::assets::ColorRGBA{0xFF, 0x88, 0x66, 255};  // Coral
        ms_p7.set_custom_colors(p7_colors);
        ms_p7.set_seat_teams(ants::sim::pack_single_pair(0, 1));
        const auto lay_p7 = ms_p7.current_layout(960, 540);
        const auto& pal0 = lay_p7.seat_palette_btns[0];
        ms_p7.on_mouse_down(pal0.x + pal0.w / 2, pal0.y + pal0.h / 2, SDL_BUTTON_LEFT, 960, 540);
        (void)ms_p7.on_mouse_up(pal0.x + pal0.w / 2, pal0.y + pal0.h / 2, SDL_BUTTON_LEFT, 960, 540);
        renderer.begin_frame();
        const bool live_bg_p7 = backdrop.render(renderer, 960, 540);
        ASSERT_TRUE(live_bg_p7);
        ms_p7.render(renderer, dummy_arc, 960, 540, live_bg_p7);
        renderer.request_screenshot(dump_dir + "/real_3d_map_select_teams_colors.png");
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
    }

    // Live OpenGL BlendMode::Add & draw_soft_particle verification: additive GlowOrb strictly brightens underlying dark pixels.
    if (renderer.backend() != nullptr) {
        int32_t ow = 0;
        int32_t oh = 0;
        renderer.get_output_size(ow, oh);
        if (ow > 0 && oh > 0) {
            renderer.begin_frame();
            renderer.fill_rect(0, 0, 960, 540, {48, 52, 60, 255});
            renderer.draw_soft_particle(480.0f, 270.0f, 24.0f, 24.0f, {255, 226, 138, 220},
                                        ants::app::ParticleSprite::GlowOrb, true);
            renderer.draw_soft_particle(400.0f, 270.0f, 12.0f, 12.0f, {158, 110, 66, 220},
                                        ants::app::ParticleSprite::SoftPebble, false);
            std::vector<uint8_t> px(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u, 0u);
            ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, px.data(), ow * 4));
            const size_t center_idx = (static_cast<size_t>(oh / 2) * static_cast<size_t>(ow) +
                                       static_cast<size_t>(ow / 2)) * 4u;
            const size_t bg_idx = (static_cast<size_t>(oh / 8) * static_cast<size_t>(ow) +
                                   static_cast<size_t>(ow / 8)) * 4u;
            ASSERT_GT(px[center_idx + 0u], static_cast<uint8_t>(px[bg_idx + 0u] + 120u));
            ASSERT_GT(px[center_idx + 1u], static_cast<uint8_t>(px[bg_idx + 1u] + 100u));
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        }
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
        renderer.render_software_cursor(ants::app::CursorType::Normal, 300, 200, 0u);
        renderer.render_software_cursor(ants::app::CursorType::Attack, 340, 200, 0u);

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
