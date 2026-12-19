#pragma once

// Epic #339 Stage 2 Milestone C: live gameplay bridge from the game's SceneList / Grid / Camera3D onto the
// Stage 2B SDL_GPU 3D RHI (Gpu3DDevice + Gpu3DSceneRenderer).
//
//   Gpu3DWorldRenderer  - owns the per-world GPU resources on a device it borrows from SdlGpu2dBackend
//                         (or a headless device for tests):
//                         * terrain: R16_UNORM heightfield (sim elevation + water basins) and a procedural
//                           4-layer albedo array, re-uploaded only when the level or its terrain signature changes
//                         * water: merged per-row water rectangles from the Grid water mask
//                         * meshes: ant classes and map items from the models_3d GLB packs (baked to per-vertex
//                           color, rigid-node pose textures) or procedural fallbacks when no pack is installed
//                         * per frame: instanced ant / structure / plant / power-up / food batches and VFX
//                           (billboards, ground discs) from SceneList, with the exact team colors, facing
//                           yaw, animation pose rows and gl_clip_to_gpu_clip(Camera3D::vp_world)
//                         and records the Gpu3DSceneRenderer frame into a composite target (normally the
//                         SdlGpu2dBackend HUD canvas via begin_external_target()).
//
// Everything in the "pure helpers" block is GPU-free and unit-tested headlessly.

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/render3d/gpu3d_device.hpp"
#include "ants_app/render3d/gpu3d_scene.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_app/team_colors.hpp"

namespace ants::app::render3d {
struct BakedGltfCpu;
class ModelPackBundle;
}  // namespace ants::app::render3d

namespace ants::app::render3d::gpu {

// ------------------------------------------------------------------------------------------------
// Pure helpers (no GPU)
// ------------------------------------------------------------------------------------------------
inline constexpr uint32_t kGpuWorldAntClasses = 6u;
inline constexpr float kGpuWorldWaterDepth = 0.20f;   // basin depth under water tiles (tiles)
inline constexpr float kGpuWorldGlbAntScale = 1.40f;  // UnitsRenderer3D::kAntScale

/// One clip of a baked animation (rows in the pose texture).
struct Gpu3DClip {
    std::string key;  // lower-case clip name
    uint32_t start_row{0};
    uint32_t frame_count{1};
    float duration{0.0f};
};

/// CPU mesh in the Gpu3DModelVertex layout, from a GLB or procedural.
struct Gpu3DMeshCpu {
    std::vector<Gpu3DModelVertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t pose_width{0};          // texels per row (3 per node), 0 = rest pose
    uint32_t pose_rows{0};
    std::vector<float> pose_rgba32f;  // pose_width * pose_rows * 4 floats
    std::vector<Gpu3DClip> clips;
    std::array<float, 3> bbox_min{0.0f, 0.0f, 0.0f};
    std::array<float, 3> bbox_max{0.0f, 0.0f, 0.0f};

    const Gpu3DClip* find_clip(const char* key) const noexcept;
    bool valid() const noexcept { return !vertices.empty() && indices.size() >= 3u; }
};

enum class Gpu3DItemShape : uint8_t {
    Rock,      // static obstacles / map decor
    Food,      // food piles, lunchbox
    Anthill,   // team-tinted mound
    Plant,     // flowers / grass
    PowerUp,   // emissive crystal
    Bomb,      // team-tinted sphere
    FireBed,   // ember bed under fire walls
    Bridge,    // plank deck
    Count
};

/// Procedural ant (head / thorax / abdomen ellipsoids, six legs, antennae) in tiles, feet at y = 0, facing +Z.
/// The abdomen and legs are team slot 1 / 2. `ant_class` (AntType) varies proportions slightly.
Gpu3DMeshCpu make_procedural_ant_mesh(uint32_t ant_class);
/// Procedural map item (footprint about one tile, base at y = 0).
Gpu3DMeshCpu make_procedural_item_mesh(Gpu3DItemShape shape);

/// Decoded base-color texture lookup (by material index) used when baking GLB textures into vertex colors.
struct Gpu3DBakeTexture {
    int32_t width{0};
    int32_t height{0};
    const uint8_t* rgba{nullptr};  // sRGB RGBA8, rows from the top
};

/// Converts a CPU-baked GLB into the RHI layout: material base color (and, when given, the base texture
/// sampled at each vertex UV) is baked into the vertex color, team slots keep a neutral base so the
/// team color reads exactly, materials map onto the 8-entry frame table, opaque batches only.
bool convert_baked_glb(const BakedGltfCpu& cpu, const std::vector<Gpu3DBakeTexture>& material_textures,
                       Gpu3DMeshCpu& out);

/// Quantised material slot (index into Gpu3DFrame::materials) for a glTF metallic / roughness / emissive triple.
uint16_t material_slot_for(float metallic, float roughness, float emissive_luma) noexcept;

/// The 8-entry frame material table matching material_slot_for().
std::array<Vec4f, 8> world_material_table() noexcept;

/// Exact 8-way compass yaw (radians) of SceneAnt::facing (+Z = south = 0, +X = east = +pi/2).
float ant_facing_yaw(uint8_t facing) noexcept;

/// Clip key for a scene ant (subset of UnitsRenderer3D::select_clip_name): walk / carrywalk / swim / idle /
/// carryidle / idlewater / attack / hit / stunned / drown / death1..4 / blownup. `loops` tells whether it repeats.
const char* ant_clip_key(const SceneAnt& ant, bool& loops) noexcept;

/// Fractional pose row of a clip at `elapsed_sec` (wrapped when looping, clamped otherwise).
float clip_pose_row(const Gpu3DClip& clip, float elapsed_sec, bool loops) noexcept;

/// Heightfield + water mask of a level in render space (render y = gameplay y + lift).
struct Gpu3DHeightfield {
    uint32_t width{0};   // texels = map tiles
    uint32_t height{0};
    std::vector<uint16_t> texels;  // R16_UNORM, row-major from row 0 (north)
    float height_scale{1.0f};      // render y = texel / 65535 * height_scale
    float lift{kGpuWorldWaterDepth};  // render y of gameplay y = 0
    float water_level{0.0f};       // render y below which the terrain shader blends sand
    float water_surface{0.0f};     // render y of the water rectangles
    std::vector<Gpu3DWaterRect> water;  // merged per-row runs of water tiles
    uint64_t signature{0};
    bool has_elevation{false};

    /// Bilinear render-space height at (x, z) in tiles, matching the GPU's linear-clamp sample.
    float sample(float x_tiles, float z_tiles) const noexcept;
    /// Gameplay height (render height minus lift); 0 on flat maps away from water.
    float sample_gameplay(float x_tiles, float z_tiles) const noexcept { return sample(x_tiles, z_tiles) - lift; }
};

/// Hash of every cell's terrain type, surface and elevation (dirty tracking of the static terrain).
uint64_t terrain_signature(const ants::sim::Grid& grid) noexcept;
/// Builds the heightfield and the water rectangles of a level.
void build_heightfield(const ants::sim::Grid& grid, Gpu3DHeightfield& out);

/// Procedural tiling albedo layer (grass 0, dirt 1, rock 2, sand 3), `size` x `size` sRGB RGBA8.
std::vector<uint8_t> make_terrain_albedo_layer(uint32_t layer, uint32_t size);

/// Where the 3D world lands in the composite target, and the matching overlay projection.
struct Gpu3DWorldPlacement {
    SDL_Rect dst{0, 0, 0, 0};    // pixels inside the target (clamped)
    Mat4f crop{};                // clip-space crop when `dst` had to be clamped (identity otherwise)
    LayoutRect overlay_viewport{};  // full camera viewport relative to the canvas fit (OverlayProjection)
    float canvas_per_pixel_x{1.0f};
    float canvas_per_pixel_y{1.0f};
    bool valid{false};
};

/// Mirrors Renderer3D's backing-pixel viewport math: the camera view (view_x / view_y / viewport_w / viewport_h
/// inside `picture`) in canvas units is fitted into the output (target) pixels with CanvasLayout letterboxing.
Gpu3DWorldPlacement compute_world_placement(int32_t canvas_w, int32_t canvas_h, int32_t target_w, int32_t target_h,
                                            const LayoutRect& picture, int32_t view_x, int32_t view_y,
                                            int32_t viewport_w, int32_t viewport_h) noexcept;

/// Clip-space matrix that maps the NDC sub-rectangle [x0, x1] x [y0, y1] onto [-1, 1]^2 (z untouched).
Mat4f ndc_crop_matrix(float x0, float y0, float x1, float y1) noexcept;

// ------------------------------------------------------------------------------------------------
// Live world renderer
// ------------------------------------------------------------------------------------------------
struct Gpu3DWorldView {
    int32_t canvas_w{640};
    int32_t canvas_h{480};
    LayoutRect picture{0, 0, 640, 480};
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
    float render_scale{1.0f};
    bool shadows{true};
    FlyoverCamera3D flyover{};  // active = perspective menu backdrop instead of the 53-degree gameplay camera
};

struct Gpu3DWorldStats {
    uint32_t terrain_uploads{0};   // cumulative heightfield uploads (dirty tracking)
    uint32_t mesh_uploads{0};      // cumulative mesh uploads
    uint32_t ant_instances{0};
    uint32_t item_instances{0};    // structures + plants + power-ups + food
    uint32_t water_rects{0};
    uint32_t billboards{0};
    uint32_t discs{0};
    uint32_t model_batches{0};
    uint32_t draws{0};
    uint32_t passes{0};
    int32_t render_w{0};
    int32_t render_h{0};
    bool upscaled{false};
    bool glb_models{false};
};

class Gpu3DWorldRenderer {
public:
    Gpu3DWorldRenderer();
    ~Gpu3DWorldRenderer();
    Gpu3DWorldRenderer(const Gpu3DWorldRenderer&) = delete;
    Gpu3DWorldRenderer& operator=(const Gpu3DWorldRenderer&) = delete;

    /// Borrows `shared_device` (SdlGpu2dBackend::gpu_device()). `models_dir` empty = auto-discover the
    /// models_3d packs under `data_root`; no packs = procedural meshes (never an error).
    bool init(SDL_GPUDevice* shared_device, SDL_GPUTextureFormat composite_format, const std::string& data_root,
              const std::string& models_dir, std::string* error_out = nullptr);
    /// Creates and owns a window-less device (tests, offscreen renders).
    bool init_headless(const char* driver, bool debug_mode, SDL_GPUTextureFormat composite_format,
                       const std::string& data_root, const std::string& models_dir, std::string* error_out = nullptr);
    void shutdown() noexcept;
    bool initialized() const noexcept { return initialized_; }
    bool using_model_packs() const noexcept;

    void on_level_changed() noexcept;
    void set_team_colors(const CustomTeamColors& overrides) noexcept;

    /// Builds the Gpu3DFrame (terrain, models, water, VFX) for this frame. Exposed for tests.
    bool build_frame(const ants::sim::WorldState& world, const ants::sim::Grid& grid, const SceneList& scene,
                     const ants::assets::AssetArchive* archive, const Gpu3DWorldView& view, int32_t target_w,
                     int32_t target_h);
    /// Records the frame built by build_frame() into `target` on its own command buffer and submits it.
    bool render(const Gpu3DCompositeTarget& target, bool wait = false);
    /// build_frame() + render() into `target`, whose `dst` is replaced by the computed placement.
    bool render_world(const ants::sim::WorldState& world, const ants::sim::Grid& grid, const SceneList& scene,
                      const ants::assets::AssetArchive* archive, const Gpu3DWorldView& view,
                      Gpu3DCompositeTarget target);

    const Gpu3DFrame& frame() const noexcept { return frame_; }
    const Gpu3DWorldPlacement& placement() const noexcept { return placement_; }
    const Gpu3DWorldStats& stats() const noexcept { return stats_; }
    const Gpu3DHeightfield& heightfield() const noexcept { return heightfield_; }
    const std::string& last_error() const noexcept { return last_error_; }
    Gpu3DDevice& device() noexcept { return device_; }

    /// Gameplay-space terrain height (0 on flat maps) for camera picking on elevated maps.
    bool has_sim_elevation() const noexcept { return heightfield_.has_elevation; }
    float sample_sim_elevation(float wx_tiles, float wz_tiles) const noexcept;

    /// HUD canvas positions of the ground / an ant (same contract as Renderer3D::ground_point / ant_point).
    OverlayProjection::Point ground_point(int32_t px, int32_t py) const noexcept;
    OverlayProjection::Point ant_point(uint32_t id, int32_t px, int32_t py) const noexcept;

private:
    struct MeshGpu;
    struct Impl;

    bool finish_init(SDL_GPUTextureFormat composite_format, const std::string& data_root,
                     const std::string& models_dir, std::string* error_out);
    bool ensure_terrain(const ants::sim::Grid& grid);
    MeshGpu* ant_mesh(uint32_t ant_class);
    MeshGpu* item_mesh_by_index(int32_t item_idx);
    MeshGpu* shape_mesh(Gpu3DItemShape shape);
    bool upload_mesh(const Gpu3DMeshCpu& cpu, MeshGpu& out, const char* name);

    Gpu3DDevice device_;
    Gpu3DSceneRenderer scene_;
    std::unique_ptr<Impl> impl_;
    bool initialized_{false};
    SDL_GPUTextureFormat composite_format_{SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM};

    Gpu3DHeightfield heightfield_{};
    GpuTexture height_tex_;
    GpuTexture terrain_albedo_;
    bool terrain_dirty_{true};
    uint32_t frames_since_signature_{0};

    CustomTeamColors team_overrides_{};
    Gpu3DFrame frame_{};
    std::vector<Gpu3DModelBatch> batches_;
    Gpu3DWorldPlacement placement_{};
    OverlayProjection overlay_{};
    std::unordered_map<uint32_t, Vec3f> ant_anchors_;
    Gpu3DWorldStats stats_{};
    std::string last_error_;
};

}  // namespace ants::app::render3d::gpu
