// Gl2dBackend coordinate math, CLI / fallback tests (always run, including under SDL_VIDEODRIVER=dummy)
// AND real hidden SDL_WINDOW_OPENGL OpenGL Core pixel parity tests comparing Gl2dBackend vs Sdl2dBackend
// when a real video driver is active (pass --require-gl to fail if GL context cannot be opened).

#include "ants_app/application.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/win32_dwm_present.hpp"
#include "ants_app/render_backend.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screenshot.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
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

using ants::app::Application;
using ants::app::ApplicationConfig;
using ants::app::BackendKind;
using ants::app::BlendMode;
using ants::app::Color4u8;
using ants::app::FramePacingPolicy;
using ants::app::Gl2dBackend;
using ants::app::IRenderBackend2D;
using ants::app::Renderer;
using ants::app::ScaleMode;
using ants::app::Sdl2dBackend;
using ants::app::TextureAccess;
using ants::app::TextureHandle;
using ants::app::compute_win32_dwm_composition_plan;

ApplicationConfig parse_cli(std::vector<std::string> args) {
    std::vector<std::string> full = {"ants"};
    full.insert(full.end(), args.begin(), args.end());
    std::vector<char*> ptrs;
    for (std::string& s : full) ptrs.push_back(s.data());
    ptrs.push_back(nullptr);
    return Application::parse_arguments(static_cast<int>(full.size()), ptrs.data());
}

struct PixelDiff {
    size_t differing_pixels{0};
    int32_t max_channel_diff{0};
};

PixelDiff compare_rgba(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int32_t tol = 0) {
    PixelDiff d{};
    const size_t n = std::min(a.size(), b.size()) / 4u;
    for (size_t i = 0; i < n; ++i) {
        int32_t pmax = 0;
        for (size_t c = 0; c < 4u; ++c) {
            const int32_t diff = std::abs(static_cast<int32_t>(a[i * 4u + c]) - static_cast<int32_t>(b[i * 4u + c]));
            if (diff > pmax) pmax = diff;
        }
        if (pmax > d.max_channel_diff) d.max_channel_diff = pmax;
        if (pmax > tol) ++d.differing_pixels;
    }
    return d;
}

void draw_primitive_scene(IRenderBackend2D& b) {
    b.set_clip_rect(nullptr);
    b.clear(12, 24, 36, 255);

    // Solid opaque and alpha-blended rects
    b.fill_rect(SDL_Rect{10, 12, 80, 40}, Color4u8{200, 50, 30, 255}, BlendMode::None);
    b.fill_rect(SDL_Rect{40, 22, 80, 40}, Color4u8{30, 180, 220, 128}, BlendMode::Blend);

    // 1-px rect outlines (opaque and alpha-blended; corners must not double-blend)
    b.draw_rect(SDL_Rect{150, 20, 50, 30}, Color4u8{255, 255, 0, 255}, BlendMode::None);
    b.draw_rect(SDL_Rect{160, 30, 50, 30}, Color4u8{255, 100, 180, 140}, BlendMode::Blend);

    // 1-px lines (horizontal, vertical, 45-deg diagonal) and points
    b.draw_line(20, 90, 110, 90, Color4u8{80, 240, 90, 255}, BlendMode::None);
    b.draw_line(20, 95, 20, 160, Color4u8{240, 90, 80, 255}, BlendMode::None);
    b.draw_line(40, 100, 80, 140, Color4u8{255, 255, 255, 255}, BlendMode::None);
    b.draw_point(100, 120, Color4u8{255, 0, 255, 255}, BlendMode::None);
    b.draw_point(102, 120, Color4u8{0, 255, 255, 255}, BlendMode::None);

    // Clip rect test: half of rect clipped away
    const SDL_Rect clip{240, 20, 40, 40};
    b.set_clip_rect(&clip);
    b.fill_rect(SDL_Rect{220, 10, 80, 60}, Color4u8{40, 200, 60, 255}, BlendMode::None);
    b.set_clip_rect(nullptr);

    // Textured sprite with sub-rect, color mod, and alpha mod
    std::vector<uint8_t> tex_px(16u * 16u * 4u);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const size_t i = static_cast<size_t>(y * 16 + x) * 4u;
            tex_px[i + 0] = static_cast<uint8_t>(x * 16);
            tex_px[i + 1] = static_cast<uint8_t>(y * 16);
            tex_px[i + 2] = 220u;
            tex_px[i + 3] = ((x + y) % 3 == 0) ? 0u : 255u;
        }
    }
    const TextureHandle tex = b.create_texture_rgba(16, 16, TextureAccess::Static, tex_px.data(), 16 * 4);
    if (tex) {
        b.set_texture_blend_mode(tex, BlendMode::Blend);
        b.set_texture_scale_mode(tex, ScaleMode::Nearest);
        const SDL_Rect dst1{240, 90, 32, 32};
        b.copy(tex, nullptr, &dst1);

        b.set_texture_color_mod(tex, 255, 128, 64);
        b.set_texture_alpha_mod(tex, 180);
        const SDL_Rect src2{4, 4, 8, 8};
        const SDL_Rect dst2{290, 90, 16, 16};
        b.copy(tex, &src2, &dst2);
        b.destroy_texture(tex);
    }

    // Offscreen render target drawn and blitted back to backbuffer
    const TextureHandle target = b.create_texture_rgba(64, 48, TextureAccess::Target);
    if (target) {
        b.set_texture_blend_mode(target, BlendMode::None);
        b.set_texture_scale_mode(target, ScaleMode::Nearest);
        if (b.set_render_target(target)) {
            b.clear(50, 10, 80, 255);
            b.fill_rect(SDL_Rect{0, 0, 12, 8}, Color4u8{0, 255, 0, 255}, BlendMode::None);     // top-left marker
            b.fill_rect(SDL_Rect{52, 40, 12, 8}, Color4u8{255, 255, 0, 255}, BlendMode::None); // bottom-right marker
            b.set_render_target(TextureHandle{});
            const SDL_Rect dst_t{360, 40, 64, 48};
            b.copy(target, nullptr, &dst_t);
        }
        b.destroy_texture(target);
    }
}

bool is_dummy_driver_env() {
    const char* drv = std::getenv("SDL_VIDEODRIVER");
    return drv != nullptr && std::strcmp(drv, "dummy") == 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    bool require_gl = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--require-gl") == 0) require_gl = true;
    }

    std::cout << "=== test_gl2d_parity ===\n";

    // ------------------------------------------------------------------
    // Part 1: Pure coordinate math, CLI plumbing, and dummy fallback
    // ------------------------------------------------------------------
    TEST_CASE("DWM frame extension requires interactive Windows OpenGL desktop fullscreen") {
        const ants::app::Win32DwmCompositionPlan active{true, -1, true, true, true};
        const ants::app::Win32DwmCompositionPlan inactive{false, 0, false, false, false};
        ASSERT_TRUE(active != inactive);
        for (bool windows : {false, true}) {
            for (bool headless : {false, true}) {
                for (bool opengl : {false, true}) {
                    uint32_t flags = SDL_WINDOW_SHOWN;
                    if (opengl) flags |= SDL_WINDOW_OPENGL;
                    ASSERT_EQ(compute_win32_dwm_composition_plan(windows, headless, opengl, flags), inactive);
                    ASSERT_EQ(compute_win32_dwm_composition_plan(windows, headless, opengl, flags | SDL_WINDOW_FULLSCREEN), inactive);
                    const auto desktop = compute_win32_dwm_composition_plan(windows, headless, opengl, flags | SDL_WINDOW_FULLSCREEN_DESKTOP);
                    ASSERT_EQ(desktop, (windows && !headless && opengl) ? active : inactive);
                }
            }
        }
        ASSERT_EQ(compute_win32_dwm_composition_plan(true, false, true, SDL_WINDOW_FULLSCREEN_DESKTOP), active);
    } TEST_END();

    TEST_CASE("Gl2dBackend window_to_logical / logical_to_window handles 1x, 2x Retina, letterbox, pillarbox, and native mode") {
        float lx = 0.0f, ly = 0.0f;
        int32_t wx = 0, wy = 0;

        // 1x exact aspect: 640x480 logical in 640x480 window (out == win)
        Gl2dBackend::map_window_to_logical(320.0f, 240.0f, 640, 480, 640, 480, 640, 480, lx, ly);
        ASSERT_NEAR(lx, 320.0f, 1e-3f);
        ASSERT_NEAR(ly, 240.0f, 1e-3f);
        Gl2dBackend::map_logical_to_window(lx, ly, 640, 480, 640, 480, 640, 480, wx, wy);
        ASSERT_EQ(wx, 320);
        ASSERT_EQ(wy, 240);

        // 2x Retina exact aspect: win 960x540 points, drawable 1920x1080 backing px, logical 960x540
        Gl2dBackend::map_window_to_logical(480.0f, 270.0f, 960, 540, 1920, 1080, 960, 540, lx, ly);
        ASSERT_NEAR(lx, 480.0f, 1e-3f);
        ASSERT_NEAR(ly, 270.0f, 1e-3f);
        Gl2dBackend::map_logical_to_window(480.0f, 270.0f, 960, 540, 1920, 1080, 960, 540, wx, wy);
        ASSERT_EQ(wx, 480);
        ASSERT_EQ(wy, 270);

        // 2x Retina letterboxed: 16:9 (960x540) inside 4:3 window (800x600 pts, 1600x1200 px)
        // fit.scale = 1600/960 = 1.6667, fit.viewport = {0, 150, 1600, 900} -> top bar is 75 points
        Gl2dBackend::map_window_to_logical(400.0f, 300.0f, 800, 600, 1600, 1200, 960, 540, lx, ly);
        ASSERT_NEAR(lx, 480.0f, 0.5f);
        ASSERT_NEAR(ly, 270.0f, 0.5f);
        Gl2dBackend::map_window_to_logical(400.0f, 10.0f, 800, 600, 1600, 1200, 960, 540, lx, ly);
        ASSERT_LT(ly, 0.0f);  // inside top letterbox bar
        Gl2dBackend::map_logical_to_window(480.0f, 270.0f, 800, 600, 1600, 1200, 960, 540, wx, wy);
        ASSERT_NEAR(wx, 400, 1);
        ASSERT_NEAR(wy, 300, 1);

        // 2x Retina pillarboxed: 4:3 (640x480) inside 16:9 window (1280x720 pts, 2560x1440 px)
        // fit.scale = 1440/480 = 3.0, fit.viewport = {320, 0, 1920, 1440} -> left bar is 160 points
        Gl2dBackend::map_window_to_logical(640.0f, 360.0f, 1280, 720, 2560, 1440, 640, 480, lx, ly);
        ASSERT_NEAR(lx, 320.0f, 1e-3f);
        ASSERT_NEAR(ly, 240.0f, 1e-3f);
        Gl2dBackend::map_window_to_logical(50.0f, 360.0f, 1280, 720, 2560, 1440, 640, 480, lx, ly);
        ASSERT_LT(lx, 0.0f);  // inside left pillarbox bar
        Gl2dBackend::map_logical_to_window(0.0f, 0.0f, 1280, 720, 2560, 1440, 640, 480, wx, wy);
        ASSERT_EQ(wx, 160);
        ASSERT_EQ(wy, 0);

        // Native mode (logical 0x0 on 2x Retina): points map 2x to backing pixels
        Gl2dBackend::map_window_to_logical(100.0f, 50.0f, 800, 600, 1600, 1200, 0, 0, lx, ly);
        ASSERT_NEAR(lx, 200.0f, 1e-3f);
        ASSERT_NEAR(ly, 100.0f, 1e-3f);
        Gl2dBackend::map_logical_to_window(200.0f, 100.0f, 800, 600, 1600, 1200, 0, 0, wx, wy);
        ASSERT_EQ(wx, 100);
        ASSERT_EQ(wy, 50);
    } TEST_END();

    TEST_CASE("CLI defaults interactive launches to 3D unconditionally, keeps --headless non-GL, and rejects --view 2d") {
        const ApplicationConfig def = parse_cli({});
        ASSERT_TRUE(def.gl_backend);
        ASSERT_TRUE(def.startup_error.empty());

        const ApplicationConfig hl = parse_cli({"--headless"});
        ASSERT_FALSE(hl.gl_backend);
        ASSERT_TRUE(hl.startup_error.empty());

        const ApplicationConfig v2 = parse_cli({"--view", "2d"});
        ASSERT_FALSE(v2.startup_error.empty());

        const ApplicationConfig v3 = parse_cli({"--view", "3d"});
        ASSERT_TRUE(v3.gl_backend);
        ASSERT_TRUE(v3.startup_error.empty());

        const ApplicationConfig bad = parse_cli({"--view", "iso"});
        ASSERT_FALSE(bad.startup_error.empty());
    } TEST_END();

    TEST_CASE("FramePacingPolicy requests tear-free VSync (1), rejects late-swap tearing (-1), and falls back cleanly when VSync is unavailable") {
        // Desktop presentation always requests standard tear-free VSync (1), never adaptive late-swap tearing (-1) or immediate (0).
        for (const int32_t limit : {0, 30, 60, 120, 144, -1}) {
            ASSERT_EQ(FramePacingPolicy::desired_swap_interval(limit), 1);
            ASSERT_TRUE(FramePacingPolicy::swap_interval_is_tear_free(FramePacingPolicy::desired_swap_interval(limit)));
        }

        // Only positive swap intervals guarantee tear-free vblank sync; 0 (immediate) and -1 (adaptive late-swap tearing) can tear.
        ASSERT_TRUE(FramePacingPolicy::swap_interval_is_tear_free(1));
        ASSERT_TRUE(FramePacingPolicy::swap_interval_is_tear_free(2));
        ASSERT_FALSE(FramePacingPolicy::swap_interval_is_tear_free(0));
        ASSERT_FALSE(FramePacingPolicy::swap_interval_is_tear_free(-1));
        ASSERT_FALSE(FramePacingPolicy::swap_interval_is_tear_free(-2));

        // Explicit FPS caps are always enforced regardless of VSync state or monitor refresh rate.
        for (const int32_t cap : {30, 60, 120, 144}) {
            ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(cap, true, 60), cap);
            ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(cap, false, 144), cap);
        }

        // Unlimited (0) with active tear-free VSync avoids double-throttling (returns 0).
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, true, 60), 0);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, true, 120), 0);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, true, 144), 0);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, true, 240), 0);

        // Unlimited (0) when VSync is unavailable/rejected falls back to active display refresh rate (clamped [30, 240], default 60).
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, 60), 60);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, 120), 120);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, 144), 144);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, 165), 165);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, 0), FramePacingPolicy::kDefaultRefreshHz);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, -60), FramePacingPolicy::kDefaultRefreshHz);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, 15), FramePacingPolicy::kMinFallbackRefreshHz);
        ASSERT_EQ(FramePacingPolicy::effective_software_fps_cap(0, false, 360), FramePacingPolicy::kMaxFallbackRefreshHz);

        // Uninitialized backends report swap_interval 0 and safely refuse set_swap_interval without crashing.
        Gl2dBackend uninit_gl;
        ASSERT_EQ(uninit_gl.swap_interval(), 0);
        ASSERT_FALSE(uninit_gl.set_swap_interval(1));
        Sdl2dBackend uninit_sdl;
        ASSERT_EQ(uninit_sdl.swap_interval(), 0);
        ASSERT_FALSE(uninit_sdl.set_swap_interval(1));
    } TEST_END();

    // ------------------------------------------------------------------
    // Part 2: Real hidden OpenGL Core pixel parity (Gl2dBackend vs Sdl2dBackend)
    // Run BEFORE headless Application::init so SDL_HINT_VIDEODRIVER stays untouched.
    // ------------------------------------------------------------------
    if (!require_gl && is_dummy_driver_env()) {
        std::cout << "  [SKIP] real OpenGL Core pixel parity tests skipped under SDL_VIDEODRIVER=dummy\n";
    } else {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            std::cout << "  [SKIP] SDL_Init(VIDEO) unavailable: " << SDL_GetError() << "\n";
            if (require_gl) ++g_test_failures;
        } else {
            TEST_CASE("Real OpenGL Core Gl2dBackend matches Sdl2dBackend pixels on primitives, clipping, textures, and FBO target") {
                constexpr int32_t W = 480;
                constexpr int32_t H = 200;

                // 1. Sdl2dBackend reference window
                SDL_Window* sdl_win = SDL_CreateWindow("sdl_ref", 0, 0, W, H, SDL_WINDOW_HIDDEN);
                ASSERT_TRUE(sdl_win != nullptr);
                Sdl2dBackend sdl_be;
                ASSERT_TRUE(sdl_be.init(sdl_win));
                sdl_be.set_logical_size(W, H);
                draw_primitive_scene(sdl_be);
                std::vector<uint8_t> sdl_px(static_cast<size_t>(W * H) * 4u, 0);
                ASSERT_TRUE(sdl_be.read_pixels_rgba(nullptr, sdl_px.data(), W * 4));
                sdl_be.shutdown();
                SDL_DestroyWindow(sdl_win);

                // 2. Gl2dBackend hidden OpenGL 3.3 Core window
                Gl2dBackend::configure_gl_attributes();
                SDL_Window* gl_win = SDL_CreateWindow("gl_test", 0, 0, W, H, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
                ASSERT_TRUE(gl_win != nullptr);
                Gl2dBackend gl_be;
                if (!gl_be.init(gl_win)) {
                    std::cout << "\n    Gl2dBackend::init failed: " << gl_be.last_error() << "\n";
                    SDL_DestroyWindow(gl_win);
                    ASSERT_TRUE(false);
                }
                ASSERT_EQ(gl_be.kind(), BackendKind::Gl2d);
                ASSERT_FALSE(gl_be.handles_event_scaling());
                ASSERT_TRUE(gl_be.sdl_renderer() == nullptr);
                ASSERT_TRUE(gl_be.gl_context() != nullptr);

                gl_be.set_logical_size(W, H);
                draw_primitive_scene(gl_be);
                std::vector<uint8_t> gl_px(static_cast<size_t>(W * H) * 4u, 0);
                ASSERT_TRUE(gl_be.read_pixels_rgba(nullptr, gl_px.data(), W * 4));

                // Also verify direct FBO target readback orientation (top-left green, bottom-right yellow)
                const TextureHandle fbo = gl_be.create_texture_rgba(32, 24, TextureAccess::Target);
                ASSERT_TRUE(static_cast<bool>(fbo));
                ASSERT_TRUE(gl_be.set_render_target(fbo));
                gl_be.clear(10, 20, 30, 255);
                gl_be.fill_rect(SDL_Rect{0, 0, 4, 4}, Color4u8{0, 255, 0, 255}, BlendMode::None);
                gl_be.fill_rect(SDL_Rect{28, 20, 4, 4}, Color4u8{255, 255, 0, 255}, BlendMode::None);
                std::vector<uint8_t> fbo_px(32u * 24u * 4u, 0);
                ASSERT_TRUE(gl_be.read_pixels_rgba(nullptr, fbo_px.data(), 32 * 4));
                ASSERT_EQ(fbo_px[0], uint8_t{0});
                ASSERT_EQ(fbo_px[1], uint8_t{255});
                ASSERT_EQ(fbo_px[2], uint8_t{0});
                const size_t br = (23u * 32u + 31u) * 4u;
                ASSERT_EQ(fbo_px[br + 0], uint8_t{255});
                ASSERT_EQ(fbo_px[br + 1], uint8_t{255});
                ASSERT_EQ(fbo_px[br + 2], uint8_t{0});
                gl_be.set_render_target(TextureHandle{});
                gl_be.destroy_texture(fbo);

                gl_be.shutdown();
                SDL_DestroyWindow(gl_win);

                // Allow <= 1 LSB channel diff for float GPU alpha blending vs integer software blending
                const PixelDiff diff = compare_rgba(sdl_px, gl_px, 1);
                if (diff.differing_pixels > 0) {
                    std::cout << "\n    primitive parity diff: " << diff.differing_pixels
                              << " px > tol=1 (max channel diff=" << diff.max_channel_diff << ")\n";
                }
                ASSERT_EQ(diff.differing_pixels, size_t{0});
            } TEST_END();

            TEST_CASE("Real OpenGL Core Renderer::render_world_image and full frame match Sdl2dBackend on TINY.LVL") {
                ants::assets::AssetArchive arc;
                ASSERT_TRUE(arc.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
                ants::assets::LevelData lvl;
                ASSERT_TRUE(lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TINY.LVL"));
                ants::sim::SimulationEngine sim;
                sim.init(lvl, 1337u);

                // 1. Sdl2dBackend render_world_image + 640x480 frame
                SDL_Window* sdl_win = SDL_CreateWindow("sdl_world", 0, 0, 640, 480, SDL_WINDOW_HIDDEN);
                ASSERT_TRUE(sdl_win != nullptr);
                Renderer sdl_r;
                ASSERT_TRUE(sdl_r.init(sdl_win, arc, BackendKind::Sdl2d));
                sdl_r.set_canvas_size(640, 480);
                sdl_r.set_level(lvl);
                sdl_r.pin_animation_clock(0);
                ants::app::WorldImage sdl_img;
                std::string why;
                ASSERT_TRUE(sdl_r.render_world_image(lvl, sim.get_world_state(), sim.grid(), sdl_img, &why));
                sdl_r.begin_frame();
                sdl_r.render_world(sim.get_world_state(), sim.grid(), -1);
                std::vector<uint8_t> sdl_frame(640u * 480u * 4u, 0);
                ASSERT_TRUE(sdl_r.backend()->read_pixels_rgba(nullptr, sdl_frame.data(), 640 * 4));
                sdl_r.shutdown();
                SDL_DestroyWindow(sdl_win);

                // 2. Gl2dBackend render_world_image + 640x480 frame
                Gl2dBackend::configure_gl_attributes();
                SDL_Window* gl_win = SDL_CreateWindow("gl_world", 0, 0, 640, 480, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
                ASSERT_TRUE(gl_win != nullptr);
                Renderer gl_r;
                ASSERT_TRUE(gl_r.init(gl_win, arc, BackendKind::Gl2d));
                gl_r.set_canvas_size(640, 480);
                gl_r.set_level(lvl);
                gl_r.pin_animation_clock(0);
                ants::app::WorldImage gl_img;
                ASSERT_TRUE(gl_r.render_world_image(lvl, sim.get_world_state(), sim.grid(), gl_img, &why));
                gl_r.begin_frame();
                gl_r.render_world(sim.get_world_state(), sim.grid(), -1);
                std::vector<uint8_t> gl_frame(640u * 480u * 4u, 0);
                ASSERT_TRUE(gl_r.backend()->read_pixels_rgba(nullptr, gl_frame.data(), 640 * 4));
                // The hotkey reads the rendered frame before present, including the latest draw.
                gl_r.fill_rect(10, 10, 8, 8, {17, 99, 201, 255});
                const auto shot = gl_r.read_screenshot();
                ASSERT_EQ(shot.width, 640);
                ASSERT_EQ(shot.height, 480);
                const size_t sample = (12u * 640u + 12u) * 4u;
                ASSERT_EQ(shot.rgba[sample], 17);
                ASSERT_EQ(shot.rgba[sample + 1u], 99);
                ASSERT_EQ(shot.rgba[sample + 2u], 201);
                gl_r.shutdown();
                SDL_DestroyWindow(gl_win);

                ASSERT_EQ(sdl_img.width, gl_img.width);
                ASSERT_EQ(sdl_img.height, gl_img.height);
                const PixelDiff world_diff = compare_rgba(sdl_img.rgba, gl_img.rgba, 0);
                if (world_diff.differing_pixels > 0) {
                    std::cout << "\n    render_world_image diff: " << world_diff.differing_pixels
                              << " px (max diff=" << world_diff.max_channel_diff << ")\n";
                }
                ASSERT_EQ(world_diff.differing_pixels, size_t{0});

                const PixelDiff frame_diff = compare_rgba(sdl_frame, gl_frame, 0);
                if (frame_diff.differing_pixels > 0) {
                    std::cout << "\n    640x480 world frame diff: " << frame_diff.differing_pixels
                              << " px (max diff=" << frame_diff.max_channel_diff << ")\n";
                }
                ASSERT_EQ(frame_diff.differing_pixels, size_t{0});
            } TEST_END();

            TEST_CASE("Real OpenGL Core Gl2dBackend floating text maintains consistent physical scaling across 1x and 2x output sizes") {
                ants::assets::AssetArchive arc;
                ASSERT_TRUE(arc.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
                constexpr int32_t kCw = 960;
                constexpr int32_t kCh = 540;
                auto render_and_measure = [&](int32_t out_w, int32_t out_h, double& w_norm, double& h_norm, double& cx_norm, double& cy_norm) {
                    Gl2dBackend::configure_gl_attributes();
                    SDL_Window* win = SDL_CreateWindow("gl_hidpi_text", 0, 0, out_w, out_h, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
                    ASSERT_TRUE(win != nullptr);
                    Renderer r;
                    ASSERT_TRUE(r.init(win, arc, BackendKind::Gl2d));
                    r.set_canvas_size(kCw, kCh);
                    r.set_classic_numbers(false);
                    ASSERT_TRUE(r.font_numbers());

                    int32_t actual_w = 0, actual_h = 0;
                    ASSERT_TRUE(r.get_output_size(actual_w, actual_h));
                    ASSERT_TRUE(actual_w > 0 && actual_h > 0);

                    r.begin_frame();
                    r.fill_rect(0, 0, kCw, kCh, ants::assets::ColorRGBA{16, 20, 28, 255});
                    std::vector<uint8_t> bg(static_cast<size_t>(actual_w) * static_cast<size_t>(actual_h) * 4u, 0);
                    ASSERT_TRUE(r.backend()->read_pixels_rgba(nullptr, bg.data(), actual_w * 4));

                    r.begin_frame();
                    r.fill_rect(0, 0, kCw, kCh, ants::assets::ColorRGBA{16, 20, 28, 255});
                    ASSERT_TRUE(r.draw_number_text("+250", 480, 270, 120, 15, ants::app::NumberAlign::Centre,
                                                   ants::assets::ColorRGBA{255, 224, 108, 255}, true));
                    std::vector<uint8_t> fg(static_cast<size_t>(actual_w) * static_cast<size_t>(actual_h) * 4u, 0);
                    ASSERT_TRUE(r.backend()->read_pixels_rgba(nullptr, fg.data(), actual_w * 4));

                    int32_t x0 = actual_w, y0 = actual_h, x1 = -1, y1 = -1;
                    for (int32_t y = 0; y < actual_h; ++y) {
                        for (int32_t x = 0; x < actual_w; ++x) {
                            const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(actual_w) + static_cast<size_t>(x)) * 4u;
                            if (std::abs(static_cast<int>(fg[off + 0]) - static_cast<int>(bg[off + 0])) > 10 ||
                                std::abs(static_cast<int>(fg[off + 1]) - static_cast<int>(bg[off + 1])) > 10 ||
                                std::abs(static_cast<int>(fg[off + 2]) - static_cast<int>(bg[off + 2])) > 10) {
                                x0 = std::min(x0, x);
                                y0 = std::min(y0, y);
                                x1 = std::max(x1, x);
                                y1 = std::max(y1, y);
                            }
                        }
                    }
                    ASSERT_TRUE(x1 >= x0 && y1 >= y0);
                    w_norm = static_cast<double>(x1 - x0 + 1) / static_cast<double>(actual_w);
                    h_norm = static_cast<double>(y1 - y0 + 1) / static_cast<double>(actual_h);
                    cx_norm = static_cast<double>(x0 + x1) * 0.5 / static_cast<double>(actual_w);
                    cy_norm = static_cast<double>(y0 + y1) * 0.5 / static_cast<double>(actual_h);

                    r.shutdown();
                    SDL_DestroyWindow(win);
                };

                double w1 = 0.0, h1 = 0.0, cx1 = 0.0, cy1 = 0.0;
                double w2 = 0.0, h2 = 0.0, cx2 = 0.0, cy2 = 0.0;
                render_and_measure(960, 540, w1, h1, cx1, cy1);
                render_and_measure(1920, 1080, w2, h2, cx2, cy2);
                ASSERT_NEAR(w1, w2, 0.008);
                ASSERT_NEAR(h1, h2, 0.008);
                ASSERT_NEAR(cx1, cx2, 0.004);
                ASSERT_NEAR(cy1, cy2, 0.004);
            } TEST_END();

            TEST_CASE("Opaque presentation preserves default RGB and the bound offscreen framebuffer") {
                Gl2dBackend::configure_gl_attributes();
                std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
                    SDL_CreateWindow("gl_alpha", 0, 0, 320, 240, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN), SDL_DestroyWindow);
                SDL_Window* win = window.get();
                ASSERT_TRUE(win != nullptr);
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
                const auto desktop = compute_win32_dwm_composition_plan(true, false, true, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP);
                ants::app::apply_win32_dwm_composition(win, desktop);
                ASSERT_TRUE((SDL_GetWindowFlags(win) & SDL_WINDOW_HIDDEN) != 0);
#endif
                Gl2dBackend gl_b;
                ASSERT_TRUE(gl_b.init(win));
                ASSERT_FALSE(gl_b.opaque_backbuffer_alpha());
                int32_t w = 0, h = 0;
                gl_b.get_output_size(w, h);
                ASSERT_TRUE(w >= 100 && h >= 80);
                gl_b.set_logical_size(w, h);
                gl_b.clear(18, 42, 99, 0);
                gl_b.fill_rect(SDL_Rect{20, 20, 80, 60}, Color4u8{200, 110, 40, 64}, BlendMode::None);
                const SDL_Rect clip{10, 10, 40, 40};
                gl_b.set_clip_rect(&clip);
                std::vector<uint8_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
                ASSERT_TRUE(gl_b.read_pixels_rgba(nullptr, pixels.data(), w * 4));
                auto expected = pixels;
                for (size_t i = 0; i < expected.size(); i += 4u) {
                    const size_t x = (i / 4u) % static_cast<size_t>(w);
                    const size_t y = (i / 4u) / static_cast<size_t>(w);
                    const bool inside = x >= 20u && x < 100u && y >= 20u && y < 80u;
                    ASSERT_EQ(pixels[i], inside ? 200 : 18);
                    ASSERT_EQ(pixels[i + 1u], inside ? 110 : 42);
                    ASSERT_EQ(pixels[i + 2u], inside ? 40 : 99);
                    ASSERT_EQ(pixels[i + 3u], inside ? 64 : 0);
                    expected[i + 3u] = 255;
                }

                const auto target = gl_b.create_texture_rgba(8, 8, TextureAccess::Target);
                ASSERT_TRUE(target && gl_b.set_render_target(target));
                gl_b.clear(7, 8, 9, 17);
                ants::gl::GLint before = 0, after = 0;
                ants::gl::get_integerv(ants::gl::kFramebufferBinding, &before);
                ASSERT_NE(before, 0);
                // Target clear disables scissoring. Reinstate a real GL clip to exercise the full-surface clear.
                ants::gl::enable(ants::gl::kScissorTest);
                ants::gl::scissor(clip.x, clip.y, clip.w, clip.h);
                gl_b.set_opaque_backbuffer_alpha(true);
                ASSERT_TRUE(gl_b.opaque_backbuffer_alpha());
                gl_b.enforce_opaque_default_backbuffer_alpha();
                ants::gl::get_integerv(ants::gl::kFramebufferBinding, &after);
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(before, after);
                ASSERT_EQ(gl_b.get_render_target(), target);
                uint8_t offscreen[8 * 8 * 4]{};
                ASSERT_TRUE(gl_b.read_pixels_rgba(nullptr, offscreen, 8 * 4));
                for (size_t i = 3; i < sizeof(offscreen); i += 4u) ASSERT_EQ(offscreen[i], 17);
                ASSERT_TRUE(gl_b.set_render_target(TextureHandle{}));
                ASSERT_TRUE(gl_b.read_pixels_rgba(nullptr, pixels.data(), w * 4));
                ASSERT_EQ(pixels, expected);
                const int32_t interval = gl_b.swap_interval();
                gl_b.set_present_sync(true);
                gl_b.present();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_NE(gl_b.swap_interval(), -1);
                ASSERT_EQ(gl_b.swap_interval(), interval);
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
                ants::app::apply_win32_dwm_composition(win, compute_win32_dwm_composition_plan(true, false, true, SDL_WINDOW_OPENGL));
                ASSERT_TRUE((SDL_GetWindowFlags(win) & SDL_WINDOW_HIDDEN) != 0);
#endif
                gl_b.shutdown();
                ASSERT_FALSE(gl_b.opaque_backbuffer_alpha());
            } TEST_END();

            TEST_CASE("Real OpenGL Core Gl2dBackend initializes tear-free VSync (never adaptive -1) and supports swap interval re-apply") {
                Gl2dBackend::configure_gl_attributes();
                SDL_Window* win = SDL_CreateWindow("gl_vsync", 0, 0, 320, 240, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
                ASSERT_TRUE(win != nullptr);
                Gl2dBackend gl_b;
                ASSERT_TRUE(gl_b.init(win));
                // Must never leave adaptive late-swap tearing (-1) enabled on init.
                ASSERT_TRUE(gl_b.swap_interval() != -1);
                if (gl_b.set_swap_interval(1)) {
                    const int32_t active = gl_b.swap_interval();
                    // Some headless/virtual GL drivers accept SetSwapInterval(1) while still reporting 0,
                    // but no compliant driver may report adaptive tearing (-1).
                    ASSERT_TRUE(active == 1 || active == 0);
                    if (active == 1) {
                        ASSERT_TRUE(FramePacingPolicy::swap_interval_is_tear_free(active));
                    }
                }
                if (gl_b.set_swap_interval(0)) {
                    ASSERT_EQ(gl_b.swap_interval(), 0);
                    ASSERT_FALSE(FramePacingPolicy::swap_interval_is_tear_free(gl_b.swap_interval()));
                    if (gl_b.set_swap_interval(FramePacingPolicy::desired_swap_interval(0))) {
                        ASSERT_TRUE(gl_b.swap_interval() != -1);
                    }
                }
                gl_b.shutdown();
                SDL_DestroyWindow(win);
            } TEST_END();

            SDL_Quit();
        }
    }

    TEST_CASE("Headless mode stays on Sdl2dBackend even when --gl-backend is requested") {
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.gl_backend = true;
        cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        cfg.default_map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TINY.LVL";
        cfg.start_in_map_select = false;
        Application app;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_FALSE(app.win32_dwm_composition_plan().extend_frame);
        ASSERT_FALSE(app.renderer().opaque_backbuffer_alpha());
        ASSERT_EQ(app.renderer().backend_kind(), BackendKind::Sdl2d);
        ASSERT_TRUE(app.renderer().get_sdl_renderer() != nullptr);
        ASSERT_TRUE(app.renderer().handles_event_scaling());
        app.shutdown();
    } TEST_END();

    std::cout << "Summary: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
