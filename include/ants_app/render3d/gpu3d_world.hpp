#pragma once

#include "ants_app/render3d/deck_motion.hpp"

// Epic #339 Stage 2 Milestone C: live gameplay bridge from the game's SceneList / Grid / Camera3D onto the
// Stage 2B SDL_GPU 3D RHI (Gpu3DDevice + Gpu3DSceneRenderer).
//
//   Gpu3DWorldRenderer  - owns the per-world GPU resources on a device it borrows from SdlGpu2dBackend
//                         (or a headless device for tests):
//                         * terrain: R16_UNORM heightfield (sim elevation + water basins) and 2K PBR arrays with
//                           eight procedural fallback layers, re-uploaded only when the level or its terrain signature changes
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
#include "ants_sim/moving_platform.hpp"

namespace ants::app::render3d {
struct BakedGltfCpu;
struct ItemMetric;
class ModelPackBundle;
}  // namespace ants::app::render3d

namespace ants::app::render3d::gpu {

// ------------------------------------------------------------------------------------------------
// Pure helpers (no GPU)
// ------------------------------------------------------------------------------------------------
inline constexpr uint32_t kGpuWorldAntClasses = 6u;
inline constexpr uint32_t kGpuWorldTerrainLayers = 8u;
inline constexpr float kGpuWorldWaterDepth = 0.20f;           // basin depth under water tiles (tiles)
inline constexpr float kGpuWorldGlbAntScale = 1.40f;          // UnitsRenderer3D::kAntScale
inline constexpr float kGpuWorldCanyonRim = 3.912f;           // Grand Canyon mesa / moving-platform height (tiles)
inline constexpr float kGpuWorldSurroundMargin = 12.0f;       // outer backyard / canyon surround extension (tiles)
inline constexpr float kGpuWorldOverheadMinHeight = 0.60f;    // ItemsRenderer3D::kOverheadMinHeight (#406)
inline constexpr float kGpuWorldSwimmerSwimDepthFrac = -0.40f;   // #406 visible underwater swim depth
inline constexpr float kGpuWorldSwimmerHoverDepthFrac = -0.38f;  // #406 visible underwater idle hover depth
inline constexpr float kGpuWorldSwimmerPeekDepthFrac = -0.16f;   // #406 visible underwater idle peek depth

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
    Hedge,     // clustered perimeter foliage
    Count
};

/// Procedural ant (head / thorax / abdomen ellipsoids, six legs, antennae) in tiles, feet at y = 0, facing +Z.
/// The abdomen and legs are team slot 1 / 2. `ant_class` (AntType) varies proportions slightly.
Gpu3DMeshCpu make_procedural_ant_mesh(uint32_t ant_class);
/// Procedural map item (footprint about one tile, base at y = 0).
Gpu3DMeshCpu make_procedural_item_mesh(Gpu3DItemShape shape);

/// Decoded base-color texture lookup (by material index) used when converting GLB assets.
struct Gpu3DBakeTexture {
    int32_t width{0};
    int32_t height{0};
    const uint8_t* rgba{nullptr};  // sRGB RGBA8, rows from the top
};

/// Per-mesh RGBA8 sRGB 2D-array texture pack built from GLB base-color textures (Stage 2D per-pixel PBR).
struct Gpu3DTextureArrayCpu {
    uint32_t width{0};
    uint32_t height{0};
    uint32_t layers{0};
    std::vector<uint8_t> rgba;  // layers * width * height * 4 (sRGB RGBA8)

    bool valid() const noexcept {
        return width > 0u && height > 0u && layers > 0u &&
               rgba.size() == static_cast<size_t>(width) * height * layers * 4u;
    }
};

/// Converts a CPU-baked GLB into the RHI layout. When `out_textures` is provided and any material carries a
/// base-color texture, those textures are packed into a per-mesh 2D array for crisp per-pixel sampling in
/// ps_model (setting vertex meta[3]); otherwise textures are sampled into vertex colors as a lightweight fallback.
bool convert_baked_glb(const BakedGltfCpu& cpu, const std::vector<Gpu3DBakeTexture>& material_textures,
                       Gpu3DMeshCpu& out, Gpu3DTextureArrayCpu* out_textures = nullptr);

/// True for tall foliage/props (grass, flowers, clovers, mushrooms, or >= 0.6 tiles tall) that occlude power-ups
/// and ants underneath (exact #406 parity with ItemsRenderer3D::is_overhead_prop).
bool gpu_is_overhead_prop(const ItemMetric& metric) noexcept;

/// Organic outer surround berm height (gameplay tiles) past the playable map bounds (matches vs_terrain).
float gpu_surround_berm(float x_tiles, float z_tiles, float map_w, float map_h, bool is_canyon,
                        float base_h_gameplay) noexcept;

/// Procedural PBR Grand Canyon 4x3 moving platform deck (timber planks, black iron rails, brass rivets; #400).
Gpu3DMeshCpu make_canyon_deck_mesh();

/// Procedural PBR Grand Canyon dock piers for the three crossing lanes (stone bases, iron bollards, brass caps).
Gpu3DMeshCpu make_canyon_piers_mesh();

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

/// Heightfield + rounded material/shoreline mask + water rects of a level in render space (y = gameplay y + lift).
struct Gpu3DHeightfield {
    uint32_t width{0};   // texels = map tiles
    uint32_t height{0};
    std::vector<uint16_t> texels;        // R16_UNORM, row-major from row 0 (north)
    std::vector<uint8_t> material_rgba;  // RGBA8_UNORM rounded per-tile map: R dirt/sand, G mud, B slate, A shore/wet
    float height_scale{1.0f};            // render y = texel / 65535 * height_scale
    float lift{kGpuWorldWaterDepth};     // render y of gameplay y = 0
    float water_level{0.0f};             // render y below which fallback terrain blends sand
    float water_surface{0.0f};           // render y of the water rectangles
    std::vector<Gpu3DWaterRect> water;   // merged per-row runs of water tiles
    uint64_t signature{0};
    bool has_elevation{false};
    bool canyon{false};

    /// Bilinear render-space height at (x, z) in tiles, matching the GPU's linear-clamp sample.
    float sample(float x_tiles, float z_tiles) const noexcept;
    /// Gameplay height (render height minus lift); 0 on flat maps away from water.
    float sample_gameplay(float x_tiles, float z_tiles) const noexcept { return sample(x_tiles, z_tiles) - lift; }
};

/// Hash of every cell's terrain type, surface and elevation (dirty tracking of the static terrain).
uint64_t terrain_signature(const ants::sim::Grid& grid) noexcept;
/// Builds the heightfield, rounded organic material/shoreline map, and water rectangles of a level.
void build_heightfield(const ants::sim::Grid& grid, Gpu3DHeightfield& out);

/// Procedural tiling albedo layer (0 grass, 1 dirt, 2 rock, 3 sand, 4 mud, 5 slate, 6 canyon mesa, 7 moss),
/// `size` x `size` sRGB RGBA8.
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
    uint32_t textured_meshes{0};   // cumulative GLB meshes with per-pixel Texture2DArray uploaded
    uint32_t ant_instances{0};
    uint32_t item_instances{0};    // structures + plants + power-ups + food
    uint32_t overhead_instances{0};  // tall foliage/props in Overhead layer (#406)
    uint32_t canyon_decks{0};      // Grand Canyon 4x3 moving platforms (#379/#400)
    uint32_t surround_instances{0};  // backyard / canyon outer surround props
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
    bool load_photos(const std::string& dir);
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
    bool upload_mesh(const Gpu3DMeshCpu& cpu, const Gpu3DTextureArrayCpu* textures, MeshGpu& out, const char* name);
    const ants::sim::MovingPlatform* on_deck(float wx_tiles, float wz_tiles) const noexcept;
    float deck_offset(float wx_tiles, float wz_tiles) const noexcept;

    Gpu3DDevice device_;
    Gpu3DSceneRenderer scene_;
    std::unique_ptr<Impl> impl_;
    bool initialized_{false};
    SDL_GPUTextureFormat composite_format_{SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM};

    Gpu3DHeightfield heightfield_{};
    std::array<ants::sim::MovingPlatform, 3> decks_{};
    DeckMotion motion_{};
    GpuTexture height_tex_;
    GpuTexture material_tex_;
    Gpu3DPhotoSet photos_;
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
