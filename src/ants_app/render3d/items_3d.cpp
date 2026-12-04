#include "ants_app/render3d/items_3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_set>

namespace ants::app::render3d {

namespace {

// CHD Table-4 animation IDs for dynamic runtime items
constexpr int32_t kHillChdId[4] = {248, 247, 246, 245};       // 0=GREENHILL, 1=REDHILL, 2=BLUEHILL, 3=BLACKHILL
constexpr int32_t kBombChdId[4] = {130, 129, 132, 131};       // 0=greenbomb, 1=redbomb, 2=bluebomb, 3=blackbomb
constexpr int32_t kPowerupChdId[6] = {-1, 64, 66, 63, 62, 65};  // 1=pu_bomb, 2=pu_mason, 3=pu_thief, 4=pu_comb, 5=pu_swim
constexpr int32_t kFirewallChdId = 134;                       // wallup04
constexpr int32_t kLunchboxChdId = 356;                       // lunchbox

constexpr const char* kDropperItemNames[5] = {
    "fd_bomb", "fd_comb", "fd_thief", "fd_swim", "fd_fire"
};

bool starts_with(std::string_view s, std::string_view prefix) noexcept {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

uint64_t pack_cell_key(int32_t c, int32_t r) noexcept {
    return (static_cast<uint64_t>(static_cast<uint32_t>(r)) << 32) | static_cast<uint32_t>(c);
}

}  // namespace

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
    for (size_t i = 0; i < n; ++i) {
        const ItemMetric& m = bundle.item_metrics()[i];
        if (starts_with(m.key_lower, "grass")) {
            skip_shadow_[i] = 1u;
        }
    }
    lunchbox_item_idx_ = bundle.find_item_index_by_chd_id(kLunchboxChdId);
    if (lunchbox_item_idx_ < 0) lunchbox_item_idx_ = bundle.find_item_index_by_name("lunchbox");
    dflower1_item_idx_ = bundle.find_item_index_by_name("dflower1");
    if (const ItemMetric* fl = bundle.find_item_by_name("flower1")) {
        flower1_chd_id_ = fl->chd_id;
    }
    return n > 0u;
}

void ItemsRenderer3D::shutdown() noexcept {
    models_.clear();
    load_attempted_.clear();
    skip_shadow_.clear();
    buckets_.clear();
    active_item_order_.clear();
    flat_instances_.clear();
    draw_groups_.clear();
    lunchbox_item_idx_ = -1;
    dflower1_item_idx_ = -1;
    loaded_count_ = 0u;
    vram_bytes_ = 0u;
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
    auto asset = std::make_unique<GlModelAsset>();
    if (!asset->upload(cpu, tex_lib, shared_instance_vbo)) {
        return nullptr;
    }
    vram_bytes_ += asset->approx_vram_bytes();
    ++loaded_count_;
    models_[idx] = std::move(asset);
    return models_[idx].get();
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

void ItemsRenderer3D::collect(const ModelPackBundle& bundle,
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
                              std::vector<TerrainGlow>& glows_out) {
    for (int32_t id : active_item_order_) {
        buckets_[id].clear();
    }
    active_item_order_.clear();
    flat_instances_.clear();
    draw_groups_.clear();

    const int32_t map_w = static_cast<int32_t>(grid.width());
    const int32_t map_h = static_cast<int32_t>(grid.height());
    if (map_w <= 0 || map_h <= 0) return;

    const bool fog = world.fog_of_war_enabled;
    auto explored = [&](int32_t c, int32_t r) -> bool {
        return !fog || world.is_tile_revealed(c, r);
    };

    auto food_stage_anim = [&](uint16_t tile) -> int32_t {
        if (tile < tile_anim_id.size() && tile_anim_id[tile] >= 0) return tile_anim_id[tile];
        return (archive != nullptr && tile < archive->animation_count()) ? static_cast<int32_t>(tile) : -1;
    };

    auto push_instance = [&](int32_t item_idx, const InstanceData3D& inst) {
        auto& vec = buckets_[item_idx];
        if (vec.empty()) active_item_order_.push_back(item_idx);
        vec.push_back(inst);
    };

    auto emit_item = [&](int32_t item_idx,
                         float anchor_x, float anchor_z,
                         float yaw, float y_lift, float scale_mul,
                         const char* clip_name, float clip_time,
                         bool fog_exempt) {
        const GlModelAsset* asset = ensure_loaded(item_idx, bundle, tex_lib, shared_instance_vbo);
        if (asset == nullptr) return;
        const ItemMetric& m = bundle.item_metrics()[static_cast<size_t>(item_idx)];
        const float wx = anchor_x + m.ox;
        const float wz = anchor_z + m.oz;
        const float sc = m.scale * scale_mul;
        const float wy = -asset->bbox_min()[1] * sc + y_lift;

        float pose_row = 0.0f;
        float clip_max_row = 0.0f;
        if (clip_name != nullptr && !asset->clips().empty()) {
            const BakedClip* clip = asset->find_clip(clip_name);
            if (clip == nullptr) clip = &asset->clips()[0];
            if (clip->frame_count > 1u && clip->duration > 1e-4f) {
                const float lt = std::fmod(std::max(0.0f, clip_time), clip->duration);
                const float u = std::clamp(lt / clip->duration, 0.0f, 1.0f);
                pose_row = static_cast<float>(clip->start_row) + u * static_cast<float>(clip->frame_count - 1u);
                clip_max_row = static_cast<float>(clip->start_row + clip->frame_count - 1u);
            }
        }

        InstanceData3D inst{};
        inst.x = wx;
        inst.y = wy;
        inst.z = wz;
        inst.yaw = yaw;
        inst.pose_row = pose_row;
        inst.clip_max_row = clip_max_row;
        inst.scale = sc;
        inst.extra = asset->is_jello() ? std::max(0.12f, asset->size()[1]) : 0.0f;
        inst.team_id = 0.0f;
        inst.allow_underwater = 0.0f;
        inst.flags = fog_exempt ? 1.0f : 0.0f;
        inst.phase = 0.0f;
        push_instance(item_idx, inst);
    };

    // Determine if any enemy thief is actively infiltrating each hill (triggers hill Raid clip!)
    std::array<bool, 4> hill_raided = {false, false, false, false};
    for (const auto& a : world.ants) {
        if (a.state == ants::sim::UnitState::Infiltrating && a.target_team_id < 4u) {
            hill_raided[a.target_team_id] = true;
        }
    }

    // Build set of active flower dropper anchor tiles so flower1 upgrades to animated dflower1
    std::unordered_set<uint64_t> dropper_tiles;
    for (const auto& fd : world.flower_droppers) {
        dropper_tiles.insert(pack_cell_key(fd.x, fd.y));
    }

    constexpr int32_t kMargin = 4;
    const int32_t start_col = std::max<int32_t>(0, static_cast<int32_t>(std::floor(min_tx)) - kMargin);
    const int32_t end_col   = std::min<int32_t>(map_w - 1, static_cast<int32_t>(std::ceil(max_tx)) + kMargin);
    const int32_t start_row = std::max<int32_t>(0, static_cast<int32_t>(std::floor(min_tz)) - kMargin);
    const int32_t end_row   = std::min<int32_t>(map_h - 1, static_cast<int32_t>(std::ceil(max_tz)) + kMargin);

    std::unordered_set<uint64_t> emitted_anchors;

    for (int32_t r = start_row; r <= end_row; ++r) {
        for (int32_t c = start_col; c <= end_col; ++c) {
            const size_t cell_idx = static_cast<size_t>(r) * static_cast<size_t>(map_w) + static_cast<size_t>(c);

            // 1. Static layer-2 object anchored on this cell
            if (level_set && cell_idx < object_index_by_cell.size() && object_index_by_cell[cell_idx] >= 0) {
                const MapDecorRef& obj = static_decor[static_cast<size_t>(object_index_by_cell[cell_idx])];
                int32_t anim_id = obj.anim_id;
                bool visible = true;
                if (obj.is_food) {
                    const auto& anchor = grid.get_cell(obj.anchor_x, obj.anchor_y);
                    if (!anchor.has_food() || !explored(c, r)) {
                        visible = false;
                    } else {
                        const int32_t stage = food_stage_anim(anchor.interactive_id);
                        if (stage >= 0) anim_id = stage;
                    }
                }
                if (visible && anim_id >= 0) {
                    const int32_t item_idx = resolve_item_index(anim_id, bundle, archive);
                    if (item_idx >= 0) {
                        const float phase = std::fmod(static_cast<float>(c * 7 + r * 13) * 0.29f, 1.3f);
                        emit_item(item_idx, static_cast<float>(c), static_cast<float>(r),
                                  0.0f, 0.0f, 1.0f, "idle", time_sec + phase, false);
                        emitted_anchors.insert(pack_cell_key(c, r));
                    }
                }
            }

            // 2. Anthills anchored on this cell
            if (has_anthill_bases) {
                for (size_t t = 0; t < 4u; ++t) {
                    if (hill_anchors[t].anchor_x == c && hill_anchors[t].anchor_y == r) {
                        const int32_t item_idx = bundle.find_item_index_by_chd_id(kHillChdId[t]);
                        if (item_idx >= 0) {
                            emit_item(item_idx, static_cast<float>(c), static_cast<float>(r),
                                      0.0f, 0.0f, 1.0f, hill_raided[t] ? "raid" : "idle",
                                      time_sec + static_cast<float>(t) * 0.4f, false);
                            emitted_anchors.insert(pack_cell_key(c, r));
                        }
                    }
                }
            }

            // 2b. Fog-of-war body-cell reveal path (matches 2D draw_object_from_body_cell)
            const auto& cell = grid.get_cell(static_cast<uint32_t>(c), static_cast<uint32_t>(r));
            if (fog && level_set && !cell.is_empty_overlay()) {
                const int32_t ax = cell.anchor_x;
                const int32_t ay = cell.anchor_y;
                if (ax >= 0 && ay >= 0 && grid.in_bounds(ax, ay) && (ax != c || ay != r) &&
                    explored(c, r) && !explored(ax, ay)) {
                    const uint64_t akey = pack_cell_key(ax, ay);
                    if (emitted_anchors.find(akey) == emitted_anchors.end()) {
                        const size_t aidx = static_cast<size_t>(ay) * static_cast<size_t>(map_w) + static_cast<size_t>(ax);
                        if (aidx < object_index_by_cell.size() && object_index_by_cell[aidx] >= 0) {
                            const MapDecorRef& obj = static_decor[static_cast<size_t>(object_index_by_cell[aidx])];
                            int32_t anim_id = obj.anim_id;
                            if (obj.is_food) {
                                const int32_t stage = food_stage_anim(cell.interactive_id);
                                if (stage >= 0) anim_id = stage;
                            }
                            const int32_t item_idx = resolve_item_index(anim_id, bundle, archive);
                            if (item_idx >= 0) {
                                emit_item(item_idx, static_cast<float>(ax), static_cast<float>(ay),
                                          0.0f, 0.0f, 1.0f, "idle", time_sec, false);
                                emitted_anchors.insert(akey);
                            }
                        }
                    }
                }
            }

            // 3. Runtime layer-2 cells (bridges, fire walls, bombs, lunchboxes, power-ups)
            if (cell.is_empty_overlay()) continue;

            // All 5 bridges (bridge1..4, bridge4b) — never fog-hidden
            if ((cell.interactive_id >= ants::sim::TILE_BRIDGE1 && cell.interactive_id <= ants::sim::TILE_BRIDGE4) ||
                cell.interactive_id == ants::sim::TILE_BRIDGE4B) {
                const int32_t item_idx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(cell.interactive_id));
                if (item_idx >= 0) {
                    emit_item(item_idx, static_cast<float>(c), static_cast<float>(r),
                              0.0f, 0.012f, 1.0f, nullptr, 0.0f, false);
                }
                continue;
            }

            if (cell.has_fire()) {
                if (explored(c, r)) {
                    const int32_t item_idx = bundle.find_item_index_by_chd_id(kFirewallChdId);
                    if (item_idx >= 0) {
                        const float phase = std::fmod(static_cast<float>(c * 5 + r * 11) * 0.31f, 2.0f);
                        emit_item(item_idx, static_cast<float>(c), static_cast<float>(r),
                                  0.0f, 0.0f, 1.0f, "idle", time_sec + phase, true);
                    }
                    if (glows_out.size() < 8u) {
                        glows_out.push_back(TerrainGlow{static_cast<float>(c) + 0.5f, static_cast<float>(r) + 0.5f,
                                                        2.1f, 0.72f, 1.85f, 0.68f, 0.16f});
                    }
                }
                continue;
            }

            if (cell.has_bomb()) {
                if (explored(c, r)) {
                    const size_t bteam = static_cast<size_t>((cell.interactive_id - ants::sim::BOMB_BLACK) % 4u);
                    const int32_t item_idx = bundle.find_item_index_by_chd_id(kBombChdId[bteam]);
                    if (item_idx >= 0) {
                        const float phase = std::fmod(static_cast<float>(c * 3 + r * 7) * 0.43f, 1.5f);
                        emit_item(item_idx, static_cast<float>(c), static_cast<float>(r),
                                  0.0f, 0.0f, 1.0f, "idle", time_sec + phase, true);
                    }
                }
                continue;
            }

            if (cell.has_lunchbox()) {
                if (explored(c, r) && lunchbox_item_idx_ >= 0) {
                    emit_item(lunchbox_item_idx_, static_cast<float>(c), static_cast<float>(r),
                              0.0f, 0.0f, 1.0f, nullptr, 0.0f, true);
                }
                continue;
            }

            if (cell.has_powerup()) {
                if (explored(c, r) && cell.powerup_type >= 1u && cell.powerup_type <= 5u) {
                    const int32_t item_idx = bundle.find_item_index_by_chd_id(kPowerupChdId[cell.powerup_type]);
                    if (item_idx >= 0) {
                        const float phase = std::fmod(static_cast<float>(c * 11 + r * 17) * 0.71f, 6.28318f);
                        const float hover_y = 0.08f + 0.055f * std::sin(time_sec * 2.8f + phase);
                        const float spin_yaw = time_sec * 1.15f + phase;
                        emit_item(item_idx, static_cast<float>(c), static_cast<float>(r),
                                  spin_yaw, hover_y, 1.0f, "idle", time_sec + phase, true);
                    }
                }
            }
        }
    }

    // Fallback for synthetic grids without layer-2 hill anchors
    if (!has_anthill_bases) {
        for (const auto& a : grid.anthills()) {
            if (fog && a.team_id != hud_team_id && !explored(static_cast<int32_t>(a.x), static_cast<int32_t>(a.y))) {
                continue;
            }
            const int32_t item_idx = bundle.find_item_index_by_chd_id(kHillChdId[a.team_id & 3u]);
            if (item_idx >= 0) {
                emit_item(item_idx, static_cast<float>(a.x), static_cast<float>(a.y),
                          0.0f, 0.0f, 1.0f, "idle", time_sec, false);
            }
        }
    }

    // 4. Object-list plants (Block 1 clovers, flowers, droppers)
    for (const MapPlantRef& spr : object_list_plants) {
        const float tx = static_cast<float>(spr.px) / 32.0f;
        const float tz = static_cast<float>(spr.py) / 32.0f;
        if (tx < min_tx - 5.0f || tx > max_tx + 5.0f || tz < min_tz - 5.0f || tz > max_tz + 5.0f) continue;

        int32_t item_idx = -1;
        const int32_t cell_c = static_cast<int32_t>(std::floor(tx));
        const int32_t cell_r = static_cast<int32_t>(std::floor(tz));
        if (spr.anim_id == flower1_chd_id_ && dflower1_item_idx_ >= 0 &&
            dropper_tiles.find(pack_cell_key(cell_c, cell_r)) != dropper_tiles.end()) {
            item_idx = dflower1_item_idx_;
        } else {
            item_idx = resolve_item_index(spr.anim_id, bundle, archive);
        }
        if (item_idx >= 0) {
            const float phase = std::fmod(static_cast<float>(cell_c * 9 + cell_r * 5) * 0.37f, 2.0f);
            emit_item(item_idx, tx - 0.5f, tz - 0.5f, 0.0f, 0.0f, 1.0f, "idle", time_sec + phase, false);
        }
    }

    // 5. Falling flower-dropper droplets (fog-gated)
    for (const auto& fd : world.flower_droppers) {
        if (!fd.is_dropping || !explored(fd.drop_x, fd.drop_y)) continue;
        const size_t pt = fd.powerup_type < 5u ? static_cast<size_t>(fd.powerup_type) : 1u;
        const int32_t item_idx = bundle.find_item_index_by_name(kDropperItemNames[pt]);
        if (item_idx >= 0) {
            emit_item(item_idx, static_cast<float>(fd.drop_x), static_cast<float>(fd.drop_y),
                      0.0f, 0.0f, 1.0f, "idle", static_cast<float>(fd.drop_elapsed_ms) * 0.001f, true);
        }
    }

    // 6. Carried lunchboxes emitted by visible worker/thief ants
    if (!carried_lunchboxes.empty() && lunchbox_item_idx_ >= 0) {
        if (ensure_loaded(lunchbox_item_idx_, bundle, tex_lib, shared_instance_vbo) != nullptr) {
            for (const InstanceData3D& box : carried_lunchboxes) {
                push_instance(lunchbox_item_idx_, box);
            }
        }
    }

    // Flatten into single frame instance vector for one GPU upload
    for (int32_t item_idx : active_item_order_) {
        const auto& vec = buckets_[item_idx];
        if (vec.empty()) continue;
        const GlModelAsset* asset = models_[static_cast<size_t>(item_idx)].get();
        if (asset == nullptr) continue;
        const uint32_t base = static_cast<uint32_t>(flat_instances_.size());
        const uint32_t count = static_cast<uint32_t>(vec.size());
        flat_instances_.insert(flat_instances_.end(), vec.begin(), vec.end());
        draw_groups_.push_back(DrawGroup{
            asset,
            base,
            count,
            skip_shadow_[static_cast<size_t>(item_idx)] != 0u,
            asset->is_jello()
        });
    }
}

}  // namespace ants::app::render3d
