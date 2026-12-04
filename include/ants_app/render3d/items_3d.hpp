#pragma once

// Instanced 3D renderer for all 221 map items (anthills, food stages, power-ups, rocks, plants,
// toys, bombs, fire walls, lunchboxes, and all 5 bridges bridge1..4 / bridge4b) using item_metrics.json
// at kLift = 0.7535541, lazy GLB loading, strict 2D-identical fog-of-war gating, and graceful fallback
// for custom/non-item community map IDs.

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render3d/terrain_3d.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/sim_engine.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ants::app::render3d {

/// Lightweight descriptor mirrored from Renderer's level object tables (avoids coupling to Renderer internals).
struct MapDecorRef {
    int32_t anim_id{-1};
    uint16_t anchor_x{0};
    uint16_t anchor_y{0};
    bool is_food{false};
};

struct MapPlantRef {
    int32_t anim_id{-1};
    int32_t px{0};
    int32_t py{0};
};

struct MapHillRef {
    int32_t anchor_x{-1};
    int32_t anchor_y{-1};
};

class ItemsRenderer3D {
public:
    struct DrawGroup {
        const GlModelAsset* asset{nullptr};
        uint32_t base_instance{0};
        uint32_t instance_count{0};
        bool skip_shadow{false};
        bool is_jello{false};
    };

    ItemsRenderer3D() = default;
    ~ItemsRenderer3D();

    ItemsRenderer3D(const ItemsRenderer3D&) = delete;
    ItemsRenderer3D& operator=(const ItemsRenderer3D&) = delete;

    bool init(const ModelPackBundle& bundle,
              TextureLibrary3D& tex_lib,
              gl::GLuint shared_instance_vbo);
    void shutdown() noexcept;

    void collect(const ModelPackBundle& bundle,
                 TextureLibrary3D& tex_lib,
                 gl::GLuint shared_instance_vbo,
                 const ants::sim::WorldState& world,
                 const ants::sim::Grid& grid,
                 const ants::assets::AssetArchive* archive,
                 uint8_t hud_team_id,
                 float min_tx, float max_tx,
                 float min_tz, float max_tz,
                 float time_sec,
                 bool level_set,
                 const std::vector<int32_t>& tile_anim_id,
                 const std::vector<MapDecorRef>& static_decor,
                 const std::vector<int32_t>& object_index_by_cell,
                 const std::vector<MapPlantRef>& object_list_plants,
                 const std::array<MapHillRef, 4>& hill_anchors,
                 bool has_anthill_bases,
                 const std::vector<InstanceData3D>& carried_lunchboxes,
                 std::vector<TerrainGlow>& glows_out);

    const std::vector<InstanceData3D>& instances() const noexcept { return flat_instances_; }
    const std::vector<DrawGroup>& draw_groups() const noexcept { return draw_groups_; }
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
    std::unordered_map<int32_t, std::vector<InstanceData3D>> buckets_;
    std::vector<int32_t> active_item_order_;
    std::vector<InstanceData3D> flat_instances_;
    std::vector<DrawGroup> draw_groups_;
    int32_t lunchbox_item_idx_{-1};
    int32_t dflower1_item_idx_{-1};
    int32_t flower1_chd_id_{421};
    size_t loaded_count_{0};
    uint64_t vram_bytes_{0};
};

}  // namespace ants::app::render3d
