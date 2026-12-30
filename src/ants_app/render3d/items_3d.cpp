#include "ants_app/render3d/items_3d.hpp"

#include "ants_app/render3d/camera_3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_set>
#include <utility>

namespace ants::app::render3d {

namespace {

constexpr int kSteakWhiz = 377;
constexpr int kPizzaTube = 389;
constexpr int kSwirledCracker = 373;
constexpr int kFootprintRadius = 4;

bool owns_cell(const SceneStructure& object, const ants::sim::TileCell& cell, int col, int row) noexcept {
    return (col == object.anchor_col && row == object.anchor_row) ||
           (cell.anchor_x == object.anchor_col && cell.anchor_y == object.anchor_row);
}

// CHD Table-4 animation IDs for dynamic runtime items
constexpr int32_t kHillChdId[4] = {248, 247, 246, 245};       // 0=GREENHILL, 1=REDHILL, 2=BLUEHILL, 3=BLACKHILL
constexpr int32_t kBombChdId[4] = {130, 129, 132, 131};       // 0=greenbomb, 1=redbomb, 2=bluebomb, 3=blackbomb
constexpr int32_t kPowerupChdId[6] = {-1, 64, 66, 63, 62, 65};  // 1=pu_bomb, 2=pu_mason, 3=pu_thief, 4=pu_comb, 5=pu_swim
constexpr int32_t kFirewallChdId = 134;                       // wallup04
constexpr int32_t kLunchboxChdId = 356;                       // lunchbox

constexpr const char* kDropperItemNames[5] = {
    "fd_bomb", "fd_comb", "fd_thief", "fd_swim", "fd_fire"
};

// 8-way compass tile step matching ants_sim/movement_tables.hpp (0=N..7=NW)
constexpr int32_t kFacingDx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr int32_t kFacingDz[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
float smooth01(float v) noexcept { const float c = clamp01(v); return c * c * (3.0f - 2.0f * c); }
float lerpf(float a, float b, float u) noexcept { return a + (b - a) * u; }

bool starts_with(std::string_view s, std::string_view prefix) noexcept {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

uint64_t pack_cell_key(int32_t c, int32_t r) noexcept {
    return (static_cast<uint64_t>(static_cast<uint32_t>(r)) << 32) | static_cast<uint32_t>(c);
}

}  // namespace

ObjectFogEval evaluate_cell_fog(const ants::sim::WorldState& world, int32_t col, int32_t row) noexcept {
    if (!world.fog_of_war_enabled) return {};
    const uint8_t vis = world.tile_visibility(col, row);
    if (vis == 0u) return {false, 0.0f};
    return {true, encode_cohesive_fog_flag(vis >= 2u ? 1.0f : 0.0f)};
}

ObjectFogEval evaluate_structure_fog(const ants::sim::WorldState& world,
                                     const SceneStructure& structure, uint8_t hud_team_id) noexcept {
    switch (structure.kind) {
        case SceneStructureKind::PowerUp:
            return evaluate_cell_fog(world, structure.anchor_col, structure.anchor_row);
        case SceneStructureKind::Food:
        case SceneStructureKind::StaticObject:
        case SceneStructureKind::Anthill:
        case SceneStructureKind::Bridge:
            break;
        default:
            if (world.visual_fog_memory) return evaluate_cell_fog(world, structure.anchor_col, structure.anchor_row);
            return {true, 1.0f};  // Runtime items already gated by SceneList.
    }
    if (!world.fog_of_war_enabled) return {};
    if (structure.kind == SceneStructureKind::Anthill &&
        (structure.team_or_kind == hud_team_id || world.are_allies(hud_team_id, structure.team_or_kind))) {
        return {true, encode_cohesive_fog_flag(1.0f)};
    }

    const int ax = structure.anchor_col;
    const int az = structure.anchor_row;
    if (ax < 0 || az < 0) return {false, 0.0f};
    if (world.cells.size() != static_cast<size_t>(world.width) * static_cast<size_t>(world.height) ||
        world.cells.empty()) {
        return evaluate_cell_fog(world, ax, az);
    }

    // Only discovered footprint cells contribute to the active fraction.
    int revealed = 0;
    int active = 0;
    const int last_row = std::min(az + kFootprintRadius, static_cast<int>(world.height) - 1);
    const int last_col = std::min(ax + kFootprintRadius, static_cast<int>(world.width) - 1);
    for (int row = std::max(0, az - kFootprintRadius); row <= last_row; ++row) {
        for (int col = std::max(0, ax - kFootprintRadius); col <= last_col; ++col) {
            const auto& cell = world.cells[static_cast<size_t>(row) * static_cast<size_t>(world.width) +
                                           static_cast<size_t>(col)];
            if (!owns_cell(structure, cell, col, row)) continue;
            const uint8_t vis = world.tile_visibility(col, row);
            if (vis != 0u) ++revealed;
            if (vis >= 2u) ++active;
        }
    }
    if (revealed == 0) return {false, 0.0f};
    return {true, encode_cohesive_fog_flag(static_cast<float>(active) / static_cast<float>(revealed))};
}

// The Steak Whiz can and full swirled cracker meet at their sprite edges on TREASURE.
// Uniform height fitting shortens both models horizontally, and measuring the projected
// nozzle tip keeps the spray spout locked to the 1998 sprite (-10 px above anchor).
void fit_whiz_sprite(BakedGltfCpu& asset, const ItemMetric& metric) noexcept {
    if (metric.chd_id != kSteakWhiz && metric.chd_id != kSwirledCracker) return;
    if (asset.pose_rows != 0u || asset.vertices.empty() || asset.size[0] <= 0.0f ||
        metric.scale <= 0.0f || metric.w_tiles <= 0.0f) return;
    const float mid = asset.bbox_min[0] + 0.5f * asset.size[0];
    const float stretch = metric.w_tiles / (metric.scale * asset.size[0]);
    float slope = 0.0f;
    if (metric.chd_id == kSteakWhiz) {
        // Sprite 546 starts at (-70,-50), with the tip centered 10 px above
        // the anchor. Measure the cap so an already tilted pack keeps its tilt.
        float top = asset.bbox_max[2];
        float bottom = asset.bbox_min[2] - kLift * asset.size[1];
        for (const auto& v : asset.vertices) {
            if (v.px > asset.bbox_min[0] + 0.01f * asset.size[0]) continue;
            const float py = v.pz - kLift * (v.py - asset.bbox_min[1]);
            top = std::min(top, py);
            bottom = std::max(bottom, py);
        }
        const float target = (-10.0f / 32.0f - metric.oz) / metric.scale;
        slope = (0.5f * (top + bottom) - target) / (mid - asset.bbox_min[0]);
    }
    // Keep workers on the walkable anchor row in front of the barrel. Reduce
    // depth along the camera ray only, retaining the projected silhouette
    // (z - kLift * y) and the round barrel's shading normals.
    const float height = asset.size[1] * metric.scale;
    const float depth = metric.chd_id == kSteakWhiz && height > 0.4f ? 0.4f / height : 1.0f;
    float lo = asset.bbox_max[2];
    float hi = asset.bbox_min[2];
    for (auto& v : asset.vertices) {
        const float dx = v.px - mid;
        v.px = mid + stretch * dx;
        const float drop = (v.py - asset.bbox_min[1]) * (1.0f - depth);
        v.py -= drop;
        v.pz += slope * dx - kLift * drop;
        lo = std::min(lo, v.pz);
        hi = std::max(hi, v.pz);
        // Inverse transpose of the horizontal stretch and shear.
        v.nx = (v.nx - slope * v.nz) / stretch;
        const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
        if (len > 0.0f) {
            v.nx /= len;
            v.ny /= len;
            v.nz /= len;
        }
    }
    asset.size[1] *= depth;
    asset.bbox_max[1] = asset.bbox_min[1] + asset.size[1];
    asset.size[0] *= stretch;
    asset.bbox_min[0] = mid - 0.5f * asset.size[0];
    asset.bbox_max[0] = mid + 0.5f * asset.size[0];
    asset.bbox_min[2] = lo;
    asset.bbox_max[2] = hi;
    asset.size[2] = hi - lo;
}

// The single-mesh clovers and lilies use model-space vertices. Extend the
// lower stem once before upload, leaving the crown and its footprint intact.
// Articulated flowers already stand well clear and use joint-local vertices.
void fit_canopy_clearance(BakedGltfCpu& asset, float scale) noexcept {
    if (asset.pose_rows != 0u || scale <= 0.0f) return;
    const float root = asset.bbox_min[1];
    float floor = asset.bbox_max[1];
    for (const auto& v : asset.vertices) {
        if (asset.canopy_material[v.mat_idx]) floor = std::min(floor, v.py);
    }
    const float height = floor - root;
    if (height <= 0.0f || floor >= asset.bbox_max[1]) return;
    // Includes head bob, antenna tips and weather gear at minimum cell stagger.
    constexpr float kClearanceTiles = 1.75f;
    const float lift = kClearanceTiles / (scale * kMinCanopyScale) - height;
    if (lift <= 0.0f) return;

    const float stretch = (height + lift) / height;
    for (auto& v : asset.vertices) {
        if (v.py >= floor) {
            v.py += lift;
        } else {
            v.py = root + (v.py - root) * stretch;
            // Inverse transpose for the vertical stretch.
            v.ny /= stretch;
            const float length = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
            if (length > 0.0f) {
                v.nx /= length;
                v.ny /= length;
                v.nz /= length;
            }
        }
    }
    asset.bbox_max[1] += lift;
    asset.size[1] += lift;
}

void fit_obstacle(const ants::sim::WorldState& world, const SceneStructure& object,
                  const std::array<float, 3>& lower, const std::array<float, 3>& size,
                  float& x, float& z, float& scale) noexcept {
    constexpr int radius = kFootprintRadius;
    constexpr int span = 2 * radius + 1;
    constexpr float kRectInset = 0.04f;
    constexpr float kUnionInset = 0.01f;
    constexpr float kMinScaleRatio = 0.85f;

    if (object.kind == SceneStructureKind::Food || scale <= 0.0f) return;

    // Both tubes overhang their solid cells. Preserve the drawing anchors
    // beside the cracker and pizza (#713), including the nozzle.
    if (object.tile_id == kSteakWhiz || object.tile_id == kPizzaTube) return;

    const int ax = object.anchor_col;
    const int az = object.anchor_row;
    const int map_w = static_cast<int>(world.width);
    const int map_h = static_cast<int>(world.height);
    if (ax < 0 || ax >= map_w || az < 0 || az >= map_h) return;
    if (world.cells.size() != static_cast<size_t>(world.width) * static_cast<size_t>(world.height) ||
        size[0] <= 0.0f || size[2] <= 0.0f) {
        return;
    }

    // Props whose drawing anchor cell is already solid sit directly on their intended 1998 tile
    // footprint and retain full natural pack placement and scale (avoiding single-rectangle AABB
    // downscaling on angled or multi-tile props such as sling, stick1, chicken, and buglass).
    const auto& anchor_cell =
        world.cells[static_cast<size_t>(az) * static_cast<size_t>(world.width) + static_cast<size_t>(ax)];
    if (anchor_cell.static_solid) return;

    std::array<int, span> heights{};
    float best_rect = 0.0f;
    float best_distance = 0.0f;
    float best_x = x;
    float best_z = z;
    int min_col = map_w;
    int max_col = -1;
    int min_row = map_h;
    int max_row = -1;
    const float mid_x = lower[0] + size[0] * 0.5f;
    const float mid_z = lower[2] + size[2] * 0.5f;

    for (int row = std::max(0, az - radius); row <= az + radius && row < map_h; ++row) {
        for (size_t i = 0u; i < heights.size(); ++i) {
            const int col = ax - radius + static_cast<int>(i);
            if (col < 0 || col >= map_w) continue;
            const auto& cell =
                world.cells[static_cast<size_t>(row) * static_cast<size_t>(world.width) + static_cast<size_t>(col)];
            const bool owned_solid =
                owns_cell(object, cell, col, row) && cell.static_solid && cell.interactive_id == object.tile_id;
            heights[i] = owned_solid ? heights[i] + 1 : 0;
            if (owned_solid) {
                min_col = std::min(min_col, col);
                max_col = std::max(max_col, col);
                min_row = std::min(min_row, row);
                max_row = std::max(max_row, row);
            }
        }
        for (size_t i = 0u; i < heights.size(); ++i) {
            const int h = heights[i];
            if (h == 0) continue;
            size_t left = i;
            size_t right = i + 1u;
            while (left > 0u && heights[left - 1u] >= h) --left;
            while (right < heights.size() && heights[right] >= h) ++right;
            const float w = static_cast<float>(right - left);
            const float depth = static_cast<float>(h);
            const float fit =
                std::min({scale, (w - 2.0f * kRectInset) / size[0], (depth - 2.0f * kRectInset) / size[2]});
            const float cx = static_cast<float>(ax - radius + static_cast<int>(left)) + w * 0.5f;
            const float cz = static_cast<float>(row + 1) - depth * 0.5f;
            const float dx = cx - (x + mid_x * scale);
            const float dz = cz - (z + mid_z * scale);
            const float distance = dx * dx + dz * dz;
            if (fit > best_rect || (fit == best_rect && distance < best_distance)) {
                best_rect = fit;
                best_distance = distance;
                best_x = cx - mid_x * fit;
                best_z = cz - mid_z * fit;
            }
        }
    }

    // Purely passable decals or snapshots without owned solid tiles keep pack placement.
    if (min_col > max_col) return;

    const float min_allowed_scale = scale * kMinScaleRatio;
    if (best_rect >= min_allowed_scale) {
        x = best_x;
        z = best_z;
        scale = best_rect;
        return;
    }

    // Angled/L-shaped passable-anchor props shift cleanly into their owned solid
    // union bounds when that preserves natural scale; partially-solid sticks (e.g. stick2a) stay unscaled.
    const float union_w = static_cast<float>(max_col - min_col + 1);
    const float union_d = static_cast<float>(max_row - min_row + 1);
    const float union_fit =
        std::min({scale, (union_w - 2.0f * kUnionInset) / size[0], (union_d - 2.0f * kUnionInset) / size[2]});
    if (union_fit >= min_allowed_scale) {
        const float half_w = 0.5f * size[0] * union_fit;
        const float half_d = 0.5f * size[2] * union_fit;
        const float lo_cx = static_cast<float>(min_col) + kUnionInset + half_w;
        const float hi_cx = static_cast<float>(max_col + 1) - kUnionInset - half_w;
        const float lo_cz = static_cast<float>(min_row) + kUnionInset + half_d;
        const float hi_cz = static_cast<float>(max_row + 1) - kUnionInset - half_d;
        const float raw_cx = x + mid_x * scale;
        const float raw_cz = z + mid_z * scale;
        const float cx = (lo_cx <= hi_cx) ? std::clamp(raw_cx, lo_cx, hi_cx) : 0.5f * (lo_cx + hi_cx);
        const float cz = (lo_cz <= hi_cz) ? std::clamp(raw_cz, lo_cz, hi_cz) : 0.5f * (lo_cz + hi_cz);
        x = cx - mid_x * union_fit;
        z = cz - mid_z * union_fit;
        scale = union_fit;
    }
}

ItemsRenderer3D::~ItemsRenderer3D() {
    shutdown();
}

bool ItemsRenderer3D::init(const ModelPackBundle& bundle,
                           TextureLibrary3D& /*tex_lib*/,
                           gl::GLuint /*shared_instance_vbo*/) {
    shutdown();
    const size_t n = bundle.item_metrics().size();
    models_.resize(n);
    load_attempted_.assign(n, 0u);
    skip_shadow_.assign(n, 0u);
    is_grass_.assign(n, 0u);
    is_powerup_.assign(n, 0u);
    is_anthill_.assign(n, 0u);
    is_canopy_.assign(n, 0u);
    for (size_t i = 0; i < n; ++i) {
        const ItemMetric& m = bundle.item_metrics()[i];
        for (int32_t id : kHillChdId) {
            if (m.chd_id == id) is_anthill_[i] = 1u;
        }
        if (m.chd_id == kPowerupChdId[1] || m.chd_id == kPowerupChdId[2] ||
            m.chd_id == kPowerupChdId[3] || m.chd_id == kPowerupChdId[4] ||
            m.chd_id == kPowerupChdId[5]) {
            is_powerup_[i] = 1u;
        }
        if (starts_with(m.key_lower, "flower") ||
            starts_with(m.key_lower, "dflower") ||
            starts_with(m.key_lower, "clover")) {
            is_canopy_[i] = 1u;
        }
        if (starts_with(m.key_lower, "grass")) {
            is_grass_[i] = 1u;
        }
        if (starts_with(m.key_lower, "puddle") ||
            starts_with(m.key_lower, "spill") ||
            starts_with(m.key_lower, "bridge") ||
            m.key_lower == "wallup04") {
            skip_shadow_[i] = 1u;
        }
    }
    lunchbox_item_idx_ = bundle.find_item_index_by_chd_id(kLunchboxChdId);
    if (lunchbox_item_idx_ < 0) lunchbox_item_idx_ = bundle.find_item_index_by_name("lunchbox");
    return n > 0u;
}

void ItemsRenderer3D::shutdown() noexcept {
    models_.clear();
    load_attempted_.clear();
    skip_shadow_.clear();
    is_grass_.clear();
    is_powerup_.clear();
    is_anthill_.clear();
    is_canopy_.clear();
    buckets_.clear();
    active_item_order_.clear();
    flat_instances_.clear();
    draw_groups_.clear();
    fire_emitters_.clear();
    spark_emitters_.clear();
    fire_spawn_time_.clear();
    bomb_spawn_time_.clear();
    emitted_anchors_.clear();
    active_fires_.clear();
    active_bombs_.clear();
    last_map_w_ = 0u;
    last_map_h_ = 0u;
    last_time_sec_ = -1.0f;
    has_initial_frame_ = false;
    lunchbox_item_idx_ = -1;
    dynamic_shadow_pose_hash_ = kDynamicShadowHashSeed;
    dynamic_shadow_instances_ = 0u;
    static_shadow_casters_.clear();
    loaded_count_ = 0u;
    vram_bytes_ = 0u;
}

uint64_t ItemsRenderer3D::mix_dynamic_shadow_instance(uint64_t hash,
                                                      int32_t item_idx,
                                                      const InstanceData3D& inst) noexcept {
    const uint64_t qid = static_cast<uint64_t>(static_cast<uint32_t>(item_idx));
    return mix_shadow_transform(hash ^ (qid * UINT64_C(0x517CC1B727220A95)), inst);
}

ItemsRenderer3D::StaticShadowCaster ItemsRenderer3D::make_static_shadow_caster(
    int32_t item_idx,
    const InstanceData3D& inst,
    float cull_x,
    float cull_z,
    bool is_grass,
    bool is_plant,
    bool include_pose) noexcept {
    uint64_t hash = kDynamicShadowHashSeed;
    const uint64_t qid = static_cast<uint64_t>(static_cast<uint32_t>(item_idx));
    hash = (hash ^ qid) * UINT64_C(1099511628211);
    auto mix_f = [&hash](float value) noexcept {
        const float norm = (value == 0.0f) ? 0.0f : value;
        uint32_t bits = 0u;
        static_assert(sizeof(bits) == sizeof(norm));
        std::memcpy(&bits, &norm, sizeof(bits));
        hash = (hash ^ static_cast<uint64_t>(bits)) * UINT64_C(1099511628211);
    };
    mix_f(inst.x);
    mix_f(inst.y);
    mix_f(inst.z);
    mix_f(inst.yaw);
    mix_f(inst.scale);
    if (include_pose) {
        mix_f(inst.pose_row);
        mix_f(inst.clip_max_row);
    }
    const uint64_t meta = (is_grass ? UINT64_C(1) : UINT64_C(0)) | (is_plant ? UINT64_C(2) : UINT64_C(0));
    hash = (hash ^ meta) * UINT64_C(1099511628211);
    hash ^= hash >> 30u;
    hash *= UINT64_C(0xBF58476D1CE4E5B9);
    hash ^= hash >> 27u;
    hash *= UINT64_C(0x94D049BB133111EB);
    hash ^= hash >> 31u;
    return StaticShadowCaster{hash, cull_x, cull_z, is_grass, is_plant};
}

bool ItemsRenderer3D::static_shadow_casters_match(const std::vector<StaticShadowCaster>& baked,
                                                  const std::vector<StaticShadowCaster>& current,
                                                  float baked_cx, float baked_cz,
                                                  float baked_hw, float baked_hh,
                                                  float cur_cx, float cur_cz,
                                                  float cur_hw, float cur_hh,
                                                  bool include_grass,
                                                  bool require_exact) noexcept {
    auto in_guaranteed_box = [](const StaticShadowCaster& c,
                                float cx, float cz, float hw, float hh) noexcept -> bool {
        const float margin = c.is_plant ? kStaticShadowTrackMarginPlant : kStaticShadowTrackMarginStructure;
        return std::fabs(c.cull_x - cx) <= (hw + margin) &&
               std::fabs(c.cull_z - cz) <= (hh + margin);
    };
    size_t i = 0u;
    size_t j = 0u;
    while (i < baked.size() || j < current.size()) {
        while (i < baked.size() && !include_grass && baked[i].is_grass) ++i;
        while (j < current.size() && !include_grass && current[j].is_grass) ++j;
        if (i >= baked.size() && j >= current.size()) break;

        if (i < baked.size() && j < current.size() && baked[i].signature == current[j].signature) {
            ++i;
            ++j;
            continue;
        }
        if (j >= current.size() || (i < baked.size() && baked[i].signature < current[j].signature)) {
            if (require_exact || in_guaranteed_box(baked[i], cur_cx, cur_cz, cur_hw, cur_hh)) {
                return false;
            }
            ++i;
        } else {
            if (require_exact || in_guaranteed_box(current[j], baked_cx, baked_cz, baked_hw, baked_hh)) {
                return false;
            }
            ++j;
        }
    }
    return true;
}

const GlModelAsset* ItemsRenderer3D::ensure_loaded(int32_t item_idx,
                                                   const ModelPackBundle& bundle,
                                                   TextureLibrary3D& tex_lib,
                                                   gl::GLuint shared_instance_vbo) {
    if (item_idx < 0 || static_cast<size_t>(item_idx) >= models_.size()) return nullptr;
    const size_t idx = static_cast<size_t>(item_idx);
    if (load_attempted_[idx] != 0u) return models_[idx].get();
    load_attempted_[idx] = 1u;

    const ItemMetric& metric = bundle.item_metrics()[idx];
    const std::string glb_name = metric.id + ".glb";
    const uint8_t* ptr = nullptr;
    size_t sz = 0u;
    if (!bundle.items_pack().read_entry(glb_name, ptr, sz)) {
        return nullptr;
    }

    BakedGltfCpu cpu{};
    if (!bake_glb_cpu(ptr, sz, false /* strip_root_xz */, cpu, nullptr, 24.0f)) {
        return nullptr;
    }
    fit_whiz_sprite(cpu, metric);
    if (is_canopy_[idx] != 0u) fit_canopy_clearance(cpu, metric.scale);
    auto asset = std::make_unique<GlModelAsset>();
    if (!asset->upload(cpu, tex_lib, shared_instance_vbo)) {
        return nullptr;
    }
    vram_bytes_ += asset->approx_vram_bytes();
    ++loaded_count_;
    models_[idx] = std::move(asset);
    return models_[idx].get();
}

const GlModelAsset* ItemsRenderer3D::load_anthill_asset(uint8_t team_id,
                                                        const ModelPackBundle& bundle,
                                                        TextureLibrary3D& tex_lib,
                                                        gl::GLuint shared_instance_vbo,
                                                        float* scale_out) {
    const int32_t item_idx = bundle.find_item_index_by_chd_id(kHillChdId[team_id & 3u]);
    if (item_idx < 0) return nullptr;
    const GlModelAsset* asset = ensure_loaded(item_idx, bundle, tex_lib, shared_instance_vbo);
    if (asset != nullptr && scale_out != nullptr) {
        *scale_out = bundle.item_metrics()[static_cast<size_t>(item_idx)].scale;
    }
    return asset;
}

const GlModelAsset* ItemsRenderer3D::load_item_asset_by_name(std::string_view lower_name,
                                                             const ModelPackBundle& bundle,
                                                             TextureLibrary3D& tex_lib,
                                                             gl::GLuint shared_instance_vbo,
                                                             float* scale_out) {
    const int32_t item_idx = bundle.find_item_index_by_name(lower_name);
    if (item_idx < 0) return nullptr;
    const GlModelAsset* asset = ensure_loaded(item_idx, bundle, tex_lib, shared_instance_vbo);
    if (asset != nullptr && scale_out != nullptr) {
        *scale_out = bundle.item_metrics()[static_cast<size_t>(item_idx)].scale;
    }
    return asset;
}

int32_t ItemsRenderer3D::resolve_item_index(int32_t anim_id,
                                            const ModelPackBundle& bundle,
                                            const ants::assets::AssetArchive* archive) const {
    if (anim_id < 0) return -1;
    const int32_t by_id = bundle.find_item_index_by_chd_id(anim_id);
    if (by_id >= 0) return by_id;
    if (archive != nullptr && static_cast<size_t>(anim_id) < archive->animation_count()) {
        return bundle.find_item_index_by_name(archive->get_animation(static_cast<uint32_t>(anim_id)).name);
    }
    return -1;
}

size_t ItemsRenderer3D::preload_for_level(const ModelPackBundle& bundle,
                                          TextureLibrary3D& tex_lib,
                                          gl::GLuint shared_instance_vbo,
                                          const SceneLevelCache& level_cache,
                                          const ants::assets::AssetArchive* archive,
                                          const ants::sim::Grid* grid) {
    if (models_.empty()) return 0u;
    const size_t before = loaded_count_;
    auto preload_idx = [&](int32_t item_idx) {
        if (item_idx >= 0) {
            (void)ensure_loaded(item_idx, bundle, tex_lib, shared_instance_vbo);
        }
    };

    // Standard dynamic gameplay props reused across matches
    for (int32_t id : kHillChdId) preload_idx(bundle.find_item_index_by_chd_id(id));
    for (int32_t id : kBombChdId) preload_idx(bundle.find_item_index_by_chd_id(id));
    preload_idx(bundle.find_item_index_by_chd_id(kFirewallChdId));
    for (size_t i = 1u; i < 6u; ++i) preload_idx(bundle.find_item_index_by_chd_id(kPowerupChdId[i]));
    for (const char* name : kDropperItemNames) preload_idx(bundle.find_item_index_by_name(name));
    preload_idx(lunchbox_item_idx_);
    static constexpr uint16_t kBridgeChdIds[5] = {
        ants::sim::TILE_BRIDGE1, ants::sim::TILE_BRIDGE2, ants::sim::TILE_BRIDGE3,
        ants::sim::TILE_BRIDGE4, ants::sim::TILE_BRIDGE4B
    };
    for (uint16_t bid : kBridgeChdIds) preload_idx(bundle.find_item_index_by_chd_id(static_cast<int32_t>(bid)));

    if (level_cache.valid) {
        // Unique Layer-2 static decor & food objects on this level
        for (const StaticMapObject& obj : level_cache.static_decor_objects) {
            int32_t idx = resolve_item_index(obj.anim_id, bundle, archive);
            if (idx < 0 && obj.tile_id != 0x7FFEu) {
                idx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(obj.tile_id));
            }
            preload_idx(idx);

            if ((obj.is_food || obj.from_block2) && grid != nullptr &&
                grid->in_bounds(static_cast<int32_t>(obj.anchor_x), static_cast<int32_t>(obj.anchor_y))) {
                const auto& anchor = grid->get_cell(obj.anchor_x, obj.anchor_y);
                if (!anchor.is_empty_overlay()) {
                    const int32_t stage_anim = level_cache.food_stage_anim_id(anchor.interactive_id);
                    int32_t fidx = resolve_item_index(stage_anim, bundle, archive);
                    if (fidx < 0) fidx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(anchor.interactive_id));
                    preload_idx(fidx);
                }
            }
        }
        // Unique Block-1 plant/flower sprites on this level
        for (const ObjectListSprite& spr : level_cache.object_list_sprites) {
            preload_idx(resolve_item_index(spr.anim_id, bundle, archive));
        }
    }
    return loaded_count_ - before;
}

void ItemsRenderer3D::collect(const ModelPackBundle& bundle,
                              TextureLibrary3D& tex_lib,
                              gl::GLuint shared_instance_vbo,
                              const ants::sim::WorldState& world,
                              const ants::assets::AssetArchive* archive,
                              const SceneList& scene,
                              uint8_t hud_team_id,
                              float min_tx, float max_tx,
                              float min_tz, float max_tz,
                              float time_sec,
                              const std::vector<InstanceData3D>& carried_lunchboxes) {
    for (int32_t id : active_item_order_) {
        buckets_[id].clear();
    }
    active_item_order_.clear();
    flat_instances_.clear();
    draw_groups_.clear();
    fire_emitters_.clear();
    spark_emitters_.clear();
    dynamic_shadow_pose_hash_ = kDynamicShadowHashSeed;
    dynamic_shadow_instances_ = 0u;
    static_shadow_casters_.clear();

    if (scene.map_width == 0u || scene.map_height == 0u) return;

    // Reset spawn-transition trackers on new map load or clock rewind
    if (scene.map_width != last_map_w_ || scene.map_height != last_map_h_ ||
        (last_time_sec_ >= 0.0f && time_sec + 0.05f < last_time_sec_)) {
        fire_spawn_time_.clear();
        bomb_spawn_time_.clear();
        has_initial_frame_ = false;
        last_map_w_ = scene.map_width;
        last_map_h_ = scene.map_height;
    }
    last_time_sec_ = time_sec;

    auto push_instance = [&](int32_t item_idx, const InstanceData3D& inst) {
        auto& vec = buckets_[item_idx];
        if (vec.empty()) active_item_order_.push_back(item_idx);
        vec.push_back(inst);
    };

    auto emit_item = [&](int32_t item_idx,
                         float anchor_x, float anchor_z,
                         float yaw, float y_lift, float scale_mul,
                         const char* clip_name, float clip_time,
                         float instance_flags,
                         bool loop_clip = true,
                         float max_clip_sec = -1.0f,
                         float fire_grow = 1.0f,
                         uint8_t team_id = 0u,
                         bool emit_sparks = true,
                         const SceneStructure* obstacle = nullptr,
                         bool allow_shroud = false,
                         bool is_plant_cull = false,
                         bool include_shadow_pose = false,
                         float shadow_cull_x = -1e9f,
                         float shadow_cull_z = -1e9f) {
        const GlModelAsset* asset = ensure_loaded(item_idx, bundle, tex_lib, shared_instance_vbo);
        if (asset == nullptr) return;
        const size_t uidx = static_cast<size_t>(item_idx);
        const ItemMetric& m = bundle.item_metrics()[uidx];
        float wx = anchor_x + m.ox;
        float wz = anchor_z + m.oz;
        float sc = m.scale * scale_mul;
        if (obstacle != nullptr && !m.is_plant && !skip_shadow_[uidx]) {
            fit_obstacle(world, *obstacle, asset->bbox_min(), asset->size(), wx, wz, sc);
        }
        const float wy = -asset->bbox_min()[1] * sc + y_lift;

        float pose_row = 0.0f;
        float clip_max_row = 0.0f;
        if (clip_name != nullptr && !asset->clips().empty()) {
            const BakedClip* clip = asset->find_clip(clip_name);
            if (clip == nullptr) clip = &asset->clips()[0];
            if (clip->frame_count > 1u && clip->duration > 1e-4f) {
                float lt = 0.0f;
                if (loop_clip) {
                    lt = std::fmod(std::max(0.0f, clip_time), clip->duration);
                } else {
                    const float cap = (max_clip_sec > 0.0f) ? std::min(max_clip_sec, clip->duration) : clip->duration;
                    lt = std::clamp(clip_time, 0.0f, cap);
                }
                const float u = std::clamp(lt / clip->duration, 0.0f, 1.0f);
                pose_row = static_cast<float>(clip->start_row) + u * static_cast<float>(clip->frame_count - 1u);
                clip_max_row = static_cast<float>(clip->start_row + clip->frame_count - 1u);
            }
        }

        if (asset->has_fire_emitter()) {
            const auto& fmin = asset->fire_min();
            const auto& fmax = asset->fire_max();
            const float fcx = wx + 0.5f * (fmin[0] + fmax[0]) * sc;
            const float fcz = wz + 0.5f * (fmin[2] + fmax[2]) * sc;
            const float fminy = wy + fmin[1] * sc;
            const float fg_xz = lerpf(0.84f, 1.0f, fire_grow);
            const float fg_h = lerpf(0.76f, 1.0f, fire_grow);
            const float fhx = std::max(0.10f, 0.5f * (fmax[0] - fmin[0]) * sc * fg_xz);
            const float fhspan = std::max(0.25f, (fmax[1] - fmin[1]) * sc * fg_h);
            const float fhz = std::max(0.10f, 0.5f * (fmax[2] - fmin[2]) * sc * fg_xz);
            fire_emitters_.push_back(FireEmitter3D{fcx, fminy, fcz, (allow_shroud ? -sc : sc) * fg_xz, fhx, fhspan, fhz, clip_time});
        }

        if (emit_sparks && asset->has_spark_emitter()) {
            const auto& sc_pt = asset->spark_center();
            const float cs = std::cos(yaw);
            const float sn = std::sin(yaw);
            const float rx = sc_pt[0] * cs + sc_pt[2] * sn;
            const float rz = -sc_pt[0] * sn + sc_pt[2] * cs;
            const float sx = wx + rx * sc;
            const float sy = wy + sc_pt[1] * sc;
            const float sz = wz + rz * sc;
            const float srad = std::max(0.085f, asset->spark_radius() * sc * 2.15f);
            const float seed = std::fmod(std::fabs(wx * 0.37f + wz * 0.71f), 1.0f);
            spark_emitters_.push_back(SparkEmitter3D{sx, sy, sz, srad, time_sec, seed, 1.45f, allow_shroud ? 1.0f : 0.0f});
        }

        if (!asset->batches().empty()) {
            InstanceData3D inst{};
            inst.x = wx;
            inst.y = wy;
            inst.z = wz;
            inst.yaw = yaw;
            inst.pose_row = pose_row;
            inst.clip_max_row = clip_max_row;
            inst.scale = sc;
            inst.extra = asset->is_jello() ? std::max(0.12f, asset->size()[1]) : 0.0f;
            inst.team_id = static_cast<float>(team_id & 3u);
            inst.allow_underwater = 0.0f;
            inst.flags = instance_flags;
            inst.phase = 0.0f;
            push_instance(item_idx, inst);
            const bool skip_sh = skip_shadow_[uidx] != 0u;
            const bool is_pu = is_powerup_[uidx] != 0u;
            const bool is_hill = is_anthill_[uidx] != 0u;
            if (!skip_sh && !item_uses_dynamic_shadow(is_pu, skip_sh, is_hill)) {
                const float scx = (shadow_cull_x > -1e8f) ? shadow_cull_x : anchor_x;
                const float scz = (shadow_cull_z > -1e8f) ? shadow_cull_z : anchor_z;
                static_shadow_casters_.push_back(make_static_shadow_caster(
                    item_idx, inst, scx, scz, is_grass_[uidx] != 0u, is_plant_cull, include_shadow_pose));
            }
        }
    };

    // Determine if any visible/own enemy thief is actively infiltrating each hill (sync hill Raid clip to Thief!)
    std::array<bool, 4> hill_raided = {false, false, false, false};
    std::array<float, 4> hill_raid_sec = {0.0f, 0.0f, 0.0f, 0.0f};
    for (const auto& a : world.ants) {
        if (a.state == ants::sim::UnitState::Infiltrating && a.target_team_id < 4u) {
            if (!world.fog_of_war_enabled || a.player_id == hud_team_id || world.are_allies(hud_team_id, a.player_id) ||
                a.target_team_id == hud_team_id || world.is_tile_visible(a.tile_x, a.tile_y)) {
                hill_raided[a.target_team_id] = true;
                for (const SceneAnt& sa : scene.ants) {
                    if (sa.id == a.id) {
                        hill_raid_sec[a.target_team_id] = static_cast<float>(sa.clip_elapsed_ms) * 0.001f;
                        break;
                    }
                }
            }
        }
    }

    // Collect active visible Bombers defusing adjacent ground bombs so the real 3D bomb squashes
    // and sinks smoothly into the earth while the fuse spark snuffs at cue 74 (u >= 0.56).
    std::vector<std::pair<uint64_t, float>> defusing_bombs;
    for (const SceneAnt& ant : scene.ants) {
        if (ant.frozen || ant.state != ants::sim::UnitState::DefusingBomb) continue;
        const uint8_t dir = ant.facing & 7u;
        const int32_t tc = ant.tile_x + kFacingDx[dir];
        const int32_t tr = ant.tile_y + kFacingDz[dir];
        if (tc < 0 || tr < 0 ||
            static_cast<uint32_t>(tc) >= scene.map_width ||
            static_cast<uint32_t>(tr) >= scene.map_height) {
            continue;
        }
        const float du = clamp01(static_cast<float>(ant.clip_elapsed_ms) / 1100.0f);
        defusing_bombs.emplace_back(pack_cell_key(tc, tr), du);
    }

    // 1. Gate structures before emitting geometry, shadows or embedded effects.
    emitted_anchors_.clear();
    active_fires_.clear();
    active_bombs_.clear();
    for (const SceneStructure& s : scene.structures) {
        bool in_vision = true;
        bool allied_item = false;
        if (s.kind == SceneStructureKind::FireWall || s.kind == SceneStructureKind::Bomb) {
            in_vision = !world.fog_of_war_enabled || world.is_tile_visible(s.anchor_col, s.anchor_row);
            const bool explored = !world.fog_of_war_enabled || world.is_tile_revealed(s.anchor_col, s.anchor_row);
            allied_item = s.team_or_kind < ants::sim::MAX_PLAYERS && world.are_allies(hud_team_id, s.team_or_kind);
            if (!in_vision && !((allied_item || world.visual_fog_memory) && explored)) continue;
        }
        if (s.kind == SceneStructureKind::FireWall) {
            const uint64_t fkey = pack_cell_key(s.anchor_col, s.anchor_row);
            active_fires_.insert(fkey);
            if (fire_spawn_time_.find(fkey) == fire_spawn_time_.end()) {
                fire_spawn_time_[fkey] = has_initial_frame_ ? time_sec : (time_sec - 10.0f);
            }
        } else if (s.kind == SceneStructureKind::Bomb) {
            const uint64_t bkey = pack_cell_key(s.anchor_col, s.anchor_row);
            active_bombs_.insert(bkey);
            if (bomb_spawn_time_.find(bkey) == bomb_spawn_time_.end()) {
                bomb_spawn_time_[bkey] = has_initial_frame_ ? time_sec : (time_sec - 10.0f);
            }
        }
        const float ac = static_cast<float>(s.anchor_col);
        const float ar = static_cast<float>(s.anchor_row);
        if (ac < min_tx - kStructureCullMarginX || ac > max_tx + kStructureCullMarginX ||
            ar < min_tz - kStructureCullMarginX || ar > max_tz + kStructureCullMarginSouth) continue;
        const auto fog = evaluate_structure_fog(world, s, hud_team_id);
        if (!fog.visible) continue;

        switch (s.kind) {
            case SceneStructureKind::StaticObject:
            case SceneStructureKind::Food: {
                const uint64_t akey = pack_cell_key(s.anchor_col, s.anchor_row);
                if (!emitted_anchors_.insert(akey).second) break;
                int32_t item_idx = resolve_item_index(s.anim_id, bundle, archive);
                if (item_idx < 0 && s.tile_id != 0x7FFEu) {
                    item_idx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(s.tile_id));
                }
                if (item_idx >= 0) {
                    const float phase = std::fmod(static_cast<float>(s.anchor_col * 7 + s.anchor_row * 13) * 0.29f, 1.3f);
                    // Keep multi-tile grass hedges strictly inside their authentic 1998 tile footprint
                    // (avoid oblique kLift southward shift spilling grass blades onto adjacent food like fdfrl1).
                    float dz_adj = 0.0f;
                    float sc_adj = 1.0f;
                    const int32_t chd = bundle.item_metrics()[static_cast<size_t>(item_idx)].chd_id;
                    if (chd == 1324) {         // grassmed1 (horizontal hedge)
                        dz_adj = -0.40f;
                        sc_adj = 0.96f;
                    } else if (chd == 1326) {  // grassmed2 (vertical hedge — stays north of row+4 food!)
                        dz_adj = -0.44f;
                        sc_adj = 0.90f;
                    } else if (chd == 1327) {  // grassmed3 (SW-NE diagonal hedge)
                        dz_adj = -0.46f;
                        sc_adj = 0.94f;
                    } else if (chd == 1329) {  // grassmed4 (NW-SE diagonal hedge)
                        dz_adj = -0.44f;
                        sc_adj = 0.94f;
                    }
                    emit_item(item_idx, ac, ar + dz_adj, 0.0f, 0.0f, sc_adj, "idle", time_sec + phase, fog.instance_flags,
                              true, -1.0f, 1.0f, 0u, true, &s, false, false, false, ac, ar);
                }
                break;
            }
            case SceneStructureKind::Anthill: {
                const uint64_t akey = pack_cell_key(s.anchor_col, s.anchor_row);
                if (!emitted_anchors_.insert(akey).second) break;
                const size_t t = static_cast<size_t>(s.team_or_kind & 3u);
                const int32_t item_idx = bundle.find_item_index_by_chd_id(kHillChdId[t]);
                if (item_idx >= 0) {
                    emit_item(item_idx, ac, ar, 0.0f, 0.0f, 1.0f,
                              hill_raided[t] ? "raid" : "idle",
                              hill_raided[t] ? hill_raid_sec[t] : (time_sec + static_cast<float>(t) * 0.4f),
                              fog.instance_flags, !hill_raided[t], -1.0f, 1.0f, static_cast<uint8_t>(t));
                }
                break;
            }
            case SceneStructureKind::Bridge: {
                const int32_t item_idx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(s.tile_id));
                if (item_idx >= 0) {
                    emit_item(item_idx, ac, ar, 0.0f, 0.012f, 1.0f, nullptr, 0.0f, fog.instance_flags);
                }
                break;
            }
            case SceneStructureKind::FireWall: {
                const int32_t item_idx = bundle.find_item_index_by_chd_id(kFirewallChdId);
                if (item_idx >= 0) {
                    const uint64_t fkey = pack_cell_key(s.anchor_col, s.anchor_row);
                    const float age = std::max(0.0f, time_sec - fire_spawn_time_[fkey]);
                    const float grow = smooth01(age / 0.30f);
                    const float bed_scale = lerpf(0.74f, 1.0f, grow);
                    const float phase = std::fmod(static_cast<float>(s.anchor_col * 5 + s.anchor_row * 11) * 0.31f, 2.0f);
                    emit_item(item_idx, ac, ar, 0.0f, 0.0f, bed_scale, "idle", time_sec + phase,
                              in_vision ? 1.0f : encode_cohesive_fog_flag(0.0f), true, -1.0f, grow, 0u, true, nullptr, allied_item);
                }
                break;
            }
            case SceneStructureKind::Bomb: {
                // Map bombs can be neutral while retaining their original team color.
                const size_t bteam = static_cast<size_t>(
                    s.tile_id >= ants::sim::BOMB_BLACK
                        ? ((static_cast<uint32_t>(s.tile_id) - ants::sim::BOMB_BLACK) & 3u)
                        : (s.team_or_kind & 3u));
                const int32_t item_idx = bundle.find_item_index_by_chd_id(kBombChdId[bteam]);
                if (item_idx >= 0) {
                    const uint64_t bkey = pack_cell_key(s.anchor_col, s.anchor_row);
                    float defuse_u = -1.0f;
                    for (const auto& db : defusing_bombs) {
                        if (db.first == bkey) {
                            defuse_u = std::max(defuse_u, db.second);
                        }
                    }
                    if (defuse_u >= 0.95f) break;
                    const float age = std::max(0.0f, time_sec - bomb_spawn_time_[bkey]);
                    const float settle = (age < 0.26f)
                        ? (1.0f + 0.09f * std::exp(-age * 14.0f) * std::sin(age * 28.0f))
                        : 1.0f;
                    float y_off = 0.0f;
                    float defuse_sc = 1.0f;
                    bool keep_sparks = true;
                    if (defuse_u >= 0.0f) {
                        // Beat 2 (0.22..0.56): braced push-down compression quiver;
                        // Beat 3 (0.45..0.95): smooth push-into-earth squash & sink as steam erupts.
                        const float push_w = smooth01((defuse_u - 0.20f) / 0.16f) *
                                             (1.0f - smooth01((defuse_u - 0.56f) / 0.12f));
                        const float sink_u = smooth01((defuse_u - 0.45f) / 0.50f);
                        y_off = -0.045f * push_w - 0.40f * sink_u;
                        defuse_sc = (1.0f - 0.08f * push_w) * lerpf(1.0f, 0.22f, sink_u);
                        keep_sparks = (defuse_u < 0.56f);
                    }
                    // Subtle +24% readability scale (~0.46 tiles wide, cleanly within 1 tile) so team color pops at gameplay zoom
                    const float bomb_scale = 1.24f * settle * defuse_sc;
                    const float phase = std::fmod(static_cast<float>(s.anchor_col * 3 + s.anchor_row * 7) * 0.43f, 1.5f);
                    emit_item(item_idx, ac, ar, 0.0f, y_off, bomb_scale, "idle", time_sec + phase,
                              in_vision ? 1.0f : encode_cohesive_fog_flag(0.0f), true, -1.0f, 1.0f, static_cast<uint8_t>(bteam),
                              keep_sparks, nullptr, allied_item);
                }
                break;
            }
            case SceneStructureKind::Lunchbox: {
                if (lunchbox_item_idx_ >= 0) {
                    emit_item(lunchbox_item_idx_, ac, ar, 0.0f, 0.0f, 1.0f, nullptr, 0.0f, fog.instance_flags);
                }
                break;
            }
            case SceneStructureKind::PowerUp: {
                int32_t item_idx = (s.team_or_kind >= 1u && s.team_or_kind <= 5u)
                    ? bundle.find_item_index_by_chd_id(kPowerupChdId[s.team_or_kind])
                    : resolve_item_index(s.anim_id, bundle, archive);
                if (item_idx < 0 && s.tile_id != 0x7FFEu) {
                    item_idx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(s.tile_id));
                }
                if (item_idx >= 0) {
                    const float phase = std::fmod(static_cast<float>(s.anchor_col * 11 + s.anchor_row * 17) * 0.71f, 6.28318f);
                    const float hover_y = 0.08f + 0.055f * std::sin(time_sec * 2.8f + phase);
                    const float spin_yaw = time_sec * 1.15f + phase;
                    emit_item(item_idx, ac, ar, spin_yaw, hover_y, 1.0f, "idle", time_sec + phase, fog.instance_flags);
                }
                break;
            }
        }
    }

    // Prune cleared fire/bomb cells so re-igniting or re-planting the same tile transitions cleanly
    for (auto it = fire_spawn_time_.begin(); it != fire_spawn_time_.end(); ) {
        if (active_fires_.find(it->first) == active_fires_.end()) it = fire_spawn_time_.erase(it);
        else ++it;
    }
    for (auto it = bomb_spawn_time_.begin(); it != bomb_spawn_time_.end(); ) {
        if (active_bombs_.find(it->first) == active_bombs_.end()) it = bomb_spawn_time_.erase(it);
        else ++it;
    }
    has_initial_frame_ = true;

    // 1b. Smooth set-down handoff for Bombers currently in PlantingBomb (hands release at u=0.62 -> ground at u=1.0)
    for (const SceneAnt& ant : scene.ants) {
        if (ant.frozen || ant.state != ants::sim::UnitState::PlantingBomb) continue;
        const float u = clamp01(static_cast<float>(ant.clip_elapsed_ms) / 1360.0f);
        if (u < 0.62f) continue;
        const uint8_t dir = ant.facing & 7u;
        const int32_t tc = ant.tile_x + kFacingDx[dir];
        const int32_t tr = ant.tile_y + kFacingDz[dir];
        if (tc < 0 || tr < 0 ||
            static_cast<uint32_t>(tc) >= scene.map_width ||
            static_cast<uint32_t>(tr) >= scene.map_height) {
            continue;
        }
        if (active_bombs_.find(pack_cell_key(tc, tr)) != active_bombs_.end()) continue;
        if (world.fog_of_war_enabled && !world.is_tile_visible(tc, tr)) continue;
        const float ftc = static_cast<float>(tc);
        const float ftr = static_cast<float>(tr);
        if (ftc < min_tx - kPlantCullMarginX || ftc > max_tx + kPlantCullMarginX ||
            ftr < min_tz - kPlantCullMarginX || ftr > max_tz + kPlantCullMarginSouth) continue;

        const size_t bteam = static_cast<size_t>(ant.player_id & 3u);
        const int32_t item_idx = bundle.find_item_index_by_chd_id(kBombChdId[bteam]);
        if (item_idx < 0) continue;

        const float du = clamp01((u - 0.62f) / 0.38f);
        const float ease = smooth01(du);
        const float rem = 1.0f - ease;
        const float start_x = static_cast<float>(ant.tile_x) + static_cast<float>(kFacingDx[dir]) * 0.44f;
        const float start_z = static_cast<float>(ant.tile_y) + static_cast<float>(kFacingDz[dir]) * 0.44f;
        const float anchor_x = lerpf(start_x, ftc, ease);
        const float anchor_z = lerpf(start_z, ftr, ease);
        const float y_lift = 0.24f * rem * rem + 0.04f * std::sin(du * 3.14159265f);
        const float sc_mul = lerpf(0.96f, 1.24f, ease);
        const float phase = std::fmod(static_cast<float>(tc * 3 + tr * 7) * 0.43f, 1.5f);
        emit_item(item_idx, anchor_x, anchor_z, 0.0f, y_lift, sc_mul, "idle", time_sec + phase, 1.0f,
                  true, -1.0f, 1.0f, static_cast<uint8_t>(bteam), true, nullptr, false, false, false, ftc, ftr);
    }

    // 2. Object-list plants (Block-1 clovers, flowers, droppers) from SceneList —
    // strictly honor the map's actual animation ID (421 flower1 stays still; 420 dflower1 dances).
    for (const ScenePlant& spr : scene.plants) {
        const float tx = static_cast<float>(spr.px) / 32.0f;
        const float tz = static_cast<float>(spr.py) / 32.0f;
        if (tx < min_tx - kPlantCullMarginX || tx > max_tx + kPlantCullMarginX ||
            tz < min_tz - kPlantCullMarginX || tz > max_tz + kPlantCullMarginSouth) continue;

        const int32_t cell_c = static_cast<int32_t>(spr.col);
        const int32_t cell_r = static_cast<int32_t>(spr.row);
        const auto fog = evaluate_cell_fog(world, cell_c, cell_r);
        if (!fog.visible) continue;
        const int32_t item_idx = resolve_item_index(spr.anim_id, bundle, archive);
        if (item_idx >= 0) {
            const float phase = std::fmod(static_cast<float>(cell_c * 9 + cell_r * 5) * 0.37f, 2.0f);
            // Subtle deterministic per-cell scale stagger (roots stay grounded at Y = 0) to prevent coplanar
            // petal z-fighting when a community map places identical flowers side-by-side.
            const int32_t stagger_idx = ((cell_c * 3 + cell_r * 5) & 3);
            const float canopy_scale = kMinCanopyScale + 0.012f * static_cast<float>(stagger_idx);
            emit_item(item_idx, tx - 0.5f, tz - 0.5f, 0.0f, 0.0f, canopy_scale, "idle", time_sec + phase, fog.instance_flags,
                      true, -1.0f, 1.0f, 0u, true, nullptr, false, true, false, tx, tz);
        }
    }

    // 3. Falling flower-dropper droplets (fog-gated by SceneList, strictly 0.78 s one-shot clamped)
    for (const SceneFlowerDropper& fd : scene.flower_droppers) {
        const size_t pt = fd.powerup_type < 5u ? static_cast<size_t>(fd.powerup_type) : 1u;
        const int32_t item_idx = bundle.find_item_index_by_name(kDropperItemNames[pt]);
        if (item_idx >= 0) {
            // FD_* metrics project the high first sprite onto the ground. The
            // clip already animates height, so use the landed pickup's XZ origin.
            const auto& clip = bundle.item_metrics()[static_cast<size_t>(item_idx)];
            const auto kind = dropper_pickup_kind(fd.powerup_type);
            const auto anchor = dropper_anchor(fd, clip, bundle.find_item_by_chd_id(kPowerupChdId[kind]));
            emit_item(item_idx, anchor[0], anchor[1],
                      0.0f, 0.0f, 1.0f, "idle", clamp_flower_dropper_time_sec(fd.elapsed_ms),
                      1.0f, false /* loop_clip */, kFlowerDropperClampSec, 1.0f, 0u, true, nullptr, false, false, true,
                      static_cast<float>(fd.drop_col) + 0.5f, static_cast<float>(fd.drop_row) + 0.5f);
        }
    }

    std::sort(static_shadow_casters_.begin(), static_shadow_casters_.end(),
              [](const StaticShadowCaster& a, const StaticShadowCaster& b) noexcept {
                  if (a.signature != b.signature) return a.signature < b.signature;
                  if (a.cull_x != b.cull_x) return a.cull_x < b.cull_x;
                  return a.cull_z < b.cull_z;
              });

    // Flatten static/map items into single frame instance vector for one GPU upload.
    // Hash spinning power-ups and waving flags (including raids) for desktop cache invalidation
    // and keep those groups out of the cached WebGL2 map.
    for (int32_t item_idx : active_item_order_) {
        const auto& vec = buckets_[item_idx];
        if (vec.empty()) continue;
        const size_t uidx = static_cast<size_t>(item_idx);
        const GlModelAsset* asset = models_[uidx].get();
        if (asset == nullptr) continue;
        const uint32_t base = static_cast<uint32_t>(flat_instances_.size());
        const uint32_t count = static_cast<uint32_t>(vec.size());
        flat_instances_.insert(flat_instances_.end(), vec.begin(), vec.end());
        const bool skip_sh = skip_shadow_[uidx] != 0u;
        const bool is_pu = is_powerup_[uidx] != 0u;
        const bool is_hill = is_anthill_[uidx] != 0u;
        const bool is_dyn = item_uses_dynamic_shadow(is_pu, skip_sh, is_hill);
        if (is_dyn) {
            dynamic_shadow_instances_ += vec.size();
            for (const InstanceData3D& inst : vec) {
                dynamic_shadow_pose_hash_ = mix_dynamic_shadow_instance(dynamic_shadow_pose_hash_, item_idx, inst);
            }
        }
        draw_groups_.push_back(DrawGroup{
            asset,
            base,
            count,
            skip_sh,
            is_grass_[uidx] != 0u,
            asset->is_jello(),
            is_pu,
            is_canopy_[uidx] != 0u,
            is_dyn
        });
    }

    // 4. Carried lunchboxes emitted by visible worker/thief ants — kept in their own dynamic-shadow
    // draw group so WebGL2 renders them into shadow_dyn_tex_ instead of baking ghost shadows into
    // the cached static shadow map while ants walk.
    if (!carried_lunchboxes.empty() && lunchbox_item_idx_ >= 0) {
        const GlModelAsset* asset = ensure_loaded(lunchbox_item_idx_, bundle, tex_lib, shared_instance_vbo);
        if (asset != nullptr) {
            const uint32_t base = static_cast<uint32_t>(flat_instances_.size());
            const uint32_t count = static_cast<uint32_t>(carried_lunchboxes.size());
            flat_instances_.insert(flat_instances_.end(), carried_lunchboxes.begin(), carried_lunchboxes.end());
            const bool lb_skip = skip_shadow_[static_cast<size_t>(lunchbox_item_idx_)] != 0u;
            const bool lb_dyn = !lb_skip;
            if (lb_dyn) {
                dynamic_shadow_instances_ += carried_lunchboxes.size();
                for (const InstanceData3D& inst : carried_lunchboxes) {
                    dynamic_shadow_pose_hash_ = mix_dynamic_shadow_instance(dynamic_shadow_pose_hash_, lunchbox_item_idx_, inst);
                }
            }
            draw_groups_.push_back(DrawGroup{
                asset,
                base,
                count,
                lb_skip,
                false,
                asset->is_jello(),
                false,
                false,
                lb_dyn
            });
        }
    }
}

}  // namespace ants::app::render3d
