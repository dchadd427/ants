// Real hidden-window OpenGL 3.3 Core 3D world render smoke test on TREASURE.LVL.
// Verifies non-blank varied 3D RGB pixels inside map_view_rect(), zero GL errors, draw call budget (<= 150),
// non-zero ant & item instancing, LOD0/LOD1 zoom switching, fog-of-war gating, and frame timing / VRAM metrics.
// Under SDL_VIDEO_DRIVER=dummy (without --require-gl), runs the fallback checks and cleanly skips the GL block.

#include "ants_app/game_menu.hpp"
#include "ants_app/game_menu_panel.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/ant_blink.hpp"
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
#include "test_assert.hpp"
#include "cgltf.h"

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

uint32_t g_smoke_clock_ms = 1000u;
uint32_t smoke_clock_ms() { return g_smoke_clock_ms; }

}  // namespace

int main(int argc, char* argv[]) {
    bool require_gl = false;
    bool bench_retina = false;
    std::string photo_dir;
    std::string dump_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--require-gl") == 0) {
            require_gl = true;
        } else if (std::strcmp(argv[i], "--photo-dir") == 0 && i + 1 < argc) {
            photo_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--bench-retina") == 0) {
            bench_retina = true;
        } else if (std::strcmp(argv[i], "--dump-screenshots") == 0 && i + 1 < argc) {
            dump_dir = argv[++i];
        }
    }

    std::cout << "=== test_gl3d_smoke ===\n";

    // Part 1: Pure-CPU fallback check (runs everywhere, including under SDL_VIDEO_DRIVER=dummy)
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
        for (int f = 0; f < 60; ++f) {
            const float t = static_cast<float>(f) / 60.0f;
            InstanceData3D pu{};
            pu.x = 24.0f;
            pu.y = 0.08f + 0.055f * std::sin(t * 2.8f + 0.5f);
            pu.z = 28.0f;
            pu.yaw = t * 1.15f + 0.5f;
            pu.pose_row = std::fmod(t * 24.0f, 24.0f);
            pu.scale = 1.0f;
            const uint64_t item_hash = ItemsRenderer3D::mix_dynamic_shadow_instance(kItemSeed, 64, pu);
            const uint64_t combined = Renderer3D::combine_shadow_pose_hashes(kUnitSeed, item_hash);
            if (f > 0 && combined != prev_combined) {
                ++frame_changes;
            }
            prev_combined = combined;
        }
        // Every 60 FPS step rotates spin_yaw by 1.15/60 rad (~1.1 deg), advancing the quantized
        // shadow pose hash smoothly on every frame rather than stalling at ~1 Hz.
        ASSERT_EQ(frame_changes, 59);

        // An anchored flower can advance less than 1/8 of a row on a 144 Hz display.
        InstanceData3D flower{};
        uint64_t previous = 0;
        for (int frame = 0; frame < 144; ++frame) {
            flower.pose_row = static_cast<float>(frame) / 12.0f;
            const auto pose = ItemsRenderer3D::mix_dynamic_shadow_instance(kItemSeed, 420, flower);
            ASSERT_TRUE(frame == 0 || previous != pose);
            previous = pose;
        }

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

    TEST_CASE("Mobile WebGL2 quality budgets, shadow map sizes, and cadences keep desktop/native unchanged") {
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
        // paired with compact 1024x1024 dynamic ant shadow map (4 MiB).
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Low, false), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Medium, false), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::High, false), 2048);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Ultra, false), 2048);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Low, true), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Medium, true), 1024);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::High, true), 2048);
        ASSERT_EQ(Renderer3D::web_shadow_map_size_for(GraphicsQuality::Ultra, true), 2048);
        ASSERT_EQ(Renderer3D::web_dyn_shadow_vram_bytes(), 1024ull * 1024ull * 4ull);

        // Web pixel budgets: Desktop High & Ultra render at native 1:1 resolution (0); Low/Medium & Mobile stay capped.
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Low, false), 1000000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Medium, false), 1500000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::High, false), 0);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Ultra, false), 0);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Low, true), 750000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Medium, true), 1000000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::High, true), 1600000);
        ASSERT_EQ(Renderer3D::web_pixel_budget_for(GraphicsQuality::Ultra, true), 0);

        // Web shadow rebuild cadence: desktop Medium/High/Ultra run lockstep (0.0s); mobile Medium & desktop Low at 30 Hz (0.033s); mobile Low at 20 Hz (0.050s).
        ASSERT_NEAR(Renderer3D::web_shadow_cadence_for(GraphicsQuality::Low, false), 0.033f, 1e-5f);
        ASSERT_NEAR(Renderer3D::web_shadow_cadence_for(GraphicsQuality::Medium, false), 0.0f, 1e-5f);
        ASSERT_NEAR(Renderer3D::web_shadow_cadence_for(GraphicsQuality::High, false), 0.0f, 1e-5f);
        ASSERT_NEAR(Renderer3D::web_shadow_cadence_for(GraphicsQuality::Low, true), 0.050f, 1e-5f);
        ASSERT_NEAR(Renderer3D::web_shadow_cadence_for(GraphicsQuality::Medium, true), 0.033f, 1e-5f);
        ASSERT_NEAR(Renderer3D::web_shadow_cadence_for(GraphicsQuality::High, true), 0.0f, 1e-5f);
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

    const std::string models_dir = ants::app::render3d::discover_models_3d_dir({}, {});
    if (!models_dir.empty()) {
        TEST_CASE("Issue #376: both ant LODs flail, loop seamlessly and squash at impact") {
            using namespace ants::app::render3d;
            ModelPackBundle pack;
            ASSERT_TRUE(pack.load_from_dir(models_dir, false, nullptr));
            for (const std::string kind : {"worker", "combat", "bomber", "fire", "swimmer", "thief"}) {
                for (const char* lod : {"_lod0.glb", "_lod1.glb"}) {
                    const uint8_t* bytes = nullptr;
                    size_t len = 0u;
                    ASSERT_TRUE(pack.ants_pack().read_entry("ant_" + kind + lod, bytes, len));
                    BakedGltfCpu cpu;
                    ASSERT_TRUE(bake_glb_cpu(bytes, len, true, cpu));
                    const auto* fall = cpu.find_clip("fall");
                    const auto* splat = cpu.find_clip("splat");
                    ASSERT_TRUE(fall && splat);
                    ASSERT_GT(fall->frame_count, 4u);
                    const size_t stride = 12u * cpu.node_count;
                    auto row = [&](uint32_t r) { return cpu.pose_rgba32f.data() + r * stride; };
                    const float* first = row(fall->start_row);
                    ASSERT_TRUE(std::equal(first, first + stride, row(fall->start_row + fall->frame_count - 1u)));
                    cgltf_options options{};
                    cgltf_data* data = nullptr;
                    ASSERT_TRUE(cgltf_parse(&options, bytes, len, &data) == cgltf_result_success);
                    // Track a point on each moving segment. Joint origins alone can be fixed pivots.
                    auto displacement = [&](const char* rigid, const char* articulated, float y, float z) {
                        float peak = 0.0f;
                        for (size_t n = 0; n < data->nodes_count; ++n) {
                            const std::string_view name = data->nodes[n].name ? data->nodes[n].name : "";
                            if (name != rigid && name != articulated) continue;
                            for (uint32_t f = 1; f < fall->frame_count; ++f) {
                                const float* next = row(fall->start_row + f);
                                float d2 = 0.0f;
                                for (size_t axis = 0; axis < 3u; ++axis) {
                                    const size_t k = n * 12u + axis * 4u;
                                    const float d = (next[k+1] - first[k+1]) * y +
                                        (next[k+2] - first[k+2]) * z + next[k+3] - first[k+3];
                                    d2 += d * d;
                                }
                                peak = std::max(peak, std::sqrt(d2));
                            }
                        }
                        return peak;
                    };
                    const float arm = displacement("forearm_left", "Elbow left", 0.0f, 0.18f);
                    const float leg = displacement("leg_mid_right", "Ankle_mid_right", 0.0f, 0.0f);
                    const float feeler = displacement("antenna_left", "Move_feel_left", 0.16f, 0.06f);
                    float neck_drop = 0.0f;
                    for (size_t n = 0; n < data->nodes_count; ++n) {
                        const std::string_view name = data->nodes[n].name ? data->nodes[n].name : "";
                        if (name == "head_group" || name == "Neck pivot")
                            neck_drop = row(0)[12u*n+7u] - row(splat->start_row)[12u*n+7u];
                    }
                    cgltf_free(data);
                    ASSERT_GT(arm, 0.10f);
                    ASSERT_GT(leg, 0.10f);
                    if (kind != "fire") ASSERT_GT(feeler, 0.035f);
                    ASSERT_GT(neck_drop, 0.20f);

                    if (kind == "worker" && std::string_view(lod) == "_lod0.glb") {
                        // Rename Walk in an in-memory GLB copy to exercise a partially authored pack.
                        std::vector<uint8_t> authored(bytes, bytes + len);
                        const std::string walk = "\"Walk\"";
                        auto name = std::search(authored.begin(), authored.end(), walk.begin(), walk.end());
                        ASSERT_TRUE(name != authored.end());
                        std::memcpy(&*name, "\"Fall\"", walk.size());
                        BakedGltfCpu custom;
                        ASSERT_TRUE(bake_glb_cpu(authored.data(), authored.size(), true, custom));
                        ASSERT_EQ(custom.clips.size(), cpu.clips.size() - 1u);
                        ASSERT_TRUE(custom.find_clip("splat") && custom.find_clip("fall") && cpu.find_clip("walk"));
                        ASSERT_EQ(custom.find_clip("fall")->start_row, cpu.find_clip("walk")->start_row);
                    }
                }
            }
        } TEST_END();

        TEST_CASE("Issue #217: packed obstacle bounds stay inside official solid tiles") {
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
                        ants::app::SceneStructure obj{};
                        obj.tile_id = tile.tile_index;
                        obj.anchor_col = static_cast<int32_t>(c);
                        obj.anchor_row = static_cast<int32_t>(r);
                        float x = static_cast<float>(c) + m->ox;
                        float z = static_cast<float>(r) + m->oz;
                        float scale = m->scale;
                        fit_obstacle(world, obj, cpu.bbox_min, cpu.size, x, z, scale);
                        const bool solid = std::any_of(world.cells.begin(), world.cells.end(), [&](const auto& cell) {
                            return cell.static_solid && cell.interactive_id == obj.tile_id &&
                                   cell.anchor_x == obj.anchor_col && cell.anchor_y == obj.anchor_row;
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
                        const float north = z + scale * cpu.bbox_min[2];
                        const float south = z + scale * cpu.bbox_max[2];
                        ASSERT_TRUE(scale > 0.0f && scale <= m->scale);
                        if (tile.tile_index == 377u) {
                            ASSERT_TRUE(c == 32u && r == 5u && (lvl.get_cell_layer1(c, r).flags & 1u) == 0u);
                            ASSERT_TRUE(west > 31.0f && east < 35.0f && east - west > 3.8f);
                            ASSERT_TRUE(north > 3.0f && south < 5.0f);
                        }
                        for (int j = static_cast<int>(std::floor(north - 0.03f)); static_cast<float>(j) < south + 0.03f; ++j) {
                            for (int i = static_cast<int>(std::floor(west - 0.03f)); static_cast<float>(i) < east + 0.03f; ++i) {
                                ASSERT_TRUE(engine.grid().in_bounds(i, j));
                                const auto col = static_cast<uint32_t>(i);
                                const auto row = static_cast<uint32_t>(j);
                                ASSERT_TRUE((lvl.get_cell_layer1(col, row).flags & 1u) != 0u);
                                ASSERT_EQ(lvl.get_cell_layer2(col, row).tile_index, tile.tile_index);
                            }
                        }
                    }
                }
            }
            ASSERT_EQ(placements, 181u);
            for (unsigned id : {238u, 239u, 316u, 317u, 318u, 319u, 377u, 389u}) ASSERT_TRUE(checked.count(static_cast<uint16_t>(id)) == 1u);
        } TEST_END();
    }

    if (!require_gl && is_dummy_driver_env()) {
        std::cout << "  [SKIP] real OpenGL 3D render smoke test skipped under SDL_VIDEO_DRIVER=dummy\n";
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
        ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

        ants::assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));

        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        for (int t = 0; t < 20; ++t) sim.tick();

        ants::app::Gl2dBackend::configure_gl_attributes();
        SDL_Window* win = SDL_CreateWindow("ants_gl3d_smoke",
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
                // Ant 3: Red Fire Ant mid-PlacingFire (`afsf301`, frame 16 ~1280ms -> brass glass + golden beam + rising volumetric flames!)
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
                // Animated non-grass flowers intentionally refresh the cheap dynamic shadow overlay,
                // while sheet-lightning flashes MUST never rebuild the expensive cached static shadow map.
                ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_static_rebuilt_this_frame);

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
                    // A strike may add an ant instance (cheap dynamic overlay on the cached depth), but the lightning itself must\n                    // never force the expensive static shadow map to be re-rendered.\n                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_static_rebuilt_this_frame);\n                    ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);\n                    ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().lightning_strikes, 1u);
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
                    // A strike may add an ant instance (cheap dynamic overlay on the cached depth), but the lightning itself must\n                    // never force the expensive static shadow map to be re-rendered.\n                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_static_rebuilt_this_frame);\n                    ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);\n                    ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().lightning_strikes, 1u);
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

                // Switching back to Daylight restores 0 rain & 0 snow VFX and exact Day pixels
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
            ASSERT_EQ(box_cnt, 1u);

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

            // Issue #361: Live-frame unhurried 3D death choreography + elevated cliff skeleton + cliff-fall
            // parabolic gravity arc, tumbling animation, and touchdown impact dust VFX.
            {
                ants::sim::SimulationEngine elev_sim;
                elev_sim.init_test_world(32u, 32u, 361u, 600000u);
                for (int32_t y = 0; y < 32; ++y) {
                    for (int32_t x = 0; x < 32; ++x) {
                        elev_sim.set_tile_elevation(x, y, static_cast<int16_t>((y >= 3 && y <= 6 && x >= 10 && x <= 20) ? 720 : -95));
                    }
                }
                elev_sim.tick();

                TerrainRenderer3D elev_terrain;
                std::string terr_err;
                ASSERT_TRUE(elev_terrain.init(u_bundle.terrain_pack(), &terr_err));
                elev_terrain.sync_map_and_fog(elev_sim.grid(), elev_sim.get_world_state(), {}, false);
                ASSERT_TRUE(elev_terrain.has_sim_elevation());
                const float summit_h = elev_terrain.sample_hyper_height(15.5f, 5.5f + UnitsRenderer3D::kGroundAnchorZOffset);
                ASSERT_GT(summit_h, 2.50f);

                units_chk.reset_flight_tracks();
                const GlModelAsset* w_asset = units_chk.model(ants::sim::AntType::Worker, 0u);
                const GlModelAsset* std_sk = units_chk.ant_skeleton_model();
                ASSERT_TRUE(w_asset != nullptr && std_sk != nullptr);

                auto step_live_death = [&](float t_sec, bool include_sim_ant, uint32_t sim_elapsed_ms,
                                           uint32_t& out_ant, uint32_t& out_sk, size_t& out_boxes,
                                           float& out_sk_y, uint64_t& out_hash) {
                    ants::app::SceneList sc{};
                    sc.map_width = 32u;
                    sc.map_height = 32u;
                    if (include_sim_ant) {
                        ants::app::SceneAnt sa{};
                        sa.id = 601u;
                        sa.player_id = 0u;
                        sa.type = ants::sim::AntType::Worker;
                        sa.state = ants::sim::UnitState::Dead;
                        sa.facing = 2u;
                        sa.draw_x = 15 * 32 + 16;
                        sa.draw_y = 5 * 32 + 16;
                        sa.tile_x = 15;
                        sa.tile_y = 5;
                        sa.loco_clip = 102u;
                        sa.clip_elapsed_ms = sim_elapsed_ms;
                        sa.is_holding = true;
                        sc.ants.push_back(sa);
                    }
                    std::vector<WaterRipple> rip;
                    std::vector<InstanceData3D> boxes;
                    units_chk.collect(sc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, t_sec, rip, boxes,
                                      &elev_sim.grid(), 2, false, &elev_terrain);
                    out_ant = 0u;
                    out_sk = 0u;
                    out_sk_y = -99.0f;
                    for (const auto& dg : units_chk.draw_groups()) {
                        if (dg.asset == w_asset) out_ant += dg.instance_count;
                        if (dg.asset == std_sk) {
                            out_sk += dg.instance_count;
                            if (dg.instance_count > 0u) out_sk_y = units_chk.instances()[dg.base_instance].y;
                        }
                    }
                    out_boxes = boxes.size();
                    out_hash = units_chk.shadow_pose_hash();
                };

                uint32_t d_ant = 0u, d_sk = 0u;
                size_t d_box = 0u;
                float d_sk_y = 0.0f;
                uint64_t h_a = 0ull, h_b = 0ull;
                // Prime live clock at t = 10.00 s, then advance in smooth 0.05 s frames.
                float t_cur = 10.00f;
                step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                // Frame 0 of death at t = 10.05 s (live_frame = true -> registers linger_deaths_[601] with elapsed = 0.0)
                t_cur += 0.05f;
                step_live_death(t_cur, true, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 0u);
                ASSERT_EQ(d_box, 1u);

                // Advance to elapsed = 0.50 s: lay-down still playing slowly, lunchbox still held, 0 skeletons
                for (int i = 0; i < 10; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, true, static_cast<uint32_t>((i + 1) * 50), d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 0u);
                ASSERT_EQ(d_box, 1u);

                // Advance to elapsed = 0.90 s: ant still laying down (1.05 s), lunchbox now hidden (>= 0.78 s)
                for (int i = 0; i < 8; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, true, static_cast<uint32_t>(500 + (i + 1) * 50), d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 0u);
                ASSERT_EQ(d_box, 0u);

                // Sim removes the ant at kDeathMs (~0.95 s), advance to elapsed = 1.20 s:
                // BOTH cross-fading ant body (< 1.32 s) AND elevated cliff skeleton (>= 1.10 s) render!
                for (int i = 0; i < 6; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 1u);
                ASSERT_NEAR(d_sk_y, summit_h, 0.05f);

                // Advance to elapsed = 1.80 s: body gone (>= 1.32 s), skeleton resting on elevated cliff summit!
                for (int i = 0; i < 12; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 0u);
                ASSERT_EQ(d_sk, 1u);
                ASSERT_NEAR(d_sk_y, summit_h, 0.05f);

                // Advance into ground-sink phase (elapsed = 2.75 s): skeleton still active & shadow hash updates
                for (int i = 0; i < 19; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_b);
                }
                ASSERT_EQ(d_ant, 0u);
                ASSERT_EQ(d_sk, 1u);
                ASSERT_NE(h_a, h_b);

                // Advance past 3.15 s (elapsed = 3.25 s): skeleton cleanly vanished
                for (int i = 0; i < 10; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_b);
                }
                ASSERT_EQ(d_ant, 0u);
                ASSERT_EQ(d_sk, 0u);

                // Cliff-fall parabolic gravity arc + head-over-heels tumbling + impact dust burst VFX
                units_chk.reset_flight_tracks();
                const ants::sim::Grid* drop_grid = &elev_sim.grid();
                int32_t drop_x = 15;
                auto run_fall_frame = [&](float t_f, int32_t tile_y, ants::sim::UnitState st, int16_t drop_e,
                                          InstanceData3D& inst_out) {
                    ants::app::SceneList sc{};
                    sc.map_width = drop_grid->width();
                    sc.map_height = drop_grid->height();
                    ants::app::SceneAnt sa{};
                    sa.id = 602u;
                    sa.player_id = 1u;
                    sa.type = ants::sim::AntType::Worker;
                    sa.state = st;
                    sa.facing = 0u;
                    sa.draw_x = drop_x * 32 + 16;
                    sa.draw_y = tile_y * 32 + 16;
                    sa.tile_x = drop_x;
                    sa.tile_y = tile_y;
                    sa.flight_drop_elev = drop_e;
                    sc.ants.push_back(sa);
                    std::vector<WaterRipple> rip;
                    std::vector<InstanceData3D> boxes;
                    units_chk.collect(sc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, t_f, rip, boxes,
                                      drop_grid, 2, false, &elev_terrain);
                    inst_out = InstanceData3D{};
                    for (const auto& dg : units_chk.draw_groups()) {
                        if (dg.asset == w_asset && dg.instance_count > 0u) {
                            inst_out = units_chk.instances()[dg.base_instance];
                        }
                    }
                };
                InstanceData3D fall_inst{};
                auto playing = [&](const char* key) {
                    const auto* clip = w_asset->find_clip(key);
                    return clip && fall_inst.pose_row >= static_cast<float>(clip->start_row) &&
                        fall_inst.pose_row <= static_cast<float>(clip->start_row + clip->frame_count - 1u);
                };
                // Frame 0: ant standing on top of sheer cliff (y=5, summit_h > 2.5)
                run_fall_frame(20.00f, 5, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_GT(fall_inst.y, 2.50f);
                // Frame 1: knocked over sheer cliff to valley floor (y=8, height ~ 0.0)
                run_fall_frame(20.05f, 8, ants::sim::UnitState::Knockback, 815, fall_inst);
                // Mid-flight (+0.35 s into ~1.13 s plummet): still high in midair & tumbling head-over-heels!
                run_fall_frame(20.40f, 8, ants::sim::UnitState::Knockback, 815, fall_inst);
                ASSERT_GT(fall_inst.y, 1.50f);
                ASSERT_NEAR(fall_inst.flags, 2.0f, 1e-4f);
                ASSERT_LT(fall_inst.extra, -1.0f);
                ASSERT_TRUE(playing("fall"));
                const float first_cycle = fall_inst.pose_row;
                run_fall_frame(20.80f, 8, ants::sim::UnitState::Knockback, 815, fall_inst);
                ASSERT_NEAR(first_cycle, fall_inst.pose_row, 0.001f);
                const auto* fall_anchor = units_chk.overlay_anchor(602u);
                ASSERT_TRUE(fall_anchor != nullptr && fall_anchor->y > 1.50f);
                // Touchdown (+1.25 s): impact dust burst event emitted and collected into VFX discs & dust puffs
                run_fall_frame(21.30f, 8, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_TRUE(playing("splat"));
                ASSERT_EQ(units_chk.cliff_impacts().size(), 1u);
                VfxFrameData imp_vfx{};
                collect_cliff_impact_vfx(units_chk.cliff_impacts(), 0.0f, 32.0f, 0.0f, 32.0f, nullptr, imp_vfx);
                ASSERT_FALSE(imp_vfx.alpha_discs.empty());
                ASSERT_GE(imp_vfx.alpha_billboards.size(), 24u);
                run_fall_frame(21.65f, 8, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_FALSE(playing("splat"));
                ASSERT_EQ(units_chk.cliff_impacts().size(), 1u);

                // Issue #369: a ramp-sized knock-off (drop ~0.25 tile) gets a gentle back-lean, never the head-over-heels
                // somersault (the tilt terms all return to level at touchdown, so there is no landing pop).
                units_chk.reset_flight_tracks();
                run_fall_frame(30.00f, 7, ants::sim::UnitState::Idle, 0, fall_inst);
                run_fall_frame(30.05f, 8, ants::sim::UnitState::Knockback, 250, fall_inst);
                run_fall_frame(30.36f, 8, ants::sim::UnitState::Knockback, 250, fall_inst);
                ASSERT_NEAR(fall_inst.flags, 2.0f, 1e-4f);
                ASSERT_LT(fall_inst.extra, -0.10f);
                ASSERT_GT(fall_inst.extra, -0.60f);
                ASSERT_TRUE(playing("fall"));
                run_fall_frame(30.70f, 8, ants::sim::UnitState::Dead, 0, fall_inst);
                ASSERT_TRUE(playing("splat"));
                for (int k = 1; k <= 4; ++k)
                    run_fall_frame(30.70f + static_cast<float>(k) * 0.1f, 8, ants::sim::UnitState::Dead, 0, fall_inst);
                ASSERT_TRUE(playing("death3"));

                // A deck knock-off ends in sim Drowning, but still gets the cliff death presentation.
                ants::assets::LevelData gorge;
                ASSERT_TRUE(gorge.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/GRANDCANYON.LVL"));
                ants::sim::SimulationEngine crossing;
                crossing.init(gorge, 376u);
                drop_grid = &crossing.grid();
                const auto& deck = drop_grid->platforms()[1];
                drop_x = deck.col() + 1;
                elev_terrain.sync_map_and_fog(*drop_grid, crossing.get_world_state(), {}, false);
                units_chk.reset_flight_tracks();
                run_fall_frame(40.0f, deck.row, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_GT(fall_inst.y, 3.8f);
                run_fall_frame(40.1f, deck.row + 4, ants::sim::UnitState::Knockback, 720, fall_inst);
                run_fall_frame(40.6f, deck.row + 4, ants::sim::UnitState::Knockback, 720, fall_inst);
                ASSERT_TRUE(playing("fall"));
                ASSERT_GT(fall_inst.y, 3.0f);
                run_fall_frame(41.2f, deck.row + 4, ants::sim::UnitState::Drowning, 0, fall_inst);
                ASSERT_TRUE(playing("splat"));
                for (int k = 1; k <= 4; ++k)
                    run_fall_frame(41.2f + static_cast<float>(k) * 0.1f, deck.row + 4,
                                   ants::sim::UnitState::Drowning, 0, fall_inst);
                ASSERT_TRUE(playing("death3"));

                elev_terrain.shutdown();
            }

            // Verify 3D analytical ant eye blinking across all 6 ant classes (Idle, Walking, Carrying):
            // eyelid_closed_angle() > 0 drives collapse-free local +X eyelid hinge rotation via inst.phase in [0, 1].
            for (uint32_t cls = 0u; cls < static_cast<uint32_t>(UnitsRenderer3D::kAntClassCount); ++cls) {
                const auto atype = static_cast<ants::sim::AntType>(cls);
                const GlModelAsset* amodel = units_chk.model(atype, 0u);
                ASSERT_TRUE(amodel != nullptr);
                ASSERT_GT(amodel->eyelid_closed_angle(), 0.5f);
                const BakedClip* bclip = amodel->find_clip("blink");
                const BakedClip* iclip = amodel->find_clip("idle");
                const BakedClip* wclip = amodel->find_clip("walk");
                ASSERT_TRUE(bclip != nullptr);
                ASSERT_TRUE(iclip != nullptr);
                ASSERT_TRUE(wclip != nullptr);
                ASSERT_GE(bclip->duration, 2.60f);

                ants::app::SceneList bsc{};
                bsc.map_width = 32u;
                bsc.map_height = 32u;
                ants::app::SceneAnt ba{};
                // The Phase 5.5 scheduler gives every ant its own phase, so pick an entity id whose primary blink begins
                // right at t = 0 (active on [0.00, 0.24 s], closed hold on [0.0504, 0.18 s]) with no double blink at the
                // probe times below. Deterministic: the scheduler is a pure hash of (id, time).
                uint32_t blink_test_id = 0xFFFFFFFFu;
                for (uint32_t cand = 0u; cand < 4000000u; ++cand) {
                    namespace ab = ants::app::render3d::ant_blink;
                    if (ab::weight(cand, 0.0f) == 0.0f && ab::weight(cand, 0.003f) > 0.0f && ab::weight(cand, 0.30f) == 0.0f &&
                        ab::weight(cand, 0.50f) == 0.0f && ab::weight(cand, 4.30f) == 0.0f) {
                        blink_test_id = cand;
                        break;
                    }
                }
                ASSERT_TRUE(blink_test_id != 0xFFFFFFFFu);
                ba.id = blink_test_id;                ba.player_id = static_cast<uint8_t>(cls & 3u);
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

                // IdleWater across all astw direction clips (1002..1006):
                // smooth buoyant ~0.48x cycle -> snorkel-hover (1.20 s), smooth mid-rise (5.45 s),
                // head-peek float (6.90 s), plus organically varied cycle-to-cycle cadence.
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

                // Smooth mid-rise check (not an abrupt 180 ms snap)
                const float mid_peek = UnitsRenderer3D::eval_swimmer_idle_peek(
                    UnitsRenderer3D::swimmer_idle_water_clip_u(0u, 5.45f));
                ASSERT_GT(mid_peek, 0.25f);
                ASSERT_LT(mid_peek, 0.80f);

                rip.clear();
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 6.90f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const auto peek_inst = units_chk.instances()[0];
                ASSERT_GE(peek_inst.pose_row, static_cast<float>(idlew_clip->start_row));
                ASSERT_LE(peek_inst.pose_row, static_cast<float>(idlew_clip->start_row + idlew_clip->frame_count - 1u));
                ASSERT_NEAR(peek_inst.y, UnitsRenderer3D::kSwimmerIdlePeekDepthFrac * sw_scale, 0.03f);
                ASSERT_GT(peek_inst.y, hover_inst.y + 0.20f);  // head + shoulders surface above the waterline
                ASSERT_NEAR(peek_inst.z, 12.5f - 0.045f * sw_scale, 0.02f);

                // Varied cycle cadence: cycle 1 and cycle 2 durations must differ organically
                float prev_u = UnitsRenderer3D::swimmer_idle_water_clip_u(0u, 0.0f);
                std::vector<float> wrap_times;
                for (int step = 1; step <= 300; ++step) {
                    const float cur_t = static_cast<float>(step) * 0.1f;
                    const float cur_u = UnitsRenderer3D::swimmer_idle_water_clip_u(0u, cur_t);
                    if (cur_u < prev_u) {
                        wrap_times.push_back(cur_t);
                    }
                    prev_u = cur_u;
                }
                ASSERT_GE(wrap_times.size(), 2u);
                const float cyc1 = wrap_times[0];
                const float cyc2 = wrap_times[1] - wrap_times[0];
                ASSERT_GT(cyc1, 7.0f);
                ASSERT_GT(cyc2, 7.0f);
                ASSERT_GT(std::fabs(cyc1 - cyc2), 0.35f);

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

                // The idle swimmer's water ring follows the (Phase 5.4 buoyant) idle cadence, so sweep one full cycle for the
                // first frame that carries it instead of pinning a single timestamp.
                VfxFrameData vfx_peek{};
                for (int step = 0; step <= 400 && vfx_peek.alpha_discs.empty(); ++step) {
                    vfx_peek = VfxFrameData{};
                    collect_vfx_frame(wsc, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, static_cast<float>(step) * 0.05f, nullptr, nullptr, vfx_peek);
                }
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
                ASSERT_LT(units_chk.instances()[0].y, -0.45f);

                wsc.ants[0].state = ants::sim::UnitState::ExitingWater;
                wsc.ants[0].loco_clip = 992u;  // asgo301 (420 ms)
                wsc.ants[0].clip_elapsed_ms = 10u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_LT(units_chk.instances()[0].y, -0.35f);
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
                // Issue #406: the swimmer rides just under the surface (body + tank + snorkel visible). The old
                // -0.98 / -0.92 depths sank it a full ant-height, hiding everything but the snorkel and splash.
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerSwimDepthFrac, -0.40f, 1e-4f);
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerIdleHoverDepthFrac, -0.38f, 1e-4f);
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerWorkDepthFrac, -0.40f, 1e-4f);
                // A swimming ant's whole body stays within half an ant-height of the surface.
                ASSERT_GT(UnitsRenderer3D::kSwimmerSwimDepthFrac, -0.5f);
                ASSERT_GT(UnitsRenderer3D::kSwimmerIdleHoverDepthFrac, -0.5f);
                ASSERT_GT(UnitsRenderer3D::kSwimmerWorkDepthFrac, -0.5f);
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

                    auto render_weather_shot = [&](ants::app::render3d::LightingPreset preset,
                                                   const ants::sim::WorldState& wstate,
                                                   uint32_t clock_ms,
                                                   std::vector<uint8_t>& out_rgba,
                                                   const char* fname,
                                                   bool expect_shadow_update) {
                        renderer.set_lighting_preset_3d(preset);
                        renderer.pin_animation_clock(clock_ms);
                        renderer.begin_frame();
                        renderer.render_world(wstate, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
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
                    std::vector<uint8_t> day_empty, day_front, day_front_restored;
                    std::vector<uint8_t> snow_empty, snow_front, snow_back;
                    std::vector<uint8_t> rain_empty, rain_front, rain_back;

                    render_weather_shot(ants::app::render3d::LightingPreset::Day, empty_weather_world, 1200u, day_empty, nullptr, false);
                    render_weather_shot(ants::app::render3d::LightingPreset::Day, fworld, 1200u, day_front, "weather_day_classic_all6.png", true);

                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, empty_weather_world, 1200u, snow_empty, nullptr, true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, fworld, 1200u, snow_front, "weather_snow_all6_front.png", true);

                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, empty_weather_world, 1200u, rain_empty, nullptr, true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, fworld, 1200u, rain_front, "weather_rain_all6_front.png", true);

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

                    // Verify ant silhouettes exist in all 3 modes, weather outfits visibly expand silhouette coverage,
                    // and ant-masked pixels differ strongly across Day, Snow, and Storm.
                    const size_t day_ant_px = count_diff_pixels(day_front, day_empty, 18);
                    const size_t snow_ant_px = count_diff_pixels(snow_front, snow_empty, 18);
                    const size_t rain_ant_px = count_diff_pixels(rain_front, rain_empty, 18);
                    ASSERT_GT(day_ant_px, 12000u);
                    ASSERT_GT(snow_ant_px, day_ant_px + 400u);
                    // The storm grade darkens ants and background alike, so poncho coverage is measured against a darker diff
                    // threshold than Day; it must still be a full silhouette (>= 90% of Day). Day/Snow/Storm are separately
                    // proven distinct by the ant_diff_* assertions below.
                    ASSERT_GT(rain_ant_px, day_ant_px * 9u / 10u);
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

                // F2: Combat Ant sub-tick North walk step refreshes the 4K shadow map in lockstep
                // even with unchanged match_time_remaining_ms, while stationary frames reuse it.
                {
                    ants::sim::AntSnapshot ca{};
                    ca.id = 9101u;
                    ca.player_id = 0u;
                    ca.type = ants::sim::AntType::Combat;
                    // Idle pose: only the sub-tick position step may move this ant. A Walking ant also advances its gait clip every
                    // frame, which (correctly) refreshes the dynamic shadow overlay and is covered by the walking tests.
                    ca.state = ants::sim::UnitState::Idle;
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

                    render_step(916u);  // stationary -> cached shadow reused
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    med_w.ants[0].py -= 4;  // sub-tick -4 px (-1/8 tile) North walk step, same match clock
                    render_step(932u);
                    ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    // Stationary at the new position: the ant's smoothed render position keeps settling for a few frames,
                    // after which the cached shadow must be reused again (never refreshed forever).
                    bool shadow_reused_after_settle = false;
                    for (uint32_t settle = 0u; settle < 60u && !shadow_reused_after_settle; ++settle) {
                        render_step(948u + settle * 16u);
                        shadow_reused_after_settle = !renderer.renderer_3d()->last_stats().shadow_updated_this_frame;
                    }
                    ASSERT_TRUE(shadow_reused_after_settle);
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
            pan_world.fog_of_war_enabled = false;
            pan_world.match_time_remaining_ms = 600000u;
            // Animated food (including the cola), power-ups and idle ants invalidate the
            // dynamic shadow hash. Keep the map's static scenery for this no-motion pan.
            pan_world.ants.clear();
            ants::sim::Grid pan_grid = sim.grid();
            pan_grid.anthills_mut().clear();
            // Cola and meat also have animated shadows. The meat enters
            // the caster margin on frame four. Keep the sweep below intact.
            for (const auto& food : pan_grid.food_objects()) {
                if (food.stage_tile() == 276u || food.stage_tile() == 357u)
                    pan_grid.set_food_tile({food.col, food.row}, ants::sim::TILE_EMPTY);
            }
            for (uint32_t gy = 0u; gy < pan_grid.height(); ++gy) {
                for (uint32_t gx = 0u; gx < pan_grid.width(); ++gx) {
                    auto& cell = pan_grid.get_cell_mut(gx, gy);
                    if (cell.is_powerup) {
                        pan_grid.clear_powerup(static_cast<int32_t>(gx), static_cast<int32_t>(gy));
                    } else if (cell.has_food()) {
                        cell.interactive_id = ants::sim::TILE_EMPTY;
                        cell.is_food = false;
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

            // Multi-tile pan within shadow padding (~3.2 tiles Z, ~2.4 tiles X across 4 frames at 60 FPS):
            // 0 new item models, 0 terrain chunk bakes, AND 0 shadow map thrashing rebuilds!
            for (int f = 1; f <= 4; ++f) {
                if (f == 3) pan_world.match_time_remaining_ms -= 50u;  // 1 sim tick (< 100 ms throttle)
                renderer.camera().center_on(30 * 32 + f * 20, 30 * 32 + f * 26, level.width, level.height);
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
            renderer.camera().center_on(30 * 32 + 96, 30 * 32 + 128, level.width, level.height);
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

        // #379: a live deck changes position within one logical cell.
        // Terrain sampling and pointer projection must follow it every tick.
        {
            ants::assets::LevelData canyon;
            ASSERT_TRUE(canyon.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/GRANDCANYON.LVL"));
            ants::sim::SimulationEngine ferry;
            ferry.init(canyon, 379u);
            ferry.set_fog_of_war_enabled(false);
            renderer.set_level(canyon);
            auto& cam = renderer.camera();
            cam.center_on(22 * 32, 16 * 32, canyon.width, canyon.height);
            for (int frame = 1; frame <= 10; ++frame) {
                ferry.tick();
                renderer.begin_frame();
                renderer.render_world(ferry.get_world_state(), ferry.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                const auto& p = ferry.grid().platforms()[1];
                const float x = static_cast<float>(p.x256) / 256.0f;
                ASSERT_GT(cam.sample_elevation_tiles(x + .01f, 17.5f), 3.9f);
                ASSERT_EQ(cam.sample_elevation_tiles(x - .01f, 17.5f), 0.0f);
                ASSERT_EQ(cam.decks[1].x256, p.x256);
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

        // Exercise the real HDR transitions even when the optional photos are absent.
        renderer.set_hyperrealism_preview(true);
        if (!photo_dir.empty()) ASSERT_TRUE(renderer.load_hyper_photo_assets(photo_dir));
        // Same dimensions, different elevation texture layouts. Exercise both
        // transitions so stale masks cannot hide the mesas on a map change.
        for (const std::string name : {"GRANDCANYON", "VOLCANO", "GRANDCANYON"}) {
            ants::assets::LevelData mesa;
            ASSERT_TRUE(mesa.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/" + name + ".LVL"));
            ants::sim::SimulationEngine game;
            game.init(mesa, 446u);
            game.set_fog_of_war_enabled(false);
            renderer.set_level(mesa);
            renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(960, 540));
            renderer.camera().set_zoom(0.42f, 480, 270, mesa.width, mesa.height);
            renderer.camera().center_on(22 * 32, 18 * 32, mesa.width, mesa.height);
            renderer.begin_frame();
            renderer.render_world(game.get_world_state(), game.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
            if (!dump_dir.empty()) renderer.request_screenshot(dump_dir + "/" + name + ".png");
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        }
        renderer.set_level(level);
        ants::app::render3d::FlyoverCamera3D fly{};
        fly.active = true;
        fly.start_backdrop.enabled = true;
        renderer.set_flyover_camera(fly);
        renderer.begin_frame();
        renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        renderer.end_frame();
        renderer.clear_flyover_camera();
        ASSERT_TRUE(renderer.renderer_3d()->hyper_hdr_active());
        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        for (bool win_stage : {true, false}) {
            ants::app::render3d::PodiumStageParams stage{};
            stage.victory = win_stage;
            if (win_stage) stage.winner_team_b = 1u;
            renderer.begin_frame();
            ASSERT_TRUE(renderer.render_3d_podium_stage(stage));
            renderer.end_frame();
            ASSERT_TRUE(renderer.renderer_3d()->hyper_hdr_active());
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        }

        renderer.shutdown();
        SDL_DestroyWindow(win);
        SDL_Quit();
    } TEST_END();

    if (bench_retina) {
        TEST_CASE("Retina HiDPI (1512x982 logical) 3D frame-time benchmark across High/Medium/Low & Day/Storm/Snow") {
            ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));
            ants::assets::AssetArchive archive;
            ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
            ants::assets::LevelData level;
            ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/ISLANDS.LVL"));
            ants::sim::SimulationEngine sim;
            sim.init(level, 42u);
            for (int t = 0; t < 20; ++t) sim.tick();

            ants::app::Gl2dBackend::configure_gl_attributes();
            SDL_Window* win = SDL_CreateWindow("ants_retina_bench",
                                               1512, 982,
                                               SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY);
            ASSERT_TRUE(win != nullptr);
            if (win != nullptr) {
                int dw = 0, dh = 0;
                SDL_GetWindowSizeInPixels(win, &dw, &dh);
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
