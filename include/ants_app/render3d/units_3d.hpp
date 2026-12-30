#pragma once

// Instanced 3D ant renderer managing all 6 ant classes x 2 LODs (LOD0 zoom >= 0.52, LOD1 zoom < 0.52),
// 8-vec3 team chitin UBO, 8-way compass facings, BlownBack/Hit presentation-only XZ flight ease,
// underwater swimmer submersion + ripples, getpow 50% class morph swap, carried lunchboxes,
// and strict fog-of-war gating (health::ant_drawn).

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render3d/terrain_3d.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_app/team_colors.hpp"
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
    static constexpr float kAntScale = 1.40f;
    static constexpr float kGroundAnchorZOffset = 0.16f;
    static constexpr float kLodSwitchZoom = 0.52f;
    static constexpr float kSwimmerSwimDepthFrac = -0.98f;
    static constexpr float kSwimmerIdleHoverDepthFrac = -0.92f;
    static constexpr float kSwimmerIdlePeekDepthFrac = -0.68f;
    static constexpr float kSwimmerWorkDepthFrac = -0.98f;
    static constexpr float kSwimmerSubmergeParallaxZ = -0.06f;
    static constexpr float kSwimmerSubmergeY = kSwimmerSwimDepthFrac * kAntScale;
    static constexpr float kSwimmerIdleWaterDurationSec = 4.365f;

    struct SwimmerShoreClearance {
        float nudge_x{0.0f};
        float nudge_z{0.0f};
        float parallax_z{0.0f};
    };

    struct DrawGroup {
        const GlModelAsset* asset{nullptr};
        const GlModelAsset* shadow_asset{nullptr};
        uint32_t base_instance{0};
        uint32_t instance_count{0};
        bool is_ambient_bug{false};
    };

    struct Anchor { float x, y, z; };
    const Anchor* overlay_anchor(uint32_t id) const noexcept {
        const auto it = walks_.find(id);
        return it != walks_.end() && it->second.last_seen == collect_epoch_ ? &it->second.anchor : nullptr;
    }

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
        walks_.clear();
        last_normal_type_.clear();
    }

    /// Collects all fog-visible, frustum-culled 3D ant instances from SceneList (single source of truth).
    void collect(const SceneList& scene,
                 float zoom,
                 float min_tx, float max_tx,
                 float min_tz, float max_tz,
                 float time_sec,
                 std::vector<WaterRipple>& ripples_out,
                 std::vector<InstanceData3D>& carried_lunchboxes_out,
                 const ants::sim::Grid* grid = nullptr,
                 int32_t quality = 2,
                 bool is_mobile_web = false);

    /// WebGL2 ant LOD policy: Desktop Web Medium unlocks close-up LOD0 at zoom >= 0.55; Low & Mobile Medium keep LOD1.
    static constexpr uint32_t web_lod_for(float zoom, int32_t quality, bool is_mobile_web = false) noexcept {
        if (quality <= 0) return 1u;
        if (quality == 1) {
            return (!is_mobile_web && zoom >= 0.55f) ? 0u : 1u;
        }
        return (zoom >= kLodSwitchZoom) ? 0u : 1u;
    }

    const GlUniformBuffer& team_ubo() const noexcept { return team_ubo_; }
    /// Updates the TeamColorBlock GPU UBO live from optional per-seat RGB overrides (empty slots keep default presets).
    void set_team_colors(const CustomTeamColors& overrides);
    const CustomTeamColors& team_colors() const noexcept { return custom_team_colors_; }
    static std::array<std::array<float, 4>, 8> compute_team_ubo_data(const CustomTeamColors& overrides) noexcept;
    bool has_embedded_lunchbox(ants::sim::AntType type, uint32_t lod) const noexcept {
        const auto cls = static_cast<size_t>(type);
        return cls < kAntClassCount && lod < kLodCount && has_embedded_lunchbox_[cls][lod];
    }

    const GlModelAsset* model(ants::sim::AntType type, uint32_t lod = 0u) const noexcept;
    const GlModelAsset* ant_skeleton_model() const noexcept {
        return ant_skeleton_model_.valid() ? &ant_skeleton_model_ : nullptr;
    }
    const GlModelAsset* combat_skeleton_model() const noexcept {
        return combat_skeleton_model_.valid() ? &combat_skeleton_model_ : nullptr;
    }
    static float class_scale_mul(ants::sim::AntType type) noexcept;
    static float swimmer_idle_water_clip_u(uint32_t ant_id, float time_sec) noexcept;
    static float eval_swimmer_idle_peek(float clip_u) noexcept;
    static SwimmerShoreClearance compute_shoreline_clearance(const ants::sim::Grid* grid,
                                                             float tx, float tz) noexcept;
    static SwimmerShoreClearance compute_shoreline_clearance(const ants::sim::WorldState* world,
                                                             float tx, float tz) noexcept;
    const std::vector<InstanceData3D>& instances() const noexcept { return flat_instances_; }
    const std::vector<DrawGroup>& draw_groups() const noexcept { return draw_groups_; }
    uint64_t shadow_pose_hash() const noexcept { return shadow_pose_hash_; }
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

    struct WalkTrack {
        Anchor anchor{};
        float prev_tx{0.0f};
        float prev_tz{0.0f};
        float smooth_tx{0.0f};
        float smooth_tz{0.0f};
        float smooth_yaw{0.0f};
        float last_time{0.0f};
        float last_move_time{-10.0f};
        float time_since_step{0.0f};
        float est_speed{2.45f};
        double accum_dist{0.0};
        double total_cycles{0.0};
        uint64_t last_seen{0};
    };

    GlModelAsset models_[kAntClassCount][kLodCount];
    GlModelAsset ambient_bug_model_;
    GlModelAsset ant_skeleton_model_;
    GlModelAsset combat_skeleton_model_;
    // Per-pose-row model-space position of `"lunchbox_socket"` under `forearm_left` (exact GPU hand grip lock).
    std::vector<std::array<float, 3>> lunchbox_sockets_[kAntClassCount][kLodCount];
    // True when the ant GLB already embeds an animated `"Lunchbox"` mesh node (e.g. Studio Hyperreal packs),
    // so we skip emitting a duplicate external `lunchbox.glb` prop in `carried_lunchboxes_out`.
    bool has_embedded_lunchbox_[kAntClassCount][kLodCount]{};
    bool studio_rig_[kAntClassCount][kLodCount]{};
    GlUniformBuffer team_ubo_;
    CustomTeamColors custom_team_colors_{};
    std::array<std::vector<InstanceData3D>, kAntClassCount> buckets_;
    std::vector<InstanceData3D> ambient_bug_bucket_;
    std::vector<InstanceData3D> ant_skeleton_bucket_;
    std::vector<InstanceData3D> combat_skeleton_bucket_;
    std::vector<InstanceData3D> flat_instances_;
    std::vector<DrawGroup> draw_groups_;
    std::unordered_map<uint32_t, FlightTrack> flights_;
    std::unordered_map<uint32_t, WalkTrack> walks_;
    std::unordered_map<uint32_t, ants::sim::AntType> last_normal_type_;
    uint64_t collect_epoch_{0};
    uint64_t shadow_pose_hash_{14695981039346656037ull};
    uint32_t active_lod_{0};
    uint64_t vram_bytes_{0};
};

}  // namespace ants::app::render3d
