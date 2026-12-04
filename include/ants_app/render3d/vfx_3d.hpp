#pragma once

// Instanced 3D VFX Engine & Tall-Object Occlusion configuration for OpenGL 3.3 Core / WebGL2.
//
// Splits pure-CPU VFX emission, timing, fog-gating, and option parsing (testable without a GPU under
// SDL_VIDEODRIVER=dummy) from GPU instanced particle/billboard/disc draws:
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

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ants::app::render3d {

/// Tall-object ant occlusion readability mode (Owner Rule 7 side-by-side comparison).
enum class OcclusionMode3D : uint8_t {
    Silhouette = 0,  // Depth-fail (GL_GREATER) team-colored X-ray rim silhouette pass
    Fade       = 1,  // Smooth screen/ray-radius Bayer dither fade on occluding tall 3D props
    Off        = 2,  // Baseline: no occlusion treatment
};

/// Parses "silhouette", "fade", or "off" (ASCII case-insensitive). Returns false on invalid text.
bool parse_occlusion_mode_3d(std::string_view text, OcclusionMode3D& out) noexcept;

/// Reads `ANTS_OCCLUSION_3D` environment variable, falling back to `fallback` when unset or invalid.
OcclusionMode3D resolve_occlusion_mode_3d_env(OcclusionMode3D fallback = OcclusionMode3D::Silhouette) noexcept;

/// Canonical lowercase string name for an OcclusionMode3D value.
const char* occlusion_mode_3d_name(OcclusionMode3D mode) noexcept;

/// Axis-aligned world-space bounding box of a tall 3D prop that can occlude visible ants.
struct TallOccluder3D {
    float min_x{0.0f};
    float min_y{0.0f};
    float min_z{0.0f};
    float max_x{0.0f};
    float max_y{0.0f};
    float max_z{0.0f};
};

/// Returns true when the fixed 53-degree oblique camera ray from `(ax, ay, az)` along `kViewDir`
/// intersects `box` strictly in front of the ant (`t > 0.08f`), never expanding `max_z` forward.
bool is_point_occluded_by_aabb(float ax, float ay, float az,
                               const TallOccluder3D& box,
                               float pad_xz = 0.28f) noexcept;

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
};
static_assert(sizeof(FireEmitter3D) == 32u, "FireEmitter3D must be 32 bytes");

/// 32-byte instanced bomb-fuse sparkler emitter (2 x vec4, divisor = 1).
struct alignas(16) SparkEmitter3D {
    float x{0.0f}, y{0.0f}, z{0.0f}, radius{0.06f};
    float time{0.0f}, seed{0.0f}, intensity{1.0f}, pad{0.0f};
};
static_assert(sizeof(SparkEmitter3D) == 32u, "SparkEmitter3D must be 32 bytes");

/// 64-byte instanced 3D volumetric billboard particle (4 x vec4, divisor = 1).
/// kind: 0=fbm_fire, 1=volumetric_smoke_dust, 2=flash_star, 3=streak_droplet, 4=getpow_cocoon
struct alignas(16) VfxBillboard3D {
    float x{0.0f}, y{0.0f}, z{0.0f}, size{0.5f};
    float age{0.0f}, aspect{1.0f}, spin{0.0f}, seed{0.0f};
    float r{1.0f}, g{1.0f}, b{1.0f}, a{1.0f};
    float kind{0.0f}, param0{0.0f}, param1{0.0f}, fog_exempt{0.0f};
};
static_assert(sizeof(VfxBillboard3D) == 64u, "VfxBillboard3D must be 64 bytes");

/// 64-byte instanced ground-plane VFX disc/ring/reticle (4 x vec4, divisor = 1).
/// kind: 0=scorch_crater, 1=shockwave, 2=xmarks_target, 3=powerup_ring, 4=splash_ring, 5=golden_halo
struct alignas(16) VfxGroundDisc3D {
    float x{0.0f}, y{0.02f}, z{0.0f}, radius{0.6f};
    float age{0.0f}, spin{0.0f}, thickness{0.15f}, seed{0.0f};
    float r{1.0f}, g{1.0f}, b{1.0f}, a{1.0f};
    float kind{0.0f}, param0{0.0f}, param1{0.0f}, fog_exempt{0.0f};
};
static_assert(sizeof(VfxGroundDisc3D) == 64u, "VfxGroundDisc3D must be 64 bytes");

struct VfxGlowCandidate {
    TerrainGlow glow{};
    float priority{0.0f};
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
};

/// Pure-CPU per-frame collected 3D VFX data (zero GL dependencies).
struct VfxFrameData {
    std::vector<FireEmitter3D> fire_emitters;
    std::vector<SparkEmitter3D> spark_emitters;
    std::vector<VfxBillboard3D> alpha_billboards;
    std::vector<VfxBillboard3D> additive_billboards;
    std::vector<VfxGroundDisc3D> alpha_discs;
    std::vector<VfxGroundDisc3D> additive_discs;
    std::vector<VfxGlowCandidate> glows;
    std::vector<WaterRipple> ripples;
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
                  uint32_t* fire_spark_draws_out = nullptr);

    uint64_t approx_vram_bytes() const noexcept { return vram_bytes_; }

private:
    struct IndexRange {
        uint32_t first{0};
        uint32_t count{0};
    };

    bool build_fire_mesh();
    bool build_spark_mesh();
    bool build_quad_meshes();
    void ensure_vbo_capacity(gl::GLuint vbo, size_t& cap_bytes, size_t need_bytes);

    GlShaderProgram fire_prog_;
    GlShaderProgram spark_prog_;
    GlShaderProgram billboard_prog_;
    GlShaderProgram disc_prog_;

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

    uint64_t vram_bytes_{0};
    bool initialized_{false};
};

}  // namespace ants::app::render3d
