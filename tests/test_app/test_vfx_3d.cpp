// 3D VFX, Natural Tall-Object Depth Occlusion, and 540/Extended-Map 3D Sweep tests.
//
// Part 1 (pure-CPU, always runs including under SDL_VIDEODRIVER=dummy):
//   - getpow 50% class morph timing & FD_* 0.78 s one-shot clamp
//   - Full GAP-2 VFX emission + priority glow selection
//   - Strict Fog-of-War gating (hidden bomb/fire/explosion/ant emits 0 VFX and 0 light)
// Part 2 (real hidden OpenGL 3.3 Core, runs with --require-gl or on live display):
//   - Live 3D VFX showcase (fire walls, bomb sparks, volumetric bombex, battle, dsplash, power-up rings,
//     getpow cocoon, xmarks, swimming wakes, shoreline pond banks)
//   - Natural tall-prop depth occlusion (can1 blocks ant behind it in depth buffer, 0 GL errors, 0 fog leaks)
//   - Read-only 3D sweep across original + community maps + synthetic 512x512 & 1024x256 (2,000 ants)

#include "ants_app/application.hpp"
#include "ants_app/render3d/items_3d.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/render3d/web_dynamic_res.hpp"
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

    TEST_CASE("Animated anthills invalidate shadows on fractional flag poses and reuse paused poses") {
        ASSERT_TRUE(ItemsRenderer3D::item_uses_dynamic_shadow(false, false, true));
        ASSERT_FALSE(ItemsRenderer3D::item_uses_dynamic_shadow(false, true, true));
        ASSERT_TRUE(ItemsRenderer3D::item_uses_dynamic_shadow(true, false, false));
        ASSERT_FALSE(ItemsRenderer3D::item_uses_dynamic_shadow(false, false, false));

        constexpr uint64_t seed = UINT64_C(14695981039346656037);
        InstanceData3D hill{};
        uint64_t previous = ItemsRenderer3D::mix_dynamic_shadow_instance(seed, 0, hill);
        for (int frame = 1; frame < 60; ++frame) {
            hill.pose_row = static_cast<float>(frame) * 24.0f / 60.0f;
            const uint64_t current = ItemsRenderer3D::mix_dynamic_shadow_instance(seed, 0, hill);
            ASSERT_NE(current, previous);
            ASSERT_EQ(ItemsRenderer3D::mix_dynamic_shadow_instance(seed, 0, hill), current);
            previous = current;
        }
    } TEST_END();

    TEST_CASE("Sub-texel caster motion invalidates depth while idle breathing and blinks reuse it") {
        const auto item_hash = [](const InstanceData3D& item) {
            return ItemsRenderer3D::mix_dynamic_shadow_instance(17u, 2, item);
        };
        InstanceData3D item{};
        const auto start = item_hash(item);
        item.pose_row = 0.03125f;
        ASSERT_NE(item_hash(item), start);
        item.pose_row = 0.0f;
        item.y = 0.001f;
        ASSERT_NE(item_hash(item), start);
        item.y = 0.0f;
        item.yaw = 0.005f;
        ASSERT_NE(item_hash(item), start);

        InstanceData3D ant{};
        const auto idle = mix_shadow_transform(17u, ant, true);
        const auto active = mix_shadow_transform(17u, ant);
        ant.phase = 0.5f;
        ASSERT_EQ(mix_shadow_transform(17u, ant), active);
        ant.pose_row = 0.0625f;
        ASSERT_EQ(mix_shadow_transform(17u, ant, true), idle);
        ASSERT_NE(mix_shadow_transform(17u, ant), active);
        ant.x = 0.002f;
        ASSERT_NE(mix_shadow_transform(17u, ant, true), idle);
    } TEST_END();

    TEST_CASE("#572 Dynamic shadows retain the diagonal guard without static pan padding") {
        ASSERT_EQ(Renderer3D::dynamic_shadow_half_extent(3.0f, 4.0f), 8.0f);
        const float tight = Renderer3D::dynamic_shadow_half_extent(12.0f, 5.0f);
        ASSERT_EQ(tight, 13.0f + Renderer3D::kShadowEdgeGuard);
        ASSERT_EQ(Renderer3D::shadow_half_extent(12.0f, 5.0f), tight + Renderer3D::kMaxShadowPanPad);
    } TEST_END();

    TEST_CASE("getpow 50% class morph swap, FD_* 0.78 s clamp, and effect classification") {
        using ants::sim::AntType;
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 0u), AntType::Worker);
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 384u), AntType::Worker);
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 385u), AntType::Bomber);
        ASSERT_EQ(resolve_getpow_render_class(AntType::Worker, AntType::Bomber, 770u), AntType::Bomber);

        ants::app::SceneFlowerDropper drop{};
        drop.drop_col = 8;
        drop.drop_row = 12;
        ItemMetric clip{};
        clip.ox = 0.65f;
        clip.oz = -3.25f;
        ItemMetric pickup{};
        pickup.ox = 0.42f;
        pickup.oz = 0.68f;
        for (const auto ms : {0u, 16u, 520u, 780u, 819u}) {
            drop.elapsed_ms = ms;
            const auto anchor = dropper_anchor(drop, clip, &pickup);
            ASSERT_NEAR(anchor[0] + clip.ox, 8.42f, 1e-5f);
            ASSERT_NEAR(anchor[1] + clip.oz, 12.68f, 1e-5f);
        }
        const auto fallback = dropper_anchor(drop, clip, nullptr);
        ASSERT_NEAR(fallback[1] + clip.oz, 12.5f, 1e-5f);
        ASSERT_EQ(dropper_pickup_kind(0u), 1u);
        ASSERT_EQ(dropper_pickup_kind(1u), 4u);
        ASSERT_EQ(dropper_pickup_kind(2u), 3u);
        ASSERT_EQ(dropper_pickup_kind(3u), 5u);
        ASSERT_EQ(dropper_pickup_kind(4u), 2u);
        ASSERT_EQ(dropper_pickup_kind(255u), 4u);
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

    TEST_CASE("Tactical fog gates fire, bomb fuses and ground light for both emitter sources") {
        ants::sim::WorldState world{};
        world.width = world.height = 8u;
        world.fog_of_war_enabled = true;
        world.fog_tactical = true;
        world.player_alliances.fill(255u);
        world.player_alliance_masks[1] = 4u;
        world.player_alliance_masks[2] = 2u;
        ants::app::SceneList scene{};
        scene.map_width = scene.map_height = 8u;
        using ants::app::SceneStructureKind;
        for (const uint8_t owner : {uint8_t{0}, uint8_t{255}, uint8_t{1}, uint8_t{2}}) {
            const bool allied = owner == 1u || owner == 2u;
            scene.structures.clear();
            scene.structures.push_back(ants::app::SceneStructure{SceneStructureKind::FireWall, -1, 134u, 3, 3, owner, false});
            scene.structures.push_back(ants::app::SceneStructure{SceneStructureKind::Bomb, -1, 100u, 4, 3, owner, false});
            const std::vector<FireEmitter3D> fires{{3.5f, 0.04f, 3.5f, allied ? -0.88f : 0.88f}};
            const std::vector<SparkEmitter3D> sparks{{4.5f, 0.58f, 3.5f, 0.1f, 1.0f, 0.0f, 1.45f, allied ? 1.0f : 0.0f}};
            for (const bool prepared : {false, true}) {
                for (const uint8_t vis : {uint8_t{0}, uint8_t{1}, uint8_t{2}}) {
                    world.fog_visibility.assign(64u, vis);
                    world.fog_revealed.assign(64u, vis == 0u ? uint8_t{0} : uint8_t{1});
                    VfxFrameData frame{};
                    collect_vfx_frame(scene, &world, 0.0f, 8.0f, 0.0f, 8.0f, 1.0f,
                                      prepared ? &fires : nullptr, prepared ? &sparks : nullptr, frame, false, 2, 1u);
                    if (vis == 0u || (vis == 1u && !allied)) {
                        ASSERT_TRUE(frame.fire_emitters.empty());
                        ASSERT_TRUE(frame.spark_emitters.empty());
                        ASSERT_TRUE(frame.glows.empty());
                        continue;
                    }
                    ASSERT_EQ(frame.fire_emitters.size(), 1u);
                    ASSERT_EQ(frame.spark_emitters.size(), 1u);
                    ASSERT_EQ(frame.glows.size(), 2u);
                    ASSERT_EQ(frame.fire_emitters.front().allows_shroud(), allied);
                    ASSERT_EQ(frame.fire_emitters.front().abs_scale(), 0.88f);
                    ASSERT_EQ(frame.spark_emitters.front().allow_shroud, allied ? 1.0f : 0.0f);
                    ASSERT_EQ(frame.glows.front().glow.radius, vis == 1u ? 1.85f : 2.25f);
                    ASSERT_EQ(frame.glows.front().glow.intensity, vis == 1u ? 0.48f : 0.82f);
                }
            }
        }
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

        ants::app::SceneAnt igniter{};
        igniter.id = 90u;
        igniter.player_id = 1u;
        igniter.type = ants::sim::AntType::Fire;
        igniter.state = ants::sim::UnitState::PlacingFire;
        igniter.facing = 4u;  // South -> target tile (15, 13)
        igniter.tile_x = 15;
        igniter.tile_y = 12;
        igniter.draw_x = 15 * 32 + 16;
        igniter.draw_y = 12 * 32 + 16;
        igniter.clip_elapsed_ms = 1200u;
        scene.ants.push_back(igniter);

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
        ASSERT_EQ(vfx.counts.fire_preignitions, 1u);
        ASSERT_EQ(vfx.fire_emitters.size(), 2u);  // 1 FireWall + 1 target-tile starter flame
        ASSERT_GT(vfx.alpha_billboards.size(), 30u);
        ASSERT_GT(vfx.additive_billboards.size(), 20u);
        ASSERT_GT(vfx.alpha_discs.size(), 3u);
        ASSERT_GT(vfx.additive_discs.size(), 3u);
        ASSERT_EQ(vfx.overlay_discs.size(), 1u);
        ASSERT_NEAR(vfx.overlay_discs[0].kind, 2.0f, 1e-4f);
        ASSERT_NEAR(vfx.overlay_discs[0].y, 0.0f, 1e-5f);
        ASSERT_NEAR(vfx.overlay_discs[0].fog_exempt, 1.0f, 1e-4f);
        for (const VfxGroundDisc3D& disc : vfx.alpha_discs) {
            ASSERT_TRUE(std::fabs(disc.kind - 2.0f) > 0.1f);
        }
        ASSERT_EQ(vfx.ripples.size(), 1u);

        // Priority glow ordering: bombex (100) must come first
        std::vector<TerrainGlow> top_glows;
        select_top_terrain_glows(vfx.glows, 10.5f, 11.5f, 8u, top_glows);
        ASSERT_GT(top_glows.size(), 0u);
        ASSERT_LE(top_glows.size(), 8u);
        ASSERT_NEAR(top_glows[0].x, 10.5f, 0.05f);
        ASSERT_NEAR(top_glows[0].z, 11.5f, 0.05f);

        // Strict Fog-of-War test: hide ALL tiles in world_fog_guard -> 0 world VFX, 0 glows, 0 ripples,
        // while fog-exempt client click indicator (`xmarks`) still emits into overlay_discs!
        ants::sim::WorldState shrouded{};
        shrouded.width = 32u;
        shrouded.height = 32u;
        shrouded.fog_of_war_enabled = true;
        shrouded.fog_revealed.assign(32u * 32u, 0u);

        collect_vfx_frame(scene, &shrouded, 0.0f, 32.0f, 0.0f, 32.0f, 1.5f, nullptr, nullptr, vfx);
        ASSERT_EQ(vfx.fire_emitters.size(), 0u);
        ASSERT_EQ(vfx.counts.fire_preignitions, 0u);
        ASSERT_EQ(vfx.spark_emitters.size(), 0u);
        ASSERT_EQ(vfx.alpha_billboards.size(), 0u);
        ASSERT_EQ(vfx.additive_billboards.size(), 0u);
        ASSERT_EQ(vfx.alpha_discs.size(), 0u);
        ASSERT_EQ(vfx.additive_discs.size(), 0u);
        ASSERT_EQ(vfx.overlay_discs.size(), 1u);
        ASSERT_EQ(vfx.glows.size(), 0u);
        ASSERT_EQ(vfx.ripples.size(), 0u);

        scene.transient_sprites.clear();
        collect_vfx_frame(scene, &shrouded, 0.0f, 32.0f, 0.0f, 32.0f, 1.5f, nullptr, nullptr, vfx);
        ASSERT_TRUE(vfx.overlay_discs.empty());
    } TEST_END();

    TEST_CASE("PlacingFire ignites without light beams in all eight directions and respects target fog") {
        ants::app::SceneList scene{};
        scene.map_width = scene.map_height = 32u;
        auto& ant = scene.ants.emplace_back();
        ant.type = ants::sim::AntType::Fire;
        ant.state = ants::sim::UnitState::PlacingFire;
        ant.tile_x = 15;
        ant.tile_y = 12;
        ant.draw_x = 15 * 32 + 16;
        ant.draw_y = 12 * 32 + 16;
        ants::sim::WorldState fog{};
        fog.width = fog.height = 32u;
        fog.fog_of_war_enabled = true;
        fog.fog_tactical = true;
        VfxFrameData frame{};
        const auto collect = [&] {
            collect_vfx_frame(scene, &fog, 0.0f, 32.0f, 0.0f, 32.0f, 1.5f, nullptr, nullptr, frame, false);
        };
        for (uint8_t dir = 0u; dir < 8u; ++dir) {
            ant.facing = dir;
            const float yaw = (4.0f - static_cast<float>(dir)) * 0.785398163f;
            const float sn = std::sin(yaw);
            const float cs = std::cos(yaw);
            const float fx = 15.4844f + std::round(sn);
            const float fz = 12.8019f + std::round(cs);
            fog.fog_visibility.assign(32u * 32u, static_cast<uint8_t>(ants::sim::TileVisibility::Visible));
            for (const uint32_t elapsed : {400u, 640u, 1280u, 1380u}) {
                ant.clip_elapsed_ms = elapsed;
                collect();
                ASSERT_TRUE(frame.lightning_beams.empty());
            }
            ant.clip_elapsed_ms = 920u;
            collect();
            ASSERT_EQ(frame.counts.fire_preignitions, 1u);
            ASSERT_TRUE(frame.lightning_beams.empty());
            const float lens_x = 15.5f + 1.344f * (0.012f * cs + 0.648f * sn);
            const float lens_z = 12.66f + 1.344f * (0.648f * cs - 0.012f * sn);
            bool glint = false, core = false, spark = false;
            for (const auto& bb : frame.additive_billboards) {
                ASSERT_EQ(bb.fog_exempt, 0.0f);
                if (bb.kind == 3.0f && bb.a > 0.0f) spark = true;
                if (bb.kind != 2.0f || bb.a <= 0.0f) continue;
                if (std::abs(bb.x - lens_x) < 1e-5f && std::abs(bb.y - 1.344f * 0.414093f) < 1e-5f &&
                    std::abs(bb.z - lens_z) < 1e-5f) glint = true;
                if (std::abs(bb.x - fx) < 1e-5f && bb.y == 0.04f && std::abs(bb.z - fz) < 1e-5f) core = true;
            }
            ASSERT_TRUE(glint && core && spark);
            ASSERT_EQ(frame.additive_discs.size(), 2u);
            ASSERT_EQ(frame.fire_emitters.size(), 1u);
            ASSERT_NEAR(frame.fire_emitters.front().cx, fx, 1e-5f);
            ASSERT_NEAR(frame.fire_emitters.front().cz, fz, 1e-5f);
            ASSERT_FALSE(frame.glows.empty());
            ASSERT_FALSE(frame.alpha_billboards.empty());

            // Keep the caster visible and hide only the adjacent target.
            fog.fog_visibility[static_cast<size_t>(fz) * 32u + static_cast<size_t>(fx)] =
                static_cast<uint8_t>(ants::sim::TileVisibility::Shroud);
            collect();
            ASSERT_EQ(frame.counts.fire_preignitions, 0u);
            ASSERT_TRUE(frame.lightning_beams.empty());
            ASSERT_TRUE(frame.alpha_billboards.empty());
            ASSERT_TRUE(frame.additive_billboards.empty());
            ASSERT_TRUE(frame.additive_discs.empty());
            ASSERT_TRUE(frame.fire_emitters.empty());
            ASSERT_TRUE(frame.glows.empty());
        }
    } TEST_END();

    TEST_CASE("Class-themed power-up morph aura, shockwave, celebratory burst, quality scaling, and FoW gating") {
        auto run_morph = [](ants::sim::AntType cls, uint32_t elapsed_ms, int32_t quality,
                            const ants::sim::WorldState* fog_world = nullptr) {
            ants::app::SceneList sc{};
            sc.map_width = 32u;
            sc.map_height = 32u;
            ants::app::SceneAnt a{};
            a.id = 42u;
            a.player_id = 0u;
            a.type = cls;
            a.state = ants::sim::UnitState::PoweringUp;
            a.loco_clip = 55u;
            a.clip_elapsed_ms = elapsed_ms;
            a.tile_x = 12;
            a.tile_y = 12;
            a.draw_x = 12 * 32 + 16;
            a.draw_y = 12 * 32 + 16;
            sc.ants.push_back(a);
            VfxFrameData out{};
            collect_vfx_frame(sc, fog_world, 0.0f, 32.0f, 0.0f, 32.0f, 2.0f, nullptr, nullptr, out, false, quality);
            return out;
        };

        // 1. Exact smooth zero boundaries at 0 ms and >= 770 ms (0 billboards, 0 discs, 0 glows)
        for (const uint32_t edge_ms : {0u, kGetPowDurationMs, kGetPowDurationMs + 120u}) {
            const VfxFrameData z = run_morph(ants::sim::AntType::Bomber, edge_ms, 2);
            ASSERT_EQ(z.counts.getpows, 1u);
            ASSERT_TRUE(z.additive_billboards.empty());
            ASSERT_TRUE(z.alpha_billboards.empty());
            ASSERT_TRUE(z.additive_discs.empty());
            ASSERT_TRUE(z.alpha_discs.empty());
            ASSERT_TRUE(z.glows.empty());
        }

        // 2. Peak swap flash (385 ms) and celebratory emergence burst (430 ms)
        const VfxFrameData peak = run_morph(ants::sim::AntType::Bomber, kGetPowSwapMs, 2);
        const VfxFrameData burst = run_morph(ants::sim::AntType::Bomber, 430u, 2);
        const VfxFrameData early = run_morph(ants::sim::AntType::Bomber, 140u, 2);
        ASSERT_EQ(peak.counts.getpows, 1u);
        ASSERT_EQ(burst.counts.getpows, 1u);
        ASSERT_EQ(early.counts.getpows, 1u);
        ASSERT_GT(peak.additive_billboards.size(), 10u);
        ASSERT_GT(burst.additive_billboards.size(), 20u);  // aura + celebratory starburst particles
        ASSERT_GT(peak.additive_discs.size(), 2u);         // rune ring + floor halo + shockwave
        ASSERT_GT(burst.additive_discs.size(), 2u);
        ASSERT_EQ(peak.glows.size(), 1u);
        ASSERT_EQ(early.glows.size(), 1u);
        ASSERT_GT(peak.glows[0].glow.intensity, early.glows[0].glow.intensity);

        // Verify presence of cocoon veil (kind=4) and morph shockwave disc (kind=5, param0=1)
        bool saw_cocoon_col = false;
        bool saw_aura_veil = false;
        for (const VfxBillboard3D& bb : peak.additive_billboards) {
            if (std::fabs(bb.kind - 4.0f) < 0.1f) {
                if (bb.param1 < 0.5f) saw_cocoon_col = true;
                else saw_aura_veil = true;
            }
        }
        ASSERT_TRUE(saw_cocoon_col);
        ASSERT_TRUE(saw_aura_veil);
        bool saw_shockwave = false;
        for (const VfxGroundDisc3D& dc : burst.additive_discs) {
            if (std::fabs(dc.kind - 5.0f) < 0.1f && dc.param0 > 0.5f) saw_shockwave = true;
        }
        ASSERT_TRUE(saw_shockwave);

        // 3. Quality tier scaling: Low (0) < Medium (1) < High (2)
        const VfxFrameData low = run_morph(ants::sim::AntType::Combat, 430u, 0);
        const VfxFrameData med = run_morph(ants::sim::AntType::Combat, 430u, 1);
        const VfxFrameData high = run_morph(ants::sim::AntType::Combat, 430u, 2);
        const size_t low_n = low.additive_billboards.size() + low.additive_discs.size();
        const size_t med_n = med.additive_billboards.size() + med.additive_discs.size();
        const size_t high_n = high.additive_billboards.size() + high.additive_discs.size();
        ASSERT_GT(low_n, 10u);
        ASSERT_LT(low_n, med_n);
        ASSERT_LT(med_n, high_n);

        // 4. Distinct class-themed energy accents (Swimmer cyan vs Bomber magenta vs Fire orange vs Thief emerald)
        auto mean_rgb = [](const VfxFrameData& f) {
            double r = 0.0, g = 0.0, b = 0.0;
            for (const VfxBillboard3D& bb : f.additive_billboards) {
                r += bb.r;
                g += bb.g;
                b += bb.b;
            }
            const double inv = f.additive_billboards.empty() ? 1.0 : (1.0 / static_cast<double>(f.additive_billboards.size()));
            return std::array<double, 3>{r * inv, g * inv, b * inv};
        };
        const auto rgb_swimmer = mean_rgb(run_morph(ants::sim::AntType::Swimmer, 430u, 2));
        const auto rgb_bomber = mean_rgb(run_morph(ants::sim::AntType::Bomber, 430u, 2));
        const auto rgb_fire = mean_rgb(run_morph(ants::sim::AntType::Fire, 430u, 2));
        const auto rgb_thief = mean_rgb(run_morph(ants::sim::AntType::Thief, 430u, 2));
        ASSERT_GT(rgb_swimmer[2], rgb_fire[2] + 0.15);   // Swimmer aqua-cyan has significantly stronger blue than Fire
        ASSERT_GT(rgb_bomber[2], rgb_fire[2] + 0.10);    // Bomber electric magenta has stronger blue than Fire
        ASSERT_GT(rgb_thief[1], rgb_bomber[1] + 0.05);   // Thief emerald-gold has stronger green than Bomber

        // 5. Strict FoW gating
        ants::sim::WorldState shrouded{};
        shrouded.width = 32u;
        shrouded.height = 32u;
        shrouded.fog_of_war_enabled = true;
        shrouded.fog_revealed.assign(32u * 32u, 0u);
        const VfxFrameData hidden = run_morph(ants::sim::AntType::Combat, 430u, 2, &shrouded);
        ASSERT_EQ(hidden.counts.getpows, 0u);
        ASSERT_TRUE(hidden.additive_billboards.empty());
        ASSERT_TRUE(hidden.additive_discs.empty());
        ASSERT_TRUE(hidden.glows.empty());
    } TEST_END();

    TEST_CASE("Rain Storm lightning cadence, 3D rain curtain scaling/FoW gating, and GLSL 330/ES300 preprocessing") {
        // 1. Deterministic lightning envelope: bounded [0,1], 7-11 s strike spacing, occasional ground strikes
        //    (never consecutive cycles, guaranteed early strike in cycle 1/2), closer/stronger thunder on ground strikes.
        uint32_t last_strike = 0u;
        std::vector<float> strike_times;
        std::vector<uint32_t> ground_strike_indices;
        bool saw_sheet = false;
        bool saw_ground = false;
        for (int step = 0; step <= 1200; ++step) {
            const float t = static_cast<float>(step) * 0.1f;  // 0..120 s
            const StormLightningSample a = evaluate_storm_lightning(t, 1337u);
            const StormLightningSample b = evaluate_storm_lightning(t, 1337u);
            ASSERT_NEAR(a.flash, b.flash, 1e-6f);
            ASSERT_EQ(a.strike_index, b.strike_index);
            ASSERT_EQ(a.is_ground_strike, b.is_ground_strike);
            ASSERT_NEAR(a.bolt_intensity, b.bolt_intensity, 1e-6f);
            ASSERT_NEAR(a.strike_age_sec, b.strike_age_sec, 1e-6f);
            ASSERT_EQ(a.strike_seed, b.strike_seed);
            ASSERT_NEAR(a.strike_u, b.strike_u, 1e-6f);
            ASSERT_NEAR(a.strike_v, b.strike_v, 1e-6f);
            ASSERT_GE(a.flash, 0.0f);
            ASSERT_LE(a.flash, 1.0f);
            ASSERT_GE(a.bolt_intensity, 0.0f);
            ASSERT_LE(a.bolt_intensity, 1.0f);
            if (a.is_ground_strike) {
                saw_ground = true;
                ASSERT_GE(a.strike_age_sec, 0.0f);
                ASSERT_LT(a.strike_age_sec, 1.55f);
                ASSERT_GE(a.thunder_delay_sec, 0.25f);
                ASSERT_LE(a.thunder_delay_sec, 0.55f);
                ASSERT_GE(a.thunder_intensity, 0.85f);
                ASSERT_LE(a.thunder_intensity, 1.00f);
            } else {
                ASSERT_NEAR(a.bolt_intensity, 0.0f, 1e-6f);
                ASSERT_LT(a.strike_age_sec, 0.0f);
                ASSERT_GE(a.thunder_delay_sec, 0.25f);
                ASSERT_LE(a.thunder_delay_sec, 1.40f);
                ASSERT_GE(a.thunder_intensity, 0.45f);
                ASSERT_LE(a.thunder_intensity, 1.00f);
            }
            if (a.strike_index > last_strike) {
                ASSERT_EQ(a.strike_index, last_strike + 1u);
                strike_times.push_back(t);
                if (a.is_ground_strike) {
                    ground_strike_indices.push_back(a.strike_index);
                    ASSERT_GE(a.thunder_delay_sec, 0.25f);
                    ASSERT_LE(a.thunder_delay_sec, 0.55f);
                    ASSERT_GE(a.thunder_intensity, 0.85f);
                    ASSERT_LE(a.thunder_intensity, 1.00f);
                } else {
                    saw_sheet = true;
                    ASSERT_GE(a.thunder_delay_sec, 0.75f);
                    ASSERT_LE(a.thunder_delay_sec, 1.40f);
                    ASSERT_GE(a.thunder_intensity, 0.45f);
                    ASSERT_LE(a.thunder_intensity, 0.72f);
                }
                last_strike = a.strike_index;
            }
        }
        ASSERT_TRUE(saw_sheet);
        ASSERT_TRUE(saw_ground);
        ASSERT_GE(strike_times.size(), 11u);
        for (size_t i = 1; i < strike_times.size(); ++i) {
            const float gap = strike_times[i] - strike_times[i - 1u];
            ASSERT_GE(gap, 6.9f);
            ASSERT_LE(gap, 11.1f);
        }
        // Cycle 0 (strike_index == 1) is always sheet lightning; early ground strike arrives on cycle 1 or 2;
        // never consecutive cycles (gap >= 2), ~1 in 3 cycles average.
        ASSERT_GE(ground_strike_indices.size(), 3u);
        ASSERT_LE(ground_strike_indices.size(), 6u);
        ASSERT_GT(ground_strike_indices[0], 1u);
        ASSERT_LE(ground_strike_indices[0], 3u);
        for (size_t i = 1; i < ground_strike_indices.size(); ++i) {
            const uint32_t cycle_gap = ground_strike_indices[i] - ground_strike_indices[i - 1u];
            ASSERT_GE(cycle_gap, 2u);
            ASSERT_LE(cycle_gap, 4u);
        }

        // 2. Slanted 3D rain curtain & ground splash rings scale by quality and respect strict Fog-of-War
        VfxFrameData low{}, med{}, high{};
        collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 0, 0.25f, nullptr, low);
        collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 1, 0.25f, nullptr, med);
        collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 2, 0.25f, nullptr, high);
        ASSERT_GT(low.counts.rain_drops, 100u);
        ASSERT_LE(low.counts.rain_drops, 180u);
        ASSERT_GT(med.counts.rain_drops, low.counts.rain_drops);
        ASSERT_LE(med.counts.rain_drops, 320u);
        ASSERT_GT(high.counts.rain_drops, med.counts.rain_drops);
        ASSERT_LE(high.counts.rain_drops, 520u);
        ASSERT_GT(high.counts.rain_splashes, 20u);
        ASSERT_EQ(high.alpha_billboards.size(), static_cast<size_t>(high.counts.rain_drops));
        ASSERT_EQ(high.alpha_discs.size(), static_cast<size_t>(high.counts.rain_splashes));
        for (const VfxBillboard3D& b : high.alpha_billboards) {
            ASSERT_NEAR(b.kind, 5.0f, 1e-4f);
            ASSERT_GT(b.y, 0.0f);
        }
        for (const VfxGroundDisc3D& d : high.alpha_discs) {
            ASSERT_NEAR(d.kind, 4.0f, 1e-4f);
            ASSERT_NEAR(d.y, 0.04f, 1e-4f);
        }

        ants::sim::WorldState shrouded{};
        shrouded.width = 32u;
        shrouded.height = 32u;
        shrouded.fog_of_war_enabled = true;
        shrouded.fog_revealed.assign(32u * 32u, 0u);
        VfxFrameData fogged{};
        collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 2, 0.5f, &shrouded, fogged);
        ASSERT_EQ(fogged.counts.rain_drops, 0u);
        ASSERT_EQ(fogged.counts.rain_splashes, 0u);
        ASSERT_TRUE(fogged.alpha_billboards.empty());
        ASSERT_TRUE(fogged.alpha_discs.empty());

        // 2b. Zoom-stable world-space rain: zoomed-in [10,22] vs wider [4,28] produce BIT-IDENTICAL drop & splash
        // coordinates inside the shared interior [10,22] (zero teleporting/jumping on zoom!) and steady density.
        VfxFrameData zoomed_rain{};
        collect_storm_rain_vfx(10.0f, 22.0f, 10.0f, 22.0f, 32.0f, 32.0f, 3.25f, 2, 0.25f, nullptr, zoomed_rain);
        ASSERT_GT(zoomed_rain.counts.rain_drops, 40u);
        ASSERT_LT(zoomed_rain.counts.rain_drops, high.counts.rain_drops);
        {
            auto extract_interior = [](const std::vector<VfxBillboard3D>& v) {
                std::vector<std::array<int32_t, 3>> pts;
                for (const auto& b : v) {
                    if (b.x >= 10.0f && b.x <= 22.0f && b.z >= 10.0f && b.z <= 22.0f) {
                        pts.push_back({static_cast<int32_t>(std::lround(b.x * 1000.0f)),
                                       static_cast<int32_t>(std::lround(b.y * 1000.0f)),
                                       static_cast<int32_t>(std::lround(b.z * 1000.0f))});
                    }
                }
                std::sort(pts.begin(), pts.end());
                return pts;
            };
            const auto in_zoom = extract_interior(zoomed_rain.alpha_billboards);
            const auto in_wide = extract_interior(high.alpha_billboards);
            ASSERT_GT(in_zoom.size(), 30u);
            ASSERT_TRUE(in_zoom == in_wide);

            auto extract_discs = [](const std::vector<VfxGroundDisc3D>& v) {
                std::vector<std::array<int32_t, 2>> pts;
                for (const auto& d : v) {
                    if (d.x >= 10.0f && d.x <= 22.0f && d.z >= 10.0f && d.z <= 22.0f) {
                        pts.push_back({static_cast<int32_t>(std::lround(d.x * 1000.0f)),
                                       static_cast<int32_t>(std::lround(d.z * 1000.0f))});
                    }
                }
                std::sort(pts.begin(), pts.end());
                return pts;
            };
            const auto sp_zoom = extract_discs(zoomed_rain.alpha_discs);
            const auto sp_wide = extract_discs(high.alpha_discs);
            ASSERT_GT(sp_zoom.size(), 5u);
            ASSERT_TRUE(sp_zoom == sp_wide);
        }

        // 2c. Snow Storm 3D snowflakes & ground snow puffs: quality scaling, kind==6, zoom-stability, and strict Fog-of-War
        VfxFrameData slow{}, smed{}, shigh{};
        collect_snow_storm_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 0, 0.35f, nullptr, slow);
        collect_snow_storm_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 1, 0.35f, nullptr, smed);
        collect_snow_storm_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 2, 0.35f, nullptr, shigh);
        ASSERT_GT(slow.counts.snow_flakes, 60u);
        ASSERT_GT(smed.counts.snow_flakes, slow.counts.snow_flakes);
        ASSERT_GT(shigh.counts.snow_flakes, smed.counts.snow_flakes);
        ASSERT_GT(shigh.counts.snow_puffs, 10u);
        ASSERT_EQ(shigh.counts.rain_drops, 0u);
        ASSERT_EQ(shigh.alpha_billboards.size(), static_cast<size_t>(shigh.counts.snow_flakes));
        ASSERT_EQ(shigh.alpha_discs.size(), static_cast<size_t>(shigh.counts.snow_puffs));
        for (const VfxBillboard3D& b : shigh.alpha_billboards) {
            ASSERT_NEAR(b.kind, 6.0f, 1e-4f);
            ASSERT_GT(b.y, 0.0f);
        }
        for (const VfxGroundDisc3D& d : shigh.alpha_discs) {
            ASSERT_NEAR(d.kind, 6.0f, 1e-4f);
            ASSERT_NEAR(d.y, 0.035f, 1e-4f);
        }

        VfxFrameData zoomed_snow{};
        collect_snow_storm_vfx(10.0f, 22.0f, 10.0f, 22.0f, 32.0f, 32.0f, 3.25f, 2, 0.35f, nullptr, zoomed_snow);
        ASSERT_GT(zoomed_snow.counts.snow_flakes, 30u);
        ASSERT_LT(zoomed_snow.counts.snow_flakes, shigh.counts.snow_flakes);
        {
            auto extract_flakes = [](const std::vector<VfxBillboard3D>& v) {
                std::vector<std::array<int32_t, 3>> pts;
                for (const auto& b : v) {
                    if (b.x >= 10.0f && b.x <= 22.0f && b.z >= 10.0f && b.z <= 22.0f) {
                        pts.push_back({static_cast<int32_t>(std::lround(b.x * 1000.0f)),
                                       static_cast<int32_t>(std::lround(b.y * 1000.0f)),
                                       static_cast<int32_t>(std::lround(b.z * 1000.0f))});
                    }
                }
                std::sort(pts.begin(), pts.end());
                return pts;
            };
            const auto fl_zoom = extract_flakes(zoomed_snow.alpha_billboards);
            const auto fl_wide = extract_flakes(shigh.alpha_billboards);
            ASSERT_GT(fl_zoom.size(), 25u);
            ASSERT_TRUE(fl_zoom == fl_wide);
        }

        VfxFrameData snow_fogged{};
        collect_snow_storm_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 3.25f, 2, 0.5f, &shrouded, snow_fogged);
        ASSERT_EQ(snow_fogged.counts.snow_flakes, 0u);
        ASSERT_EQ(snow_fogged.counts.snow_puffs, 0u);
        ASSERT_TRUE(snow_fogged.alpha_billboards.empty());
        ASSERT_TRUE(snow_fogged.alpha_discs.empty());

        // 2d. 3D cloud-to-ground lightning bolt & ground-impact VFX: quality scaling, non-strike idle, and strict FoW gating
        {
            const StormLightningSample peak = evaluate_storm_lightning(22.090f, 42u);
            const StormLightningSample ret = evaluate_storm_lightning(22.230f, 42u);
            const StormLightningSample idle = evaluate_storm_lightning(1.200f, 42u);
            ASSERT_TRUE(peak.is_ground_strike);
            ASSERT_GT(peak.bolt_intensity, 0.85f);
            ASSERT_GT(peak.flash, 0.80f);
            ASSERT_TRUE(ret.is_ground_strike);
            ASSERT_GT(ret.bolt_intensity, 0.75f);
            ASSERT_FALSE(idle.is_ground_strike);

            VfxFrameData low_strike{}, high_strike{}, ret_strike{}, idle_vfx{}, fog_strike{};
            collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 22.090f, 0, peak.flash, nullptr, low_strike, &peak);
            collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 22.090f, 2, peak.flash, nullptr, high_strike, &peak);
            collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 22.230f, 2, ret.flash, nullptr, ret_strike, &ret);
            collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 1.200f, 2, idle.flash, nullptr, idle_vfx, &idle);
            collect_storm_rain_vfx(4.0f, 28.0f, 4.0f, 28.0f, 32.0f, 32.0f, 22.090f, 2, peak.flash, &shrouded, fog_strike, &peak);

            ASSERT_EQ(low_strike.counts.lightning_strikes, 1u);
            ASSERT_GT(low_strike.counts.lightning_beams, 8u);
            ASSERT_EQ(high_strike.counts.lightning_strikes, 1u);
            ASSERT_GT(high_strike.counts.lightning_beams, low_strike.counts.lightning_beams);
            ASSERT_EQ(high_strike.lightning_beams.size(), static_cast<size_t>(high_strike.counts.lightning_beams));
            ASSERT_LE(high_strike.lightning_beams.size() + high_strike.additive_billboards.size() + high_strike.additive_discs.size(), 220u);
            ASSERT_FALSE(high_strike.additive_billboards.empty());
            ASSERT_FALSE(high_strike.additive_discs.empty());
            ASSERT_FALSE(high_strike.glows.empty());

            // Return-stroke peak (~0.185 s) still has active forked bolt + shockwave + airborne sparks
            ASSERT_EQ(ret_strike.counts.lightning_strikes, 1u);
            ASSERT_GT(ret_strike.counts.lightning_beams, 20u);
            ASSERT_FALSE(ret_strike.additive_billboards.empty());
            ASSERT_FALSE(ret_strike.additive_discs.empty());

            // Non-strike sample emits 0 lightning primitives
            ASSERT_EQ(idle_vfx.counts.lightning_strikes, 0u);
            ASSERT_EQ(idle_vfx.counts.lightning_beams, 0u);
            ASSERT_TRUE(idle_vfx.lightning_beams.empty());

            // Shrouded FoW viewport emits 0 lightning primitives
            ASSERT_EQ(fog_strike.counts.lightning_strikes, 0u);
            ASSERT_EQ(fog_strike.counts.lightning_beams, 0u);
            ASSERT_TRUE(fog_strike.lightning_beams.empty());
            ASSERT_TRUE(fog_strike.additive_billboards.empty());
            ASSERT_TRUE(fog_strike.additive_discs.empty());
            ASSERT_TRUE(fog_strike.glows.empty());
        }

        // 3. GLSL 330 Core and WebGL2 / GLSL ES 3.00 preprocessing checks for all weather-aware shaders
        const char* sources[5] = {
            TerrainRenderer3D::ground_fs_source(),
            Renderer3D::pbr_fs_source(),
            VfxRenderer3D::billboard_fs_source(),
            VfxRenderer3D::disc_fs_source(),
            VfxRenderer3D::lightning_fs_source(),
        };
        for (const char* src : sources) {
            ASSERT_TRUE(src != nullptr);
            const std::string desktop = preprocess_glsl(src, ShaderStage::Fragment, false, "#define TERRAIN_PASS_LAND 1\n");
            const std::string webgl2 = preprocess_glsl(src, ShaderStage::Fragment, true, "#define TERRAIN_PASS_WATER 1\n");
            ASSERT_TRUE(desktop.find("#version 330 core") == 0u);
            ASSERT_TRUE(webgl2.find("#version 300 es") == 0u);
            ASSERT_TRUE(webgl2.find("precision highp float;") != std::string::npos);
        }
    } TEST_END();

    TEST_CASE("Rain Storm lightning world-anchoring survives pan/zoom, multi-stage timeline, far cull+return, and FoW/reset") {
        auto extract_by_kind_bb = [](const std::vector<VfxBillboard3D>& v, float target_kind) {
            std::vector<VfxBillboard3D> res;
            for (const auto& b : v) {
                if (std::fabs(b.kind - target_kind) < 0.1f) res.push_back(b);
            }
            return res;
        };
        auto extract_by_kind_disc = [](const std::vector<VfxGroundDisc3D>& v, float target_kind) {
            std::vector<VfxGroundDisc3D> res;
            for (const auto& d : v) {
                if (std::fabs(d.kind - target_kind) < 0.1f) res.push_back(d);
            }
            return res;
        };
        auto same_bytes = [](const auto& a, const auto& b) {
            if (a.size() != b.size()) return false;
            return a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0;
        };

        const StormLightningSample peak = evaluate_storm_lightning(22.090f, 42u);
        const StormLightningSample ret = evaluate_storm_lightning(22.230f, 42u);
        const StormLightningSample tail = evaluate_storm_lightning(22.800f, 42u);
        const StormLightningSample idle = evaluate_storm_lightning(1.200f, 42u);
        ASSERT_TRUE(peak.is_ground_strike);
        ASSERT_TRUE(ret.is_ground_strike);
        ASSERT_TRUE(tail.is_ground_strike);
        ASSERT_EQ(peak.strike_index, ret.strike_index);
        ASSERT_EQ(peak.strike_index, tail.strike_index);
        ASSERT_GE(tail.strike_age_sec, 0.50f);
        ASSERT_LT(tail.strike_age_sec, 1.15f);
        ASSERT_FALSE(idle.is_ground_strike);

        // 1. Pan & zoom invariance at the same strike age (return-stroke peak activates ALL 6 stages at once):
        //    bit-for-bit identical beams, bloom/sparks/crackle, shockwaves/glow discs, scorch, steam wisps, and TerrainGlow.
        {
            StormLightningAnchor anchor{};
            VfxFrameData base{};
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.230f, 2, ret.flash, nullptr, base, &ret, &anchor);
            ASSERT_TRUE(anchor.valid);
            ASSERT_TRUE(anchor.has_target);
            ASSERT_FALSE(anchor.landed_on_water);
            ASSERT_EQ(base.counts.lightning_strikes, 1u);
            ASSERT_GT(base.lightning_beams.size(), 20u);
            ASSERT_GT(base.additive_billboards.size(), 15u);
            ASSERT_GT(base.additive_discs.size(), 2u);
            ASSERT_EQ(base.glows.size(), 1u);
            const auto base_scorch = extract_by_kind_disc(base.alpha_discs, 0.0f);
            const auto base_wisps = extract_by_kind_bb(base.alpha_billboards, 1.0f);
            ASSERT_EQ(base_scorch.size(), 1u);
            ASSERT_EQ(base_wisps.size(), 4u);

            const StormLightningAnchor frozen_anchor = anchor;
            struct ViewBox { float x0, x1, z0, z1; };
            const ViewBox views[] = {
                {26.0f, 50.0f, 20.0f, 44.0f},                                          // pan +X
                {15.0f, 39.0f, 20.0f, 44.0f},                                          // pan -X
                {20.0f, 44.0f, 25.0f, 49.0f},                                          // pan +Z
                {20.0f, 44.0f, 14.0f, 38.0f},                                          // pan -Z
                {anchor.sx - 6.0f, anchor.sx + 6.0f, anchor.sz - 6.0f, anchor.sz + 6.0f},   // zoom in (half_h halved)
                {anchor.sx - 24.0f, anchor.sx + 24.0f, anchor.sz - 24.0f, anchor.sz + 24.0f}, // zoom out (half_h doubled)
            };
            for (const ViewBox& vb : views) {
                VfxFrameData moved{};
                collect_storm_rain_vfx(vb.x0, vb.x1, vb.z0, vb.z1, 128.0f, 128.0f, 22.230f, 2, ret.flash, nullptr, moved, &ret, &anchor);
                ASSERT_EQ(anchor.valid, frozen_anchor.valid);
                ASSERT_EQ(anchor.has_target, frozen_anchor.has_target);
                ASSERT_EQ(anchor.strike_index, frozen_anchor.strike_index);
                ASSERT_EQ(anchor.strike_seed, frozen_anchor.strike_seed);
                ASSERT_NEAR(anchor.sx, frozen_anchor.sx, 0.0f);
                ASSERT_NEAR(anchor.sz, frozen_anchor.sz, 0.0f);
                ASSERT_NEAR(anchor.view_scale, frozen_anchor.view_scale, 0.0f);
                ASSERT_NEAR(anchor.bolt_h, frozen_anchor.bolt_h, 0.0f);
                ASSERT_NEAR(anchor.y_vis_top, frozen_anchor.y_vis_top, 0.0f);
                ASSERT_NEAR(anchor.fork_scale, frozen_anchor.fork_scale, 0.0f);
                ASSERT_EQ(moved.counts.lightning_strikes, 1u);
                ASSERT_TRUE(same_bytes(moved.lightning_beams, base.lightning_beams));
                ASSERT_TRUE(same_bytes(moved.additive_billboards, base.additive_billboards));
                ASSERT_TRUE(same_bytes(moved.additive_discs, base.additive_discs));
                ASSERT_TRUE(same_bytes(moved.glows, base.glows));
                ASSERT_TRUE(same_bytes(extract_by_kind_disc(moved.alpha_discs, 0.0f), base_scorch));
                ASSERT_TRUE(same_bytes(extract_by_kind_bb(moved.alpha_billboards, 1.0f), base_wisps));
            }
        }

        // 1b. Water-strike WaterRipple & ground_y anchoring invariance across pan and zoom
        {
            ants::sim::WorldState water_world{};
            water_world.width = 128u;
            water_world.height = 128u;
            water_world.cells.resize(128u * 128u);
            for (auto& cell : water_world.cells) {
                cell.terrain_type = ants::sim::TERRAIN_WATER;
                cell.surface_type = ants::sim::SurfaceType::Water;
            }
            StormLightningAnchor w_anchor{};
            VfxFrameData w_base{}, w_panned{};
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.230f, 2, ret.flash, &water_world, w_base, &ret, &w_anchor);
            ASSERT_TRUE(w_anchor.valid && w_anchor.has_target && w_anchor.landed_on_water);
            ASSERT_NEAR(w_anchor.ground_y, 0.006f, 1e-6f);
            ASSERT_EQ(w_base.ripples.size(), 1u);
            ASSERT_NEAR(w_base.ripples[0].x, w_anchor.sx, 1e-6f);
            ASSERT_NEAR(w_base.ripples[0].z, w_anchor.sz, 1e-6f);

            collect_storm_rain_vfx(27.0f, 39.0f, 16.0f, 40.0f, 128.0f, 128.0f, 22.230f, 2, ret.flash, &water_world, w_panned, &ret, &w_anchor);
            ASSERT_EQ(w_panned.counts.lightning_strikes, 1u);
            ASSERT_TRUE(same_bytes(w_panned.ripples, w_base.ripples));
            ASSERT_TRUE(same_bytes(w_panned.lightning_beams, w_base.lightning_beams));
        }

        // 2. Multi-stage timeline pan (primary peak 22.090 s -> return stroke 22.230 s -> scorch/wisp/ember tail 22.800 s)
        {
            StormLightningAnchor anchor{};
            VfxFrameData f_peak{}, f_ret{}, f_tail{};
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.090f, 2, peak.flash, nullptr, f_peak, &peak, &anchor);
            ASSERT_TRUE(anchor.valid && anchor.has_target);
            const float ax = anchor.sx;
            const float az = anchor.sz;
            ASSERT_EQ(f_peak.counts.lightning_strikes, 1u);
            ASSERT_GT(f_peak.lightning_beams.size(), 20u);

            // Pan east & south during return stroke
            collect_storm_rain_vfx(25.0f, 49.0f, 23.0f, 47.0f, 128.0f, 128.0f, 22.230f, 2, ret.flash, nullptr, f_ret, &ret, &anchor);
            ASSERT_NEAR(anchor.sx, ax, 0.0f);
            ASSERT_NEAR(anchor.sz, az, 0.0f);
            ASSERT_EQ(f_ret.counts.lightning_strikes, 1u);
            ASSERT_GT(f_ret.lightning_beams.size(), 20u);
            for (const VfxLightningBeam3D& bm : f_ret.lightning_beams) {
                ASSERT_NEAR(bm.strike_x, ax, 1e-6f);
                ASSERT_NEAR(bm.strike_z, az, 1e-6f);
            }
            for (const VfxGroundDisc3D& dc : f_ret.additive_discs) {
                ASSERT_NEAR(dc.x, ax, 1e-6f);
                ASSERT_NEAR(dc.z, az, 1e-6f);
            }
            ASSERT_EQ(f_ret.glows.size(), 1u);
            ASSERT_NEAR(f_ret.glows[0].glow.x, ax, 1e-6f);
            ASSERT_NEAR(f_ret.glows[0].glow.z, az, 1e-6f);

            // Pan west & south during scorch/ember/steam tail (bolt ended, residual crater/glow/wisps stay anchored)
            collect_storm_rain_vfx(16.0f, 40.0f, 26.0f, 50.0f, 128.0f, 128.0f, 22.800f, 2, tail.flash, nullptr, f_tail, &tail, &anchor);
            ASSERT_NEAR(anchor.sx, ax, 0.0f);
            ASSERT_NEAR(anchor.sz, az, 0.0f);
            ASSERT_EQ(f_tail.counts.lightning_strikes, 1u);
            ASSERT_TRUE(f_tail.lightning_beams.empty());
            const auto tail_scorch = extract_by_kind_disc(f_tail.alpha_discs, 0.0f);
            const auto tail_wisps = extract_by_kind_bb(f_tail.alpha_billboards, 1.0f);
            ASSERT_EQ(tail_scorch.size(), 1u);
            ASSERT_NEAR(tail_scorch[0].x, ax, 1e-6f);
            ASSERT_NEAR(tail_scorch[0].z, az, 1e-6f);
            ASSERT_EQ(f_tail.additive_discs.size(), 1u);
            ASSERT_NEAR(f_tail.additive_discs[0].x, ax, 1e-6f);
            ASSERT_NEAR(f_tail.additive_discs[0].z, az, 1e-6f);
            ASSERT_EQ(tail_wisps.size(), 4u);
            for (const VfxBillboard3D& w : tail_wisps) {
                ASSERT_LT(std::hypot(w.x - ax, w.z - az), 1.0f);
            }
            ASSERT_EQ(f_tail.glows.size(), 1u);
            ASSERT_NEAR(f_tail.glows[0].glow.x, ax, 1e-6f);
            ASSERT_NEAR(f_tail.glows[0].glow.z, az, 1e-6f);
        }

        // 3. Far minimap jump (+80 tiles) culls cleanly; oblique north-pan keeps sky bolt visible;
        //    panning back before 1.45 s restores the exact same anchored strike; mid-strike FoW loss hides it.
        {
            StormLightningAnchor anchor{};
            VfxFrameData f_spawn{}, f_north{}, f_far{}, f_back{};
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.090f, 2, peak.flash, nullptr, f_spawn, &peak, &anchor);
            ASSERT_TRUE(anchor.valid && anchor.has_target);
            const float ax = anchor.sx;
            const float az = anchor.sz;

            // Pan north so ground contact `az` is just south of `hi_z` while sky bolt (`az - bolt_h * kLift`) is still on screen
            const float hi_z_north = az - 4.0f;
            collect_storm_rain_vfx(ax - 12.0f, ax + 12.0f, hi_z_north - 24.0f, hi_z_north, 128.0f, 128.0f, 22.090f, 2, peak.flash, nullptr, f_north, &peak, &anchor);
            ASSERT_EQ(f_north.counts.lightning_strikes, 1u);
            ASSERT_TRUE(same_bytes(f_north.lightning_beams, f_spawn.lightning_beams));

            // Minimap jump +80 tiles away -> completely culled, anchor preserved
            collect_storm_rain_vfx(100.0f, 124.0f, 100.0f, 124.0f, 128.0f, 128.0f, 22.230f, 2, ret.flash, nullptr, f_far, &ret, &anchor);
            ASSERT_TRUE(anchor.valid && anchor.has_target);
            ASSERT_NEAR(anchor.sx, ax, 0.0f);
            ASSERT_NEAR(anchor.sz, az, 0.0f);
            ASSERT_EQ(f_far.counts.lightning_strikes, 0u);
            ASSERT_TRUE(f_far.lightning_beams.empty());
            ASSERT_TRUE(f_far.additive_billboards.empty());
            ASSERT_TRUE(f_far.additive_discs.empty());
            ASSERT_TRUE(f_far.glows.empty());
            ASSERT_TRUE(f_far.ripples.empty());
            ASSERT_TRUE(extract_by_kind_disc(f_far.alpha_discs, 0.0f).empty());
            ASSERT_TRUE(extract_by_kind_bb(f_far.alpha_billboards, 1.0f).empty());

            // Jump back before 1.45 s -> exact same anchored residual strike reappears
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.800f, 2, tail.flash, nullptr, f_back, &tail, &anchor);
            ASSERT_EQ(f_back.counts.lightning_strikes, 1u);
            ASSERT_EQ(f_back.glows.size(), 1u);
            ASSERT_NEAR(f_back.glows[0].glow.x, ax, 1e-6f);
            ASSERT_NEAR(f_back.glows[0].glow.z, az, 1e-6f);
            const auto back_scorch = extract_by_kind_disc(f_back.alpha_discs, 0.0f);
            ASSERT_EQ(back_scorch.size(), 1u);
            ASSERT_NEAR(back_scorch[0].x, ax, 1e-6f);
            ASSERT_NEAR(back_scorch[0].z, az, 1e-6f);

            // Strict FoW re-check on anchored tile: shrouding (ax, az) mid-strike suppresses all emission
            ants::sim::WorldState dyn_fog{};
            dyn_fog.width = 128u;
            dyn_fog.height = 128u;
            dyn_fog.fog_of_war_enabled = true;
            dyn_fog.fog_revealed.assign(128u * 128u, 1u);
            const size_t tile_idx = static_cast<size_t>(static_cast<int32_t>(std::floor(az))) * 128u +
                                    static_cast<size_t>(static_cast<int32_t>(std::floor(ax)));
            dyn_fog.fog_revealed[tile_idx] = 0u;
            VfxFrameData f_fow_hidden{};
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.230f, 2, ret.flash, &dyn_fog, f_fow_hidden, &ret, &anchor);
            ASSERT_EQ(f_fow_hidden.counts.lightning_strikes, 0u);
            ASSERT_TRUE(f_fow_hidden.lightning_beams.empty());
            ASSERT_TRUE(f_fow_hidden.glows.empty());
        }

        // 4. 100%-FoW spawn latches has_target=false (no mid-strike pop-in on pan), and idle/expired/next-strike reset cleanly
        {
            ants::sim::WorldState split_fog{};
            split_fog.width = 128u;
            split_fog.height = 128u;
            split_fog.fog_of_war_enabled = true;
            split_fog.fog_revealed.assign(128u * 128u, 0u);
            for (uint32_t y = 60u; y < 84u; ++y) {
                for (uint32_t x = 60u; x < 84u; ++x) {
                    split_fog.fog_revealed[static_cast<size_t>(y) * 128u + static_cast<size_t>(x)] = 1u;
                }
            }

            StormLightningAnchor anchor{};
            VfxFrameData f_shrouded{}, f_panned_revealed{};
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.090f, 2, peak.flash, &split_fog, f_shrouded, &peak, &anchor);
            ASSERT_TRUE(anchor.valid);
            ASSERT_FALSE(anchor.has_target);
            ASSERT_EQ(anchor.strike_index, peak.strike_index);
            ASSERT_EQ(anchor.strike_seed, peak.strike_seed);
            ASSERT_EQ(f_shrouded.counts.lightning_strikes, 0u);
            ASSERT_TRUE(f_shrouded.lightning_beams.empty());

            // Panning onto revealed terrain mid-strike MUST NOT spawn a late bolt
            collect_storm_rain_vfx(60.0f, 84.0f, 60.0f, 84.0f, 128.0f, 128.0f, 22.230f, 2, ret.flash, &split_fog, f_panned_revealed, &ret, &anchor);
            ASSERT_TRUE(anchor.valid);
            ASSERT_FALSE(anchor.has_target);
            ASSERT_EQ(f_panned_revealed.counts.lightning_strikes, 0u);
            ASSERT_TRUE(f_panned_revealed.lightning_beams.empty());
            ASSERT_TRUE(f_panned_revealed.glows.empty());

            // Idle frame clears the anchor
            VfxFrameData f_idle{};
            collect_storm_rain_vfx(60.0f, 84.0f, 60.0f, 84.0f, 128.0f, 128.0f, 1.200f, 2, idle.flash, &split_fog, f_idle, &idle, &anchor);
            ASSERT_FALSE(anchor.valid);
            ASSERT_FALSE(anchor.has_target);

            // Expired age (>= 1.45 s) and nullptr strike also clear an active anchor
            VfxFrameData f_active{}, f_expired{}, f_null{};
            collect_storm_rain_vfx(60.0f, 84.0f, 60.0f, 84.0f, 128.0f, 128.0f, 22.090f, 2, peak.flash, &split_fog, f_active, &peak, &anchor);
            ASSERT_TRUE(anchor.valid && anchor.has_target);
            StormLightningSample expired = peak;
            expired.strike_age_sec = 1.46f;
            collect_storm_rain_vfx(60.0f, 84.0f, 60.0f, 84.0f, 128.0f, 128.0f, 23.510f, 2, 0.0f, &split_fog, f_expired, &expired, &anchor);
            ASSERT_FALSE(anchor.valid);
            ASSERT_FALSE(anchor.has_target);
            ASSERT_EQ(f_expired.counts.lightning_strikes, 0u);

            collect_storm_rain_vfx(60.0f, 84.0f, 60.0f, 84.0f, 128.0f, 128.0f, 22.090f, 2, peak.flash, &split_fog, f_active, &peak, &anchor);
            ASSERT_TRUE(anchor.valid && anchor.has_target);
            collect_storm_rain_vfx(60.0f, 84.0f, 60.0f, 84.0f, 128.0f, 128.0f, 22.090f, 2, 0.0f, &split_fog, f_null, nullptr, &anchor);
            ASSERT_FALSE(anchor.valid);
            ASSERT_FALSE(anchor.has_target);

            // Next ground strike re-latches cleanly (even transitioning directly without an idle frame)
            StormLightningSample next_strike{};
            float next_t = 0.0f;
            for (int step = 250; step <= 900; ++step) {
                const float t = static_cast<float>(step) * 0.1f;
                const StormLightningSample cand = evaluate_storm_lightning(t, 42u);
                if (cand.is_ground_strike && cand.strike_index > peak.strike_index && cand.bolt_intensity > 0.5f) {
                    next_strike = cand;
                    next_t = t;
                    break;
                }
            }
            ASSERT_TRUE(next_strike.is_ground_strike);
            ASSERT_GT(next_strike.strike_index, peak.strike_index);

            // Seed anchor with old shrouded strike, then immediately step to next_strike over revealed [60, 84]
            collect_storm_rain_vfx(20.0f, 44.0f, 20.0f, 44.0f, 128.0f, 128.0f, 22.090f, 2, peak.flash, &split_fog, f_shrouded, &peak, &anchor);
            ASSERT_TRUE(anchor.valid && !anchor.has_target);
            VfxFrameData f_next{};
            collect_storm_rain_vfx(60.0f, 84.0f, 60.0f, 84.0f, 128.0f, 128.0f, next_t, 2, next_strike.flash, &split_fog, f_next, &next_strike, &anchor);
            ASSERT_TRUE(anchor.valid && anchor.has_target);
            ASSERT_EQ(anchor.strike_index, next_strike.strike_index);
            ASSERT_EQ(anchor.strike_seed, next_strike.strike_seed);
            ASSERT_GE(anchor.sx, 60.0f);
            ASSERT_LE(anchor.sx, 84.0f);
            ASSERT_GE(anchor.sz, 60.0f);
            ASSERT_LE(anchor.sz, 84.0f);
            ASSERT_EQ(f_next.counts.lightning_strikes, 1u);
            ASSERT_GT(f_next.lightning_beams.size(), 20u);
        }
    } TEST_END();

    TEST_CASE("Swimmer dive splash delays to 560ms surface impact and bridge build/remove emit directional ballistic VFX") {
        auto collect_one = [](const ants::app::SceneAnt& ant, const ants::sim::WorldState* fog = nullptr) {
            ants::app::SceneList sc{};
            sc.map_width = 32u;
            sc.map_height = 32u;
            sc.ants.push_back(ant);
            VfxFrameData out{};
            collect_vfx_frame(sc, fog, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, nullptr, nullptr, out, false);
            return out;
        };

        // 1. Dive splash stays silent during crouch/leap (120 ms, 500 ms) and bursts cleanly at surface break (620 ms).
        ants::app::SceneAnt diver{};
        diver.id = 51u;
        diver.type = ants::sim::AntType::Swimmer;
        diver.state = ants::sim::UnitState::DivingInWater;
        diver.facing = 4u;  // South (+Z)
        diver.draw_x = 12 * 32 + 16;
        diver.draw_y = 12 * 32 + 16;
        diver.clip_elapsed_ms = 120u;
        ASSERT_EQ(collect_one(diver).counts.dsplashes, 0u);
        diver.clip_elapsed_ms = 500u;
        ASSERT_EQ(collect_one(diver).counts.dsplashes, 0u);
        diver.clip_elapsed_ms = 620u;
        const VfxFrameData splash_vfx = collect_one(diver);
        ASSERT_EQ(splash_vfx.counts.dsplashes, 1u);
        ASSERT_GT(splash_vfx.alpha_billboards.size(), 8u);
        ASSERT_GT(splash_vfx.alpha_discs.size(), 0u);

        // 2. Build (forward throw onto bridge) vs Remove (scoop backward from bridge) on both land & water.
        auto mean_z = [](const VfxFrameData& f) {
            double s = 0.0;
            for (const auto& b : f.alpha_billboards) s += b.z;
            return f.alpha_billboards.empty() ? 0.0 : s / static_cast<double>(f.alpha_billboards.size());
        };
        ants::app::SceneAnt worker = diver;
        worker.facing = 4u;  // South (+Z): target bridge is at z = 13.5, behind swimmer is z < 12.5
        worker.state = ants::sim::UnitState::BuildingBridge;
        worker.is_swimming = false;
        worker.loco_clip = 1042u;  // asbbl301 (480 ms)
        worker.clip_elapsed_ms = 390u;  // late ballistic arc -> clods near target bridge ahead (+Z)
        const VfxFrameData build_land = collect_one(worker);
        ASSERT_GT(build_land.alpha_billboards.size(), 5u);
        ASSERT_EQ(build_land.counts.dsplashes, 0u);
        ASSERT_GT(mean_z(build_land), 13.15);

        worker.state = ants::sim::UnitState::DemolishingBridge;
        worker.loco_clip = 1032u;  // asdbl301 (480 ms)
        worker.clip_elapsed_ms = 390u;  // late scoop-back -> clods flying behind swimmer (-Z)
        const VfxFrameData rem_land = collect_one(worker);
        ASSERT_GT(rem_land.alpha_billboards.size(), 5u);
        ASSERT_LT(mean_z(rem_land), mean_z(build_land) - 0.55);

        // Water build/remove emits both water droplets + wet mud clods + surface ripple rings.
        worker.is_swimming = true;
        worker.state = ants::sim::UnitState::BuildingBridge;
        worker.loco_clip = 1041u;  // asbbw301 (500 ms)
        worker.clip_elapsed_ms = 420u;  // late ballistic arc -> clods/spray near bridge ahead (+Z)
        const VfxFrameData build_water = collect_one(worker);
        ASSERT_GT(build_water.alpha_billboards.size(), 8u);
        ASSERT_GT(build_water.alpha_discs.size(), 0u);
        ASSERT_GT(mean_z(build_water), 13.30);

        worker.state = ants::sim::UnitState::DemolishingBridge;
        worker.loco_clip = 1036u;  // asdbw301 (500 ms)
        const VfxFrameData rem_water = collect_one(worker);
        ASSERT_GT(rem_water.alpha_billboards.size(), 8u);
        ASSERT_GT(rem_water.alpha_discs.size(), 0u);
        ASSERT_LT(mean_z(rem_water), 12.50);
        ASSERT_LT(mean_z(rem_water), mean_z(build_water) - 0.85);

        // Strict Fog-of-War gating: shrouded map emits 0 bridge-work VFX.
        ants::sim::WorldState shrouded{};
        shrouded.width = 32u;
        shrouded.height = 32u;
        shrouded.fog_of_war_enabled = true;
        shrouded.fog_revealed.assign(32u * 32u, 0u);
        const VfxFrameData hidden_work = collect_one(worker, &shrouded);
        ASSERT_TRUE(hidden_work.alpha_billboards.empty());
        ASSERT_TRUE(hidden_work.alpha_discs.empty());
    } TEST_END();

    TEST_CASE("WebGL2 terrain detail LUT generator periodicity, variance, shader preprocessing, and Web Medium LOD0 policy") {
        // 1. Determinism and exact 256x256x3 RGBA8 layout
        const std::vector<uint8_t> lut_a = TerrainRenderer3D::build_detail_lut_256x3();
        const std::vector<uint8_t> lut_b = TerrainRenderer3D::build_detail_lut_256x3();
        constexpr int32_t kN = TerrainRenderer3D::kDetailLutSize;
        constexpr int32_t kLayers = TerrainRenderer3D::kDetailLutLayers;
        constexpr size_t kLayerBytes = static_cast<size_t>(kN) * static_cast<size_t>(kN) * 4u;
        ASSERT_EQ(lut_a.size(), kLayerBytes * static_cast<size_t>(kLayers));
        ASSERT_TRUE(lut_a == lut_b);

        // 2. Non-trivial variance and seamless wrap continuity (0 vs 255) across all 3 layers & 4 channels
        for (int32_t layer = 0; layer < kLayers; ++layer) {
            const size_t base = static_cast<size_t>(layer) * kLayerBytes;
            for (int32_t ch = 0; ch < 4; ++ch) {
                uint8_t min_v = 255u, max_v = 0u;
                double sum = 0.0, sum_sq = 0.0;
                for (int32_t y = 0; y < kN; ++y) {
                    for (int32_t x = 0; x < kN; ++x) {
                        const uint8_t v = lut_a[base + (static_cast<size_t>(y) * static_cast<size_t>(kN) + static_cast<size_t>(x)) * 4u + static_cast<size_t>(ch)];
                        min_v = std::min(min_v, v);
                        max_v = std::max(max_v, v);
                        sum += static_cast<double>(v);
                        sum_sq += static_cast<double>(v) * static_cast<double>(v);
                    }
                }
                const double n_px = static_cast<double>(kN * kN);
                const double mean = sum / n_px;
                const double var = (sum_sq / n_px) - mean * mean;
                ASSERT_GT(static_cast<int>(max_v) - static_cast<int>(min_v), 80);
                ASSERT_GT(var, 40.0);

                // Mean absolute difference across periodic wrap seam (0 vs 255) must match smooth interior steps
                double seam_x = 0.0, seam_y = 0.0, mid_x = 0.0, mid_y = 0.0;
                for (int32_t i = 0; i < kN; ++i) {
                    const uint8_t x0 = lut_a[base + (static_cast<size_t>(i) * static_cast<size_t>(kN) + 0u) * 4u + static_cast<size_t>(ch)];
                    const uint8_t x1 = lut_a[base + (static_cast<size_t>(i) * static_cast<size_t>(kN) + static_cast<size_t>(kN - 1)) * 4u + static_cast<size_t>(ch)];
                    const uint8_t xm0 = lut_a[base + (static_cast<size_t>(i) * static_cast<size_t>(kN) + static_cast<size_t>(kN / 2 - 1)) * 4u + static_cast<size_t>(ch)];
                    const uint8_t xm1 = lut_a[base + (static_cast<size_t>(i) * static_cast<size_t>(kN) + static_cast<size_t>(kN / 2)) * 4u + static_cast<size_t>(ch)];
                    const uint8_t y0 = lut_a[base + (0u * static_cast<size_t>(kN) + static_cast<size_t>(i)) * 4u + static_cast<size_t>(ch)];
                    const uint8_t y1 = lut_a[base + (static_cast<size_t>(kN - 1) * static_cast<size_t>(kN) + static_cast<size_t>(i)) * 4u + static_cast<size_t>(ch)];
                    const uint8_t ym0 = lut_a[base + (static_cast<size_t>(kN / 2 - 1) * static_cast<size_t>(kN) + static_cast<size_t>(i)) * 4u + static_cast<size_t>(ch)];
                    const uint8_t ym1 = lut_a[base + (static_cast<size_t>(kN / 2) * static_cast<size_t>(kN) + static_cast<size_t>(i)) * 4u + static_cast<size_t>(ch)];
                    seam_x += std::abs(static_cast<int>(x0) - static_cast<int>(x1));
                    seam_y += std::abs(static_cast<int>(y0) - static_cast<int>(y1));
                    mid_x += std::abs(static_cast<int>(xm0) - static_cast<int>(xm1));
                    mid_y += std::abs(static_cast<int>(ym0) - static_cast<int>(ym1));
                }
                const double avg_sx = seam_x / static_cast<double>(kN);
                const double avg_sy = seam_y / static_cast<double>(kN);
                const double avg_mx = mid_x / static_cast<double>(kN);
                const double avg_my = mid_y / static_cast<double>(kN);
                ASSERT_LT(avg_sx, std::max(avg_mx * 1.85 + 3.0, 26.0));
                ASSERT_LT(avg_sy, std::max(avg_my * 1.85 + 3.0, 26.0));
            }
        }

        // 3. WebGL2 300 ES preprocessed terrain shaders declare precision highp sampler2DArray & u_detailLut;
        //    Desktop 330 Core does not define ANTS_WEBGL.
        const char* terrain_sources[2] = {
            TerrainRenderer3D::ground_fs_source(),
            TerrainRenderer3D::pond_bank_fs_source(),
        };
        for (const char* src : terrain_sources) {
            ASSERT_TRUE(src != nullptr);
            const std::string desktop = preprocess_glsl(src, ShaderStage::Fragment, false, "#define TERRAIN_PASS_LAND 1\n");
            const std::string webgl2 = preprocess_glsl(src, ShaderStage::Fragment, true, "#define TERRAIN_PASS_LAND 1\n");
            ASSERT_TRUE(desktop.find("#version 330 core") == 0u);
            ASSERT_TRUE(desktop.find("#define ANTS_WEBGL 1") == std::string::npos);
            ASSERT_TRUE(webgl2.find("#version 300 es") == 0u);
            ASSERT_TRUE(webgl2.find("precision highp sampler2DArray;") != std::string::npos);
            ASSERT_TRUE(webgl2.find("#define ANTS_WEBGL 1") != std::string::npos);
            ASSERT_TRUE(webgl2.find("uniform sampler2DArray u_detailLut;") != std::string::npos);
        }

        // 4. Desktop Web Medium unlocks close-up LOD0 at zoom >= 0.55; Low & Mobile Medium keep LOD1.
        ASSERT_EQ(UnitsRenderer3D::web_lod_for(0.80f, 0, false), 1u);
        ASSERT_EQ(UnitsRenderer3D::web_lod_for(0.80f, 1, true), 1u);
        ASSERT_EQ(UnitsRenderer3D::web_lod_for(0.54f, 1, false), 1u);
        ASSERT_EQ(UnitsRenderer3D::web_lod_for(0.55f, 1, false), 0u);
        ASSERT_EQ(UnitsRenderer3D::web_lod_for(0.52f, 2, false), 0u);
        ASSERT_EQ(UnitsRenderer3D::web_lod_for(0.51f, 2, false), 1u);
    } TEST_END();

    TEST_CASE("WebGL2 Track A + Track B: FXAA Low blit policy, PBR/terrain shader preprocessing, and baked land VRAM budget") {
        // 1. WebGL2 Low uses hardware linear blit (FXAA off); Medium/High/Ultra keep FXAA when scene_fbo_ is active.
        ASSERT_TRUE(!Renderer3D::web_use_fxaa_for(GraphicsQuality::Low));
        ASSERT_TRUE(Renderer3D::web_use_fxaa_for(GraphicsQuality::Medium));
        ASSERT_TRUE(Renderer3D::web_use_fxaa_for(GraphicsQuality::High));
        ASSERT_TRUE(Renderer3D::web_use_fxaa_for(GraphicsQuality::Ultra));

        // 1b. Desktop Web High & Ultra respect native viewport resolution (pixel budget == 0);
        //     Low/Medium and Mobile budgets remain capped.
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Low, false), 1000000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Medium, false), 1500000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::High, false), 0);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Ultra, false), 0);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Low, true), 750000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Medium, true), 1000000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::High, true), 1600000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Ultra, true), 0);

        // 1c. Live-switchable WebGL2 MSAA renderbuffer policy:
        //     Desktop High -> 2x regardless of resolution;
        //     Desktop Ultra <= 1080p standard maps -> 4x (clamped to GL_MAX_SAMPLES),
        //     > 1080p (1440p/4K) or >= 20 chunk slots -> 2x; Low/Medium/Mobile -> 0.
        constexpr int64_t k1080p = 1920ll * 1080ll;
        constexpr int64_t k1440p = 2560ll * 1440ll;
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::Low, false, k1080p, 4, 9), 0);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::Medium, false, k1080p, 4, 9), 0);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::High, false, k1080p, 4, 9), 2);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::Ultra, false, k1080p, 4, 9), 4);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::High, false, k1080p, 2, 9), 2);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::High, false, k1080p, 1, 9), 0);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::High, false, k1440p, 4, 9), 2);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::Ultra, false, k1440p, 4, 9), 2);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::High, false, k1080p, 4, 20), 2);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::Ultra, false, k1080p, 4, 20), 2);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::High, true, k1080p, 4, 9), 0);
        ASSERT_EQ(Renderer3D::web_msaa_samples_for(GraphicsQuality::Ultra, true, k1080p, 4, 9), 0);
        ASSERT_EQ(Renderer3D::web_msaa_fbo_vram_bytes(1920, 1080, 2), 1920ull * 1080ull * (2ull * 8ull + 4ull));
        ASSERT_EQ(Renderer3D::web_msaa_fbo_vram_bytes(1920, 1080, 4), 1920ull * 1080ull * (4ull * 8ull + 4ull));

        // 2. WebGL2 pre-baked chunk land texture array VRAM (512x512x28 RGBA8 + mipmaps = 37.33 MiB)
        //    and combined terrain chunk arrays remain well under the 256 MiB WebGL2 budget.
        ASSERT_EQ(TerrainRenderer3D::kBakedLandTexSize, 512);
        ASSERT_EQ(TerrainRenderer3D::web_baked_land_vram_bytes(0), 0ull);
        const uint64_t baked_bytes = TerrainRenderer3D::web_baked_land_vram_bytes(TerrainRenderer3D::kMaxWebSlots);
        const uint64_t baked_base = static_cast<uint64_t>(TerrainRenderer3D::kMaxWebSlots) *
                                    static_cast<uint64_t>(TerrainRenderer3D::kBakedLandTexSize) *
                                    static_cast<uint64_t>(TerrainRenderer3D::kBakedLandTexSize) * 4ull;
        const uint64_t expected_baked = (baked_base * 4ull) / 3ull;
        ASSERT_EQ(baked_bytes, expected_baked);
        const uint64_t mask_bytes = static_cast<uint64_t>(TerrainRenderer3D::kMaxWebSlots) *
                                    static_cast<uint64_t>(TerrainRenderer3D::kChunkTexSize) *
                                    static_cast<uint64_t>(TerrainRenderer3D::kChunkTexSize) * 4ull;
        ASSERT_LT(baked_bytes + mask_bytes, 128ull * 1024ull * 1024ull);

        // 3. Terrain land & bake shader preprocessing: Desktop 330 Core does not define ANTS_WEBGL;
        //    WebGL2 300 ES defines ANTS_WEBGL, uses u_bakedLandArray, and gates micro-detail fwidth+noise to u_quality >= 2.
        const std::string desktop_land = preprocess_glsl(
            TerrainRenderer3D::ground_fs_source(), ShaderStage::Fragment, false, "#define TERRAIN_PASS_LAND 1\n");
        const std::string webgl_land = preprocess_glsl(
            TerrainRenderer3D::ground_fs_source(), ShaderStage::Fragment, true, "#define TERRAIN_PASS_LAND 1\n");
        ASSERT_TRUE(desktop_land.find("#version 330 core") == 0u);
        ASSERT_TRUE(desktop_land.find("#define ANTS_WEBGL 1") == std::string::npos);
        ASSERT_TRUE(webgl_land.find("#version 300 es") == 0u);
        ASSERT_TRUE(webgl_land.find("#define ANTS_WEBGL 1") != std::string::npos);
        ASSERT_TRUE(webgl_land.find("uniform sampler2DArray u_bakedLandArray;") != std::string::npos);
        ASSERT_TRUE(webgl_land.find("texture(u_bakedLandArray,") != std::string::npos);
        const size_t baked_pos = webgl_land.find("texture(u_bakedLandArray,");
        ASSERT_TRUE(baked_pos != std::string::npos);
        const size_t q2_pos = webgl_land.find("if (u_quality >= 1)", baked_pos);
        const size_t detail_lut_pos = webgl_land.find("texture(u_detailLut, vec3(p * 0.42, 0.0))", baked_pos);
        const size_t micro_pos = webgl_land.find("tgNoise(p * 14.5)", baked_pos);
        const size_t desktop_branch_pos = webgl_land.find("#else", baked_pos);
        ASSERT_TRUE(q2_pos != std::string::npos);
        ASSERT_TRUE(detail_lut_pos != std::string::npos);
        ASSERT_TRUE(micro_pos != std::string::npos);
        ASSERT_TRUE(desktop_branch_pos != std::string::npos);
        ASSERT_TRUE(q2_pos < detail_lut_pos);
        ASSERT_TRUE(detail_lut_pos < desktop_branch_pos);
        ASSERT_TRUE(q2_pos < micro_pos);

        ASSERT_TRUE(TerrainRenderer3D::mask_quad_vs_source() != nullptr);
        ASSERT_TRUE(TerrainRenderer3D::land_bake_fs_source() != nullptr);
        const std::string webgl_bake = preprocess_glsl(
            TerrainRenderer3D::land_bake_fs_source(), ShaderStage::Fragment, true);
        ASSERT_TRUE(webgl_bake.find("#version 300 es") == 0u);
        ASSERT_TRUE(webgl_bake.find("precision highp sampler2DArray;") != std::string::npos);
        ASSERT_TRUE(webgl_bake.find("uniform sampler2DArray u_maskArray;") != std::string::npos);
        ASSERT_TRUE(webgl_bake.find("uniform sampler2DArray u_detailLut;") != std::string::npos);

        // 4. PBR & FXAA shader preprocessing: WebGL2 300 ES defines ANTS_WEBGL, mediump macros, and fast FXAA path;
        //    Desktop 330 Core leaves ANTS_WEBGL undefined.
        const std::string desktop_pbr = preprocess_glsl(Renderer3D::pbr_fs_source(), ShaderStage::Fragment, false);
        const std::string webgl_pbr = preprocess_glsl(Renderer3D::pbr_fs_source(), ShaderStage::Fragment, true);
        ASSERT_TRUE(desktop_pbr.find("#define ANTS_WEBGL 1") == std::string::npos);
        ASSERT_TRUE(webgl_pbr.find("#define ANTS_WEBGL 1") != std::string::npos);
        ASSERT_TRUE(webgl_pbr.find("bool doProcNoise = false;") != std::string::npos);
        ASSERT_TRUE(webgl_pbr.find("#define PBR_MP mediump") != std::string::npos);
        // Mobile ants use the caster map's spacing, including the single-map fallback.
        ASSERT_TRUE(webgl_pbr.find("#if defined(ANTS_WEBGL)\n    if (u_mobileAntReceiver)") != std::string::npos);
        ASSERT_TRUE(webgl_pbr.find("highp float casterTexel = u_useShadowDynMap != 0") != std::string::npos);
        ASSERT_TRUE(webgl_pbr.find("? shadowTexelWorld(u_dynLightViewProj, u_shadowDynTexel)") != std::string::npos);
        ASSERT_TRUE(webgl_pbr.find(": shadowTexelWorld(u_lightViewProj, u_shadowTexel)") != std::string::npos);
        ASSERT_TRUE(webgl_pbr.find("wp += N * min(0.012, casterTexel *") != std::string::npos);
        for (const auto* shader : {&desktop_pbr, &webgl_pbr}) {
            ASSERT_TRUE(shader->find("samplePbrShadow(v_worldPos, receiverNormal, u_keyDir)") != std::string::npos);
            // #504 follow-up: texel-scaled world-space normal offset before projection plus a
            // terminator fade, so rounded food corners do not step along triangle edges.
            ASSERT_TRUE(shader->find("filteredShadowNormal(wp, N, cosLight, u_quality >= 2, u_shadowSkip)") != std::string::npos);
            ASSERT_TRUE(shader->find("shadowReceiver(u_lightViewProj, wp, n, cosLight, u_shadowTexel, wide, skip)") !=
                        std::string::npos);
            ASSERT_TRUE(shader->find("uniform float u_shadowSkip;") != std::string::npos);
            ASSERT_TRUE(shader->find("0.5 * skip * length(row2)") != std::string::npos);
            ASSERT_TRUE(shader->find("u_shadowSoftness >") == std::string::npos);
            ASSERT_TRUE(shader->find("highp float texelWorld = shadowTexelWorld(lightVP, texel);") != std::string::npos);
            ASSERT_TRUE(shader->find("(kernelTexels + 1.5) * grazing") != std::string::npos);
            ASSERT_TRUE(shader->find("smoothstep(0.02, 0.22, cosLight)") != std::string::npos);
            ASSERT_TRUE(shader->find("u_lightViewProj * vec4(wp + N *") == std::string::npos);
            ASSERT_TRUE(shader->find("float pxWorld = length(fwidth(v_worldPos));") != std::string::npos);
            ASSERT_TRUE(shader->find("pbrBand(105.0, pxWorld)") != std::string::npos);
        }
        ASSERT_TRUE(webgl_pbr.find("shadowReceiver(u_dynLightViewProj, wp, n, cosLight, u_shadowDynTexel, wide, skip)") !=
                    std::string::npos);
        ASSERT_TRUE(webgl_land.find("dynProj = shadowProject(u_dynLightViewProj, wp)") != std::string::npos);
        for (const auto* shader : {&webgl_land, &webgl_pbr}) {
            ASSERT_TRUE(shader->find("uniform highp mat4 u_dynLightViewProj;") != std::string::npos);
            ASSERT_TRUE(shader->find("u_shadowDynTexel != u_shadowTexel") == std::string::npos);
        }
        // Ground and bake noise is band-limited at half a cycle per pixel (or bake texel).
        for (const auto* shader : {&desktop_land, &webgl_land}) {
            ASSERT_TRUE(shader->find("return 1.0 - smoothstep(0.25, 0.5, freq * fw);") != std::string::npos);
            ASSERT_TRUE(shader->find("highp float sampleTileShadow(highp vec3 wp)") != std::string::npos);
            ASSERT_TRUE(shader->find("mediump float sh = sampleTileShadow") == std::string::npos);
        }
        ASSERT_TRUE(desktop_land.find("float aaFine = tgBand(14.5, fw);") != std::string::npos);
        ASSERT_TRUE(desktop_land.find("float aaSpark = tgBand(62.0, fw);") != std::string::npos);
        ASSERT_TRUE(desktop_land.find("1.0 - smoothstep(0.025, 0.095, fw);\n    float aaPeb") == std::string::npos);
        ASSERT_TRUE(webgl_land.find("mediump float micro = mix(0.5, tgNoise(p * 14.5), aaMicro);") !=
                    std::string::npos);
        ASSERT_TRUE(webgl_bake.find("float bakeFw = max(length(fwidth(wp)), 1e-4);") != std::string::npos);
        ASSERT_TRUE(webgl_bake.find("mix(0.5, lbNoise(p * 14.5), lbBand(14.5, bakeFw))") != std::string::npos);
        ASSERT_TRUE(webgl_bake.find("lbBand(19.0, bakeFw)") != std::string::npos);
        for (const auto* shader : {&desktop_land, &desktop_pbr, &webgl_land, &webgl_pbr}) {
            ASSERT_TRUE(shader->find("highp vec2 w0 = 2.0 - f;") != std::string::npos);
            ASSERT_TRUE(shader->find("highp vec2 w0 = 3.0 - 2.0 * f;") != std::string::npos);
            ASSERT_TRUE(shader->find("highp vec2 b = uv + (0.5 - f) * texel;") != std::string::npos);
            ASSERT_TRUE(shader->find("highp float shadowBias(highp float cosLight,") != std::string::npos);
            ASSERT_TRUE(shader->find("highp float shadowPcf3(highp sampler2DShadow depthMap,") != std::string::npos);
            ASSERT_TRUE(shader->find("return filteredShadow(proj,") != std::string::npos);
            ASSERT_TRUE(shader->find("shadowBias(cosLight, u_shadowTexel,") != std::string::npos);
            ASSERT_TRUE(shader->find("shadowBias(cosLight, u_shadowDynTexel,") != std::string::npos);
        }
        for (const auto* shader : {&webgl_land, &webgl_pbr}) {
            ASSERT_TRUE(shader->find("precision highp sampler2DShadow;") != std::string::npos);
            ASSERT_TRUE(shader->find("uniform sampler2DShadow u_shadowDynMap;") != std::string::npos);
            ASSERT_TRUE(shader->find("shadowPcf5(u_shadowDynMap, dynProj.xy, zDyn, u_shadowDynTexel)") != std::string::npos);
            ASSERT_TRUE(shader->find("w0.x * w0.y * texture(depthMap,") != std::string::npos);
            ASSERT_TRUE(shader->find("return vis * (1.0 / 9.0);") != std::string::npos);
            ASSERT_TRUE(shader->find("return vis * (1.0 / 64.0);") != std::string::npos);
            ASSERT_TRUE(shader->find("shadowPcf3(u_shadowMap, proj.xy, z, u_shadowTexel)") != std::string::npos);
            ASSERT_TRUE(shader->find("shadowPcf5(u_shadowMap, proj.xy, z, u_shadowTexel)") != std::string::npos);
            ASSERT_TRUE(shader->find("shadowPcf3(u_shadowDynMap, dynProj.xy, zDyn, u_shadowDynTexel)") != std::string::npos);
            ASSERT_TRUE(shader->find("vec2( 0.65,  0.25) * ds") == std::string::npos);
            ASSERT_TRUE(shader->find("return min(staticSh, dynSh);") != std::string::npos);
        }
        // Phase 2 WebGL2 Early-Z depth prepass shader preprocessing (Desktop 330 Core leaves ANTS_WEBGL undefined)
        const std::string desktop_sh_vs = preprocess_glsl(Renderer3D::shadow_vs_source(), ShaderStage::Vertex, false);
        const std::string webgl_sh_vs = preprocess_glsl(Renderer3D::shadow_vs_source(), ShaderStage::Vertex, true);
        const std::string desktop_sh_fs = preprocess_glsl(Renderer3D::shadow_fs_source(), ShaderStage::Fragment, false);
        const std::string webgl_sh_fs = preprocess_glsl(Renderer3D::shadow_fs_source(), ShaderStage::Fragment, true);
        ASSERT_TRUE(desktop_sh_vs.find("#define ANTS_WEBGL 1") == std::string::npos);
        ASSERT_TRUE(desktop_sh_fs.find("#define ANTS_WEBGL 1") == std::string::npos);
        ASSERT_TRUE(webgl_sh_vs.find("#define ANTS_WEBGL 1") != std::string::npos);
        ASSERT_TRUE(webgl_sh_vs.find("uniform int u_prepassMode;") != std::string::npos);
        ASSERT_TRUE(webgl_sh_fs.find("#define ANTS_WEBGL 1") != std::string::npos);
        ASSERT_TRUE(webgl_sh_fs.find("if (u_prepassMode != 0)") != std::string::npos);
        ASSERT_TRUE(webgl_sh_fs.find("u_fogEnabled != 0 && v_fogExempt <= 0.05") != std::string::npos);
        for (const auto* pbr : {&desktop_pbr, &webgl_pbr}) {
            ASSERT_TRUE(pbr->find("v_fogExempt < 0.95") != std::string::npos);
            ASSERT_TRUE(pbr->find("if (v_fogExempt <= 0.05)") != std::string::npos);
            ASSERT_TRUE(pbr->find("if (fogSt.x < 0.005) discard;") != std::string::npos);
            ASSERT_TRUE(pbr->find("(v_fogExempt - 0.25) / 0.50") != std::string::npos);
            ASSERT_TRUE(pbr->find("float effRaw = max(rawFog, smoothRaw);") != std::string::npos);
            ASSERT_TRUE(pbr->find("smoothstep(0.04, 0.44, effRaw)") != std::string::npos);
            ASSERT_TRUE(pbr->find("smoothstep(0.56, 0.92, effRaw)") != std::string::npos);
            ASSERT_TRUE(pbr->find("mix(0.64, 1.0, localExplored)") != std::string::npos);
            ASSERT_TRUE(pbr->find("objActive <= 0.001 ? 0.0 : mix(objActive * 0.22, 1.0, localActive);") != std::string::npos);
        }

        const std::string desktop_fxaa = preprocess_glsl(Renderer3D::fxaa_fs_source(), ShaderStage::Fragment, false);
        const std::string webgl_fxaa = preprocess_glsl(Renderer3D::fxaa_fs_source(), ShaderStage::Fragment, true);
        ASSERT_TRUE(desktop_fxaa.find("#define ANTS_WEBGL 1") == std::string::npos);
        ASSERT_TRUE(webgl_fxaa.find("#define ANTS_WEBGL 1") != std::string::npos);
        ASSERT_TRUE(webgl_fxaa.find("#define FXAA_MP mediump") != std::string::npos);
        ASSERT_TRUE(webgl_fxaa.find("fragColor = vec4(rgbA, 1.0);") != std::string::npos);
    } TEST_END();

    TEST_CASE("WebGL2 scene_fbo_ target scaling (Auto budgets, explicit presets, 1:1 native clamp, Desktop timer no-op)") {
        // Auto mode on 2560x1440 full canvas (map viewport 2000x1400 = 2.8M px):
        // Desktop Low (1.0M) and Medium (1.5M) downscale scene_fbo_; Desktop High & Ultra (0) render 1:1 native.
        const auto auto_low = Renderer3D::compute_web_scene_fbo_target(2000, 1400, 2560, 1440, GraphicsQuality::Low, false, 0, 0);
        const auto auto_med = Renderer3D::compute_web_scene_fbo_target(2000, 1400, 2560, 1440, GraphicsQuality::Medium, false, 0, 0);
        const auto auto_hi  = Renderer3D::compute_web_scene_fbo_target(2000, 1400, 2560, 1440, GraphicsQuality::High, false, 0, 0);
        const auto auto_ult = Renderer3D::compute_web_scene_fbo_target(2000, 1400, 2560, 1440, GraphicsQuality::Ultra, false, 0, 0);
        const auto auto_mob_hi = Renderer3D::compute_web_scene_fbo_target(2000, 1400, 2560, 1440, GraphicsQuality::High, true, 0, 0);
        ASSERT_TRUE(auto_low.use_fbo && auto_low.width < 2000 && auto_low.height < 1400);
        ASSERT_TRUE(auto_med.use_fbo && auto_med.width > auto_low.width && auto_med.width < 2000);
        ASSERT_TRUE(!auto_hi.use_fbo && auto_hi.width == 2000 && auto_hi.height == 1400);
        ASSERT_TRUE(!auto_ult.use_fbo && auto_ult.width == 2000 && auto_ult.height == 1400);
        ASSERT_TRUE(auto_mob_hi.use_fbo && auto_mob_hi.width < 2000 && auto_mob_hi.height < 1400);

        // Explicit 720p (1280x720) on 1080p canvas (1920x1080, map vp 1500x1000) scales by 720/1080 = 2/3 -> 1000x667.
        const auto exp_720 = Renderer3D::compute_web_scene_fbo_target(1500, 1000, 1920, 1080, GraphicsQuality::Ultra, false, 1280, 720);
        ASSERT_TRUE(exp_720.use_fbo);
        ASSERT_EQ(exp_720.width, 1000);
        ASSERT_EQ(exp_720.height, 667);

        // Explicit preset >= canvas box (1080p or 1440p or 4K on a 1920x1080 canvas) clamps cleanly to 1:1 native!
        const auto exp_1080 = Renderer3D::compute_web_scene_fbo_target(1500, 1000, 1920, 1080, GraphicsQuality::Low, false, 1920, 1080);
        const auto exp_1440 = Renderer3D::compute_web_scene_fbo_target(1500, 1000, 1920, 1080, GraphicsQuality::Low, false, 2560, 1440);
        const auto exp_4k   = Renderer3D::compute_web_scene_fbo_target(1500, 1000, 1920, 1080, GraphicsQuality::Low, false, 3840, 2160);
        ASSERT_TRUE(!exp_1080.use_fbo && exp_1080.width == 1500 && exp_1080.height == 1000);
        ASSERT_TRUE(!exp_1440.use_fbo && exp_1440.width == 1500 && exp_1440.height == 1000);
        ASSERT_TRUE(!exp_4k.use_fbo && exp_4k.width == 1500 && exp_4k.height == 1000);

        // Desktop Native WebGpuTimerRing is a zero-cost no-op (never reports supported/valid).
        WebGpuTimerRing timer;
        timer.init();
        timer.begin_frame();
        {
            WebGpuPassScope s(timer, WebGpuPass::Ground);
        }
        timer.end_frame();
        ASSERT_TRUE(!timer.timings().supported);
        ASSERT_TRUE(!timer.timings().valid);
        timer.shutdown();
    } TEST_END();
}

void run_gl_tests(const std::string& models_dir, const std::string& dump_dir) {
    using namespace ants::app::render3d;

    ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO), 0);

    ants::assets::AssetArchive archive;
    ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));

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
    // GL Test 2: Natural Tall-Object Depth Occlusion (can1 blocks ant behind it, 0 GL errors, 0 fog leaks)
    // ------------------------------------------------------------------------
    TEST_CASE("Tall 3D prop (can1) naturally depth-occludes ant behind it with 0 GL errors and 0 fog leaks") {
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        for (int t = 0; t < 5; ++t) sim.tick();

        renderer.set_level(level);
        int32_t prop_c = 0, prop_r = 0;
        std::string prop_name;
        ASSERT_TRUE(find_item_anchor(level, {"can1"}, prop_c, prop_r, prop_name));

        ants::sim::WorldState base_snap = sim.get_world_state();
        base_snap.ants.clear();
        const int32_t cx_px = (prop_c + 2) * 32 + 16;
        const int32_t cy_px = (prop_r + 2) * 32 + 8;

        // Ant positioned strictly behind the Critter Cola can body
        auto back_green = make_ant(9501u, 0u, ants::sim::AntType::Combat, prop_c + 2, prop_r + 1, ants::sim::UnitState::Idle, 2u);
        back_green.px = (prop_c + 2) * 32 + 12;
        back_green.py = (prop_r + 1) * 32 + 28;

        // Identical ant positioned in clear view beside/in front of the can for baseline footprint comparison
        auto front_green = make_ant(9502u, 0u, ants::sim::AntType::Combat, prop_c + 1, prop_r + 3, ants::sim::UnitState::Idle, 2u);
        front_green.px = (prop_c + 1) * 32 + 6;
        front_green.py = (prop_r + 3) * 32 + 16;

        renderer.camera().set_zoom(2.0f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
        renderer.camera().center_on(cx_px, cy_px, level.width, level.height);
        renderer.pin_animation_clock(900u);

        int32_t out_w = 0, out_h = 0;
        renderer.get_output_size(out_w, out_h);

        auto render_snap = [&](const ants::sim::WorldState& st_world, const std::string& shot_name,
                               std::vector<uint8_t>& out_rgba, Render3DStats& out_stats) {
            renderer.begin_frame();
            renderer.render_world(st_world, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, st_world, renderer.camera());
            if (!dump_dir.empty() && !shot_name.empty()) {
                renderer.request_screenshot(dump_dir + "/" + shot_name);
            }
            out_rgba.assign(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u, 0u);
            ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_rgba.data(), out_w * 4));
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            out_stats = renderer.renderer_3d()->last_stats();
        };

        ants::sim::WorldState behind_snap = base_snap;
        behind_snap.ants.push_back(back_green);

        ants::sim::WorldState front_snap = base_snap;
        front_snap.ants.push_back(front_green);

        std::vector<uint8_t> px_empty, px_behind, px_front;
        Render3DStats st_empty{}, st_behind{}, st_front{};
        render_snap(base_snap,   "",                          px_empty,  st_empty);
        render_snap(behind_snap, "occlusion_natural_can.png", px_behind, st_behind);
        render_snap(front_snap,  "",                          px_front,  st_front);

        const size_t diff_behind = count_diff_pixels(px_behind, px_empty, out_w, out_h, 12);
        const size_t diff_front  = count_diff_pixels(px_front,  px_empty, out_w, out_h, 12);
        std::cout << "\n    [NATURAL DEPTH OCCLUSION on " << prop_name << " @(" << prop_c << "," << prop_r << ")] "
                  << "behind_ants=" << st_behind.ant_instances
                  << " diff(behind,empty)=" << diff_behind
                  << " diff(front,empty)=" << diff_front << "\n    ";

        // The pinned background includes ambient anthill ants in the same instance buffer.
        ASSERT_EQ(st_behind.ant_instances, st_empty.ant_instances + 1u);
        ASSERT_EQ(st_front.ant_instances, st_empty.ant_instances + 1u);
        ASSERT_GT(diff_front, 300u);
        ASSERT_LT(diff_behind, diff_front / 4u);

        // Fog-of-War fairness check: shrouded enemy ants (behind & in front of can1) MUST emit 0 instances and 0 pixel leaks!
        ants::sim::WorldState fog_empty = base_snap;
        fog_empty.fog_of_war_enabled = true;
        fog_empty.fog_revealed.assign(static_cast<size_t>(level.width) * level.height, 0u);

        ants::sim::WorldState fog_enemy = fog_empty;
        auto back_enemy = back_green;
        back_enemy.id = 9503u;
        back_enemy.player_id = 2u;
        auto front_enemy = front_green;
        front_enemy.id = 9504u;
        front_enemy.player_id = 2u;
        fog_enemy.ants.push_back(back_enemy);
        fog_enemy.ants.push_back(front_enemy);

        std::vector<uint8_t> px_fog_empty, px_fog_enemy;
        Render3DStats st_fog_empty{}, st_fog_enemy{};
        render_snap(fog_empty, "", px_fog_empty, st_fog_empty);
        render_snap(fog_enemy, "", px_fog_enemy, st_fog_enemy);
        ASSERT_EQ(st_fog_enemy.ant_instances, st_fog_empty.ant_instances);
        ASSERT_EQ(count_diff_pixels(px_fog_enemy, px_fog_empty, out_w, out_h, 1), 0u);
    } TEST_END();

    TEST_CASE("A lone waving anthill refreshes desktop shadows every frame and caches an unchanged clock") {
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/MEDIUM.LVL"));
        level = level.for_roster(1u);
        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        auto& grid = sim.grid_mut();
        for (uint32_t y = 0u; y < grid.height(); ++y) {
            for (uint32_t x = 0u; x < grid.width(); ++x) {
                if (grid.get_cell(x, y).is_powerup) {
                    grid.clear_powerup(static_cast<int32_t>(x), static_cast<int32_t>(y));
                }
            }
        }
        sim.mark_world_state_dirty();
        const auto* hill = grid.find_anthill(0u);
        ASSERT_TRUE(hill != nullptr);
        if (hill == nullptr) return;
        auto snap = sim.get_world_state();
        snap.ants.clear();
        snap.fog_of_war_enabled = false;
        snap.match_time_remaining_ms = 600000u;
        renderer.set_level(level);
        renderer.camera().set_zoom(2.0f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
        renderer.camera().center_on(static_cast<int32_t>(hill->x + 2u) * 32,
                                    static_cast<int32_t>(hill->y + 2u) * 32, level.width, level.height);

        auto render_hill = [&](uint32_t clock_ms) {
            renderer.pin_animation_clock(clock_ms);
            renderer.begin_frame();
            renderer.render_world(snap, grid, -1, {}, false, false, -1, -1, -1, 0.0f);
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            ASSERT_EQ(renderer.renderer_3d()->last_dynamic_shadow_item_count(), 1u);
        };
        render_hill(800u);
        ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
        uint64_t previous = renderer.renderer_3d()->last_dynamic_shadow_item_hash();
        for (uint32_t step = 1u; step <= 4u; ++step) {
            const uint32_t clock_ms = 800u + step * 2u;  // Below the old 1/8-row cache step.
            render_hill(clock_ms);
            ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
            const uint64_t current = renderer.renderer_3d()->last_dynamic_shadow_item_hash();
            ASSERT_NE(current, previous);
            previous = current;

            render_hill(clock_ms);
            ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
            ASSERT_EQ(renderer.renderer_3d()->last_dynamic_shadow_item_hash(), current);
        }
    } TEST_END();

    // ------------------------------------------------------------------------
    // GL Test 2b: 3D click indicator (`xmarks`) always renders unoccluded on top of 3D items, ants & border tiles
    // ------------------------------------------------------------------------
    TEST_CASE("3D click indicator (xmarks) draws unoccluded on top of tall 3D item, 3D ant, and map-edge tile") {
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        for (int t = 0; t < 5; ++t) sim.tick();

        renderer.set_level(level);
        const auto* green_hill = sim.grid().find_anthill(0u);
        ASSERT_TRUE(green_hill != nullptr);
        if (green_hill == nullptr) return;

        ants::sim::WorldState snap = sim.get_world_state();
        snap.fog_of_war_enabled = false;
        snap.ants.clear();

        // Place a bulky Combat ant on open ground beside the tall 4x4 anthill
        const int32_t hill_wx = static_cast<int32_t>(green_hill->x + 2u) * 32 + 16;
        const int32_t hill_wy = static_cast<int32_t>(green_hill->y + 2u) * 32 + 16;
        const int32_t ant_tx = std::min<int32_t>(static_cast<int32_t>(level.width) - 3, static_cast<int32_t>(green_hill->x) + 5);
        const int32_t ant_ty = static_cast<int32_t>(green_hill->y) + 2;
        const int32_t ant_wx = ant_tx * 32 + 16;
        const int32_t ant_wy = ant_ty * 32 + 16;
        snap.ants.push_back(make_ant(9601u, 2u, ants::sim::AntType::Combat, ant_tx, ant_ty, ants::sim::UnitState::Idle, 4u));

        renderer.camera().set_zoom(2.0f, layout.view().w / 2, layout.view().h / 2, level.width, level.height);
        renderer.camera().center_on((hill_wx + ant_wx) / 2, hill_wy, level.width, level.height);
        renderer.pin_animation_clock(950u);

        int32_t out_w = 0, out_h = 0;
        renderer.get_output_size(out_w, out_h);

        auto capture_frame = [&](std::vector<uint8_t>& out_rgba) {
            renderer.begin_frame();
            renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            out_rgba.assign(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u, 0u);
            ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_rgba.data(), out_w * 4));
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        };

        auto count_golden_delta_near = [&](const std::vector<uint8_t>& with_xm,
                                           const std::vector<uint8_t>& base_px,
                                           int32_t wx_px, int32_t wy_px,
                                           int32_t radius_px) -> size_t {
            int32_t sx = 0, sy = 0;
            renderer.camera().world_to_screen(wx_px, wy_px, sx, sy);
            const int32_t cx = (sx * out_w) / std::max(1, layout.width);
            const int32_t cy = (sy * out_h) / std::max(1, layout.height);
            const int32_t x0 = std::max(0, cx - radius_px);
            const int32_t x1 = std::min(out_w - 1, cx + radius_px);
            const int32_t y0 = std::max(0, cy - radius_px);
            const int32_t y1 = std::min(out_h - 1, cy + radius_px);
            size_t golden = 0u;
            for (int32_t py = y0; py <= y1; ++py) {
                for (int32_t px = x0; px <= x1; ++px) {
                    const size_t i = (static_cast<size_t>(py) * static_cast<size_t>(out_w) + static_cast<size_t>(px)) * 4u;
                    const int dr = std::abs(static_cast<int>(with_xm[i]) - static_cast<int>(base_px[i]));
                    const int dg = std::abs(static_cast<int>(with_xm[i + 1u]) - static_cast<int>(base_px[i + 1u]));
                    const int db = std::abs(static_cast<int>(with_xm[i + 2u]) - static_cast<int>(base_px[i + 2u]));
                    if ((dr > 25 || dg > 25 || db > 25) &&
                        with_xm[i] >= 170u && with_xm[i + 1u] >= 145u && with_xm[i] > with_xm[i + 2u] + 40u) {
                        ++golden;
                    }
                }
            }
            return golden;
        };

        // Expire any previous transient effects and capture baseline without xmarks
        renderer.update_transient_effects(1.0f);
        std::vector<uint8_t> px_base, px_on_hill, px_on_ant;
        capture_frame(px_base);

        // (1) xmarks directly over the tall 3D anthill
        renderer.spawn_transient_effect("xmarks", hill_wx, hill_wy, false);
        renderer.update_transient_effects(0.12f);  // u ~= 0.29 -> peak alpha
        capture_frame(px_on_hill);
        ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().xmarks, 1u);
        const size_t golden_hill = count_golden_delta_near(px_on_hill, px_base, hill_wx, hill_wy, 36);
        ASSERT_GT(golden_hill, 80u);

        // (2) xmarks directly over the 3D Combat ant
        renderer.spawn_transient_effect("xmarks", ant_wx, ant_wy, false);
        renderer.update_transient_effects(0.12f);
        capture_frame(px_on_ant);
        ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().xmarks, 1u);
        const size_t golden_ant = count_golden_delta_near(px_on_ant, px_base, ant_wx, ant_wy, 36);
        ASSERT_GT(golden_ant, 80u);

        // (3) xmarks on west border tile (x = 4 px = 0.125 tiles): full ring extends past x < 0 without clipping!
        renderer.camera().center_on(16, 10 * 32 + 16, level.width, level.height);
        renderer.update_transient_effects(1.0f);
        std::vector<uint8_t> px_edge_base, px_edge_xm;
        capture_frame(px_edge_base);
        renderer.spawn_transient_effect("xmarks", 4, 10 * 32 + 16, false);
        renderer.update_transient_effects(0.12f);
        capture_frame(px_edge_xm);
        int32_t ex = 0, ey = 0;
        renderer.camera().world_to_screen(4, 10 * 32 + 16, ex, ey);
        const int32_t border_x = (ex * out_w) / std::max(1, layout.width);
        const int32_t border_y = (ey * out_h) / std::max(1, layout.height);
        size_t golden_west_of_border = 0u;
        for (int32_t py = std::max(0, border_y - 36); py <= std::min(out_h - 1, border_y + 36); ++py) {
            for (int32_t px = std::max(0, border_x - 36); px < std::max(0, border_x - 8); ++px) {
                const size_t i = (static_cast<size_t>(py) * static_cast<size_t>(out_w) + static_cast<size_t>(px)) * 4u;
                if (std::abs(static_cast<int>(px_edge_xm[i]) - static_cast<int>(px_edge_base[i])) > 25 &&
                    px_edge_xm[i] >= 170u && px_edge_xm[i + 1u] >= 145u && px_edge_xm[i] > px_edge_xm[i + 2u] + 40u) {
                    ++golden_west_of_border;
                }
            }
        }
        ASSERT_GT(golden_west_of_border, 15u);
        renderer.update_transient_effects(1.0f);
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
                      << " fs=" << max_fs << ")"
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

    TEST_CASE("WebGL2 chunk land bake shader compiles, links, cleans up, and fits 256 MiB WebGL2 VRAM budget") {
        GlShaderProgram bake_prog;
        std::string bake_err;
        ASSERT_TRUE(bake_prog.compile("terrain_land_bake_test",
                                      TerrainRenderer3D::mask_quad_vs_source(),
                                      TerrainRenderer3D::land_bake_fs_source(),
                                      &bake_err));
        ASSERT_TRUE(bake_err.empty());
        ASSERT_TRUE(static_cast<bool>(bake_prog));
        // Verify GlShaderProgram uniform location hash cache eliminates redundant glGetUniformLocation calls.
        ASSERT_EQ(bake_prog.cached_uniform_count(), 0u);
        ASSERT_EQ(bake_prog.uniform_gl_queries(), 0u);
        const ants::gl::GLint loc_a = bake_prog.uniform_loc("u_mapSize");
        const ants::gl::GLint loc_b = bake_prog.uniform_loc("u_chunkOrigin");
        const ants::gl::GLint loc_missing = bake_prog.uniform_loc("u_nonexistentUniform");
        ASSERT_GE(loc_a, 0);
        ASSERT_GE(loc_b, 0);
        ASSERT_EQ(loc_missing, -1);
        ASSERT_EQ(bake_prog.cached_uniform_count(), 3u);
        ASSERT_EQ(bake_prog.uniform_gl_queries(), 3u);
        for (int i = 0; i < 16; ++i) {
            ASSERT_EQ(bake_prog.uniform_loc("u_mapSize"), loc_a);
            ASSERT_EQ(bake_prog.uniform_loc("u_chunkOrigin"), loc_b);
            ASSERT_EQ(bake_prog.uniform_loc("u_nonexistentUniform"), -1);
        }
        ASSERT_EQ(bake_prog.uniform_gl_queries(), 3u);
        bake_prog.destroy();
        ASSERT_TRUE(!static_cast<bool>(bake_prog));
        ASSERT_EQ(bake_prog.cached_uniform_count(), 0u);
        ASSERT_EQ(bake_prog.uniform_gl_queries(), 0u);

        ASSERT_TRUE(renderer.renderer_3d() != nullptr);
        // Project WebGL2 High VRAM from Desktop High EXT 1024x256 at native 1080p with split shadows:
        // WebGL2 High uses 2048 static shadow map vs Desktop 4096 (-48 MiB) + 2048 dynamic ant shadow map (+16 MiB),
        // kMaxWebSlots (20) vs kMaxDesktopSlots (26) mask slots (-17.1 MiB), 512x512x20 RGBA8 + mipmaps
        // baked_land_array_ (+26.67 MiB). Select MSAA after accounting for both depth maps.
        const uint64_t desktop_vram = renderer.renderer_3d()->approx_vram_bytes();
        const uint64_t shadow_savings =
            (4096ull * 4096ull - static_cast<uint64_t>(Renderer3D::web_shadow_map_size_for(GraphicsQuality::High, false)) *
                                 static_cast<uint64_t>(Renderer3D::web_shadow_map_size_for(GraphicsQuality::High, false))) * 4ull;
        const uint64_t dyn_shadow_bytes = Renderer3D::web_dyn_shadow_vram_bytes(
            Renderer3D::web_dyn_shadow_size_for(GraphicsQuality::High, false));
        ASSERT_EQ(dyn_shadow_bytes, 16ull * 1024ull * 1024ull);
        const int64_t mask_slot_bytes =
            static_cast<int64_t>(TerrainRenderer3D::kChunkTexSize) *
            static_cast<int64_t>(TerrainRenderer3D::kChunkTexSize) * 4ll;
        const int64_t mask_delta =
            static_cast<int64_t>(TerrainRenderer3D::kMaxWebSlots - TerrainRenderer3D::kMaxDesktopSlots) * mask_slot_bytes;
        const int64_t base_signed =
            static_cast<int64_t>(desktop_vram) - static_cast<int64_t>(shadow_savings) +
            static_cast<int64_t>(dyn_shadow_bytes) + mask_delta +
            static_cast<int64_t>(TerrainRenderer3D::web_baked_land_vram_bytes(TerrainRenderer3D::kMaxWebSlots));
        ASSERT_GT(base_signed, 0ll);
        const uint64_t base_bytes = static_cast<uint64_t>(base_signed);
        const int32_t web_msaa = web_msaa_samples_for_vram_budget(
            static_cast<uint8_t>(GraphicsQuality::High), false, 1920, 1080, 4, base_bytes);
        const uint64_t two_samples = Renderer3D::web_msaa_fbo_vram_bytes(1920, 1080, 2);
        ASSERT_EQ(web_msaa, base_bytes + two_samples <= kWebVramBudgetBytes ? 2 : 0);
        // Native FXAA writes directly to the default framebuffer. Only upscaling needs
        // a separate RGBA8 target in addition to the scene color and depth textures.
        const uint64_t scene_bytes = web_msaa == 2 ? two_samples : 1920ull * 1080ull * 8ull;
        const auto scaled = Renderer3D::compute_web_scaled_fbo_target(
            1920, 1080, 1920, 1080, GraphicsQuality::High, false, 0, 0,
            WebDynamicResController::kMaxScale - WebDynamicResController::kStep, true);
        const uint64_t scaled_fxaa_bytes =
            static_cast<uint64_t>(scaled.width) * static_cast<uint64_t>(scaled.height) * 12ull;
        ASSERT_LT(base_bytes + scaled_fxaa_bytes, kWebVramBudgetBytes);
        const uint64_t web_projected_vram = base_bytes + scene_bytes;
        std::cout << " [WebGL2 High 1080p " << (web_msaa == 2 ? "2xMSAA" : "FXAA")
                  << " + split shadows projected VRAM: "
                  << (static_cast<double>(web_projected_vram) / (1024.0 * 1024.0)) << " MiB] ";
        ASSERT_LT(web_projected_vram, 256ull * 1024ull * 1024ull);
    } TEST_END();

    TEST_CASE("Issue #229: 3-State Tactical Fog Shroud hides enemy/neutral fire walls 100% while rendering own/allied fire cleanly") {
        constexpr uint32_t side = 32u;
        constexpr uint32_t fire_row = 16u;
        constexpr uint32_t own_col = 13u;
        constexpr uint32_t enemy_col = 19u;
        constexpr size_t enemy_idx = static_cast<size_t>(fire_row) * side + enemy_col;
        ants::assets::LevelData fire_level{};
        fire_level.version = ants::assets::LVL_EXPECTED_VERSION;
        fire_level.game_mode = ants::assets::LVL_GAME_MODE_STANDARD;
        fire_level.width.val = side;
        fire_level.height.val = side;
        fire_level.tile_type_count = 500u;
        fire_level.tile_dictionary.assign(500u, ".");
        fire_level.tile_dictionary[1] = "grass1";
        fire_level.layer1_terrain.assign(static_cast<size_t>(side) * side, ants::assets::MapCell{1u, 0u, 0u});
        fire_level.layer2_interactive.assign(static_cast<size_t>(side) * side, ants::assets::MapCell{ants::assets::LVL_EMPTY_TILE, 0u, 0u});
        ants::sim::Grid fire_grid;
        ASSERT_TRUE(fire_grid.init_from_level(fire_level));
        ants::sim::WorldState fire_world{};
        fire_world.width = side;
        fire_world.height = side;
        fire_world.match_time_remaining_ms = 60000u;
        fire_world.fog_of_war_enabled = true;
        fire_world.fog_tactical = true;
        fire_world.player_alliances.fill(255u);
        fire_world.fog_revealed.assign(static_cast<size_t>(side) * side, 1u);
        fire_world.fog_visibility.assign(static_cast<size_t>(side) * side, 1u);

        int32_t out_w = 0, out_h = 0;
        renderer.backend()->get_output_size(out_w, out_h);
        ASSERT_GT(out_w, 0);
        ASSERT_GT(out_h, 0);
        const size_t frame_bytes = static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u;

        renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(960, 540));
        renderer.set_level(fire_level);
        renderer.set_hud_team(1u);
        renderer.camera().set_zoom(2.5f, 480, 270, side, side);
        renderer.camera().center_on(16 * 32 + 16, 16 * 32 + 16, side, side);
        const auto capture_fire = [&](bool dump) {
            fire_world.cells = fire_grid.cells();
            std::vector<uint8_t> pixels(frame_bytes);
            renderer.begin_frame();
            renderer.render_world(fire_world, fire_grid, -1, {}, false, false, -1, -1, -1, 0.0f);
            const bool read_ok = renderer.backend()->read_pixels_rgba(nullptr, pixels.data(), out_w * 4);
            if (dump && !dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/fow_shroud_fire_test.png");
            }
            renderer.end_frame();
            if (!read_ok || ants::gl::get_error() != ants::gl::kNoError) pixels.clear();
            return pixels;
        };
        // Let the spawn transition finish, then freeze both clocks for exact pixel comparison.
        renderer.pin_animation_clock(100u);
        fire_grid.place_firewall(own_col, fire_row, 1u);
        ASSERT_FALSE(capture_fire(false).empty());
        renderer.pin_animation_clock(1500u);
        const auto baseline = capture_fire(false);
        ASSERT_EQ(baseline.size(), frame_bytes);
        ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().fire_walls, 1u);
        fire_grid.place_firewall(enemy_col, fire_row, 0u);
        const auto hidden = capture_fire(true);
        ASSERT_EQ(hidden.size(), frame_bytes);
        ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().fire_walls, 1u);

        // Compare the entire right half, including full glow radius, coals, scorch, and embers.
        const auto right_diff = [&](const std::vector<uint8_t>& pixels) {
            size_t changed = 0u;
            for (int32_t y = 0; y < out_h; ++y) {
                for (int32_t x = out_w / 2; x < out_w; ++x) {
                    const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(out_w) +
                                           static_cast<size_t>(x)) * 4u;
                    if (std::memcmp(&baseline[offset], &pixels[offset], 4u) != 0) ++changed;
                }
            }
            return changed;
        };
        ASSERT_EQ(right_diff(hidden), 0u);

        // Sample above the own coal bed in Shroud: rising flames must render warm orange/gold pixels.
        const auto foot = renderer.renderer_3d()->ground_point(static_cast<int32_t>(own_col) * 32 + 16,
                                                               static_cast<int32_t>(fire_row) * 32 + 16);
        size_t warm_pixels = 0u;
        for (int32_t y = 0; y < out_h; ++y) {
            const float dy = foot.y - static_cast<float>(y) * 540.0f / static_cast<float>(out_h);
            if (dy < 4.0f || dy > 36.0f) continue;
            for (int32_t x = 0; x < out_w / 2; ++x) {
                const float dx = foot.x - static_cast<float>(x) * 960.0f / static_cast<float>(out_w);
                if (std::fabs(dx) > 28.0f) continue;
                const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(out_w) +
                                       static_cast<size_t>(x)) * 4u;
                const int red = hidden[offset];
                const int green = hidden[offset + 1u];
                const int blue = hidden[offset + 2u];
                if (red > 145 && red > green + 24 && green > blue + 12) ++warm_pixels;
            }
        }
        ASSERT_GE(warm_pixels, 20u);

        // Positive control and same-tick cache regressions (visibility, alliance, neutral owner).
        fire_world.fog_visibility[enemy_idx] = 2u;
        const auto visible_fire = capture_fire(false);
        ASSERT_EQ(visible_fire.size(), frame_bytes);
        ASSERT_GT(right_diff(visible_fire), 0u);
        ASSERT_GT(renderer.renderer_3d()->terrain_fog_bytes().size(), enemy_idx);
        ASSERT_EQ(renderer.renderer_3d()->terrain_fog_bytes()[enemy_idx], 255u);
        fire_world.fog_visibility[enemy_idx] = 1u;
        const auto reshrouded = capture_fire(false);
        ASSERT_EQ(reshrouded.size(), frame_bytes);
        ASSERT_EQ(right_diff(reshrouded), 0u);
        ASSERT_EQ(renderer.renderer_3d()->terrain_fog_bytes()[enemy_idx], 128u);
        fire_world.player_alliance_masks[0] = 2u;
        fire_world.player_alliance_masks[1] = 1u;
        const auto allied_fire = capture_fire(false);
        ASSERT_EQ(allied_fire.size(), frame_bytes);
        ASSERT_GT(right_diff(allied_fire), 0u);
        fire_grid.get_cell_mut(enemy_col, fire_row).interactive_owner = 255u;
        const auto neutral_fire = capture_fire(false);
        ASSERT_EQ(neutral_fire.size(), frame_bytes);
        ASSERT_EQ(right_diff(neutral_fire), 0u);
        renderer.set_hud_team(0u);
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
