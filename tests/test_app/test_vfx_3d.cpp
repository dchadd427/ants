// 3D VFX, Tall-Object Ant Occlusion (Silhouette / Fade / Off), and 540/Extended-Map 3D Sweep tests.
//
// Part 1 (pure-CPU, always runs including under SDL_VIDEODRIVER=dummy):
//   - --occlusion-3d CLI & ANTS_OCCLUSION_3D env var parsing
//   - getpow 50% class morph timing & FD_* 0.78 s one-shot clamp
//   - 53-degree oblique AABB occlusion math
//   - Full GAP-2 VFX emission + priority glow selection
//   - Strict Fog-of-War gating (hidden bomb/fire/explosion/ant emits 0 VFX, 0 light, 0 occlusion)
// Part 2 (real hidden OpenGL 3.3 Core, runs with --require-gl or on live display):
//   - Live 3D VFX showcase (fire walls, bomb sparks, volumetric bombex, battle, dsplash, power-up rings,
//     getpow cocoon, xmarks, swimming wakes, shoreline pond banks)
//   - Side-by-side tall-object occlusion comparison (Silhouette vs Fade vs Off) + screenshot capture
//   - Read-only 3D sweep across original + community maps + synthetic 512x512 & 1024x256 (2,000 ants)

#include "ants_app/application.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/effect_specs.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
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

std::string find_community_maps_dir() {
    const std::string orig = ORIGINAL_ASSETS_DIR;
    const size_t pos = orig.rfind("Original-Ants");
    if (pos != std::string::npos) {
        return orig.substr(0, pos) + "Community-Maps";
    }
    return "Community-Maps";
}

void set_env_var(const char* key, const char* val) {
#if defined(_WIN32)
    _putenv_s(key, val != nullptr ? val : "");
#else
    if (val != nullptr) setenv(key, val, 1);
    else unsetenv(key);
#endif
}

ants::sim::AntSnapshot make_ant(uint32_t id, uint8_t team, ants::sim::AntType type,
                                int32_t tx, int32_t ty,
                                ants::sim::UnitState st = ants::sim::UnitState::Idle,
                                uint8_t facing = 4u) {
    ants::sim::AntSnapshot a{};
    a.id = id;
    a.player_id = team;
    a.type = type;
    a.state = st;
    a.tile_x = tx;
    a.tile_y = ty;
    a.px = tx * 32 + 16;
    a.py = ty * 32 + 16;
    a.facing = facing;
    a.hp = 100;
    a.max_hp = 100;
    return a;
}

size_t count_diff_pixels(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b,
                         int32_t w, int32_t h, int32_t threshold = 10) {
    size_t diff = 0u;
    const int32_t x_end = (w * 7) / 10;
    for (int32_t y = h / 10; y < (h * 9) / 10; ++y) {
        for (int32_t x = w / 16; x < x_end; ++x) {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
            const int dr = std::abs(static_cast<int>(a[idx + 0]) - static_cast<int>(b[idx + 0]));
            const int dg = std::abs(static_cast<int>(a[idx + 1]) - static_cast<int>(b[idx + 1]));
            const int db = std::abs(static_cast<int>(a[idx + 2]) - static_cast<int>(b[idx + 2]));
            if (dr + dg + db > threshold) ++diff;
        }
    }
    return diff;
}

bool find_item_anchor(const ants::assets::LevelData& level,
                      const std::vector<std::string>& targets,
                      int32_t& out_col, int32_t& out_row, std::string& out_name) {
    for (size_t r = 0; r < level.height; ++r) {
        for (size_t c = 0; c < level.width; ++c) {
            const uint16_t tid = level.layer2_interactive[r * level.width + c].tile_index;
            if (tid == 0x7FFEu || tid >= level.tile_dictionary.size()) continue;
            std::string nm = level.tile_dictionary[tid];
            for (char& ch : nm) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            for (const std::string& t : targets) {
                if (nm == t) {
                    out_col = static_cast<int32_t>(c);
                    out_row = static_cast<int32_t>(r);
                    out_name = nm;
                    return true;
                }
            }
        }
    }
    return false;
}

bool find_water_shoreline(const ants::sim::Grid& grid, int32_t& land_x, int32_t& land_y,
                          int32_t& water_x, int32_t& water_y) {
    const int32_t w = static_cast<int32_t>(grid.width());
    const int32_t h = static_cast<int32_t>(grid.height());
    int best_score = 0;
    for (int32_t y = 6; y < h - 6; ++y) {
        for (int32_t x = 6; x < w - 6; ++x) {
            const auto& c = grid.get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
            if (c.terrain_type != ants::sim::TERRAIN_WALKABLE) continue;
            // Count clean walkable land tiles to the north-west and water tiles directly south-east
            int land_cnt = 0;
            int water_cnt = 0;
            int wx = -1, wy = -1;
            for (int32_t dy = -2; dy <= 0; ++dy) {
                for (int32_t dx = -2; dx <= 2; ++dx) {
                    const auto& nc = grid.get_cell(static_cast<uint32_t>(x + dx), static_cast<uint32_t>(y + dy));
                    if (nc.terrain_type == ants::sim::TERRAIN_WALKABLE &&
                        !nc.is_obstacle_overlay && nc.base_owner_team == 255u) {
                        ++land_cnt;
                    }
                }
            }
            for (int32_t dy = 1; dy <= 4; ++dy) {
                for (int32_t dx = -1; dx <= 3; ++dx) {
                    const auto& nc = grid.get_cell(static_cast<uint32_t>(x + dx), static_cast<uint32_t>(y + dy));
                    if (nc.terrain_type == ants::sim::TERRAIN_WATER) {
                        ++water_cnt;
                        if (wx < 0 && dy >= 2) { wx = x + dx; wy = y + dy; }
                    }
                }
            }
            if (land_cnt >= 10 && water_cnt >= 8 && wx >= 0) {
                const int score = land_cnt * 2 + water_cnt;
                if (score > best_score) {
                    best_score = score;
                    land_x = x;
                    land_y = y;
                    water_x = wx;
                    water_y = wy;
                }
            }
        }
    }
    return best_score > 0;
}

void build_synthetic_extended_world(uint32_t width, uint32_t height, uint32_t ant_count,
                                    ants::sim::SimulationEngine& sim,
                                    ants::sim::Grid& grid_out,
                                    ants::sim::WorldState& world_out,
                                    ants::assets::LevelData& level_out) {
    sim.init_test_world(width, height, 42u, 720000u, 1u);
    level_out = ants::assets::LevelData{};
    level_out.width.val = width;
    level_out.height.val = height;
    ants::assets::MapCell empty_cell{};
    empty_cell.tile_index = ants::sim::TILE_EMPTY;
    level_out.layer1_terrain.assign(static_cast<size_t>(width) * height, ants::assets::MapCell{});
    level_out.layer2_interactive.assign(static_cast<size_t>(width) * height, empty_cell);

    grid_out = sim.grid();
    // Carve several recessed water ponds including one inside the initial viewport
    for (uint32_t py = 12; py < 22; ++py) {
        for (uint32_t px = 14; px < 26; ++px) {
            auto& cell = grid_out.get_cell_mut(px, py);
            cell.terrain_type = ants::sim::TERRAIN_WATER;
            cell.surface_type = ants::sim::SurfaceType::Water;
        }
    }

    world_out = sim.get_world_state();
    // Stamp fire walls, bombs, and power-ups near viewport center
    for (uint32_t i = 0; i < 12; ++i) {
        const uint32_t fx = 8 + i;
        const uint32_t fy = 9;
        grid_out.get_cell_mut(fx, fy).interactive_id = ants::sim::TILE_FIREWALL;
        world_out.cells[static_cast<size_t>(fy) * width + fx].interactive_id = ants::sim::TILE_FIREWALL;
    }
    for (uint32_t i = 0; i < 12; ++i) {
        const uint32_t bx = 8 + i;
        const uint32_t by = 11;
        const uint16_t bid = static_cast<uint16_t>(ants::sim::BOMB_BLACK + (i & 3u));
        grid_out.get_cell_mut(bx, by).interactive_id = bid;
        grid_out.get_cell_mut(bx, by).interactive_owner = static_cast<uint8_t>(i & 3u);
        auto& wc = world_out.cells[static_cast<size_t>(by) * width + bx];
        wc.interactive_id = bid;
        wc.interactive_owner = static_cast<uint8_t>(i & 3u);
    }
    for (uint32_t i = 0; i < 5; ++i) {
        const uint32_t px = 9 + i * 2;
        const uint32_t py = 7;
        auto& wc = world_out.cells[static_cast<size_t>(py) * width + px];
        wc.is_powerup = true;
        wc.powerup_type = static_cast<uint8_t>(i + 1u);
    }

    // Populate exact ant_count (2,000) ants: dense active battle cluster inside viewport + spread across whole map
    world_out.ants.clear();
    world_out.ants.reserve(ant_count);
    for (uint32_t i = 0; i < ant_count; ++i) {
        uint32_t ax = 0;
        uint32_t ay = 0;
        if (i < 120u) {
            ax = 6u + (i % 20u);
            ay = 5u + (i / 20u) * 2u;
        } else {
            ax = ((i * 37u + 13u) % (width - 4u)) + 2u;
            ay = ((i * 53u + 7u) % (height - 4u)) + 2u;
        }
        const auto type = static_cast<ants::sim::AntType>(i % 6u);
        const bool in_water = (grid_out.get_cell(ax, ay).terrain_type == ants::sim::TERRAIN_WATER);
        auto ant = make_ant(i + 1u, static_cast<uint8_t>(i & 3u), type,
                            static_cast<int32_t>(ax), static_cast<int32_t>(ay),
                            in_water ? ants::sim::UnitState::Swimming : ants::sim::UnitState::Walking,
                            static_cast<uint8_t>(i & 7u));
        ant.is_swimming = in_water;
        world_out.ants.push_back(ant);
    }
}

void run_cpu_tests() {
    using namespace ants::app::render3d;

    TEST_CASE("OcclusionMode3D parsing, env resolution, and --occlusion-3d CLI flag") {
        OcclusionMode3D m = OcclusionMode3D::Off;
        ASSERT_TRUE(parse_occlusion_mode_3d("silhouette", m));
        ASSERT_EQ(m, OcclusionMode3D::Silhouette);
        ASSERT_TRUE(parse_occlusion_mode_3d("FADE", m));
        ASSERT_EQ(m, OcclusionMode3D::Fade);
        ASSERT_TRUE(parse_occlusion_mode_3d("Off", m));
        ASSERT_EQ(m, OcclusionMode3D::Off);
        ASSERT_FALSE(parse_occlusion_mode_3d("xray", m));
        ASSERT_FALSE(parse_occlusion_mode_3d("", m));

        set_env_var("ANTS_OCCLUSION_3D", "fade");
        ASSERT_EQ(resolve_occlusion_mode_3d_env(), OcclusionMode3D::Fade);
        set_env_var("ANTS_OCCLUSION_3D", "invalid");
        ASSERT_EQ(resolve_occlusion_mode_3d_env(OcclusionMode3D::Silhouette), OcclusionMode3D::Silhouette);
        set_env_var("ANTS_OCCLUSION_3D", nullptr);
        ASSERT_EQ(resolve_occlusion_mode_3d_env(), OcclusionMode3D::Silhouette);

        char arg0[] = "ants";
        char arg1[] = "--view";
        char arg2[] = "3d";
        char arg3[] = "--occlusion-3d";
        char arg4[] = "fade";
        char* argv_ok[] = {arg0, arg1, arg2, arg3, arg4};
        const auto cfg = ants::app::Application::parse_arguments(5, argv_ok);
        ASSERT_TRUE(cfg.startup_error.empty());
        ASSERT_EQ(cfg.occlusion_mode_3d, OcclusionMode3D::Fade);
        ASSERT_TRUE(cfg.occlusion_mode_3d_given);

        char arg_bad[] = "bogus";
        char* argv_bad[] = {arg0, arg3, arg_bad};
        const auto cfg_bad = ants::app::Application::parse_arguments(3, argv_bad);
        ASSERT_FALSE(cfg_bad.startup_error.empty());
    } TEST_END();

    TEST_CASE("getpow 50% class morph swap, FD_* 0.78 s clamp, and effect classification") {
        using ants::sim::AntType;
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 0u), AntType::Worker);
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 384u), AntType::Worker);
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 385u), AntType::Bomber);
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 770u), AntType::Bomber);

        ASSERT_NEAR(clamp_flower_dropper_time_sec(0u), 0.0f, 1e-5f);
        ASSERT_NEAR(clamp_flower_dropper_time_sec(390u), 0.39f, 1e-5f);
        ASSERT_NEAR(clamp_flower_dropper_time_sec(780u), 0.78f, 1e-5f);
        ASSERT_NEAR(clamp_flower_dropper_time_sec(2500u), 0.78f, 1e-5f);

        ASSERT_TRUE(vfx_3d_handles_effect("bombex"));
        ASSERT_TRUE(vfx_3d_handles_effect("BSPUTTER"));
        ASSERT_TRUE(vfx_3d_handles_effect("battle"));
        ASSERT_TRUE(vfx_3d_handles_effect("sputter"));
        ASSERT_TRUE(vfx_3d_handles_effect("dsplash"));
        ASSERT_TRUE(vfx_3d_handles_effect("bump"));
        ASSERT_FALSE(vfx_3d_handles_effect("hillears"));
        ASSERT_FALSE(vfx_3d_handles_effect("flower1"));
    } TEST_END();

    TEST_CASE("53-degree oblique AABB occlusion ray geometry") {
        const TallOccluder3D can{10.0f, 0.0f, 10.0f, 12.0f, 2.2f, 12.0f};
        // Directly north of the can (behind it from 53-deg camera) -> occluded
        ASSERT_TRUE(is_point_occluded_by_aabb(11.0f, 0.36f, 9.2f, can));
        // Directly south of the can (in front of it) -> NOT occluded
        ASSERT_FALSE(is_point_occluded_by_aabb(11.0f, 0.36f, 12.2f, can));
        // Far north beyond the top of the can's screen projection -> NOT occluded
        ASSERT_FALSE(is_point_occluded_by_aabb(11.0f, 0.36f, 6.0f, can));
        // East of the can -> NOT occluded
        ASSERT_FALSE(is_point_occluded_by_aabb(13.5f, 0.36f, 9.2f, can));
    } TEST_END();

    TEST_CASE("collect_vfx_frame emits full GAP-2 VFX suite and strict Fog-of-War gating") {
        ants::app::SceneList scene{};
        scene.map_width = 32u;
        scene.map_height = 32u;

        // Visible cluster around (10, 10)
        scene.structures.push_back(ants::app::SceneStructure{ants::app::SceneStructureKind::FireWall, -1, 134u, 10, 10, 0u, false});
        scene.structures.push_back(ants::app::SceneStructure{ants::app::SceneStructureKind::Bomb, -1, 101u, 11, 10, 1u, false});
        scene.structures.push_back(ants::app::SceneStructure{ants::app::SceneStructureKind::PowerUp, -1, 64u, 12, 10, 1u, false});

        auto add_eff = [&](const char* nm, int32_t tx, int32_t ty, uint32_t el, uint32_t dur) {
            ants::app::SceneEffect e{};
            e.anim_name = nm;
            e.px = tx * 32;
            e.py = ty * 32;
            e.elapsed_ms = el;
            e.duration_ms = dur;
            scene.effects.push_back(e);
        };
        add_eff("bombex", 10, 11, 180u, ants::sim::effect_spec::kBombexMs);
        add_eff("bsputter", 11, 11, 240u, ants::sim::effect_spec::kBsputterMs);
        add_eff("battle", 12, 11, 300u, 1000u);
        add_eff("sputter", 13, 11, 140u, ants::sim::effect_spec::kSputterMs);
        add_eff("dsplash", 14, 11, 120u, ants::sim::effect_spec::kDsplashMs);
        add_eff("bump", 15, 11, 110u, 320u);

        ants::app::SceneBurnOverlay bo{};
        bo.ant_id = 77u;
        bo.player_id = 1u;
        bo.px = 10 * 32 + 16;
        bo.py = 12 * 32 + 16;
        bo.elapsed_ms = 250u;
        scene.burn_overlays.push_back(bo);

        ants::app::SceneAnt gp{};
        gp.id = 88u;
        gp.player_id = 0u;
        gp.type = ants::sim::AntType::Bomber;
        gp.state = ants::sim::UnitState::PoweringUp;
        gp.loco_clip = 55u;
        gp.clip_elapsed_ms = 385u;
        gp.draw_x = 11 * 32 + 16;
        gp.draw_y = 12 * 32 + 16;
        scene.ants.push_back(gp);

        ants::app::SceneAnt dead{};
        dead.id = 89u;
        dead.player_id = 2u;
        dead.state = ants::sim::UnitState::Dead;
        dead.loco_clip = 103u;
        dead.clip_elapsed_ms = 120u;
        dead.draw_x = 12 * 32 + 16;
        dead.draw_y = 12 * 32 + 16;
        scene.ants.push_back(dead);

        ants::app::SceneTransientSprite xm{};
        xm.anim_name = "xmarks";
        xm.px = 13 * 32 + 16;
        xm.py = 12 * 32 + 16;
        xm.elapsed_ms = 120u;
        scene.transient_sprites.push_back(xm);

        ants::app::SceneFlowerDropper fd{};
        fd.drop_col = 14;
        fd.drop_row = 12;
        fd.elapsed_ms = 620u;
        scene.flower_droppers.push_back(fd);

        VfxFrameData vfx{};
        collect_vfx_frame(scene, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 1.5f, nullptr, nullptr, vfx);

        ASSERT_EQ(vfx.counts.fire_walls, 1u);
        ASSERT_EQ(vfx.counts.bomb_sparks, 1u);
        ASSERT_EQ(vfx.counts.explosions, 1u);
        ASSERT_EQ(vfx.counts.dud_sputters, 1u);
        ASSERT_EQ(vfx.counts.battles, 1u);
        ASSERT_EQ(vfx.counts.sputters, 1u);
        ASSERT_EQ(vfx.counts.dsplashes, 1u);
        ASSERT_EQ(vfx.counts.bumps, 1u);
        ASSERT_EQ(vfx.counts.burns, 1u);
        ASSERT_EQ(vfx.counts.getpows, 1u);
        ASSERT_EQ(vfx.counts.deaths, 1u);
        ASSERT_EQ(vfx.counts.xmarks, 1u);
        ASSERT_EQ(vfx.counts.powerup_rings, 1u);
        ASSERT_GT(vfx.alpha_billboards.size(), 30u);
        ASSERT_GT(vfx.additive_billboards.size(), 20u);
        ASSERT_GT(vfx.alpha_discs.size(), 3u);
        ASSERT_GT(vfx.additive_discs.size(), 3u);
        ASSERT_EQ(vfx.ripples.size(), 1u);

        // Priority glow ordering: bombex (100) must come first
        std::vector<TerrainGlow> top_glows;
        select_top_terrain_glows(vfx.glows, 10.5f, 11.5f, 8u, top_glows);
        ASSERT_GT(top_glows.size(), 0u);
        ASSERT_LE(top_glows.size(), 8u);
        ASSERT_NEAR(top_glows[0].x, 10.5f, 0.05f);
        ASSERT_NEAR(top_glows[0].z, 11.5f, 0.05f);

        // Strict Fog-of-War test: hide ALL tiles in world_fog_guard -> 0 world VFX, 0 glows, 0 ripples!
        ants::sim::WorldState shrouded{};
        shrouded.width = 32u;
        shrouded.height = 32u;
        shrouded.fog_of_war_enabled = true;
        shrouded.fog_revealed.assign(32u * 32u, 0u);

        scene.transient_sprites.clear();  // xmarks is client click feedback; test world VFX strictly
        collect_vfx_frame(scene, &shrouded, 0.0f, 32.0f, 0.0f, 32.0f, 1.5f, nullptr, nullptr, vfx);
        ASSERT_EQ(vfx.fire_emitters.size(), 0u);
        ASSERT_EQ(vfx.spark_emitters.size(), 0u);
        ASSERT_EQ(vfx.alpha_billboards.size(), 0u);
        ASSERT_EQ(vfx.additive_billboards.size(), 0u);
        ASSERT_EQ(vfx.alpha_discs.size(), 0u);
        ASSERT_EQ(vfx.additive_discs.size(), 0u);
        ASSERT_EQ(vfx.glows.size(), 0u);
        ASSERT_EQ(vfx.ripples.size(), 0u);
    } TEST_END();
}

void run_gl_tests(const std::string& models_dir, const std::string& dump_dir) {
    using namespace ants::app::render3d;

    ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO), 0);

    ants::assets::AssetArchive archive;
    ASSERT_TRUE(archive.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/ants.chd"));

    ants::app::Gl2dBackend::configure_gl_attributes();
    SDL_Window* win = SDL_CreateWindow("ants_vfx_3d_test",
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
    SDL_GL_SetSwapInterval(0);
    renderer.set_canvas_size(960, 540);
    const ants::app::ScreenLayout layout = ants::app::ScreenLayout::with_size(960, 540);
    renderer.set_layout(layout);

    std::string err_3d;
    ASSERT_TRUE(renderer.enable_view_3d(models_dir, &err_3d));
    ASSERT_TRUE(renderer.is_view_3d_active());

    ants::app::HUD hud;
    hud.set_text_metrics(&renderer);
    hud.set_layout(layout);
    hud.init(0);

    while (ants::gl::get_error() != ants::gl::kNoError) {}

    // ------------------------------------------------------------------------
    // GL Test 1: Live 3D VFX Showcase (fire walls + bombex + fuse sparks + battle + dsplash + power-ups + wakes + shoreline)
    // ------------------------------------------------------------------------
    TEST_CASE("Live 3D VFX showcase renders fire walls, explosion, wakes, shoreline, <= 4 fire/spark draws") {
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/ISLANDS.LVL"));
        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        for (int t = 0; t < 10; ++t) sim.tick();

        renderer.set_level(level);
        renderer.set_occlusion_mode_3d(OcclusionMode3D::Silhouette);

        int32_t lx = 20, ly = 20, wx = 22, wy = 22;
        ASSERT_TRUE(find_water_shoreline(sim.grid(), lx, ly, wx, wy));

        ants::sim::WorldState snap = sim.get_world_state();
        ants::sim::Grid grid = sim.grid();
        const uint32_t gw = grid.width();

        // Place 5-tile blazing fire wall arc cleanly across the upper-left open sand
        for (int32_t i = -3; i <= 1; ++i) {
            const uint32_t fx = static_cast<uint32_t>(lx + i);
            const uint32_t fy = static_cast<uint32_t>(ly - 2);
            grid.get_cell_mut(fx, fy).interactive_id = ants::sim::TILE_FIREWALL;
            snap.cells[static_cast<size_t>(fy) * gw + fx].interactive_id = ants::sim::TILE_FIREWALL;
        }
        // Place 2 live sizzling team bombs in front of the fire wall
        for (int i = 0; i < 2; ++i) {
            const uint32_t bx = static_cast<uint32_t>(lx - 3 + i * 2);
            const uint32_t by = static_cast<uint32_t>(ly);
            const uint16_t bid = static_cast<uint16_t>(ants::sim::BOMB_BLACK + i);
            grid.get_cell_mut(bx, by).interactive_id = bid;
            grid.get_cell_mut(bx, by).interactive_owner = static_cast<uint8_t>(i);
            auto& wc = snap.cells[static_cast<size_t>(by) * gw + bx];
            wc.interactive_id = bid;
            wc.interactive_owner = static_cast<uint8_t>(i);
        }
        // Place 2 hovering power-ups with colorful ground glow rings
        for (uint8_t pt = 1u; pt <= 2u; ++pt) {
            const int32_t px = lx - 4 + static_cast<int32_t>(pt) * 2;
            const int32_t py = ly - 1;
            auto& wc = snap.cells[static_cast<size_t>(py) * gw + static_cast<size_t>(px)];
            wc.is_powerup = true;
            wc.powerup_type = pt;
        }

        // Dramatic active VFX spaced cleanly: volumetric bomb explosion + battle dust + water splash
        auto push_fx = [&](const char* nm, int32_t tx, int32_t ty, uint32_t el, uint32_t dur, bool loop) {
            ants::sim::VisualEffect ef{};
            ef.anim_name = nm;
            ef.px = tx * 32;
            ef.py = ty * 32;
            ef.elapsed_ms = el;
            ef.duration_ms = dur;
            ef.looping = loop;
            ef.fog_gated = true;
            snap.effects.push_back(ef);
        };
        push_fx("bombex", lx + 3, ly - 1, 165u, ants::sim::effect_spec::kBombexMs, false);
        push_fx("battle", lx + 1, ly, 320u, 1000u, true);
        push_fx("dsplash", wx, wy, 140u, ants::sim::effect_spec::kDsplashMs, false);

        // Place colorful 3D ants: swimmers in water (wakes!), morphing getpow ant, combat/fire/bomber ants on shore
        snap.ants.push_back(make_ant(9001u, 0u, ants::sim::AntType::Swimmer, wx + 2, wy + 1, ants::sim::UnitState::Swimming, 6u));
        snap.ants.back().is_swimming = true;
        snap.ants.push_back(make_ant(9002u, 2u, ants::sim::AntType::Swimmer, wx - 1, wy + 1, ants::sim::UnitState::Swimming, 2u));
        snap.ants.back().is_swimming = true;

        auto morph_ant = make_ant(9003u, 0u, ants::sim::AntType::Bomber, lx + 4, ly - 3, ants::sim::UnitState::PoweringUp, 4u);
        morph_ant.loco_clip = 55u;
        morph_ant.loco_frame = 5u;
        snap.ants.push_back(morph_ant);

        snap.ants.push_back(make_ant(9004u, 1u, ants::sim::AntType::Fire, lx - 1, ly, ants::sim::UnitState::Walking, 2u));
        snap.ants.push_back(make_ant(9005u, 2u, ants::sim::AntType::Combat, lx, ly, ants::sim::UnitState::Idle, 4u));
        snap.ants.push_back(make_ant(9006u, 0u, ants::sim::AntType::Worker, lx - 2, ly, ants::sim::UnitState::Walking, 3u));

        renderer.spawn_transient_effect("xmarks", (lx + 2) * 32 + 16, (ly) * 32 + 16, false);

        renderer.camera().set_zoom(1.189f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
        renderer.camera().center_on((lx + 1) * 32 + 16, ly * 32 + 16, level.width, level.height);
        renderer.pin_animation_clock(1450u);

        renderer.begin_frame();
        renderer.render_world(snap, grid, -1, {}, false, false, -1, -1, -1, 0.0f);
        hud.render(renderer, archive, snap, renderer.camera());
        if (!dump_dir.empty()) {
            renderer.request_screenshot(dump_dir + "/vfx_3d_live_showcase.png");
        }
        int32_t out_w = 0, out_h = 0;
        renderer.get_output_size(out_w, out_h);
        std::vector<uint8_t> rgba(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u, 0u);
        ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, rgba.data(), out_w * 4));
        renderer.end_frame();

        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        const auto& st = renderer.renderer_3d()->last_stats();
        const auto& vst = renderer.renderer_3d()->last_vfx_stats();
        std::cout << "\n    [VFX SHOWCASE] draw_calls=" << st.draw_calls
                  << " (vfx=" << st.vfx_draw_calls
                  << ", fire_spark=" << st.fire_spark_draw_calls
                  << ", terrain=" << st.terrain_draw_calls
                  << ", units=" << st.unit_draw_calls
                  << ", items=" << st.item_draw_calls << ")"
                  << " fire_walls=" << vst.fire_walls
                  << " sparks=" << vst.bomb_sparks
                  << " bombex=" << vst.explosions
                  << " battles=" << vst.battles
                  << " dsplash=" << vst.dsplashes
                  << " rings=" << vst.powerup_rings
                  << " getpow=" << vst.getpows << "\n    ";

        ASSERT_LE(st.draw_calls, 150u);
        ASSERT_LE(st.fire_spark_draw_calls, 4u);
        ASSERT_GT(st.vfx_draw_calls, 0u);
        ASSERT_GE(vst.fire_walls, 5u);
        ASSERT_GE(vst.bomb_sparks, 2u);
        ASSERT_EQ(vst.explosions, 1u);
        ASSERT_EQ(vst.battles, 1u);
        ASSERT_EQ(vst.dsplashes, 1u);
        ASSERT_GE(vst.powerup_rings, 2u);
        ASSERT_GE(vst.getpows, 1u);

        // Non-blank pixel richness verification
        std::set<uint32_t> cols;
        size_t bright = 0u;
        for (size_t i = 0; i < rgba.size(); i += 16u) {
            if (rgba[i] > 12u || rgba[i + 1] > 12u || rgba[i + 2] > 12u) ++bright;
            cols.insert((static_cast<uint32_t>(rgba[i] >> 3) << 10) |
                        (static_cast<uint32_t>(rgba[i + 1] >> 3) << 5) |
                        static_cast<uint32_t>(rgba[i + 2] >> 3));
        }
        ASSERT_GT(bright, 2000u);
        ASSERT_GT(cols.size(), 96u);
    } TEST_END();

    // ------------------------------------------------------------------------
    // GL Test 2: Tall-Object Occlusion Comparison (Silhouette vs Fade vs Off + Fog fairness)
    // ------------------------------------------------------------------------
    TEST_CASE("Tall-object ant occlusion renders distinct Silhouette & Fade vs Off, 0 leaks in Fog") {
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        for (int t = 0; t < 5; ++t) sim.tick();

        renderer.set_level(level);
        int32_t prop_c = 0, prop_r = 0;
        std::string prop_name;
        // Prefer Critter Cola can (can1 / can2), falling back to GREENHILL
        bool found_prop = find_item_anchor(level, {"can1", "can2"}, prop_c, prop_r, prop_name);
        if (!found_prop) {
            found_prop = find_item_anchor(level, {"greenhill", "redhill", "bluehill"}, prop_c, prop_r, prop_name);
        }
        ASSERT_TRUE(found_prop);

        // Place 2 visible ants directly behind the Critter Cola can body + 1 un-occluded ant beside it for scale
        ants::sim::WorldState snap = sim.get_world_state();
        const int32_t cx_px = (prop_c + 2) * 32 + 16;
        const int32_t cy_px = (prop_r + 2) * 32 + 8;

        auto back_green = make_ant(9501u, 0u, ants::sim::AntType::Combat, prop_c + 2, prop_r + 1, ants::sim::UnitState::Idle, 2u);
        back_green.px = (prop_c + 2) * 32 + 12;
        back_green.py = (prop_r + 1) * 32 + 28;
        snap.ants.push_back(back_green);

        auto back_blue = make_ant(9502u, 2u, ants::sim::AntType::Bomber, prop_c + 3, prop_r + 2, ants::sim::UnitState::Idle, 6u);
        back_blue.px = (prop_c + 3) * 32 - 4;
        back_blue.py = (prop_r + 2) * 32 + 8;
        snap.ants.push_back(back_blue);

        auto front_green = make_ant(9503u, 0u, ants::sim::AntType::Worker, prop_c + 1, prop_r + 3, ants::sim::UnitState::Idle, 1u);
        front_green.px = (prop_c + 1) * 32 + 6;
        front_green.py = (prop_r + 3) * 32 + 16;
        snap.ants.push_back(front_green);

        renderer.camera().set_zoom(2.0f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
        renderer.camera().center_on(cx_px, cy_px, level.width, level.height);
        renderer.pin_animation_clock(900u);

        int32_t out_w = 0, out_h = 0;
        renderer.get_output_size(out_w, out_h);

        auto render_mode = [&](OcclusionMode3D mode, const std::string& shot_name,
                               std::vector<uint8_t>& out_rgba, Render3DStats& out_stats) {
            renderer.set_occlusion_mode_3d(mode);
            renderer.begin_frame();
            renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap, renderer.camera());
            if (!dump_dir.empty() && !shot_name.empty()) {
                renderer.request_screenshot(dump_dir + "/" + shot_name);
            }
            out_rgba.assign(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u, 0u);
            ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_rgba.data(), out_w * 4));
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            out_stats = renderer.renderer_3d()->last_stats();
        };

        std::vector<uint8_t> px_sil, px_fade, px_off;
        Render3DStats st_sil{}, st_fade{}, st_off{};
        render_mode(OcclusionMode3D::Silhouette, "occlusion_option_a_silhouette.png", px_sil, st_sil);
        render_mode(OcclusionMode3D::Fade,       "occlusion_option_b_fade.png",       px_fade, st_fade);
        render_mode(OcclusionMode3D::Off,        "occlusion_baseline_off.png",        px_off, st_off);

        const size_t diff_sil_off = count_diff_pixels(px_sil, px_off, out_w, out_h, 12);
        const size_t diff_fade_off = count_diff_pixels(px_fade, px_off, out_w, out_h, 12);
        std::cout << "\n    [OCCLUSION on " << prop_name << " @(" << prop_c << "," << prop_r << ")] "
                  << "sil_occ_ants=" << st_sil.occluded_ant_instances
                  << " sil_draws=" << st_sil.occlusion_draw_calls
                  << " diff(Sil,Off)=" << diff_sil_off
                  << " diff(Fade,Off)=" << diff_fade_off << "\n    ";

        ASSERT_GT(st_sil.occluded_ant_instances, 0u);
        ASSERT_GT(st_sil.occlusion_draw_calls, 0u);
        ASSERT_EQ(st_off.occlusion_draw_calls, 0u);
        ASSERT_GT(diff_sil_off, 100u);
        ASSERT_GT(diff_fade_off, 100u);

        // Fog-of-War fairness check: enemy ant behind tall prop on shrouded tile MUST emit 0 occlusion!
        ants::sim::WorldState fog_snap = sim.get_world_state();
        fog_snap.ants.clear();
        fog_snap.fog_of_war_enabled = true;
        fog_snap.fog_revealed.assign(static_cast<size_t>(level.width) * level.height, 0u);
        fog_snap.ants.push_back(back_blue);  // enemy team 2 on unrevealed tile

        renderer.set_occlusion_mode_3d(OcclusionMode3D::Silhouette);
        renderer.begin_frame();
        renderer.render_world(fog_snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        renderer.end_frame();
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        ASSERT_EQ(renderer.renderer_3d()->last_stats().occluded_ant_instances, 0u);
        ASSERT_EQ(renderer.renderer_3d()->last_stats().occlusion_draw_calls, 0u);
    } TEST_END();

    // ------------------------------------------------------------------------
    // GL Test 3: Read-only 540 / Community & Extended-Map (512x512, 1024x256, 2,000 ants) 3D Sweep
    // ------------------------------------------------------------------------
    TEST_CASE("3D sweep: original + community maps + 512x512 & 1024x256 (2,000 ants) <= 150 draws, <= 256 MiB") {
        const std::string orig_maps = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        const std::string comm_maps = find_community_maps_dir();

        struct SweepEntry {
            std::string label;
            std::string path;
            bool test_half_zoom;
        };
        const std::vector<SweepEntry> maps = {
            {"TINY",                orig_maps + "/TINY.LVL",                 false},
            {"SMALL",               orig_maps + "/SMALL.LVL",                false},
            {"MEDIUM",              orig_maps + "/MEDIUM.LVL",               false},
            {"GAUNTLET",            orig_maps + "/GAUNTLET.LVL",             false},
            {"ISLANDS",             orig_maps + "/ISLANDS.LVL",              false},
            {"TREASURE",            orig_maps + "/TREASURE.LVL",             true},
            {"FEAST (20x20)",       comm_maps + "/FEAST.lvl",                false},
            {"Monkeys on Islands",  comm_maps + "/Monkeys on Islands.lvl",   false},
            {"Bloom",               comm_maps + "/Bloom.lvl",                false},
            {"AGGRIVATION",         comm_maps + "/AGGRIVATION.lvl",          false},
            {"Bombz Away",          comm_maps + "/Bombz Away.lvl",           true},
        };

        constexpr uint64_t kMaxVramBytes = 256ull * 1024ull * 1024ull;
        renderer.set_occlusion_mode_3d(OcclusionMode3D::Silhouette);
        std::cout << "\n";

        auto measure_view = [&](const std::string& tag,
                                const ants::sim::WorldState& wstate,
                                const ants::sim::Grid& grid,
                                float zoom_val, int frames) {
            renderer.camera().set_zoom(zoom_val, layout.view().w / 2, layout.view().h / 2, grid.width(), grid.height());
            if (!wstate.ants.empty()) {
                renderer.camera().center_on(wstate.ants[0].px, wstate.ants[0].py, grid.width(), grid.height());
            } else {
                renderer.camera().center_on(static_cast<int32_t>(grid.width()) * 16,
                                            static_cast<int32_t>(grid.height()) * 16,
                                            grid.width(), grid.height());
            }

            uint32_t max_dc = 0u;
            uint32_t max_fs = 0u;
            auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < frames; ++f) {
                renderer.pin_animation_clock(static_cast<uint32_t>(f * 50));
                renderer.begin_frame();
                renderer.render_world(wstate, grid, -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.end_frame();
                const auto& st = renderer.renderer_3d()->last_stats();
                max_dc = std::max(max_dc, st.draw_calls);
                max_fs = std::max(max_fs, st.fire_spark_draw_calls);
                if (f == 1) t0 = std::chrono::steady_clock::now();
            }
            const auto t1 = std::chrono::steady_clock::now();
            const int timed = std::max(1, frames - 2);
            const double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(timed);
            const double fps = avg_ms > 1e-4 ? (1000.0 / avg_ms) : 0.0;
            const auto& st = renderer.renderer_3d()->last_stats();
            const double vram_mib = static_cast<double>(st.approx_vram_bytes) / (1024.0 * 1024.0);

            std::cout << "    [SWEEP " << std::left << std::setw(24) << tag << std::right << "] "
                      << "max_dc=" << std::setw(3) << max_dc
                      << " (sh=" << st.shadow_draw_calls
                      << " ter=" << st.terrain_draw_calls
                      << " u=" << st.unit_draw_calls
                      << " it=" << st.item_draw_calls
                      << " vfx=" << st.vfx_draw_calls
                      << " fs=" << max_fs
                      << " occ=" << st.occlusion_draw_calls << ")"
                      << " ants=" << st.ant_instances
                      << " vram=" << std::fixed << std::setprecision(1) << vram_mib << " MiB"
                      << " fps=" << std::setprecision(1) << fps << "\n";

            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            ASSERT_LE(max_dc, 150u);
            ASSERT_LE(max_fs, 4u);
            ASSERT_LE(st.approx_vram_bytes, kMaxVramBytes);
        };

        for (const SweepEntry& e : maps) {
            ants::assets::LevelData lvl;
            ASSERT_TRUE(lvl.load_from_file(e.path));
            ants::sim::SimulationEngine sim;
            sim.init(lvl, 42u);
            for (int t = 0; t < 4; ++t) sim.tick();
            renderer.set_level(lvl);
            measure_view(e.label + " 1.0x", sim.get_world_state(), sim.grid(), 1.0f, 6);
            if (e.test_half_zoom) {
                measure_view(e.label + " 0.5x", sim.get_world_state(), sim.grid(), 0.5f, 6);
            }
        }

        // Synthetic Extended Map 1: 512x512 with 2,000 ants
        {
            ants::sim::SimulationEngine ext_sim;
            ants::sim::Grid ext_grid;
            ants::sim::WorldState ext_world;
            ants::assets::LevelData ext_lvl;
            build_synthetic_extended_world(512u, 512u, 2000u, ext_sim, ext_grid, ext_world, ext_lvl);
            ASSERT_EQ(ext_world.ants.size(), 2000u);
            renderer.set_level(ext_lvl);
            measure_view("EXT 512x512 2k 1.0x", ext_world, ext_grid, 1.0f, 8);
            measure_view("EXT 512x512 2k 0.5x", ext_world, ext_grid, 0.5f, 8);
        }

        // Synthetic Extended Map 2: 1024x256 with 2,000 ants
        {
            ants::sim::SimulationEngine ext_sim;
            ants::sim::Grid ext_grid;
            ants::sim::WorldState ext_world;
            ants::assets::LevelData ext_lvl;
            build_synthetic_extended_world(1024u, 256u, 2000u, ext_sim, ext_grid, ext_world, ext_lvl);
            ASSERT_EQ(ext_world.ants.size(), 2000u);
            renderer.set_level(ext_lvl);
            measure_view("EXT 1024x256 2k 1.0x", ext_world, ext_grid, 1.0f, 8);
            measure_view("EXT 1024x256 2k 0.5x", ext_world, ext_grid, 0.5f, 8);
        }
        std::cout << "    ";
    } TEST_END();

    renderer.shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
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

    std::cout << "=== test_vfx_3d ===\n";
    run_cpu_tests();

    if (!require_gl && is_dummy_driver_env()) {
        std::cout << "  [SKIP] real OpenGL 3D VFX & sweep tests skipped under SDL_VIDEODRIVER=dummy\n";
        std::cout << "test_vfx_3d: " << g_test_count << " tests, " << g_assert_count
                  << " assertions, " << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

    const std::string models_dir = ants::app::render3d::discover_models_3d_dir({}, {});
    if (models_dir.empty()) {
        if (require_gl) {
            std::cerr << "FAIL: --require-gl set but assets/models_3d/ was not found\n";
            return 1;
        }
        std::cout << "  [SKIP] assets/models_3d/ not present; skipping live OpenGL 3D VFX tests\n";
        std::cout << "test_vfx_3d: " << g_test_count << " tests, " << g_assert_count
                  << " assertions, " << g_test_failures << " failures\n";
        return g_test_failures == 0 ? 0 : 1;
    }

    run_gl_tests(models_dir, dump_dir);

    std::cout << "test_vfx_3d: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
