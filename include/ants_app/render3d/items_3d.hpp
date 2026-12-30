#pragma once

// Instanced 3D renderer for all 221 map items (anthills, food stages, power-ups, rocks, plants,
// toys, bombs, fire walls, lunchboxes, and all 5 bridges bridge1..4 / bridge4b) using item_metrics.json
// at kLift = 0.7535541, lazy GLB loading, footprint-based fog discovery, volumetric fire/spark
// emitter extraction, and graceful fallback for custom community map IDs.

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render3d/terrain_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_sim/sim_engine.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ants::app::render3d {

inline constexpr float kMinCanopyScale = 0.985f;
void fit_whiz_sprite(BakedGltfCpu& asset, const ItemMetric& metric) noexcept;
void fit_canopy_clearance(BakedGltfCpu& asset, float scale) noexcept;

// InstanceData3D::flags (i_teamMeta.z). Keep in sync with kPbrInstancedFs.
// Legacy flags <= 0.05 clip per fragment and >= 0.95 bypass fog.
inline constexpr float kInstanceFlagCohesiveFogMin = 0.25f;
inline constexpr float kInstanceFlagCohesiveFogSpan = 0.50f;

constexpr float encode_cohesive_fog_flag(float active_fraction) noexcept {
    return kInstanceFlagCohesiveFogMin + kInstanceFlagCohesiveFogSpan * active_fraction;
}

// FD_* clip order differs from the landed power-up order in flower_dropper_land.
constexpr uint8_t dropper_pickup_kind(uint8_t clip) noexcept {
    constexpr uint8_t kinds[] = {1u, 4u, 3u, 5u, 2u};
    return clip < 5u ? kinds[clip] : 4u;
}

// emit_item adds the clip's sprite offsets. Cancel them even when the
// pickup asset is missing, in which case the tile center is the target.
inline std::array<float, 2> dropper_anchor(const SceneFlowerDropper& fd, const ItemMetric& clip,
                                           const ItemMetric* pickup) noexcept {
    return {static_cast<float>(fd.drop_col) + (pickup ? pickup->ox : 0.5f) - clip.ox,
            static_cast<float>(fd.drop_row) + (pickup ? pickup->oz : 0.5f) - clip.oz};
}

struct ObjectFogEval {
    bool visible{true};
    float instance_flags{0.0f};
};

ObjectFogEval evaluate_structure_fog(const ants::sim::WorldState& world,
                                     const SceneStructure& structure, uint8_t hud_team_id) noexcept;
ObjectFogEval evaluate_cell_fog(const ants::sim::WorldState& world, int32_t col, int32_t row) noexcept;

// Sprite projection includes height. Realign passable-anchor StaticObjects whose oblique 2D sprite
// projection shifted the drawing anchor off their solid base (excluding overhanging nozzles on Steak Whiz
// and Pizza In A Tube, which anchor directly to adjacent food sprites),
// while preserving full natural pack scale for Food items, solid-anchored props, and partially-solid decals.
void fit_obstacle(const ants::sim::WorldState& world, const SceneStructure& object,
                  const std::array<float, 3>& lower, const std::array<float, 3>& size,
                  float& x, float& z, float& scale) noexcept;

class ItemsRenderer3D {
public:
    // Reserve room for cached shadow pans plus footprint and sway. South also needs oblique lift.
    static constexpr float kStructureCullMarginX = 9.0f;  // Also north
    static constexpr float kStructureCullMarginSouth = 10.0f;
    static constexpr float kPlantCullMarginX = 7.5f;  // Also north
    static constexpr float kPlantCullMarginSouth = 8.5f;

    struct DrawGroup {
        const GlModelAsset* asset{nullptr};
        uint32_t base_instance{0};
        uint32_t instance_count{0};
        bool skip_shadow{false};
        bool is_grass{false};
        bool is_jello{false};
        bool is_powerup{false};
        bool is_canopy{false};
        bool is_dynamic_shadow{false};
    };

    /// Compact deterministic record of one static-pass shadow caster (food, bomb, ground lunchbox,
    /// falling flower dropper, static prop, grass, plant, or shadow-casting bridge/firewall).
    struct StaticShadowCaster {
        uint64_t signature{0u};
        float cull_x{0.0f};
        float cull_z{0.0f};
        bool is_grass{false};
        bool is_plant{false};
    };

    // Conservative guaranteed-collected margins strictly inside both SceneList (9 / 6 tiles) and
    // ItemsRenderer3D (9.0 / 7.5 tiles), preserving >= 3.0 tiles (structures) / >= 1.0 tile (plants)
    // beyond the viewport edge even at maximum shadow pan padding (3.5 tiles).
    static constexpr float kStaticShadowTrackMarginStructure = 6.5f;
    static constexpr float kStaticShadowTrackMarginPlant = 4.5f;

    ItemsRenderer3D() = default;
    ~ItemsRenderer3D();

    ItemsRenderer3D(const ItemsRenderer3D&) = delete;
    ItemsRenderer3D& operator=(const ItemsRenderer3D&) = delete;

    bool init(const ModelPackBundle& bundle,
              TextureLibrary3D& tex_lib,
              gl::GLuint shared_instance_vbo);
    void shutdown() noexcept;

    /// Preloads all unique 3D item GLBs used on the current map plus standard gameplay props
    /// (anthills, bombs, firewall, power-ups, flower droppers, bridges, lunchbox) so camera panning
    /// incurs zero mid-frame GLB/PNG/mipmap upload stalls. Returns number of newly loaded models.
    size_t preload_for_level(const ModelPackBundle& bundle,
                             TextureLibrary3D& tex_lib,
                             gl::GLuint shared_instance_vbo,
                             const SceneLevelCache& level_cache,
                             const ants::assets::AssetArchive* archive,
                             const ants::sim::Grid* grid = nullptr);

    void collect(const ModelPackBundle& bundle,
                 TextureLibrary3D& tex_lib,
                 gl::GLuint shared_instance_vbo,
                 const ants::sim::WorldState& world,
                 const ants::assets::AssetArchive* archive,
                 const SceneList& scene,
                 uint8_t hud_team_id,
                 float min_tx, float max_tx,
                 float min_tz, float max_tz,
                 float time_sec,
                 const std::vector<InstanceData3D>& carried_lunchboxes);

    const std::vector<InstanceData3D>& instances() const noexcept { return flat_instances_; }
    const std::vector<DrawGroup>& draw_groups() const noexcept { return draw_groups_; }
    const std::vector<FireEmitter3D>& fire_emitters() const noexcept { return fire_emitters_; }
    const std::vector<SparkEmitter3D>& spark_emitters() const noexcept { return spark_emitters_; }
    uint64_t dynamic_shadow_pose_hash() const noexcept { return dynamic_shadow_pose_hash_; }
    size_t dynamic_shadow_instance_count() const noexcept { return dynamic_shadow_instances_; }
    const std::vector<StaticShadowCaster>& static_shadow_casters() const noexcept { return static_shadow_casters_; }

    /// Builds a deterministic static shadow caster record from its model index and shadow-pass transform.
    static StaticShadowCaster make_static_shadow_caster(int32_t item_idx,
                                                        const InstanceData3D& inst,
                                                        float cull_x,
                                                        float cull_z,
                                                        bool is_grass,
                                                        bool is_plant,
                                                        bool include_pose = false) noexcept;

    /// Returns true iff every static shadow caster inside the guaranteed-collected region matches
    /// between the cached shadow bake frame and the current frame.
    static bool static_shadow_casters_match(const std::vector<StaticShadowCaster>& baked,
                                            const std::vector<StaticShadowCaster>& current,
                                            float baked_cx, float baked_cz,
                                            float baked_hw, float baked_hh,
                                            float cur_cx, float cur_cz,
                                            float cur_hw, float cur_hh,
                                            bool include_grass,
                                            bool require_exact) noexcept;

    /// Only sparse animated props join the dynamic pass. Dense flower canopies stay cached.
    static constexpr bool item_uses_dynamic_shadow(bool is_powerup, bool skip_shadow,
                                                   bool is_anthill = false) noexcept {
        return (is_powerup || is_anthill) && !skip_shadow;
    }

    /// Mixes one dynamic-shadow item instance into an FNV-1a pose hash so shadow caches stay
    /// synchronized with smooth per-frame rotation, hover, and motion.
    static uint64_t mix_dynamic_shadow_instance(uint64_t hash,
                                                int32_t item_idx,
                                                const InstanceData3D& inst) noexcept;
    const GlModelAsset* load_anthill_asset(uint8_t team_id,
                                           const ModelPackBundle& bundle,
                                           TextureLibrary3D& tex_lib,
                                           gl::GLuint shared_instance_vbo,
                                           float* scale_out = nullptr);
    const GlModelAsset* load_item_asset_by_name(std::string_view lower_name,
                                                const ModelPackBundle& bundle,
                                                TextureLibrary3D& tex_lib,
                                                gl::GLuint shared_instance_vbo,
                                                float* scale_out = nullptr);
    uint64_t approx_vram_bytes() const noexcept { return vram_bytes_; }
    size_t loaded_model_count() const noexcept { return loaded_count_; }

private:
    const GlModelAsset* ensure_loaded(int32_t item_idx,
                                      const ModelPackBundle& bundle,
                                      TextureLibrary3D& tex_lib,
                                      gl::GLuint shared_instance_vbo);

    int32_t resolve_item_index(int32_t anim_id,
                               const ModelPackBundle& bundle,
                               const ants::assets::AssetArchive* archive) const;

    std::vector<std::unique_ptr<GlModelAsset>> models_;
    std::vector<uint8_t> load_attempted_;
    std::vector<uint8_t> skip_shadow_;
    std::vector<uint8_t> is_grass_;
    std::vector<uint8_t> is_powerup_;
    std::vector<uint8_t> is_anthill_;
    std::vector<uint8_t> is_canopy_;
    std::unordered_map<int32_t, std::vector<InstanceData3D>> buckets_;
    std::vector<int32_t> active_item_order_;
    std::vector<InstanceData3D> flat_instances_;
    std::vector<DrawGroup> draw_groups_;
    std::vector<FireEmitter3D> fire_emitters_;
    std::vector<SparkEmitter3D> spark_emitters_;
    std::unordered_map<uint64_t, float> fire_spawn_time_;
    std::unordered_map<uint64_t, float> bomb_spawn_time_;
    std::unordered_set<uint64_t> emitted_anchors_;
    std::unordered_set<uint64_t> active_fires_;
    std::unordered_set<uint64_t> active_bombs_;
    static constexpr uint64_t kDynamicShadowHashSeed = UINT64_C(14695981039346656037);
    uint64_t dynamic_shadow_pose_hash_{kDynamicShadowHashSeed};
    size_t dynamic_shadow_instances_{0u};
    std::vector<StaticShadowCaster> static_shadow_casters_;
    uint32_t last_map_w_{0};
    uint32_t last_map_h_{0};
    float last_time_sec_{-1.0f};
    bool has_initial_frame_{false};
    int32_t lunchbox_item_idx_{-1};
    size_t loaded_count_{0};
    uint64_t vram_bytes_{0};
};

}  // namespace ants::app::render3d
