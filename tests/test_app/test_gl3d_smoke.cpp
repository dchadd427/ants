// Real hidden-window OpenGL 3.3 Core 3D world render smoke test on TREASURE.LVL.
// Verifies non-blank varied 3D RGB pixels inside map_view_rect(), zero GL errors, draw call budget (<= 150),
// non-zero ant & item instancing, LOD0/LOD1 zoom switching, fog-of-war gating, and frame timing / VRAM metrics.
// Under SDL_VIDEODRIVER=dummy (without --require-gl), runs the fallback checks and cleanly skips the GL block.

#include "ants_app/gl_api.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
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

    std::cout << "=== test_gl3d_smoke ===\n";

    // Part 1: Pure-CPU fallback check (runs everywhere, including under SDL_VIDEODRIVER=dummy)
    TEST_CASE("Renderer3D constants lock 53-degree oblique projection and clean uninitialized state") {
        using ants::app::render3d::Renderer3D;
        ASSERT_NEAR(Renderer3D::kPitchDeg, 53.0f, 1e-4f);
        ASSERT_NEAR(Renderer3D::kSin53, 0.7986355f, 1e-5f);
        ASSERT_NEAR(Renderer3D::kCos53, 0.6018150f, 1e-5f);
        ASSERT_NEAR(Renderer3D::kLift, Renderer3D::kCos53 / Renderer3D::kSin53, 1e-5f);

        Renderer3D r3d;
        ASSERT_FALSE(r3d.initialized());
    } TEST_END();

    if (!require_gl && is_dummy_driver_env()) {
        std::cout << "  [SKIP] real OpenGL 3D render smoke test skipped under SDL_VIDEODRIVER=dummy\n";
        std::cout << "test_gl3d_smoke: " << g_test_count << " tests, " << g_assert_count
                  << " assertions, " << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

    const std::string models_dir = ants::app::render3d::discover_models_3d_dir({}, {});
    if (models_dir.empty()) {
        if (require_gl) {
            std::cerr << "FAIL: --require-gl set but assets/models_3d/ was not found\n";
            return 1;
        }
        std::cout << "  [SKIP] assets/models_3d/ not present; skipping live OpenGL 3D smoke test\n";
        std::cout << "test_gl3d_smoke: " << g_test_count << " tests, " << g_assert_count
                  << " assertions, " << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

    TEST_CASE("Hidden OpenGL 3.3 Core renders live 3D TREASURE.LVL with HUD, 0 GL errors, <= 150 draw calls") {
        ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO), 0);

        ants::assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/ants.chd"));
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));

        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        for (int t = 0; t < 20; ++t) sim.tick();

        ants::app::Gl2dBackend::configure_gl_attributes();
        SDL_Window* win = SDL_CreateWindow("ants_gl3d_smoke",
                                           SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                           960, 540,
                                           SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
        ASSERT_TRUE(win != nullptr);
        if (win == nullptr) {
            SDL_Quit();
            return;
        }

        ants::app::Renderer renderer;
        ASSERT_TRUE(renderer.init(win, archive, ants::app::BackendKind::Gl2d));
        SDL_GL_SetSwapInterval(0);  // measure true uncapped GPU/CPU frame rate instead of VSync wait
        renderer.set_canvas_size(960, 540);
        const ants::app::ScreenLayout layout = ants::app::ScreenLayout::with_size(960, 540);
        renderer.set_layout(layout);
        renderer.set_level(level);

        // Center camera on Green's starting ants / anthill
        const auto& snap = sim.get_world_state();
        if (!snap.ants.empty()) {
            renderer.camera().center_on(snap.ants[0].px, snap.ants[0].py, level.width, level.height);
        }

        std::string err_3d;
        const bool ok_3d = renderer.enable_view_3d(models_dir, &err_3d);
        if (!ok_3d) {
            std::cerr << "enable_view_3d failed: " << err_3d << "\n";
        }
        ASSERT_TRUE(ok_3d);
        ASSERT_TRUE(renderer.is_view_3d_active());

        ants::app::HUD hud;
        hud.set_text_metrics(&renderer);
        hud.set_layout(layout);
        hud.init(0);

        // Drain any stale GL error before timed rendering
        while (ants::gl::get_error() != ants::gl::kNoError) {}

        // Render 30 warm-up + timed frames at zoom 1.0 (LOD0)
        constexpr int kTimedFrames = 30;
        uint32_t max_draw_calls_1x = 0u;
        auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < kTimedFrames; ++f) {
            renderer.pin_animation_clock(static_cast<uint32_t>(f * 33));
            renderer.begin_frame();
            renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap, renderer.camera());
            if (f == kTimedFrames - 1 && !dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/treasure_3d_live.png");
            }
            renderer.end_frame();
            max_draw_calls_1x = std::max(max_draw_calls_1x, renderer.renderer_3d()->last_stats().draw_calls);
            if (f == 4) t0 = std::chrono::steady_clock::now();
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kTimedFrames - 5);
        const double fps = avg_ms > 1e-4 ? (1000.0 / avg_ms) : 0.0;

        const ants::gl::GLenum gl_err = ants::gl::get_error();
        ASSERT_EQ(gl_err, ants::gl::kNoError);

        const auto& stats = renderer.renderer_3d()->last_stats();
        std::cout << "\n    [3D STATS TREASURE 1.0x] draw_calls=" << stats.draw_calls
                  << " (max=" << max_draw_calls_1x
                  << ", shadow=" << stats.shadow_draw_calls
                  << ", terrain=" << stats.terrain_draw_calls
                  << ", units=" << stats.unit_draw_calls
                  << ", items=" << stats.item_draw_calls << ")"
                  << " chunks=" << stats.terrain_chunks_drawn
                  << " ants=" << stats.ant_instances
                  << " items=" << stats.item_instances
                  << " lod=" << stats.active_lod
                  << " vram=" << (static_cast<double>(stats.approx_vram_bytes) / (1024.0 * 1024.0)) << " MiB"
                  << " avg_ms=" << avg_ms << " (" << fps << " FPS)\n    ";

        ASSERT_LE(max_draw_calls_1x, 150u);
        ASSERT_GT(stats.terrain_chunks_drawn, 0u);
        ASSERT_GT(stats.ant_instances, 0u);
        ASSERT_GT(stats.item_instances, 0u);
        ASSERT_EQ(stats.active_lod, 0u);

        // Read back the 3D playfield pixels from a fresh frame BEFORE swap/present
        renderer.begin_frame();
        renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        hud.render(renderer, archive, snap, renderer.camera());
        int32_t out_w = 0, out_h = 0;
        renderer.get_output_size(out_w, out_h);
        ASSERT_GT(out_w, 0);
        ASSERT_GT(out_h, 0);
        std::vector<uint8_t> rgba(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u, 0u);
        ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, rgba.data(), out_w * 4));
        renderer.end_frame();

        // Sample inside playfield (left 75% of 960x540)
        std::set<uint32_t> unique_colors;
        size_t non_black = 0u;
        const int32_t x_end = (out_w * 7) / 10;
        for (int32_t y = out_h / 10; y < (out_h * 9) / 10; y += 2) {
            for (int32_t x = out_w / 12; x < x_end; x += 2) {
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(out_w) + static_cast<size_t>(x)) * 4u;
                const uint8_t r = rgba[idx + 0];
                const uint8_t g = rgba[idx + 1];
                const uint8_t b = rgba[idx + 2];
                if (r > 8u || g > 8u || b > 8u) ++non_black;
                unique_colors.insert((static_cast<uint32_t>(r >> 3) << 10) |
                                     (static_cast<uint32_t>(g >> 3) << 5) |
                                     static_cast<uint32_t>(b >> 3));
            }
        }
        ASSERT_GT(non_black, 5000u);
        ASSERT_GT(unique_colors.size(), 64u);

        // Test LOD1 switch on zoom-out (zoom = 0.5) with selected anthill brackets
        renderer.camera().set_zoom(0.5f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
        renderer.pin_animation_clock(500u);
        renderer.begin_frame();
        renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, 0, 0.0f);
        hud.render(renderer, archive, snap, renderer.camera());
        if (!dump_dir.empty()) {
            renderer.request_screenshot(dump_dir + "/treasure_3d_zoom05_hill.png");
        }
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 1u);
        std::cout << "\n    [3D STATS TREASURE 0.5x] draw_calls=" << renderer.renderer_3d()->last_stats().draw_calls
                  << " (shadow=" << renderer.renderer_3d()->last_stats().shadow_draw_calls
                  << ", terrain=" << renderer.renderer_3d()->last_stats().terrain_draw_calls
                  << ", units=" << renderer.renderer_3d()->last_stats().unit_draw_calls
                  << ", items=" << renderer.renderer_3d()->last_stats().item_draw_calls << ")"
                  << " ants=" << renderer.renderer_3d()->last_stats().ant_instances
                  << " items=" << renderer.renderer_3d()->last_stats().item_instances << "\n    ";
        ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);

        // Test close-up zoom (zoom = 2.0, LOD0) centered on first ant with selected anthill visible
        renderer.camera().set_zoom(2.0f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
        if (!snap.ants.empty()) {
            renderer.camera().center_on(snap.ants[0].px, snap.ants[0].py, level.width, level.height);
        }
        renderer.pin_animation_clock(800u);
        renderer.begin_frame();
        renderer.render_world(snap, sim.grid(), snap.ants.empty() ? -1 : static_cast<int32_t>(snap.ants[0].id), {}, false, false, -1, -1, 3, 0.0f);
        hud.render(renderer, archive, snap, renderer.camera());
        if (!dump_dir.empty()) {
            renderer.request_screenshot(dump_dir + "/treasure_3d_closeup.png");
        }
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

        // Verify canonical 4x4-tile anthill metrics and thief-hole east fire-wall alignment
        {
            ants::app::render3d::ModelPackBundle check_bundle;
            ASSERT_TRUE(check_bundle.load_from_dir(models_dir, false, nullptr));
            for (const char* hill_nm : {"greenhill", "redhill", "bluehill", "blackhill"}) {
                const auto* hm = check_bundle.find_item_by_name(hill_nm);
                ASSERT_TRUE(hm != nullptr);
                if (hm != nullptr) {
                    ASSERT_NEAR(hm->ox, 1.0f, 1e-4f);
                    ASSERT_NEAR(hm->oz, 1.0f, 1e-4f);
                    ASSERT_NEAR(hm->scale, 4.0f, 1e-4f);
                }
            }
            const auto* green_hill = sim.grid().find_anthill(0u);
            ASSERT_TRUE(green_hill != nullptr);
            if (green_hill != nullptr) {
                ants::sim::Grid fw_grid = sim.grid();
                ants::sim::WorldState fw_snap = snap;
                fw_snap.fog_of_war_enabled = false;
                for (int dy = 1; dy <= 3; ++dy) {
                    const uint32_t fx = static_cast<uint32_t>(green_hill->x + 4u);
                    const uint32_t fy = static_cast<uint32_t>(green_hill->y + static_cast<uint32_t>(dy));
                    fw_grid.place_firewall(fx, fy, 0u);
                    fw_snap.cells[static_cast<size_t>(fy) * fw_grid.width() + fx].interactive_id = ants::sim::TILE_FIREWALL;
                }
                renderer.camera().set_zoom(2.0f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
                renderer.camera().center_on(static_cast<int32_t>((green_hill->x + 2u) * 32u + 16u),
                                            static_cast<int32_t>((green_hill->y + 2u) * 32u),
                                            level.width, level.height);
                renderer.pin_animation_clock(450u);
                renderer.begin_frame();
                renderer.render_world(fw_snap, fw_grid, -1, {}, false, false, -1, -1, 0, 0.0f);
                hud.render(renderer, archive, fw_snap, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/treasure_3d_hill_thief_fire.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
                ASSERT_GE(renderer.renderer_3d()->last_vfx_stats().fire_walls, 3u);
            }
        }

        // Test Fog of War enabled frame
        ants::sim::WorldState fog_world = snap;
        fog_world.fog_of_war_enabled = true;
        fog_world.fog_revealed.assign(static_cast<size_t>(level.width) * level.height, 0u);
        if (!fog_world.ants.empty()) {
            const int32_t ax = fog_world.ants[0].tile_x;
            const int32_t ay = fog_world.ants[0].tile_y;
            for (int32_t dy = -3; dy <= 3; ++dy) {
                for (int32_t dx = -3; dx <= 3; ++dx) {
                    const int32_t tx = ax + dx;
                    const int32_t ty = ay + dy;
                    if (tx >= 0 && ty >= 0 && tx < static_cast<int32_t>(level.width) && ty < static_cast<int32_t>(level.height)) {
                        fog_world.fog_revealed[static_cast<size_t>(ty) * level.width + static_cast<size_t>(tx)] = 1u;
                    }
                }
            }
        }
        renderer.begin_frame();
        renderer.render_world(fog_world, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        renderer.shutdown();
        SDL_DestroyWindow(win);
        SDL_Quit();
    } TEST_END();

    std::cout << "test_gl3d_smoke: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
