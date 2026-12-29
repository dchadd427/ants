// Real hidden-window OpenGL 3.3 Core 3D world render smoke test on TREASURE.LVL.
// Verifies non-blank varied 3D RGB pixels inside map_view_rect(), zero GL errors, draw call budget (<= 150),
// non-zero ant & item instancing, LOD0/LOD1 zoom switching, fog-of-war gating, and frame timing / VRAM metrics.
// Under SDL_VIDEODRIVER=dummy (without --require-gl), runs the fallback checks and cleanly skips the GL block.

#include "ants_app/game_menu.hpp"
#include "ants_app/game_menu_panel.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/death_skull_3d.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render3d/units_3d.hpp"
#include "../../src/ants_app/render3d/anthill_ambient.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/effect_specs.hpp"
#include "ants_sim/movement_tables.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "gl3d_smoke.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace gl3d_smoke;

namespace {

void test_food_masks(const std::string& dir) {
    using namespace ants::app::render3d;
    BiteTile mask{}, footprint{};
    mask.fill(255);
    footprint.fill(1);
    for (int percent = 100; percent >= 5; --percent) {
        const auto old = mask;
        erode_food(mask, footprint, static_cast<float>(percent) * .01f, static_cast<float>(percent) * .77f, true);
        BiteTile visited{};
        std::vector<size_t> queue{495};
        visited[495] = 1;
        auto visit = [&](size_t i) {
            if (!visited[i] && mask[i] >= 128) {
                visited[i] = 1;
                queue.push_back(i);
            }
        };
        for (size_t k = 0; k < queue.size(); ++k) {
            const auto i = queue[k];
            if (i % 32) visit(i - 1);
            if (i % 32 < 31) visit(i + 1);
            if (i >= 32) visit(i - 32);
            if (i < 992) visit(i + 32);
        }
        for (size_t i = 0; i < mask.size(); ++i) {
            ASSERT_LE(mask[i], old[i]);
            ASSERT_EQ(visited[i] != 0, mask[i] >= 128);
        }
        ASSERT_EQ(queue.size(), static_cast<size_t>((1024 * percent + 50) / 100));
    }
    for (auto name : {"fdcer1", "fdfrl1", "fdskit1", "fdpezb1"})
        ASSERT_TRUE(!food_tint(name));
    BiteTile rejoin{}, repeat{};
    rejoin.fill(255);
    repeat.fill(255);
    erode_food(rejoin, footprint, .4f, .25f, false);
    erode_food(repeat, footprint, .4f, .25f, false);
    ASSERT_TRUE(rejoin == repeat);
    ASSERT_EQ(std::count_if(rejoin.begin(), rejoin.end(), [](uint8_t x) { return x >= 128; }), 410);
    BiteTile east{}, west{};
    east.fill(255);
    west.fill(255);
    erode_food(east, footprint, .7f, 0.f, true);
    erode_food(west, footprint, .7f, 3.14159f, true);
    ASSERT_TRUE(east[15 * 32 + 28] < 128 && west[15 * 32 + 28] >= 128);
    ASSERT_TRUE(west[15 * 32 + 3] < 128 && east[15 * 32 + 3] >= 128);
    if (dir.empty()) return;
    ModelPackBundle bundle;
    ASSERT_TRUE(bundle.load_from_dir(dir, false));
    for (std::string name : {"fdchick1", "fdpmeat1", "fdcornd1", "fdchoc1", "fdsuckr1", "fdfish1"}) {
        const uint8_t* data = nullptr;
        size_t bytes = 0;
        ASSERT_TRUE(bundle.items_pack().read_entry(name + ".glb", data, bytes));
        BakedGltfCpu cpu;
        ASSERT_TRUE(bake_glb_cpu(data, bytes, false, cpu, nullptr, 24.f, name));
        size_t protected_count = 0;
        for (const auto& v : cpu.vertices) {
            const bool solid = (v.flags & kRigidFlagInedible) != 0;
            if (solid) ++protected_count;
            // Material indices in the shipped Studio and Compact GLBs.
            if (name == "fdchick1") ASSERT_EQ(solid, v.mat_idx + 1u != cpu.material_count);
            if (name == "fdpmeat1") ASSERT_EQ(solid, cpu.material_count == 5u ? v.mat_idx != 4 : (v.mat_idx == 1 || v.mat_idx == 3));
            if (name == "fdcornd1") ASSERT_EQ(solid, cpu.material_count == 4u ? v.mat_idx == 0 : v.mat_idx == 5);
            if (name == "fdsuckr1" && cpu.material_count == 2u) ASSERT_EQ(solid, v.mat_idx == 1);
            if (name == "fdfish1" && cpu.material_count == 3u) ASSERT_EQ(solid, v.mat_idx != 2);
        }
        if (name != "fdfish1" || cpu.material_count == 3u) ASSERT_GT(protected_count, 0u);
        ASSERT_TRUE(protected_count < cpu.vertices.size());
        for (size_t i = 2; i < cpu.indices.size(); i += 3) {
            const auto flag = [&](size_t j) { return cpu.vertices[cpu.indices[j]].flags & kRigidFlagInedible; };
            ASSERT_EQ(flag(i), flag(i - 1));
            ASSERT_EQ(flag(i), flag(i - 2));
        }
    }
}

// ES3-compatible desktop drivers can compile and link the actual WebGL sources.
void test_bite_es(const char* vs, const char* fs) {
    using namespace ants::app::render3d;
    namespace gl = ants::gl;
    const auto vert = preprocess_glsl(vs, ShaderStage::Vertex, true);
    const auto frag = preprocess_glsl(fs, ShaderStage::Fragment, true);
    ASSERT_TRUE(vert.find("#version 300 es") == 0u && vert.find("#define ANTS_WEBGL") != std::string::npos);
    ASSERT_TRUE(frag.find("biteCoverage();") != std::string::npos);
    if (!SDL_GL_ExtensionSupported("GL_ARB_ES3_compatibility")) return;
    const auto program = gl::create_program();
    for (const auto& source : {vert, frag}) {
        const auto shader = gl::create_shader(source == vert ? gl::kVertexShader : gl::kFragmentShader);
        const char* ptr = source.c_str();
        gl::shader_source(shader, 1, &ptr, nullptr);
        gl::compile_shader(shader);
        gl::GLint ok = 0;
        gl::get_shader_iv(shader, gl::kCompileStatus, &ok);
        if (!ok) {
            char log[2048]{};
            gl::get_shader_info_log(shader, 2048, nullptr, log);
            std::cerr << log;
        }
        ASSERT_TRUE(ok);
        gl::attach_shader(program, shader);
        gl::delete_shader(shader);
    }
    gl::link_program(program);
    gl::GLint linked = 0;
    gl::get_program_iv(program, gl::kLinkStatus, &linked);
    ASSERT_TRUE(linked);
    gl::delete_program(program);
    std::cout << " ES300 linked=" << linked;
}

void food_proof(ants::app::Renderer& renderer, const ants::assets::AssetArchive& archive, const std::string& file) {
    using namespace ants::app::render3d;
    auto& r = *renderer.renderer_3d();
    test_bite_es(Renderer3D::pbr_vs_source(), Renderer3D::pbr_fs_source());
    test_bite_es(Renderer3D::shadow_vs_source(), Renderer3D::shadow_fs_source());
    ants::sim::Grid grid;
    ASSERT_TRUE(grid.init_empty(48, 48));
    ants::sim::WorldState world{};
    world.width = world.height = 48;
    world.cells = grid.cells();
    world.ants.resize(1);
    auto& ant = world.ants.front();
    ant.state = ants::sim::UnitState::HarvestingFood;
    FoodBiteAtlas3D atlas;
    ASSERT_TRUE(atlas.init());
    FoodProfile profile{};
    profile.width = profile.depth = 1.f;
    profile.footprint.fill(1);
    profile.spans.resize(96 * 96, {0.f, .5f});
    grid.food_objects_mut() = {{24, 24, 100, 1, 40, {100, 0}, {390, 0x7ffe}}};
    auto& f = grid.food_objects_mut().front();
    auto update = [&](float now) {
        atlas.begin(grid, now);
        if (f.remaining) atlas.track(f, grid, world, profile, 24.f, 0.f, 24.f, 1.f);
        return atlas.finish();
    };
    ASSERT_TRUE(update(1.f));
    ASSERT_TRUE(atlas.crumbs().empty());
    ASSERT_FALSE(update(1.1f));
    f.remaining = 39;
    ASSERT_TRUE(update(1.2f));
    VfxFrameData particles;
    collect_food_crumbs(atlas.crumbs(), 1.3f, particles);
    ASSERT_EQ(particles.alpha_billboards.size(), 7u);
    particles.alpha_billboards.clear();
    collect_food_crumbs(atlas.crumbs(), 2.f, particles);
    ASSERT_EQ(particles.alpha_billboards.size(), 3u);
    f.remaining = 40;
    ASSERT_TRUE(update(.5f));
    ASSERT_TRUE(atlas.crumbs().empty());
    f.remaining = 0;
    ASSERT_TRUE(update(.6f));
    ASSERT_TRUE(atlas.crumbs().empty());
    atlas.shutdown();
    ants::app::SceneLevelCache cache;
    cache.archive_anim_count = archive.animation_count();
    ants::app::SceneList scene;
    scene.map_width = scene.map_height = 48;
    Render3DViewParams view;
    view.output_w = view.canvas_w = view.viewport_w = 960;
    view.output_h = view.canvas_h = view.viewport_h = 540;
    view.covered = view.picture = {0, 0, 960, 540};
    view.shadows_enabled = true;
    constexpr int w = 400, h = 300;
    constexpr int header = 52;
    std::vector<uint8_t> sheet(4 * w * (5 * h + header) * 3);
    std::vector<uint8_t> pixels(960 * 540 * 4);
    constexpr uint16_t ids[] = {390, 253, 382, 357, 399};
    constexpr float zooms[] = {3.6f, 2.f, 2.5f, 2.3f, 2.f};
    for (size_t row = 0; row < 5; ++row) {
        r.on_level_changed();
        const uint16_t id = ids[row];
        grid.food_objects_mut() = {{24, 24, 100, 1, 100, {100, 0}, {id, 0x7ffe}}};
        scene.structures = {{ants::app::SceneStructureKind::Food, id, id, 24, 24}};
        view.zoom = zooms[row];
        view.cam_x_px = 768.f - 480.f / view.zoom;
        view.cam_y_px = 768.f - 270.f / view.zoom + (row == 3 ? -19.f : row == 2 ? 5.f : 0.f);
        size_t col = 0;
        std::vector<uint8_t> previous;
        for (int percent : {100, 70, 40, 15}) {
            ant.tile_x = percent == 40 ? 24 : (percent == 15 ? 23 : 25);
            ant.tile_y = 25;
            grid.food_objects_mut()[0].remaining = static_cast<uint16_t>(percent);
            view.time_sec += .5f;
            renderer.begin_frame();
            r.render_world(world, grid, &archive, cache, scene, view);
            ASSERT_TRUE(r.last_stats().shadow_updated_this_frame);
            ASSERT_EQ(r.last_stats().item_instances, 1u);
            ASSERT_LE(r.last_stats().draw_calls, 150u);
            renderer.end_frame();

            view.time_sec += .265f;
            renderer.begin_frame();
            r.render_world(world, grid, &archive, cache, scene, view);
            ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, pixels.data(), 960 * 4));
            ASSERT_TRUE(pixels != previous);
            previous = pixels;
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            for (size_t y = 0; y < h; ++y)
                for (size_t x = 0; x < w; ++x) {
                    const size_t src = ((y + (540 - h) / 2) * 960 + x + (960 - w) / 2) * 4;
                    const size_t dst = ((header + row * h + y) * 4 * w + col * w + x) * 3;
                    std::copy_n(pixels.data() + src, 3, sheet.data() + dst);
                }
            ++col;
        }
        // A depleted pile without a final LVL tile cannot leave a ghost
        // (including the cut mesh or flecks), even with stale scene data.
        grid.food_objects_mut()[0].remaining = 0;
        renderer.begin_frame();
        r.render_world(world, grid, &archive, cache, scene, view);
        ASSERT_EQ(r.last_stats().item_instances, 0u);
        renderer.end_frame();
        if (id == 357) {
            grid.food_objects_mut()[0].stage_tiles.back() = 360;
            renderer.begin_frame();
            r.render_world(world, grid, &archive, cache, scene, view);
            ASSERT_EQ(r.last_stats().item_instances, 1u);
            renderer.end_frame();
        }
    }
    r.on_level_changed();
    if (!file.empty()) {
        // Label only the header. The cells above are unchanged GL readbacks.
        for (size_t column = 0; column < 4; ++column) {
            constexpr const char* labels[] = {"100%", "70%", "40%", "15%"};
            renderer.begin_frame();
            renderer.fill_rect(0, 0, w, header, {38, 33, 29, 255});
            renderer.draw_face_text(labels[column], w / 2 - 23, 34, {255, 232, 187, 255}, 210);
            ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, pixels.data(), 960 * 4));
            renderer.end_frame();
            for (size_t y = 0; y < header; ++y)
                for (size_t x = 0; x < w; ++x) {
                    std::copy_n(pixels.data() + (y * 960 + x) * 4, 3,
                                sheet.data() + (y * 4 * w + column * w + x) * 3);
                }
        }
        std::ofstream out(file, std::ios::binary);
        out << ants::app::encode_png_rgb(sheet.data(), 4 * w, 5 * h + header);
        ASSERT_TRUE(out.good());
    }
}

bool is_dummy_driver_env() {
    const char* drv = std::getenv("SDL_VIDEODRIVER");
    return drv != nullptr && std::strcmp(drv, "dummy") == 0;
}

uint32_t g_smoke_clock_ms = 1000u;
uint32_t smoke_clock_ms() { return g_smoke_clock_ms; }

}  // namespace

int main(int argc, char* argv[]) {
    bool require_gl = false;
    bool bench_retina = false;
    std::string proof;
    std::string studio_dir;
    std::string dump_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--require-gl") == 0) {
            require_gl = true;
        } else if (std::strcmp(argv[i], "--food-proof") == 0 && i+1 < argc) {
            proof = argv[++i];
            require_gl = true;
        } else if (std::strcmp(argv[i], "--studio-models") == 0 && i + 1 < argc) {
            studio_dir = argv[++i];
            require_gl = true;
        } else if (std::strcmp(argv[i], "--bench-retina") == 0) {
            bench_retina = true;
        } else if (std::strcmp(argv[i], "--dump-screenshots") == 0 && i + 1 < argc) {
            dump_dir = argv[++i];
        }
    }

    std::cout << "=== test_gl3d_smoke ===\n";

    const std::string models_dir = studio_dir.empty()
        ? ants::app::render3d::discover_models_3d_dir({}, {}) : studio_dir;
    gl3d_smoke::run_cpu_tests(models_dir);
    TEST_CASE("#719 connected bite erosion and protected triangles") {
        test_food_masks(models_dir);
    });

    if (!require_gl && is_dummy_driver_env()) {
        std::cout << "  [SKIP] real OpenGL 3D render smoke test skipped under SDL_VIDEODRIVER=dummy\n";
        std::cout << "test_gl3d_smoke: " << g_test_count << " tests, " << g_assert_count
                  << " assertions, " << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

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
        ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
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

        if (ok_3d) food_proof(renderer, archive, proof);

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

        // Test 3-State Tactical Fog of War (Unexplored = 0, Explored Shroud = 128, Active Vision = 255)
        {
            ants::sim::WorldState tac_world = snap;
            tac_world.fog_of_war_enabled = true;
            tac_world.fog_tactical = true;
            const size_t total_tiles = static_cast<size_t>(level.width) * level.height;
            tac_world.fog_revealed.assign(total_tiles, 0u);
            tac_world.fog_visibility.assign(total_tiles, 0u);
            const uint32_t cx = std::min<uint32_t>(level.width - 1u, 10u);
            const uint32_t cy = std::min<uint32_t>(level.height - 1u, 10u);
            const size_t idx_unexplored = 0u;
            const size_t idx_shroud = static_cast<size_t>(cy) * level.width + cx;
            const size_t idx_visible = static_cast<size_t>(cy) * level.width + std::min<uint32_t>(level.width - 1u, cx + 1u);
            tac_world.fog_revealed[idx_shroud] = 1u;
            tac_world.fog_visibility[idx_shroud] = static_cast<uint8_t>(ants::sim::TileVisibility::Shroud);
            tac_world.fog_revealed[idx_visible] = 1u;
            tac_world.fog_visibility[idx_visible] = static_cast<uint8_t>(ants::sim::TileVisibility::Visible);

            renderer.begin_frame();
            renderer.render_world(tac_world, sim.grid(), -1, {}, false, false, -1, -1, 0, 0.0f);
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

            const auto& fog_bytes = renderer.renderer_3d()->terrain_fog_bytes();
            ASSERT_EQ(fog_bytes.size(), total_tiles);
            ASSERT_EQ(fog_bytes[idx_unexplored], uint8_t{0u});
            ASSERT_EQ(fog_bytes[idx_shroud], uint8_t{128u});
            ASSERT_EQ(fog_bytes[idx_visible], uint8_t{255u});
        }

        // Polish verification captures & assertions:
        // 1. polish_bombs_fire_anthill.png: 4 bold team-colored bombs, Fire/Bomber mid-spawn handoff, ant ON TOP of anthill!
        {
            const auto* gh = sim.grid().find_anthill(0u);
            ASSERT_TRUE(gh != nullptr);
            if (gh != nullptr) {
                ants::sim::Grid pgrid = sim.grid();
                ants::sim::WorldState pworld = snap;
                pworld.fog_of_war_enabled = false;
                pworld.ants.clear();

                const int32_t bx = static_cast<int32_t>(gh->x);
                const int32_t by = static_cast<int32_t>(gh->y);
                // Place all 4 team bombs side-by-side just south of the anthill so every color is clearly visible
                const int32_t bomb_y = std::min<int32_t>(static_cast<int32_t>(pgrid.height()) - 2, by + 4);
                for (uint8_t team = 0u; team < 4u; ++team) {
                    const int32_t cx = std::clamp<int32_t>(bx + static_cast<int32_t>(team), 1, static_cast<int32_t>(pgrid.width()) - 2);
                    pgrid.place_bomb(static_cast<uint32_t>(cx), static_cast<uint32_t>(bomb_y), team);
                    auto& cell = pworld.cells[static_cast<size_t>(bomb_y) * pgrid.width() + static_cast<size_t>(cx)];
                    cell.interactive_id = static_cast<uint16_t>(ants::sim::BOMB_BLACK + team);
                    cell.interactive_owner = team;
                }

                auto make_ant = [&](uint32_t id, uint8_t team, ants::sim::AntType type,
                                    ants::sim::UnitState st, uint8_t facing, int32_t tx, int32_t ty,
                                    const char* chd_clip_name, uint16_t frame_idx,
                                    uint8_t action = 0u, bool holding = false) {
                    ants::sim::AntSnapshot a{};
                    a.id = id;
                    a.player_id = team;
                    a.type = type;
                    a.state = st;
                    a.facing = facing;
                    a.action = action;
                    a.tile_x = tx;
                    a.tile_y = ty;
                    a.px = tx * 32 + 16;
                    a.py = ty * 32 + 16;
                    a.hp = 10u;
                    a.max_hp = 10u;
                    a.loco_clip = 0x7FFEu;
                    if (chd_clip_name != nullptr) {
                        const int32_t cid = archive.find_animation_id(chd_clip_name);
                        if (cid >= 0) {
                            a.loco_clip = static_cast<uint16_t>(cid);
                            a.loco_frame = frame_idx;
                            a.loco_left_ms = 20u;
                        }
                    }
                    a.is_holding = holding;
                    pworld.ants.push_back(a);
                };

                // Ant 1: Green Worker climbing ON TOP of the anthill north slope
                make_ant(901u, 0u, ants::sim::AntType::Worker, ants::sim::UnitState::Walking, 4u, bx + 1, by, nullptr, 0u, 1u, true);
                // Ant 2: Green Worker diving ON TOP of the anthill crater rim (Enter clip, early dive frame 2)
                make_ant(902u, 0u, ants::sim::AntType::Worker, ants::sim::UnitState::EnteringBase, 4u, bx + 1, by + 1, "agen301", 2u, ants::sim::AntUnit::kActionEnter);
                // Ant 3: Red Fire Ant mid-PlacingFire (`afsf301`, frame 16 ~1280ms -> brass glass + rising volumetric flames!)
                const int32_t fx = std::max<int32_t>(1, bx - 2);
                const int32_t fy = std::max<int32_t>(1, by + 2);
                make_ant(903u, 1u, ants::sim::AntType::Fire, ants::sim::UnitState::PlacingFire, 4u, fx, fy, "afsf301", 16u, ants::sim::AntUnit::kActionIgnite);
                // Ant 4: Blue Bomber Ant mid-PlantingBomb (`absb301`, frame 12 ~960ms -> Blue bomb smoothly descending + sparks!)
                const int32_t bmx = std::min<int32_t>(static_cast<int32_t>(pgrid.width()) - 2, bx + 5);
                const int32_t bmy = std::max<int32_t>(1, by + 2);
                make_ant(904u, 2u, ants::sim::AntType::Bomber, ants::sim::UnitState::PlantingBomb, 4u, bmx, bmy, "absb301", 12u, ants::sim::AntUnit::kActionPlant);

                const ants::app::ScreenLayout full = ants::app::ScreenLayout::full_bleed_size(960, 540);
                renderer.set_layout(full);
                renderer.camera().set_zoom(1.65f, full.view().w / 2, full.view().h / 2, level.width, level.height);
                renderer.camera().center_on((bx + 2) * 32, (by + 2) * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(950u);
                renderer.begin_frame();
                renderer.render_world(pworld, pgrid, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/polish_bombs_fire_anthill.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);
                ASSERT_GE(renderer.renderer_3d()->last_vfx_stats().fire_preignitions, 1u);
                ASSERT_GE(renderer.renderer_3d()->last_vfx_stats().bomb_sparks, 5u);
            }
        }

        // 2 & 3. Load ISLANDS.LVL for smooth water/mud/gravel/plants closeup AND modern HUD/minimap/hidden-chat shot
        {
            ants::assets::LevelData islands;
            ASSERT_TRUE(islands.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/ISLANDS.LVL"));
            ants::sim::SimulationEngine sim_isl;
            sim_isl.init(islands, 77u);
            for (int t = 0; t < 24; ++t) sim_isl.tick();
            auto snap_isl = sim_isl.get_world_state();
            snap_isl.fog_of_war_enabled = false;

            const ants::app::ScreenLayout full = ants::app::ScreenLayout::full_bleed_size(960, 540);
            renderer.set_layout(full);
            renderer.set_level(islands);

            // Find a scenic spot near water + mud + land/plants
            int32_t best_x = static_cast<int32_t>(islands.width / 2u);
            int32_t best_y = static_cast<int32_t>(islands.height / 2u);
            int best_score = -1;
            const auto& g_isl = sim_isl.grid();
            for (int32_t r = 5; r < static_cast<int32_t>(g_isl.height()) - 5; r += 2) {
                for (int32_t c = 6; c < static_cast<int32_t>(g_isl.width()) - 6; c += 2) {
                    int n_water = 0, n_mud = 0, n_dirt = 0, n_grass = 0;
                    for (int32_t dy = -4; dy <= 4; ++dy) {
                        for (int32_t dx = -5; dx <= 5; ++dx) {
                            const auto& cell = g_isl.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r + dy));
                            if (cell.terrain_type == ants::sim::TERRAIN_WATER) ++n_water;
                            else if (cell.is_mud || cell.surface_type == ants::sim::SurfaceType::Mud) ++n_mud;
                            else if (cell.surface_type == ants::sim::SurfaceType::Gravel ||
                                     cell.surface_type == ants::sim::SurfaceType::Slate) ++n_dirt;
                            else if (cell.surface_type == ants::sim::SurfaceType::Grass) ++n_grass;
                        }
                    }
                    const int score = std::min(n_water, 24) * 3 + std::min(n_mud, 16) * 6 +
                                      std::min(n_dirt, 20) * 3 + std::min(n_grass, 20) * 2;
                    if (score > best_score) {
                        best_score = score;
                        best_x = c;
                        best_y = r;
                    }
                }
            }

            // Place a smooth lod0 Combat ant in the scenic terrain/water/mud frame to show locked real-time shadows
            ants::sim::WorldState scenic_world = snap_isl;
            for (int32_t dy = -2; dy <= 2; ++dy) {
                for (int32_t dx = -2; dx <= 2; ++dx) {
                    const uint32_t cx = static_cast<uint32_t>(best_x + dx);
                    const uint32_t cy = static_cast<uint32_t>(best_y + dy);
                    if (g_isl.get_cell(cx, cy).terrain_type != ants::sim::TERRAIN_WATER) {
                        ants::sim::AntSnapshot a{};
                        a.id = 950u;
                        a.player_id = 0u;
                        a.type = ants::sim::AntType::Combat;
                        a.state = ants::sim::UnitState::Idle;
                        a.facing = 3u;
                        a.tile_x = static_cast<int32_t>(cx);
                        a.tile_y = static_cast<int32_t>(cy);
                        a.px = a.tile_x * 32 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.loco_clip = 0x7FFEu;
                        scenic_world.ants.push_back(a);
                        dy = 99;
                        break;
                    }
                }
            }

            // Capture polish_terrain_water_mud.png (1.35x close/mid view showing mud, gravel, smooth ponds, plants & shadows)
            renderer.camera().set_zoom(1.35f, full.view().w / 2, full.view().h / 2, islands.width, islands.height);
            renderer.camera().center_on(best_x * 32 + 16, best_y * 32 + 16, islands.width, islands.height);
            renderer.pin_animation_clock(1100u);
            renderer.begin_frame();
            renderer.render_world(scenic_world, g_isl, -1, {}, false, false, -1, -1, -1, 0.0f);
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/polish_terrain_water_mud.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);

            // Track 20 (Preview 12): Live OpenGL 3.3 Core verification of LightingPreset::Storm
            // (wet terrain sheen + puddles, water raindrop ripples, slanted 3D falling rain curtain,
            // sheet-lightning preserving shadow-map cache, and bit-identical Day restoration).
            {
                const auto* gh_isl = g_isl.find_anthill(0u);
                int32_t storm_cx = best_x * 32 + 16;
                int32_t storm_cy = best_y * 32 + 16;
                ants::sim::WorldState storm_world = scenic_world;
                if (gh_isl != nullptr) {
                    // Place colorful Green/Red/Blue ants & food nearby so Preview 12 readability is easy to verify.
                    const int32_t hx = static_cast<int32_t>(gh_isl->x);
                    const int32_t hy = static_cast<int32_t>(gh_isl->y);
                    // Pick a shoreline spot if close to the green anthill, otherwise stay at scenic water+land spot
                    // and add a vibrant squad of Green & Red ants (some holding crumbs) on nearby dry tiles.
                    int placed = 0;
                    for (int32_t dy = -3; dy <= 3 && placed < 8; ++dy) {
                        for (int32_t dx = -4; dx <= 4 && placed < 8; ++dx) {
                            const int32_t tx = best_x + dx;
                            const int32_t ty = best_y + dy;
                            if (tx < 2 || ty < 2 || tx >= static_cast<int32_t>(g_isl.width()) - 2 ||
                                ty >= static_cast<int32_t>(g_isl.height()) - 2) {
                                continue;
                            }
                            if (g_isl.get_cell(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty)).terrain_type != ants::sim::TERRAIN_WALKABLE) {
                                continue;
                            }
                            if ((dx + dy) % 2 != 0) continue;
                            ants::sim::AntSnapshot a{};
                            a.id = 9600u + static_cast<uint32_t>(placed);
                            a.player_id = static_cast<uint8_t>(placed % 3);
                            a.type = (placed % 2 == 0) ? ants::sim::AntType::Worker : ants::sim::AntType::Combat;
                            a.state = ants::sim::UnitState::Walking;
                            a.facing = static_cast<uint8_t>((placed * 2 + 1) & 7);
                            a.tile_x = tx;
                            a.tile_y = ty;
                            a.px = tx * 32 + 16;
                            a.py = ty * 32 + 16;
                            a.hp = 10u;
                            a.max_hp = 10u;
                            a.loco_clip = 0x7FFEu;
                            a.is_holding = (placed % 3 == 0);
                            storm_world.ants.push_back(a);
                            ++placed;
                        }
                    }
                    (void)hx;
                    (void)hy;
                }

                renderer.set_layout(full);
                renderer.camera().set_zoom(1.30f, full.view().w / 2, full.view().h / 2, islands.width, islands.height);
                renderer.camera().center_on(storm_cx, storm_cy, islands.width, islands.height);
                renderer.set_storm_seed_3d(42u);

                // Baseline Day frame (must have 0 rain drops/splashes)
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
                renderer.pin_animation_clock(1200u);
                renderer.begin_frame();
                renderer.render_world(storm_world, g_isl, -1, {}, false, false, -1, -1, -1, 0.0f);
                int32_t sw = 0, sh = 0;
                renderer.get_output_size(sw, sh);
                std::vector<uint8_t> day_px_1(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u, 0u);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, day_px_1.data(), sw * 4));
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().rain_drops, 0u);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().rain_splashes, 0u);

                // Storm preset frame: active slanted rain curtain, splash rings, moody cool-blue wet look, <= 150 draws
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Storm);
                renderer.pin_animation_clock(1200u);
                renderer.begin_frame();
                renderer.render_world(storm_world, g_isl, -1, {}, false, false, -1, -1, -1, 0.0f);
                std::vector<uint8_t> storm_px(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u, 0u);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, storm_px.data(), sw * 4));
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/rain_storm_live.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
                ASSERT_GT(renderer.renderer_3d()->last_vfx_stats().rain_drops, 100u);
                ASSERT_GT(renderer.renderer_3d()->last_vfx_stats().rain_splashes, 5u);

                // Storm frame must be dramatically distinct from Daylight across the playfield
                size_t storm_diff_px = 0u;
                for (size_t i = 0u; i + 3u < storm_px.size(); i += 16u) {
                    const int d = std::abs(static_cast<int>(storm_px[i]) - static_cast<int>(day_px_1[i])) +
                                  std::abs(static_cast<int>(storm_px[i + 1u]) - static_cast<int>(day_px_1[i + 1u])) +
                                  std::abs(static_cast<int>(storm_px[i + 2u]) - static_cast<int>(day_px_1[i + 2u]));
                    if (d > 24) ++storm_diff_px;
                }
                ASSERT_GT(storm_diff_px, 5000u);

                // Advance into an active sheet-lightning flash peak: shadow map MUST remain cached (never busted by flash!)
                // Exclude waving flags and spinning power-ups from the lightning-only cache check.
                renderer.set_level(islands.for_roster(0u));
                ants::sim::Grid storm_static_grid = g_isl;
                storm_static_grid.anthills_mut().clear();  // Also disable the scene's fallback hill list.
                for (uint32_t gy = 0u; gy < storm_static_grid.height(); ++gy) {
                    for (uint32_t gx = 0u; gx < storm_static_grid.width(); ++gx) {
                        if (storm_static_grid.get_cell(gx, gy).is_powerup) {
                            storm_static_grid.clear_powerup(static_cast<int32_t>(gx), static_cast<int32_t>(gy));
                        }
                    }
                }
                uint32_t flash_ms = 5000u;
                for (uint32_t ms = 3000u; ms <= 9000u; ms += 25u) {
                    if (ants::app::render3d::evaluate_storm_lightning(static_cast<float>(ms) * 0.001f, 42u).flash > 0.65f) {
                        flash_ms = ms;
                        break;
                    }
                }
                ASSERT_GT(ants::app::render3d::evaluate_storm_lightning(static_cast<float>(flash_ms) * 0.001f, 42u).flash, 0.65f);
                // Settle WalkTracker after set_level(), warm cache right before the flash, then step 120 ms into peak flash
                renderer.pin_animation_clock(flash_ms - 240u);
                renderer.begin_frame();
                renderer.render_world(storm_world, storm_static_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.end_frame();
                renderer.pin_animation_clock(flash_ms - 120u);
                renderer.begin_frame();
                renderer.render_world(storm_world, storm_static_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.end_frame();
                renderer.pin_animation_clock(flash_ms);
                renderer.begin_frame();
                renderer.render_world(storm_world, storm_static_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/rain_storm_flash.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                // Advance into an active 3D cloud-to-ground lightning strike (seed 42 -> cycle 2 at 22.090 s primary peak
                // & 22.230 s return-stroke peak): bolt + impact shockwave + sparks render cleanly without shadow busts!
                {
                    const auto gs_peak = ants::app::render3d::evaluate_storm_lightning(22.090f, 42u);
                    const auto gs_ret = ants::app::render3d::evaluate_storm_lightning(22.230f, 42u);
                    ASSERT_TRUE(gs_peak.is_ground_strike);
                    ASSERT_GT(gs_peak.bolt_intensity, 0.85f);
                    ASSERT_TRUE(gs_ret.is_ground_strike);
                    ASSERT_GT(gs_ret.bolt_intensity, 0.75f);

                    // Warm shadow cache right before strike, then step into primary peak (22090 ms)
                    renderer.pin_animation_clock(21950u);
                    renderer.begin_frame();
                    renderer.render_world(storm_world, storm_static_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                    renderer.end_frame();

                    renderer.pin_animation_clock(22090u);
                    renderer.begin_frame();
                    renderer.render_world(storm_world, storm_static_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/rain_storm_ground_strike_peak.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                    ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
                    ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().lightning_strikes, 1u);
                    ASSERT_GT(renderer.renderer_3d()->last_vfx_stats().lightning_beams, 15u);

                    // Return-stroke peak (22230 ms): forked bolt + expanding shockwave ring + upward sparks visible together
                    renderer.pin_animation_clock(22230u);
                    renderer.begin_frame();
                    renderer.render_world(storm_world, storm_static_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                    std::vector<uint8_t> strike_px(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u, 0u);
                    ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, strike_px.data(), sw * 4));
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/rain_storm_ground_strike.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                    ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
                    ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().lightning_strikes, 1u);
                    ASSERT_GT(renderer.renderer_3d()->last_vfx_stats().lightning_beams, 15u);

                    size_t strike_diff_px = 0u;
                    for (size_t i = 0u; i + 3u < strike_px.size(); i += 16u) {
                        const int d = std::abs(static_cast<int>(strike_px[i]) - static_cast<int>(storm_px[i])) +
                                      std::abs(static_cast<int>(strike_px[i + 1u]) - static_cast<int>(storm_px[i + 1u])) +
                                      std::abs(static_cast<int>(strike_px[i + 2u]) - static_cast<int>(storm_px[i + 2u]));
                        if (d > 24) ++strike_diff_px;
                    }
                    ASSERT_GT(strike_diff_px, 2000u);
                }

                renderer.set_level(islands);
                // Switching to Snow Storm preset: active falling snowflakes, 0 rain drops, crisp winter frost look, <= 150 draws
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Snow);
                renderer.pin_animation_clock(1200u);
                renderer.begin_frame();
                renderer.render_world(storm_world, g_isl, -1, {}, false, false, -1, -1, -1, 0.0f);
                std::vector<uint8_t> snow_px(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u, 0u);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, snow_px.data(), sw * 4));
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/snow_storm_live.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
                ASSERT_GT(renderer.renderer_3d()->last_vfx_stats().snow_flakes, 60u);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().rain_drops, 0u);

                // Snow Storm frame must be dramatically distinct from Daylight across the playfield
                size_t snow_diff_px = 0u;
                for (size_t i = 0u; i + 3u < snow_px.size(); i += 16u) {
                    const int d = std::abs(static_cast<int>(snow_px[i]) - static_cast<int>(day_px_1[i])) +
                                  std::abs(static_cast<int>(snow_px[i + 1u]) - static_cast<int>(day_px_1[i + 1u])) +
                                  std::abs(static_cast<int>(snow_px[i + 2u]) - static_cast<int>(day_px_1[i + 2u]));
                    if (d > 24) ++snow_diff_px;
                }
                ASSERT_GT(snow_diff_px, 5000u);

                // With animation pinned, returning to Day halfway through the match must
                // restore the exact opening pixels, including the foliage shadows.
                storm_world.match_time_remaining_ms = 300000u;
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
                renderer.pin_animation_clock(1200u);
                renderer.begin_frame();
                renderer.render_world(storm_world, g_isl, -1, {}, false, false, -1, -1, -1, 0.0f);
                std::vector<uint8_t> day_px_2(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4u, 0u);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, day_px_2.data(), sw * 4));
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().rain_drops, 0u);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().rain_splashes, 0u);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().snow_flakes, 0u);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().snow_puffs, 0u);
                ASSERT_TRUE(day_px_1 == day_px_2);
            }

            // Capture polish_hud_minimap_chat.png (modern HUD, redesigned minimap, auto-hidden chat chip, modern 3D brackets!)
            ants::app::HUD hud3d;
            g_smoke_clock_ms = 1000u;
            hud3d.set_ticks_function(&smoke_clock_ms);
            hud3d.set_text_metrics(&renderer);
            hud3d.set_layout(full);
            hud3d.set_modern_3d_hud(true);
            hud3d.set_map_name("ISLANDS.LVL");
            hud3d.init(0);
            hud3d.set_sim_query(&sim_isl);
            const auto& live_isl = sim_isl.get_world_state();
            if (!live_isl.ants.empty()) {
                renderer.camera().set_zoom(1.0f, full.view().w / 2, full.view().h / 2, islands.width, islands.height);
                renderer.camera().center_on(live_isl.ants[0].px, live_isl.ants[0].py, islands.width, islands.height);
            }
            hud3d.update(live_isl, 1);
            // Advance clock past 8.6s inactivity so chat auto-hides cleanly to the corner chip
            g_smoke_clock_ms = 12000u;
            hud3d.update(live_isl, 1);
            ASSERT_TRUE(hud3d.hud_3d().chat_auto_hidden());
            const int32_t sel_ant = live_isl.ants.empty() ? -1 : static_cast<int32_t>(live_isl.ants[0].id);
            renderer.pin_animation_clock(1400u);
            renderer.begin_frame();
            renderer.render_world(live_isl, g_isl, sel_ant, {}, false, false, -1, -1, 0, 0.0f);
            hud3d.render(renderer, archive, live_isl, renderer.camera());
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/polish_hud_minimap_chat.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);

            // Capture 3D Settings Menu Video tab with the new scrollable Resolution dropdown open
            if (!dump_dir.empty()) {
                struct DemoMenuHost final : ants::app::GameMenuHost {
                    int get(int id) override {
                        using namespace ants::app::game_menu;
                        if (id == kDisplayMode) return 0;  // Windowed so Resolution dropdown is active
                        if (id == kMonitor) return 0;
                        if (id == kResolution) return 0;
                        if (id == kGraphicsQuality) return 2;
                        if (id == kShadows) return 1;
                        return 100;
                    }
                    bool set(int, int, bool) override { return true; }
                    bool act(int) override { return true; }
                    bool fullscreen() override { return false; }
                    std::string version() override { return "v0.24.3"; }
                    std::vector<std::string> choices(int id) override {
                        using namespace ants::app::game_menu;
                        if (id == kMonitor) return {"1: Built-in Retina Display", "2: Studio Display"};
                        if (id == kResolution) return {"3840 x 2160 (Native)", "2560 x 1440", "1920 x 1080", "1600 x 900", "1440 x 900", "1280 x 720"};
                        return {};
                    }
                } demo_host;
                ants::app::GameMenuPanel panel(demo_host);
                panel.set_style_3d(true);
                panel.set_picture(960, 540, renderer.output_scale());
                panel.open(false);
                // Switch to Video tab (index 1) and open Resolution dropdown
                for (const auto& it : panel.items()) {
                    if (it.part == ants::app::GameMenuPanel::Part::Tab && it.row == 1) {
                        const int32_t cx = it.rect.x + it.rect.w / 2;
                        const int32_t cy = it.rect.y + it.rect.h / 2;
                        panel.on_mouse_down(cx, cy, SDL_BUTTON_LEFT);
                        panel.on_mouse_up(cx, cy, SDL_BUTTON_LEFT);
                        break;
                    }
                }
                for (const auto& it : panel.items()) {
                    if (it.part == ants::app::GameMenuPanel::Part::Dropdown && it.row == ants::app::game_menu::kResolution) {
                        const int32_t cx = it.rect.x + it.rect.w / 2;
                        const int32_t cy = it.rect.y + it.rect.h / 2;
                        panel.on_mouse_down(cx, cy, SDL_BUTTON_LEFT);
                        panel.on_mouse_up(cx, cy, SDL_BUTTON_LEFT);
                        break;
                    }
                }
                renderer.begin_frame();
                renderer.render_world(live_isl, g_isl, sel_ant, {}, false, false, -1, -1, 0, 0.0f);
                hud3d.render(renderer, archive, live_isl, renderer.camera());
                panel.render(renderer, 1400u);
                renderer.request_screenshot(dump_dir + "/settings_video_dropdown.png");
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            }
        }

        // Verify TINY.LVL seamless world-space slate rendering (0 GL errors, optional screenshot dump)
        ants::assets::LevelData tiny_lvl;
        if (tiny_lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TINY.LVL")) {
            ants::sim::SimulationEngine sim_tiny;
            sim_tiny.init(tiny_lvl, 7u);
            sim_tiny.tick();
            renderer.set_level(tiny_lvl);
            const auto& g_tiny = sim_tiny.grid();
            int64_t sx = 0, sy = 0, scnt = 0;
            for (uint32_t r = 0u; r < g_tiny.height(); ++r) {
                for (uint32_t c = 0u; c < g_tiny.width(); ++c) {
                    if (g_tiny.get_cell(c, r).surface_type == ants::sim::SurfaceType::Slate) {
                        sx += static_cast<int64_t>(c) * 32 + 16;
                        sy += static_cast<int64_t>(r) * 32 + 16;
                        ++scnt;
                    }
                }
            }
            const auto tiny_view = renderer.layout().view();
            renderer.camera().set_zoom(1.5f, tiny_view.w / 2, tiny_view.h / 2, tiny_lvl.width, tiny_lvl.height);
            if (scnt > 0) {
                renderer.camera().center_on(static_cast<int32_t>(sx / scnt), static_cast<int32_t>(sy / scnt), tiny_lvl.width, tiny_lvl.height);
            }
            renderer.pin_animation_clock(1000u);
            renderer.begin_frame();
            renderer.render_world(sim_tiny.get_world_state(), g_tiny, -1, {}, false, false, -1, -1, -1, 0.0f);
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/tiny_slate.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
        }

        // Verify 2-stage land-death transformation (Stage 1 lay-down -> Stage 2 body-matched
        // Standard & Combat 3D Ant Skeletons inheriting ant yaw -> smooth ground absorption,
        // lunchbox suppression, and drowning exclusion) + dump 4 close-up screenshots.
        {
            using namespace ants::app::render3d;

            // Direct UnitsRenderer3D::collect() unit verification inside the live GL context
            ModelPackBundle u_bundle;
            ASSERT_TRUE(u_bundle.load_from_dir(models_dir, false, nullptr));
            if (!studio_dir.empty()) {
                for (const auto& entry : u_bundle.ants_pack().entries()) {
                    const uint8_t* data = nullptr;
                    size_t size = 0u;
                    ASSERT_TRUE(u_bundle.ants_pack().read_entry(entry.name, data, size));
                    BakedGltfCpu cpu{};
                    ASSERT_TRUE(bake_glb_cpu(data, size, true, cpu));
                    size_t skinned = 0u;
                    for (const auto& v : cpu.vertices) {
                        if ((v.flags & kRigidFlagSkinned) == 0u) continue;
                        ++skinned;
                        ASSERT_EQ(v.w0 + v.w1 + v.w2 + v.w3, 255);
                        ASSERT_LT(std::max({v.j0, v.j1, v.j2, v.j3}), cpu.node_count);
                    }
                    ASSERT_GT(skinned, 0u);
                }
            }
            TextureLibrary3D u_tex;
            ASSERT_TRUE(u_tex.init(nullptr));
            ants::gl::GLuint u_inst_vbo = 0u;
            ants::gl::gen_buffers(1, &u_inst_vbo);
            ASSERT_NE(u_inst_vbo, 0u);
            UnitsRenderer3D units_chk;
            std::string u_err;
            ASSERT_TRUE(units_chk.init(u_bundle.ants_pack(), u_tex, u_inst_vbo, &u_err));
            ASSERT_TRUE(units_chk.ant_skeleton_model() != nullptr);
            ASSERT_TRUE(units_chk.combat_skeleton_model() != nullptr);

            // Check the actual draw groups, including the hidden interval and the
            // change from carrying Enter to empty-handed Hatch on the way out.
            if (!studio_dir.empty()) {
                for (uint8_t team = 0u; team < 4u; ++team) {
                    const auto hill = make_anthill_surface(10, 10, team, true);
                    ants::app::SceneList sc{};
                    sc.map_width = sc.map_height = 32u;
                    sc.structures.push_back({ants::app::SceneStructureKind::Anthill, -1, 0u, 10, 10, team, false});
                    auto check_pose = [&](bool raid, uint32_t ms, const char* expected) {
                        ants::app::SceneAnt a{};
                        a.id = 2000u + team * 2u + (raid ? 1u : 0u);
                        a.type = raid ? ants::sim::AntType::Thief : ants::sim::AntType::Worker;
                        a.state = raid ? ants::sim::UnitState::Infiltrating : ants::sim::UnitState::EnteringBase;
                        a.draw_x = (raid ? 12 : 10) * 32 + 16;
                        a.draw_y = (raid ? 11 : 10) * 32 + 16;
                        a.is_holding = !raid;
                        a.clip_elapsed_ms = ms;
                        sc.ants = {a};
                        std::vector<WaterRipple> rip;
                        std::vector<InstanceData3D> boxes;
                        units_chk.collect(sc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                        ASSERT_TRUE(boxes.empty());
                        const auto* asset = units_chk.model(a.type);
                        bool drawn = false;
                        for (const auto& group : units_chk.draw_groups()) {
                            if (group.asset != asset || group.instance_count == 0u) continue;
                            drawn = true;
                            if (!expected) continue;
                            const auto& inst = units_chk.instances()[group.base_instance];
                            ASSERT_NEAR(inst.x, raid ? hill.cap_wx : hill.crater_wx, 1e-4f);
                            ASSERT_NEAR(inst.z, raid ? hill.cap_wz : hill.crater_wz, 1e-4f);
                            const auto* part = asset->find_clip(expected);
                            ASSERT_TRUE(part != nullptr);
                            if (part) ASSERT_EQ(inst.clip_max_row, static_cast<float>(part->start_row + part->frame_count - 1u));
                        }
                        ASSERT_EQ(drawn, expected != nullptr);
                    };
                    check_pose(false, 200u, "carryenter");
                    check_pose(false, 500u, nullptr);
                    check_pose(false, 800u, "hatch");
                    check_pose(true, 2530u, "steal");
                    check_pose(true, 3000u, nullptr);
                    check_pose(true, 3260u, "steal");
                }
            }

            auto run_death_collect = [&](ants::sim::AntType ant_type, uint8_t facing,
                                         ants::sim::UnitState st, uint16_t clip_id, uint32_t elapsed_ms,
                                         bool is_drowning, bool holding,
                                         uint32_t& ant_cnt_out, uint32_t& std_skel_out,
                                         uint32_t& cbt_skel_out, size_t& lunchbox_cnt_out,
                                         float& skel_yaw_out) {
                ants::app::SceneList sc{};
                sc.map_width = 32u;
                sc.map_height = 32u;
                ants::app::SceneAnt sa{};
                sa.id = 501u;
                sa.player_id = 0u;
                sa.type = ant_type;
                sa.state = st;
                sa.facing = facing;
                sa.draw_x = 12 * 32 + 16;
                sa.draw_y = 12 * 32 + 16;
                sa.tile_x = 12;
                sa.tile_y = 12;
                sa.loco_clip = clip_id;
                sa.clip_elapsed_ms = elapsed_ms;
                sa.is_holding = holding;
                sa.is_drowning = is_drowning;
                sc.ants.push_back(sa);

                std::vector<WaterRipple> rip;
                std::vector<InstanceData3D> boxes;
                units_chk.collect(sc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);

                ant_cnt_out = 0u;
                std_skel_out = 0u;
                cbt_skel_out = 0u;
                skel_yaw_out = -99.0f;
                const GlModelAsset* ant_asset = units_chk.model(ant_type, 0u);
                const GlModelAsset* std_asset = units_chk.ant_skeleton_model();
                const GlModelAsset* cbt_asset = units_chk.combat_skeleton_model();
                for (const auto& dg : units_chk.draw_groups()) {
                    if (dg.asset == ant_asset) ant_cnt_out += dg.instance_count;
                    if (dg.asset == std_asset) {
                        std_skel_out += dg.instance_count;
                        if (dg.instance_count > 0u) skel_yaw_out = units_chk.instances()[dg.base_instance].yaw;
                    }
                    if (dg.asset == cbt_asset) {
                        cbt_skel_out += dg.instance_count;
                        if (dg.instance_count > 0u) skel_yaw_out = units_chk.instances()[dg.base_instance].yaw;
                    }
                }
                lunchbox_cnt_out = boxes.size();
            };

            uint32_t ant_cnt = 0u, std_cnt = 0u, cbt_cnt = 0u;
            size_t box_cnt = 0u;
            float sk_yaw = 0.0f;

            // Stage 1 (u ~= 0.18, 165 ms of death1 = 920 ms): live Worker lays down, lunchbox visible, 0 skeletons
            run_death_collect(ants::sim::AntType::Worker, 2u, ants::sim::UnitState::Dead, 102u, 165u,
                              false, true, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 1u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 0u);
            ASSERT_EQ(box_cnt, units_chk.has_embedded_lunchbox(ants::sim::AntType::Worker, 0u) ? 0u : 1u);

            // Stage 2 peak (u ~= 0.58, 530 ms): Worker routes to Standard skeleton inheriting East yaw (+pi/2); ant & box GONE
            run_death_collect(ants::sim::AntType::Worker, 2u, ants::sim::UnitState::Dead, 102u, 530u,
                              false, true, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 0u);
            ASSERT_EQ(std_cnt, 1u);
            ASSERT_EQ(cbt_cnt, 0u);
            ASSERT_EQ(box_cnt, 0u);
            ASSERT_NEAR(sk_yaw, 1.57079633f, 1e-4f);

            // Stage 2 peak (u ~= 0.58, 530 ms): Combat routes to Combat skeleton inheriting West yaw (-pi/2)
            run_death_collect(ants::sim::AntType::Combat, 6u, ants::sim::UnitState::Dead, 104u, 560u,
                              false, false, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 0u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 1u);
            ASSERT_NEAR(sk_yaw, -1.57079633f, 1e-4f);

            // End (u >= 0.98, 920 ms of death1): neither ant nor skeleton nor lunchbox drawn
            run_death_collect(ants::sim::AntType::Worker, 2u, ants::sim::UnitState::Dead, 102u, 920u,
                              false, true, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 0u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 0u);
            ASSERT_EQ(box_cnt, 0u);

            // Drowning exclusion: UnitState::Drowning stays strictly on live ant model, ZERO skeletons
            run_death_collect(ants::sim::AntType::Worker, 4u, ants::sim::UnitState::Drowning, 1005u, 530u,
                              true, false, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 1u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 0u);

            // Verify 3D analytical ant eye blinking across all 6 ant classes (Idle, Walking, Carrying):
            // Studio Combat uses hinges, the other five studio rigs use local TRS keys.
            ASSERT_EQ(u_tex.overflow_count(), 0u);
            for (uint32_t cls = 0u; cls < static_cast<uint32_t>(UnitsRenderer3D::kAntClassCount); ++cls) {
                const auto atype = static_cast<ants::sim::AntType>(cls);
                for (uint32_t lod = 0u; lod < UnitsRenderer3D::kLodCount; ++lod) {
                    ASSERT_EQ(units_chk.has_embedded_lunchbox(atype, lod), !studio_dir.empty());
                }
                const GlModelAsset* amodel = units_chk.model(atype, 0u);
                ASSERT_TRUE(amodel != nullptr);
                if (studio_dir.empty() || atype == ants::sim::AntType::Combat) {
                    ASSERT_GT(amodel->eyelid_closed_angle(), 0.5f);
                } else {
                    ASSERT_FALSE(amodel->eyelid_blinks().empty());
                }
                const BakedClip* bclip = amodel->find_clip("blink");
                const BakedClip* iclip = amodel->find_clip("idle");
                const BakedClip* wclip = amodel->find_clip("walk");
                ASSERT_TRUE(bclip != nullptr);
                ASSERT_TRUE(iclip != nullptr);
                ASSERT_TRUE(wclip != nullptr);
                if (studio_dir.empty()) {
                    ASSERT_GE(bclip->duration, 2.60f);
                } else {
                    ASSERT_NEAR(bclip->duration, 0.36f, 0.001f);
                    const GlModelAsset* distant = units_chk.model(atype, 1u);
                    ASSERT_TRUE(distant != nullptr);
                    ASSERT_TRUE(distant->has_eyelid_blink());
                }

                ants::app::SceneList bsc{};
                bsc.map_width = 32u;
                bsc.map_height = 32u;
                ants::app::SceneAnt ba{};
                ba.id = 0u;  // offset = 0 -> primary blink active on [0.00, 0.24 s], full closed hold on [0.0504, 0.18 s]
                ba.player_id = static_cast<uint8_t>(cls & 3u);
                ba.type = atype;
                ba.state = ants::sim::UnitState::Idle;
                ba.facing = 4u;
                ba.draw_x = 12 * 32 + 16;
                ba.draw_y = 12 * 32 + 16;
                ba.tile_x = 12;
                ba.tile_y = 12;
                ba.loco_clip = 0x7FFEu;
                bsc.ants.push_back(ba);

                std::vector<WaterRipple> rip;
                std::vector<InstanceData3D> boxes;
                units_chk.reset_flight_tracks();

                // Smooth close ramp (t = 0.025 s -> 0 < phase < 1) while pose_row stays seamlessly on "idle"
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.025f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                ASSERT_GE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_GT(units_chk.instances()[0].phase, 0.10f);
                ASSERT_LT(units_chk.instances()[0].phase, 0.95f);

                // Full closed hold at mid-blink (t = 0.09 s -> inst.phase == 1.0, pose_row MUST stay inside "idle" — NEVER snap to "blink"!)
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const float mid_row = units_chk.instances()[0].pose_row;
                ASSERT_GE(mid_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(mid_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].phase, 1.0f, 1e-4f);

                // Smooth reopen ramp (t = 0.21 s -> 0 < phase < 1) while staying on "idle"
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.21f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                ASSERT_GE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_GT(units_chk.instances()[0].phase, 0.05f);
                ASSERT_LT(units_chk.instances()[0].phase, 0.95f);

                // Continuous Idle sweep across multiple loop cycles & blink windows (t = 0.0 .. 10.0 s):
                // EVERY class (including Thief!) stays smoothly inside "idle" — zero snap to "blink" or "idlelookout"!
                bool saw_closed_eyelid = false;
                bool saw_open_eyelid = false;
                for (int step = 0; step <= 200; ++step) {
                    const float sweep_t = static_cast<float>(step) * 0.05f;
                    units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, sweep_t, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float r = units_chk.instances()[0].pose_row;
                    ASSERT_GE(r, static_cast<float>(iclip->start_row));
                    ASSERT_LE(r, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                    if (units_chk.instances()[0].phase > 0.5f) saw_closed_eyelid = true;
                    if (units_chk.instances()[0].phase < 0.01f) saw_open_eyelid = true;
                }
                ASSERT_TRUE(saw_closed_eyelid);
                ASSERT_TRUE(saw_open_eyelid);

                // PoweringUp morph suppresses blink (phase == 0 even at t = 0.09 s) and applies heroic Y-lift at u = 0.50 (0 at u=0 / u=1)
                {
                    ants::app::SceneList msc = bsc;
                    msc.ants[0].state = ants::sim::UnitState::PoweringUp;
                    msc.ants[0].loco_clip = 55u;
                    msc.ants[0].clip_elapsed_ms = 0u;
                    units_chk.collect(msc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float y_start = units_chk.instances()[0].y;
                    ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);

                    msc.ants[0].clip_elapsed_ms = 385u;
                    units_chk.collect(msc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float y_peak = units_chk.instances()[0].y;
                    ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);
                    ASSERT_GT(y_peak, y_start + 0.10f);

                    msc.ants[0].clip_elapsed_ms = 770u;
                    units_chk.collect(msc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float y_end = units_chk.instances()[0].y;
                    ASSERT_NEAR(y_end, y_start, 1e-3f);
                }

                // After 0.24 s blink window ends (t = 0.30 s), ant returns cleanly to Idle clip with open eyes (phase == 0)
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.30f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const float idle_row = units_chk.instances()[0].pose_row;
                ASSERT_GE(idle_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(idle_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);

                // Single-blink regression check: zero second-beat double-blink at cyc=0.50 s on cycle 0 (0.50 s) or cycle 1 (4.30 s)
                for (float no_double_t : {0.50f, 4.30f}) {
                    units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, no_double_t, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float nd_row = units_chk.instances()[0].pose_row;
                    ASSERT_GE(nd_row, static_cast<float>(iclip->start_row));
                    ASSERT_LE(nd_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                    ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);
                }

                // Walking ant blinks smoothly via inst.phase while keeping its Walk clip!
                bsc.ants[0].state = ants::sim::UnitState::Walking;
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const float walk_row = units_chk.instances()[0].pose_row;
                ASSERT_GE(walk_row, static_cast<float>(wclip->start_row));
                ASSERT_LE(walk_row, static_cast<float>(wclip->start_row + wclip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].phase, 1.0f, 1e-4f);
                bsc.ants[0].state = ants::sim::UnitState::Idle;

                // Compare the HUD anchor to actual submitted mesh roots between simulation steps.
                if (atype == ants::sim::AntType::Worker) {
                    bsc.ants[0].state = ants::sim::UnitState::Walking;
                    ++bsc.ants[0].draw_x;
                    float last_x = units_chk.instances()[0].x;
                    for (int frame = 1; frame <= 5; ++frame) {
                        const float now = 0.09f + static_cast<float>(frame) * 0.01f;
                        units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, now, rip, boxes);
                        ASSERT_EQ(units_chk.instances().size(), 1u);
                        const auto& mesh = units_chk.instances()[0];
                        const auto* anchor = units_chk.overlay_anchor(ba.id);
                        ASSERT_TRUE(anchor != nullptr);
                        ASSERT_GT(anchor->x, last_x);
                        ASSERT_NEAR(anchor->x, mesh.x, 1e-6f);
                        ASSERT_NEAR(anchor->z + UnitsRenderer3D::kGroundAnchorZOffset, mesh.z, 1e-6f);
                        last_x = mesh.x;
                    }
                    bsc.ants[0] = ba;
                }

                // Carrying a lunchbox keeps carryidle (never drops arms) AND still blinks analytically via inst.phase!
                const BakedClip* cclip = amodel->find_clip("carryidle");
                if (cclip != nullptr) {
                    bsc.ants[0].is_holding = true;
                    units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float carry_row = units_chk.instances()[0].pose_row;
                    ASSERT_GE(carry_row, static_cast<float>(cclip->start_row));
                    ASSERT_LE(carry_row, static_cast<float>(cclip->start_row + cclip->frame_count - 1u));
                    ASSERT_NEAR(units_chk.instances()[0].phase, 1.0f, 1e-4f);
                }
            }

            // Verify Swimmer water fixes:
            //   1. Moving Swimmer (Walking + is_swimming) selects "swim" (never "walk"), cancels
            //      strip_root_xz forward lurch so body stays tile-centered, and skims near waterline.
            //   2. Idle Swimmer (Swimming / astw 1002..1006) selects "idlewater" across all directions
            //      and rises smoothly from snorkel-hover (0..2.88 s) to upright head-peek (3.06..4.185 s).
            //   3. DivingInWater / ExitingWater / water BuildingBridge interpolate depth smoothly.
            //   4. Swim wake and head-peek surfacing ripple emit VFX without altering dsplashes count.
            {
                const GlModelAsset* sw_model = units_chk.model(ants::sim::AntType::Swimmer, 0u);
                ASSERT_TRUE(sw_model != nullptr);
                const BakedClip* swim_clip = sw_model->find_clip("swim");
                const BakedClip* idlew_clip = sw_model->find_clip("idlewater");
                const BakedClip* shovelw_clip = sw_model->find_clip("shovelwater");
                ASSERT_TRUE(swim_clip != nullptr);
                ASSERT_TRUE(idlew_clip != nullptr);
                ASSERT_TRUE(shovelw_clip != nullptr);
                ASSERT_NEAR(idlew_clip->duration, UnitsRenderer3D::kSwimmerIdleWaterDurationSec, 0.02f);

                const float sw_scale = UnitsRenderer3D::kAntScale *
                                       UnitsRenderer3D::class_scale_mul(ants::sim::AntType::Swimmer);
                ants::app::SceneList wsc{};
                wsc.map_width = 32u;
                wsc.map_height = 32u;
                ants::app::SceneAnt sw{};
                sw.id = 0u;  // phase = 0 -> exact astw301 local_t == time_sec
                sw.player_id = 0u;
                sw.type = ants::sim::AntType::Swimmer;
                sw.state = ants::sim::UnitState::Walking;
                sw.is_swimming = true;
                sw.facing = 4u;  // South (+Z)
                sw.tile_x = 12;
                sw.tile_y = 12;
                sw.draw_x = 12 * 32 + 16;  // tx = 12.5
                sw.draw_y = 12 * 32 + 16;  // tz = 12.5
                sw.loco_clip = 997u;       // assw301
                wsc.ants.push_back(sw);

                std::vector<WaterRipple> rip;
                std::vector<InstanceData3D> boxes;
                units_chk.reset_flight_tracks();
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.24f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const auto& swim_inst = units_chk.instances()[0];
                ASSERT_GE(swim_inst.pose_row, static_cast<float>(swim_clip->start_row));
                ASSERT_LE(swim_inst.pose_row, static_cast<float>(swim_clip->start_row + swim_clip->frame_count - 1u));
                ASSERT_NEAR(swim_inst.x, 12.5f, 1e-3f);
                ASSERT_NEAR(swim_inst.z, 12.5f + UnitsRenderer3D::kSwimmerSubmergeParallaxZ - 0.42f * sw_scale, 0.02f);
                ASSERT_NEAR(swim_inst.y, UnitsRenderer3D::kSwimmerSwimDepthFrac * sw_scale, 0.03f);
                ASSERT_GT(swim_inst.allow_underwater, 0.5f);
                ASSERT_EQ(rip.size(), 1u);
                ASSERT_NEAR(rip[0].x, 12.5f, 1e-3f);
                ASSERT_NEAR(rip[0].z, 12.5f, 1e-3f);

                VfxFrameData vfx_swim{};
                collect_vfx_frame(wsc, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 0.24f, nullptr, nullptr, vfx_swim);
                ASSERT_GT(vfx_swim.alpha_billboards.size(), 0u);
                ASSERT_GT(vfx_swim.alpha_discs.size(), 0u);
                ASSERT_EQ(vfx_swim.counts.dsplashes, 0u);

                // IdleWater across all astw direction clips (1002..1006): snorkel-hover (1.20 s) vs head-peek (3.60 s)
                wsc.ants[0].state = ants::sim::UnitState::Swimming;
                wsc.ants[0].loco_clip = 1002u;  // astw201 (non-1006 direction must also select idlewater!)
                rip.clear();
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.20f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const auto hover_inst = units_chk.instances()[0];
                ASSERT_GE(hover_inst.pose_row, static_cast<float>(idlew_clip->start_row));
                ASSERT_LE(hover_inst.pose_row, static_cast<float>(idlew_clip->start_row + idlew_clip->frame_count - 1u));
                ASSERT_NEAR(hover_inst.y, UnitsRenderer3D::kSwimmerIdleHoverDepthFrac * sw_scale, 0.03f);
                ASSERT_NEAR(hover_inst.z, 12.5f + UnitsRenderer3D::kSwimmerSubmergeParallaxZ - 0.415f * sw_scale, 0.02f);

                rip.clear();
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 3.60f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const auto peek_inst = units_chk.instances()[0];
                ASSERT_GE(peek_inst.pose_row, static_cast<float>(idlew_clip->start_row));
                ASSERT_LE(peek_inst.pose_row, static_cast<float>(idlew_clip->start_row + idlew_clip->frame_count - 1u));
                ASSERT_NEAR(peek_inst.y, UnitsRenderer3D::kSwimmerIdlePeekDepthFrac * sw_scale, 0.03f);
                ASSERT_GT(peek_inst.y, hover_inst.y + 0.20f);  // head + yellow goggles break cleanly dry above Y=+0.004
                ASSERT_NEAR(peek_inst.z, 12.5f - 0.045f * sw_scale, 0.02f);

                // Shoreline clearance: pushes inward away from South/North/East/West land edges and
                // cancels cleanly inside narrow 1-tile channels bordered on opposite sides!
                {
                    ants::sim::WorldState shore_w{};
                    shore_w.width = 8u;
                    shore_w.height = 8u;
                    shore_w.cells.resize(64u);
                    for (auto& c : shore_w.cells) c.terrain_type = ants::sim::TERRAIN_WALKABLE;
                    // Open 4x3 pond at x=[2..5], y=[2..4], plus 1-tile E-W canal at (6, 3) bordered N & S by land
                    for (uint32_t r = 2u; r <= 4u; ++r) {
                        for (uint32_t c = 2u; c <= 5u; ++c) {
                            shore_w.cells[r * 8u + c].terrain_type = ants::sim::TERRAIN_WATER;
                        }
                    }
                    shore_w.cells[3u * 8u + 6u].terrain_type = ants::sim::TERRAIN_WATER;
                    shore_w.cells[3u * 8u + 7u].terrain_type = ants::sim::TERRAIN_WATER;

                    const auto s_south = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 3.5f, 4.5f);
                    ASSERT_LT(s_south.nudge_z, -0.20f);  // pushed North away from South land
                    ASSERT_NEAR(s_south.parallax_z, UnitsRenderer3D::kSwimmerSubmergeParallaxZ, 1e-3f);

                    const auto s_north = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 3.5f, 2.5f);
                    ASSERT_GT(s_north.nudge_z, +0.20f);  // pushed South away from North land
                    ASSERT_GT(s_north.parallax_z, -0.01f);  // North parallax suppressed next to North shore

                    const auto s_open = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 3.5f, 3.5f);
                    ASSERT_NEAR(s_open.nudge_x, 0.0f, 1e-3f);
                    ASSERT_NEAR(s_open.nudge_z, 0.0f, 1e-3f);
                    ASSERT_NEAR(s_open.parallax_z, UnitsRenderer3D::kSwimmerSubmergeParallaxZ, 1e-3f);

                    const auto s_canal = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 6.5f, 3.5f);
                    ASSERT_NEAR(s_canal.nudge_z, -0.02f, 0.03f);  // cancels cleanly dead-center in 1-tile canal
                }

                VfxFrameData vfx_peek{};
                collect_vfx_frame(wsc, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 3.04f, nullptr, nullptr, vfx_peek);
                ASSERT_GT(vfx_peek.alpha_discs.size(), 0u);
                ASSERT_EQ(vfx_peek.counts.dsplashes, 0u);

                // Smooth water transitions: Dive (land -> swim depth), Surface (water -> land), ShovelWater (chest-high)
                wsc.ants[0].state = ants::sim::UnitState::DivingInWater;
                wsc.ants[0].loco_clip = 987u;  // asdi301 (1040 ms)
                wsc.ants[0].clip_elapsed_ms = 100u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_NEAR(units_chk.instances()[0].y, 0.0f, 0.02f);
                wsc.ants[0].clip_elapsed_ms = 980u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_LT(units_chk.instances()[0].y, -0.90f);

                wsc.ants[0].state = ants::sim::UnitState::ExitingWater;
                wsc.ants[0].loco_clip = 992u;  // asgo301 (420 ms)
                wsc.ants[0].clip_elapsed_ms = 10u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_LT(units_chk.instances()[0].y, -0.60f);
                wsc.ants[0].clip_elapsed_ms = 340u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_NEAR(units_chk.instances()[0].y, 0.0f, 0.02f);

                wsc.ants[0].state = ants::sim::UnitState::BuildingBridge;
                wsc.ants[0].loco_clip = 1041u;  // asbbw301 (500 ms)
                wsc.ants[0].is_swimming = true;
                wsc.ants[0].clip_elapsed_ms = 60u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                const float row_early = units_chk.instances()[0].pose_row;
                ASSERT_GE(row_early, static_cast<float>(shovelw_clip->start_row));
                ASSERT_LE(row_early, static_cast<float>(shovelw_clip->start_row + shovelw_clip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].y, UnitsRenderer3D::kSwimmerWorkDepthFrac * sw_scale, 0.03f);
                // Bridge dig clip_u must stay locked to clip_elapsed_ms (invariant to wall-clock time_sec).
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 7.25f, rip, boxes);
                ASSERT_NEAR(units_chk.instances()[0].pose_row, row_early, 1e-4f);
                wsc.ants[0].clip_elapsed_ms = 320u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 7.25f, rip, boxes);
                ASSERT_GT(units_chk.instances()[0].pose_row, row_early + 2.0f);
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerSwimDepthFrac, -0.98f, 1e-4f);
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerIdleHoverDepthFrac, -0.92f, 1e-4f);
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerWorkDepthFrac, -0.98f, 1e-4f);
            }

            units_chk.shutdown();
            ants::gl::delete_buffers(1, &u_inst_vbo);
            u_tex.shutdown();

            // Live full-renderer close-up screenshots on TREASURE.LVL showing Worker (death1 back-lying),
            // Combat (death3 bulky back-lying), Fire (death2 flank sprawl), and Bomber (death4 belly sprawl)
            // across collapse, morph burst, peak skeleton hold, and half-submerged ground absorption!
            renderer.set_level(level);
            const auto& g_tr = sim.grid();
            int32_t spot_x = static_cast<int32_t>(level.width / 2u);
            int32_t spot_y = static_cast<int32_t>(level.height / 2u);
            bool found_strip = false;
            for (int32_t r = 6; r < static_cast<int32_t>(g_tr.height()) - 6 && !found_strip; ++r) {
                for (int32_t c = 6; c < static_cast<int32_t>(g_tr.width()) - 12 && !found_strip; ++c) {
                    bool ok = true;
                    for (int32_t dy = -2; dy <= 2 && ok; ++dy) {
                        for (int32_t dx = -1; dx <= 7 && ok; ++dx) {
                            const auto& cell = g_tr.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r + dy));
                            if (cell.terrain_type != ants::sim::TERRAIN_WALKABLE ||
                                cell.is_obstacle_overlay || cell.base_owner_team != 255u ||
                                cell.interactive_id != ants::sim::TILE_EMPTY) {
                                ok = false;
                            }
                        }
                    }
                    if (ok) {
                        spot_x = c;
                        spot_y = r;
                        found_strip = true;
                    }
                }
            }

            if (!dump_dir.empty()) {
                auto border = snap;
                border.fog_of_war_enabled = false;
                border.ants.clear();
                renderer.camera().set_zoom(3.0f, 480, 270, level.width, level.height);
                renderer.camera().center_on(31 * 32, 4 * 32, level.width, level.height);
                renderer.begin_frame();
                renderer.render_world(border, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.request_screenshot(dump_dir + "/treasure_top.png");
                renderer.end_frame();
                // The north-east and south-west approaches have neighboring obstacles.
                for (const auto& pos : std::array<std::array<int, 2>, 8>{{
                         {31, 2}, {33, 2}, {30, 3}, {34, 2}, {35, 4}, {31, 5}, {32, 5}, {34, 5}}}) {
                    ASSERT_FALSE(g_tr.get_cell(static_cast<uint32_t>(pos[0]), static_cast<uint32_t>(pos[1])).static_solid);
                    ants::sim::AntSnapshot ant{};
                    ant.id = static_cast<uint32_t>(border.ants.size());
                    ant.type = ants::sim::AntType::Worker;
                    ant.state = ants::sim::UnitState::Idle;
                    ant.facing = pos[0] == 35 ? 4u : 2u;
                    ant.tile_x = pos[0];
                    ant.tile_y = pos[1];
                    ant.px = ant.tile_x * 32 + 16;
                    ant.py = ant.tile_y * 32 + 16;
                    ant.hp = ant.max_hp = 10u;
                    ant.loco_clip = 0x7FFEu;
                    border.ants.push_back(ant);
                }
                renderer.camera().set_zoom(3.0f, 480, 270, level.width, level.height);
                renderer.camera().center_on(33 * 32, 4 * 32 - 10, level.width, level.height);
                renderer.begin_frame();
                renderer.render_world(border, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.request_screenshot(dump_dir + "/steakwhiz_verify.png");
                renderer.end_frame();
            }

            auto make_dying_snap = [&](float norm_u) {
                ants::sim::WorldState dw = snap;
                dw.fog_of_war_enabled = false;
                dw.match_time_remaining_ms = 0u;  // triggers fresh shadow pass on each captured pose
                dw.ants.clear();
                // Slot order: Worker(Death1 back), Combat(Death3 back), Fire(Death2 flank), Bomber(Death4 belly)
                static constexpr ants::sim::AntType kTypes[4] = {
                    ants::sim::AntType::Worker, ants::sim::AntType::Combat,
                    ants::sim::AntType::Fire, ants::sim::AntType::Bomber
                };
                static constexpr uint32_t kVariants[4] = {0u, 2u, 1u, 3u};
                static constexpr uint8_t kFacings[4] = {4u, 4u, 4u, 5u};
                for (uint32_t idx = 0u; idx < 4u; ++idx) {
                    const uint32_t v = kVariants[idx];
                    const uint16_t clip_id = static_cast<uint16_t>(102u + v);
                    const uint32_t target_ms = static_cast<uint32_t>(
                        std::lround(norm_u * static_cast<float>(ants::sim::effect_spec::kDeathMs[v])));
                    const auto mc = ants::sim::movement::clip_by_chd(clip_id, false);
                    uint16_t f_idx = 0u;
                    uint16_t left_ms = 0u;
                    if (mc.valid() && mc.count > 0u) {
                        uint32_t acc = 0u;
                        f_idx = static_cast<uint16_t>(mc.count - 1u);
                        for (uint16_t i = 0u; i < mc.count; ++i) {
                            const uint32_t d = std::max<uint32_t>(1u, mc.duration(i));
                            if (acc + d > target_ms) {
                                f_idx = i;
                                left_ms = static_cast<uint16_t>(acc + d - target_ms);
                                break;
                            }
                            acc += d;
                        }
                    }
                    ants::sim::AntSnapshot a{};
                    a.id = 1200u + idx;
                    a.player_id = static_cast<uint8_t>(idx);
                    a.type = kTypes[idx];
                    a.state = ants::sim::UnitState::Dead;
                    a.facing = kFacings[idx];
                    a.tile_x = spot_x + static_cast<int32_t>(idx) * 2;
                    a.tile_y = spot_y;
                    a.px = a.tile_x * 32 + 16;
                    a.py = a.tile_y * 32 + 16;
                    a.hp = 0u;
                    a.max_hp = 10u;
                    a.loco_clip = clip_id;
                    a.loco_frame = f_idx;
                    a.loco_left_ms = left_ms;
                    a.is_holding = (idx == 0u || idx == 1u);
                    dw.ants.push_back(a);
                }
                return dw;
            };

            const ants::app::ScreenLayout full_death = ants::app::ScreenLayout::full_bleed_size(960, 540);
            renderer.set_layout(full_death);
            renderer.camera().set_zoom(2.35f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
            renderer.camera().center_on((spot_x + 3) * 32 + 16, spot_y * 32 + 16, level.width, level.height);

            struct DeathShot { float u; uint32_t clock_ms; const char* fname; };
            static constexpr DeathShot kShots[4] = {
                {0.217f, 1500u, "/death_skull_stage1_collapse.png"},
                {0.375f, 1650u, "/death_skull_morph_burst.png"},
                {0.540f, 1850u, "/death_skull_stage2_peak.png"},
                {0.800f, 2100u, "/death_skull_stage2_sinking.png"},
            };
            for (const DeathShot& sh : kShots) {
                const auto dworld = make_dying_snap(sh.u);
                renderer.pin_animation_clock(sh.clock_ms);
                renderer.begin_frame();
                renderer.render_world(dworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + sh.fname);
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().deaths, 4u);
            }

            // Close-up mid-blink screenshot (ant_blink_closed.png):
            // Far-left Worker has wide-open eyes for reference; the next 5 classes (Worker, Combat, Fire,
            // Thief, Swimmer) are pinned at exact mid-blink (t = 0.09 s, blink_u ~= 0.50 -> t = 2.47 s closed eyelids).
            {
                ants::sim::WorldState bworld = snap;
                bworld.fog_of_war_enabled = false;
                bworld.match_time_remaining_ms = 0u;
                bworld.ants.clear();

                auto pick_blink_id = [](uint32_t start_id, bool want_closed) -> uint32_t {
                    for (uint32_t id = start_id; id < start_id + 10000u; ++id) {
                        const float period = 3.80f + static_cast<float>(id % 7u) * 0.10f;
                        const float offset = std::fmod(static_cast<float>(id) * 1.37f, period);
                        const float cyc = std::fmod(0.09f + offset, period);
                        const float th_phase = std::fmod(static_cast<float>(id) * 0.61803399f, 1.0f);
                        const int th_cycle = static_cast<int>(std::floor((0.09f + th_phase * 2.52f) / 2.52f));
                        if (want_closed) {
                            if (cyc >= 0.070f && cyc <= 0.110f && (th_cycle % 3) != 2) return id;
                        } else {
                            if (cyc >= 1.20f && cyc <= 2.40f) return id;
                        }
                    }
                    return start_id;
                };

                static constexpr ants::sim::AntType kBlinkTypes[6] = {
                    ants::sim::AntType::Worker,  // open-eye reference (far left)
                    ants::sim::AntType::Worker,  // mid-blink
                    ants::sim::AntType::Combat,  // mid-blink
                    ants::sim::AntType::Fire,    // mid-blink
                    ants::sim::AntType::Thief,   // mid-blink
                    ants::sim::AntType::Swimmer  // mid-blink
                };
                uint32_t next_id = 0u;
                for (uint32_t i = 0u; i < 6u; ++i) {
                    const uint32_t chosen_id = pick_blink_id(next_id, i > 0u);
                    next_id = chosen_id + 1u;
                    ants::sim::AntSnapshot a{};
                    a.id = chosen_id;
                    a.player_id = static_cast<uint8_t>(i & 3u);
                    a.type = kBlinkTypes[i];
                    a.state = ants::sim::UnitState::Idle;
                    a.facing = 4u;  // South: facing directly toward the camera
                    a.tile_x = spot_x + static_cast<int32_t>(i);
                    a.tile_y = spot_y;
                    a.px = a.tile_x * 32 + 16;
                    a.py = a.tile_y * 32 + 16;
                    a.hp = 10u;
                    a.max_hp = 10u;
                    a.loco_clip = 0x7FFEu;
                    bworld.ants.push_back(a);
                }

                renderer.camera().set_zoom(2.65f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on((spot_x + 2) * 32 + 32, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(90u);  // time_sec = 0.090 s -> exact mid-blink (t = 2.47 s)
                renderer.begin_frame();
                renderer.render_world(bworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/ant_blink_closed.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            }

            // Front & Rear-view QA screenshots across all 6 ant classes in BOTH LOD0 (zoom >= 0.52) and LOD1 (zoom < 0.52):
            //   1. showcase_front_all6_lod0.png    — all 6 classes facing South (row 0) & SouthWest (row 1) across 4 teams at zoom 2.0 (LOD0)
            //   2. showcase_front_closeup_lod0.png — ultra-closeup front view of Combat, Fire, Swimmer & Bomber (LOD0)
            //   3. showcase_default_zoom_lod0.png  — default gameplay zoom 0.7071x confirming Showcase-grade LOD0 in-world
            //   4. walk_back_all6_lod0.png         — all 6 classes walking North (row 0) & NorthEast (row 1) at zoom 1.95 (LOD0)
            //   5. walk_back_closeup_lod0.png      — tight close-up of Combat, Bomber & Thief rear backs walking N/NE (LOD0)
            //   6. walk_back_all6_lod1.png         — all 6 classes walking North & NorthEast at zoom 0.48 (LOD1)
            {
                ants::sim::WorldState rworld = snap;
                rworld.fog_of_war_enabled = false;
                rworld.match_time_remaining_ms = 0u;
                rworld.ants.clear();

                static constexpr ants::sim::AntType kAllSix[6] = {
                    ants::sim::AntType::Combat,
                    ants::sim::AntType::Fire,
                    ants::sim::AntType::Swimmer,
                    ants::sim::AntType::Bomber,
                    ants::sim::AntType::Thief,
                    ants::sim::AntType::Worker
                };

                // Front lineup across all 6 classes & all 4 team colors (Green, Red, Blue, Black)
                ants::sim::WorldState fworld = rworld;
                for (uint32_t row = 0u; row < 2u; ++row) {
                    const uint8_t face = (row == 0u) ? 4u : 5u;  // 4=South (full front), 5=SouthWest (front 3/4)
                    for (uint32_t i = 0u; i < 6u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = 9100u + row * 10u + i;
                        a.player_id = static_cast<uint8_t>((i + row * 2u) & 3u);
                        a.type = kAllSix[i];
                        a.state = ants::sim::UnitState::Idle;
                        a.facing = face;
                        a.tile_x = spot_x + static_cast<int32_t>(i);
                        a.tile_y = spot_y + static_cast<int32_t>(row * 2u) - 1;
                        a.px = spot_x * 32 + static_cast<int32_t>(i) * 44 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.loco_clip = 0x7FFEu;
                        fworld.ants.push_back(a);
                    }
                }

                // (1) Front lineup of all 6 classes across all 4 teams (LOD0)
                renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(1400u);
                renderer.begin_frame();
                renderer.render_world(fworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/showcase_front_all6_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (2) Tight front close-up on Combat (Green), Fire (Red), Swimmer (Blue), Bomber (Black)
                renderer.camera().set_zoom(3.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 82, spot_y * 32 - 12, level.width, level.height);
                renderer.pin_animation_clock(1400u);
                renderer.begin_frame();
                renderer.render_world(fworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/showcase_front_closeup_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (3) Default gameplay zoom 0.7071x MUST stay at Showcase-grade LOD0 (>= kLodSwitchZoom 0.52f)
                renderer.camera().set_zoom(0.7071f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(1400u);
                renderer.begin_frame();
                renderer.render_world(fworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/showcase_default_zoom_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (3b) Power-up Morph VFX Showcase across all 5 powered-up classes (Combat, Bomber, Fire, Thief, Swimmer):
                //      peak metamorphosis flash (385 ms) and hero emergence particle burst (430 ms)!
                if (!dump_dir.empty()) {
                    static constexpr ants::sim::AntType kMorphFive[5] = {
                        ants::sim::AntType::Combat,
                        ants::sim::AntType::Bomber,
                        ants::sim::AntType::Fire,
                        ants::sim::AntType::Thief,
                        ants::sim::AntType::Swimmer
                    };
                    const auto getpow_frame_for_ms = [&](uint32_t target_ms, uint16_t& frame_out, uint16_t& left_out) {
                        const auto& anim = archive.get_animation(55u);
                        uint32_t accum = 0u;
                        frame_out = 0u;
                        left_out = 0u;
                        for (size_t fi = 0u; fi < anim.subitems.size(); ++fi) {
                            const uint32_t d = std::max<uint32_t>(1u, static_cast<uint32_t>(anim.subitems[fi].val3));
                            if (target_ms < accum + d || fi + 1u == anim.subitems.size()) {
                                frame_out = static_cast<uint16_t>(fi);
                                const uint32_t into = (target_ms > accum) ? std::min<uint32_t>(target_ms - accum, d) : 0u;
                                left_out = static_cast<uint16_t>(d - into);
                                return;
                            }
                            accum += d;
                        }
                    };
                    const auto dump_morph_frame = [&](uint32_t elapsed_ms, const char* fname) {
                        uint16_t gframe = 0u;
                        uint16_t gleft = 0u;
                        getpow_frame_for_ms(elapsed_ms, gframe, gleft);
                        ants::sim::WorldState mworld = rworld;
                        for (uint32_t i = 0u; i < 5u; ++i) {
                            ants::sim::AntSnapshot ma{};
                            ma.id = 9500u + i;
                            ma.player_id = static_cast<uint8_t>(i & 3u);
                            ma.type = kMorphFive[i];
                            ma.state = ants::sim::UnitState::PoweringUp;
                            ma.facing = 4u;
                            ma.tile_x = spot_x + static_cast<int32_t>(i * 2u) - 1;
                            ma.tile_y = spot_y;
                            ma.px = ma.tile_x * 32 + 16;
                            ma.py = ma.tile_y * 32 + 16;
                            ma.hp = 10u;
                            ma.max_hp = 10u;
                            ma.loco_clip = 55u;
                            ma.loco_frame = gframe;
                            ma.loco_left_ms = gleft;
                            mworld.ants.push_back(ma);
                        }
                        renderer.camera().set_zoom(1.75f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                        renderer.camera().center_on((spot_x + 3) * 32 + 16, spot_y * 32 + 16, level.width, level.height);
                        renderer.pin_animation_clock(1200u + elapsed_ms);
                        renderer.begin_frame();
                        renderer.render_world(mworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                        renderer.request_screenshot(dump_dir + "/" + fname);
                        renderer.end_frame();
                        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                        ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().getpows, 5u);
                    };
                    dump_morph_frame(240u, "powerup_morph_aura_240ms.png");
                    dump_morph_frame(385u, "powerup_morph_peak_385ms.png");
                    dump_morph_frame(430u, "powerup_morph_burst_430ms.png");
                    dump_morph_frame(500u, "powerup_morph_burst_500ms.png");
                }

                static constexpr ants::sim::AntType kBackSix[6] = {
                    ants::sim::AntType::Combat,
                    ants::sim::AntType::Bomber,
                    ants::sim::AntType::Thief,
                    ants::sim::AntType::Fire,
                    ants::sim::AntType::Swimmer,
                    ants::sim::AntType::Worker
                };
                for (uint32_t row = 0u; row < 2u; ++row) {
                    const uint8_t face = (row == 0u) ? 0u : 1u;  // 0=North (full back), 1=NorthEast (rear 3/4)
                    for (uint32_t i = 0u; i < 6u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = 9200u + row * 10u + i;
                        a.player_id = static_cast<uint8_t>((i + row) & 3u);
                        a.type = kBackSix[i];
                        a.state = ants::sim::UnitState::Walking;
                        a.facing = face;
                        a.tile_x = spot_x + static_cast<int32_t>(i);
                        a.tile_y = spot_y + static_cast<int32_t>(row * 2u) - 1;
                        a.px = spot_x * 32 + static_cast<int32_t>(i) * 44 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.loco_clip = 0x7FFEu;
                        rworld.ants.push_back(a);
                    }
                }

                // (4) All 6 classes rear Walk at LOD0 (zoom 1.95 >= 0.52)
                renderer.camera().set_zoom(1.95f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(340u);
                renderer.begin_frame();
                renderer.render_world(rworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/walk_back_all6_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (5) Close-up Walk stride frame 2 of Combat, Bomber & Thief backs (LOD0)
                renderer.camera().set_zoom(2.25f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 60, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(540u);
                renderer.begin_frame();
                renderer.render_world(rworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/walk_back_closeup_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (6) All 6 classes rear Walk at LOD1 (zoom 0.48 < kLodSwitchZoom 0.52)
                renderer.camera().set_zoom(0.48f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(340u);
                renderer.begin_frame();
                renderer.render_world(rworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/walk_back_all6_lod1.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 1u);

                // (7) Wave 6 Conditional Weather Outfits (Snow Winter Jackets & Rain Storm Ponchos) across all 6 ant classes
                //     and all 4 teams (front/3-4 + rear/3-4) + bit-identical Day restoration (u_weatherGear = 0).
                {
                    int32_t ww = 0, wh = 0;
                    renderer.get_output_size(ww, wh);
                    ASSERT_GT(ww, 0);
                    ASSERT_GT(wh, 0);
                    const size_t nbytes = static_cast<size_t>(ww) * static_cast<size_t>(wh) * 4u;

                    ants::sim::WorldState empty_weather_world = fworld;
                    empty_weather_world.ants.clear();

                    renderer.set_storm_seed_3d(42u);
                    renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);

                    // Count geometry against a matching empty depth buffer. Color deltas also
                    // include cast shadows and vary with the weather's lighting and PCF radius.
                    std::vector<float> empty_depth(nbytes / 4u);
                    std::vector<float> depth(empty_depth.size());
                    auto render_weather_shot = [&](ants::app::render3d::LightingPreset preset,
                                                   const ants::sim::WorldState& wstate,
                                                   uint32_t clock_ms,
                                                   std::vector<uint8_t>& out_rgba,
                                                   const char* fname,
                                                   bool expect_shadow_update,
                                                   size_t* coverage = nullptr) {
                        renderer.set_lighting_preset_3d(preset);
                        renderer.pin_animation_clock(clock_ms);
                        renderer.begin_frame();
                        renderer.render_world(wstate, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                        if (wstate.ants.empty() || coverage != nullptr) {
                            auto& target = coverage == nullptr ? empty_depth : depth;
                            ants::gl::read_pixels(0, 0, ww, wh, ants::gl::kDepthComponent, ants::gl::kFloat, target.data());
                            if (coverage != nullptr) {
                                *coverage = 0u;
                                for (size_t i = 0; i < depth.size(); ++i) {
                                    if (depth[i] < empty_depth[i]) ++(*coverage);
                                }
                            }
                        }
                        out_rgba.assign(nbytes, 0u);
                        ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_rgba.data(), ww * 4));
                        if (fname != nullptr && !dump_dir.empty()) {
                            renderer.request_screenshot(dump_dir + "/" + fname);
                        }
                        renderer.end_frame();
                        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                        ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
                        ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);
                        if (expect_shadow_update) {
                            ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                        }
                    };

                    auto count_diff_pixels = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int thresh) -> size_t {
                        size_t n = 0u;
                        const size_t sz = std::min(a.size(), b.size());
                        for (size_t i = 0u; i + 3u < sz; i += 4u) {
                            const int d = std::abs(static_cast<int>(a[i + 0u]) - static_cast<int>(b[i + 0u])) +
                                          std::abs(static_cast<int>(a[i + 1u]) - static_cast<int>(b[i + 1u])) +
                                          std::abs(static_cast<int>(a[i + 2u]) - static_cast<int>(b[i + 2u]));
                            if (d > thresh) ++n;
                        }
                        return n;
                    };

                    // Front & 3/4 lineup (all 6 classes x 4 teams) in Day, Snow, and Storm + empty baselines for ant-silhouette proof
                    size_t day_ant_px = 0u, snow_ant_px = 0u, rain_ant_px = 0u;
                    std::vector<uint8_t> day_empty, day_front, day_front_restored;
                    std::vector<uint8_t> snow_empty, snow_front, snow_back;
                    std::vector<uint8_t> rain_empty, rain_front, rain_back;

                    // Enter Day from Storm for both comparisons. Otherwise the first frame
                    // can inherit a held sun angle from the preceding untimed walk sequence.
                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, rworld, 340u, rain_back, nullptr, true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Day, empty_weather_world, 1200u, day_empty, nullptr, false);
                    render_weather_shot(ants::app::render3d::LightingPreset::Day, fworld, 1200u, day_front, "weather_day_classic_all6.png", true, &day_ant_px);

                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, empty_weather_world, 1200u, snow_empty, nullptr, true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, fworld, 1200u, snow_front, "weather_snow_all6_front.png", true, &snow_ant_px);

                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, empty_weather_world, 1200u, rain_empty, nullptr, true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, fworld, 1200u, rain_front, "weather_rain_all6_front.png", true, &rain_ant_px);

                    // Rear full-back & rear 3/4 walking lineup in Snow and Storm
                    renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, rworld, 340u, snow_back, "weather_snow_all6_back.png", true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, rworld, 340u, rain_back, "weather_rain_all6_back.png", true);

                    // Restore Day and verify 100% bit-identical classic ants (zero lingering winter jacket / rain poncho pixels or shadows!)
                    renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                    render_weather_shot(ants::app::render3d::LightingPreset::Day, fworld, 1200u, day_front_restored, nullptr, true);
                    ASSERT_TRUE(day_front == day_front_restored);

                    std::cout << " [ant depth pixels] day=" << day_ant_px << " snow=" << snow_ant_px
                              << " rain=" << rain_ant_px << "\n";
                    ASSERT_GT(day_ant_px, 12000u);
                    if (studio_dir.empty()) {
                        ASSERT_GT(snow_ant_px, day_ant_px + 400u);
                        ASSERT_GT(rain_ant_px, day_ant_px + 400u);
                    } else {
                        // Studio masters have no jacket/poncho nodes. Lighting changes
                        // below must preserve the full silhouette in each preset.
                        ASSERT_EQ(snow_ant_px, day_ant_px);
                        ASSERT_EQ(rain_ant_px, day_ant_px);
                    }

                    size_t ant_diff_snow_day = 0u;
                    size_t ant_diff_rain_day = 0u;
                    size_t ant_diff_snow_rain = 0u;
                    for (size_t i = 0u; i + 3u < nbytes; i += 4u) {
                        const int dd = std::abs(static_cast<int>(day_front[i]) - static_cast<int>(day_empty[i])) +
                                       std::abs(static_cast<int>(day_front[i + 1u]) - static_cast<int>(day_empty[i + 1u])) +
                                       std::abs(static_cast<int>(day_front[i + 2u]) - static_cast<int>(day_empty[i + 2u]));
                        const int ds = std::abs(static_cast<int>(snow_front[i]) - static_cast<int>(snow_empty[i])) +
                                       std::abs(static_cast<int>(snow_front[i + 1u]) - static_cast<int>(snow_empty[i + 1u])) +
                                       std::abs(static_cast<int>(snow_front[i + 2u]) - static_cast<int>(snow_empty[i + 2u]));
                        const int dr = std::abs(static_cast<int>(rain_front[i]) - static_cast<int>(rain_empty[i])) +
                                       std::abs(static_cast<int>(rain_front[i + 1u]) - static_cast<int>(rain_empty[i + 1u])) +
                                       std::abs(static_cast<int>(rain_front[i + 2u]) - static_cast<int>(rain_empty[i + 2u]));
                        if (dd <= 18 && ds <= 18 && dr <= 18) continue;
                        const int sd = std::abs(static_cast<int>(snow_front[i]) - static_cast<int>(day_front[i])) +
                                       std::abs(static_cast<int>(snow_front[i + 1u]) - static_cast<int>(day_front[i + 1u])) +
                                       std::abs(static_cast<int>(snow_front[i + 2u]) - static_cast<int>(day_front[i + 2u]));
                        const int rd = std::abs(static_cast<int>(rain_front[i]) - static_cast<int>(day_front[i])) +
                                       std::abs(static_cast<int>(rain_front[i + 1u]) - static_cast<int>(day_front[i + 1u])) +
                                       std::abs(static_cast<int>(rain_front[i + 2u]) - static_cast<int>(day_front[i + 2u]));
                        const int sr = std::abs(static_cast<int>(snow_front[i]) - static_cast<int>(rain_front[i])) +
                                       std::abs(static_cast<int>(snow_front[i + 1u]) - static_cast<int>(rain_front[i + 1u])) +
                                       std::abs(static_cast<int>(snow_front[i + 2u]) - static_cast<int>(rain_front[i + 2u]));
                        if (sd > 24) ++ant_diff_snow_day;
                        if (rd > 24) ++ant_diff_rain_day;
                        if (sr > 24) ++ant_diff_snow_rain;
                    }
                    ASSERT_GT(ant_diff_snow_day, 10000u);
                    ASSERT_GT(ant_diff_rain_day, 10000u);
                    ASSERT_GT(ant_diff_snow_rain, 10000u);
                    ASSERT_GT(count_diff_pixels(snow_back, rain_back, 24), 20000u);
                }
            }

            // Close-up Swimmer shoreline QA screenshots on ISLANDS.LVL:
            //   1. swimmer_shoreline_swim.png       — active freestyle swimming right beside South & side shore banks
            //   2. swimmer_shoreline_idle_hover.png — idle snorkel-hover (0..2.88 s) beside shore banks
            //   3. swimmer_shoreline_idle_peek.png  — idle upright head-peek (3.06..4.185 s, head & goggles dry above water)
            ants::assets::LevelData islands_sw;
            if (islands_sw.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/ISLANDS.LVL")) {
                ants::sim::SimulationEngine sim_sw;
                sim_sw.init(islands_sw, 19u);
                sim_sw.tick();
                renderer.set_level(islands_sw);
                const auto& g_sw = sim_sw.grid();

                // Locate a clean horizontal water strip immediately north of a solid land shoreline (hardest oblique case!)
                int32_t bay_x = static_cast<int32_t>(islands_sw.width / 2u);
                int32_t bay_y = static_cast<int32_t>(islands_sw.height / 2u);
                bool found_bay = false;
                for (int32_t r = 5; r < static_cast<int32_t>(g_sw.height()) - 5 && !found_bay; ++r) {
                    for (int32_t c = 5; c < static_cast<int32_t>(g_sw.width()) - 8 && !found_bay; ++c) {
                        bool ok = true;
                        for (int32_t dx = 0; dx < 4 && ok; ++dx) {
                            const auto& w0 = g_sw.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r));
                            const auto& w1 = g_sw.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r - 1));
                            const auto& land_s = g_sw.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r + 1));
                            if (w0.terrain_type != ants::sim::TERRAIN_WATER ||
                                w1.terrain_type != ants::sim::TERRAIN_WATER ||
                                land_s.terrain_type != ants::sim::TERRAIN_WALKABLE ||
                                land_s.is_obstacle_overlay) {
                                ok = false;
                            }
                        }
                        if (ok) {
                            bay_x = c;
                            bay_y = r;
                            found_bay = true;
                        }
                    }
                }
                ASSERT_TRUE(found_bay);

                // Pick ant IDs whose golden-ratio phase places them cleanly near phase == 0 (within +-0.03)
                // so pinning clock_ms puts all 4 shoreline swimmers cleanly in hover or full head-peek!
                auto pick_swimmer_id = [](uint32_t start_id) -> uint32_t {
                    for (uint32_t id = start_id; id < start_id + 2000u; ++id) {
                        const float ph = std::fmod(static_cast<float>(id) * 0.61803399f, 1.0f);
                        if (ph < 0.025f) return id;
                    }
                    return start_id;
                };
                uint32_t sw_ids[5] = {};
                uint32_t cur_id = 0u;
                for (size_t i = 0; i < 5u; ++i) {
                    sw_ids[i] = pick_swimmer_id(cur_id);
                    cur_id = sw_ids[i] + 1u;
                }

                // Also locate the nearest North shoreline water tile above the bay so we verify BOTH North & South banks!
                int32_t north_y = bay_y - 1;
                while (north_y > 2 &&
                       g_sw.get_cell(static_cast<uint32_t>(bay_x + 2), static_cast<uint32_t>(north_y - 1)).terrain_type ==
                           ants::sim::TERRAIN_WATER) {
                    --north_y;
                }

                auto build_swimmer_world = [&](ants::sim::UnitState st, uint16_t loco_clip) {
                    ants::sim::WorldState sw_w = sim_sw.get_world_state();
                    sw_w.fog_of_war_enabled = false;
                    sw_w.match_time_remaining_ms = 0u;
                    sw_w.ants.clear();
                    // 3 South-shore edge swimmers + 1 open-water swimmer + 1 North-shore edge swimmer (facing North!)
                    const int32_t tx_arr[5] = {bay_x, bay_x + 1, bay_x + 2, bay_x + 3, bay_x + 2};
                    const int32_t ty_arr[5] = {bay_y, bay_y, bay_y - 1, bay_y, north_y};
                    static constexpr uint8_t kFace[5] = {4u, 2u, 4u, 6u, 0u};  // S, E, S, W, N (toward North bank!)
                    for (size_t i = 0; i < 5u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = sw_ids[i];
                        a.player_id = static_cast<uint8_t>(i & 3u);
                        a.type = ants::sim::AntType::Swimmer;
                        a.state = st;
                        a.is_swimming = true;
                        a.facing = kFace[i];
                        a.tile_x = tx_arr[i];
                        a.tile_y = ty_arr[i];
                        a.px = a.tile_x * 32 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.loco_clip = loco_clip;
                        sw_w.ants.push_back(a);
                    }
                    return sw_w;
                };

                renderer.camera().set_zoom(2.60f, full_death.view().w / 2, full_death.view().h / 2, islands_sw.width, islands_sw.height);
                renderer.camera().center_on((bay_x + 1) * 32 + 32, bay_y * 32 + 8, islands_sw.width, islands_sw.height);

                // (a) Active freestyle swimming beside South shore bank
                {
                    const auto swim_w = build_swimmer_world(ants::sim::UnitState::Walking, 997u);
                    renderer.pin_animation_clock(120u);
                    renderer.begin_frame();
                    renderer.render_world(swim_w, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/swimmer_shoreline_swim.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }
                // (b) Idle snorkel-hover (t = 1.20 s -> snorkel dry above water, body submerged beneath)
                {
                    const auto hover_w = build_swimmer_world(ants::sim::UnitState::Swimming, 1006u);
                    renderer.pin_animation_clock(1200u);
                    renderer.begin_frame();
                    renderer.render_world(hover_w, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/swimmer_shoreline_idle_hover.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }
                // (c) Idle upright head-peek (t = 3.16 s -> full head/goggles/antennae/snorkel dry + surfacing ring!)
                {
                    const auto peek_w = build_swimmer_world(ants::sim::UnitState::Swimming, 1006u);
                    renderer.pin_animation_clock(3160u);
                    renderer.begin_frame();
                    renderer.render_world(peek_w, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/swimmer_shoreline_idle_peek.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }

                // Live-GL top-right real 3D `lunchbox.glb` carrying-food HUD badge QA screenshots:
                //   1. hud_carry_badge_single.png — single carrying ant (icon-only 36x34 badge, zero text)
                //   2. hud_carry_badge_group.png  — 4 selected ants with 2 carrying (70x34 badge + "2/4")
                {
                    ants::sim::WorldState cw = sim_sw.get_world_state();
                    cw.fog_of_war_enabled = false;
                    cw.match_time_remaining_ms = 245000u;
                    cw.ants.clear();
                    for (uint32_t i = 0u; i < 4u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = 8100u + i;
                        a.player_id = 0u;
                        a.type = ants::sim::AntType::Worker;
                        a.state = ants::sim::UnitState::Idle;
                        a.facing = 4u;
                        a.tile_x = bay_x + static_cast<int32_t>(i);
                        a.tile_y = bay_y + 1;
                        a.px = a.tile_x * 32 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.is_holding = (i < 2u);
                        cw.ants.push_back(a);
                    }

                    ants::app::HUD carry_hud;
                    g_smoke_clock_ms = 2200u;
                    carry_hud.set_ticks_function(&smoke_clock_ms);
                    carry_hud.set_text_metrics(&renderer);
                    carry_hud.set_layout(full_death);
                    carry_hud.set_modern_3d_hud(true);
                    carry_hud.init(0u);
                    renderer.camera().set_zoom(1.25f, full_death.view().w / 2, full_death.view().h / 2, islands_sw.width, islands_sw.height);
                    renderer.camera().center_on((bay_x + 1) * 32 + 16, (bay_y + 1) * 32 + 16, islands_sw.width, islands_sw.height);
                    renderer.pin_animation_clock(2200u);

                    auto read_rect_checksum = [&](const ants::app::LayoutRect& r) -> uint64_t {
                        int32_t ow = 0, oh = 0;
                        renderer.get_output_size(ow, oh);
                        if (ow <= 0 || oh <= 0) return 0u;
                        std::vector<uint8_t> rect_rgba(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u, 0u);
                        if (!renderer.backend()->read_pixels_rgba(nullptr, rect_rgba.data(), ow * 4)) return 0u;
                        const int32_t x0 = std::clamp(r.x, 0, ow);
                        const int32_t y0 = std::clamp(r.y, 0, oh);
                        const int32_t x1 = std::clamp(r.right(), 0, ow);
                        const int32_t y1 = std::clamp(r.bottom(), 0, oh);
                        uint64_t acc = 0u;
                        for (int32_t py = y0; py < y1; ++py) {
                            for (int32_t px = x0; px < x1; ++px) {
                                const size_t off = (static_cast<size_t>(py) * static_cast<size_t>(ow) + static_cast<size_t>(px)) * 4u;
                                acc += static_cast<uint64_t>(rect_rgba[off]) + static_cast<uint64_t>(rect_rgba[off + 1u]) * 3u +
                                       static_cast<uint64_t>(rect_rgba[off + 2u]) * 7u;
                            }
                        }
                        return acc;
                    };

                    // Baseline (unselected) checksum inside badge region
                    carry_hud.clear_selection();
                    renderer.begin_frame();
                    renderer.render_world(cw, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    carry_hud.render(renderer, archive, cw, renderer.camera());
                    const uint64_t base_sum = read_rect_checksum(carry_hud.hud_3d().layout().carry_icon_single);
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                    // (1) Single carrying ant -> icon-only 36x34 badge
                    carry_hud.select_ant(8100u);
                    renderer.begin_frame();
                    renderer.render_world(cw, g_sw, 8100, {8100u}, false, false, -1, -1, -1, 0.0f);
                    carry_hud.render(renderer, archive, cw, renderer.camera());
                    const uint64_t single_sum = read_rect_checksum(carry_hud.hud_3d().layout().carry_icon_single);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/hud_carry_badge_single.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_NE(single_sum, base_sum);

                    // (2) Multi-select 4 ants with 2 carrying -> 70x34 badge with 3D lunchbox + "2/4"
                    const std::vector<uint32_t> grp = {8100u, 8101u, 8102u, 8103u};
                    carry_hud.set_selected_ant_ids(grp);
                    renderer.begin_frame();
                    renderer.render_world(cw, g_sw, 8100, grp, false, false, -1, -1, -1, 0.0f);
                    carry_hud.render(renderer, archive, cw, renderer.camera());
                    const uint64_t grp_sum = read_rect_checksum(carry_hud.hud_3d().layout().carry_icon_group);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/hud_carry_badge_group.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_NE(grp_sum, 0u);
                }
            }

            // Live-GL MEDIUM.LVL center flower canopy occlusion & zero-petal-phasing QA screenshot:
            // Verifies overhead Block-1 flowers (Pass 6d) genuinely occlude ground power-ups (Pass 6b)
            // beneath them instead of letting the bolt depth-punch poke power-ups above the canopy.
            ants::assets::LevelData med_lvl;
            if (med_lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/MEDIUM.LVL")) {
                ants::sim::SimulationEngine sim_med;
                sim_med.init(med_lvl, 19u);
                sim_med.tick();
                renderer.set_level(med_lvl);
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
                renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, med_lvl.width, med_lvl.height);
                renderer.camera().center_on(29 * 32 + 8, 27 * 32 + 16, med_lvl.width, med_lvl.height);
                renderer.pin_animation_clock(800u);

                ants::sim::WorldState med_w = sim_med.get_world_state();
                med_w.fog_of_war_enabled = false;
                med_w.match_time_remaining_ms = 600000u;
                med_w.ants.clear();

                int mw = 0, mh = 0;
                renderer.backend()->get_output_size(mw, mh);
                const size_t mnbytes = static_cast<size_t>(mw) * static_cast<size_t>(mh) * 4u;
                auto capture_med = [&](const ants::sim::Grid& g_ref, std::vector<uint8_t>& out_px, const char* fname) {
                    renderer.begin_frame();
                    renderer.render_world(med_w, g_ref, -1, {}, false, false, -1, -1, -1, 0.0f);
                    out_px.assign(mnbytes, 0u);
                    ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_px.data(), mw * 4));
                    if (fname != nullptr && !dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/" + fname);
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                };
                auto diff_px = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) -> size_t {
                    size_t n = 0u;
                    const size_t sz = std::min(a.size(), b.size());
                    for (size_t i = 0u; i + 3u < sz; i += 4u) {
                        const int d = std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])) +
                                      std::abs(static_cast<int>(a[i + 1u]) - static_cast<int>(b[i + 1u])) +
                                      std::abs(static_cast<int>(a[i + 2u]) - static_cast<int>(b[i + 2u]));
                        if (d > 24) ++n;
                    }
                    return n;
                };
                auto set_pu = [](ants::sim::Grid& g, uint32_t cx, uint32_t cy, uint16_t tid, uint8_t ptype) {
                    auto& cell = g.get_cell_mut(cx, cy);
                    cell.interactive_id = tid;
                    cell.is_powerup = (ptype != 0u);
                    cell.powerup_type = ptype;
                };

                std::vector<uint8_t> med_bare, med_under_canopy, med_open_sand, med_qa;
                capture_med(sim_med.grid(), med_bare, nullptr);

                // Single Fire power-up dead-center beneath flower1a canopy (28, 28) vs identical Fire power-up on open sand (24, 28)
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::PU_FIRE, 2u);
                capture_med(sim_med.grid(), med_under_canopy, nullptr);
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::TILE_EMPTY, 0u);

                set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::PU_FIRE, 2u);
                capture_med(sim_med.grid(), med_open_sand, nullptr);

                const size_t canopy_pu_px = diff_px(med_under_canopy, med_bare);
                const size_t open_pu_px = diff_px(med_open_sand, med_bare);
                ASSERT_GT(open_pu_px, 400u);
                ASSERT_LT(canopy_pu_px * 2u, open_pu_px);

                // Full QA showcase frame: power-ups tucked under flower1a/flower1b canopies + open-sand control
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::PU_FIRE, 2u);
                set_pu(sim_med.grid_mut(), 29u, 29u, ants::sim::PU_FIRE, 2u);
                set_pu(sim_med.grid_mut(), 31u, 27u, ants::sim::PU_THIEF, 3u);
                capture_med(sim_med.grid(), med_qa, "medium_canopy_powerups.png");

                // Clear F1's spinning power-ups before F2 so stationary-ant caching is tested in isolation.
                set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::TILE_EMPTY, 0u);
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::TILE_EMPTY, 0u);
                set_pu(sim_med.grid_mut(), 29u, 29u, ants::sim::TILE_EMPTY, 0u);
                set_pu(sim_med.grid_mut(), 31u, 27u, ants::sim::TILE_EMPTY, 0u);

                // A waving hill would independently invalidate the same depth map.
                sim_med.grid_mut().anthills_mut().clear();

                // F2: Combat Ant sub-tick North walk step refreshes the 4K shadow map in lockstep
                // even with unchanged match_time_remaining_ms, while stationary frames reuse it.
                {
                    ants::sim::AntSnapshot ca{};
                    ca.id = 9101u;
                    ca.player_id = 0u;
                    ca.type = ants::sim::AntType::Combat;
                    ca.state = ants::sim::UnitState::Walking;
                    ca.facing = 0u;  // North
                    ca.tile_x = 24;
                    ca.tile_y = 28;
                    ca.px = ca.tile_x * 32 + 16;
                    ca.py = ca.tile_y * 32 + 16;
                    ca.hp = 10u;
                    ca.max_hp = 10u;
                    med_w.ants.push_back(ca);

                    auto render_step = [&](uint32_t clock_ms) {
                        renderer.pin_animation_clock(clock_ms);
                        renderer.begin_frame();
                        renderer.render_world(med_w, sim_med.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                        renderer.end_frame();
                        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    };
                    render_step(900u);  // initial ant spawn -> shadow refresh
                    ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    render_step(900u);  // paused walk cycle -> cached shadow reused
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    med_w.ants[0].py -= 4;  // sub-tick -4 px (-1/8 tile) North walk step, both clocks pinned
                    render_step(900u);
                    ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    render_step(900u);  // paused at the new position -> cached shadow reused
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    // F2b (#118): Spinning power-up with 0 ants and unchanged match_time_remaining_ms
                    // refreshes its shadow smoothly on every 60 FPS frame (and still reuses when paused).
                    med_w.ants.clear();
                    set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::PU_FIRE, 2u);
                    render_step(1000u);
                    ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                    ASSERT_EQ(renderer.renderer_3d()->last_dynamic_shadow_item_count(), 1u);
                    uint64_t prev_pu_hash = renderer.renderer_3d()->last_dynamic_shadow_item_hash();

                    // Same pinned clock (paused) -> cached shadow reused cleanly
                    render_step(1000u);
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    // 4 consecutive 16 ms frames (60 FPS) -> smooth per-frame shadow updates
                    for (uint32_t step = 1u; step <= 4u; ++step) {
                        render_step(1000u + step * 16u);
                        ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                        const uint64_t cur_pu_hash = renderer.renderer_3d()->last_dynamic_shadow_item_hash();
                        ASSERT_NE(cur_pu_hash, prev_pu_hash);
                        prev_pu_hash = cur_pu_hash;
                    }
                    set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::TILE_EMPTY, 0u);
                }
            }

            // F3: Square-pool 4 concave corners & convex island QA capture (4x 0.25-tile marching squares)
            {
                ants::assets::LevelData tut_lvl;
                ASSERT_TRUE(tut_lvl.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/tutorial/TUTORIAL.LVL"));
                ants::sim::SimulationEngine sim_tut;
                sim_tut.init(tut_lvl, 42u, 0x03u);
                sim_tut.tick();
                renderer.set_level(tut_lvl);
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
                renderer.camera().set_zoom(1.60f, full_death.view().w / 2, full_death.view().h / 2,
                                           tut_lvl.width, tut_lvl.height);
                // Center dead-on Zone 6 8x8 square pond (34..41, 23..30) + 3x3 grass island (35..37, 25..27)
                renderer.camera().center_on(38 * 32, 27 * 32, tut_lvl.width, tut_lvl.height);
                renderer.pin_animation_clock(1000u);

                ants::sim::WorldState tut_w = sim_tut.get_world_state();
                tut_w.fog_of_war_enabled = false;
                tut_w.match_time_remaining_ms = 600000u;
                tut_w.ants.clear();

                int tw = 0, th = 0;
                renderer.backend()->get_output_size(tw, th);
                std::vector<uint8_t> pool_px(static_cast<size_t>(tw) * static_cast<size_t>(th) * 4u, 0u);

                renderer.begin_frame();
                renderer.render_world(tut_w, sim_tut.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, pool_px.data(), tw * 4));
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/square_pool_corners.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                size_t water_px = 0u, land_px = 0u;
                for (size_t i = 0u; i + 3u < pool_px.size(); i += 16u) {
                    const int r = pool_px[i], g = pool_px[i + 1u], b = pool_px[i + 2u];
                    if (b > r + 18 && b > 55) ++water_px;
                    else if (g > 45 || r > 55) ++land_px;
                }
                ASSERT_GT(water_px, 500u);
                ASSERT_GT(land_px, 500u);
            }
        }

        // Smooth all-direction 3D panning regression checks:
        // (1) Preload eliminates mid-pan GLB/PNG/mipmap item loading & standard-map terrain FBO chunk baking
        // (2) 4K shadow map stays cached across multi-tile pans within shadow padding & throttles cleanly to ~10 Hz
        {
            const ants::app::ScreenLayout full_pan = ants::app::ScreenLayout::full_bleed_size(960, 540);
            renderer.set_layout(full_pan);
            renderer.set_level(level.for_roster(0u));  // Exclude waving flags from the no-motion pan.

            ants::sim::WorldState pan_world = snap;
            pan_world.ants.clear();  // No walking or carrying poses in the static pan fixture.
            pan_world.fog_of_war_enabled = false;
            pan_world.match_time_remaining_ms = 600000u;
            // Clear pre-placed spinning power-ups on a local grid copy so the 10 Hz no-motion pan throttle
            // is tested cleanly without animated dynamic shadow casters in the viewport.
            ants::sim::Grid pan_grid = sim.grid();
            pan_grid.anthills_mut().clear();
            for (uint32_t gy = 0u; gy < pan_grid.height(); ++gy) {
                for (uint32_t gx = 0u; gx < pan_grid.width(); ++gx) {
                    if (pan_grid.get_cell(gx, gy).is_powerup) {
                        pan_grid.clear_powerup(static_cast<int32_t>(gx), static_cast<int32_t>(gy));
                    }
                }
            }

            renderer.camera().set_zoom(1.0f, full_pan.view().w / 2, full_pan.view().h / 2, level.width, level.height);
            renderer.camera().center_on(30 * 32, 30 * 32, level.width, level.height);
            renderer.pin_animation_clock(1000u);

            // Initial frame pre-bakes all 4 terrain chunks and completes level grid item preload
            renderer.begin_frame();
            renderer.render_world(pan_world, pan_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

            const size_t preloaded_models = renderer.renderer_3d()->loaded_item_model_count();
            ASSERT_GT(preloaded_models, 0u);
            ASSERT_EQ(renderer.renderer_3d()->last_terrain_chunks_baked(), 4u);
            ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

            // Multi-tile pan within shadow padding (2.5 tiles Z, 2 tiles X, diagonal below 3.5 tiles):
            // 0 new item models, 0 terrain chunk bakes, AND 0 shadow map thrashing rebuilds!
            for (int f = 1; f <= 4; ++f) {
                if (f == 3) pan_world.match_time_remaining_ms -= 50u;  // 1 sim tick (< 100 ms throttle)
                renderer.camera().center_on(30 * 32 + f * 16, 30 * 32 + f * 20, level.width, level.height);
                renderer.pin_animation_clock(static_cast<uint32_t>(1000 + f * 16));
                renderer.begin_frame();
                renderer.render_world(pan_world, pan_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->loaded_item_model_count(), preloaded_models);
                ASSERT_EQ(renderer.renderer_3d()->last_terrain_chunks_baked(), 0u);
                ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
            }

            // Crossing the 100 ms throttle window cleanly triggers a single shadow refresh
            pan_world.match_time_remaining_ms -= 50u;  // total 100 ms elapsed since initial shadow
            renderer.camera().center_on(30 * 32 + 68, 30 * 32 + 84, level.width, level.height);
            renderer.pin_animation_clock(1110u);
            renderer.begin_frame();
            renderer.render_world(pan_world, pan_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

            // Full horizontal & vertical camera sweep across the entire 60x60 map:
            // ZERO mid-pan GLB loads and ZERO mid-pan terrain chunk FBO bakes!
            for (int ry = 0; ry < 4; ++ry) {
                for (int rx = 0; rx < 4; ++rx) {
                    const int32_t wx = (6 + rx * 16) * 32;
                    const int32_t wy = (6 + ry * 16) * 32;
                    renderer.camera().center_on(wx, wy, level.width, level.height);
                    renderer.pin_animation_clock(static_cast<uint32_t>(1200 + (ry * 4 + rx) * 20));
                    renderer.begin_frame();
                    renderer.render_world(pan_world, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_EQ(renderer.renderer_3d()->loaded_item_model_count(), preloaded_models);
                    ASSERT_EQ(renderer.renderer_3d()->last_terrain_chunks_baked(), 0u);
                }
            }

            // Fresh map never rendered earlier in this test (GAUNTLET.LVL): verify preload + full-map sweep = 0 stalls
            ants::assets::LevelData gauntlet_lvl;
            ASSERT_TRUE(gauntlet_lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/GAUNTLET.LVL"));
            ants::sim::SimulationEngine sim_g;
            sim_g.init(gauntlet_lvl, 11u);
            sim_g.tick();
            auto snap_g = sim_g.get_world_state();
            snap_g.fog_of_war_enabled = false;
            renderer.set_level(gauntlet_lvl);
            renderer.camera().set_zoom(1.0f, full_pan.view().w / 2, full_pan.view().h / 2, gauntlet_lvl.width, gauntlet_lvl.height);
            renderer.camera().center_on(30 * 32, 30 * 32, gauntlet_lvl.width, gauntlet_lvl.height);
            renderer.pin_animation_clock(2000u);
            renderer.begin_frame();
            renderer.render_world(snap_g, sim_g.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            const size_t gauntlet_models = renderer.renderer_3d()->loaded_item_model_count();
            ASSERT_EQ(renderer.renderer_3d()->last_terrain_chunks_baked(), 4u);
            for (int ry = 0; ry < 4; ++ry) {
                for (int rx = 0; rx < 4; ++rx) {
                    renderer.camera().center_on((6 + rx * 16) * 32, (6 + ry * 16) * 32, gauntlet_lvl.width, gauntlet_lvl.height);
                    renderer.pin_animation_clock(static_cast<uint32_t>(2100 + (ry * 4 + rx) * 20));
                    renderer.begin_frame();
                    renderer.render_world(snap_g, sim_g.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_EQ(renderer.renderer_3d()->loaded_item_model_count(), gauntlet_models);
                    ASSERT_EQ(renderer.renderer_3d()->last_terrain_chunks_baked(), 0u);
                }
            }
        }

        // Anthill open bottlecap hatch + ambient mound ants close-up QA captures (53-deg gameplay camera, all 4 hills)
        if (!dump_dir.empty()) {
            const ants::app::ScreenLayout full_hill = ants::app::ScreenLayout::full_bleed_size(960, 540);
            renderer.set_layout(full_hill);
            renderer.set_level(level);  // TREASURE.LVL has all 4 team anthills

            const int32_t steal_cid = archive.find_animation_id("atcr501");
            uint16_t open_frame = 22u;
            if (steal_cid >= 0) {
                const auto mc = ants::sim::movement::clip_by_chd(static_cast<uint16_t>(steal_cid), false);
                if (mc.valid() && mc.count > 1u) {
                    uint32_t acc = 0u;
                    for (uint16_t f = 0u; f < mc.count; ++f) {
                        if (acc >= 2200u) {
                            open_frame = f;
                            break;
                        }
                        acc += mc.duration(f);
                    }
                }
            }

            static constexpr const char* kTeamNames[4] = {"green", "red", "blue", "black"};
            for (uint8_t team = 0u; team < 4u; ++team) {
                const auto* ah = sim.grid().find_anthill(team);
                if (ah == nullptr) continue;

                ants::sim::WorldState hw = snap;
                hw.fog_of_war_enabled = false;
                hw.ants.clear();
                // Trigger Raid clip at t ~= 2.20 s (bottlecap wide open at 146 deg) with Thief off-screen in NW corner
                ants::sim::AntSnapshot raider{};
                raider.id = 9800u + team;
                raider.player_id = static_cast<uint8_t>((team + 1u) & 3u);
                raider.target_team_id = team;
                raider.type = ants::sim::AntType::Thief;
                raider.state = ants::sim::UnitState::Infiltrating;
                raider.facing = 4u;
                raider.tile_x = 1;
                raider.tile_y = 1;
                raider.px = 48;
                raider.py = 48;
                raider.hp = 10u;
                raider.max_hp = 10u;
                raider.loco_clip = (steal_cid >= 0) ? static_cast<uint16_t>(steal_cid) : static_cast<uint16_t>(0x7FFEu);
                raider.loco_frame = open_frame;
                raider.loco_left_ms = 20u;
                hw.ants.push_back(raider);

                const int32_t cx_px = static_cast<int32_t>((ah->x + 2u) * 32u + 8u);
                const int32_t cy_px = static_cast<int32_t>((ah->y + 2u) * 32u);
                renderer.camera().set_zoom(2.65f, full_hill.view().w / 2, full_hill.view().h / 2, level.width, level.height);
                renderer.camera().center_on(cx_px, cy_px, level.width, level.height);
                renderer.pin_animation_clock(static_cast<uint32_t>(2200u + team * 400u));
                renderer.begin_frame();
                renderer.render_world(hw, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.request_screenshot(dump_dir + "/anthill_" + kTeamNames[team] + "_open.png");
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                if (team == 3u) {
                    // Ultra-closeup on Black hill open bottlecap hatch (previously worst 38.1% occlusion)
                    const int32_t cap_cx = static_cast<int32_t>((ah->x + 3u) * 32u + 14u);
                    const int32_t cap_cy = static_cast<int32_t>((ah->y + 2u) * 32u + 10u);
                    renderer.camera().set_zoom(3.40f, full_hill.view().w / 2, full_hill.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(cap_cx, cap_cy, level.width, level.height);
                    renderer.pin_animation_clock(2400u);
                    renderer.begin_frame();
                    renderer.render_world(hw, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                    renderer.request_screenshot(dump_dir + "/anthill_black_hatch_closeup.png");
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }

                if (team == 0u) {
                    // Closed bottlecap check on Green hill
                    ants::sim::WorldState hw_closed = hw;
                    hw_closed.ants.clear();
                    renderer.camera().set_zoom(2.65f, full_hill.view().w / 2, full_hill.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(cx_px, cy_px, level.width, level.height);
                    renderer.pin_animation_clock(1400u);
                    renderer.begin_frame();
                    renderer.render_world(hw_closed, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                    renderer.request_screenshot(dump_dir + "/anthill_green_closed.png");
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                    // Two multi-frame close-ups of ambient ants crawling on mound slopes & entering/exiting crater rim
                    const int32_t cr_cx = static_cast<int32_t>((ah->x + 2u) * 32u - 8u);
                    const int32_t cr_cy = static_cast<int32_t>((ah->y + 2u) * 32u - 4u);
                    renderer.camera().set_zoom(3.15f, full_hill.view().w / 2, full_hill.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(cr_cx, cr_cy, level.width, level.height);
                    for (int fi = 0; fi < 2; ++fi) {
                        renderer.pin_animation_clock(fi == 0 ? 1400u : 2800u);
                        renderer.begin_frame();
                        renderer.render_world(hw, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                        renderer.request_screenshot(dump_dir + "/anthill_green_ants_frame" + std::to_string(fi + 1) + ".png");
                        renderer.end_frame();
                        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    }
                }
            }
        }

        renderer.shutdown();
        SDL_DestroyWindow(win);
        SDL_Quit();
    } TEST_END();

    if (bench_retina) {
        TEST_CASE("Retina HiDPI (1512x982 logical) 3D frame-time benchmark across High/Medium/Low & Day/Storm/Snow") {
            ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO), 0);
            ants::assets::AssetArchive archive;
            ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
            ants::assets::LevelData level;
            ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/ISLANDS.LVL"));
            ants::sim::SimulationEngine sim;
            sim.init(level, 42u);
            for (int t = 0; t < 20; ++t) sim.tick();

            ants::app::Gl2dBackend::configure_gl_attributes();
            SDL_Window* win = SDL_CreateWindow("ants_retina_bench",
                                               SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                               1512, 982,
                                               SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI);
            ASSERT_TRUE(win != nullptr);
            if (win != nullptr) {
                int dw = 0, dh = 0;
                SDL_GL_GetDrawableSize(win, &dw, &dh);
                ants::app::Renderer renderer;
                ASSERT_TRUE(renderer.init(win, archive, ants::app::BackendKind::Gl2d));
                SDL_GL_SetSwapInterval(0);
                renderer.set_canvas_size(1512, 982);
                const ants::app::ScreenLayout full = ants::app::ScreenLayout::full_bleed_size(1512, 982);
                renderer.set_layout(full);
                renderer.set_level(level);
                std::string err3d;
                ASSERT_TRUE(renderer.enable_view_3d(models_dir, &err3d));

                const auto& snap = sim.get_world_state();
                renderer.camera().set_zoom(1.0f, full.view().w / 2, full.view().h / 2, level.width, level.height);
                renderer.camera().center_on(static_cast<int32_t>(level.width / 2u) * 32,
                                            static_cast<int32_t>(level.height / 2u) * 32,
                                            level.width, level.height);

                ants::app::HUD hud;
                hud.set_text_metrics(&renderer);
                hud.set_layout(full);
                hud.set_modern_3d_hud(true);
                hud.set_map_name("ISLANDS.LVL");
                hud.init(0);
                hud.set_sim_query(&sim);
                hud.update(snap, 1);

                std::cout << "\n    [RETINA WINDOW] logical=1512x982 drawable=" << dw << "x" << dh << "\n";
                struct BenchCase {
                    const char* label;
                    ants::app::render3d::GraphicsQuality q;
                    ants::app::render3d::LightingPreset preset;
                };
                static constexpr BenchCase kCases[] = {
                    {"High / Day",   ants::app::render3d::GraphicsQuality::High,   ants::app::render3d::LightingPreset::Day},
                    {"Medium / Day", ants::app::render3d::GraphicsQuality::Medium, ants::app::render3d::LightingPreset::Day},
                    {"Low / Day",    ants::app::render3d::GraphicsQuality::Low,    ants::app::render3d::LightingPreset::Day},
                    {"High / Storm", ants::app::render3d::GraphicsQuality::High,   ants::app::render3d::LightingPreset::Storm},
                    {"High / Snow",  ants::app::render3d::GraphicsQuality::High,   ants::app::render3d::LightingPreset::Snow},
                    {"Med / Snow",   ants::app::render3d::GraphicsQuality::Medium, ants::app::render3d::LightingPreset::Snow},
                };
                for (const BenchCase& bc : kCases) {
                    renderer.set_graphics_quality_3d(bc.q);
                    renderer.set_lighting_preset_3d(bc.preset);
                    for (int w = 0; w < 12; ++w) {
                        renderer.pin_animation_clock(static_cast<uint32_t>(1000 + w * 16));
                        renderer.begin_frame();
                        renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                        hud.render(renderer, archive, snap, renderer.camera());
                        renderer.end_frame();
                    }
                    const auto t0 = std::chrono::steady_clock::now();
                    constexpr int kFrames = 60;
                    for (int f = 0; f < kFrames; ++f) {
                        renderer.pin_animation_clock(static_cast<uint32_t>(2000 + f * 16));
                        renderer.begin_frame();
                        renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                        hud.render(renderer, archive, snap, renderer.camera());
                        renderer.end_frame();
                    }
                    const auto t1 = std::chrono::steady_clock::now();
                    const double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kFrames);
                    const double fps = avg_ms > 0.0 ? (1000.0 / avg_ms) : 0.0;
                    std::cout << "    [RETINA BENCH " << bc.label << "] avg_ms=" << avg_ms
                              << " fps=" << fps << " dc=" << renderer.renderer_3d()->last_stats().draw_calls << "\n";
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }

                // Zoom-level & high-ant-count Showcase LOD0 Retina benchmarks across ISLANDS.LVL & TREASURE.LVL
                auto run_zoom_bench = [&](const char* map_tag, const ants::assets::LevelData& lv,
                                          const ants::sim::WorldState& ws, const ants::sim::Grid& gr,
                                          float zoom, uint32_t expected_lod, const char* label) {
                    renderer.set_graphics_quality_3d(ants::app::render3d::GraphicsQuality::High);
                    renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
                    renderer.camera().set_zoom(zoom, full.view().w / 2, full.view().h / 2, lv.width, lv.height);
                    renderer.camera().center_on(static_cast<int32_t>(lv.width / 2u) * 32,
                                                static_cast<int32_t>(lv.height / 2u) * 32,
                                                lv.width, lv.height);
                    for (int w = 0; w < 10; ++w) {
                        renderer.pin_animation_clock(static_cast<uint32_t>(3000 + w * 16));
                        renderer.begin_frame();
                        renderer.render_world(ws, gr, -1, {}, false, false, -1, -1, -1, 0.0f);
                        hud.render(renderer, archive, ws, renderer.camera());
                        renderer.end_frame();
                    }
                    const auto t0 = std::chrono::steady_clock::now();
                    constexpr int kFrames = 60;
                    for (int f = 0; f < kFrames; ++f) {
                        renderer.pin_animation_clock(static_cast<uint32_t>(4000 + f * 16));
                        renderer.begin_frame();
                        renderer.render_world(ws, gr, -1, {}, false, false, -1, -1, -1, 0.0f);
                        hud.render(renderer, archive, ws, renderer.camera());
                        renderer.end_frame();
                    }
                    const auto t1 = std::chrono::steady_clock::now();
                    const double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kFrames);
                    const double fps = avg_ms > 0.0 ? (1000.0 / avg_ms) : 0.0;
                    const auto& st = renderer.renderer_3d()->last_stats();
                    std::cout << "    [RETINA BENCH " << map_tag << " " << label << "] lod=" << st.active_lod
                              << " ants=" << st.ant_instances
                              << " dc=" << st.draw_calls
                              << " avg_ms=" << avg_ms << " fps=" << fps << "\n";
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_EQ(st.active_lod, expected_lod);
                };

                // ISLANDS.LVL zoom sweep (1.0x LOD0, 0.7071x default LOD0, 0.50x LOD1)
                run_zoom_bench("ISLANDS", level, snap, sim.grid(), 1.0f, 0u, "1.00x");
                run_zoom_bench("ISLANDS", level, snap, sim.grid(), 0.7071f, 0u, "0.71x default");
                run_zoom_bench("ISLANDS", level, snap, sim.grid(), 0.50f, 1u, "0.50x");

                // TREASURE.LVL zoom sweep + high-ant-count (60 visible ants of all 6 classes) at 0.7071x default LOD0
                ants::assets::LevelData tr_lvl;
                ASSERT_TRUE(tr_lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
                ants::sim::SimulationEngine sim_tr;
                sim_tr.init(tr_lvl, 42u);
                for (int t = 0; t < 20; ++t) sim_tr.tick();
                renderer.set_level(tr_lvl);
                hud.set_map_name("TREASURE.LVL");
                hud.set_sim_query(&sim_tr);
                const auto& snap_tr = sim_tr.get_world_state();
                hud.update(snap_tr, 1);

                run_zoom_bench("TREASURE", tr_lvl, snap_tr, sim_tr.grid(), 1.0f, 0u, "1.00x");
                run_zoom_bench("TREASURE", tr_lvl, snap_tr, sim_tr.grid(), 0.7071f, 0u, "0.71x default");
                run_zoom_bench("TREASURE", tr_lvl, snap_tr, sim_tr.grid(), 0.50f, 1u, "0.50x");

                // High-ant-count stress test: 60 visible Showcase-grade LOD0 ants (all 6 classes x 4 teams) at 0.7071x Retina
                ants::sim::WorldState crowd = snap_tr;
                crowd.fog_of_war_enabled = false;
                crowd.ants.clear();
                static constexpr ants::sim::AntType kCrowdTypes[6] = {
                    ants::sim::AntType::Combat, ants::sim::AntType::Bomber, ants::sim::AntType::Fire,
                    ants::sim::AntType::Thief, ants::sim::AntType::Swimmer, ants::sim::AntType::Worker
                };
                const int32_t mid_x = static_cast<int32_t>(tr_lvl.width / 2u);
                const int32_t mid_y = static_cast<int32_t>(tr_lvl.height / 2u);
                for (uint32_t k = 0u; k < 60u; ++k) {
                    ants::sim::AntSnapshot a{};
                    a.id = 5000u + k;
                    a.player_id = static_cast<uint8_t>(k & 3u);
                    a.type = kCrowdTypes[k % 6u];
                    a.state = ants::sim::UnitState::Walking;
                    a.facing = static_cast<uint8_t>(k & 7u);
                    a.tile_x = mid_x - 5 + static_cast<int32_t>(k % 10u);
                    a.tile_y = mid_y - 3 + static_cast<int32_t>(k / 10u);
                    a.px = a.tile_x * 32 + 16;
                    a.py = a.tile_y * 32 + 16;
                    a.hp = 10u;
                    a.max_hp = 10u;
                    a.loco_clip = 0x7FFEu;
                    crowd.ants.push_back(a);
                }
                run_zoom_bench("TREASURE-60ANTS", tr_lvl, crowd, sim_tr.grid(), 0.7071f, 0u, "0.71x default");
                run_zoom_bench("TREASURE-60ANTS", tr_lvl, crowd, sim_tr.grid(), 1.0f, 0u, "1.00x");
                run_zoom_bench("TREASURE-60ANTS", tr_lvl, crowd, sim_tr.grid(), 0.50f, 1u, "0.50x");

                renderer.shutdown();
                SDL_DestroyWindow(win);
            }
            SDL_Quit();
        } TEST_END();
    }

    std::cout << "test_gl3d_smoke: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
