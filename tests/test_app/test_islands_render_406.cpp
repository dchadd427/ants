// Issue #406: ISLANDS.LVL rendering regressions.
//   1. Tall props (grass, flowers, rocks, pins, toys, tall food) draw as overhead occluders so a power-up never
//      punches through them; low ground props keep the power-up depth hole.
//   2. The shared PBR texture arrays grow instead of falling back to the solid-white layer 0 (white foods).
//   3. A swimming Swimmer is clearly visible in the pond (body, oxygen tank and snorkel), not just snorkel + splash.
// The CPU cases run everywhere. The GL case needs assets/models_3d and a real GL driver; under
// SDL_VIDEO_DRIVER=dummy (without --require-gl) it is skipped. `--dump-screenshots <dir>` writes the 1080p review
// frames of the GL case (never committed).

#include "ants_app/gl_api.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/items_3d.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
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
    const char* drv = std::getenv("SDL_VIDEO_DRIVER");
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
    std::cout << "=== test_islands_render_406 ===\n";

    TEST_CASE("Issue #406: tall foliage and props are overhead occluders, low ground props keep the power-up depth hole") {
        using ants::app::render3d::ItemMetric;
        using ants::app::render3d::ItemsRenderer3D;
        const auto metric = [](const char* key, float height, bool plant) {
            ItemMetric m{};
            m.id = key;
            m.key_lower = key;
            m.size = {1.0f, height, 1.0f};
            m.scale = 1.0f;
            m.is_plant = plant;
            return m;
        };
        // Every grass tuft (the tall plants of ISLANDS.LVL's top-left corner), flower, clover and mushroom.
        for (const char* key : {"grass1", "grass4", "grassmed1", "grassmed4", "grassbig2", "flower1a", "flower3c",
                                "dflower1", "clover1", "clovers", "mush2a"}) {
            ASSERT_TRUE(ItemsRenderer3D::is_overhead_prop(metric(key, 0.3f, true)));
        }
        // Tall solid props (bigrock4 stands in front of the top-left power-ups) occlude what stands behind them.
        ASSERT_TRUE(ItemsRenderer3D::is_overhead_prop(metric("bigrock4", 1.55f, false)));
        ASSERT_TRUE(ItemsRenderer3D::is_overhead_prop(metric("bearhed", 2.62f, false)));
        ASSERT_TRUE(ItemsRenderer3D::is_overhead_prop(metric("fdburgr1", 1.85f, false)));
        ASSERT_TRUE(ItemsRenderer3D::is_overhead_prop(metric("leaf1", 1.24f, true)));
        // Low ground props, flat decals and the hardware that power-ups sit on stay in the ground pass.
        for (const char* key : {"smlrock1", "grncray", "arm1", "ivyfront", "stick1", "leaf4", "fdskit2"}) {
            ASSERT_FALSE(ItemsRenderer3D::is_overhead_prop(metric(key, 0.3f, false)));
        }
        // Bolts and screws are excluded by name even when the model stands tall (bolt2 is 0.97 high).
        for (const char* key : {"bolt1", "bolt2", "screw1", "screw2", "bridge1", "puddle1", "spill1"}) {
            ASSERT_FALSE(ItemsRenderer3D::is_overhead_prop(metric(key, 1.0f, false)));
        }
    } TEST_END();

    TEST_CASE("Issue #406: texture arrays grow instead of falling back to solid white layer 0") {
        using ants::app::render3d::TextureLibrary3D;
        ASSERT_EQ(TextureLibrary3D::next_array_capacity(240u, 2048u), 360u);
        ASSERT_EQ(TextureLibrary3D::next_array_capacity(16u, 2048u), 80u);
        ASSERT_EQ(TextureLibrary3D::next_array_capacity(2000u, 2048u), 2048u);
        ASSERT_EQ(TextureLibrary3D::next_array_capacity(2048u, 2048u), 0u);
        // Every capacity step yields at least one more layer, so growth can never stall below the limit.
        uint32_t cap = 16u;
        uint32_t steps = 0u;
        while (cap != 0u && steps < 64u) {
            const uint32_t next = TextureLibrary3D::next_array_capacity(cap, 2048u);
            if (next == 0u) break;
            ASSERT_GT(next, cap);
            cap = next;
            ++steps;
        }
        ASSERT_EQ(cap, 2048u);
    } TEST_END();


    const std::string models_dir = ants::app::render3d::discover_models_3d_dir({}, {});
    if ((!require_gl && is_dummy_driver_env()) || models_dir.empty()) {
        if (require_gl && models_dir.empty()) {
            std::cerr << "FAIL: --require-gl set but assets/models_3d/ was not found\n";
            return 1;
        }
        std::cout << "  [SKIP] live OpenGL ISLANDS.LVL case skipped (dummy video driver or no assets/models_3d/)\n";
        std::cout << "test_islands_render_406: " << g_test_count << " tests, " << g_assert_count << " assertions, "
                  << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

    // Issue #406: ISLANDS.LVL rendering regressions (power-up vs tall props, white side foods, invisible swimmer).
    // Also the source of the 1080p proof screenshots when run with --dump-screenshots <dir>.
    TEST_CASE("Issue #406: ISLANDS.LVL power-ups sit under tall props, every food is textured, the swimmer is visible") {
        ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));
        ants::assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/ISLANDS.LVL"));
        ants::sim::SimulationEngine sim;
        sim.init(level, 406u);
        for (int t = 0; t < 20; ++t) sim.tick();

        ants::app::Gl2dBackend::configure_gl_attributes();
        constexpr int kW = 1920;
        constexpr int kH = 1080;
        SDL_Window* win = SDL_CreateWindow("ants_islands_406", kW, kH, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
        ASSERT_TRUE(win != nullptr);
        if (win == nullptr) {
            SDL_Quit();
            return;
        }
        ants::app::Renderer renderer;
        ASSERT_TRUE(renderer.init(win, archive, ants::app::BackendKind::Gl2d));
        SDL_GL_SetSwapInterval(0);
        renderer.set_canvas_size(kW, kH);
        const ants::app::ScreenLayout layout = ants::app::ScreenLayout::with_size(kW, kH);
        renderer.set_layout(layout);
        renderer.set_level(level);
        std::string err_3d;
        ASSERT_TRUE(renderer.enable_view_3d(models_dir, &err_3d));
        while (ants::gl::get_error() != ants::gl::kNoError) {}

        // The shared texture arrays must grow past their initial capacity instead of handing out solid-white layer 0.
        {
            using ants::app::render3d::TextureKind3D;
            ants::app::render3d::TextureLibrary3D lib;
            ASSERT_TRUE(lib.init(nullptr));
            const uint32_t cap0 = lib.layer_capacity(TextureKind3D::Base);
            const uint32_t wanted = cap0 + 40u;
            std::vector<uint8_t> rgb(8u * 8u * 3u);
            bool all_textured = true;
            uint32_t first_layer = 0u;
            uint32_t last_layer = 0u;
            for (uint32_t n = 0u; n < wanted; ++n) {
                for (size_t k = 0; k < rgb.size(); ++k) rgb[k] = static_cast<uint8_t>((n * 37u + k * 11u + (k / 24u) * n) & 255u);
                const std::string png = ants::app::encode_png_rgb(rgb.data(), 8, 8);
                const uint32_t layer = lib.create_png_layer(reinterpret_cast<const uint8_t*>(png.data()), png.size(), TextureKind3D::Base);
                if (layer == 0u) all_textured = false;
                if (n == 0u) first_layer = layer;
                last_layer = layer;
            }
            ASSERT_TRUE(all_textured);
            ASSERT_EQ(first_layer, 1u);
            ASSERT_EQ(last_layer, wanted);
            ASSERT_GE(lib.grow_count(), 1u);
            ASSERT_GT(lib.layer_capacity(TextureKind3D::Base), cap0);
            ASSERT_EQ(lib.layers_used(TextureKind3D::Base), wanted);
            ASSERT_EQ(lib.overflow_count(), 0u);
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            lib.shutdown();
        }
        const auto world = sim.get_world_state();

        // A play session visits several maps with one texture library. Each map adds its own props, so the arrays
        // used to run out of layers (fixed 240) and every later texture turned into solid white layer 0.
        for (const char* other : {"TREASURE", "TINY", "SMALL", "MEDIUM", "GAUNTLET"}) {
            ants::assets::LevelData other_level;
            ASSERT_TRUE(other_level.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/" + other + ".LVL"));
            ants::sim::SimulationEngine other_sim;
            other_sim.init(other_level, 7u);
            for (int t = 0; t < 5; ++t) other_sim.tick();
            renderer.set_level(other_level);
            const auto other_world = other_sim.get_world_state();
            for (int f = 0; f < 3; ++f) {
                renderer.begin_frame();
                renderer.render_world(other_world, other_sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.end_frame();
            }
        }
        renderer.set_level(level);
        const auto shoot = [&](const char* name, float tile_x, float tile_y, float zoom,
                               const ants::sim::WorldState& ws, int frames, uint32_t clock_ms) {
            renderer.camera().set_zoom(zoom, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
            renderer.camera().center_on(static_cast<int32_t>(tile_x * 32.0f), static_cast<int32_t>(tile_y * 32.0f),
                                        level.width, level.height);
            for (int f = 0; f < frames; ++f) {
                renderer.pin_animation_clock(clock_ms + static_cast<uint32_t>(f) * 33u);
                renderer.begin_frame();
                renderer.render_world(ws, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                if (f == frames - 1 && !dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/" + name + ".png");
                }
                renderer.end_frame();
            }
        };

        // Top-left corner: power-ups next to tall rocks and grass.
        shoot("islands406_topleft", 4.5f, 3.0f, 2.0f, world, 6, 1000u);
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        {
            const auto& groups = renderer.renderer_3d()->items().draw_groups();
            size_t canopy_groups = 0u;
            size_t powerup_groups = 0u;
            for (const auto& g : groups) {
                if (g.is_canopy) ++canopy_groups;
                if (g.is_powerup) {
                    ++powerup_groups;
                    ASSERT_FALSE(g.is_canopy);
                }
            }
            ASSERT_GT(canopy_groups, 0u);
            ASSERT_GT(powerup_groups, 0u);
        }

        // Left and right islands: all the map's foods, then every other corner so every prop and stage preloads.
        shoot("islands406_left_food", 3.0f, 30.0f, 1.6f, world, 6, 2000u);
        shoot("islands406_right_food", 56.0f, 30.0f, 1.6f, world, 6, 3000u);
        shoot("islands406_full_map", 30.0f, 30.0f, 0.5f, world, 4, 4000u);
        const auto& texlib = renderer.renderer_3d()->texture_library();
        std::cout << "\n    [406 TEXTURES] base used=" << texlib.layers_used(ants::app::render3d::TextureKind3D::Base)
                  << "/" << texlib.layer_capacity(ants::app::render3d::TextureKind3D::Base)
                  << " normal used=" << texlib.layers_used(ants::app::render3d::TextureKind3D::Normal)
                  << "/" << texlib.layer_capacity(ants::app::render3d::TextureKind3D::Normal)
                  << " grows=" << texlib.grow_count() << " overflow=" << texlib.overflow_count() << "\n    ";
        // Before the fix the arrays stopped at a fixed capacity and every later texture became solid white.
        ASSERT_EQ(texlib.overflow_count(), 0u);
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        // Swimmer in the central pond, clearly inside the water.
        int32_t pond_x = -1;
        int32_t pond_y = -1;
        for (int32_t y = 24; y < 36 && pond_x < 0; ++y) {
            for (int32_t x = 26; x < 34; ++x) {
                const auto& c = sim.grid().get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                if (c.terrain_type == ants::sim::TERRAIN_WATER && !c.has_any_bridge()) {
                    pond_x = x;
                    pond_y = y;
                    break;
                }
            }
        }
        ASSERT_GE(pond_x, 0);
        ants::sim::WorldState swim_world = world;
        {
            ants::sim::AntSnapshot sw{};
            sw.id = 4060u;
            sw.player_id = 0u;
            sw.type = ants::sim::AntType::Swimmer;
            sw.raw_type = ants::sim::AntType::Swimmer;
            sw.state = ants::sim::UnitState::Walking;
            sw.is_swimming = true;
            sw.facing = 2u;
            sw.tile_x = pond_x;
            sw.tile_y = pond_y;
            sw.px = pond_x * 32 + 16;
            sw.py = pond_y * 32 + 16;
            sw.loco_clip = 997u;  // assw301: the "swim" clip
            swim_world.ants.push_back(sw);
        }
        shoot("islands406_swimmer", static_cast<float>(pond_x) + 0.5f, static_cast<float>(pond_y) + 0.2f, 2.0f,
              swim_world, 8, 5000u);
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        // The swimmer is drawn at the same spot twice: once without it (pure pond) and once with it. Its prone green
        // body, oxygen tank and snorkel must change a solid patch of pixels, not just the snorkel tip and splash.
        const auto grab = [&](const ants::sim::WorldState& ws, float tile_x, float tile_y, float zoom,
                              std::vector<uint8_t>& rgba, int32_t& out_w, int32_t& out_h) {
            renderer.camera().set_zoom(zoom, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
            renderer.camera().center_on(static_cast<int32_t>(tile_x * 32.0f), static_cast<int32_t>(tile_y * 32.0f),
                                        level.width, level.height);
            for (int f = 0; f < 6; ++f) {
                renderer.pin_animation_clock(7000u + static_cast<uint32_t>(f) * 33u);
                renderer.begin_frame();
                renderer.render_world(ws, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                if (f == 5) {
                    renderer.get_output_size(out_w, out_h);
                    rgba.assign(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u, 0u);
                    renderer.backend()->read_pixels_rgba(nullptr, rgba.data(), out_w * 4);
                }
                renderer.end_frame();
            }
        };
        std::vector<uint8_t> pond_px;
        std::vector<uint8_t> swim_px;
        int32_t gw = 0;
        int32_t gh = 0;
        grab(world, static_cast<float>(pond_x) + 0.5f, static_cast<float>(pond_y) + 0.2f, 2.0f, pond_px, gw, gh);
        grab(swim_world, static_cast<float>(pond_x) + 0.5f, static_cast<float>(pond_y) + 0.2f, 2.0f, swim_px, gw, gh);
        ASSERT_EQ(pond_px.size(), swim_px.size());
        size_t changed = 0u;
        size_t strongly_changed = 0u;
        for (int32_t y = gh / 2 - 90; y < gh / 2 + 90; ++y) {
            for (int32_t x = gw * 45 / 100 - 110; x < gw * 45 / 100 + 110; ++x) {
                const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(gw) + static_cast<size_t>(x)) * 4u;
                const int d = std::abs(static_cast<int>(pond_px[i]) - static_cast<int>(swim_px[i])) +
                              std::abs(static_cast<int>(pond_px[i + 1]) - static_cast<int>(swim_px[i + 1])) +
                              std::abs(static_cast<int>(pond_px[i + 2]) - static_cast<int>(swim_px[i + 2]));
                if (d > 24) ++changed;
                if (d > 90) ++strongly_changed;
            }
        }
        std::cout << "    [406 SWIMMER] changed=" << changed << " strong=" << strongly_changed << "\n    ";
        ASSERT_GT(changed, 5500u);
        ASSERT_GT(strongly_changed, 2400u);
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

        renderer.shutdown();
        SDL_DestroyWindow(win);
        SDL_Quit();
    } TEST_END();


    std::cout << "test_islands_render_406: " << g_test_count << " tests, " << g_assert_count << " assertions, "
              << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
