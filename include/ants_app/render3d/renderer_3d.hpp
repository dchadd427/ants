#pragma once

// Core 3D world renderer coordinating the fixed 53-degree oblique orthographic projection,
// chunked instanced PBR terrain/water + shoreline banks, instanced 3D ants, instanced 221 map items,
// instanced 3D VFX (fire walls, bomb sparks, explosions, GAP-2 effects), tall-object ant occlusion
// (Silhouette & Fade), directional PBR lighting, and throttled fog-gated shadow depth pass on the
// shared OpenGL 3.3 Core / WebGL2 context.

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
    uint32_t occlusion_draw_calls{0};
    uint32_t terrain_chunks_drawn{0};
    uint32_t ant_instances{0};
    uint32_t item_instances{0};
    uint32_t occluded_ant_instances{0};
    uint32_t active_lod{0};
    uint64_t approx_vram_bytes{0};
    bool shadow_updated_this_frame{false};
};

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
    OcclusionMode3D occlusion_mode{OcclusionMode3D::Silhouette};
};

class Renderer3D {
public:
    // Fixed 53-degree oblique orthographic projection constants (sourced from Camera3D)
    static constexpr float kPitchDeg = kCameraPitchDeg;
    static constexpr float kSin53 = kSinTheta;
    static constexpr float kCos53 = kCosTheta;
    static constexpr float kLift = render3d::kLift;
    static constexpr int32_t kShadowMapSize = 1024;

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

    /// Renders the complete 3D world inside `view.covered`, restoring all GL state for subsequent 2D overlays.
    void render_world(const ants::sim::WorldState& world,
                      const ants::sim::Grid& grid,
                      const ants::assets::AssetArchive* archive,
                      const SceneLevelCache& level_cache,
                      const SceneList& scene,
                      const Render3DViewParams& view);

    const Render3DStats& last_stats() const noexcept { return stats_; }
    const VfxFrameStats& last_vfx_stats() const noexcept { return vfx_data_.counts; }
    const std::string& assets_dir() const noexcept { return bundle_.directory(); }
    uint64_t approx_vram_bytes() const noexcept;

private:
    bool init_shadow_target(std::string* error_out);
    void destroy_shadow_target() noexcept;
    void upload_instances(size_t& items_offset_out, size_t& occluded_offset_out);
    void bind_instance_attribs(const GlModelAsset& asset, uint32_t base_instance);
    void draw_model_pass(const GlModelAsset& asset,
                         uint32_t base_instance,
                         uint32_t instance_count,
                         bool blend_pass,
                         bool is_jello,
                         float time_sec,
                         uint32_t& draw_calls_io);
    void draw_silhouette_pass(size_t occluded_offset,
                              const float view_proj[16],
                              const float camera_pos[3],
                              const float view_dir[3],
                              bool fog_enabled,
                              float map_w, float map_h);
    void draw_shadow_pass(size_t items_offset,
                          const float light_view_proj[16]);

    ModelPackBundle bundle_;
    TextureLibrary3D tex_lib_;
    TerrainRenderer3D terrain_;
    UnitsRenderer3D units_;
    ItemsRenderer3D items_;
    VfxRenderer3D vfx_;

    GlShaderProgram pbr_prog_;
    GlShaderProgram silhouette_prog_;
    GlShaderProgram shadow_prog_;

    gl::GLuint instance_vbo_{0};
    size_t instance_vbo_cap_{0};
    std::vector<InstanceData3D> combined_instances_;

    gl::GLuint shadow_fbo_{0};
    gl::GLuint shadow_tex_{0};
    float cached_light_vp_[16]{};
    float last_shadow_cx_{-1e9f};
    float last_shadow_cz_{-1e9f};
    float last_shadow_half_{-1.0f};
    uint64_t last_shadow_frame_{0};
    bool shadow_valid_{false};

    std::vector<TerrainGlow> glows_;
    std::vector<WaterRipple> ripples_;
    std::vector<InstanceData3D> carried_lunchboxes_;
    std::vector<float> fade_spots_;
    VfxFrameData vfx_data_;

    uint64_t frame_id_{0};
    Render3DStats stats_{};
    bool initialized_{false};
};

}  // namespace ants::app::render3d
