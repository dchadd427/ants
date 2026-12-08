#pragma once

// Core 3D world renderer coordinating the fixed 53-degree oblique orthographic projection,
// chunked instanced PBR terrain/water + shoreline banks, instanced 3D ants, instanced 221 map items,
// instanced 3D VFX (fire walls, bomb sparks, explosions, GAP-2 effects), directional PBR lighting,
// and throttled fog-gated shadow depth pass on the shared OpenGL 3.3 Core / WebGL2 context.

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/items_3d.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render3d/terrain_3d.hpp"
#include "ants_app/render3d/units_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/sim_engine.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ants::app::render3d {

struct Render3DStats {
    uint32_t draw_calls{0};
    uint32_t shadow_draw_calls{0};
    uint32_t terrain_draw_calls{0};
    uint32_t unit_draw_calls{0};
    uint32_t item_draw_calls{0};
    uint32_t vfx_draw_calls{0};
    uint32_t fire_spark_draw_calls{0};
    uint32_t terrain_chunks_drawn{0};
    uint32_t ant_instances{0};
    uint32_t item_instances{0};
    uint32_t active_lod{0};
    uint64_t approx_vram_bytes{0};
    bool shadow_updated_this_frame{false};
};

enum class LightingPreset : uint8_t {
    Day = 0,
    Sunset = 1,
    Night = 2,
    Twilight = 3,
    Overcast = 4,
    Storm = 5,
    Snow = 6
};

inline constexpr uint8_t kLightingPresetCount = 7u;

/// Deterministic sheet-lightning flash envelope & synced thunder scheduling sample for LightingPreset::Storm.
struct StormLightningSample {
    float flash{0.0f};               // [0, 1] smooth double-flicker sheet-lightning intensity
    uint32_t strike_index{0u};       // monotonically increments when each flash strike begins
    float thunder_delay_sec{0.95f};  // deterministic per-strike delay in [0.65, 1.35] s
    float thunder_intensity{0.68f};  // deterministic per-strike thunder loudness in [0.45, 0.90]
};

/// Evaluates the gentle periodic double-flicker sheet-lightning envelope (~9-15 s spacing, zero random jitter).
StormLightningSample evaluate_storm_lightning(float time_sec, uint32_t session_seed = 0u) noexcept;

enum class GraphicsQuality : uint8_t {
    Low = 0,
    Medium = 1,
    High = 2
};

#if defined(__EMSCRIPTEN__)
inline constexpr GraphicsQuality kDefaultGraphicsQuality = GraphicsQuality::Medium;
#else
inline constexpr GraphicsQuality kDefaultGraphicsQuality = GraphicsQuality::High;
#endif

struct Render3DViewParams {
    int32_t canvas_w{640};
    int32_t canvas_h{480};
    int32_t output_w{640};
    int32_t output_h{480};
    LayoutRect picture{0, 0, 640, 480};
    LayoutRect covered{0, 0, 640, 480};
    int32_t view_x{0};
    int32_t view_y{0};
    int32_t viewport_w{442};
    int32_t viewport_h{440};
    float cam_x_px{0.0f};
    float cam_y_px{0.0f};
    float zoom{1.0f};
    uint8_t hud_team_id{0};
    float time_sec{0.0f};
    bool show_tile_grid{false};
    LightingPreset lighting_preset{LightingPreset::Day};
    GraphicsQuality graphics_quality{kDefaultGraphicsQuality};
    bool shadows_enabled{true};
    uint32_t storm_seed{0u};
    FlyoverCamera3D flyover{};
};

/// Parameters for rendering the live 3D post-match victory/defeat podium stage using real .glb anthill(s) & ants.
struct PodiumStageParams {
    int32_t canvas_w{960};
    int32_t canvas_h{540};
    int32_t output_w{960};
    int32_t output_h{540};
    LayoutRect picture{0, 0, 960, 540};
    LayoutRect viewport_rect{0, 0, 960, 540};
    uint8_t winner_team_a{0};
    uint8_t winner_team_b{255};  // < 4 for allied victory (renders both allied hills & celebrating squads)
    bool victory{true};          // Golden-hour sunlight vs twilight-amber dusk
    bool waiting{false};
    bool stats_page{false};
    float time_sec{0.0f};
    float stage_focus_x{0.46f};  // NDC X where diorama center projects (+0.46 = right showcase zone, 0.0 = centered)
    float stage_focus_y{0.18f};  // NDC Y where diorama center projects (+0.18 = upper-right above honors cards)
};

/// Request to render one live animated real .glb 3D ant portrait directly into a frosted-glass UI medallion.
struct AntPortraitRequest {
    LayoutRect rect{};  // Destination rect in picture (canvas) coordinates
    uint8_t team_id{0};
    ants::sim::AntType ant_type{ants::sim::AntType::Combat};
    float time_sec{0.0f};
    float yaw_deg{20.0f};
    float phase_offset{0.0f};
    bool head_closeup{false};
    bool celebrate{false};
};

class Renderer3D {
public:
    // Fixed 53-degree oblique orthographic projection constants (sourced from Camera3D)
    static constexpr float kPitchDeg = kCameraPitchDeg;
    static constexpr float kSin53 = kSinTheta;
    static constexpr float kCos53 = kCosTheta;
    static constexpr float kLift = render3d::kLift;
#if defined(__EMSCRIPTEN__)
    static constexpr int32_t kShadowMapSize = 1024;
#else
    static constexpr int32_t kShadowMapSize = 4096;
#endif

    static constexpr int32_t shadow_map_size_for(GraphicsQuality quality) noexcept {
#if defined(__EMSCRIPTEN__)
        switch (quality) {
            case GraphicsQuality::Low:    return 512;
            case GraphicsQuality::Medium: return 768;
            case GraphicsQuality::High:   return 1024;
        }
        return 768;
#else
        switch (quality) {
            case GraphicsQuality::Low:    return 1024;
            case GraphicsQuality::Medium: return 2048;
            case GraphicsQuality::High:   return 4096;
        }
        return 4096;
#endif
    }

    Renderer3D() = default;
    ~Renderer3D();

    Renderer3D(const Renderer3D&) = delete;
    Renderer3D& operator=(const Renderer3D&) = delete;

    /// Discovers `assets/models_3d/` (or loads from `override_dir`), verifies packs, compiles shaders,
    /// and uploads terrain + ant models. Returns false cleanly when 3D assets or GL are unavailable.
    bool init(const std::string& data_root,
              const std::string& override_dir = {},
              std::string* error_out = nullptr);
    void shutdown() noexcept;
    bool initialized() const noexcept { return initialized_; }

    void on_level_changed() noexcept;
    size_t preload_level(const SceneLevelCache& level_cache,
                         const ants::assets::AssetArchive* archive,
                         const ants::sim::Grid* grid = nullptr);

    /// Sets optional custom RGB colony color overrides and updates the live GPU TeamColorBlock UBO.
    void set_team_colors(const CustomTeamColors& overrides);
    const CustomTeamColors& team_colors() const noexcept { return custom_team_colors_; }

    /// Renders the complete 3D world inside `view.covered`, restoring all GL state for subsequent 2D overlays.
    void render_world(const ants::sim::WorldState& world,
                      const ants::sim::Grid& grid,
                      const ants::assets::AssetArchive* archive,
                      const SceneLevelCache& level_cache,
                      const SceneList& scene,
                      const Render3DViewParams& view);

    /// Renders a live real-time 3D perspective podium stage (physical sky, sunlit/dusk meadow, winner's real .glb
    /// anthill(s) and celebrating animated .glb ant squad(s)) behind the frosted-glass Scorecard UI.
    void render_podium_stage(const PodiumStageParams& params);

    /// Renders crisp live animated real .glb 3D ant portraits directly into frosted-glass UI medallions
    /// using scoped glViewport/glScissor + depth-only clear so they composite cleanly inside cards.
    void render_ant_portraits(const std::vector<AntPortraitRequest>& requests,
                              int32_t canvas_w,
                              int32_t canvas_h,
                              int32_t output_w,
                              int32_t output_h,
                              const LayoutRect& picture);

    /// Renders the real `lunchbox.glb` 3D model inside a compact HUD badge well with studio 3-point lighting
    /// and a scoped depth-only clear so it composites cleanly over the frosted-glass badge.
    void render_hud_lunchbox_icon(const LayoutRect& well,
                                  float time_sec,
                                  int32_t canvas_w,
                                  int32_t canvas_h,
                                  int32_t output_w,
                                  int32_t output_h,
                                  const LayoutRect& picture);

    const Render3DStats& last_stats() const noexcept { return stats_; }
    const VfxFrameStats& last_vfx_stats() const noexcept { return vfx_data_.counts; }
    size_t loaded_item_model_count() const noexcept { return items_.loaded_model_count(); }
    uint32_t last_terrain_chunks_baked() const noexcept { return terrain_.last_chunks_baked(); }
    const std::string& assets_dir() const noexcept { return bundle_.directory(); }
    uint64_t approx_vram_bytes() const noexcept;
    bool has_start_sky_program() const noexcept { return static_cast<bool>(start_sky_prog_); }

    /// Exposed for unit testing GLSL 330 Core and GLSL ES 300 es preprocessing of 3D shaders.
    static const char* start_backdrop_sky_vs_source() noexcept;
    static const char* start_backdrop_sky_fs_source() noexcept;
    static const char* pbr_fs_source() noexcept;

private:
    bool init_shadow_target(int32_t size, std::string* error_out);
    bool init_shadow_fallback();
    void destroy_shadow_target() noexcept;
    bool ensure_scene_fbo(int32_t width, int32_t height);
    void destroy_scene_fbo() noexcept;
    void upload_instances(size_t& items_offset_out);
    void bind_instance_attribs(const GlModelAsset& asset, uint32_t base_instance);
    void draw_model_pass(const GlModelAsset& asset,
                         uint32_t base_instance,
                         uint32_t instance_count,
                         bool blend_pass,
                         bool is_jello,
                         float time_sec,
                         uint32_t& draw_calls_io);
    void draw_shadow_pass(size_t items_offset,
                          const float light_view_proj[16],
                          bool include_grass);

    ModelPackBundle bundle_;
    TextureLibrary3D tex_lib_;
    TerrainRenderer3D terrain_;
    UnitsRenderer3D units_;
    CustomTeamColors custom_team_colors_{};
    ItemsRenderer3D items_;
    VfxRenderer3D vfx_;

    GlShaderProgram pbr_prog_;
    GlShaderProgram shadow_prog_;
    GlShaderProgram contact_shadow_prog_;
    GlShaderProgram sky_prog_;
    GlShaderProgram start_sky_prog_;
    GlShaderProgram apron_prog_;
    gl::GLuint sky_vao_{0};

    gl::GLuint instance_vbo_{0};
    size_t instance_vbo_cap_{0};
    gl::GLuint contact_vao_{0};
    gl::GLuint contact_vbo_{0};
    std::vector<InstanceData3D> combined_instances_;

    gl::GLuint shadow_fbo_{0};
    gl::GLuint shadow_tex_{0};
    gl::GLuint shadow_fallback_tex_{0};
    int32_t shadow_map_size_{shadow_map_size_for(kDefaultGraphicsQuality)};
    float cached_light_vp_[16]{};
    float last_shadow_cx_{-1e9f};
    float last_shadow_cz_{-1e9f};
    float last_shadow_half_{-1.0f};
    uint64_t last_shadow_frame_{0};
    uint32_t last_shadow_match_ms_{UINT32_MAX};
    float last_shadow_time_sec_{-1e9f};
    uint32_t match_start_ms_{0};
    float last_shadow_key_dir_[3]{0.0f, 1.0f, 0.0f};
    bool last_shadow_fog_{false};
    uint8_t last_shadow_hud_team_{255u};
    LightingPreset last_shadow_lighting_{LightingPreset::Day};
    GraphicsQuality last_shadow_quality_{kDefaultGraphicsQuality};
    bool last_shadow_grass_{false};
    size_t last_shadow_units_{0};
    size_t last_shadow_items_{0};
    uint64_t last_shadow_pose_hash_{0};
    bool shadow_valid_{false};
    bool shadow_target_failed_{false};
    int32_t failed_shadow_size_{0};

    // Lazy offscreen 3D scene FBO for crisp macOS Retina resolution-budget scaling (2D HUD stays native Retina)
    gl::GLuint scene_fbo_{0};
    gl::GLuint scene_color_tex_{0};
    gl::GLuint scene_depth_rbo_{0};
    int32_t scene_fbo_w_{0};
    int32_t scene_fbo_h_{0};
    bool scene_fbo_failed_{false};
    int32_t failed_scene_fbo_w_{0};
    int32_t failed_scene_fbo_h_{0};

    std::vector<TerrainGlow> glows_;
    std::vector<WaterRipple> ripples_;
    std::vector<InstanceData3D> carried_lunchboxes_;
    VfxFrameData vfx_data_;

    uint64_t frame_id_{0};
    Render3DStats stats_{};
    bool level_items_preloaded_{false};
    bool level_grid_items_preloaded_{false};
    bool initialized_{false};
};

}  // namespace ants::app::render3d
