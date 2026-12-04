#pragma once

// Instanced 3D ant renderer managing all 6 ant classes x 2 LODs (LOD0 zoom >= 0.75, LOD1 zoom < 0.75),
// 8-vec3 team chitin UBO, 8-way compass facings, BlownBack/Hit presentation-only XZ flight ease,
// underwater swimmer submersion + ripples, getpow 50% class morph swap, tall-prop occlusion tracking,
// carried lunchboxes, and strict fog-of-war gating (health::ant_drawn).

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render3d/terrain_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_sim/ant_unit.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ants::app::render3d {

class UnitsRenderer3D {
public:
    static constexpr size_t kAntClassCount = 6u;
    static constexpr size_t kLodCount = 2u;
    static constexpr float kAntScale = 1.15f;
    static constexpr float kLodSwitchZoom = 0.75f;
    static constexpr float kSwimmerSubmergeY = -1.05f * kAntScale;
    static constexpr size_t kMaxFadeSpots = 16u;

    struct DrawGroup {
        const GlModelAsset* asset{nullptr};
        uint32_t base_instance{0};
        uint32_t instance_count{0};
    };

    UnitsRenderer3D() = default;
    ~UnitsRenderer3D();

    UnitsRenderer3D(const UnitsRenderer3D&) = delete;
    UnitsRenderer3D& operator=(const UnitsRenderer3D&) = delete;

    bool init(const ModelPack& ants_pack,
              TextureLibrary3D& tex_lib,
              gl::GLuint shared_instance_vbo,
              std::string* error_out = nullptr);
    void shutdown() noexcept;
    void reset_flight_tracks() noexcept {
        flights_.clear();
        last_normal_type_.clear();
    }

    /// Collects all fog-visible, frustum-culled 3D ant instances from SceneList (single source of truth).
    void collect(const SceneList& scene,
                 float zoom,
                 float min_tx, float max_tx,
                 float min_tz, float max_tz,
                 float time_sec,
                 std::vector<WaterRipple>& ripples_out,
                 std::vector<InstanceData3D>& carried_lunchboxes_out);

    /// Tests already-collected fog-visible above-water ants against tall 3D prop AABBs for Silhouette/Fade occlusion.
    void collect_occluded(const std::vector<TallOccluder3D>& tall_occluders,
                          OcclusionMode3D occlusion_mode,
                          std::vector<float>& fade_spots_out);

    const GlUniformBuffer& team_ubo() const noexcept { return team_ubo_; }
    const std::vector<InstanceData3D>& instances() const noexcept { return flat_instances_; }
    const std::vector<DrawGroup>& draw_groups() const noexcept { return draw_groups_; }
    const std::vector<InstanceData3D>& occluded_instances() const noexcept { return occluded_flat_instances_; }
    const std::vector<DrawGroup>& occluded_draw_groups() const noexcept { return occluded_draw_groups_; }
    uint32_t active_lod() const noexcept { return active_lod_; }
    uint64_t approx_vram_bytes() const noexcept { return vram_bytes_; }

private:
    struct FlightTrack {
        float prev_tx{0.0f};
        float prev_tz{0.0f};
        float start_tx{0.0f};
        float start_tz{0.0f};
        float target_tx{0.0f};
        float target_tz{0.0f};
        float start_time{0.0f};
        float duration{0.35f};
        bool active{false};
        uint64_t last_seen{0};
    };

    GlModelAsset models_[kAntClassCount][kLodCount];
    GlUniformBuffer team_ubo_;
    std::array<std::vector<InstanceData3D>, kAntClassCount> buckets_;
    std::array<std::vector<InstanceData3D>, kAntClassCount> occluded_buckets_;
    std::vector<InstanceData3D> flat_instances_;
    std::vector<DrawGroup> draw_groups_;
    std::vector<InstanceData3D> occluded_flat_instances_;
    std::vector<DrawGroup> occluded_draw_groups_;
    std::unordered_map<uint32_t, FlightTrack> flights_;
    std::unordered_map<uint32_t, ants::sim::AntType> last_normal_type_;
    uint64_t collect_epoch_{0};
    uint32_t active_lod_{0};
    uint64_t vram_bytes_{0};
};

}  // namespace ants::app::render3d
