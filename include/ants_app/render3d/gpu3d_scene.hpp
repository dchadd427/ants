#pragma once

// Epic #339 Stage 2 Milestone B: SDL_GPU 3D scene renderer built on the Gpu3D RHI.
//
// Frame order (one command buffer):
//   1. copy pass   - per-frame instance uploads (water, billboards, discs, beams)
//   2. shadow pass - depth-only directional shadow map: terrain heightfield + instanced models
//   3. scene pass  - HDR (RGBA16F) color + depth at the FSR render scale:
//                    terrain -> instanced PBR models -> water -> ground discs -> billboards -> beams
//   4. composite   - FSR 1 EASU+RCAS upscale (or a native blit) with tone mapping into the
//                    destination texture, normally SdlGpu2dBackend's RGBA8 HUD canvas, so the 2D HUD
//                    then draws on top and present() blits ONE canvas to ONE native swapchain.

#include <array>
#include <cstdint>
#include <vector>

#include "ants_app/render3d/gpu3d_device.hpp"

namespace ants::app::render3d::gpu {

// GPU constant blocks (must match gpu3d_common.hlsli byte for byte).
struct Gpu3DFrameVS {
    Mat4f view_proj;
    Mat4f light_view_proj;
    float eye_time[4];
    float cam_right[4];  // w = map width (tiles)
    float cam_up[4];     // w = map height (tiles)
    float terrain[4];    // height scale, grid cells, 1/height_w, 1/height_h
    float pose[4];       // width, rows, 1/width, 1/rows
    float world[4];      // surround margin, biome (garden/canyon/volcano), water surface y, lift
};
static_assert(sizeof(Gpu3DFrameVS) == 224u, "Gpu3DFrameVS must match HLSL cbuffer Gpu3dFrameVS");

struct Gpu3DFrameFS {
    float key_dir[4];
    float key_color[4];
    float sky_color[4];
    float ground_color[4];  // w = lift
    float fog_color[4];
    float eye_pos[4];
    float scene[4];         // height scale, time, map_w, map_h
    float team_colors[4][4];
    float materials[8][4];
    float environment[4];  // photo set loaded, camera up Y, reserved
    float world_fs[4];      // surround margin, biome (garden/canyon/volcano), water surface y, hyper_fx (0..1)
};
static_assert(sizeof(Gpu3DFrameFS) == 336u, "Gpu3DFrameFS must match HLSL cbuffer Gpu3dFrameFS");

struct Gpu3DCompositeFS {
    float src_size[4];
    float uv_rect[4];
    float post[4];
};
static_assert(sizeof(Gpu3DCompositeFS) == 48u, "Gpu3DCompositeFS must match HLSL cbuffer Gpu3dCompositeFS");

// Vertex / instance layouts (must match the HLSL input structs).
struct Gpu3DModelVertex {
    float pos[3];
    float normal[3];
    float uv[2];
    float color[4];
    uint16_t meta[4];  // node, team slot, material, flags (bit0 = has uv)
};
static_assert(sizeof(Gpu3DModelVertex) == 56u, "Gpu3DModelVertex layout");

struct Gpu3DModelInstance {
    float pos_yaw[4];     // xyz world, w yaw (radians)
    float anim_scale[4];  // pose row, last row of clip, scale, unused
    float team_meta[4];   // team id, tint strength, surface effect, water Y or custom item color flag
};
static_assert(sizeof(Gpu3DModelInstance) == 48u, "Gpu3DModelInstance layout");

struct Gpu3DWaterRect {
    float rect[4];    // x0, z0, width, depth
    float params[4];  // surface height, wave amplitude, opacity, unused
};

struct Gpu3DBillboard {
    float pos_size[4];  // centre, half size
    float color[4];
    float anim[4];      // age [0, 1], kind (0 smoke, 1 flame, 2 spark), spin, seed
};

struct Gpu3DDisc {
    float pos_radius[4];
    float color[4];
    float params[4];  // thickness, spin, kind (0 ring, 1 aura, 2 lava), dash count
};

struct Gpu3DBeam {
    float start_width[4];
    float end_seed[4];
    float color[4];
};

/// Scene draw order matching OpenGL #406 (Ground -> PowerUp -> Unit -> Overhead foliage/props).
enum class Gpu3DModelLayer : uint8_t {
    Ground = 0u,
    PowerUp = 1u,
    Unit = 2u,
    Overhead = 3u,
    Count = 4u
};

/// One instanced mesh draw (ants, items, props). Buffers / textures are owned by the caller.
struct Gpu3DModelBatch {
    const GpuBuffer* vertices{nullptr};   // Gpu3DModelVertex
    const GpuBuffer* indices{nullptr};    // uint16 or uint32
    uint32_t index_count{0};
    bool index32{false};
    const GpuBuffer* instances{nullptr};  // Gpu3DModelInstance
    uint32_t instance_count{0};
    const GpuTexture* pose_tex{nullptr};  // RGBA32F, 3 texels per node, one row per frame (nullptr = rest pose)
    uint32_t pose_rows{0};
    const GpuTexture* albedo_array{nullptr};  // optional R8G8B8A8_UNORM_SRGB 2D array (layer = meta.w or material .w)
    bool casts_shadow{true};
    Gpu3DModelLayer layer{Gpu3DModelLayer::Ground};
};

struct Gpu3DLighting {
    Vec3f dir_to_light{0.35f, 0.85f, 0.40f};
    Vec3f key_color{1.55f, 1.45f, 1.30f};
    Vec3f sky_color{0.30f, 0.36f, 0.46f};
    Vec3f ground_color{0.12f, 0.10f, 0.07f};
    Vec3f fog_color{0.62f, 0.70f, 0.80f};
    Vec3f clear_color{0.48f, 0.62f, 0.82f};
    float fog_density{0.0f};
    float shadow_strength{0.85f};
    float exposure{1.0f};
};

struct Gpu3DPhotoSet {
    GpuTexture albedo, normal, rh, garden;
};

struct Gpu3DTerrain {
    const Gpu3DPhotoSet* photos{nullptr};
    bool volcano{false};
    const GpuTexture* height_tex{nullptr};    // R16_UNORM, covers the whole map
    const GpuTexture* albedo_array{nullptr};  // R8G8B8A8_UNORM_SRGB 2D array, 8 layers (grass/dirt/rock/sand/mud/slate/mesa/moss)
    const GpuTexture* material_tex{nullptr};  // optional R8G8B8A8_UNORM rounded per-tile map (R sand/dirt, G mud, B slate, A shore/wet)
    float height_scale{1.0f};
    uint32_t grid_cells{128};                 // cells per side of the displaced grid
    float map_w_tiles{64.0f};
    float map_h_tiles{64.0f};
    float water_level{-1.0f};
    float water_surface{0.0f};                // render y of water surface (for underwater bed caustics)
    float lift{0.0f};                         // render y of gameplay y = 0
    float surround_margin{0.0f};              // outer backyard/canyon surround extension (tiles past map edge)
    bool is_canyon{false};                    // Grand Canyon sandstone strata + meandering gorge river
    float hyper_fx{0.0f};                     // wet-bank darkening + sunlit caustics + shoreline foam (0..1)
};

struct Gpu3DFrame {
    Mat4f view_proj{};       // SDL_GPU clip space (use gl_clip_to_gpu_clip on Camera3D matrices)
    Vec3f eye{0.0f, 40.0f, 40.0f};
    Vec3f cam_right{1.0f, 0.0f, 0.0f};
    Vec3f cam_up{0.0f, 1.0f, 0.0f};
    float time_sec{0.0f};
    Gpu3DLighting light{};
    bool shadows{true};
    Vec3f shadow_center{32.0f, 0.0f, 32.0f};
    float shadow_radius{48.0f};
    Gpu3DTerrain terrain{};
    const Gpu3DModelBatch* models{nullptr};
    uint32_t model_count{0};
    std::vector<Gpu3DWaterRect> water;
    std::vector<Gpu3DBillboard> billboards;
    std::vector<Gpu3DDisc> discs;
    std::vector<Gpu3DBeam> beams;
    std::array<Vec3f, 4> team_colors{{{0.85f, 0.18f, 0.12f}, {0.15f, 0.35f, 0.90f},
                                      {0.95f, 0.80f, 0.15f}, {0.25f, 0.75f, 0.30f}}};
    std::array<Vec4f, 8> materials{{{0.0f, 0.55f, 0.0f, -1.0f}, {0.0f, 0.35f, 0.0f, -1.0f},
                                    {0.9f, 0.30f, 0.0f, -1.0f}, {0.0f, 0.80f, 0.0f, -1.0f},
                                    {0.0f, 0.50f, 0.0f, -1.0f}, {0.0f, 0.50f, 0.0f, -1.0f},
                                    {0.0f, 0.50f, 0.0f, -1.0f}, {0.0f, 0.40f, 1.5f, -1.0f}}};
    float render_scale{1.0f};  // FSR 1 render scale in [0.5, 1.0]
    float sharpness{0.25f};    // RCAS strength
};

/// Where the composite lands: normally SdlGpu2dBackend's canvas (or any RGBA8 color target).
struct Gpu3DCompositeTarget {
    SDL_GPUTexture* texture{nullptr};
    SDL_GPUTextureFormat format{SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM};
    int32_t tex_w{0};
    int32_t tex_h{0};
    SDL_Rect dst{0, 0, 0, 0};  // destination rectangle inside the texture (pixels); empty = whole texture
    bool clear{false};         // clear the destination texture first (otherwise its contents are kept)
};

struct Gpu3DSceneStats {
    uint32_t passes{0};
    uint32_t draws{0};
    uint32_t instances{0};
    int32_t render_w{0};
    int32_t render_h{0};
    bool upscaled{false};
};

class Gpu3DSceneRenderer {
public:
    static constexpr uint32_t kShadowMapSize = 2048u;
    static constexpr uint32_t kBeamSegments = 16u;

    Gpu3DSceneRenderer() = default;
    ~Gpu3DSceneRenderer();
    Gpu3DSceneRenderer(const Gpu3DSceneRenderer&) = delete;
    Gpu3DSceneRenderer& operator=(const Gpu3DSceneRenderer&) = delete;

    /// Builds every pipeline (11 PSOs over 18 shaders), samplers, unit meshes and fallback textures.
    bool init(Gpu3DDevice& device, SDL_GPUTextureFormat composite_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    void shutdown();
    bool initialized() const noexcept { return device_ != nullptr; }
    uint32_t pipeline_count() const noexcept;
    const std::string& last_error() const noexcept { return last_error_; }

    /// Records the full frame into `ctx` (which must be recording and outside a pass).
    bool render(Gpu3DContext& ctx, const Gpu3DFrame& frame, const Gpu3DCompositeTarget& target);

    const Gpu3DSceneStats& stats() const noexcept { return stats_; }
    const GpuTexture& scene_color() const noexcept { return scene_color_; }

    /// Pure: packs the frame constants (exposed for headless tests).
    static Gpu3DFrameVS pack_frame_vs(const Gpu3DFrame& frame, const Mat4f& light_view_proj,
                                      float pose_w, float pose_rows, uint32_t height_w, uint32_t height_h) noexcept;
    static Gpu3DFrameFS pack_frame_fs(const Gpu3DFrame& frame) noexcept;
    /// Pure: unit-mesh generators (exposed for headless tests).
    static std::vector<float> make_terrain_grid_vertices(uint32_t cells);
    static std::vector<uint32_t> make_terrain_grid_indices(uint32_t cells);
    static std::vector<float> make_beam_ribbon_vertices(uint32_t segments);

private:
    bool ensure_targets(int32_t w, int32_t h);
    bool ensure_terrain_grid(uint32_t cells);
    bool ensure_dynamic(GpuBuffer& buf, uint32_t bytes, const char* name);

    Gpu3DDevice* device_{nullptr};
    std::string last_error_;
    SDL_GPUTextureFormat composite_format_{SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM};
    SDL_GPUTextureFormat hdr_format_{SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT};

    GpuPipeline sky_pso_;
    GpuPipeline terrain_pso_;
    GpuPipeline terrain_shadow_pso_;
    GpuPipeline model_pso_;
    GpuPipeline model_shadow_pso_;
    GpuPipeline water_pso_;
    GpuPipeline disc_pso_;
    GpuPipeline billboard_alpha_pso_;
    GpuPipeline billboard_add_pso_;
    GpuPipeline beam_pso_;
    GpuPipeline composite_easu_pso_;
    GpuPipeline composite_blit_pso_;

    GpuSampler point_clamp_;
    GpuSampler linear_clamp_;
    GpuSampler linear_repeat_;
    GpuSampler shadow_cmp_;

    GpuTexture shadow_map_;
    GpuTexture scene_color_;
    GpuTexture scene_depth_;
    int32_t target_w_{0};
    int32_t target_h_{0};

    GpuTexture flat_height_;      // 1x1 R16_UNORM zero
    GpuTexture default_mat_;      // 1x1 RGBA8 zero (no material mask / no wet bank)
    GpuTexture white_array_;      // 1x1x8 RGBA8 white
    GpuTexture identity_pose_;    // 3x1 RGBA32F identity rows

    GpuBuffer quad01_vb_;         // 6 corners in [0, 1]^2 (water)
    GpuBuffer quad11_vb_;         // 6 corners in [-1, 1]^2 (billboards, discs)
    GpuBuffer beam_vb_;
    uint32_t beam_vertex_count_{0};
    GpuBuffer grid_vb_;
    GpuBuffer grid_ib_;
    uint32_t grid_cells_{0};
    uint32_t grid_index_count_{0};

    GpuBuffer water_inst_;
    GpuBuffer billboard_inst_;
    GpuBuffer disc_inst_;
    GpuBuffer beam_inst_;

    Gpu3DSceneStats stats_{};
};

}  // namespace ants::app::render3d::gpu
