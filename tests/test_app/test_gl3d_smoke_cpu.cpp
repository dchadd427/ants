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
#include <set>
#include <string>
#include <vector>

void gl3d_smoke::run_cpu_tests(const std::string& models_dir) {
    // Part 1: Pure-CPU fallback check (runs everywhere, including under SDL_VIDEODRIVER=dummy)
    TEST_CASE("#572 Gameplay sun stays at the opening angle across five-second ticks") {
        using ants::app::render3d::Renderer3D;
        for (float seconds : {0.0f, 5.0f, 10.0f, 300.0f, 600.0f}) {
            ASSERT_EQ(Renderer3D::solar_progress(false, seconds), 0.0f);
        }
        ASSERT_GT(Renderer3D::solar_progress(true, 60.0f), 0.0f);
    } TEST_END();
    TEST_CASE("Renderer3D constants lock 53-degree oblique projection and clean uninitialized state") {
        using ants::app::render3d::Renderer3D;
        ASSERT_NEAR(Renderer3D::kPitchDeg, 53.0f, 1e-4f);
        ASSERT_NEAR(Renderer3D::kSin53, 0.7986355f, 1e-5f);
        ASSERT_NEAR(Renderer3D::kCos53, 0.6018150f, 1e-5f);
        ASSERT_NEAR(Renderer3D::kLift, Renderer3D::kCos53 / Renderer3D::kSin53, 1e-5f);

        Renderer3D r3d;
        ASSERT_FALSE(r3d.initialized());
    } TEST_END();

    TEST_CASE("Issue #244: terrain seams and cached shadow casters stay covered during pans") {
        using ants::app::render3d::ItemsRenderer3D;
        using ants::app::render3d::Renderer3D;
        using ants::app::render3d::TerrainRenderer3D;
        static_assert(TerrainRenderer3D::kPrebakeMaxChunks >= 16);
        static_assert(TerrainRenderer3D::kMaxChunkBakesPerFrame == 2);
        const auto edge = TerrainRenderer3D::visible_chunk_bounds(-4.5f, 30.0f, -0.5f, 29.0f, 4, 4);
        ASSERT_EQ(edge.cx0, 0);
        ASSERT_EQ(edge.cy0, 0);
        ASSERT_EQ(edge.cx1, 1);
        ASSERT_EQ(edge.cy1, 1);
        const auto back = TerrainRenderer3D::visible_chunk_bounds(33.5f, 140.0f, 33.5f, 130.0f, 4, 4);
        ASSERT_EQ(back.cx0, 0);
        ASSERT_EQ(back.cy0, 0);
        ASSERT_EQ(back.cx1, 3);
        ASSERT_EQ(back.cy1, 3);
        const auto inside = TerrainRenderer3D::visible_chunk_bounds(3.0f, 29.9f, 4.0f, 28.9f, 4, 4);
        ASSERT_EQ(inside.cx1, 0);
        ASSERT_EQ(inside.cy1, 0);

        constexpr float pan = Renderer3D::kMaxShadowPanPad;
        constexpr float lift = 1.5f * Renderer3D::kLift;
        static_assert(ItemsRenderer3D::kStructureCullMarginX > pan + 5.0f);
        static_assert(ItemsRenderer3D::kStructureCullMarginSouth > pan + 5.0f + lift);
        static_assert(ItemsRenderer3D::kPlantCullMarginX > pan + 3.5f);
        static_assert(ItemsRenderer3D::kPlantCullMarginSouth > pan + 3.5f + lift);
        ASSERT_TRUE(Renderer3D::shadow_half_extent(18.0f, 48.0f) >=
                    std::hypot(18.0f, 48.0f) + pan + Renderer3D::kShadowEdgeGuard);
    } TEST_END();

    TEST_CASE("Issue #118: Spinning power-ups opt into dynamic shadow pass and advance shadow hash every frame") {
        using ants::app::render3d::InstanceData3D;
        using ants::app::render3d::ItemsRenderer3D;
        using ants::app::render3d::Renderer3D;

        ASSERT_TRUE(ItemsRenderer3D::item_uses_dynamic_shadow(true, false));
        ASSERT_FALSE(ItemsRenderer3D::item_uses_dynamic_shadow(true, true));
        ASSERT_FALSE(ItemsRenderer3D::item_uses_dynamic_shadow(false, false));

        constexpr uint64_t kUnitSeed = UINT64_C(14695981039346656037);
        constexpr uint64_t kItemSeed = UINT64_C(14695981039346656037);
        uint64_t prev_combined = 0u;
        int frame_changes = 0;
        for (int f = 0; f < 144; ++f) {
            const float t = static_cast<float>(f) / 144.0f;
            InstanceData3D pu{};
            pu.x = 24.0f;
            pu.y = 0.08f + 0.055f * std::sin(t * 2.8f + 0.5f);
            pu.z = 28.0f;
            pu.yaw = t * 1.15f + 0.5f;
            pu.pose_row = 0.0f;  // Spin and bob alone must invalidate depth.
            pu.scale = 1.0f;
            const uint64_t item_hash = ItemsRenderer3D::mix_dynamic_shadow_instance(kItemSeed, 64, pu);
            const uint64_t combined = Renderer3D::combine_shadow_pose_hashes(kUnitSeed, item_hash);
            if (f > 0 && combined != prev_combined) {
                ++frame_changes;
            }
            prev_combined = combined;
        }
        // At 144 Hz each step is smaller than the old 1/64 radian yaw bucket.
        ASSERT_EQ(frame_changes, 143);

        // Identical static pose produces an identical hash (no spurious shadow rebuilds when paused).
        InstanceData3D paused{};
        paused.x = 24.0f;
        paused.y = 0.10f;
        paused.z = 28.0f;
        paused.yaw = 1.25f;
        paused.scale = 1.0f;
        const uint64_t h1 = ItemsRenderer3D::mix_dynamic_shadow_instance(kItemSeed, 64, paused);
        const uint64_t h2 = ItemsRenderer3D::mix_dynamic_shadow_instance(kItemSeed, 64, paused);
        ASSERT_EQ(h1, h2);
        ASSERT_EQ(Renderer3D::combine_shadow_pose_hashes(kUnitSeed, h1),
                  Renderer3D::combine_shadow_pose_hashes(kUnitSeed, h2));
    } TEST_END();

    TEST_CASE("#526 shadow sun holds through caster redraws and grass bias resets") {
        using ants::app::render3d::Renderer3D;
        ASSERT_TRUE(Renderer3D::shadow_sun_stepped(false, 0.0f));
        float held = 0.0f;
        for (float live : {0.004f, 0.008f, 0.012f, 0.013f, 0.016f}) {
            if (Renderer3D::shadow_sun_stepped(true, live - held)) held = live;
            ASSERT_EQ(held, live <= 0.012f ? 0.0f : 0.013f);
        }
        ASSERT_EQ(Renderer3D::shadow_skip_for(false), 0.0f);
        ASSERT_GT(Renderer3D::shadow_skip_for(true), 0.0f);
        ASSERT_EQ(Renderer3D::shadow_skip_for(false), 0.0f);
    } TEST_END();

    TEST_CASE("Issue #743: static shadow cache invalidates immediately on food/bomb/lunchbox/dropper/fog changes even after pan") {
        using ants::app::render3d::InstanceData3D;
        using ants::app::render3d::ItemsRenderer3D;
        using ants::app::render3d::Renderer3D;
        using Caster = ItemsRenderer3D::StaticShadowCaster;

        auto sort_casters = [](std::vector<Caster>& v) {
            std::sort(v.begin(), v.end(), [](const Caster& a, const Caster& b) noexcept {
                if (a.signature != b.signature) return a.signature < b.signature;
                if (a.cull_x != b.cull_x) return a.cull_x < b.cull_x;
                return a.cull_z < b.cull_z;
            });
        };
        auto make_caster = [](int32_t item_idx, float x, float y, float z, float scale,
                              bool is_grass = false, bool is_plant = false,
                              bool include_pose = false, float pose_row = 0.0f) {
            InstanceData3D inst{};
            inst.x = x;
            inst.y = y;
            inst.z = z;
            inst.scale = scale;
            inst.pose_row = pose_row;
            inst.clip_max_row = include_pose ? 20.0f : 0.0f;
            return ItemsRenderer3D::make_static_shadow_caster(
                item_idx, inst, x, z, is_grass, is_plant, include_pose);
        };

        // Base scene centered at (30, 30), viewport half-extents (15, 8.5):
        //   food at (30, 30), bomb at (32, 30), grass at (28, 30),
        //   far-west structure at (30 - 15 - 8 = 7, 30), far-west plant at (30 - 15 - 5.5 = 9.5, 30).
        constexpr float kBakedCx = 30.0f, kBakedCz = 30.0f, kHw = 15.0f, kHh = 8.5f;
        std::vector<Caster> baked = {
            make_caster(101, 30.0f, 0.0f, 30.0f, 1.0f),              // food stage 1
            make_caster(130, 32.0f, 0.0f, 30.0f, 1.24f),             // armed bomb
            make_caster(1324, 28.0f, 0.0f, 30.0f, 0.96f, true),      // grass
            make_caster(200, 7.0f, 0.0f, 30.0f, 1.0f),               // far-west offscreen rock
            make_caster(421, 9.5f, 0.0f, 30.0f, 1.0f, false, true),  // far-west offscreen plant
        };
        sort_casters(baked);

        // 1. Stationary identical frame (even with idle pose_row ticking on static props) -> cache hit.
        {
            std::vector<Caster> cur = {
                make_caster(101, 30.0f, 0.0f, 30.0f, 1.0f, false, false, false, 7.25f),
                make_caster(130, 32.0f, 0.0f, 30.0f, 1.24f, false, false, false, 3.5f),
                make_caster(1324, 28.0f, 0.0f, 30.0f, 0.96f, true, false, false, 5.0f),
                make_caster(200, 7.0f, 0.0f, 30.0f, 1.0f),
                make_caster(421, 9.5f, 0.0f, 30.0f, 1.0f, false, true),
            };
            sort_casters(cur);
            ASSERT_TRUE(ItemsRenderer3D::static_shadow_casters_match(
                baked, cur, kBakedCx, kBakedCz, kHw, kHh, kBakedCx, kBakedCz, kHw, kHh, true, true));
        }

        // 2. Smooth pan within kMaxShadowPanPad (+2.0 X, +2.5 Z): far-west margin rock/plant drop out
        //    and far-east margin rock (53.0) / plant (50.5) enter -> MUST preserve cache (0 pan thrashing).
        constexpr float kPanCx = 32.0f, kPanCz = 32.5f;
        {
            std::vector<Caster> panned = {
                make_caster(101, 30.0f, 0.0f, 30.0f, 1.0f),
                make_caster(130, 32.0f, 0.0f, 30.0f, 1.24f),
                make_caster(1324, 28.0f, 0.0f, 30.0f, 0.96f, true),
                make_caster(201, 53.0f, 0.0f, 32.0f, 1.0f),               // newly entered far-east rock (> 30+15+6.5)
                make_caster(421, 50.5f, 0.0f, 32.0f, 1.0f, false, true),  // newly entered far-east plant (> 30+15+4.5)
            };
            sort_casters(panned);
            const bool unchanged = ItemsRenderer3D::static_shadow_casters_match(
                baked, panned, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false);
            ASSERT_TRUE(unchanged);
            ASSERT_TRUE(Renderer3D::static_shadow_cache_reusable(
                true, false, true, unchanged, true, true, true, true, true, false, 0.0f));
        }

        // 3. Last piece of food eaten while camera is parked inside pan pad (old is_panning bug!) -> MUST invalidate.
        {
            std::vector<Caster> food_gone = {
                make_caster(130, 32.0f, 0.0f, 30.0f, 1.24f),
                make_caster(1324, 28.0f, 0.0f, 30.0f, 0.96f, true),
            };
            sort_casters(food_gone);
            const bool unchanged = ItemsRenderer3D::static_shadow_casters_match(
                baked, food_gone, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false);
            ASSERT_FALSE(unchanged);
            ASSERT_FALSE(Renderer3D::static_shadow_cache_reusable(
                true, false, true, unchanged, true, true, true, true, true, false, 0.0f));
        }

        // 4. Food stage transition (item_idx 101 -> 102, identical total count) -> MUST invalidate stationary & panned.
        {
            std::vector<Caster> stage2 = baked;
            for (auto& c : stage2) {
                if (c.cull_x == 30.0f && c.cull_z == 30.0f) {
                    c = make_caster(102, 30.0f, 0.0f, 30.0f, 1.0f);
                }
            }
            sort_casters(stage2);
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, stage2, kBakedCx, kBakedCz, kHw, kHh, kBakedCx, kBakedCz, kHw, kHh, true, true));
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, stage2, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));
        }

        // 5. Bomb detonation/defusal removal AND defusal squash/sink (y/scale change) -> MUST invalidate.
        {
            std::vector<Caster> bomb_gone = {
                make_caster(101, 30.0f, 0.0f, 30.0f, 1.0f),
                make_caster(1324, 28.0f, 0.0f, 30.0f, 0.96f, true),
            };
            sort_casters(bomb_gone);
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, bomb_gone, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));

            std::vector<Caster> bomb_sinking = baked;
            for (auto& c : bomb_sinking) {
                if (c.cull_x == 32.0f && c.cull_z == 30.0f) {
                    c = make_caster(130, 32.0f, -0.20f, 30.0f, 0.72f);
                }
            }
            sort_casters(bomb_sinking);
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, bomb_sinking, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));
        }

        // 6. Simultaneous removal + addition (food eaten AND ground lunchbox dropped -> identical count) -> MUST invalidate.
        {
            std::vector<Caster> swapped = {
                make_caster(356, 34.0f, 0.0f, 30.0f, 1.0f),  // dropped lunchbox replaces food count
                make_caster(130, 32.0f, 0.0f, 30.0f, 1.24f),
                make_caster(1324, 28.0f, 0.0f, 30.0f, 0.96f, true),
                make_caster(200, 7.0f, 0.0f, 30.0f, 1.0f),
                make_caster(421, 9.5f, 0.0f, 30.0f, 1.0f, false, true),
            };
            sort_casters(swapped);
            ASSERT_EQ(swapped.size(), baked.size());
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, swapped, kBakedCx, kBakedCz, kHw, kHh, kBakedCx, kBakedCz, kHw, kHh, true, true));
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, swapped, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));
        }

        // 7. Falling flower dropper animates pose_row and disappears on landing -> MUST invalidate each step.
        {
            std::vector<Caster> drop_a = baked;
            drop_a.push_back(make_caster(426, 31.0f, 0.0f, 31.0f, 1.0f, false, false, true, 2.0f));
            sort_casters(drop_a);
            std::vector<Caster> drop_b = baked;
            drop_b.push_back(make_caster(426, 31.0f, 0.0f, 31.0f, 1.0f, false, false, true, 3.0f));
            sort_casters(drop_b);
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, drop_a, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                drop_a, drop_b, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                drop_b, baked, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));
        }

        // 8. Newly revealed plant under Fog of War inside viewport -> MUST invalidate even while panned.
        {
            std::vector<Caster> fog_revealed = baked;
            fog_revealed.push_back(make_caster(421, 35.0f, 0.0f, 31.0f, 1.0f, false, true));
            sort_casters(fog_revealed);
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, fog_revealed, kBakedCx, kBakedCz, kHw, kHh, kPanCx, kPanCz, kHw, kHh, true, false));
        }

        // 9. Grass exclusion: when include_grass == false, grass diffs are ignored while food/bomb diffs still trigger.
        {
            std::vector<Caster> no_grass = {
                make_caster(101, 30.0f, 0.0f, 30.0f, 1.0f),
                make_caster(130, 32.0f, 0.0f, 30.0f, 1.24f),
                make_caster(200, 7.0f, 0.0f, 30.0f, 1.0f),
                make_caster(421, 9.5f, 0.0f, 30.0f, 1.0f, false, true),
            };
            sort_casters(no_grass);
            ASSERT_TRUE(ItemsRenderer3D::static_shadow_casters_match(
                baked, no_grass, kBakedCx, kBakedCz, kHw, kHh, kBakedCx, kBakedCz, kHw, kHh, false, true));
            ASSERT_FALSE(ItemsRenderer3D::static_shadow_casters_match(
                baked, no_grass, kBakedCx, kBakedCz, kHw, kHh, kBakedCx, kBakedCz, kHw, kHh, true, true));
        }
    } TEST_END();

    TEST_CASE("Mobile WebGL2 quality budgets and shadow map sizes keep desktop/native unchanged") {
        using ants::app::render3d::GraphicsQuality;
        using ants::app::render3d::Renderer3D;

        ASSERT_FALSE(ants::app::render3d::web_is_mobile_gpu());

        // Native shadow map sizes remain untouched regardless of is_mobile parameter.
        ASSERT_EQ(Renderer3D::shadow_map_size_for(GraphicsQuality::Low, false), 1024);
        ASSERT_EQ(Renderer3D::shadow_map_size_for(GraphicsQuality::Medium, false), 2048);
        ASSERT_EQ(Renderer3D::shadow_map_size_for(GraphicsQuality::High, false), 4096);
        ASSERT_EQ(Renderer3D::shadow_map_size_for(GraphicsQuality::Ultra, false), 4096);
        ASSERT_EQ(Renderer3D::shadow_map_size_for(GraphicsQuality::Medium, true), 2048);

        // Web static shadow map sizes: capped at 1024 on Low/Medium and 2048 on High/Ultra (freeing 48 MiB on Ultra),
        // with a separate dynamic target capped at 1024 on mobile.
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Low, false), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Medium, false), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::High, false), 2048);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Ultra, false), 2048);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Low, true), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Medium, true), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::High, true), 2048);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Ultra, true), 2048);
        for (auto quality : {GraphicsQuality::Low, GraphicsQuality::Medium, GraphicsQuality::High, GraphicsQuality::Ultra}) {
            ASSERT_EQ(Renderer3D::web_dyn_shadow_size_for(quality, true), 1024);
            ASSERT_EQ(Renderer3D::web_dyn_shadow_size_for(quality, false),
                      Renderer3D::web_shadow_map_size_for(quality, false));
        }
        ASSERT_EQ(Renderer3D::web_dyn_shadow_vram_bytes(1024), 1024ull * 1024ull * 4ull);

        // Web pixel budgets: Desktop High & Ultra render at native 1:1 resolution (0); Low/Medium & Mobile stay capped.
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Low, false), 1000000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Medium, false), 1500000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::High, false), 0);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Ultra, false), 0);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Low, true), 750000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Medium, true), 1000000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::High, true), 1600000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Ultra, true), 0);
    } TEST_END();

    TEST_CASE("WebGL2 dynamic resolution, VRAM-budgeted MSAA, chunk bake cap, and FSR 1 / mip shaders") {
        using namespace ants::app::render3d;

        // Dynamic resolution hysteresis controller: deadband [11, 14] ms, step 0.05 in [0.60, 1.00]
        WebDynamicResController dyn;
        ASSERT_NEAR(dyn.scale(), 1.00f, 1e-5f);
        for (int i = 0; i < 40; ++i) dyn.update(12.5f, true);
        ASSERT_NEAR(dyn.scale(), 1.00f, 1e-5f);
        for (int i = 0; i < WebDynamicResController::kDownFrames - 1; ++i) dyn.update(16.0f, true);
        ASSERT_NEAR(dyn.scale(), 1.00f, 1e-5f);
        dyn.update(16.0f, true);
        ASSERT_NEAR(dyn.scale(), 0.95f, 1e-5f);
        for (int i = 0; i < 500; ++i) dyn.update(18.0f, true);
        ASSERT_NEAR(dyn.scale(), WebDynamicResController::kMinScale, 1e-5f);
        for (int i = 0; i < 600; ++i) dyn.update(8.0f, true);
        ASSERT_NEAR(dyn.scale(), WebDynamicResController::kMaxScale, 1e-5f);

        // VRAM-budgeted MSAA picks 4 -> 2 -> 0 strictly from remaining budget under 256 MiB
        constexpr uint64_t kCap = kWebVramBudgetBytes;
        ASSERT_EQ(web_msaa_samples_for_vram_budget(3u, false, 1920, 1080, 4, 100ull << 20, kCap), 4);
        ASSERT_EQ(web_msaa_samples_for_vram_budget(2u, false, 1920, 1080, 4, 100ull << 20, kCap), 2);
        ASSERT_EQ(web_msaa_samples_for_vram_budget(3u, false, 2560, 1440, 4, 150ull << 20, kCap), 2);
        ASSERT_EQ(web_msaa_samples_for_vram_budget(3u, false, 3840, 2160, 4, 200ull << 20, kCap), 0);
        ASSERT_EQ(web_msaa_samples_for_vram_budget(2u, true, 1920, 1080, 4, 50ull << 20, kCap), 0);
        ASSERT_EQ(web_msaa_samples_for_vram_budget(1u, false, 1920, 1080, 4, 50ull << 20, kCap), 0);

        // Scaled FBO target: dynamic scale < 1.0 scales down; High fallback caps > 3.7M px when timers unsupported
        const auto scaled = Renderer3D::compute_web_scaled_fbo_target(2560, 1440, 2560, 1440, GraphicsQuality::High, false, 0, 0, 0.75f, true);
        ASSERT_TRUE(scaled.use_fbo);
        ASSERT_EQ(scaled.width, 1920);
        ASSERT_EQ(scaled.height, 1080);
        const auto fallback_4k = Renderer3D::compute_web_scaled_fbo_target(3840, 2160, 3840, 2160, GraphicsQuality::High, false, 0, 0, 1.0f, false);
        ASSERT_TRUE(fallback_4k.use_fbo);
        ASSERT_LE(static_cast<int64_t>(fallback_4k.width) * static_cast<int64_t>(fallback_4k.height), kWebHighFallbackPixelCap + 8000);
        const auto native_1440 = Renderer3D::compute_web_scaled_fbo_target(2000, 1400, 2560, 1440, GraphicsQuality::High, false, 0, 0, 1.0f, false);
        ASSERT_FALSE(native_1440.use_fbo);

        // Chunk bake cap and gated GPU timer ring
        ASSERT_EQ(TerrainRenderer3D::kMaxChunkBakesPerFrame, 2);
        WebGpuTimerRing ring;
        ASSERT_FALSE(ring.enabled());
        ring.set_enabled(true);
        ASSERT_TRUE(ring.enabled());

        // FSR 1 and per-layer mipmap shaders preprocess cleanly for both Desktop 330 Core and WebGL2 ES 300
        for (const char* src : {Renderer3D::fsr1_fs_source(), TerrainRenderer3D::land_mip_fs_source()}) {
            ASSERT_TRUE(src != nullptr);
            const std::string gl33 = preprocess_glsl(src, ShaderStage::Fragment, false);
            const std::string es30 = preprocess_glsl(src, ShaderStage::Fragment, true);
            ASSERT_NE(gl33.find("#version 330 core"), std::string::npos);
            ASSERT_NE(es30.find("#version 300 es"), std::string::npos);
        }
    } TEST_END();

    TEST_CASE("Procedural Standard and Combat 3D Ant Skeletons have 3 neutral materials, 10 nodes, sky-facing heads, and full ground absorption") {
        using namespace ants::app::render3d;

        auto mat_det = [](const float* p) noexcept -> float {
            const float c0x = p[0], c0y = p[4], c0z = p[8];
            const float c1x = p[1], c1y = p[5], c1z = p[9];
            const float c2x = p[2], c2y = p[6], c2z = p[10];
            const float cx = c1y * c2z - c1z * c2y;
            const float cy = c1z * c2x - c1x * c2z;
            const float cz = c1x * c2y - c1y * c2x;
            return c0x * cx + c0y * cy + c0z * cz;
        };

        float thorax_max_x[2] = {0.0f, 0.0f};
        for (int variant_combat = 0; variant_combat < 2; ++variant_combat) {
            const bool is_combat = (variant_combat == 1);
            const BakedGltfCpu cpu = build_ant_skeleton_cpu(is_combat);
            ASSERT_EQ(cpu.material_count, kAntSkeletonMaterialCount);
            ASSERT_EQ(cpu.node_count, kAntSkeletonNodeCount);
            ASSERT_EQ(cpu.clips.size(), kAntSkeletonClipCount);
            ASSERT_GT(cpu.vertices.size(), 800u);
            ASSERT_GT(cpu.indices.size(), 1800u);
            ASSERT_EQ(cpu.indices.size() % 3u, 0u);
            ASSERT_EQ(cpu.batches.size(), 1u);

            // Verify 3 neutral PBR materials (ivory bone, charcoal cavities/cores, shaded aged ivory)
            ASSERT_NEAR(cpu.material_ubo.base_color[0][0], 0.88f, 1e-3f);
            ASSERT_NEAR(cpu.material_ubo.pbr[0][1], 0.36f, 1e-3f);
            ASSERT_NEAR(cpu.material_ubo.base_color[1][0], 0.008f, 1e-3f);
            ASSERT_NEAR(cpu.material_ubo.pbr[1][1], 0.94f, 1e-3f);
            ASSERT_NEAR(cpu.material_ubo.base_color[2][0], 0.68f, 1e-3f);
            ASSERT_NEAR(cpu.material_ubo.pbr[2][1], 0.44f, 1e-3f);
            for (uint32_t m = 0u; m < kAntSkeletonMaterialCount; ++m) {
                ASSERT_NEAR(cpu.material_ubo.pbr[m][3], 0.0f, 1e-4f);  // neutral matKind
            }

            // Verify every vertex is strictly neutral (team_slot == 0) with valid indices & unit normals
            bool seen_mat[3] = {false, false, false};
            bool seen_node[10] = {};
            for (const RigidVertex& v : cpu.vertices) {
                ASSERT_EQ(v.team_slot, 0u);
                ASSERT_LT(v.mat_idx, kAntSkeletonMaterialCount);
                ASSERT_LT(v.node_idx, kAntSkeletonNodeCount);
                seen_mat[v.mat_idx] = true;
                seen_node[v.node_idx] = true;
                if (v.node_idx == 2u) {
                    thorax_max_x[variant_combat] = std::max(thorax_max_x[variant_combat], std::fabs(v.px));
                }
                const float nlen = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
                ASSERT_TRUE(std::isfinite(nlen));
                ASSERT_NEAR(nlen, 1.0f, 0.02f);
            }
            for (int m = 0; m < 3; ++m) ASSERT_TRUE(seen_mat[m]);
            for (int n = 0; n < 10; ++n) ASSERT_TRUE(seen_node[n]);

            static constexpr const char* kKeys[4] = {"death1", "death2", "death3", "death4"};
            const size_t row_stride = static_cast<size_t>(cpu.node_count) * 12u;
            ASSERT_EQ(cpu.pose_rgba32f.size(), static_cast<size_t>(cpu.pose_rows) * row_stride);

            for (uint32_t c = 0u; c < kAntSkeletonClipCount; ++c) {
                const BakedClip& cl = cpu.clips[c];
                ASSERT_EQ(cl.key_lower, std::string(kKeys[c]));
                ASSERT_GT(cl.frame_count, 10u);
                ASSERT_NEAR(cl.duration, static_cast<float>(ants::sim::effect_spec::kDeathMs[c]) * 0.001f, 1e-4f);
                ASSERT_LE(cl.start_row + cl.frame_count, cpu.pose_rows);

                // Verify hold pose (s ~= 0.33) & end absorption pose (s == 1.0)
                const uint32_t hold_row = cl.start_row + cl.frame_count / 3u;
                const uint32_t end_row = cl.start_row + cl.frame_count - 1u;
                const float* head_hold = cpu.pose_rgba32f.data() + static_cast<size_t>(hold_row) * row_stride;
                const float* head_end = cpu.pose_rgba32f.data() + static_cast<size_t>(end_row) * row_stride;

                // CRITICAL: On back-lying deaths (death1 & death3), local +Z face vector (col 2: p[2],p[6],p[10])
                // MUST point straight UP toward the sky (+Y > 0.90), and crown (+Y col 1: p[9]) toward -Z (< -0.80).
                if (c == 0u || c == 2u) {
                    ASSERT_GT(head_hold[6], 0.90f);
                    ASSERT_LT(head_hold[9], -0.80f);
                }
                // Ground absorption: skeleton sinks cleanly straight downward (> 0.45 units) by clip end
                ASSERT_LT(head_end[7] - head_hold[7], -0.45f);
                // Every vertex at end_row must be cleanly below the -0.035 ground discard plane!
                float end_max_y = -999.0f;
                for (const RigidVertex& v : cpu.vertices) {
                    const float* np = cpu.pose_rgba32f.data() + static_cast<size_t>(end_row) * row_stride +
                                      static_cast<size_t>(v.node_idx) * 12u;
                    const float wy = np[4] * v.px + np[5] * v.py + np[6] * v.pz + np[7];
                    if (wy > end_max_y) end_max_y = wy;
                }
                ASSERT_LT(end_max_y, -0.05f);

                for (uint32_t f = 0u; f < cl.frame_count; ++f) {
                    const uint32_t row = cl.start_row + f;
                    for (uint32_t n = 0u; n < cpu.node_count; ++n) {
                        const float* pA = cpu.pose_rgba32f.data() + static_cast<size_t>(row) * row_stride + static_cast<size_t>(n) * 12u;
                        for (int k = 0; k < 12; ++k) ASSERT_TRUE(std::isfinite(pA[k]));
                        ASSERT_GT(mat_det(pA), 1e-10f);
                        if (f + 1u < cl.frame_count) {
                            const float* pB = cpu.pose_rgba32f.data() + static_cast<size_t>(row + 1u) * row_stride + static_cast<size_t>(n) * 12u;
                            float mid[12]{};
                            for (int k = 0; k < 12; ++k) mid[k] = 0.5f * (pA[k] + pB[k]);
                            ASSERT_GT(mat_det(mid), 1e-10f);
                        }
                    }
                }
            }
        }
        // Combat skeleton barrel ribcage must be noticeably wider than Standard ant skeleton
        ASSERT_GT(thorax_max_x[1], thorax_max_x[0] + 0.08f);
    } TEST_END();

    TEST_CASE("Anthill 16-step bisection heightfield and slope-matched ambient ants enter/exit crater cleanly") {
        using namespace ants::app::render3d;

        const float ang_cap = std::atan2(kHillCapZ - kHillCraterZ, kHillCapX - kHillCraterX);
        for (uint8_t team = 0u; team < 4u; ++team) {
            const AnthillSurface hill = make_anthill_surface(10, 10, team);

            // 1. Verify 16-step bisection accurately inverts r_world = r_orig * wobble(ang, r_orig)
            // across all azimuths INCLUDING the steep east shoulder (ang ~= ang_cap) where 5-step iteration oscillated!
            for (int ia = 0; ia < 32; ++ia) {
                const float ang = -3.14159265f + (6.2831853f * static_cast<float>(ia)) / 32.0f;
                for (float r_true : {0.068f, 0.114f, 0.165f, 0.192f, 0.235f, 0.285f, 0.330f}) {
                    const float rw = r_true * anthill_shoulder_wobble(ang, r_true, ang_cap, hill.ph_a, hill.ph_b);
                    const float r_inv = anthill_invert_r_orig(hill, rw, ang, ang_cap);
                    ASSERT_NEAR(r_inv, r_true, 2e-4f);
                }
            }
            // Specifically verify the steep east shoulder point (ang = ang_cap, r_true = 0.192 -> rw ~= 0.258)
            {
                const float r_true = 0.192f;
                const float rw = r_true * anthill_shoulder_wobble(ang_cap, r_true, ang_cap, hill.ph_a, hill.ph_b);
                const float r_inv = anthill_invert_r_orig(hill, rw, ang_cap, ang_cap);
                ASSERT_NEAR(r_inv, r_true, 1e-4f);
                const float wx = hill.crater_wx + std::cos(ang_cap) * rw * kHillScale;
                const float wz = hill.crater_wz + std::sin(ang_cap) * rw * kHillScale;
                const float sy = anthill_surface_y(hill, wx, wz);
                ASSERT_GT(sy, 0.55f);
                ASSERT_LT(sy, 0.85f);
            }

            // 2. Verify inner crater funnel depth vs rim-clamped surface_y
            const float crater_mound_y = anthill_mound_y(hill, hill.crater_wx, hill.crater_wz);
            const float crater_surf_y = anthill_surface_y(hill, hill.crater_wx, hill.crater_wz);
            ASSERT_LT(crater_mound_y, 0.30f);
            ASSERT_GT(crater_surf_y, 0.98f);
            const float rim_wx = hill.crater_wx - kHillCraterRimR * kHillScale;
            const float rim_mound_y = anthill_mound_y(hill, rim_wx, hill.crater_wz);
            ASSERT_GT(rim_mound_y, 0.98f);

            // 3. Sweep all 13 ambient bugs across a full cycle: check positive dirt clearance, slope-matched pitch,
            // steep crater entry/exit pitch, exterior roam bound, and bottlecap hatch exclusion!
            int visible_count = 0;
            int hidden_throat_count = 0;
            int steep_climb_count = 0;
            int steep_dive_count = 0;
            int outer_slope_pitch_count = 0;
            for (int bi = 0; bi < kAmbientBugsPerHill; ++bi) {
                for (int step = 0; step < 80; ++step) {
                    const float t_sec = static_cast<float>(step) * 0.22f;
                    const AmbientBugPose p = eval_ambient_bug_pose(hill, bi, t_sec);
                    if (!p.visible) {
                        ASSERT_LT(p.mound_y, kAmbientBugMinVisibleY);
                        ASSERT_LT(p.r_orig, kHillCraterRimR);
                        ++hidden_throat_count;
                        continue;
                    }
                    ++visible_count;
                    // Strictly on top of dirt (positive clearance above anthill_mound_y at rendered (x, z))
                    const float dirt_under = anthill_mound_y(hill, p.x, p.z);
                    ASSERT_GT(p.y, dirt_under + 0.005f);
                    // Strictly inside exterior dirt skirt (<= 0.88 * 0.344 + small tolerance for deflection)
                    ASSERT_LE(p.r_orig, kAmbientBugRoamSkirtMul * kHillSkirtR + 0.015f);
                    // Strictly clear of the bottlecap hatch opening (d_cap >= 1.35 * HILL_CAP_RAD)
                    ASSERT_GE(p.d_cap_model, kAmbientBugHatchExclMul * kHillCapRad);
                    // Finite pitch/roll within clamped mechanical limits
                    ASSERT_TRUE(std::isfinite(p.pitch) && std::isfinite(p.roll) && std::isfinite(p.yaw));
                    ASSERT_LE(std::fabs(p.pitch), 1.37f);
                    ASSERT_LE(std::fabs(p.roll), 0.97f);

                    if (p.r_orig < kHillCraterRimR && p.pitch > 0.70f) ++steep_climb_count;
                    if (p.r_orig < kHillCraterRimR && p.pitch < -0.70f) ++steep_dive_count;
                    if (p.r_orig > kHillCraterRimR + 0.03f && std::fabs(p.pitch) > 0.35f) ++outer_slope_pitch_count;
                }
            }
            ASSERT_GT(visible_count, 400);
            ASSERT_GT(hidden_throat_count, 20);
            ASSERT_GT(steep_climb_count, 10);
            ASSERT_GT(steep_dive_count, 10);
            ASSERT_GT(outer_slope_pitch_count, 100);
        }
    } TEST_END();

    TEST_CASE("Issue #510: extending a short stem keeps the root and leaf shape intact") {
        using namespace ants::app::render3d;
        BakedGltfCpu plant;
        plant.bbox_min[1] = -0.1f;
        plant.bbox_max[1] = 0.4f;
        plant.size[1] = 0.5f;
        plant.canopy_material[1] = true;
        plant.vertices.resize(3);
        plant.vertices[0].py = -0.1f;
        plant.vertices[1].py = 0.2f;
        plant.vertices[2].py = 0.4f;
        plant.vertices[1].mat_idx = plant.vertices[2].mat_idx = 1u;
        fit_canopy_clearance(plant, 2.0f);
        ASSERT_EQ(plant.vertices[0].py, -0.1f);
        ASSERT_GT((plant.vertices[1].py + 0.1f) * 2.0f * kMinCanopyScale, 1.70f);
        ASSERT_NEAR(plant.vertices[2].py - plant.vertices[1].py, 0.2f, 1e-5f);
        ASSERT_EQ(plant.bbox_max[1], plant.vertices[2].py);
        const float height = plant.size[1];
        fit_canopy_clearance(plant, 3.0f);
        ASSERT_EQ(plant.size[1], height);
    } TEST_END();

    if (!models_dir.empty()) {
        TEST_CASE("Issue #510: overhead leaves and petals clear walking ants and headgear") {
            using namespace ants::app::render3d;
            using ants::sim::AntType;
            ModelPackBundle pack;
            ASSERT_TRUE(pack.load_from_dir(models_dir, false, nullptr));
            auto vertex_y = [](const BakedGltfCpu& mesh, const RigidVertex& v, uint32_t row) {
                if (mesh.pose_rows == 0u) return v.py - mesh.bbox_min[1];
                const auto* y = mesh.pose_rgba32f.data() + (row * mesh.node_count + v.node_idx) * 12u + 4u;
                return y[0] * v.px + y[1] * v.py + y[2] * v.pz + y[3] - mesh.bbox_min[1];
            };
            const uint8_t* data = nullptr;
            size_t bytes = 0u;
            float tallest = 0.0f;
            constexpr const char* names[] = {"worker", "bomber", "fire", "thief", "combat", "swimmer"};
            static_assert(std::size(names) == UnitsRenderer3D::kAntClassCount);
            for (size_t i = 0; i < UnitsRenderer3D::kAntClassCount; ++i) {
                const float scale = UnitsRenderer3D::kAntScale * UnitsRenderer3D::class_scale_mul(static_cast<AntType>(i));
                for (const char* lod : {"_lod0.glb", "_lod1.glb"}) {
                    BakedGltfCpu ant;
                    ASSERT_TRUE(pack.ants_pack().read_entry(std::string("ant_") + names[i] + lod, data, bytes));
                    ASSERT_TRUE(bake_glb_cpu(data, bytes, true, ant));
                    bool walked = false;
                    for (const auto& clip : ant.clips) {
                        if (clip.key_lower != "walk" && clip.key_lower != "carrywalk") continue;
                        if (clip.key_lower == "walk") walked = true;
                        for (uint32_t f = 0; f < clip.frame_count; ++f) {
                            for (const auto& v : ant.vertices) {
                                tallest = std::max(tallest, scale * vertex_y(ant, v, clip.start_row + f));
                            }
                        }
                    }
                    ASSERT_TRUE(walked);
                }
            }
            ASSERT_GT(tallest, 1.0f);
            for (const char* name : {"clover1", "clover2", "clover3", "clover4", "clovers",
                                     "flower1a", "flower1b", "flower2a", "flower2b", "flower3a",
                                     "flower3b", "flower3c", "flower1", "dflower1"}) {
                const auto* metric = pack.find_item_by_name(name);
                ASSERT_TRUE(metric != nullptr);
                BakedGltfCpu plant;
                ASSERT_TRUE(pack.items_pack().read_entry(metric->id + ".glb", data, bytes));
                ASSERT_TRUE(bake_glb_cpu(data, bytes, false, plant, nullptr, 24.0f));
                fit_canopy_clearance(plant, metric->scale);
                float lowest = plant.size[1];
                bool found = false;
                for (const auto& v : plant.vertices) {
                    if (!plant.canopy_material[v.mat_idx]) continue;
                    found = true;
                    for (uint32_t row = 0; row < std::max(1u, plant.pose_rows); ++row) {
                        lowest = std::min(lowest, vertex_y(plant, v, row));
                    }
                }
                ASSERT_TRUE(found);
                const float clearance = lowest * metric->scale * kMinCanopyScale;
                if (clearance <= tallest + 0.05f) {
                    std::cerr << name << " clearance " << clearance << ", walking height " << tallest << '\n';
                }
                ASSERT_GT(clearance, tallest + 0.05f);
            }
        } TEST_END();

        TEST_CASE("Issue #217 & #468: passable-anchor obstacles shift cleanly while food & multi-tile props keep natural scale") {
            using namespace ants::app::render3d;
            ModelPackBundle pack;
            ASSERT_TRUE(pack.load_from_dir(models_dir, false, nullptr));
            std::set<uint16_t> checked;
            size_t placements = 0u;
            for (const char* map : {"TINY", "SMALL", "MEDIUM", "GAUNTLET", "TREASURE", "ISLANDS"}) {
                ants::assets::LevelData lvl;
                ASSERT_TRUE(lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/" + map + ".LVL"));
                ants::sim::SimulationEngine engine;
                engine.init(lvl, 42u);
                const auto& world = engine.get_world_state();
                for (uint32_t r = 0; r < lvl.height; ++r) {
                    for (uint32_t c = 0; c < lvl.width; ++c) {
                        const auto& tile = lvl.get_cell_layer2(c, r);
                        if ((tile.flags & 1u) == 0u || tile.tile_index >= lvl.tile_dictionary.size()) continue;
                        const auto* m = pack.find_item_by_name(lvl.tile_dictionary[tile.tile_index]);
                        if (!m || m->is_plant || m->is_bridge || tile.tile_index < 236u ||
                            (tile.tile_index >= 245u && tile.tile_index <= 248u)) continue;
                        const uint8_t* data = nullptr;
                        size_t bytes = 0u;
                        ASSERT_TRUE(pack.items_pack().read_entry(m->id + ".glb", data, bytes));
                        BakedGltfCpu cpu;
                        ASSERT_TRUE(bake_glb_cpu(data, bytes, false, cpu));
                        fit_whiz_sprite(cpu, *m);
                        const auto& anchor_cell = world.cells[static_cast<size_t>(r) * world.width + static_cast<size_t>(c)];
                        ants::app::SceneStructure obj{};
                        obj.kind = anchor_cell.is_food ? ants::app::SceneStructureKind::Food : ants::app::SceneStructureKind::StaticObject;
                        obj.tile_id = tile.tile_index;
                        obj.anchor_col = static_cast<int32_t>(c);
                        obj.anchor_row = static_cast<int32_t>(r);
                        float x = static_cast<float>(c) + m->ox;
                        float z = static_cast<float>(r) + m->oz;
                        float scale = m->scale;
                        fit_obstacle(world, obj, cpu.bbox_min, cpu.size, x, z, scale);
                        const bool solid = std::any_of(world.cells.begin(), world.cells.end(), [&](const auto& cell) {
                            return cell.static_solid && cell.interactive_id == obj.tile_id &&
                                   ((cell.anchor_x == obj.anchor_col && cell.anchor_y == obj.anchor_row) ||
                                    (&cell == &anchor_cell));
                        });
                        if (!solid && (lvl.get_cell_layer1(c, r).flags & 1u) == 0u) {
                            ASSERT_EQ(scale, m->scale);
                            ASSERT_EQ(x, static_cast<float>(c) + m->ox);
                            ASSERT_EQ(z, static_cast<float>(r) + m->oz);
                            continue;
                        }
                        ++placements;
                        checked.insert(tile.tile_index);
                        const float west = x + scale * cpu.bbox_min[0];
                        const float east = x + scale * cpu.bbox_max[0];
                        ASSERT_TRUE(scale >= 0.85f * m->scale && scale <= m->scale);
                        if (obj.kind == ants::app::SceneStructureKind::Food || anchor_cell.static_solid) {
                            ASSERT_EQ(scale, m->scale);
                        }
                        if (tile.tile_index == 377u) {
                            ASSERT_TRUE(c == 32u && r == 5u && (lvl.get_cell_layer1(c, r).flags & 1u) == 0u);
                            ASSERT_EQ(scale, m->scale);
                            ASSERT_EQ(z, 5.0f + m->oz);
                            ASSERT_TRUE(cpu.size[1] * scale <= 0.401f);
                            // Sprite 546 spans [-70,96) px from the drawing anchor.
                            ASSERT_NEAR(west, 32.0f - 70.0f / 32.0f, 0.01f);
                            ASSERT_NEAR(east, 35.0f, 0.01f);
                            const auto tip = std::min_element(cpu.vertices.begin(), cpu.vertices.end(),
                                [](const auto& a, const auto& b) { return a.px < b.px; });
                            ASSERT_TRUE(tip != cpu.vertices.end());
                            const float tip_y = z + scale * (tip->pz - kLift * (tip->py - cpu.bbox_min[1]));
                            ASSERT_NEAR(tip_y, 5.0f - 10.0f / 32.0f, 0.16f);
                        } else if (tile.tile_index == 373u && c == 29u && r == 5u) {
                            ASSERT_NEAR(east, 29.0f + 28.0f / 32.0f, 0.01f);
                            ASSERT_EQ(z, 5.0f + m->oz);
                        } else if (tile.tile_index == 389u) {
                            ASSERT_TRUE(c == 2u && r == 28u && (lvl.get_cell_layer1(c, r).flags & 1u) == 0u);
                            ASSERT_EQ(scale, m->scale);
                            ASSERT_EQ(x, 2.0f + m->ox);
                            ASSERT_EQ(z, 28.0f + m->oz);
                            // Sprite 558 spans [-37,28) px vertically. The angled
                            // tube must still cross row 28 after projection.
                            float top = 60.0f;
                            float bottom = 0.0f;
                            for (const auto& v : cpu.vertices) {
                                const float py = z + scale * (v.pz - kLift * (v.py - cpu.bbox_min[1]));
                                top = std::min(top, py);
                                bottom = std::max(bottom, py);
                            }
                            ASSERT_NEAR((top + bottom) * 0.5f, 28.0f - 4.5f / 32.0f, 0.01f);
                            ASSERT_TRUE(west > 0.0f && east < 4.0f && bottom > 28.0f);
                        }
                    }
                }
            }
            ASSERT_EQ(placements, 181u);
            for (unsigned id : {238u, 239u, 260u, 267u, 316u, 317u, 318u, 319u, 327u, 328u, 335u, 347u, 350u, 357u, 361u, 377u, 389u}) {
                ASSERT_TRUE(checked.count(static_cast<uint16_t>(id)) == 1u);
            }
        } TEST_END();
    }
}
