// Unit & live SDL2 OpenGL 3.3 Core verification for 3D-first instant startup, the branded "ANTS" Start Menu,
// 3-column dark-glass Map Selection + Room Chat, smooth cubic-eased transitions, and the ~1.1 s opening zoom-in
// camera fly-in (including immediate click/wheel/key interruption and 0-regression 2D headless paths).

#include "ants_app/application.hpp"
#include "ants_app/chat_rate_limiter.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/hub_chat_panel_3d.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/lobby_directory.hpp"
#include "ants_app/map_preview.hpp"
#include "ants_app/map_select_3d.hpp"
#include "ants_app/menu_backdrop_3d.hpp"
#include "ants_app/online_lobbies_3d.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render3d/start_backdrop_mood.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/start_menu_3d.hpp"
#include "ants_app/ui_transition.hpp"
#include "ants_app/version.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <string>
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
    const char* drv = std::getenv("SDL_VIDEODRIVER");
    return drv != nullptr && std::strcmp(drv, "dummy") == 0;
}

uint32_t g_fake_clock_ms = 2000u;
uint32_t fake_clock_ms() { return g_fake_clock_ms; }

ants::app::ApplicationConfig parse_cli(std::vector<std::string> args) {
    std::vector<std::string> full = {"ants"};
    full.insert(full.end(), args.begin(), args.end());
    std::vector<char*> ptrs;
    for (std::string& s : full) ptrs.push_back(s.data());
    ptrs.push_back(nullptr);
    return ants::app::Application::parse_arguments(static_cast<int>(full.size()), ptrs.data());
}

bool load_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamsize sz = in.tellg();
    if (sz <= 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), sz));
}

/// Writes a minimal valid version-9 Extended LVL header (512x512) for catalog discovery testing.
bool write_synthetic_extended_lvl(const std::string& path, uint32_t cols, uint32_t rows, const std::string& desc) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    auto put_u16 = [&](uint16_t v) {
        uint8_t b[2] = {static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>((v >> 8) & 0xFFu)};
        out.write(reinterpret_cast<const char*>(b), 2);
    };
    auto put_u32 = [&](uint32_t v) {
        uint8_t b[4] = {static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>((v >> 8) & 0xFFu),
                        static_cast<uint8_t>((v >> 16) & 0xFFu), static_cast<uint8_t>((v >> 24) & 0xFFu)};
        out.write(reinterpret_cast<const char*>(b), 4);
    };
    put_u32(ants::assets::LVL_EXTENDED_VERSION);  // version 9
    put_u32(ants::assets::LVL_GAME_MODE_STANDARD);
    put_u16(15u);                                 // default_minutes
    put_u32(0u);                                  // format_flags
    put_u16(ants::assets::LVL_RULES_EXTENDED);    // rules
    put_u16(static_cast<uint16_t>(desc.size()));
    out.write(desc.data(), static_cast<std::streamsize>(desc.size()));
    put_u16(0u);                                  // tile_type_count = 0 -> 1 dictionary entry
    char entry[11] = "grass";
    out.write(entry, 11);
    put_u32(rows);
    put_u32(cols);
    return static_cast<bool>(out);
}

/// Recording IRenderer for inspecting drawn texts, PNG draws, and rects without needing a window.
class RecordingRenderer final : public ants::app::IRenderer {
public:
    struct PngCall {
        std::string path;
        int32_t dx{0}, dy{0}, dw{0}, dh{0};
        int32_t sx{0}, sy{0}, sw{0}, sh{0};
    };

    struct RectCall {
        int32_t x{0}, y{0}, w{0}, h{0};
        ants::assets::ColorRGBA color{};
        int32_t origin_x{0};
        int32_t alpha_scale{255};
    };

    struct RgbaImageCall {
        int32_t x{0}, y{0}, w{0}, h{0};
        std::vector<uint8_t> rgba;
    };

    struct SoftParticleCall {
        float cx{0.0f}, cy{0.0f}, rx{0.0f}, ry{0.0f};
        ants::assets::ColorRGBA color{};
        ants::app::ParticleSprite sprite{ants::app::ParticleSprite::GlowOrb};
        bool additive{false};
        int32_t origin_x{0};
        int32_t alpha_scale{255};
    };

    std::vector<std::string> texts;
    std::vector<PngCall> pngs;
    std::vector<RectCall> small_rects;
    std::vector<SoftParticleCall> soft_particles;
    std::vector<RgbaImageCall> rgba_images;
    int rect_fills{0};
    int last_origin_x{0};
    int last_alpha{255};

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void set_origin(int32_t x, int32_t) override { last_origin_x = x; }
    void set_alpha_scale(int32_t a) override { last_alpha = a; }
    void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA c) override {
        ++rect_fills;
        if (w > 0 && h > 0 && w <= 3 && h <= 3) {
            small_rects.push_back(RectCall{x, y, w, h, c, last_origin_x, last_alpha});
        }
    }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void draw_soft_particle(float cx, float cy, float rx, float ry,
                            ants::assets::ColorRGBA c,
                            ants::app::ParticleSprite sprite,
                            bool additive) override {
        soft_particles.push_back(SoftParticleCall{cx, cy, rx, ry, c, sprite, additive, last_origin_x, last_alpha});
    }
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA) override { texts.push_back(text); }
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize) override {
        texts.push_back(text);
    }
    void draw_text_squeezed(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize, int32_t) override {
        texts.push_back(text);
    }
    void set_hud_team(uint8_t) override {}
    void draw_rgba_image(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba) override {
        RgbaImageCall call{x, y, w, h, {}};
        if (rgba != nullptr && w > 0 && h > 0) {
            const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
            call.rgba.assign(rgba, rgba + n);
        }
        rgba_images.push_back(std::move(call));
    }
    bool query_png_size(const std::string& path, int32_t& out_w, int32_t& out_h) override {
        if (path.find("ants_logo.png") != std::string::npos) {
            out_w = 1024; out_h = 380; return true;
        }
        return false;
    }
    bool draw_png_file(const std::string& path, int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                       int32_t sx, int32_t sy, int32_t sw, int32_t sh) override {
        pngs.push_back(PngCall{path, dx, dy, dw, dh, sx, sy, sw, sh});
        return true;
    }

    bool has_text(const std::string& exact) const {
        for (const auto& t : texts) if (t == exact) return true;
        return false;
    }
    bool has_text_substr(const std::string& needle) const {
        for (const auto& t : texts) if (t.find(needle) != std::string::npos) return true;
        return false;
    }
    void clear() {
        texts.clear();
        pngs.clear();
        small_rects.clear();
        soft_particles.clear();
        rgba_images.clear();
        rect_fills = 0;
    }
};

}  // namespace

void run_start_menu_button_3d_tests(int& test_count, int& assert_count, int& test_failures);
void capture_start_menu_hover_gl(ants::app::Renderer& renderer,
                                 ants::app::ui_3d::MenuBackdrop3D& backdrop,
                                 const std::string& dump_dir,
                                 int& assert_count,
                                 int& test_failures);

int main(int argc, char* argv[]) {
    bool require_gl = false;
    std::string dump_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--require-gl") == 0) {
            require_gl = true;
        } else if ((std::strcmp(argv[i], "--capture-dir") == 0 || std::strcmp(argv[i], "--dump-dir") == 0) &&
                   i + 1 < argc) {
            dump_dir = argv[++i];
        }
    }

    std::cout << "=== test_ui_screens_3d ===\n";

    // 1. Unconditional 3D CLI defaults vs --headless and retired --view 2d
    TEST_CASE("Plain CLI unconditionally defaults to 3D mode + Start Menu, --headless disables GL, and --view 2d is rejected") {
        const auto plain = parse_cli({});
#if !defined(__EMSCRIPTEN__)
        ASSERT_TRUE(plain.gl_backend);
        ASSERT_TRUE(plain.start_menu);
        ASSERT_FALSE(plain.headless);
        ASSERT_TRUE(plain.startup_error.empty());
#endif
        const auto hl = parse_cli({"--headless"});
        ASSERT_FALSE(hl.gl_backend);
        ASSERT_TRUE(hl.headless);
        ASSERT_TRUE(hl.startup_error.empty());

        const auto v2 = parse_cli({"--view", "2d"});
        ASSERT_FALSE(v2.startup_error.empty());

        const ants::app::ApplicationConfig manual{};
        ASSERT_TRUE(manual.gl_backend);
    } TEST_END();

    // 2. Reimagined 3D Logo Asset & Live 3D Fly-Over Backdrop Math
    TEST_CASE("Reimagined 3D ants_logo.png decodes cleanly, fake hero_backdrop.png is absent, and FlyoverCamera3D projects cleanly") {
        std::error_code ec;
        ASSERT_FALSE(std::filesystem::exists("assets/ui_3d/hero_backdrop.png", ec));

        std::vector<uint8_t> logo_bytes;
        ASSERT_TRUE(load_file_bytes("assets/ui_3d/ants_logo.png", logo_bytes));
        ants::app::DecodedImage logo_img;
        ASSERT_TRUE(ants::app::decode_png_rgba(logo_bytes.data(), logo_bytes.size(), logo_img));
        ASSERT_GT(logo_img.width, 400);
        ASSERT_GT(logo_img.height, 140);
        // All 4 corners of transparent 3D emblem must be fully transparent (alpha == 0).
        const size_t lw = static_cast<size_t>(logo_img.width);
        const size_t lh = static_cast<size_t>(logo_img.height);
        ASSERT_EQ(logo_img.rgba[3u], uint8_t{0});
        ASSERT_EQ(logo_img.rgba[(lw - 1u) * 4u + 3u], uint8_t{0});
        ASSERT_EQ(logo_img.rgba[(lh - 1u) * lw * 4u + 3u], uint8_t{0});
        ASSERT_EQ(logo_img.rgba[(lh * lw - 1u) * 4u + 3u], uint8_t{0});
        size_t opaque = 0;
        for (size_t i = 3; i < logo_img.rgba.size(); i += 4) {
            if (logo_img.rgba[i] > 200u) ++opaque;
        }
        ASSERT_GT(opaque, 25000u);

        // Perspective FlyoverCamera3D projects its look-at target cleanly to NDC (0, 0).
        ants::app::render3d::FlyoverCamera3D fly{};
        fly.active = true;
        fly.eye[0] = 34.0f; fly.eye[1] = 7.6f; fly.eye[2] = 42.0f;
        fly.target[0] = 30.0f; fly.target[1] = 0.25f; fly.target[2] = 29.0f;
        const auto frame = ants::app::render3d::build_flyover_frame(fly, 16.0f / 9.0f);
        const auto& m = frame.view_proj;
        const float tx = fly.target[0], ty = fly.target[1], tz = fly.target[2];
        const float cx = m[0] * tx + m[4] * ty + m[8] * tz + m[12];
        const float cy = m[1] * tx + m[5] * ty + m[9] * tz + m[13];
        const float cz = m[2] * tx + m[6] * ty + m[10] * tz + m[14];
        const float cw = m[3] * tx + m[7] * ty + m[11] * tz + m[15];
        ASSERT_GT(cw, 1.0f);
        ASSERT_NEAR(cx / cw, 0.0f, 1e-4f);
        ASSERT_NEAR(cy / cw, 0.0f, 1e-4f);
        ASSERT_GT(cz / cw, -1.0f);
        ASSERT_LT(cz / cw, 1.0f);

        // Isolated MenuBackdrop3D pre-warms a lively 4-bot skirmish on TREASURE.LVL without touching real match state.
        ants::app::ui_3d::MenuBackdrop3D backdrop;
        ASSERT_TRUE(backdrop.activate(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL",
                                      ants::app::ui_3d::MenuBackdrop3D::Mode::StartMenu));
        ASSERT_TRUE(backdrop.is_active());
        ASSERT_TRUE(backdrop.bots_running());
        ASSERT_GE(backdrop.current_tick(), uint64_t{100});
        ASSERT_GT(backdrop.world_state().ants.size(), size_t{12});
        const auto cam0 = backdrop.current_flyover_camera();
        ASSERT_TRUE(cam0.active);
        ASSERT_GT(cam0.eye[1], 4.5f);
        backdrop.update(0.10f);
        backdrop.update(0.10f);
        ASSERT_GT(backdrop.current_tick(), uint64_t{150});
        const auto cam1 = backdrop.current_flyover_camera();
        ASSERT_GT(std::fabs(cam1.eye[0] - cam0.eye[0]) + std::fabs(cam1.eye[2] - cam0.eye[2]), 1e-4f);
        backdrop.deactivate();
        ASSERT_FALSE(backdrop.is_active());
    } TEST_END();

    // 2b. Start-Screen-only diurnal sky mood math, timelapse randomization, isolation, CLI, and GLSL ES 300 es preprocess
    TEST_CASE("StartBackdropMood diurnal cycle, StartMenu-only isolation, timelapse randomization, CLI, and GLSL ES 300 es checks") {
        using namespace ants::app::render3d;

        // Phase wrapping & edge cases
        ASSERT_NEAR(wrap_start_backdrop_phase(0.0f), 0.0f, 1e-6f);
        ASSERT_NEAR(wrap_start_backdrop_phase(1.0f), 0.0f, 1e-6f);
        ASSERT_NEAR(wrap_start_backdrop_phase(-0.25f), 0.75f, 1e-5f);
        ASSERT_NEAR(wrap_start_backdrop_phase(2.35f), 0.35f, 1e-5f);
        ASSERT_NEAR(wrap_start_backdrop_phase(std::numeric_limits<float>::quiet_NaN()), 0.0f, 1e-6f);
        ASSERT_NEAR(wrap_start_backdrop_phase(std::numeric_limits<float>::infinity()), 0.0f, 1e-6f);

        // Cyclic continuity, unit directions, non-negative finite colors, and no pitch-black night across 360 samples
        auto vec3_len = [](const float v[3]) {
            return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        };
        const StartBackdropMood m_start = evaluate_start_backdrop_mood(0.0f);
        StartBackdropMood prev = m_start;
        for (int i = 1; i <= 360; ++i) {
            const float ph = static_cast<float>(i) / 360.0f;
            const StartBackdropMood cur = evaluate_start_backdrop_mood(ph);
            ASSERT_NEAR(vec3_len(cur.terrain.key_dir), 1.0f, 1e-4f);
            ASSERT_NEAR(vec3_len(cur.terrain.fill_dir), 1.0f, 1e-4f);
            ASSERT_NEAR(vec3_len(cur.rim_dir), 1.0f, 1e-4f);
            ASSERT_NEAR(vec3_len(cur.sun_dir), 1.0f, 1e-4f);
            ASSERT_GT(cur.terrain.key_dir[1], 0.25f);      // Sun/glow always casts coherent ground lighting
            ASSERT_GT(cur.terrain.key_color[0], 2.0f);     // Never pitch-black night
            for (int c = 0; c < 3; ++c) {
                ASSERT_TRUE(std::isfinite(cur.sky_zenith[c]) && cur.sky_zenith[c] >= 0.0f);
                ASSERT_TRUE(std::isfinite(cur.sky_mid[c]) && cur.sky_mid[c] >= 0.0f);
                ASSERT_TRUE(std::isfinite(cur.horizon_cool[c]) && cur.horizon_cool[c] >= 0.0f);
                ASSERT_TRUE(std::isfinite(cur.horizon_warm[c]) && cur.horizon_warm[c] >= 0.0f);
                ASSERT_TRUE(std::isfinite(cur.fog_color_srgb[c]) && cur.fog_color_srgb[c] >= 0.0f && cur.fog_color_srgb[c] <= 1.0f);
                ASSERT_LT(std::fabs(cur.sky_zenith[c] - prev.sky_zenith[c]), 0.08f);
                ASSERT_LT(std::fabs(cur.horizon_warm[c] - prev.horizon_warm[c]), 0.14f);
                ASSERT_LT(std::fabs(cur.fog_color_srgb[c] - prev.fog_color_srgb[c]), 0.06f);
            }
            for (int k = 0; k < 4; ++k) {
                ASSERT_TRUE(std::isfinite(cur.atmosphere_params[k]) && cur.atmosphere_params[k] >= 0.0f);
            }
            prev = cur;
        }
        // Seamless cyclic wrap at 1.0 -> 0.0
        for (int c = 0; c < 3; ++c) {
            ASSERT_NEAR(prev.sky_zenith[c], m_start.sky_zenith[c], 1e-5f);
            ASSERT_NEAR(prev.fog_color_srgb[c], m_start.fog_color_srgb[c], 1e-5f);
        }

        // Canonical moods reflect approved Bright Day, Golden Sunset, Twilight Dusk, and Warm Dawn signatures
        const StartBackdropMood m_day = evaluate_start_backdrop_mood(kStartBackdropPhaseDay);
        const StartBackdropMood m_sunset = evaluate_start_backdrop_mood(kStartBackdropPhaseSunset);
        const StartBackdropMood m_twilight = evaluate_start_backdrop_mood(kStartBackdropPhaseTwilight);
        const StartBackdropMood m_dawn = evaluate_start_backdrop_mood(kStartBackdropPhaseDawn);
        ASSERT_GT(m_day.sky_zenith[2], m_day.sky_zenith[0] * 3.0f);
        ASSERT_GT(m_day.sun_dir[1], 0.22f);
        ASSERT_NEAR(m_day.atmosphere_params[1], 0.0f, 1e-4f);       // No daytime city lights
        ASSERT_NEAR(m_day.atmosphere_params[2], 0.0f, 1e-4f);       // No daytime stars
        ASSERT_GT(m_sunset.horizon_warm[0], m_sunset.horizon_warm[2] * 3.0f);
        ASSERT_GT(m_sunset.terrain.key_color[0], m_sunset.terrain.key_color[2] * 2.5f);
        ASSERT_LT(m_sunset.sun_dir[1], m_day.sun_dir[1]);
        ASSERT_NEAR(m_twilight.atmosphere_params[0], 0.0f, 1e-4f);  // Horizon afterglow only in Twilight
        ASSERT_GE(m_twilight.atmosphere_params[1], 0.95f);          // Warm glowing city windows
        ASSERT_GE(m_twilight.atmosphere_params[2], 0.95f);          // Upper-sky stars
        ASSERT_GT(m_dawn.atmosphere_params[0], 0.80f);

        // Strict isolation: StartMenu enables start_backdrop; OnlineLobbies, MapSelect, and default FlyoverCamera3D disable it
        const FlyoverCamera3D default_fly{};
        ASSERT_FALSE(default_fly.active);
        ASSERT_FALSE(default_fly.start_backdrop.enabled);

        const std::string treasure_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";
        ants::app::ui_3d::MenuBackdrop3D backdrop;

        // Randomized starting phase on fresh StartMenu activations
        std::set<int> random_buckets;
        for (int trial = 0; trial < 8; ++trial) {
            backdrop.deactivate();
            ASSERT_TRUE(backdrop.activate(treasure_path, ants::app::ui_3d::MenuBackdrop3D::Mode::StartMenu));
            const float p = backdrop.diurnal_phase();
            ASSERT_GE(p, 0.0f);
            ASSERT_LT(p, 1.0f);
            random_buckets.insert(static_cast<int>(p * 1000.0f));
        }
        ASSERT_GT(random_buckets.size(), size_t{2});

        // Deterministic unlocked start phase advances continuously like a timelapse (~135s full loop)
        backdrop.set_diurnal_phase(0.99f, false);
        ASSERT_FALSE(backdrop.diurnal_phase_locked());
        const auto cam_start = backdrop.current_flyover_camera();
        ASSERT_TRUE(cam_start.start_backdrop.enabled);
        ASSERT_NEAR(cam_start.start_backdrop.diurnal_phase, 0.99f, 1e-5f);
        for (int s = 0; s < 30; ++s) backdrop.update(0.10f);  // +3.0 s -> wraps past 1.0 into ~0.012
        ASSERT_LT(backdrop.diurnal_phase(), 0.10f);
        ASSERT_GT(backdrop.diurnal_phase(), 0.005f);

        // Locked deterministic override freezes diurnal phase while still orbiting camera
        backdrop.set_diurnal_phase(kStartBackdropPhaseTwilight, true);
        ASSERT_TRUE(backdrop.diurnal_phase_locked());
        backdrop.update(0.10f);
        ASSERT_NEAR(backdrop.diurnal_phase(), kStartBackdropPhaseTwilight, 1e-6f);

        // OnlineLobbies and MapSelect MUST disable start_backdrop and never mutate diurnal phase
        backdrop.clear_diurnal_phase_lock();
        backdrop.set_diurnal_phase(kStartBackdropPhaseSunset, false);
        backdrop.activate(treasure_path, ants::app::ui_3d::MenuBackdrop3D::Mode::OnlineLobbies);
        const auto cam_lobbies = backdrop.current_flyover_camera();
        ASSERT_TRUE(cam_lobbies.active);
        ASSERT_FALSE(cam_lobbies.start_backdrop.enabled);
        backdrop.update(0.10f);
        ASSERT_NEAR(backdrop.diurnal_phase(), kStartBackdropPhaseSunset, 1e-6f);

        backdrop.set_mode(ants::app::ui_3d::MenuBackdrop3D::Mode::MapSelect);
        const auto cam_select = backdrop.current_flyover_camera();
        ASSERT_TRUE(cam_select.active);
        ASSERT_FALSE(cam_select.start_backdrop.enabled);
        backdrop.update(0.10f);
        ASSERT_NEAR(backdrop.diurnal_phase(), kStartBackdropPhaseSunset, 1e-6f);
        backdrop.deactivate();

        // CLI --start-sky-phase parsing & validation
        const auto cli_ok = parse_cli({"--start-menu", "--start-sky-phase", "0.40"});
        ASSERT_TRUE(cli_ok.startup_error.empty());
        ASSERT_TRUE(cli_ok.start_sky_phase_given);
        ASSERT_NEAR(cli_ok.start_sky_phase, 0.40f, 1e-5f);
        const auto cli_oob = parse_cli({"--start-sky-phase", "1.5"});
        ASSERT_FALSE(cli_oob.startup_error.empty());
        const auto cli_bad = parse_cli({"--start-sky-phase", "dusk"});
        ASSERT_FALSE(cli_bad.startup_error.empty());
        const auto cli_missing = parse_cli({"--start-sky-phase"});
        ASSERT_FALSE(cli_missing.startup_error.empty());

        // GLSL 330 Core & WebGL2 GLSL ES 300 es preprocessing checks on real Start Menu sky shaders
        const std::string vs_es = preprocess_glsl(Renderer3D::start_backdrop_sky_vs_source(), ShaderStage::Vertex, true);
        const std::string fs_es = preprocess_glsl(Renderer3D::start_backdrop_sky_fs_source(), ShaderStage::Fragment, true);
        const std::string fs_gl = preprocess_glsl(Renderer3D::start_backdrop_sky_fs_source(), ShaderStage::Fragment, false);
        ASSERT_TRUE(vs_es.rfind("#version 300 es\n", 0) == 0);
        ASSERT_TRUE(fs_es.rfind("#version 300 es\n", 0) == 0);
        ASSERT_TRUE(fs_gl.rfind("#version 330 core\n", 0) == 0);
        ASSERT_TRUE(fs_es.find("precision highp float;") != std::string::npos);
        ASSERT_TRUE(fs_es.find("#define ANTS_WEBGL 1") != std::string::npos);
        ASSERT_TRUE(fs_es.find("#ifndef ANTS_WEBGL") != std::string::npos);
        ASSERT_TRUE(fs_es.find("gl_FragColor") == std::string::npos);
        ASSERT_TRUE(fs_es.find("texture2D") == std::string::npos);
        ASSERT_EQ(fs_es.find("#version", 16u), std::string::npos);
    } TEST_END();

    // 3. Branded 3D Start Menu (actions, Rejoin, hover glow, NO "3D Remake")
    TEST_CASE("StartMenu3D draws clean ANTS logo, dark-glass button stack, optional Rejoin, and sub-panels") {
        ants::app::StartMenu base;
        base.set_wide_layout(true);
        ants::app::ui_3d::StartMenu3D ui;
        ui.set_version_text(std::string(ants::VERSION_STRING));
        ui.enter(base, true);
        ASSERT_TRUE(ui.transition().active());

        // Advance past ~280 ms transition + settle timer
        for (int i = 0; i < 24; ++i) {
            ui.update(0.020f, base);
            base.update(0.020f);
        }
        ASSERT_FALSE(ui.transition().active());

        RecordingRenderer rec;
        ui.render(rec, 960, 540, base, true);
        ASSERT_TRUE(rec.has_text("Play Offline"));
        ASSERT_TRUE(rec.has_text("Host Online"));
        ASSERT_TRUE(rec.has_text("Join with Code"));
        ASSERT_TRUE(rec.has_text("Options"));
        ASSERT_TRUE(rec.has_text("Quit"));
        ASSERT_FALSE(rec.has_text_substr("3D Remake"));
        ASSERT_FALSE(rec.has_text_substr("2D Classic"));
        ASSERT_GE(rec.pngs.size(), size_t{11});  // logo + 5 sculpted button plaques + 5 carved icons (+ hover crossfade)
        ASSERT_TRUE(rec.pngs[0].path.find("ants_logo.png") != std::string::npos);
        // Logo must preserve natural aspect ratio (1024x380 -> ~2.69:1) without stretching!
        ASSERT_NEAR(static_cast<double>(rec.pngs[0].dw) / static_cast<double>(std::max(1, rec.pngs[0].dh)),
                    1024.0 / 380.0, 0.08);

        // Hover and click Single Player -> EnterSingleMapSelect
        ants::app::LayoutRect logo{}, notice{}, ver{};
        std::vector<ants::app::ui_3d::MainButtonLayout> buttons;
        ui.compute_main_layout(960, 540, base, logo, buttons, notice, ver);
        ASSERT_EQ(buttons.size(), size_t{6});
        ASSERT_TRUE(buttons[0].primary);
        const auto sp_r = buttons[0].rect;
        ui.on_mouse_move(sp_r.x + 12, sp_r.y + 12, 960, 540, base);
        ui.update(0.15f, base);
        ASSERT_GT(ui.hover_glow(ants::app::ui_3d::MainButtonId::SinglePlayer), 0.5f);
        ASSERT_TRUE(ui.on_mouse_down(sp_r.x + 12, sp_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base));
        const auto sp_act = ui.on_mouse_up(sp_r.x + 12, sp_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base);
        ASSERT_EQ(sp_act, ants::app::ui_3d::StartMenuAction::EnterSingleMapSelect);

        // Click Interactive Tutorial (directly below Play Offline) -> StartTutorial
        ASSERT_EQ(buttons[1].id, ants::app::ui_3d::MainButtonId::InteractiveTutorial);
        const auto tut_r = buttons[1].rect;
        ASSERT_TRUE(ui.on_mouse_down(tut_r.x + 12, tut_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base));
        ASSERT_EQ(ui.on_mouse_up(tut_r.x + 12, tut_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base),
                  ants::app::ui_3d::StartMenuAction::StartTutorial);

        // Click Options -> OpenOptions
        const auto opt_r = buttons[4].rect;
        ASSERT_TRUE(ui.on_mouse_down(opt_r.x + 12, opt_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base));
        ASSERT_EQ(ui.on_mouse_up(opt_r.x + 12, opt_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base),
                  ants::app::ui_3d::StartMenuAction::OpenOptions);

        // Click Host Online -> opens StartMenu Host sub-panel and triggers smooth transition!
        const auto host_r = buttons[2].rect;
        ASSERT_TRUE(ui.on_mouse_down(host_r.x + 12, host_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base));
        ui.on_mouse_up(host_r.x + 12, host_r.y + 12, SDL_BUTTON_LEFT, 960, 540, base);
        ASSERT_EQ(base.panel(), ants::app::MenuPanel::Host);
        ui.update(0.016f, base);
        ASSERT_TRUE(ui.transition().active());

        // Esc returns from Host sub-panel to Main
        ui.on_key(SDLK_ESCAPE, 0, false, base);
        ASSERT_EQ(base.panel(), ants::app::MenuPanel::Main);

        // Optional Rejoin button appears when RejoinOffer is present
        base.set_rejoin(ants::app::RejoinOffer{"k7m2xq", 0, ants::app::ServerAddress{}});
        ui.compute_main_layout(960, 540, base, logo, buttons, notice, ver);
        ASSERT_EQ(buttons.size(), size_t{7});
        ASSERT_EQ(buttons[0].id, ants::app::ui_3d::MainButtonId::Rejoin);
        ASSERT_TRUE(buttons[0].label.find("k7m 2xq") != std::string::npos);

        base.set_rejoin(ants::app::RejoinOffer{"room-1", 0, ants::app::ServerAddress{}});
        ui.compute_main_layout(960, 540, base, logo, buttons, notice, ver);
        ASSERT_EQ(buttons.at(0).label, std::string("Rejoin (room-1)"));

        // Dynamically clearing a stale Rejoin offer while on Main resets StartMenu3D focus cleanly off Rejoin
        ui.enter(base, false);
        ASSERT_EQ(ui.selected_main(), ants::app::ui_3d::MainButtonId::Rejoin);
        base.set_rejoin(std::nullopt);
        ui.update(0.016f, base);
        ASSERT_EQ(ui.selected_main(), ants::app::ui_3d::MainButtonId::SinglePlayer);
        ui.compute_main_layout(960, 540, base, logo, buttons, notice, ver);
        ASSERT_EQ(buttons.size(), size_t{6});
        ASSERT_EQ(buttons.at(0).id, ants::app::ui_3d::MainButtonId::SinglePlayer);
    } TEST_END();

    // 4. 3-Column Dark-Glass Map Selection + Room Chat + NO 2D Classic toggle
    TEST_CASE("MapSelect3D supports Original/Community/Extended tabs, live search, Room Chat, bots, and ZERO 2D Classic toggle") {
        ants::assets::AssetArchive arc;
        ASSERT_TRUE(arc.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));

        // Create a temporary Extended-Maps dir with a synthetic 512x512 version-9 Extended map
        const std::filesystem::path tmp_ext = std::filesystem::temp_directory_path() / "ants_test_ext_maps";
        std::error_code ec;
        std::filesystem::remove_all(tmp_ext, ec);
        std::filesystem::create_directories(tmp_ext, ec);
        const std::string ext_file = (tmp_ext / "MEGA_COLONY.LVL").string();
        ASSERT_TRUE(write_synthetic_extended_lvl(ext_file, 512u, 512u, "Extended 512x512 test arena"));

        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", "Community-Maps", tmp_ext.string());
        ms.enter(false);

        // All 6 Original maps in classic size order (TINY, SMALL, MEDIUM, GAUNTLET, TREASURE, ISLANDS),
        // 534 Community maps, and our synthetic 512x512 Extended map are discovered!
        const auto& orig = ms.entries_for(ants::app::ui_3d::MapCategory::Original);
        ASSERT_EQ(orig.size(), size_t{6});
        ASSERT_EQ(orig[0].filename, std::string("TINY.LVL"));
        ASSERT_EQ(orig[1].filename, std::string("SMALL.LVL"));
        ASSERT_EQ(orig[2].filename, std::string("MEDIUM.LVL"));
        ASSERT_EQ(orig[3].filename, std::string("GAUNTLET.LVL"));
        ASSERT_EQ(orig[4].filename, std::string("TREASURE.LVL"));
        ASSERT_EQ(orig[5].filename, std::string("ISLANDS.LVL"));
        ASSERT_GE(ms.entries_for(ants::app::ui_3d::MapCategory::Community).size(), size_t{500});
        ASSERT_GE(ms.entries_for(ants::app::ui_3d::MapCategory::Extended).size(), size_t{1});
        ASSERT_TRUE(ms.selected_map_filename() == "TREASURE.LVL");

        // Tab switching & Extended size badge check
        const auto lay = ants::app::ui_3d::MapSelect3DLayout::compute(960, 540);
        ms.on_mouse_down(lay.tab_rects[2].x + 10, lay.tab_rects[2].y + 8, SDL_BUTTON_LEFT, 960, 540);
        ms.on_mouse_up(lay.tab_rects[2].x + 10, lay.tab_rects[2].y + 8, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_EQ(ms.active_category(), ants::app::ui_3d::MapCategory::Extended);
        ASSERT_GE(ms.filtered_count(), size_t{1});
        ASSERT_TRUE(ms.select_by_filename("MEGA_COLONY.LVL"));
        ASSERT_EQ(ms.active_category(), ants::app::ui_3d::MapCategory::Extended);
        ASSERT_EQ(ms.selected_entry()->width, 512u);
        ASSERT_EQ(ms.selected_entry()->height, 512u);

        // Community tab + live search filter
        ms.on_mouse_down(lay.tab_rects[1].x + 10, lay.tab_rects[1].y + 8, SDL_BUTTON_LEFT, 960, 540);
        ms.on_mouse_up(lay.tab_rects[1].x + 10, lay.tab_rects[1].y + 8, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_EQ(ms.active_category(), ants::app::ui_3d::MapCategory::Community);
        const size_t total_comm = ms.filtered_count();
        ms.on_mouse_down(lay.search_box.x + 10, lay.search_box.y + 10, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_TRUE(ms.is_search_focused());
        ms.on_text("Treasure");
        ASSERT_GT(ms.filtered_count(), size_t{0});
        ASSERT_LT(ms.filtered_count(), total_comm);
        ms.on_key(SDLK_ESCAPE, 0, false);  // clears search query
        ASSERT_EQ(ms.filtered_count(), total_comm);

        // Back to Original tab (TREASURE.LVL)
        ms.on_mouse_down(lay.tab_rects[0].x + 10, lay.tab_rects[0].y + 8, SDL_BUTTON_LEFT, 960, 540);
        ms.on_mouse_up(lay.tab_rects[0].x + 10, lay.tab_rects[0].y + 8, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_TRUE(ms.select_by_filename("TREASURE.LVL"));

        // Dedicated ROOM CHAT card: click input, Enter sends & KEEPS focus, empty Enter never fires StartMatch,
        // Send click keeps focus, Esc & outside click unfocus cleanly!
        ms.on_mouse_down(lay.chat_input.x + 12, lay.chat_input.y + 10, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_TRUE(ms.is_chat_focused());
        ms.on_text("Ready for TREASURE!");
        ASSERT_EQ(ms.chat_input_text(), std::string("Ready for TREASURE!"));
        const auto enter_act = ms.on_key(SDLK_RETURN, 0, false);
        ASSERT_EQ(enter_act.kind, ants::app::ui_3d::MapSelect3DActionKind::SendChat);
        ASSERT_EQ(enter_act.text, std::string("Ready for TREASURE!"));
        ASSERT_TRUE(ms.chat_input_text().empty());
        ASSERT_TRUE(ms.is_chat_focused());
        ms.append_local_chat("Player", enter_act.text, 0, false);

        // Consecutive follow-up message with keypad Enter also keeps focus; empty Enter stays focused without StartMatch!
        ms.on_text("Follow-up line!");
        const auto kp_act = ms.on_key(SDLK_KP_ENTER, 0, false);
        ASSERT_EQ(kp_act.kind, ants::app::ui_3d::MapSelect3DActionKind::SendChat);
        ASSERT_EQ(kp_act.text, std::string("Follow-up line!"));
        ASSERT_TRUE(ms.is_chat_focused());
        const auto empty_enter = ms.on_key(SDLK_RETURN, 0, false);
        ASSERT_EQ(empty_enter.kind, ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_TRUE(ms.is_chat_focused());

        // Clicking Send button sends AND keeps cursor focus inside Room Chat!
        ms.on_text("Sent by button");
        ms.on_mouse_down(lay.chat_send.x + 10, lay.chat_send.y + 10, SDL_BUTTON_LEFT, 960, 540);
        const auto chat_act = ms.on_mouse_up(lay.chat_send.x + 10, lay.chat_send.y + 10, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_EQ(chat_act.kind, ants::app::ui_3d::MapSelect3DActionKind::SendChat);
        ASSERT_EQ(chat_act.text, std::string("Sent by button"));
        ASSERT_TRUE(ms.is_chat_focused());

        // Esc unfocuses chat without firing Back; T refocuses chat; clicking outside unfocuses cleanly!
        const auto esc_act = ms.on_key(SDLK_ESCAPE, 0, false);
        ASSERT_EQ(esc_act.kind, ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_FALSE(ms.is_chat_focused());
        ms.on_key(SDLK_t, 0, false);
        ASSERT_TRUE(ms.is_chat_focused());
        ms.on_mouse_down(lay.preview_well.x + 10, lay.preview_well.y + 10, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_FALSE(ms.is_chat_focused());

        // PLAYERS & BOTS: clicking seat 2 cycles Off -> Easy -> Medium -> Hard -> Off
        ms.set_seat_choices({ants::app::SeatChoice::Empty, ants::app::SeatChoice::Medium,
                             ants::app::SeatChoice::Empty, ants::app::SeatChoice::Empty});
        for (int expected = 1; expected <= 4; ++expected) {
            ms.on_mouse_down(lay.seat_rows[2].x + 12, lay.seat_rows[2].y + 10, SDL_BUTTON_LEFT, 960, 540);
            const auto sa = ms.on_mouse_up(lay.seat_rows[2].x + 12, lay.seat_rows[2].y + 10, SDL_BUTTON_LEFT, 960, 540);
            ASSERT_EQ(sa.kind, ants::app::ui_3d::MapSelect3DActionKind::SeatBotChanged);
            ASSERT_EQ(sa.seat, uint8_t{2});
            ASSERT_EQ(sa.value, static_cast<uint8_t>(expected % 4));
        }

        // RULES: Mode (Highest Score | 187 Kills) and Fog of War (On | Off)
        ms.on_mouse_down(lay.btn_mode_187.x + 10, lay.btn_mode_187.y + 10, SDL_BUTTON_LEFT, 960, 540);
        const auto m_act = ms.on_mouse_up(lay.btn_mode_187.x + 10, lay.btn_mode_187.y + 10, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_EQ(m_act.kind, ants::app::ui_3d::MapSelect3DActionKind::ModeChanged);
        ASSERT_EQ(m_act.value, uint8_t{1});

        ms.on_mouse_down(lay.btn_fog_on.x + 10, lay.btn_fog_on.y + 10, SDL_BUTTON_LEFT, 960, 540);
        const auto f_act = ms.on_mouse_up(lay.btn_fog_on.x + 10, lay.btn_fog_on.y + 10, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_EQ(f_act.kind, ants::app::ui_3d::MapSelect3DActionKind::FogChanged);
        ASSERT_FALSE(ms.explored_start());
        ms.on_mouse_down(lay.btn_explored.x + 8, lay.btn_explored.y + 8, SDL_BUTTON_LEFT, 960, 540);
        const auto explored = ms.on_mouse_up(lay.btn_explored.x + 8, lay.btn_explored.y + 8, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_EQ(explored.kind, ants::app::ui_3d::MapSelect3DActionKind::FogChanged);
        ASSERT_TRUE(explored.flag && ms.fog_of_war() && ms.explored_start());
        ASSERT_TRUE(f_act.flag);

        // Render and assert exact owner-approved labels & STRICT absence of "2D Classic" / "Graphics" / "3D Remake"
        RecordingRenderer rec;
        ms.render(rec, arc, 960, 540);
        ASSERT_TRUE(rec.has_text("MATCH SETUP"));
        ASSERT_TRUE(rec.has_text("ROOM CHAT"));
        ASSERT_TRUE(rec.has_text("PLAYERS & BOTS"));
        ASSERT_TRUE(rec.has_text("RULES"));
        ASSERT_TRUE(rec.has_text("Mode"));
        ASSERT_TRUE(rec.has_text("Time Limit"));
        ASSERT_TRUE(rec.has_text("Fog of War"));
        ASSERT_TRUE(rec.has_text("START MATCH"));
        ASSERT_TRUE(rec.has_text_substr("Ready for TREASURE!"));
        ASSERT_FALSE(rec.has_text_substr("2D Classic"));
        ASSERT_FALSE(rec.has_text_substr("Graphics"));
        ASSERT_FALSE(rec.has_text_substr("3D Remake"));

        std::filesystem::remove_all(tmp_ext, ec);
    } TEST_END();

    // 4b. Direct Color-Picker Controls across Solo, Server Leader, LAN Host, and Non-Leader Guest + Solo Match Start as Blue
    TEST_CASE("MapSelect3D color dots enforce non-overlap, solo/leader/host color moves, guest lockout, and solo match start as Blue") {
        // Non-overlap geometry check at 960x540, 1280x720, and 2560x1440
        for (const auto& dim : std::array<std::pair<int32_t, int32_t>, 3>{{{960, 540}, {1280, 720}, {2560, 1440}}}) {
            const auto l = ants::app::ui_3d::MapSelect3DLayout::compute(dim.first, dim.second);
            for (size_t s = 0; s < 4; ++s) {
                ASSERT_GE(l.seat_color_trays[s].x, l.seat_rows[s].x + 24);
                ASSERT_LE(l.seat_color_trays[s].right(), l.seat_rows[s].right());
                for (size_t c = 0; c < 4; ++c) {
                    const auto& d = l.seat_color_dots[s][c];
                    ASSERT_GE(d.x, l.seat_color_trays[s].x);
                    ASSERT_LE(d.right(), l.seat_color_trays[s].right());
                    ASSERT_GE(d.y, l.seat_rows[s].y);
                    ASSERT_LE(d.bottom(), l.seat_rows[s].bottom());
                    if (c > 0) ASSERT_GT(d.x, l.seat_color_dots[s][c - 1].right());
                }
            }
        }

        const auto lay = ants::app::ui_3d::MapSelect3DLayout::compute(960, 540);
        auto click_dot = [&](ants::app::ui_3d::MapSelect3D& ui, size_t seat, size_t target) {
            const auto& d = lay.seat_color_dots[seat][target];
            ui.on_mouse_down(d.x + d.w / 2, d.y + d.h / 2, SDL_BUTTON_LEFT, 960, 540);
            return ui.on_mouse_up(d.x + d.w / 2, d.y + d.h / 2, SDL_BUTTON_LEFT, 960, 540);
        };

        // Solo mode: local seat shows 4 color dots; clicking target color emits MoveSeat(0, 2); same color emits None
        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps");
        ms.enter(false);
        ms.set_local_seat(0);
        ASSERT_TRUE(ms.shows_color_picker(0));
        ASSERT_FALSE(ms.shows_color_picker(1));
        ASSERT_EQ(click_dot(ms, 0, 0).kind, ants::app::ui_3d::MapSelect3DActionKind::None);
        const auto solo_mv = click_dot(ms, 0, 2);
        ASSERT_EQ(solo_mv.kind, ants::app::ui_3d::MapSelect3DActionKind::MoveSeat);
        ASSERT_EQ(solo_mv.seat, uint8_t{0});
        ASSERT_EQ(solo_mv.value, uint8_t{2});

        // Server Room Leader: human seats movable to Empty/Client, fixed bot target disabled
        ants::app::MapSelectScreen::RoomView srv{};
        srv.networked = true; srv.is_host = false; srv.leader = true; srv.my_seat = 0;
        srv.seats[0] = {true, "Leader", ants::app::MapSelectScreen::Thumb::Good};
        srv.seats[1] = {true, "Buddy", ants::app::MapSelectScreen::Thumb::Good};
        srv.seats[2] = {true, "Bot (Hard)", ants::app::MapSelectScreen::Thumb::Good};
        ms.set_room_view(srv);
        ms.set_room_slot_states({ants::net::SlotState::Client, ants::net::SlotState::Client,
                                 ants::net::SlotState::Bot, ants::net::SlotState::Empty});
        ASSERT_TRUE(ms.shows_color_picker(0) && ms.shows_color_picker(1));
        ASSERT_FALSE(ms.shows_color_picker(2) || ms.shows_color_picker(3));
        ASSERT_FALSE(ms.can_move_seat(0, 2));  // fixed bot color cannot be taken on server room
        ASSERT_EQ(click_dot(ms, 0, 2).kind, ants::app::ui_3d::MapSelect3DActionKind::None);
        const auto lead_mv = click_dot(ms, 1, 3);
        ASSERT_EQ(lead_mv.kind, ants::app::ui_3d::MapSelect3DActionKind::MoveSeat);
        ASSERT_EQ(lead_mv.seat, uint8_t{1});
        ASSERT_EQ(lead_mv.value, uint8_t{3});
        const auto lead_sw = click_dot(ms, 0, 1);
        ASSERT_EQ(lead_sw.kind, ants::app::ui_3d::MapSelect3DActionKind::MoveSeat);
        ASSERT_EQ(lead_sw.seat, uint8_t{0});
        ASSERT_EQ(lead_sw.value, uint8_t{1});

        // LAN Host: can move BOTH host seat & guest seat to ANY target color (including Bot and Host)
        ants::app::MapSelectScreen::RoomView lan = srv;
        lan.is_host = true; lan.leader = false; lan.my_seat = 0;
        ms.set_room_view(lan);
        ms.set_room_slot_states({ants::net::SlotState::Host, ants::net::SlotState::Client,
                                 ants::net::SlotState::Bot, ants::net::SlotState::Empty});
        ASSERT_TRUE(ms.shows_color_picker(0) && ms.shows_color_picker(1));
        ASSERT_TRUE(ms.can_move_seat(0, 2) && ms.can_move_seat(1, 0));
        const auto host_mv = click_dot(ms, 0, 2);
        ASSERT_EQ(host_mv.kind, ants::app::ui_3d::MapSelect3DActionKind::MoveSeat);
        ASSERT_EQ(host_mv.seat, uint8_t{0});
        ASSERT_EQ(host_mv.value, uint8_t{2});

        // Strict non-leader Guest lockout: NO color dots, clicking any dot or row emits None and never mutates bots
        ants::app::MapSelectScreen::RoomView gst = srv;
        gst.is_host = false; gst.leader = false; gst.my_seat = 1;
        ms.set_room_view(gst);
        ms.set_seat_choices({ants::app::SeatChoice::Empty, ants::app::SeatChoice::Empty,
                             ants::app::SeatChoice::Empty, ants::app::SeatChoice::Medium});
        for (size_t s = 0; s < 4; ++s) {
            ASSERT_FALSE(ms.shows_color_picker(static_cast<uint8_t>(s)));
            for (size_t c = 0; c < 4; ++c) {
                ASSERT_EQ(click_dot(ms, s, c).kind, ants::app::ui_3d::MapSelect3DActionKind::None);
            }
            ms.on_mouse_down(lay.seat_rows[s].x + 12, lay.seat_rows[s].y + 10, SDL_BUTTON_LEFT, 960, 540);
            ASSERT_EQ(ms.on_mouse_up(lay.seat_rows[s].x + 12, lay.seat_rows[s].y + 10, SDL_BUTTON_LEFT, 960, 540).kind,
                      ants::app::ui_3d::MapSelect3DActionKind::None);
        }
        ASSERT_EQ(ms.seat_choices()[3], ants::app::SeatChoice::Medium);

        // End-to-end Solo Skirmish color switch Green -> Blue swaps bot cleanly and starts match as Blue!
        ants::app::ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        cfg.skip_intro = true;
        cfg.local_player_id = 0;
        cfg.bots = {ants::ai::BotSpec{2, "standard", ants::ai::Level::Hard}};
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        app.sync_map_select_3d_settings();
        ASSERT_EQ(app.local_player_id(), uint8_t{0});
        ASSERT_EQ(app.map_select_3d().seat_choices()[2], ants::app::SeatChoice::Hard);
        ants::app::ui_3d::MapSelect3DAction mv{};
        mv.kind = ants::app::ui_3d::MapSelect3DActionKind::MoveSeat;
        mv.seat = 0;
        mv.value = 2;
        app.apply_map_select_3d_action(mv);
        ASSERT_EQ(app.local_player_id(), uint8_t{2});
        ASSERT_EQ(app.map_select_3d().local_seat(), uint8_t{2});
        ASSERT_EQ(app.map_select_3d().seat_choices()[0], ants::app::SeatChoice::Hard);
        ASSERT_EQ(app.map_select_3d().seat_choices()[2], ants::app::SeatChoice::Empty);
        ASSERT_TRUE(app.start_game(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        ASSERT_EQ(app.state(), ants::app::AppState::Playing);
        ASSERT_EQ(app.local_player_id(), uint8_t{2});
        ASSERT_EQ(app.sim().roster_mask(), uint8_t{(1u << 2) | (1u << 0)});
        ASSERT_TRUE(app.sim().grid().find_anthill(2) != nullptr);
        ASSERT_TRUE(app.sim().grid().find_anthill(0) != nullptr);
        ASSERT_TRUE(app.sim().grid().find_anthill(1) == nullptr);
        app.shutdown();

        // End-to-end Solo Offline with 0 bots (all opponent seats Empty) spawns ONLY your own colony (0 ghost opponents!).
        {
            ants::app::ApplicationConfig solo_cfg;
            solo_cfg.headless = true;
            solo_cfg.start_in_map_select = true;
            solo_cfg.skip_intro = true;
            solo_cfg.local_player_id = 0;
            solo_cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
            solo_cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
            ants::app::Application solo_app;
            ASSERT_TRUE(solo_app.init(solo_cfg));
            solo_app.sync_map_select_3d_settings();
            ants::app::ui_3d::MapSelect3DAction start_act{};
            start_act.kind = ants::app::ui_3d::MapSelect3DActionKind::StartMatch;
            start_act.text = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";
            solo_app.apply_map_select_3d_action(start_act);
            ASSERT_EQ(solo_app.state(), ants::app::AppState::Playing);
            ASSERT_EQ(solo_app.sim().roster_mask(), uint8_t{1u << 0});
            ASSERT_TRUE(solo_app.sim().grid().find_anthill(0) != nullptr);
            ASSERT_TRUE(solo_app.sim().grid().find_anthill(1) == nullptr);
            ASSERT_TRUE(solo_app.sim().grid().find_anthill(2) == nullptr);
            ASSERT_TRUE(solo_app.sim().grid().find_anthill(3) == nullptr);
            for (const auto& a : solo_app.sim().get_world_state().ants) {
                ASSERT_EQ(a.player_id, uint8_t{0});
            }
            solo_app.shutdown();
        }
    } TEST_END();

    // 4c. Standalone 3D metadata-only crash regression & procedural/pre-rendered 3D map previews (zero ants.chd dependency)
    TEST_CASE("Metadata-only anim_meta.bin safely guards Sprite pixel access and renders non-black 3D map previews for official and community/synthetic maps") {
        ants::assets::AssetArchive meta;
        ASSERT_TRUE(meta.load_metadata_file("assets/metadata/anim_meta.bin"));
        ASSERT_TRUE(meta.is_metadata_only());
        ASSERT_GT(meta.sprite_count(), size_t{0});

        // Guarded Sprite::to_rgba32(), Sprite::to_rgba(), and Sprite::create_horizontal_flip() never dereference null
        bool checked_meta_sprite = false;
        for (uint32_t i = 0; i < static_cast<uint32_t>(meta.sprite_count()); ++i) {
            const auto& sp = meta.get_sprite(i);
            if (sp.width > 0u && sp.height > 0u) {
                ASSERT_TRUE(sp.pixels.empty());
                ASSERT_EQ(sp.pitch, 0u);
                ASSERT_EQ(sp.get_pixel(0u, 0u), ants::assets::CHD_COLOR_KEY_INDEX);
                const auto rgba32 = sp.to_rgba32(meta.get_palette());
                ASSERT_EQ(rgba32.size(), static_cast<size_t>(sp.width) * static_cast<size_t>(sp.height) * 4u);
                bool all_zero = true;
                for (uint8_t b : rgba32) {
                    if (b != 0u) { all_zero = false; break; }
                }
                ASSERT_TRUE(all_zero);

                const auto rgba = sp.to_rgba(meta.get_palette());
                ASSERT_EQ(rgba.size(), static_cast<size_t>(sp.width) * static_cast<size_t>(sp.height));
                bool all_transparent = true;
                for (const auto& c : rgba) {
                    if (c.a != 0u) { all_transparent = false; break; }
                }
                ASSERT_TRUE(all_transparent);

                const auto flipped = sp.create_horizontal_flip(sp.id);
                ASSERT_TRUE(flipped.pixels.empty());
                ASSERT_EQ(flipped.pitch, 0u);
                checked_meta_sprite = true;
                break;
            }
        }
        ASSERT_TRUE(checked_meta_sprite);

        // Also guard a truncated sprite whose pixel buffer is shorter than height * pitch
        {
            ants::assets::Sprite truncated{};
            truncated.width = 8u;
            truncated.height = 8u;
            truncated.pitch = 8u;
            truncated.pixels.assign(16u, uint8_t{5});
            ASSERT_EQ(truncated.get_pixel(0u, 7u), ants::assets::CHD_COLOR_KEY_INDEX);
            const auto rgba32 = truncated.to_rgba32(meta.get_palette());
            ASSERT_EQ(rgba32.size(), size_t{8u * 8u * 4u});
            ASSERT_EQ(rgba32[3u], uint8_t{0});
            const auto flipped = truncated.create_horizontal_flip(1u);
            ASSERT_TRUE(flipped.pixels.empty());
            ASSERT_EQ(flipped.pitch, 0u);
        }

        auto verify_non_black_preview = [&](const std::vector<uint8_t>& rgba, int32_t w, int32_t h) {
            ASSERT_GT(w, 32);
            ASSERT_GT(h, 32);
            ASSERT_EQ(rgba.size(), static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
            size_t lit = 0u;
            bool all_opaque = true;
            std::set<uint32_t> colors;
            for (size_t i = 0; i < rgba.size(); i += 4u) {
                if (rgba[i + 3u] != 255u) all_opaque = false;
                if (rgba[i + 0u] > 18u || rgba[i + 1u] > 18u || rgba[i + 2u] > 18u) ++lit;
                colors.insert((static_cast<uint32_t>(rgba[i + 0u] >> 3) << 10) |
                              (static_cast<uint32_t>(rgba[i + 1u] >> 3) << 5) |
                              static_cast<uint32_t>(rgba[i + 2u] >> 3));
            }
            ASSERT_TRUE(all_opaque);
            ASSERT_GT(lit, (static_cast<size_t>(w) * static_cast<size_t>(h)) / 2u);
            ASSERT_GT(colors.size(), size_t{25});
        };

        // Copy TREASURE.LVL under a custom stem with no pre-rendered PNG to exercise the procedural 3D preview path
        const std::filesystem::path tmp_comm = std::filesystem::temp_directory_path() / "ants_test_meta_preview_comm";
        std::error_code ec;
        std::filesystem::remove_all(tmp_comm, ec);
        std::filesystem::create_directories(tmp_comm, ec);
        const std::filesystem::path synth_path = tmp_comm / "SYNTH_CUSTOM_ARENA.LVL";
        std::filesystem::copy_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL",
                                   synth_path, std::filesystem::copy_options::overwrite_existing, ec);
        ASSERT_FALSE(ec);

        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", tmp_comm.string());
        ms.enter(false);

        // Official map (TREASURE.LVL) via MapSelect3D::render() draws native-res GPU PNG centered square (no 185px CPU squash)
        ASSERT_TRUE(ms.select_by_filename("TREASURE.LVL"));
        RecordingRenderer rec;
        ms.render(rec, meta, 960, 540);
        ASSERT_EQ(rec.rgba_images.size(), size_t{0});
        ASSERT_EQ(rec.pngs.size(), size_t{1});
        ASSERT_TRUE(rec.pngs[0].path.find("preview_treasure.png") != std::string::npos);
        ASSERT_EQ(rec.pngs[0].dw, rec.pngs[0].dh);
        ASSERT_GT(rec.pngs[0].dw, 150);

        // Synthetic / community map (no pre-rendered PNG) via MapSelect3D::render() -> preview_for() -> render_map_preview_3d_in_box()
        ASSERT_TRUE(ms.select_by_filename("SYNTH_CUSTOM_ARENA.LVL"));
        rec.clear();
        ms.render(rec, meta, 960, 540);
        ASSERT_EQ(rec.pngs.size(), size_t{0});
        ASSERT_EQ(rec.rgba_images.size(), size_t{1});
        verify_non_black_preview(rec.rgba_images[0].rgba, rec.rgba_images[0].w, rec.rgba_images[0].h);

        // Real community map from Community-Maps/ (when present) renders non-black with zero CHD dependency
        {
            ants::app::ui_3d::MapSelect3D ms_comm;
            ms_comm.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", "Community-Maps");
            ms_comm.enter(false);
            const auto& comm = ms_comm.entries_for(ants::app::ui_3d::MapCategory::Community);
            if (!comm.empty()) {
                ASSERT_TRUE(ms_comm.select_by_filename(comm[0].filename));
                rec.clear();
                ms_comm.render(rec, meta, 960, 540);
                ASSERT_EQ(rec.rgba_images.size(), size_t{1});
                verify_non_black_preview(rec.rgba_images[0].rgba, rec.rgba_images[0].w, rec.rgba_images[0].h);
            }
        }

        // Direct procedural aerial 3D preview on a non-square cropped LevelData preserves exact aspect ratio
        {
            ants::assets::LevelData treasure;
            ASSERT_TRUE(treasure.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
            ants::assets::LevelData cropped;
            cropped.version = treasure.version;
            cropped.game_mode = treasure.game_mode;
            cropped.default_minutes = treasure.default_minutes;
            cropped.tile_type_count = treasure.tile_type_count;
            cropped.tile_dictionary = treasure.tile_dictionary;
            cropped.width.val = 60u;
            cropped.height.val = 36u;
            cropped.layer1_terrain.resize(60u * 36u);
            cropped.layer2_interactive.resize(60u * 36u);
            for (uint32_t y = 0; y < 36u; ++y) {
                for (uint32_t x = 0; x < 60u; ++x) {
                    cropped.layer1_terrain[static_cast<size_t>(y) * 60u + x] = treasure.get_cell_layer1(x, y);
                    cropped.layer2_interactive[static_cast<size_t>(y) * 60u + x] = treasure.get_cell_layer2(x, y);
                }
            }
            for (const auto& sp : treasure.anthill_spawns) {
                if (sp.x < 60u && sp.y < 36u) cropped.anthill_spawns.push_back(sp);
            }
            const ants::app::MapPreview pv3d = ants::app::render_map_preview_3d_in_box(cropped, 180);
            ASSERT_TRUE(pv3d.valid());
            ASSERT_EQ(pv3d.width, 180);
            ASSERT_EQ(pv3d.height, 108);
            ASSERT_EQ(pv3d.cols, 60u);
            ASSERT_EQ(pv3d.rows, 36u);
            verify_non_black_preview(pv3d.rgba, pv3d.width, pv3d.height);
        }

        std::filesystem::remove_all(tmp_comm, ec);
    } TEST_END();

    // 5. Smooth Transitions & ~1.1 s Opening Camera Fly-In + Interruption
    TEST_CASE("ScreenTransition, 1.1s OpeningFlyIn, click/scroll interruption, bypass mode, and ScorecardVignette") {
        ants::app::ui_3d::ScreenTransition tr;
        tr.trigger(1.0f);
        ASSERT_TRUE(tr.active());
        ASSERT_EQ(tr.alpha_u8(), 0);
        ASSERT_EQ(tr.slide_offset_px(), 18);
        tr.update(0.140f);
        ASSERT_TRUE(tr.active());
        ASSERT_GT(tr.alpha_u8(), 180);  // cubic ease-out > 0.875 at t=0.5
        ASSERT_LT(tr.slide_offset_px(), 5);
        tr.update(0.200f);
        ASSERT_FALSE(tr.active());
        ASSERT_EQ(tr.alpha_u8(), 255);
        ASSERT_EQ(tr.slide_offset_px(), 0);

        // Opening 1.1s zoom-in camera fly-in on 64x64 TREASURE (2048x2048 px)
        ants::app::ui_3d::OpeningFlyIn fly;
        const ants::app::LayoutRect view{0, 0, 960, 540};
        fly.begin(1.0f, 1088.0, 0.0, 1744.0, 272.0, view, 64u, 64u, 4096, true, false);
        ASSERT_TRUE(fly.active());
        ASSERT_NEAR(fly.start_zoom(), 0.65f, 0.05f);
        ASSERT_NEAR(fly.hud_slide_progress(), 0.0f, 0.01f);

        double ox = 0.0, oy = 0.0;
        float z = 0.0f;
        fly.evaluate(ox, oy, z);
        ASSERT_LT(z, 0.72f);

        for (int i = 0; i < 6; ++i) fly.update(0.10f, ox, oy, z);  // 600 ms in realistic frame steps
        ASSERT_TRUE(fly.active());
        ASSERT_GT(z, 0.85f);
        ASSERT_LT(z, 1.0f);
        ASSERT_GT(fly.hud_slide_progress(), 0.5f);

        // Immediate interruption snaps bit-for-bit to live target camera & HUD=1.0
        ASSERT_TRUE(fly.interrupt(ox, oy, z));
        ASSERT_FALSE(fly.active());
        ASSERT_TRUE(fly.was_interrupted());
        ASSERT_NEAR(z, 1.0f, 1e-5f);
        ASSERT_NEAR(ox, 1088.0, 1e-5);
        ASSERT_NEAR(oy, 0.0, 1e-5);
        ASSERT_NEAR(fly.hud_slide_progress(), 1.0f, 1e-5f);

        // Natural completion lands bit-for-bit on wider 3D default zoom (~0.7071f)
        const float z3d = ants::app::zoom::series(-2);
        fly.begin(z3d, 320.0, 0.0, 1744.0, 272.0, view, 60u, 60u, 4096, true, false);
        ASSERT_TRUE(fly.active());
        ASSERT_NEAR(fly.start_zoom(), z3d * 0.65f, 0.03f);
        for (int i = 0; i < 12; ++i) fly.update(0.10f, ox, oy, z);
        ASSERT_FALSE(fly.active());
        ASSERT_FALSE(fly.was_interrupted());
        ASSERT_NEAR(z, z3d, 1e-5f);
        ASSERT_NEAR(ox, 320.0, 1e-5);

        // Bypass mode (headless / parity tests) never activates fly-in
        fly.begin(1.0f, 1088.0, 0.0, 1744.0, 272.0, view, 64u, 64u, 4096, true, true);
        ASSERT_FALSE(fly.active());
        ASSERT_NEAR(fly.hud_slide_progress(), 1.0f, 1e-5f);

        // Post-match ScorecardVignette smoothly zooms out and fades dark vignette
        ants::app::ui_3d::ScorecardVignette vig;
        vig.begin(1.0f, 0.5f, false);
        ASSERT_TRUE(vig.active());
        ASSERT_EQ(vig.vignette_alpha(), uint8_t{0});
        vig.update(0.50f);
        ASSERT_LT(vig.current_zoom(), 0.90f);
        ASSERT_GT(vig.vignette_alpha(), uint8_t{160});
    } TEST_END();

    // 5b. Live LogoDirtParticles (pre-warm, determinism, bounds, alpha, sub-pixel motion, 2-pass StartMenu3D sync)
    TEST_CASE("LogoDirtParticles pre-warms deterministically, advances/respawns within logo bounds, and syncs StartMenu3D transitions") {
        ants::app::ui_3d::LogoDirtParticles a, b;
        a.reset(true);
        b.reset(true);
        ASSERT_EQ(a.count(), ants::app::ui_3d::LogoDirtParticles::kParticleCount);
        ASSERT_EQ(a.count(), size_t{48});
        ASSERT_GE(a.elapsed_seconds(), 3.49f);
        ASSERT_GT(a.respawn_count(), uint64_t{0});
        for (size_t i = 0; i < a.count(); ++i) {
            ASSERT_NEAR(a.particles()[i].u, b.particles()[i].u, 1e-6f);
            ASSERT_NEAR(a.particles()[i].v, b.particles()[i].v, 1e-6f);
        }

        const ants::app::LayoutRect logo_rect{39, 45, 307, 105};
        const int32_t max_bottom_y = 177;
        size_t visible_pebbles = 0u, visible_orbs = 0u, visible_stars = 0u;
        size_t subpixel_positions = 0u;
        for (const auto& p : a.particles()) {
            ants::app::ui_3d::LogoParticleDraw d{};
            if (!a.evaluate_particle(p, logo_rect, max_bottom_y, d)) continue;
            ASSERT_GE(d.cx - d.rx, static_cast<float>(logo_rect.x - 56));
            ASSERT_LE(d.cx + d.rx, static_cast<float>(logo_rect.right() + 62));
            ASSERT_GE(d.cy - d.ry, 1.0f);
            ASSERT_LE(d.cy + d.ry, static_cast<float>(max_bottom_y) + 0.01f);
            if (std::fabs(d.cx - std::round(d.cx)) > 0.02f || std::fabs(d.cy - std::round(d.cy)) > 0.02f) {
                ++subpixel_positions;
            }
            if (d.kind == ants::app::ui_3d::LogoParticleKind::SoftPebble) {
                ++visible_pebbles;
                ASSERT_FALSE(d.additive);
                ASSERT_GE(d.rx, 0.9f);
                ASSERT_LE(d.rx, 3.8f);
            } else if (d.kind == ants::app::ui_3d::LogoParticleKind::GlowOrb) {
                ++visible_orbs;
                ASSERT_TRUE(d.additive);
                ASSERT_GE(d.rx, 2.5f);
                ASSERT_LE(d.rx, 8.2f);
            } else {
                ++visible_stars;
                ASSERT_EQ(d.kind, ants::app::ui_3d::LogoParticleKind::SparkleStar);
                ASSERT_TRUE(d.additive);
                ASSERT_GE(d.rx, 3.2f);
                ASSERT_LE(d.rx, 9.6f);
            }
        }
        ASSERT_GE(visible_pebbles, size_t{5});
        ASSERT_GE(visible_orbs, size_t{10});
        ASSERT_GE(visible_stars, size_t{5});
        ASSERT_GT(subpixel_positions, size_t{10});

        // Advance simulation and verify motion + continuous respawning + clean alpha fade-in/out.
        const auto snap0 = a.particles();
        const uint64_t respawns0 = a.respawn_count();
        for (int s = 0; s < 60; ++s) a.update(0.05f);  // +3.0 s
        ASSERT_GT(a.respawn_count(), respawns0 + uint64_t{10});
        size_t moved = 0u;
        for (size_t i = 0; i < a.count(); ++i) {
            if (std::fabs(a.particles()[i].u - snap0[i].u) + std::fabs(a.particles()[i].v - snap0[i].v) > 1e-3f) ++moved;
        }
        ASSERT_EQ(moved, a.count());

        ants::app::ui_3d::LogoParticle fade_test = a.particles()[0];
        fade_test.age = 0.0f; ASSERT_EQ(a.compute_alpha(fade_test), uint8_t{0});
        fade_test.age = fade_test.lifetime * 0.40f; const uint8_t mid_a = a.compute_alpha(fade_test);
        ASSERT_GT(mid_a, uint8_t{120});
        fade_test.age = fade_test.lifetime * 0.96f; ASSERT_LT(a.compute_alpha(fade_test), mid_a / 4u);

        // StartMenu3D wires pre-warmed soft particles on frame 1, respects transition alpha/slide, stays above Single Player,
        // and strictly batches alpha pebbles before additive orbs/sparkles (2-pass GPU draw order).
        ants::app::StartMenu base; base.set_wide_layout(true);
        ants::app::ui_3d::StartMenu3D sm3d; sm3d.enter(base, true);
        RecordingRenderer rec;
        sm3d.render(rec, 960, 540, base, true);
        ASSERT_EQ(rec.soft_particles.size(), size_t{0});  // panel_alpha == 0 at transition start

        sm3d.update(0.10f, base); rec.clear(); sm3d.render(rec, 960, 540, base, true);
        ASSERT_GT(rec.soft_particles.size(), size_t{20});
        ASSERT_NE(rec.soft_particles[0].origin_x, 0);
        ASSERT_GT(rec.soft_particles[0].alpha_scale, 0);
        ASSERT_LT(rec.soft_particles[0].alpha_scale, 255);

        ants::app::LayoutRect l_r{}, n_r{}, v_r{};
        std::vector<ants::app::ui_3d::MainButtonLayout> btns;
        sm3d.compute_main_layout(960, 540, base, l_r, btns, n_r, v_r);
        bool seen_additive = false;
        size_t alpha_calls = 0u, additive_calls = 0u;
        for (const auto& sp : rec.soft_particles) {
            ASSERT_LE(sp.cy + sp.ry, static_cast<float>(btns[0].rect.y - 3));
            if (sp.additive) {
                seen_additive = true;
                ++additive_calls;
            } else {
                ASSERT_FALSE(seen_additive);
                ASSERT_EQ(sp.sprite, ants::app::ParticleSprite::SoftPebble);
                ++alpha_calls;
            }
        }
        ASSERT_GT(alpha_calls, size_t{0});
        ASSERT_GT(additive_calls, size_t{0});

        const auto frame1_particles = rec.soft_particles;
        for (int s = 0; s < 10; ++s) sm3d.update(0.05f, base);
        rec.clear(); sm3d.render(rec, 960, 540, base, true);
        ASSERT_GT(rec.soft_particles.size(), size_t{20});
        bool any_changed = (rec.soft_particles.size() != frame1_particles.size());
        for (size_t i = 0; !any_changed && i < rec.soft_particles.size(); ++i) {
            if (std::fabs(rec.soft_particles[i].cx - frame1_particles[i].cx) > 1e-3f ||
                std::fabs(rec.soft_particles[i].cy - frame1_particles[i].cy) > 1e-3f) {
                any_changed = true;
            }
        }
        ASSERT_TRUE(any_changed);
    } TEST_END();

    run_start_menu_button_3d_tests(g_test_count, g_assert_count, g_test_failures);

    // 6. Zero-regression 2D headless path
    TEST_CASE("Headless 2D Application keeps Sdl2dBackend and classic StartMenu untouched") {
        ants::app::ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_menu = true;
        cfg.start_in_map_select = true;
        cfg.aspect = ants::app::Aspect::Wide16x9;
        cfg.aspect_given = true;
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_EQ(app.renderer().backend_kind(), ants::app::BackendKind::Sdl2d);
        ASSERT_FALSE(app.use_ui_3d());
        ASSERT_EQ(app.state(), ants::app::AppState::StartMenu);
        // 2D Classic keeps 1.0f default zoom (unchanged)
        ASSERT_NEAR(app.remembered_zoom(), ants::app::zoom::kNormal, 1e-5f);
        app.shutdown();
    } TEST_END();

    // 7. Live SDL2 OpenGL 3.3 Core integration, instant 3D startup & captures
    const bool skip_dummy = (!require_gl && is_dummy_driver_env());
    const std::string models_dir = skip_dummy ? std::string() : ants::app::render3d::discover_models_3d_dir({}, {});
    if (skip_dummy) {
        std::cout << "  [SKIP] live OpenGL 3D UI screens & fly-in tests skipped under SDL_VIDEODRIVER=dummy\n";
    } else if (models_dir.empty()) {
        if (require_gl) {
            std::cerr << "FAIL: --require-gl set but assets/models_3d/ was not found\n";
            return 1;
        }
        std::cout << "  [SKIP] assets/models_3d/ not present; skipping live OpenGL 3D UI screens test\n";
    } else {

    TEST_CASE("Live SDL2 OpenGL 3.3 Core renders StartMenu3D, MapSelect3D + Room Chat, and 1.1s Opening Fly-In") {
        ants::assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
        ants::assets::LevelData treasure;
        ASSERT_TRUE(treasure.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));

        ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO), 0);
        ants::app::Gl2dBackend::configure_gl_attributes();
        SDL_Window* win = SDL_CreateWindow("ants_ui_screens_3d_test",
                                           SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                           1280, 720,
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
        renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(960, 540));
        renderer.set_level(treasure);

        std::string err_3d;
        ASSERT_TRUE(renderer.enable_view_3d(models_dir, &err_3d));
        ASSERT_TRUE(renderer.is_view_3d_active());

        while (ants::gl::get_error() != ants::gl::kNoError) {}

        auto verify_non_blank_gl_frame = [&](const char* label) {
            int32_t ow = 0, oh = 0;
            renderer.get_output_size(ow, oh);
            ASSERT_GT(ow, 0);
            ASSERT_GT(oh, 0);
            std::vector<uint8_t> px(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u, 0u);
            ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, px.data(), ow * 4));
            std::set<uint32_t> palette;
            size_t lit = 0u;
            for (int32_t y = 0; y < oh; y += 6) {
                for (int32_t x = 0; x < ow; x += 6) {
                    const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(ow) + static_cast<size_t>(x)) * 4u;
                    if (px[i] > 18u || px[i + 1] > 18u || px[i + 2] > 18u) ++lit;
                    palette.insert((static_cast<uint32_t>(px[i] >> 3) << 10) |
                                   (static_cast<uint32_t>(px[i + 1] >> 3) << 5) |
                                   static_cast<uint32_t>(px[i + 2] >> 3));
                }
            }
            if (lit < 500u || palette.size() < 40u) {
                std::cerr << "\n    " << label << " frame looks blank (lit=" << lit << ", colors=" << palette.size() << ")\n";
            }
            ASSERT_GT(lit, 500u);
            ASSERT_GT(palette.size(), 40u);
        };

        // Screenshot 1: Live Real-Time 3D Perspective Fly-Over Start Menu in SDL2 OpenGL
        ants::app::ui_3d::MenuBackdrop3D backdrop;
        ASSERT_TRUE(backdrop.activate(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL",
                                      ants::app::ui_3d::MenuBackdrop3D::Mode::StartMenu));
        backdrop.set_diurnal_phase(ants::app::render3d::kStartBackdropPhaseDay, true);
        backdrop.update(0.05f);
        {
            ants::app::StartMenu sm;
            sm.set_wide_layout(true);
            ants::app::ui_3d::StartMenu3D sm3d;
            const std::string ver(ants::VERSION_STRING);
            sm3d.set_version_text(ver);
            sm3d.enter(sm, false);
            for (int f = 0; f < 6; ++f) sm3d.update(0.05f, sm);

            renderer.pin_animation_clock(480u);
            renderer.begin_frame();
            const bool live_bg = backdrop.render(renderer, 960, 540);
            ASSERT_TRUE(live_bg);
            sm3d.render(renderer, 960, 540, sm, live_bg);
            // Draw bottom-right real version readout just as Application::render_frame() does
            const int32_t vw = renderer.get_text_width(ver, ants::app::FontSize::Px12);
            renderer.draw_text(ver, 960 - 8 - vw, 540 - 14, {180, 190, 200, 220}, ants::app::FontSize::Px12);
            verify_non_blank_gl_frame("StartMenu3D");
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/real_3d_start_menu.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

            // Verify Start Menu diurnal sky/lighting produces distinct zero-error renders at Day, Sunset, and Twilight
            auto sample_upper_sky_rgb = [&](float phase, const char* label, double& r_avg, double& g_avg, double& b_avg) {
                backdrop.set_diurnal_phase(phase, true);
                renderer.begin_frame();
                ASSERT_TRUE(backdrop.render(renderer, 960, 540));
                verify_non_blank_gl_frame(label);
                int32_t ow = 0, oh = 0;
                renderer.get_output_size(ow, oh);
                std::vector<uint8_t> px(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u, 0u);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, px.data(), ow * 4));
                double sr = 0.0, sg = 0.0, sb = 0.0;
                size_t cnt = 0u;
                // Sample upper sky band (top 22% across central vista X=35%..65%)
                const int32_t x0 = (ow * 35) / 100, x1 = (ow * 65) / 100;
                const int32_t y0 = (oh * 3) / 100, y1 = (oh * 22) / 100;
                for (int32_t y = y0; y < y1; y += 4) {
                    for (int32_t x = x0; x < x1; x += 4) {
                        const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(ow) + static_cast<size_t>(x)) * 4u;
                        sr += px[idx]; sg += px[idx + 1u]; sb += px[idx + 2u];
                        ++cnt;
                    }
                }
                ASSERT_GT(cnt, size_t{20});
                r_avg = sr / static_cast<double>(cnt);
                g_avg = sg / static_cast<double>(cnt);
                b_avg = sb / static_cast<double>(cnt);
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            };
            double day_r = 0, day_g = 0, day_b = 0;
            double sun_r = 0, sun_g = 0, sun_b = 0;
            double twi_r = 0, twi_g = 0, twi_b = 0;
            sample_upper_sky_rgb(ants::app::render3d::kStartBackdropPhaseDay, "StartBackdropDay", day_r, day_g, day_b);
            sample_upper_sky_rgb(ants::app::render3d::kStartBackdropPhaseSunset, "StartBackdropSunset", sun_r, sun_g, sun_b);
            sample_upper_sky_rgb(ants::app::render3d::kStartBackdropPhaseTwilight, "StartBackdropTwilight", twi_r, twi_g, twi_b);
            ASSERT_GT(day_b, day_r * 0.95);        // Bright Day sky is luminous cool blue/sunlit
            ASSERT_GT(sun_r, sun_b * 1.05);        // Golden Sunset shifts upper sky distinctly warmer
            ASSERT_LT(twi_g, day_g * 0.72);        // Twilight Dusk deepens upper sky into violet-plum
            ASSERT_GT(std::fabs(day_r - sun_r) + std::fabs(day_b - sun_b), 25.0);
            ASSERT_GT(std::fabs(day_g - twi_g) + std::fabs(day_b - twi_b), 45.0);

            // OnlineLobbies mode renders cleanly through original sky_prog_ (start_backdrop disabled) with zero GL errors
            backdrop.set_mode(ants::app::ui_3d::MenuBackdrop3D::Mode::OnlineLobbies);
            ASSERT_FALSE(backdrop.current_flyover_camera().start_backdrop.enabled);
            renderer.begin_frame();
            ASSERT_TRUE(backdrop.render(renderer, 960, 540));
            verify_non_blank_gl_frame("OnlineLobbiesBackdrop");
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            backdrop.set_mode(ants::app::ui_3d::MenuBackdrop3D::Mode::StartMenu);
            backdrop.set_diurnal_phase(ants::app::render3d::kStartBackdropPhaseDay, true);
        }
        capture_start_menu_hover_gl(renderer, backdrop, dump_dir, g_assert_count, g_test_failures);

        // Screenshot 2: Map Selection + Room Chat over dimmed live 3D fly-over world
        {
            ants::app::ui_3d::MapSelect3D ms3d;
            ms3d.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", "Community-Maps");
            ms3d.set_player_name("Commander");
            ms3d.set_seat_choices({ants::app::SeatChoice::Empty, ants::app::SeatChoice::Medium,
                                   ants::app::SeatChoice::Hard, ants::app::SeatChoice::Empty});
            ms3d.append_local_chat("Commander", "Picking TREASURE for a 3-way colony clash!", 0, false);
            ms3d.append_local_chat("Red Bot", "Ready to defend the eastern ridge.", 1, false);
            ms3d.enter(false);
            ms3d.update(0.15f);

            backdrop.set_mode(ants::app::ui_3d::MenuBackdrop3D::Mode::MapSelect);
            for (int i = 0; i < 8; ++i) backdrop.update(0.05f);

            renderer.begin_frame();
            const bool live_bg = backdrop.render(renderer, 960, 540);
            ASSERT_TRUE(live_bg);
            ms3d.render(renderer, archive, 960, 540, live_bg);
            verify_non_blank_gl_frame("MapSelect3D");
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/real_3d_map_select.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

            // Capture dedicated lobby color-picker + active Room Chat showcase screenshot
            ants::app::MapSelectScreen::RoomView host_room{};
            host_room.networked = true;
            host_room.is_host = true;
            host_room.my_seat = 0;
            host_room.map_file = "TREASURE.LVL";
            host_room.seats[0] = {true, "Commander", ants::app::MapSelectScreen::Thumb::Good};
            host_room.seats[1] = {true, "Valkyrie", ants::app::MapSelectScreen::Thumb::Good};
            ms3d.set_local_seat(0);
            ms3d.set_room_view(host_room);
            ms3d.set_room_slot_states({ants::net::SlotState::Host, ants::net::SlotState::Client,
                                       ants::net::SlotState::Empty, ants::net::SlotState::Empty});
            ms3d.set_seat_choices({ants::app::SeatChoice::Empty, ants::app::SeatChoice::Empty,
                                   ants::app::SeatChoice::Medium, ants::app::SeatChoice::Hard});
            ms3d.set_network_chat({
                {"Commander", "Click any color dot to switch colonies!", 0, false},
                {"Valkyrie", "Moving me to Blue works great!", 1, false}
            });
            const auto lay_cap = ants::app::ui_3d::MapSelect3DLayout::compute(960, 540);
            ms3d.on_mouse_down(lay_cap.chat_input.x + 12, lay_cap.chat_input.y + 10, SDL_BUTTON_LEFT, 960, 540);
            ms3d.on_text("Ready to roll!");
            // Hover Blue dot on Valkyrie's row to showcase live hover ring + target row highlight!
            const auto& hover_dot = lay_cap.seat_color_dots[1][2];
            ms3d.on_mouse_move(hover_dot.x + hover_dot.w / 2, hover_dot.y + hover_dot.h / 2, 960, 540);

            renderer.begin_frame();
            const bool live_bg2 = backdrop.render(renderer, 960, 540);
            ASSERT_TRUE(live_bg2);
            ms3d.render(renderer, archive, 960, 540, live_bg2);
            verify_non_blank_gl_frame("MapSelect3DColorControls");
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/p11_lobby_color_controls.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        }

        // Clean handoff from live perspective flyover back to gameplay locked 53-degree orthographic Camera3D
        backdrop.deactivate(&renderer, &treasure);
        ASSERT_FALSE(renderer.flyover_camera().active);

        // Screenshot 3: Opening 1.1s Camera Fly-In on TREASURE (mid-zoom aerial dive + HUD sliding into corners)
        {
            ants::sim::SimulationEngine sim;
            sim.init(treasure, 1337u);
            for (int t = 0; t < 10; ++t) sim.tick();
            const auto& snap = sim.get_world_state();

            const ants::app::ScreenLayout full = ants::app::ScreenLayout::full_bleed_size(960, 540);
            renderer.set_layout(full);
            renderer.set_level(treasure);

            int32_t tx = 54, ty = 8;
            if (const auto* base = sim.grid().find_anthill(0)) {
                tx = base->x + 1;
                ty = base->y + 1;
            }
            int32_t target_ox = 0, target_oy = 0;
            ants::app::start_view_origin(tx, ty, static_cast<int32_t>(treasure.width()),
                                         static_cast<int32_t>(treasure.height()), target_ox, target_oy, full, 1.0f);

            ants::app::ui_3d::OpeningFlyIn fly;
            fly.begin(1.0f, static_cast<double>(target_ox), static_cast<double>(target_oy),
                      (static_cast<double>(tx) + 0.5) * 32.0, (static_cast<double>(ty) + 0.5) * 32.0,
                      full.view(), treasure.width(), treasure.height(), renderer.max_world_extent(), true, false);
            ASSERT_TRUE(fly.active());

            double ox = 0.0, oy = 0.0;
            float z = 1.0f;
            fly.update(0.32f, ox, oy, z);  // mid-fly-in (~320 ms: zoomed-out swoop while HUD slides into edges)
            ASSERT_TRUE(fly.active());
            ASSERT_LT(z, 0.90f);

            renderer.camera().zoom = z;
            renderer.camera().set_origin(ox, oy, treasure.width(), treasure.height());

            ants::app::HUD hud;
            hud.set_ticks_function(&fake_clock_ms);
            hud.set_text_metrics(&renderer);
            hud.set_layout(full);
            hud.set_modern_3d_hud(true);
            hud.set_map_name("TREASURE.LVL");
            hud.init(0);
            hud.set_sim_query(&sim);
            hud.set_hud_3d_entrance_progress(fly.hud_slide_progress());
            hud.add_chat_entry("Colony", "Deploying to TREASURE...", false, 4);

            renderer.pin_animation_clock(320u);
            renderer.begin_frame();
            renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap, renderer.camera());
            verify_non_blank_gl_frame("OpeningFlyIn");
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/real_3d_opening_fly_in.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        }

        renderer.shutdown();
        SDL_DestroyWindow(win);

        // Live OpenGL Renderer initialized with metadata-only anim_meta.bin (exact Desktop Single Player path):
        // TextureCache::get_sprite_texture and Renderer::render_world_image refuse cleanly without crashing,
        // and MapSelect3D renders a crisp non-blank frame.
        {
            ants::assets::AssetArchive meta_arc;
            ASSERT_TRUE(meta_arc.load_metadata_file("assets/metadata/anim_meta.bin"));
            ASSERT_TRUE(meta_arc.is_metadata_only());

            ants::app::Gl2dBackend::configure_gl_attributes();
            SDL_Window* meta_win = SDL_CreateWindow("ants_meta_preview_test",
                                                    SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                                    1280, 720,
                                                    SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
            ASSERT_TRUE(meta_win != nullptr);
            if (meta_win != nullptr) {
                ants::app::Renderer meta_renderer;
                ASSERT_TRUE(meta_renderer.init(meta_win, meta_arc, ants::app::BackendKind::Gl2d));
                SDL_GL_SetSwapInterval(0);
                meta_renderer.set_canvas_size(960, 540);
                meta_renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(960, 540));
                meta_renderer.set_level(treasure);

                std::string meta_err_3d;
                ASSERT_TRUE(meta_renderer.enable_view_3d(models_dir, &meta_err_3d));
                ASSERT_TRUE(meta_renderer.is_view_3d_active());

                ants::sim::SimulationEngine sim_check;
                sim_check.init(treasure, 1u, 0x0F);
                ants::app::WorldImage wimg;
                std::string why;
                ASSERT_FALSE(meta_renderer.render_world_image(treasure, sim_check.get_world_state(), sim_check.grid(), wimg, &why));
                ASSERT_EQ(why, std::string("metadata-only archive has no 2D sprite pixels"));

                ants::app::ui_3d::MapSelect3D ms_meta;
                ms_meta.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", "Community-Maps");
                ms_meta.enter(false);
                meta_renderer.begin_frame();
                meta_renderer.draw_sprite(0u, 0, 0, false);  // must safely no-op via TextureCache::get_sprite_texture
                ms_meta.render(meta_renderer, meta_arc, 960, 540, false);
                meta_renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                meta_renderer.shutdown();
                SDL_DestroyWindow(meta_win);
            }
        }

        SDL_Quit();
    } TEST_END();

    // 8. Live Application instant 3D startup (skips Loading) + Fly-In interrupt
    TEST_CASE("Live 3D Application skips Loading splash screen, enters StartMenu, transitions to Match, and interrupts fly-in") {
        const std::filesystem::path tmp_ini = std::filesystem::temp_directory_path() / "ants_ui_screens_3d_test.ini";
        std::error_code ec;
        std::filesystem::remove(tmp_ini, ec);
        ants::app::ApplicationConfig cfg;
        cfg.headless = false;
        cfg.gl_backend = true;
        cfg.start_menu = true;
        cfg.start_in_map_select = true;
        cfg.skip_intro = false;  // MUST skip Loading automatically in 3D mode!
        cfg.aspect = ants::app::Aspect::Wide16x9;
        cfg.aspect_given = true;
        cfg.zoom_given = false;  // Verify wider 3D default zoom (~0.7071f) without explicit --zoom!
        cfg.settings_path = tmp_ini.string();
        cfg.has_window_size = true;
        cfg.window_w = 960;
        cfg.window_h = 540;
        cfg.lan_port = 0;
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";

        ants::app::Application app;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_TRUE(app.use_ui_3d());
        ASSERT_EQ(app.state(), ants::app::AppState::StartMenu);  // Skipped AppState::Loading!
        ASSERT_TRUE(app.menu_backdrop_3d().is_active());
        ASSERT_TRUE(app.menu_backdrop_3d().bots_running());
        ASSERT_EQ(app.menu_backdrop_3d().mode(), ants::app::ui_3d::MenuBackdrop3D::Mode::StartMenu);
        ASSERT_TRUE(app.menu_backdrop_3d().current_flyover_camera().start_backdrop.enabled);
        // 3D mode defaults to wider tactical zoom (series(-2) ~= 0.7071f < 1.0f)
        ASSERT_LT(app.remembered_zoom(), 0.90f);
        ASSERT_NEAR(app.remembered_zoom(), ants::app::zoom::series(-2), 1e-4f);

        // Start a match directly -> backdrop deactivates cleanly and 1.1s opening fly-in begins immediately
        ASSERT_TRUE(app.start_game(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        ASSERT_EQ(app.state(), ants::app::AppState::Playing);
        ASSERT_FALSE(app.menu_backdrop_3d().is_active());
        ASSERT_FALSE(app.renderer().flyover_camera().active);
        ASSERT_FALSE(app.renderer().flyover_camera().start_backdrop.enabled);
        ASSERT_TRUE(app.opening_fly_in().active());
        ASSERT_NEAR(app.opening_fly_in().target_zoom(), ants::app::zoom::series(-2), 1e-4f);
        ASSERT_LT(app.opening_fly_in().start_zoom(), app.opening_fly_in().target_zoom());

        // 3D start camera fly-in target must center on local player's home anthill (seat 0 Green), not an enemy base!
        {
            const auto* green_hill = app.sim().grid().find_anthill(0);
            ASSERT_TRUE(green_hill != nullptr);
            const int32_t expected_cx = static_cast<int32_t>(green_hill->x + 2u) * ants::app::TILE_SIZE;
            const int32_t expected_cy = static_cast<int32_t>(green_hill->y + 2u) * ants::app::TILE_SIZE;
            int32_t sx = 0, sy = 0;
            ASSERT_TRUE(app.renderer().camera().world_to_screen(expected_cx, expected_cy, sx, sy));
            const double target_cx = app.opening_fly_in().target_origin_x() +
                                     ants::app::zoom::visible_exact(app.renderer().camera().viewport_w, app.opening_fly_in().target_zoom()) * 0.5;
            const double target_cy = app.opening_fly_in().target_origin_y() +
                                     ants::app::zoom::visible_exact(app.renderer().camera().viewport_h, app.opening_fly_in().target_zoom()) * 0.5;
            ASSERT_LT(std::abs(target_cx - static_cast<double>(expected_cx)), static_cast<double>(ants::app::TILE_SIZE));
            ASSERT_LT(std::abs(target_cy - static_cast<double>(expected_cy)), static_cast<double>(ants::app::TILE_SIZE));
        }

        // Step one frame, then push a mouse wheel event -> fly-in interrupts immediately!
        app.run_frame_with_delta(0.050f);
        ASSERT_TRUE(app.opening_fly_in().active());

        SDL_Event wheel{};
        wheel.type = SDL_MOUSEWHEEL;
        wheel.wheel.y = 1;
        SDL_PushEvent(&wheel);
        app.run_frame_with_delta(0.016f);
        ASSERT_FALSE(app.opening_fly_in().active());
        ASSERT_TRUE(app.opening_fly_in().was_interrupted());

        // After fly-in completes/interrupts, camera stays centered on seat 0 Green's home anthill
        {
            const auto* green_hill = app.sim().grid().find_anthill(0);
            ASSERT_TRUE(green_hill != nullptr);
            const int32_t expected_cx = static_cast<int32_t>(green_hill->x + 2u) * ants::app::TILE_SIZE;
            const int32_t expected_cy = static_cast<int32_t>(green_hill->y + 2u) * ants::app::TILE_SIZE;
            ASSERT_LT(std::abs(app.renderer().camera().centre_world_x() - expected_cx), ants::app::TILE_SIZE);
            ASSERT_LT(std::abs(app.renderer().camera().centre_world_y() - expected_cy), ants::app::TILE_SIZE);
        }

        // Switch local player to seat 2 (Blue) and restart match -> camera centers on Blue's anthill during and after fly-in!
        app.set_local_player(2);
        ASSERT_TRUE(app.start_game(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        ASSERT_TRUE(app.opening_fly_in().active());
        {
            const auto* blue_hill = app.sim().grid().find_anthill(2);
            ASSERT_TRUE(blue_hill != nullptr);
            const int32_t expected_cx = static_cast<int32_t>(blue_hill->x + 2u) * ants::app::TILE_SIZE;
            const int32_t expected_cy = static_cast<int32_t>(blue_hill->y + 2u) * ants::app::TILE_SIZE;
            // During opening fly-in: Blue's anthill is visible on screen and fly-in targets it
            int32_t sx = 0, sy = 0;
            ASSERT_TRUE(app.renderer().camera().world_to_screen(expected_cx, expected_cy, sx, sy));
            const double target_cx = app.opening_fly_in().target_origin_x() +
                                     ants::app::zoom::visible_exact(app.renderer().camera().viewport_w, app.opening_fly_in().target_zoom()) * 0.5;
            const double target_cy = app.opening_fly_in().target_origin_y() +
                                     ants::app::zoom::visible_exact(app.renderer().camera().viewport_h, app.opening_fly_in().target_zoom()) * 0.5;
            ASSERT_LT(std::abs(target_cx - static_cast<double>(expected_cx)), static_cast<double>(ants::app::TILE_SIZE));
            ASSERT_LT(std::abs(target_cy - static_cast<double>(expected_cy)), static_cast<double>(ants::app::TILE_SIZE));
            // Advance past 1.1s fly-in duration -> lands cleanly centered on Blue's anthill
            for (int step = 0; step < 12; ++step) app.run_frame_with_delta(0.12f);
            ASSERT_FALSE(app.opening_fly_in().active());
            ASSERT_LT(std::abs(app.renderer().camera().centre_world_x() - expected_cx), ants::app::TILE_SIZE);
            ASSERT_LT(std::abs(app.renderer().camera().centre_world_y() - expected_cy), ants::app::TILE_SIZE);
        }

        // Whole-map 3D zoom-out: zooms all the way out past map edges with centered camera!
        ASSERT_TRUE(app.zoom_fit().whole_map_3d);
        const float floor3d = ants::app::zoom::floor_zoom(app.zoom_fit());
        ASSERT_LT(floor3d, 0.35f);
        ASSERT_TRUE(app.set_zoom(floor3d, 480, 270));
        ASSERT_NEAR(app.zoom(), floor3d, 1e-4f);
        ASSERT_TRUE(app.renderer().camera().centre_small_maps);
        ASSERT_LT(app.renderer().camera().x, 0.0f);
        ASSERT_LT(app.renderer().camera().y, 0.0f);

        app.shutdown();
        std::filesystem::remove(tmp_ini, ec);
    } TEST_END();
    }

    // 9. ChatRateLimiter (Hub & Room/Match profiles) + HUD::send_chat soft rate-limit notice
    TEST_CASE("ChatRateLimiter enforces Hub and Room/Match budgets and HUD::send_chat posts soft rate-limit feedback") {
        ants::app::ChatRateLimiter hub(ants::app::ChatRateProfile::Hub);
        const uint64_t t0 = 10000u;
        for (int i = 0; i < 10; ++i) {
            const auto v = hub.try_send("msg-" + std::to_string(i), t0);
            ASSERT_TRUE(v.allowed);
        }
        const auto blocked = hub.try_send("msg-10", t0);
        ASSERT_FALSE(blocked.allowed);
        ASSERT_FALSE(blocked.duplicate);
        ASSERT_EQ(blocked.retry_after_ms, 500u);
        ASSERT_TRUE(blocked.message.find("Slow down") != std::string::npos);
        ASSERT_TRUE(blocked.message.find("Rate limited") != std::string::npos);

        // After 500 ms refill (2/s), repeating last message hits 30s dup guard without consuming a token
        const auto dup = hub.try_send("  MSG-9  ", t0 + 500u);
        ASSERT_FALSE(dup.allowed);
        ASSERT_TRUE(dup.duplicate);
        ASSERT_GT(dup.retry_after_ms, 20000u);
        ASSERT_TRUE(hub.try_send("distinct line", t0 + 500u).allowed);

        // Server error code mapping
        ASSERT_TRUE(hub.note_server_error("muted", t0 + 600u).find("muted") != std::string::npos);
        ASSERT_EQ(hub.note_server_error("banned", t0 + 600u), std::string("Your access to Ants & Uncles has been suspended."));
        ASSERT_TRUE(hub.note_server_error("quota", t0 + 600u).find("quota") != std::string::npos);
        ASSERT_TRUE(hub.note_server_error("young", t0 + 600u).find("7 days") != std::string::npos);
        ASSERT_TRUE(hub.note_server_error("login", t0 + 600u).find("Sign in with Discord") != std::string::npos);
        ASSERT_TRUE(hub.note_server_error("rate", t0 + 600u, 2000u).find("2s") != std::string::npos);

        // Room/Match profile (burst 5, 1/s, allows repeated short callouts like "gg")
        ants::app::ChatRateLimiter room(ants::app::ChatRateProfile::RoomOrMatch);
        for (int i = 0; i < 5; ++i) ASSERT_TRUE(room.try_send("gg", 1000u).allowed);
        const auto r6 = room.try_send("gg", 1000u);
        ASSERT_FALSE(r6.allowed);
        ASSERT_EQ(r6.retry_after_ms, 1000u);
        ASSERT_TRUE(room.try_send("gg", 2000u).allowed);

        // HUD::send_chat soft rate-limit feedback (posts status notice & preserves draft on 6th rapid send)
        ants::app::HUD hud;
        g_fake_clock_ms = 20000u;
        hud.set_ticks_function(&fake_clock_ms);
        hud.init(0, false);
        int sent_count = 0;
        hud.set_on_chat_send([&](const std::string&, bool) { ++sent_count; });
        for (int i = 0; i < 5; ++i) {
            hud.set_chat_input("callout " + std::to_string(i));
            hud.send_chat(false);
        }
        ASSERT_EQ(sent_count, 5);
        ASSERT_TRUE(hud.get_chat_input().empty());

        hud.set_chat_input("rapid 6th");
        hud.send_chat(false);
        ASSERT_EQ(sent_count, 5);
        ASSERT_EQ(hud.get_chat_input(), std::string("rapid 6th"));
        ASSERT_TRUE(hud.status_line().text().find("Rate limited") != std::string::npos);

        g_fake_clock_ms += 1000u;
        hud.send_chat(false);
        ASSERT_EQ(sent_count, 6);
        ASSERT_TRUE(hud.get_chat_input().empty());
    } TEST_END();

    TEST_CASE("Online Players uses the chat footer space and Lobby Chat restores the composer") {
        using namespace ants::app::ui_3d;
        HubChatPanel3D panel;
        HubAccountView account{};
        account.signed_in = true;
        account.hub_connected = true;
        panel.set_account(account);
        RecordingRenderer rec;
        const ants::app::LayoutRect card{500, 60, 420, 420};
        constexpr auto style = HubChatPanelStyle::DockedCard;
        const auto chat = HubChatPanel3D::compute_layout(card, style, true, false);
        ASSERT_TRUE(chat.composer_input.w > 0 && chat.composer_send.w > 0);
        ASSERT_TRUE(chat.footer_caption.h > 0);
        const auto x = chat.composer_input.x + 10;
        const auto y = chat.composer_input.y + 10;

        panel.set_active_tab(HubChatTab::OnlinePlayers);
        // A pending chat rate notice must also leave the roster at full height.
        const auto roster = HubChatPanel3D::compute_layout(card, style, true, true, false, panel.active_tab());
        ASSERT_EQ(roster.composer_input.h, 0);
        ASSERT_EQ(roster.composer_send.h, 0);
        ASSERT_EQ(roster.footer_caption.h, 0);
        ASSERT_EQ(roster.toast.h, 0);
        ASSERT_EQ(roster.feed.y, chat.feed.y);
        ASSERT_EQ(roster.feed.bottom(), card.bottom() - 8);
        ASSERT_EQ(roster.scrollbar.bottom(), roster.feed.bottom());
        ASSERT_TRUE(roster.feed.h > chat.feed.h);
        panel.render_panel(rec, card, style);
        ASSERT_FALSE(rec.has_text_substr("Message Ants & Uncles lobby"));
        ASSERT_FALSE(rec.has_text("Send"));
        ASSERT_FALSE(rec.has_text_substr("Signed in as"));
        ASSERT_TRUE(panel.on_mouse_wheel(-1, x, y, card, style));
        ASSERT_FALSE(panel.on_mouse_down(x, y, SDL_BUTTON_LEFT, card, style));
        ASSERT_FALSE(panel.is_input_focused());

        panel.set_active_tab(HubChatTab::Chat);
        rec.clear();
        panel.render_panel(rec, card, style);
        ASSERT_TRUE(rec.has_text_substr("Message Ants & Uncles lobby"));
        ASSERT_TRUE(rec.has_text("Send"));
        ASSERT_TRUE(rec.has_text_substr("Signed in as"));
        ASSERT_TRUE(panel.on_mouse_down(x, y, SDL_BUTTON_LEFT, card, style));
        (void)panel.on_mouse_up(x, y, SDL_BUTTON_LEFT, card, style);
        ASSERT_TRUE(panel.is_input_focused());
        ASSERT_TRUE(panel.on_text("Hello"));
        const auto sx = chat.composer_send.x + 5;
        const auto sy = chat.composer_send.y + 5;
        ASSERT_TRUE(panel.on_mouse_down(sx, sy, SDL_BUTTON_LEFT, card, style));
        const auto sent = panel.on_mouse_up(sx, sy, SDL_BUTTON_LEFT, card, style);
        ASSERT_EQ(sent.kind, HubPanelActionKind::SendHubChat);
        ASSERT_EQ(sent.text, std::string("Hello"));
    } TEST_END();

    // 10. Reusable HubChatPanel3D: Guest lock, Discord pill (no server switcher), handoff modal, and signed-in composer
    TEST_CASE("HubChatPanel3D renders guest moderation lock, Discord sign-in modal, verified pill, and rate-limited composer") {
        ants::app::ui_3d::HubChatPanel3D panel;
        panel.set_online_count(14u);
        panel.append_message(ants::app::ui_3d::HubChatLineView{
            "1", "12:48", "AdminAnt", "Welcome to Ants & Uncles!",
            ants::app::ui_3d::HubClientPlatform::Unknown, true, true, false});
        panel.append_message(ants::app::ui_3d::HubChatLineView{
            "2", "12:49", "Maya", "Hosting Treasure in Lobby #1!",
            ants::app::ui_3d::HubClientPlatform::Web, false, false, false});
        panel.set_online_players({
            {"AdminAnt", ants::app::ui_3d::HubClientPlatform::Desktop, true, true, "Browsing"},
            {"Maya", ants::app::ui_3d::HubClientPlatform::Web, false, false, "In Lobby #1"}
        });

        RecordingRenderer rec;
        const ants::app::LayoutRect card{500, 60, 420, 420};
        // Disconnected default shows amber Offline pill + Retry bar even with chat history
        bool retried = false;
        ants::app::ui_3d::HubAccountView offline_acct{};
        offline_acct.hub_connected = false;
        offline_acct.connection_status = "Reconnecting in 4s...";
        offline_acct.on_retry_reconnect = [&]() { retried = true; };
        panel.set_account(offline_acct);
        panel.render_panel(rec, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard);
        ASSERT_TRUE(rec.has_text("ANTS & UNCLES LOBBY"));
        ASSERT_TRUE(rec.has_text("Offline"));
        ASSERT_TRUE(rec.has_text("Retry"));
        const auto olay = ants::app::ui_3d::HubChatPanel3D::compute_layout(
            card, ants::app::ui_3d::HubChatPanelStyle::DockedCard, false, false, true);
        ASSERT_TRUE(panel.on_mouse_down(olay.retry_btn.x + 6, olay.retry_btn.y + 4,
                                        SDL_BUTTON_LEFT, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard));
        (void)panel.on_mouse_up(olay.retry_btn.x + 6, olay.retry_btn.y + 4,
                                SDL_BUTTON_LEFT, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard);
        ASSERT_TRUE(retried);

        // Connected guest shows online count + guest moderation lock
        ants::app::ui_3d::HubAccountView connected_guest{};
        connected_guest.hub_connected = true;
        panel.set_account(connected_guest);
        rec.clear();
        panel.render_panel(rec, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard);
        ASSERT_TRUE(rec.has_text("ANTS & UNCLES LOBBY"));
        ASSERT_TRUE(rec.has_text("14 Online"));
        ASSERT_TRUE(rec.has_text("Sign in with Discord to chat in Ants & Uncles Lobby"));
        ASSERT_TRUE(rec.has_text("Sign in with Discord"));
        ASSERT_TRUE(rec.has_text("[MOD]"));
        ASSERT_TRUE(rec.has_text("[Web]:"));

        const auto glay = ants::app::ui_3d::HubChatPanel3D::compute_layout(
            card, ants::app::ui_3d::HubChatPanelStyle::DockedCard, false, false);
        ASSERT_TRUE(panel.on_mouse_down(glay.guest_signin_btn.x + 12, glay.guest_signin_btn.y + 10,
                                        SDL_BUTTON_LEFT, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard));
        ASSERT_EQ(panel.on_mouse_up(glay.guest_signin_btn.x + 12, glay.guest_signin_btn.y + 10,
                                    SDL_BUTTON_LEFT, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard).kind,
                  ants::app::ui_3d::HubPanelActionKind::SignInWithDiscord);

        // Switch to Online Players tab
        ASSERT_TRUE(panel.on_mouse_down(glay.tab_online.x + 12, glay.tab_online.y + 10,
                                        SDL_BUTTON_LEFT, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard));
        panel.on_mouse_up(glay.tab_online.x + 12, glay.tab_online.y + 10,
                          SDL_BUTTON_LEFT, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard);
        ASSERT_EQ(panel.active_tab(), ants::app::ui_3d::HubChatTab::OnlinePlayers);
        rec.clear();
        panel.render_panel(rec, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard);
        ASSERT_TRUE(rec.has_text("Maya"));
        ASSERT_TRUE(rec.has_text("In Lobby #1"));
        ASSERT_FALSE(rec.has_text("Sign in with Discord"));
        panel.set_active_tab(ants::app::ui_3d::HubChatTab::Chat);

        // Discord Sign-In Handoff Modal
        panel.set_login_modal(ants::app::ui_3d::HubLoginModalState{
            true, ants::app::ui_3d::HubLoginStage::WaitingForBrowser, "https://play.playants.org", {}});
        rec.clear();
        panel.render_login_modal(rec, 960, 540);
        ASSERT_TRUE(rec.has_text("SIGN IN WITH DISCORD"));
        ASSERT_TRUE(rec.has_text("Reopen Browser"));
        ASSERT_TRUE(rec.has_text("Cancel"));
        ASSERT_TRUE(rec.has_text_substr("Authenticating via https://play.playants.org"));
        ASSERT_TRUE(rec.has_text_substr("Ants never sees your Discord password"));
        const auto mlay = ants::app::ui_3d::HubChatPanel3D::compute_login_modal_layout(960, 540);
        ASSERT_TRUE(panel.on_modal_mouse_down(mlay.btn_reopen.x + 10, mlay.btn_reopen.y + 10, SDL_BUTTON_LEFT, 960, 540));
        ASSERT_EQ(panel.on_modal_mouse_up(mlay.btn_reopen.x + 10, mlay.btn_reopen.y + 10, SDL_BUTTON_LEFT, 960, 540).kind,
                  ants::app::ui_3d::HubPanelActionKind::ReopenLoginBrowser);
        ASSERT_EQ(panel.on_modal_key(SDLK_ESCAPE, false).kind, ants::app::ui_3d::HubPanelActionKind::CancelLogin);
        panel.set_login_modal(ants::app::ui_3d::HubLoginModalState{});

        // Signed-in Verified Discord pill + rate-limited Hub composer
        ants::app::ui_3d::HubAccountView acct{};
        acct.hub_connected = true;
        acct.signed_in = true;
        acct.verified = true;
        acct.display_name = "imgonna";
        panel.set_account(acct);
        const auto pill = panel.compute_discord_pill(944, 14, 34, false, &rec);
        rec.clear();
        panel.render_discord_pill(rec, pill);
        ASSERT_TRUE(rec.has_text("imgonna \xC2\xB7 Verified"));
        ASSERT_TRUE(rec.has_text("Sign out"));
        ASSERT_TRUE(panel.on_pill_mouse_down(pill.sign_out.x + 6, pill.sign_out.y + 6, SDL_BUTTON_LEFT, pill));
        ASSERT_EQ(panel.on_pill_mouse_up(pill.sign_out.x + 6, pill.sign_out.y + 6, SDL_BUTTON_LEFT, pill).kind,
                  ants::app::ui_3d::HubPanelActionKind::SignOut);

        const auto slay = ants::app::ui_3d::HubChatPanel3D::compute_layout(
            card, ants::app::ui_3d::HubChatPanelStyle::DockedCard, true, false);
        ASSERT_TRUE(panel.on_mouse_down(slay.composer_input.x + 10, slay.composer_input.y + 10,
                                        SDL_BUTTON_LEFT, card, ants::app::ui_3d::HubChatPanelStyle::DockedCard));
        ASSERT_TRUE(panel.is_input_focused());
        ASSERT_TRUE(panel.on_text("Anyone down for 2v2?"));
        const auto sent = panel.on_key(SDLK_RETURN, 0, false);
        ASSERT_EQ(sent.kind, ants::app::ui_3d::HubPanelActionKind::SendHubChat);
        ASSERT_EQ(sent.text, std::string("Anyone down for 2v2?"));
        ASSERT_TRUE(panel.input_text().empty());

        // Immediate duplicate shows cooldown toast and preserves draft
        ASSERT_TRUE(panel.on_text("Anyone down for 2v2?"));
        ASSERT_EQ(panel.on_key(SDLK_RETURN, 0, false).kind, ants::app::ui_3d::HubPanelActionKind::None);
        ASSERT_EQ(panel.input_text(), std::string("Anyone down for 2v2?"));
        ASSERT_FALSE(panel.active_rate_notice().empty());
    } TEST_END();

    // 11. OnlineLobbies3D browser (Preview 3): + Quick Host, optional room title, custom public/live titles, private secrecy, NO NEXT AVAILABLE ROOMS
    TEST_CASE("OnlineLobbies3D renders + Quick Host, optional room title, custom public/live room titles, hides private codes/titles, and omits NEXT AVAILABLE ROOMS") {
        ants::app::ui_3d::OnlineLobbies3D ol;
        ol.enter(false);
        ants::app::ui_3d::LobbyDirectoryView dir{};
        dir.next_host_slot = 5u;
        dir.open_count = 1u;
        dir.active_count = 3u;

        ants::app::ui_3d::LobbyCardView c_pub{};
        c_pub.kind = ants::app::ui_3d::LobbyCardKind::OpenPublic;
        c_pub.slot_number = 1u; c_pub.room_code = "room-1";
        c_pub.room_title = "Friday Night 2v1v1!";
        c_pub.map_file = "TREASURE.LVL"; c_pub.map_title = "TREASURE";
        c_pub.host_name = "Maya"; c_pub.host_platform = ants::app::ui_3d::HubClientPlatform::Web;
        c_pub.people = 1u; c_pub.capacity = 4u; c_pub.seat_occupied = {true, false, false, false};

        ants::app::ui_3d::LobbyCardView c_priv{};
        c_priv.kind = ants::app::ui_3d::LobbyCardKind::LockedPrivate;
        c_priv.slot_number = 3u; c_priv.room_code = "p3-secret";
        c_priv.room_title = "Hidden Clan Scrim";
        c_priv.map_file = "GAUNTLET.LVL"; c_priv.map_title = "GAUNTLET";
        c_priv.host_name = "Kev"; c_priv.host_platform = ants::app::ui_3d::HubClientPlatform::Desktop;
        c_priv.people = 2u; c_priv.capacity = 4u;

        ants::app::ui_3d::LobbyCardView c_live{};
        c_live.kind = ants::app::ui_3d::LobbyCardKind::LiveMatch;
        c_live.slot_number = 4u; c_live.map_file = "ISLANDS.LVL"; c_live.map_title = "ISLANDS";
        c_live.room_title = "Weekend Cup Finals";
        c_live.elapsed_seconds = 252u; c_live.live_summary = "Sam [Web] vs Alex [Desktop]";

        dir.cards = {c_pub, c_priv, c_live};
        ol.set_directory(dir);

        RecordingRenderer rec;
        ol.render(rec, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("ONLINE LOBBIES"));
        ASSERT_TRUE(rec.has_text("+ Quick Host"));
        ASSERT_TRUE(rec.has_text_substr("Friday Night 2v1v1!"));
        ASSERT_TRUE(rec.has_text_substr("Weekend Cup Finals"));
        ASSERT_TRUE(rec.has_text("Private"));
        ASSERT_TRUE(rec.has_text("Code required"));
        ASSERT_FALSE(rec.has_text_substr("p3-secret"));          // Private join code MUST never be displayed
        ASSERT_FALSE(rec.has_text_substr("Hidden Clan Scrim"));  // Private room title MUST never be displayed
        ASSERT_TRUE(rec.has_text_substr("LIVE"));
        ASSERT_TRUE(rec.has_text("In Progress"));
        ASSERT_FALSE(rec.has_text_substr("NEXT AVAILABLE ROOMS"));
        ASSERT_FALSE(rec.has_text("+ Lobby #5"));

        const auto lay = ol.compute_layout(1280, 720, &rec);
        ASSERT_TRUE(ol.on_mouse_down(lay.btn_vis_private.x + 8, lay.btn_vis_private.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        ol.on_mouse_up(lay.btn_vis_private.x + 8, lay.btn_vis_private.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ol.is_host_private());

        // Enter optional room title (sanitizes forbidden < > chars) and click + Quick Host
        ASSERT_TRUE(ol.on_mouse_down(lay.title_input.x + 10, lay.title_input.y + 10, SDL_BUTTON_LEFT, 1280, 720));
        ol.on_mouse_up(lay.title_input.x + 10, lay.title_input.y + 10, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ol.is_title_focused());
        ol.on_text("Casual <2v1v1> Fun");
        ASSERT_EQ(ol.title_input_text(), std::string("Casual 2v1v1 Fun"));

        ASSERT_TRUE(ol.on_mouse_down(lay.btn_host_next.x + 12, lay.btn_host_next.y + 12, SDL_BUTTON_LEFT, 1280, 720));
        const auto host_act = ol.on_mouse_up(lay.btn_host_next.x + 12, lay.btn_host_next.y + 12, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(host_act.kind, ants::app::ui_3d::OnlineLobbiesActionKind::HostNextAvailable);
        ASSERT_EQ(host_act.slot, 5u);
        ASSERT_TRUE(host_act.is_private);
        ASSERT_EQ(host_act.text, std::string("Casual 2v1v1 Fun"));

        ASSERT_TRUE(ol.on_mouse_down(lay.code_input.x + 10, lay.code_input.y + 10, SDL_BUTTON_LEFT, 1280, 720));
        ol.on_text("p3-abc123");
        const auto code_act = ol.on_key(SDLK_RETURN, 0, false);
        ASSERT_EQ(code_act.kind, ants::app::ui_3d::OnlineLobbiesActionKind::JoinWithCode);
        ASSERT_EQ(code_act.text, std::string("p3-abc123"));
    } TEST_END();

    // 12. Upgraded StartMenu3D (Preview 1 v2) & MapSelect3D Cross-Play Lobby (Preview 3)
    TEST_CASE("StartMenu3D Preview 1 v2 and MapSelect3D Preview 3 support Online Lobbies, 5-state seat plans, Fog+Bots mutex, Kick, and 2-tab chat") {
        // StartMenu3D with online hub enabled shows Online Lobbies [3 Open] + docked Hub panel
        ants::app::StartMenu base;
        base.set_wide_layout(true);
        ants::app::ui_3d::StartMenu3D sm;
        sm.enter(base, false);
        sm.set_open_lobby_count(3u);

        ants::app::LayoutRect logo{}, notice{}, ver{};
        std::vector<ants::app::ui_3d::MainButtonLayout> btns;
        sm.compute_main_layout(1280, 720, base, logo, btns, notice, ver);
        ASSERT_EQ(btns.size(), size_t{7});
        ASSERT_EQ(btns[0].id, ants::app::ui_3d::MainButtonId::SinglePlayer);
        ASSERT_EQ(btns[1].id, ants::app::ui_3d::MainButtonId::InteractiveTutorial);
        ASSERT_EQ(btns[2].id, ants::app::ui_3d::MainButtonId::OnlineLobbies);
        ASSERT_EQ(btns[2].badge, std::string("3 Open"));
        ASSERT_TRUE(sm.on_mouse_down(btns[2].rect.x + 12, btns[2].rect.y + 12, SDL_BUTTON_LEFT, 1280, 720, base));
        ASSERT_EQ(sm.on_mouse_up(btns[2].rect.x + 12, btns[2].rect.y + 12, SDL_BUTTON_LEFT, 1280, 720, base),
                  ants::app::ui_3d::StartMenuAction::OpenOnlineLobbies);

        RecordingRenderer rec;
        sm.render(rec, 1280, 720, base, true);
        ASSERT_TRUE(!rec.pngs.empty() && rec.pngs[0].path.find("ants_logo.png") != std::string::npos);
        ASSERT_TRUE(rec.has_text("Online Lobbies"));
        ASSERT_TRUE(rec.has_text("3 Open"));
        ASSERT_TRUE(rec.has_text("ANTS & UNCLES LOBBY"));

        // MapSelect3D Cross-Play Lobby Room (Preview 3)
        ants::assets::AssetArchive meta;
        ASSERT_TRUE(meta.load_metadata_file("assets/metadata/anim_meta.bin"));
        ants::app::ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", "Community-Maps");
        ms.enter(false);

        ants::app::MapSelectScreen::RoomView rv{};
        rv.networked = true; rv.is_host = false; rv.leader = true; rv.my_seat = 0;
        rv.seats[0] = {true, "DChadd", ants::app::MapSelectScreen::Thumb::Good};
        rv.seats[1] = {true, "Maya", ants::app::MapSelectScreen::Thumb::Good};
        ms.set_room_view(rv);
        ms.set_room_slot_states({ants::net::SlotState::Client, ants::net::SlotState::Client,
                                 ants::net::SlotState::Empty, ants::net::SlotState::Empty});

        ants::app::ui_3d::LobbyRoomMeta lm{};
        lm.lobby = true; lm.is_public = true; lm.lobby_number = 1u; lm.room_code = "room-1";
        lm.readiness_hint = "All players ready";
        lm.seats[0].is_desktop = true; lm.seats[0].is_leader = true;
        lm.seats[1].is_web = true; lm.seats[1].is_ready = true;
        lm.seats[2].plan = ants::net::PlanKind::Open;
        lm.seats[3].plan = ants::net::PlanKind::Medium;
        ms.set_lobby_room_meta(lm);
        std::vector<ants::app::ui_3d::HubChatLineView> history(50u);
        ms.set_hub_messages(history);
        ASSERT_EQ(ms.hub_chat().unread_count(), 0u);
        ms.set_hub_messages(history, 3u); // A full feed can rotate without growing.
        ASSERT_EQ(ms.hub_chat().unread_count(), 3u);
        ms.hub_chat().clear_unread();
        ms.append_hub_message(ants::app::ui_3d::HubChatLineView{
            "1", "12:50", "Kev", "gg!", ants::app::ui_3d::HubClientPlatform::Desktop, false, false, false});
        ASSERT_EQ(ms.hub_chat().unread_count(), 1u);

        const auto lay = ants::app::ui_3d::MapSelect3DLayout::compute(1280, 720);
        // Fog ON allowed alongside bots (Issue #74: fair Fog-of-War bots)
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_fog_on.x + 8, lay.btn_fog_on.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto fog_on_act = ms.on_mouse_up(lay.btn_fog_on.x + 8, lay.btn_fog_on.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(fog_on_act.kind, ants::app::ui_3d::MapSelect3DActionKind::FogChanged);
        ASSERT_TRUE(fog_on_act.flag);
        ASSERT_TRUE(ms.fog_of_war());
        // Toggle Fog back OFF so subsequent assertions remain deterministic
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_fog_off.x + 8, lay.btn_fog_off.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto fog_off_act = ms.on_mouse_up(lay.btn_fog_off.x + 8, lay.btn_fog_off.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(fog_off_act.kind, ants::app::ui_3d::MapSelect3DActionKind::FogChanged);
        ASSERT_FALSE(fog_off_act.flag);
        ASSERT_FALSE(ms.fog_of_war());

        // 5-state Seat Plan cycle on empty seat 2
        for (uint8_t want : std::array<uint8_t, 5>{{1u, 2u, 3u, 4u, 0u}}) {
            ASSERT_TRUE(ms.on_mouse_down(lay.seat_rows[2].x + 12, lay.seat_rows[2].y + 10, SDL_BUTTON_LEFT, 1280, 720));
            const auto pa = ms.on_mouse_up(lay.seat_rows[2].x + 12, lay.seat_rows[2].y + 10, SDL_BUTTON_LEFT, 1280, 720);
            ASSERT_EQ(pa.kind, ants::app::ui_3d::MapSelect3DActionKind::SeatPlanChanged);
            ASSERT_EQ(pa.seat, uint8_t{2});
            ASSERT_EQ(pa.value, want);
        }

        // Kick guest Maya on seat 1, pick Team 1 (Green + Red -> 2v1v1) & Team 2 (Blue + Black -> 2v2) & Clear / FFA, toggle Visibility Private, Copy code
        ASSERT_TRUE(ms.can_kick_seat(1u));
        ASSERT_FALSE(ms.can_kick_seat(0u));
        ASSERT_TRUE(ms.on_mouse_down(lay.seat_kick_btns[1].x + 4, lay.seat_kick_btns[1].y + 4, SDL_BUTTON_LEFT, 1280, 720));
        const auto ka = ms.on_mouse_up(lay.seat_kick_btns[1].x + 4, lay.seat_kick_btns[1].y + 4, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(ka.kind, ants::app::ui_3d::MapSelect3DActionKind::KickSeat);
        ASSERT_EQ(ka.seat, uint8_t{1});

        // Fog of War toggle order: Off on the left, On on the right (#46)
        ASSERT_TRUE(lay.btn_fog_off.x < lay.btn_fog_on.x);
        ASSERT_TRUE(lay.btn_teams_ffa.x < lay.btn_teams_mode.x);
        ASSERT_FALSE(ms.teams_mode_expanded());

        // Click Teams to expand Team 1 / Team 2 swatch selector (Preview 7): pick Green & Red on Team 1 -> 2v1v1!
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_teams_mode.x + 8, lay.btn_teams_mode.y + 6, SDL_BUTTON_LEFT, 1280, 720));
        ASSERT_EQ(ms.on_mouse_up(lay.btn_teams_mode.x + 8, lay.btn_teams_mode.y + 6, SDL_BUTTON_LEFT, 1280, 720).kind,
                  ants::app::ui_3d::MapSelect3DActionKind::None);
        ASSERT_TRUE(ms.teams_mode_expanded());
        const auto lay_teams = ms.current_layout(1280, 720);

        ASSERT_TRUE(ms.on_mouse_down(lay_teams.team1_swatches[0].x + 4, lay_teams.team1_swatches[0].y + 4, SDL_BUTTON_LEFT, 1280, 720));
        const auto t1_0 = ms.on_mouse_up(lay_teams.team1_swatches[0].x + 4, lay_teams.team1_swatches[0].y + 4, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(t1_0.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(t1_0.value, ants::sim::set_seat_team(0, 0, ants::sim::kSeatTeam1));

        ASSERT_TRUE(ms.on_mouse_down(lay_teams.team1_swatches[1].x + 4, lay_teams.team1_swatches[1].y + 4, SDL_BUTTON_LEFT, 1280, 720));
        const auto t1_1 = ms.on_mouse_up(lay_teams.team1_swatches[1].x + 4, lay_teams.team1_swatches[1].y + 4, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(t1_1.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(t1_1.value, ants::sim::pack_single_pair(0, 1));

        // Render with 2v1v1 active and check [T1] / Solo badges, Team 1 / Team 2 rows, and FFA | Teams toggle
        rec.clear();
        ms.render(rec, meta, 1280, 720, true);
        ASSERT_TRUE(rec.has_text_substr("2v1v1 active:"));
        ASSERT_TRUE(rec.has_text("Team 1"));
        ASSERT_TRUE(rec.has_text("Team 2"));
        ASSERT_TRUE(rec.has_text("FFA"));
        ASSERT_TRUE(rec.has_text("Teams"));

        // Clicking FFA resets seat_teams to 0 and collapses Team 1 / Team 2 rows cleanly
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_teams_ffa.x + 8, lay.btn_teams_ffa.y + 6, SDL_BUTTON_LEFT, 1280, 720));
        const auto tclr = ms.on_mouse_up(lay.btn_teams_ffa.x + 8, lay.btn_teams_ffa.y + 6, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(tclr.kind, ants::app::ui_3d::MapSelect3DActionKind::TeamsChanged);
        ASSERT_EQ(tclr.value, uint8_t{0});
        ASSERT_FALSE(ms.teams_mode_expanded());

        // Leader edits center-top room title strip and commits with Enter
        ASSERT_TRUE(ms.on_mouse_down(lay.room_title_box.x + 12, lay.room_title_box.y + 10, SDL_BUTTON_LEFT, 1280, 720));
        ms.on_mouse_up(lay.room_title_box.x + 12, lay.room_title_box.y + 10, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_TRUE(ms.is_room_title_focused());
        ms.on_text("Pro <2v1v1> Arena");
        const auto title_act = ms.on_key(SDLK_RETURN, 0, false);
        ASSERT_EQ(title_act.kind, ants::app::ui_3d::MapSelect3DActionKind::RoomTitleChanged);
        ASSERT_EQ(title_act.text, std::string("Pro 2v1v1 Arena"));

        ASSERT_TRUE(ms.on_mouse_down(lay.btn_vis_private.x + 8, lay.btn_vis_private.y + 8, SDL_BUTTON_LEFT, 1280, 720));
        const auto va = ms.on_mouse_up(lay.btn_vis_private.x + 8, lay.btn_vis_private.y + 8, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(va.kind, ants::app::ui_3d::MapSelect3DActionKind::VisibilityChanged);
        ASSERT_FALSE(va.flag);

        ASSERT_TRUE(ms.on_mouse_down(lay.btn_copy_code.x + 8, lay.btn_copy_code.y + 6, SDL_BUTTON_LEFT, 1280, 720));
        const auto ca = ms.on_mouse_up(lay.btn_copy_code.x + 8, lay.btn_copy_code.y + 6, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(ca.kind, ants::app::ui_3d::MapSelect3DActionKind::CopyRoomCode);
        ASSERT_EQ(ca.text, std::string("room-1"));

        rec.clear();
        ms.render(rec, meta, 1280, 720, true);
        ASSERT_TRUE(rec.has_text_substr("Lobby #1"));
        ASSERT_TRUE(rec.has_text("Ants & Uncles"));
        ASSERT_TRUE(rec.has_text("Everyone can chat"));
        ASSERT_TRUE(rec.has_text("Desktop"));
        ASSERT_TRUE(rec.has_text("Leader"));
        ASSERT_TRUE(rec.has_text("Web"));
        ASSERT_TRUE(rec.has_text("Ready"));
        ASSERT_TRUE(rec.has_text("Teams"));

        // Switching to Hub tab clears unread count; starting lock shows waiting banner
        ASSERT_TRUE(ms.on_mouse_down(lay.chat_tab_hub.x + 12, lay.chat_tab_hub.y + 10, SDL_BUTTON_LEFT, 1280, 720));
        ms.on_mouse_up(lay.chat_tab_hub.x + 12, lay.chat_tab_hub.y + 10, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_EQ(ms.active_chat_tab(), ants::app::ui_3d::MatchChatTab::Hub);
        ASSERT_EQ(ms.hub_chat().unread_count(), 0u);

        lm.starting = true;
        lm.readiness_hint = "Starting - waiting for players...";
        ms.set_lobby_room_meta(lm);
        rec.clear();
        ms.render(rec, meta, 1280, 720, true);
        ASSERT_TRUE(rec.has_text_substr("waiting for players"));
    } TEST_END();

    // 13. Track 3 (#15) Default Empty Seats + #48 Play Offline breadcrumb + Protocol 32 LobbyDirectory title parsing & privacy
    TEST_CASE("MapSelect3D defaults all non-human seats to Empty, shows Play Offline breadcrumb, and LobbyDirectory parses public/live titles while stripping private titles") {
        // Fresh MapSelect3D starts with all seat_choices_ Empty (Track 3 #15)
        ants::app::ui_3d::MapSelect3D fresh;
        for (size_t i = 0; i < 4; ++i) {
            ASSERT_EQ(fresh.seat_choices()[i], ants::app::SeatChoice::Empty);
        }
        ants::assets::AssetArchive meta;
        ASSERT_TRUE(meta.load_metadata_file("assets/metadata/anim_meta.bin"));
        fresh.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", "Community-Maps");
        fresh.enter(false);
        RecordingRenderer rec;
        fresh.render(rec, meta, 1280, 720, true);
        ASSERT_TRUE(rec.has_text("Play Offline"));
        ASSERT_FALSE(rec.has_text("Single Player"));

        // Non-leader guest cannot focus or edit the lobby room title strip
        ants::app::MapSelectScreen::RoomView gv{};
        gv.networked = true; gv.is_host = false; gv.leader = false; gv.my_seat = 1;
        gv.seats[0] = {true, "Host", ants::app::MapSelectScreen::Thumb::Good};
        gv.seats[1] = {true, "Guest", ants::app::MapSelectScreen::Thumb::Good};
        fresh.set_room_view(gv);
        ants::app::ui_3d::LobbyRoomMeta lm{};
        lm.lobby = true; lm.is_public = true; lm.room_code = "room-2"; lm.room_title = "Host Only Title";
        fresh.set_lobby_room_meta(lm);
        const auto lay = ants::app::ui_3d::MapSelect3DLayout::compute(1280, 720);
        fresh.on_mouse_down(lay.room_title_box.x + 12, lay.room_title_box.y + 10, SDL_BUTTON_LEFT, 1280, 720);
        fresh.on_mouse_up(lay.room_title_box.x + 12, lay.room_title_box.y + 10, SDL_BUTTON_LEFT, 1280, 720);
        ASSERT_FALSE(fresh.is_room_title_focused());

        // LobbyDirectory parses "title" on public lobbies and live matches, and NEVER populates it for private entries
        std::vector<ants::app::LobbyEntry> lobbies;
        const std::string lobbies_json =
            R"({"format":1,"lobbies":[)"
            R"({"code":"room-1","slot":1,"host":"Ann","map":"TREASURE.LVL","mode":"highest-score","fog":false,"people":1,"bots":0,"free":3,"size":4,"age_s":5,"title":"Friday 2v1v1"},)"
            R"({"private":true,"slot":2,"host":"Bob","map":"TINY.LVL","mode":"highest-score","fog":false,"people":1,"bots":0,"free":3,"size":4,"age_s":5,"title":"Should Be Stripped"})"
            R"(],"count":1})";
        ASSERT_TRUE(ants::app::parse_lobbies_json(lobbies_json, lobbies));
        ASSERT_EQ(lobbies.size(), size_t{2});
        ASSERT_EQ(lobbies[0].title, std::string("Friday 2v1v1"));
        ASSERT_TRUE(lobbies[1].is_private && lobbies[1].title.empty());

        std::vector<ants::app::LiveMatchEntry> live;
        const std::string live_json =
            R"({"format":1,"live":[{"id":"TINY-1","map":"TINY.LVL","mode":"highest-score","started":100,"turns":20,"seconds":1,"slot":3,"title":"Live Finals","players":["Ann","Bob"]}]})";
        ASSERT_TRUE(ants::app::parse_live_json(live_json, live));
        ASSERT_EQ(live.size(), size_t{1});
        ASSERT_EQ(live[0].title, std::string("Live Finals"));
    } TEST_END();

    // 14. Track 14 (Preview 8): Simplified 3D Host Online & Join with Code modals (signed out vs Discord signed in)
    TEST_CASE("StartMenu3D simplifies Host Online & Join modals, supports direct Public/Private toggle, hides name when signed in, and keeps 2D StartMenu intact") {
        using ants::app::MenuId;
        auto interactive_ids = [](const std::vector<ants::app::ui_3d::SubControlLayout>& ctrls) {
            std::vector<MenuId> ids;
            for (const auto& c : ctrls) if (c.id != MenuId::None) ids.push_back(c.id);
            return ids;
        };
        auto click_rect = [](ants::app::ui_3d::StartMenu3D& u, ants::app::StartMenu& m, const ants::app::LayoutRect& r) {
            const int32_t cx = r.x + r.w / 2, cy = r.y + r.h / 2;
            u.on_mouse_move(cx, cy, 960, 540, m);
            u.on_mouse_down(cx, cy, SDL_BUTTON_LEFT, 960, 540, m);
            u.on_mouse_up(cx, cy, SDL_BUTTON_LEFT, 960, 540, m);
        };

        // Signed-out Guest: Host Online shows ONLY HostVisibility, HostName, Host, Back (zero pre-lobby clutter)
        ants::app::StartMenu base;
        ants::app::MenuSettings cfg{};
        cfg.name = "GuestAnt"; cfg.host_players = 3; cfg.host_fill.level[1] = ants::net::FillLevel::Hard;
        base.set_settings(cfg);
        base.set_wide_layout(true);
        ants::app::ui_3d::StartMenu3D ui;
        ui.enter(base, false);
        base.update(0.5f); ui.update(0.5f, base);

        ants::app::LayoutRect logo{}, notice{}, ver{}, card{};
        std::vector<ants::app::ui_3d::MainButtonLayout> main_btns;
        ui.compute_main_layout(960, 540, base, logo, main_btns, notice, ver);
        click_rect(ui, base, main_btns[2].rect);  // Host Online
        ASSERT_EQ(base.panel(), ants::app::MenuPanel::Host);
        ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::HostVisibility);
        ASSERT_EQ(base.selected(), MenuId::HostVisibility);

        std::string title, hint, server;
        std::vector<ants::app::ui_3d::SubControlLayout> ctrls;
        ui.compute_subpanel_layout(960, 540, base, card, title, ctrls, hint, server);
        ASSERT_EQ(title, std::string("Host an online match"));
        ASSERT_EQ(hint, std::string("Esc: back \xC2\xB7 Enter: host"));
        ASSERT_TRUE(server.empty());
        ASSERT_TRUE((interactive_ids(ctrls) == std::vector<MenuId>{
            MenuId::HostVisibility, MenuId::HostName, MenuId::Host, MenuId::Back}));

        RecordingRenderer rec;
        ui.render(rec, 960, 540, base, true);
        ASSERT_TRUE(rec.has_text("Map, bots, teams & colors are configured inside the lobby."));
        ASSERT_TRUE(rec.has_text("Visibility") && rec.has_text("Public") && rec.has_text("Private") && rec.has_text("Player Name"));
        ASSERT_FALSE(rec.has_text_substr("Bots gather food") || rec.has_text_substr("at START") || rec.has_text_substr("Hosting as"));

        // Direct segmented clicks on Public / Private set exact visibility without cycling
        const ants::app::ui_3d::SubControlLayout* vis_ctrl = nullptr;
        for (const auto& c : ctrls) if (c.id == MenuId::HostVisibility) vis_ctrl = &c;
        ASSERT_TRUE(vis_ctrl != nullptr && vis_ctrl->seg_left.w > 0 && vis_ctrl->seg_right.w > 0);
        ASSERT_EQ(base.host_visibility(), ants::app::HostVisibility::Public);
        click_rect(ui, base, vis_ctrl->seg_right);
        ASSERT_EQ(base.host_visibility(), ants::app::HostVisibility::Private);
        click_rect(ui, base, vis_ctrl->seg_right);
        ASSERT_EQ(base.host_visibility(), ants::app::HostVisibility::Private);
        click_rect(ui, base, vis_ctrl->seg_left);
        ASSERT_EQ(base.host_visibility(), ants::app::HostVisibility::Public);
        click_rect(ui, base, vis_ctrl->seg_left);
        ASSERT_EQ(base.host_visibility(), ants::app::HostVisibility::Public);

        // Signed-in Discord on Host Online: hides HostName, renders "Hosting as DChadd", skips hidden rows via keyboard
        ants::app::MenuSettings empty_guest = cfg; empty_guest.name.clear();
        base.set_settings(empty_guest);
        ui.set_signed_in_identity(true, "DChadd");
        ui.compute_subpanel_layout(960, 540, base, card, title, ctrls, hint, server);
        ASSERT_TRUE((interactive_ids(ctrls) == std::vector<MenuId>{
            MenuId::HostVisibility, MenuId::Host, MenuId::Back}));
        rec.clear();
        ui.render(rec, 960, 540, base, true);
        ASSERT_TRUE(rec.has_text("Hosting as DChadd") && rec.has_text("Discord"));
        ASSERT_FALSE(rec.has_text("Player Name"));

        ui.on_key(SDLK_DOWN, 0, false, base); ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::Host);
        ui.on_key(SDLK_DOWN, 0, false, base); ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::Back);
        ui.on_key(SDLK_DOWN, 0, false, base); ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::HostVisibility);
        ui.on_key(SDLK_RIGHT, 0, false, base); ASSERT_EQ(base.host_visibility(), ants::app::HostVisibility::Private);
        base.update(0.4f);
        ui.on_key(SDLK_RETURN, 0, false, base);
        const auto host_req = base.take_request();
        ASSERT_EQ(host_req.type, ants::app::MenuRequest::Type::Host);
        ASSERT_EQ(host_req.name, std::string("DChadd"));
        ASSERT_EQ(host_req.visibility, ants::app::HostVisibility::Private);
        ASSERT_TRUE(base.name().empty());

        // Signed-in Discord on Join with a code: hides Name, renders "Joining as DChadd", keyboard skips hidden Name
        base.show_main(); ui.update(0.016f, base);
        click_rect(ui, base, main_btns[3].rect);  // Join with Code
        ASSERT_EQ(base.panel(), ants::app::MenuPanel::Join);
        ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::Code);
        ui.compute_subpanel_layout(960, 540, base, card, title, ctrls, hint, server);
        ASSERT_TRUE((interactive_ids(ctrls) == std::vector<MenuId>{MenuId::Code, MenuId::Join, MenuId::Back}));
        rec.clear();
        ui.render(rec, 960, 540, base, true);
        ASSERT_TRUE(rec.has_text("Joining as DChadd") && rec.has_text("Discord") && rec.has_text("Room Code"));
        ASSERT_FALSE(rec.has_text("Player Name"));

        ui.on_text("k7m2xq", base); ASSERT_EQ(base.code(), std::string("k7m2xq"));
        ui.on_key(SDLK_TAB, 0, false, base); ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::Join);
        ui.on_key(SDLK_TAB, 0, false, base); ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::Back);
        ui.on_key(SDLK_TAB, 0, false, base); ASSERT_EQ(ui.selected_subpanel_control(base), MenuId::Code);
        base.update(0.4f);
        ui.on_key(SDLK_RETURN, 0, false, base);
        const auto join_req = base.take_request();
        ASSERT_EQ(join_req.type, ants::app::MenuRequest::Type::Join);
        ASSERT_EQ(join_req.room, std::string("k7m2xq"));
        ASSERT_EQ(join_req.name, std::string("DChadd"));

        // Signed out on Join restores Name field; classic 2D StartMenu stays 100% untouched
        base.show_main(); ui.set_signed_in_identity(false, "");
        click_rect(ui, base, main_btns[3].rect);
        ui.compute_subpanel_layout(960, 540, base, card, title, ctrls, hint, server);
        ASSERT_TRUE((interactive_ids(ctrls) == std::vector<MenuId>{
            MenuId::Name, MenuId::Code, MenuId::Join, MenuId::Back}));

        ants::app::StartMenu classic_2d;
        ASSERT_FALSE(classic_2d.show_host_visibility());
        ants::app::MenuElement host_entry{}, tmp{};
        ASSERT_TRUE(classic_2d.find_element(MenuId::HostOnline, host_entry));
        classic_2d.on_mouse_down(host_entry.rect.x + 10, host_entry.rect.y + 10, SDL_BUTTON_LEFT);
        classic_2d.on_mouse_up(host_entry.rect.x + 10, host_entry.rect.y + 10, SDL_BUTTON_LEFT);
        ASSERT_EQ(classic_2d.panel(), ants::app::MenuPanel::Host);
        ASSERT_TRUE(classic_2d.find_element(MenuId::HostMap, tmp) && classic_2d.find_element(MenuId::HostPlayers, tmp));
        ASSERT_TRUE(classic_2d.find_element(MenuId::HostSeat1, tmp) && classic_2d.find_element(MenuId::HostTeams, tmp));
        ASSERT_FALSE(classic_2d.find_element(MenuId::HostVisibility, tmp));
    } TEST_END();

    std::cout << "test_ui_screens_3d: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
