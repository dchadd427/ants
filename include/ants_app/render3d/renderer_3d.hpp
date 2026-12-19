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
#include "ants_app/render3d/tutorial_beacons_3d.hpp"
#include "ants_app/render3d/units_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/render3d/web_dynamic_res.hpp"
#include "ants_app/render3d/web_gpu_timer.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/sim_engine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#if defined(__EMSCRIPTEN__)
extern "C" int ants_web_is_mobile();
#endif

namespace ants::app::render3d {

#if defined(__EMSCRIPTEN__)
inline bool web_is_mobile_gpu() noexcept {
    return ants_web_is_mobile() != 0;
}
#else
inline constexpr bool web_is_mobile_gpu() noexcept {
    return false;
}
#endif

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
    uint64_t main_triangles{0};        // instanced model triangles submitted to the main colour pass (items + ants)
    uint64_t shadow_triangles{0};      // triangles submitted to the shadow-map pass this frame (0 when the cached map is reused)
    uint64_t terrain_triangles{0};     // terrain chunk triangles submitted this frame
    uint32_t instance_attrib_binds{0}; // per-asset vertex-buffer/instance-attribute binds (main + shadow)
    bool shadow_updated_this_frame{false};
    bool shadow_static_rebuilt_this_frame{false};  // desktop: the cached static shadow depth was re-rendered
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

/// Evaluates the deterministic storm lightning schedule (~7-11 s flash spacing, occasional ~1-in-3
/// cloud-to-ground strikes never on consecutive cycles, synced close/distant thunder, stateless & replay-safe).
StormLightningSample evaluate_storm_lightning(float time_sec, uint32_t session_seed = 0u) noexcept;

enum class GraphicsQuality : uint8_t {
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3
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
    zoom::Tilt tilt{};
    float cam_x_px{0.0f};
    float cam_y_px{0.0f};
    float zoom{1.0f};
    uint8_t hud_team_id{0};
    float time_sec{0.0f};
    bool show_tile_grid{false};
    LightingPreset lighting_preset{LightingPreset::Day};
    GraphicsQuality graphics_quality{kDefaultGraphicsQuality};
    float render_scale{1.0f};
#if defined(__EMSCRIPTEN__)
    bool shadows_enabled{false};
#else
    bool shadows_enabled{true};
#endif
    uint32_t storm_seed{0u};
    bool show_gpu_timings{false};
    bool defer_gpu_timer_end{false};
    FlyoverCamera3D flyover{};
    const std::vector<TutorialBeacon3D>* tutorial_beacons{nullptr};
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
    const TerrainRenderer3D& terrain() const noexcept { return terrain_; }
    OverlayProjection::Point ground_point(int32_t px, int32_t py) const noexcept {
        const float wx = static_cast<float>(px) / 32.0f;
        const float wz = static_cast<float>(py) / 32.0f;
        const float wy = terrain_.has_sim_elevation() ? terrain_.sample_sim_elevation(wx, wz) : 0.0f;
        return overlay_.project(wx, wy, wz);
    }
    OverlayProjection::Point ant_point(uint32_t id, int32_t px, int32_t py) const noexcept {
        const auto* a = units_.overlay_anchor(id);
        return a ? overlay_.project(a->x, a->y, a->z) : ground_point(px, py);
    }

    // Fixed 53-degree oblique orthographic projection constants (sourced from Camera3D)
    static constexpr float kPitchDeg = kCameraPitchDeg;
    static constexpr float kSin53 = kSinTheta;
    static constexpr float kCos53 = kCosTheta;
    static constexpr float kLift = render3d::kLift;
    static constexpr float kMaxShadowPanPad = 3.5f;
    static constexpr float kShadowEdgeGuard = 1.5f;
    static float shadow_half_extent(float half_w, float half_h) noexcept;
    static constexpr int32_t kShadowMapSize = 4096;
    static constexpr int32_t kWebDynShadowMapSize = 1024;

    static constexpr uint64_t web_dyn_shadow_vram_bytes() noexcept {
        return static_cast<uint64_t>(kWebDynShadowMapSize) * static_cast<uint64_t>(kWebDynShadowMapSize) * 4ull;
    }

    static constexpr uint64_t combine_shadow_pose_hashes(uint64_t unit_pose_hash,
                                                         uint64_t dynamic_item_pose_hash) noexcept {
        return unit_pose_hash ^ (dynamic_item_pose_hash * UINT64_C(0x9E3779B97F4A7C15));
    }

    static constexpr int32_t web_shadow_map_size_for(GraphicsQuality quality, bool is_mobile = false) noexcept {
        (void)is_mobile;
        switch (quality) {
            case GraphicsQuality::Low:    return 1024;
            case GraphicsQuality::Medium: return 1024;
            case GraphicsQuality::High:   return 2048;
            case GraphicsQuality::Ultra:  return 2048;
        }
        return 1024;
    }

    // The coarser grid also lands on whole texels of the finer power-of-two map.
    static constexpr int32_t shadow_snap_resolution_for(int32_t static_size, int32_t dyn_size,
                                                        bool split_dyn) noexcept {
        return (split_dyn && dyn_size > 0) ? (static_size < dyn_size ? static_size : dyn_size) : static_size;
    }

    static constexpr int32_t shadow_map_size_for(GraphicsQuality quality, bool is_mobile = false) noexcept {
#if defined(__EMSCRIPTEN__)
        return web_shadow_map_size_for(quality, is_mobile);
#else
        (void)is_mobile;
        switch (quality) {
            case GraphicsQuality::Low:    return 1024;
            case GraphicsQuality::Medium: return 2048;
            case GraphicsQuality::High:   return 4096;
            case GraphicsQuality::Ultra:  return 4096;
        }
        return 4096;
#endif
    }

    static constexpr int64_t web_pixel_budget_for(GraphicsQuality quality, bool is_mobile = false) noexcept {
        if (is_mobile) {
            switch (quality) {
                case GraphicsQuality::Low:    return 750000;
                case GraphicsQuality::Medium: return 1000000;
                case GraphicsQuality::High:   return 1600000;
                case GraphicsQuality::Ultra:  return 0;
            }
            return 1000000;
        }
        switch (quality) {
            case GraphicsQuality::Low:    return 1000000;
            case GraphicsQuality::Medium: return 1500000;
            case GraphicsQuality::High:   return 0;  // native 1:1 viewport resolution (no downscale/stretch)
            case GraphicsQuality::Ultra:  return 0;
        }
        return 1500000;
    }

    static constexpr float web_shadow_cadence_for(GraphicsQuality quality, bool is_mobile = false) noexcept {
        if (quality == GraphicsQuality::Low) return is_mobile ? 0.050f : 0.033f;
        if (quality == GraphicsQuality::Medium) return is_mobile ? 0.033f : 0.0f;
        return 0.0f;
    }

    static constexpr bool web_use_fxaa_for(GraphicsQuality quality) noexcept {
        return quality > GraphicsQuality::Low;
    }

    static constexpr int32_t web_msaa_samples_for(GraphicsQuality quality,
                                                  bool is_mobile,
                                                  int64_t vp_pixels,
                                                  int32_t max_samples = 4,
                                                  int32_t mask_slots_allocated = 0) noexcept {
        if (is_mobile || quality < GraphicsQuality::High || vp_pixels <= 0 || max_samples < 2) {
            return 0;
        }
        const int32_t desired =
            (quality >= GraphicsQuality::Ultra && vp_pixels <= 2200000 && mask_slots_allocated < 20) ? 4 : 2;
        return desired < max_samples ? desired : max_samples;
    }

    static constexpr uint64_t web_msaa_fbo_vram_bytes(int32_t width, int32_t height, int32_t samples) noexcept {
        if (width <= 0 || height <= 0 || samples <= 0) return uint64_t{0};
        // Multisampled RGBA8 color + DEPTH24 RBOs (samples * 8 B/px) + single-sampled RGBA8 resolve texture (4 B/px)
        return static_cast<uint64_t>(width) * static_cast<uint64_t>(height) *
               (static_cast<uint64_t>(samples) * uint64_t{8} + uint64_t{4});
    }

    struct SceneFboTarget {
        bool use_fbo{false};
        int32_t width{0};
        int32_t height{0};
    };

    /// Computes internal 3D scene FBO dimensions on WebGL2 while the canvas stays at 1:1 native
    /// `round(box_css * DPR)`. Explicit Render Resolution presets (720p..2160p) scale relative to
    /// the full canvas (`output_w x output_h`) and clamp cleanly to 1:1 native when preset >= box.
    static SceneFboTarget compute_web_scene_fbo_target(int32_t vp_w,
                                                       int32_t vp_h,
                                                       int32_t output_w,
                                                       int32_t output_h,
                                                       GraphicsQuality quality,
                                                       bool is_mobile,
                                                       int32_t explicit_target_w,
                                                       int32_t explicit_target_h) noexcept {
        if (vp_w <= 0 || vp_h <= 0) return {false, vp_w, vp_h};
        if (explicit_target_w > 0 && explicit_target_h > 0) {
            const int64_t ref_px = (output_w > 0 && output_h > 0)
                ? static_cast<int64_t>(output_w) * static_cast<int64_t>(output_h)
                : static_cast<int64_t>(vp_w) * static_cast<int64_t>(vp_h);
            const int64_t exp_px = static_cast<int64_t>(explicit_target_w) * static_cast<int64_t>(explicit_target_h);
            if (exp_px >= ref_px) return {false, vp_w, vp_h};
            const double sc = std::sqrt(static_cast<double>(exp_px) / static_cast<double>(ref_px));
            const int32_t tw = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(vp_w) * sc)), 64, vp_w);
            const int32_t th = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(vp_h) * sc)), 64, vp_h);
            return (tw < vp_w || th < vp_h) ? SceneFboTarget{true, tw, th} : SceneFboTarget{false, vp_w, vp_h};
        }
        const int64_t budget = web_pixel_budget_for(quality, is_mobile);
        const int64_t vp_px = static_cast<int64_t>(vp_w) * static_cast<int64_t>(vp_h);
        if (budget > 0 && vp_px > budget) {
            const double sc = std::sqrt(static_cast<double>(budget) / static_cast<double>(vp_px));
            const int32_t tw = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(vp_w) * sc)), 64, vp_w);
            const int32_t th = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(vp_h) * sc)), 64, vp_h);
            if (tw < vp_w || th < vp_h) return {true, tw, th};
        }
        return {false, vp_w, vp_h};
    }

    /// Extends compute_web_scene_fbo_target with dynamic resolution scaling (0.60..1.00) or the
    /// High ~1440p fallback cap when GPU timers are unavailable.
    static SceneFboTarget compute_web_scaled_fbo_target(int32_t vp_w,
                                                        int32_t vp_h,
                                                        int32_t output_w,
                                                        int32_t output_h,
                                                        GraphicsQuality quality,
                                                        bool is_mobile,
                                                        int32_t explicit_target_w,
                                                        int32_t explicit_target_h,
                                                        float dyn_scale,
                                                        bool timers_supported) noexcept {
        SceneFboTarget base = compute_web_scene_fbo_target(
            vp_w, vp_h, output_w, output_h, quality, is_mobile, explicit_target_w, explicit_target_h);
        if (vp_w <= 0 || vp_h <= 0) return base;
        if (explicit_target_w > 0 && explicit_target_h > 0) return base;
        if (!timers_supported && !is_mobile && quality == GraphicsQuality::High) {
            const int64_t vp_px = static_cast<int64_t>(vp_w) * static_cast<int64_t>(vp_h);
            if (vp_px > kWebHighFallbackPixelCap) {
                const double sc = std::sqrt(static_cast<double>(kWebHighFallbackPixelCap) / static_cast<double>(vp_px));
                const int32_t tw = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(vp_w) * sc)), 64, vp_w);
                const int32_t th = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(vp_h) * sc)), 64, vp_h);
                if (tw < vp_w || th < vp_h) return {true, tw, th};
            }
            return base;
        }
        const float clamped = std::clamp(dyn_scale, WebDynamicResController::kMinScale, WebDynamicResController::kMaxScale);
        if (clamped < 0.995f) {
            const int32_t tw = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base.width) * clamped)), 64, vp_w);
            const int32_t th = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base.height) * clamped)), 64, vp_h);
            if (tw < vp_w || th < vp_h) return {true, tw, th};
        }
        return base;
    }

    void set_web_resolution_cap(int32_t target_w, int32_t target_h) noexcept {
        if (target_w > 0 && target_h > 0) {
            web_target_w_ = target_w;
            web_target_h_ = target_h;
        } else {
            web_target_w_ = 0;
            web_target_h_ = 0;
        }
    }
    int32_t web_target_w() const noexcept { return web_target_w_; }
    int32_t web_target_h() const noexcept { return web_target_h_; }
    const WebGpuTimings& last_web_gpu_timings() const noexcept { return web_gpu_timer_.timings(); }
    float web_dynamic_res_scale() const noexcept { return web_dyn_res_.scale(); }
    void begin_web_hud_gpu_pass() noexcept { web_gpu_timer_.begin_pass(WebGpuPass::Hud); }
    void end_web_hud_gpu_pass_and_frame() noexcept {
        web_gpu_timer_.end_pass(WebGpuPass::Hud);
        web_gpu_timer_.end_frame();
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
    void set_hyperrealism_preview(bool enabled) noexcept;
    bool hyperrealism_preview() const noexcept;
    bool hyper_hdr_active() const noexcept { return hyper_active_; }
    bool load_hyper_photo_assets(const std::string& dir);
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

    /// Renders a real 3D power-up pickup model (`1=pu_bomb`, `2=pu_mason`, `3=pu_thief`, `4=pu_comb`, `5=pu_swim`)
    /// inside a compact HUD badge well with studio 3-point lighting (Issue #214).
    void render_hud_powerup_icon(const LayoutRect& well,
                                 uint8_t powerup_type,
                                 float time_sec,
                                 int32_t canvas_w,
                                 int32_t canvas_h,
                                 int32_t output_w,
                                 int32_t output_h,
                                 const LayoutRect& picture);

    const Render3DStats& last_stats() const noexcept { return stats_; }
    const VfxFrameStats& last_vfx_stats() const noexcept { return vfx_data_.counts; }
    const std::vector<uint8_t>& terrain_fog_bytes() const noexcept { return terrain_.fog_bytes(); }
    size_t loaded_item_model_count() const noexcept { return items_.loaded_model_count(); }
    /// Shared PBR texture arrays (layer usage / growth / fallback-overflow counters for diagnostics and tests).
    const TextureLibrary3D& texture_library() const noexcept { return tex_lib_; }
    const ItemsRenderer3D& items() const noexcept { return items_; }
    size_t last_dynamic_shadow_item_count() const noexcept { return items_.dynamic_shadow_instance_count(); }
    uint64_t last_dynamic_shadow_item_hash() const noexcept { return items_.dynamic_shadow_pose_hash(); }
    uint32_t last_terrain_chunks_baked() const noexcept { return terrain_.last_chunks_baked(); }
    const std::string& assets_dir() const noexcept { return bundle_.directory(); }
    uint64_t approx_vram_bytes() const noexcept;
    bool has_start_sky_program() const noexcept { return static_cast<bool>(start_sky_prog_); }

    /// Exposed for unit testing GLSL 330 Core and GLSL ES 300 es preprocessing of 3D shaders.
    static const char* start_backdrop_sky_vs_source() noexcept;
    static const char* start_backdrop_sky_fs_source() noexcept;
    static const char* pbr_fs_source() noexcept;
    static const char* fxaa_fs_source() noexcept;
    static const char* fsr1_fs_source() noexcept { return kWebFsr1Fs; }
    static const char* shadow_vs_source() noexcept;
    static const char* shadow_fs_source() noexcept;

private:
    bool init_shadow_target(int32_t size, std::string* error_out);
    bool init_shadow_fallback();
    void destroy_shadow_target() noexcept;
#if defined(__EMSCRIPTEN__)
    bool init_shadow_dyn_target();
    void destroy_shadow_dyn_target() noexcept;
    void draw_shadow_dyn_pass(size_t items_offset, const float light_view_proj[16], bool high_detail_units, int32_t weather_gear);
    void draw_earlyz_prepass(size_t items_offset,
                             const float view_proj[16],
                             int32_t weather_gear,
                             bool fog_enabled,
                             gl::GLuint fog_tex,
                             float map_w,
                             float map_h);
#endif
    bool ensure_scene_fbo(int32_t width, int32_t height);
    void destroy_scene_fbo() noexcept;
    bool ensure_scene_msaa_fbo(int32_t width, int32_t height, int32_t samples);
    void destroy_scene_msaa_fbo() noexcept;
#if defined(__EMSCRIPTEN__)
    bool ensure_scene_fxaa_fbo(int32_t width, int32_t height) {
        if (width <= 0 || height <= 0 || !gl::loaded()) return false;
        if (scene_fxaa_fbo_ != 0u && scene_fxaa_color_tex_ != 0u && scene_fxaa_fbo_w_ == width && scene_fxaa_fbo_h_ == height) return true;
        if (scene_fxaa_fbo_failed_ && failed_scene_fxaa_fbo_w_ == width && failed_scene_fxaa_fbo_h_ == height) return false;
        destroy_scene_fxaa_fbo();
        gl::gen_textures(1, &scene_fxaa_color_tex_);
        gl::gen_framebuffers(1, &scene_fxaa_fbo_);
        if (scene_fxaa_color_tex_ == 0u || scene_fxaa_fbo_ == 0u) {
            destroy_scene_fxaa_fbo();
            scene_fxaa_fbo_failed_ = true; failed_scene_fxaa_fbo_w_ = width; failed_scene_fxaa_fbo_h_ = height;
            return false;
        }
        gl::bind_texture(gl::kTexture2D, scene_fxaa_color_tex_);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), width, height, 0, gl::kRgba, gl::kUnsignedByte, nullptr);
        gl::bind_texture(gl::kTexture2D, 0u);
        gl::bind_framebuffer(gl::kFramebuffer, scene_fxaa_fbo_);
        gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, scene_fxaa_color_tex_, 0);
        const gl::GLenum color_buf = gl::kColorAttachment0;
        gl::draw_buffers(1, &color_buf);
        gl::read_buffer(gl::kColorAttachment0);
        const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        if (status != gl::kFramebufferComplete) {
            destroy_scene_fxaa_fbo();
            scene_fxaa_fbo_failed_ = true; failed_scene_fxaa_fbo_w_ = width; failed_scene_fxaa_fbo_h_ = height;
            return false;
        }
        scene_fxaa_fbo_w_ = width; scene_fxaa_fbo_h_ = height;
        scene_fxaa_fbo_failed_ = false; failed_scene_fxaa_fbo_w_ = 0; failed_scene_fxaa_fbo_h_ = 0;
        return true;
    }
    void destroy_scene_fxaa_fbo() noexcept {
        if (gl::loaded()) {
            if (scene_fxaa_fbo_ != 0u) gl::delete_framebuffers(1, &scene_fxaa_fbo_);
            if (scene_fxaa_color_tex_ != 0u) gl::delete_textures(1, &scene_fxaa_color_tex_);
        }
        scene_fxaa_fbo_ = 0u; scene_fxaa_color_tex_ = 0u;
        scene_fxaa_fbo_w_ = 0; scene_fxaa_fbo_h_ = 0;
        scene_fxaa_fbo_failed_ = false; failed_scene_fxaa_fbo_w_ = 0; failed_scene_fxaa_fbo_h_ = 0;
    }
#endif
    void draw_fsr1_upscale(gl::GLuint src_tex, int32_t src_w, int32_t src_h,
                           int32_t vp_x, int32_t vp_y, int32_t vp_w, int32_t vp_h,
                           float sharpness = 0.25f) noexcept {
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        gl::viewport(vp_x, vp_y, vp_w, vp_h);
        fsr1_prog_.use();
        fsr1_prog_.set_vec2("u_srcSize", static_cast<float>(std::max(1, src_w)), static_cast<float>(std::max(1, src_h)));
        fsr1_prog_.set_vec2("u_invSrcSize",
                            1.0f / static_cast<float>(std::max(1, src_w)),
                            1.0f / static_cast<float>(std::max(1, src_h)));
        fsr1_prog_.set_float("u_sharpness", sharpness);
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, src_tex);
        gl::bind_vertex_array(sky_vao_);
        gl::draw_arrays(gl::kTriangles, 0, 3);
        gl::bind_texture(gl::kTexture2D, 0u);
        gl::use_program(0u);
    }
    void upload_instances(size_t& items_offset_out);
    void render_hud_item_icon(const char* item_name,
                              float base_yaw,
                              float eye_pitch_rad,
                              float dist_mul,
                              const LayoutRect& well,
                              float time_sec,
                              int32_t canvas_w,
                              int32_t canvas_h,
                              int32_t output_w,
                              int32_t output_h,
                              const LayoutRect& picture);
    void bind_instance_attribs(const GlModelAsset& asset, uint32_t base_instance);
    void upload_eyelid_uniforms(const GlModelAsset& asset);
    void draw_model_pass(const GlModelAsset& asset,
                         uint32_t base_instance,
                         uint32_t instance_count,
                         bool blend_pass,
                         bool is_jello,
                         float time_sec,
                         uint32_t& draw_calls_io);
    // Combined = one pass with every caster (web / fallback). Static = non-moving items + static debris into
    // shadow_static_tex_. Dynamic = ants, spinning power-ups and swaying grass on top of the blitted static depth.
    enum class ShadowPassMode : uint8_t { Combined, Static, Dynamic };
    void draw_shadow_pass(size_t items_offset,
                          const float light_view_proj[16],
                          bool include_grass,
                          bool high_detail_units = true,
                          ShadowPassMode mode = ShadowPassMode::Combined);

    ModelPackBundle bundle_;
    TextureLibrary3D tex_lib_;
    TerrainRenderer3D terrain_;
    UnitsRenderer3D units_;
    OverlayProjection overlay_{};
    CustomTeamColors custom_team_colors_{};
    ItemsRenderer3D items_;
    VfxRenderer3D vfx_;

    GlShaderProgram pbr_prog_;
    GlShaderProgram pbr_hyper_prog_;  // desktop Early-Z zero-discard hyperrealism PBR variant (uses gl_ClipDistance[0])
    GlShaderProgram* active_pbr_prog_{&pbr_prog_};
    GlShaderProgram& active_pbr() noexcept { return active_pbr_prog_ != nullptr ? *active_pbr_prog_ : pbr_prog_; }
    GlShaderProgram shadow_prog_;
    GlShaderProgram contact_shadow_prog_;
    GlShaderProgram sky_prog_;
    GlShaderProgram start_sky_prog_;
    GlShaderProgram apron_prog_;
    GlShaderProgram podium_ground_prog_;
    GlShaderProgram canyon_prog_;
    gl::GLuint canyon_vao_{0}, canyon_vbo_{0};
    gl::GLsizei canyon_count_{0};
    // VOLCANO.LVL (#418): re-skinned caldera + vent cones, and the dynamic telegraph / lava pool decals.
    GlShaderProgram volcano_prog_;
    GlShaderProgram lava_fx_prog_;
    gl::GLuint volcano_vao_{0}, volcano_vbo_{0};
    gl::GLsizei volcano_count_{0};
    gl::GLuint lava_fx_vao_{0}, lava_fx_vbo_{0};
    uint64_t hazard_clock_key_{~uint64_t{0}};
    float hazard_clock_t0_{0.0f};
    float hazard_tick_frac(const ants::sim::Grid& grid, float time_sec);
    GlShaderProgram fxaa_prog_;
    GlShaderProgram fsr1_prog_;
    gl::GLuint sky_vao_{0};

    gl::GLuint instance_vbo_{0};
    size_t instance_vbo_cap_{0};
    gl::GLuint contact_vao_{0};
    gl::GLuint contact_vbo_{0};
    std::vector<InstanceData3D> combined_instances_;

    gl::GLuint shadow_fbo_{0};
    gl::GLuint shadow_tex_{0};
    // Desktop static shadow cache: depth of everything that does not move, blitted into shadow_tex_ each time
    // an ant moves so only the dynamic casters are redrawn. Bit-identical to a single combined pass.
    gl::GLuint shadow_static_fbo_{0};
    gl::GLuint shadow_static_tex_{0};
    bool shadow_static_valid_{false};
    uint64_t last_static_hash_{0};
    float shadow_cull_rect_[4]{0.0f, 1e6f, 0.0f, 1e6f};  // {x0, x1, z0, z1} tiles covered by the light box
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
#if defined(__EMSCRIPTEN__)
    gl::GLuint shadow_dyn_fbo_{0};
    gl::GLuint shadow_dyn_tex_{0};
    bool shadow_dyn_valid_{false};
    bool shadow_dyn_failed_{false};
    float last_shadow_dyn_time_sec_{-1e9f};
#endif

    // Lazy offscreen 3D scene FBO for crisp macOS Retina / WebGL2 resolution-budget & FXAA scaling (2D HUD stays native)
    bool ensure_hyper_hdr_fbo(int32_t w, int32_t h);
    bool ensure_hyper_upscale_fbo(int32_t w, int32_t h);
    void destroy_hyper_hdr_fbo() noexcept;
    void destroy_hyper_photo_and_debris() noexcept;
    void bind_hyper_pbr_extras(bool enabled, float time_sec);
    void bind_hyper_terrain_textures(bool enabled) const noexcept;
    void ensure_hyper_debris_for_level(const ants::sim::Grid& grid);
    // rect = {x0, x1, z0, z1} in tiles: only the 8x8-tile cells touching it are drawn. Bit m of kind_mask selects debris kind m.
    void draw_hyper_debris_shadow(const float light_vp[16], float time_sec, uint32_t kind_mask, const float rect[4]);
    void draw_debris_cells(int kind, const float rect[4], bool shadow_pass);
    void draw_hyper_debris(const float view_proj[16], const float light_vp[16], const float camera_pos[3],
                           const float key_dir[3], const float key_color[3], const float fill_dir[3],
                           const float fill_color[3], const float sky_color[3], const float ground_color[3],
                           float shadow_texel, float shadow_strength, bool use_shadow,
                           gl::GLuint shadow_tex, float time_sec, const float rect[4]);
    void composite_hyper_hdr(int32_t x, int32_t y, int32_t dst_w, int32_t dst_h, const LayoutRect& clip,
                             float depth_span, float near_plane, float far_plane, float radius,
                             const float view_proj[16], float cx, float cz, const float key_dir[3],
                             float time_sec);
    bool hyperrealism_preview_{false};
    bool hyper_active_{false};
    GlShaderProgram hyper_bloom_prog_, hyper_tone_prog_, hyper_post_prog_, hyper_debris_prog_, hyper_debris_shadow_prog_;
    gl::GLuint hyper_fbo_{}, hyper_color_tex_{}, hyper_depth_tex_{};
    gl::GLuint hyper_bloom_fbo_[2]{}, hyper_bloom_tex_[2]{};
    gl::GLuint hyper_tone_fbo_{}, hyper_tone_tex_{};  // Pass A (AO + bloom + AgX once per pixel) feeding Pass B (AA / lens)
    gl::GLuint hyper_upscale_fbo_{}, hyper_upscale_tex_{};  // Lazy RGBA8 Pass B target when render_scale < 1.0 (feeds FSR1)
    int32_t hyper_upscale_w_{0}, hyper_upscale_h_{0};
    gl::GLuint hyper_hdri_tex_{}, hyper_photo_albedo_{}, hyper_photo_normal_{}, hyper_photo_rh_{};
    bool hyper_has_chitin_photo_{false};
    gl::GLuint hyper_debris_vao_[4]{}, hyper_debris_vbo_[4]{}, hyper_debris_ibo_[4]{}, hyper_debris_inst_vbo_[4]{};
    uint32_t hyper_debris_index_count_[4]{}, hyper_debris_inst_count_[4]{};
    int32_t hyper_debris_grid_w_{0}, hyper_debris_grid_h_{0};
    uint64_t hyper_debris_grid_hash_{0};
    uint64_t hyper_debris_height_rev_{0};
    uint64_t hyper_debris_check_frame_{0};
    std::vector<uint32_t> hyper_debris_cell_start_[4];  // prefix sums over 8x8-tile cells (row-major), per debris kind
    int32_t hyper_debris_cells_x_{0}, hyper_debris_cells_y_{0};
    int32_t hyper_w_{}, hyper_h_{};
    gl::GLuint scene_fbo_{0};
    gl::GLuint scene_color_tex_{0};
    gl::GLuint scene_depth_rbo_{0};
    int32_t scene_fbo_w_{0};
    int32_t scene_fbo_h_{0};
    bool scene_fbo_failed_{false};
    int32_t failed_scene_fbo_w_{0};
    int32_t failed_scene_fbo_h_{0};
    int32_t web_target_w_{0};
    int32_t web_target_h_{0};
#if defined(__EMSCRIPTEN__)
    gl::GLuint scene_fxaa_fbo_{0};
    gl::GLuint scene_fxaa_color_tex_{0};
    int32_t scene_fxaa_fbo_w_{0};
    int32_t scene_fxaa_fbo_h_{0};
    bool scene_fxaa_fbo_failed_{false};
    int32_t failed_scene_fxaa_fbo_w_{0};
    int32_t failed_scene_fxaa_fbo_h_{0};
#endif
    WebGpuTimerRing web_gpu_timer_{};
    // Desktop profiler (ANTS_PERF_LOG=1): one summary line per ~2 s on stderr with the GPU pass split, draw calls and triangles.
    struct PerfLogState {
        bool checked{false};
        bool enabled{false};
        bool csv_header{false};
        int64_t window_start_ns{0};
        double cpu_ms_sum{0.0};
        uint32_t frames{0};
    } perf_log_{};
    void perf_log_begin_frame() noexcept;
    void perf_log_end_frame(double render_cpu_ms) noexcept;
    WebDynamicResController web_dyn_res_{};
    GraphicsQuality last_web_dyn_quality_{kDefaultGraphicsQuality};

    // Live-switchable WebGL2 MSAA renderbuffer FBO + matching RGBA8 single-sampled resolve FBO (zero reload on toggle)
    gl::GLuint scene_msaa_fbo_{0};
    gl::GLuint scene_msaa_color_rbo_{0};
    gl::GLuint scene_msaa_depth_rbo_{0};
    gl::GLuint scene_msaa_resolve_fbo_{0};
    gl::GLuint scene_msaa_resolve_tex_{0};
    int32_t scene_msaa_fbo_w_{0};
    int32_t scene_msaa_fbo_h_{0};
    int32_t scene_msaa_fbo_samples_{0};
    bool scene_msaa_fbo_failed_{false};
    int32_t failed_scene_msaa_w_{0};
    int32_t failed_scene_msaa_h_{0};
    int32_t failed_scene_msaa_samples_{0};
    int32_t max_msaa_samples_{4};

    std::vector<TerrainGlow> glows_;
    std::vector<WaterRipple> ripples_;
    std::vector<InstanceData3D> carried_lunchboxes_;
    VfxFrameData vfx_data_;
    StormLightningAnchor storm_lightning_anchor_{};

    uint64_t frame_id_{0};
    Render3DStats stats_{};
    bool level_items_preloaded_{false};
    bool level_grid_items_preloaded_{false};
    bool initialized_{false};
};

}  // namespace ants::app::render3d
