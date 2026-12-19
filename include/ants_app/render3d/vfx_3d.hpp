#pragma once

// Instanced 3D VFX Engine for OpenGL 3.3 Core / WebGL2.
//
// Splits pure-CPU VFX emission, timing, and fog-gating (testable without a GPU under
// SDL_VIDEO_DRIVER=dummy) from GPU instanced particle/billboard/disc draws:
//   - Volumetric Fire Walls (TILE_FIREWALL = 134) & Bomb Fuse Sparks (100..103 / 129..132): <= 4 instanced draws total
//   - Multi-stage Volumetric Bomb Explosions (bombex = 133, 680 ms) & Dud Sputters (bsputter = 1177, 1220 ms)
//   - Full GAP-2 3D VFX: battle, death1..4, sputter, dsplash, a?bu301 burn overlays, bump, xmarks,
//     getpow (CHD 55, 50% class swap cocoon + vertical burst), FD_* 0.78 s clamp, and instanced power-up glow rings.

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/terrain_3d.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_sim/ant_unit.hpp"
#include "ants_sim/sim_engine.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ants::app::render3d {

inline constexpr uint32_t kGetPowDurationMs = 770u;
inline constexpr uint32_t kGetPowSwapMs = 385u;  // exact 50% morph class swap point
inline constexpr float kFlowerDropperClampSec = 0.78f;

/// Resolves which 3D ant class model to draw during a `getpow` (CHD 55) morph clip (swaps at 50%).
ants::sim::AntType resolve_getpow_render_class(ants::sim::AntType prev_type,
                                               ants::sim::AntType new_type,
                                               uint32_t elapsed_ms) noexcept;

/// Clamps `FD_*` flower-dropper clip time cleanly to [0, 0.78 s] one-shot without wrap-around.
float clamp_flower_dropper_time_sec(uint32_t elapsed_ms) noexcept;

/// Returns true when a SceneEffect animation name is rendered natively in 3D by VfxRenderer3D.
bool vfx_3d_handles_effect(std::string_view anim_name) noexcept;

// ============================================================================
// GPU Instanced Payload Structs (strictly 16-byte aligned)
// ============================================================================

/// 32-byte instanced fire-wall emitter (2 x vec4, divisor = 1).
struct alignas(16) FireEmitter3D {
    float cx{0.0f}, min_y{0.0f}, cz{0.0f}, scale{1.0f};
    float half_x{0.23f}, h_span{0.87f}, half_z{0.18f}, time{0.0f};

    // Pack shroud permission into the scale sign to preserve the two-vec4 GPU layout.
    bool allows_shroud() const noexcept { return scale < 0.0f; }
    float abs_scale() const noexcept { return std::fabs(scale); }
};
static_assert(sizeof(FireEmitter3D) == 32u, "FireEmitter3D must be 32 bytes");

/// 32-byte instanced bomb-fuse sparkler emitter (2 x vec4, divisor = 1).
struct alignas(16) SparkEmitter3D {
    float x{0.0f}, y{0.0f}, z{0.0f}, radius{0.06f};
    float time{0.0f}, seed{0.0f}, intensity{1.0f}, allow_shroud{0.0f};
};
static_assert(sizeof(SparkEmitter3D) == 32u, "SparkEmitter3D must be 32 bytes");

/// 64-byte instanced 3D volumetric billboard particle (4 x vec4, divisor = 1).
/// kind: 0=fbm_fire, 1=volumetric_smoke_dust, 2=flash_star, 3=streak_droplet,
///       4=getpow_cocoon (param0=peak, param1=0:helical_column/1:outer_aura_veil), 5=rain_streak, 6=snow_flake
struct alignas(16) VfxBillboard3D {
    float x{0.0f}, y{0.0f}, z{0.0f}, size{0.5f};
    float age{0.0f}, aspect{1.0f}, spin{0.0f}, seed{0.0f};
    float r{1.0f}, g{1.0f}, b{1.0f}, a{1.0f};
    float kind{0.0f}, param0{0.0f}, param1{0.0f}, fog_exempt{0.0f};
};
static_assert(sizeof(VfxBillboard3D) == 64u, "VfxBillboard3D must be 64 bytes");

/// 64-byte instanced ground-plane VFX disc/ring/reticle (4 x vec4, divisor = 1).
/// kind: 0=scorch_crater, 1=shockwave, 2=xmarks_target, 3=powerup_ring, 4=splash_ring,
///       5=golden_halo (param0=0:floor_halo, param0=1:morph_shockwave_ring), 6=snow_puff
struct alignas(16) VfxGroundDisc3D {
    float x{0.0f}, y{0.02f}, z{0.0f}, radius{0.6f};
    float age{0.0f}, spin{0.0f}, thickness{0.15f}, seed{0.0f};
    float r{1.0f}, g{1.0f}, b{1.0f}, a{1.0f};
    float kind{0.0f}, param0{0.0f}, param1{0.0f}, fog_exempt{0.0f};
};
static_assert(sizeof(VfxGroundDisc3D) == 64u, "VfxGroundDisc3D must be 64 bytes");

/// Deterministic sheet-lightning & occasional cloud-to-ground strike sample for LightingPreset::Storm.
struct StormLightningSample {
    float flash{0.0f};               // [0, 1] smooth double-flicker atmospheric lightning intensity
    uint32_t strike_index{0u};       // monotonically increments when each flash strike begins
    float thunder_delay_sec{0.95f};  // deterministic per-strike delay (~0.25-0.55 s ground, ~0.75-1.40 s sheet)
    float thunder_intensity{0.68f};  // deterministic per-strike thunder loudness (~0.85-1.00 ground, ~0.45-0.72 sheet)
    bool is_ground_strike{false};    // true while an occasional cloud-to-ground strike is active (strike_age_sec in [0, 1.50))
    float bolt_intensity{0.0f};      // [0, 1] rapid double-flicker 3D bolt luminosity over [0, 0.48) s
    float strike_age_sec{-1.0f};     // seconds elapsed since ground strike impact in [0.0, 1.50), or -1.0 when inactive
    uint32_t strike_seed{0u};        // deterministic per-strike PRNG seed for bolt shape & placement
    float strike_u{0.5f};            // deterministic [0, 1) angular placement parameter
    float strike_v{0.5f};            // deterministic [0, 1) radial placement parameter
};

/// Persistent world-space anchor latched once at cloud-to-ground strike spawn so panning/zooming
/// keeps the bolt, forks, impact bloom, shockwaves, sparks, scorch, glow, and water ripple fixed on the map.
struct StormLightningAnchor {
    bool valid{false};
    bool has_target{false};
    uint32_t strike_index{0u};
    uint32_t strike_seed{0u};
    float sx{0.0f};
    float sz{0.0f};
    float ground_y{0.0f};
    bool landed_on_water{false};
    float view_scale{1.0f};
    float bolt_h{20.0f};
    float y_vis_top{12.0f};
    float fork_scale{1.0f};
};

/// 64-byte instanced 3D camera-facing capsule beam segment for storm lightning bolts (4 x vec4, divisor = 1).
/// `fog_exempt >= 1.5` marks a ground-relative Fire Ant solar beam: Y values are heights above terrain and
/// `strike_x/z` hold the lens-holder XZ (renderer samples terrain there for p0 and at p1 XZ for p1).
struct alignas(16) VfxLightningBeam3D {
    float x0{0.0f}, y0{0.0f}, z0{0.0f}, w0{0.12f};
    float x1{0.0f}, y1{0.0f}, z1{0.0f}, w1{0.12f};
    float r{0.88f}, g{0.96f}, b{1.00f}, a{1.0f};
    float core_sharp{9.0f}, strike_x{0.0f}, strike_z{0.0f}, fog_exempt{0.0f};
};
static_assert(sizeof(VfxLightningBeam3D) == 64u, "VfxLightningBeam3D must be 64 bytes");

struct VfxGlowCandidate {
    TerrainGlow glow{};
    float priority{0.0f};
};

/// Presentation-only cliff-fall touchdown dust & shockwave event emitted by UnitsRenderer3D.
struct CliffImpactVfx {
    uint32_t ant_id{0};
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    float drop_h{0.0f};
    float elapsed{0.0f};
};

struct VfxFrameStats {
    uint32_t fire_walls{0};
    uint32_t bomb_sparks{0};
    uint32_t explosions{0};
    uint32_t dud_sputters{0};
    uint32_t battles{0};
    uint32_t deaths{0};
    uint32_t sputters{0};
    uint32_t dsplashes{0};
    uint32_t burns{0};
    uint32_t bumps{0};
    uint32_t xmarks{0};
    uint32_t getpows{0};
    uint32_t powerup_rings{0};
    uint32_t fire_preignitions{0};
    uint32_t rain_drops{0};
    uint32_t rain_splashes{0};
    uint32_t lightning_strikes{0};
    uint32_t lightning_beams{0};
    uint32_t snow_flakes{0};
    uint32_t snow_puffs{0};
    uint32_t emotes{0};     // ants showing a Ctrl+1..4 emote cue (Issue #422)
};

/// Pure-CPU per-frame collected 3D VFX data (zero GL dependencies).
struct VfxFrameData {
    std::vector<FireEmitter3D> fire_emitters;
    std::vector<SparkEmitter3D> spark_emitters;
    std::vector<VfxBillboard3D> alpha_billboards;
    std::vector<VfxBillboard3D> additive_billboards;
    std::vector<VfxLightningBeam3D> lightning_beams;
    std::vector<VfxGroundDisc3D> alpha_discs;
    std::vector<VfxGroundDisc3D> additive_discs;
    std::vector<VfxGroundDisc3D> overlay_discs;
    std::vector<VfxGlowCandidate> glows;
    std::vector<WaterRipple> ripples;
    /// Index of the first `fire_emitters` entry whose Y is ground-relative (renderer adds terrain height).
    size_t ground_fire_begin{0u};
    VfxFrameStats counts{};

    void clear() noexcept;
};

/// Pure-CPU VFX collector driven strictly by fog-gated SceneList (plus optional WorldState double-check).
/// Pre-collected fire & spark emitters from ItemsRenderer3D are merged when provided, or synthesized from
/// SceneList structures when `pre_fire`/`pre_sparks` are null (pure-CPU testing).
void collect_vfx_frame(const SceneList& scene,
                       const ants::sim::WorldState* world_fog_guard,
                       float min_tx, float max_tx,
                       float min_tz, float max_tz,
                       float time_sec,
                       const std::vector<FireEmitter3D>* pre_fire,
                       const std::vector<SparkEmitter3D>* pre_sparks,
                       VfxFrameData& out,
                       bool include_pollen = true,
                       int32_t quality = 2,
                       uint8_t viewer_team_id = 0u);

/// Append after terrain lifting. Both the jet and its target use world-space heights.
void collect_extinguisher_spray(const SceneList& scene, const ants::sim::WorldState* world,
                                const TerrainRenderer3D* terrain, float time_sec, VfxFrameData& out);

/// Appends zoom-stable world-space 3D slanted falling rain streaks, ground/water splash rings, and optional
/// occasional cloud-to-ground 3D lightning bolts + ground-impact VFX for LightingPreset::Storm.
/// Batched directly into `out` (zero extra draw calls when no ground bolt is active; +1 instanced draw during a bolt).
void collect_storm_rain_vfx(float min_tx, float max_tx,
                            float min_tz, float max_tz,
                            float map_w, float map_h,
                            float time_sec,
                            int32_t quality,
                            float lightning_flash,
                            const ants::sim::WorldState* world_fog_guard,
                            VfxFrameData& out,
                            const StormLightningSample* lightning_strike = nullptr,
                            StormLightningAnchor* lightning_anchor = nullptr);

/// Appends zoom-stable world-space gently swirling 3D soft snowflakes & subtle ground snow puffs for LightingPreset::Snow.
/// Batched directly into `out.alpha_billboards` and `out.alpha_discs` (zero extra draw calls/shaders).
void collect_snow_storm_vfx(float min_tx, float max_tx,
                            float min_tz, float max_tz,
                            float map_w, float map_h,
                            float time_sec,
                            int32_t quality,
                            float wind_gust,
                            const ants::sim::WorldState* world_fog_guard,
                            VfxFrameData& out);

/// Appends ground impact dust bursts & shockwave rings for ants slamming onto terrain after a cliff fall (#361).
void collect_cliff_impact_vfx(const std::vector<CliffImpactVfx>& impacts,
                              float min_tx, float max_tx,
                              float min_tz, float max_tz,
                              const ants::sim::WorldState* world_fog_guard,
                              VfxFrameData& out);

/// Height of the VOLCANO.LVL vent cones above their terrace, in tiles (#418; shared by the cone mesh and the VFX).
inline constexpr float kVolcanoConeHeight = 2.3f;

/// VOLCANO.LVL hazard VFX (#418): crater fire, warning flares, globule arcs, splash bursts, burning ants, steam,
/// deck updraft glow and terrain glows, all derived from `grid.hazards()`. `tick_frac` in [0, 1] smooths the 20 Hz
/// phase clock between simulation ticks. Every Y is ground-relative. Appends nothing on any other map.
void collect_volcano_vfx(const ants::sim::Grid& grid,
                         const ants::sim::WorldState* world,
                         float time_sec,
                         float tick_frac,
                         VfxFrameData& out);

/// Selects the top `max_glows` (<= 8) highest-priority glows closest to `(cam_cx, cam_cz)`.
void select_top_terrain_glows(const std::vector<VfxGlowCandidate>& candidates,
                              float cam_cx, float cam_cz,
                              size_t max_glows,
                              std::vector<TerrainGlow>& out);

/// OpenGL 3.3 Core / WebGL2 instanced 3D VFX renderer (<= 4 draws for fire+sparks, <= 8 draws total).
class VfxRenderer3D {
public:
    VfxRenderer3D() = default;
    ~VfxRenderer3D();

    VfxRenderer3D(const VfxRenderer3D&) = delete;
    VfxRenderer3D& operator=(const VfxRenderer3D&) = delete;

    bool init(std::string* error_out = nullptr);
    void shutdown() noexcept;
    bool initialized() const noexcept { return initialized_; }

    /// Uploads `data` and draws all 3D VFX in minimal instanced passes. Returns total draw calls executed.
    uint32_t draw(const VfxFrameData& data,
                  const float view_proj[16],
                  const float cam_right[3],
                  const float cam_up[3],
                  gl::GLuint fog_tex,
                  float map_w, float map_h,
                  bool fog_enabled,
                  uint32_t* fire_spark_draws_out = nullptr,
                  bool hyperrealism = false);

    uint64_t approx_vram_bytes() const noexcept { return vram_bytes_; }
    static const char* billboard_fs_source() noexcept;
    static const char* disc_fs_source() noexcept;
    static const char* lightning_fs_source() noexcept;

private:
    struct IndexRange {
        uint32_t first{0};
        uint32_t count{0};
    };

    bool build_fire_mesh();
    bool build_spark_mesh();
    bool build_quad_meshes();
    void stream_vbo(gl::GLuint vbo, size_t& peak_bytes, const void* ptr, size_t bytes);

    GlShaderProgram fire_prog_;
    GlShaderProgram spark_prog_;
    GlShaderProgram billboard_prog_;
    GlShaderProgram disc_prog_;
    GlShaderProgram lightning_prog_;

    // Fire particle template mesh + instanced emitters VBO
    gl::GLuint fire_vao_{0};
    gl::GLuint fire_vbo_{0};
    gl::GLuint fire_ibo_{0};
    gl::GLuint fire_inst_vbo_{0};
    size_t fire_inst_cap_{0};
    IndexRange fire_alpha_range_{};
    IndexRange fire_add_range_{};

    // Bomb sparkler template mesh + instanced emitters VBO
    gl::GLuint spark_vao_{0};
    gl::GLuint spark_vbo_{0};
    gl::GLuint spark_ibo_{0};
    gl::GLuint spark_inst_vbo_{0};
    size_t spark_inst_cap_{0};
    IndexRange spark_alpha_range_{};
    IndexRange spark_add_range_{};

    // Instanced camera-facing billboard VFX VAO/VBO
    gl::GLuint bb_vao_{0};
    gl::GLuint quad_vbo_{0};
    gl::GLuint bb_inst_vbo_{0};
    size_t bb_inst_cap_{0};

    // Instanced ground-plane disc/ring VFX VAO/VBO
    gl::GLuint disc_vao_{0};
    gl::GLuint disc_inst_vbo_{0};
    size_t disc_inst_cap_{0};

    // Instanced 3D camera-facing lightning bolt capsule-beam VAO/VBO
    gl::GLuint lightning_vao_{0};
    gl::GLuint lightning_inst_vbo_{0};
    size_t lightning_inst_cap_{0};

    uint64_t vram_bytes_{0};
    bool initialized_{false};
};

}  // namespace ants::app::render3d
