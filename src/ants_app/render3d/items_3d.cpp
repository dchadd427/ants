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
constexpr float kTallOccluderMinHeight = 0.90f;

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
    exclude_tall_occluder_.assign(n, 0u);
    for (size_t i = 0; i < n; ++i) {
        const ItemMetric& m = bundle.item_metrics()[i];
        if (starts_with(m.key_lower, "grass") ||
            starts_with(m.key_lower, "clover") ||
            starts_with(m.key_lower, "puddle") ||
            starts_with(m.key_lower, "spill") ||
            starts_with(m.key_lower, "leaf") ||
            m.key_lower == "wallup04") {
            skip_shadow_[i] = 1u;
        }
        if (m.is_bridge ||
            m.key_lower == "wallup04" ||
            m.key_lower == "lunchbox" ||
            starts_with(m.key_lower, "pu_") ||
            starts_with(m.key_lower, "fd_") ||
            m.key_lower == "greenbomb" ||
            m.key_lower == "redbomb" ||
            m.key_lower == "bluebomb" ||
            m.key_lower == "blackbomb") {
            exclude_tall_occluder_[i] = 1u;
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
    exclude_tall_occluder_.clear();
    buckets_.clear();
    active_item_order_.clear();
    flat_instances_.clear();
    draw_groups_.clear();
    tall_occluders_.clear();
    fire_emitters_.clear();
    spark_emitters_.clear();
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
    tall_occluders_.clear();
    fire_emitters_.clear();
    spark_emitters_.clear();

    if (scene.map_width == 0u || scene.map_height == 0u) return;

    auto push_instance = [&](int32_t item_idx, const InstanceData3D& inst) {
        auto& vec = buckets_[item_idx];
        if (vec.empty()) active_item_order_.push_back(item_idx);
        vec.push_back(inst);
    };

    auto emit_item = [&](int32_t item_idx,
                         float anchor_x, float anchor_z,
                         float yaw, float y_lift, float scale_mul,
                         const char* clip_name, float clip_time,
                         bool fog_exempt,
                         bool loop_clip = true,
                         float max_clip_sec = -1.0f) {
        const GlModelAsset* asset = ensure_loaded(item_idx, bundle, tex_lib, shared_instance_vbo);
        if (asset == nullptr) return;
        const size_t uidx = static_cast<size_t>(item_idx);
        const ItemMetric& m = bundle.item_metrics()[uidx];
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

        const float world_h = asset->size()[1] * sc;
        const bool is_tall = (exclude_tall_occluder_[uidx] == 0u && world_h >= kTallOccluderMinHeight);

        if (is_tall) {
            tall_occluders_.push_back(TallOccluder3D{
                wx + asset->bbox_min()[0] * sc,
                wy + asset->bbox_min()[1] * sc,
                wz + asset->bbox_min()[2] * sc,
                wx + (asset->bbox_min()[0] + asset->size()[0]) * sc,
                wy + (asset->bbox_min()[1] + asset->size()[1]) * sc,
                wz + (asset->bbox_min()[2] + asset->size()[2]) * sc
            });
        }

        if (asset->has_fire_emitter()) {
            const auto& fmin = asset->fire_min();
            const auto& fmax = asset->fire_max();
            const float fcx = wx + 0.5f * (fmin[0] + fmax[0]) * sc;
            const float fcz = wz + 0.5f * (fmin[2] + fmax[2]) * sc;
            const float fminy = wy + fmin[1] * sc;
            const float fhx = std::max(0.10f, 0.5f * (fmax[0] - fmin[0]) * sc);
            const float fhspan = std::max(0.25f, (fmax[1] - fmin[1]) * sc);
            const float fhz = std::max(0.10f, 0.5f * (fmax[2] - fmin[2]) * sc);
            fire_emitters_.push_back(FireEmitter3D{fcx, fminy, fcz, sc, fhx, fhspan, fhz, clip_time});
        }

        if (asset->has_spark_emitter()) {
            const auto& sc_pt = asset->spark_center();
            const float cs = std::cos(yaw);
            const float sn = std::sin(yaw);
            const float rx = sc_pt[0] * cs + sc_pt[2] * sn;
            const float rz = -sc_pt[0] * sn + sc_pt[2] * cs;
            const float sx = wx + rx * sc;
            const float sy = wy + sc_pt[1] * sc;
            const float sz = wz + rz * sc;
            const float srad = std::max(0.03f, asset->spark_radius() * sc);
            const float seed = std::fmod(std::fabs(wx * 0.37f + wz * 0.71f), 1.0f);
            spark_emitters_.push_back(SparkEmitter3D{sx, sy, sz, srad, time_sec, seed, 1.0f, 0.0f});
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
            inst.team_id = 0.0f;
            inst.allow_underwater = 0.0f;
            inst.flags = (fog_exempt ? 1.0f : 0.0f) + (is_tall ? 2.0f : 0.0f);
            inst.phase = 0.0f;
            push_instance(item_idx, inst);
        }
    };

    // Determine if any visible/own enemy thief is actively infiltrating each hill (triggers hill Raid clip!)
    std::array<bool, 4> hill_raided = {false, false, false, false};
    for (const auto& a : world.ants) {
        if (a.state == ants::sim::UnitState::Infiltrating && a.target_team_id < 4u) {
            if (!world.fog_of_war_enabled || a.player_id == hud_team_id || a.target_team_id == hud_team_id ||
                world.is_tile_revealed(a.tile_x, a.tile_y)) {
                hill_raided[a.target_team_id] = true;
            }
        }
    }

    // Active flower dropper anchor tiles so flower1 upgrades to animated dflower1
    std::unordered_set<uint64_t> dropper_tiles;
    for (const auto& fd : world.flower_droppers) {
        dropper_tiles.insert(pack_cell_key(fd.x, fd.y));
    }

    // 1. Layer-2 structures & runtime items strictly from SceneList (single source of truth for fog + quirks)
    std::unordered_set<uint64_t> emitted_anchors;
    for (const SceneStructure& s : scene.structures) {
        const float ac = static_cast<float>(s.anchor_col);
        const float ar = static_cast<float>(s.anchor_row);
        if (ac < min_tx - 7.0f || ac > max_tx + 7.0f || ar < min_tz - 7.0f || ar > max_tz + 7.0f) continue;

        switch (s.kind) {
            case SceneStructureKind::StaticObject:
            case SceneStructureKind::Food: {
                const uint64_t akey = pack_cell_key(s.anchor_col, s.anchor_row);
                if (!emitted_anchors.insert(akey).second) break;
                int32_t item_idx = resolve_item_index(s.anim_id, bundle, archive);
                if (item_idx < 0 && s.tile_id != 0x7FFEu) {
                    item_idx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(s.tile_id));
                }
                if (item_idx >= 0) {
                    const float phase = std::fmod(static_cast<float>(s.anchor_col * 7 + s.anchor_row * 13) * 0.29f, 1.3f);
                    emit_item(item_idx, ac, ar, 0.0f, 0.0f, 1.0f, "idle", time_sec + phase, false);
                }
                break;
            }
            case SceneStructureKind::Anthill: {
                const uint64_t akey = pack_cell_key(s.anchor_col, s.anchor_row);
                if (!emitted_anchors.insert(akey).second) break;
                const size_t t = static_cast<size_t>(s.team_or_kind & 3u);
                const int32_t item_idx = bundle.find_item_index_by_chd_id(kHillChdId[t]);
                if (item_idx >= 0) {
                    emit_item(item_idx, ac, ar, 0.0f, 0.0f, 1.0f,
                              hill_raided[t] ? "raid" : "idle",
                              time_sec + static_cast<float>(t) * 0.4f, false);
                }
                break;
            }
            case SceneStructureKind::Bridge: {
                const int32_t item_idx = bundle.find_item_index_by_chd_id(static_cast<int32_t>(s.tile_id));
                if (item_idx >= 0) {
                    emit_item(item_idx, ac, ar, 0.0f, 0.012f, 1.0f, nullptr, 0.0f, false);
                }
                break;
            }
            case SceneStructureKind::FireWall: {
                const int32_t item_idx = bundle.find_item_index_by_chd_id(kFirewallChdId);
                if (item_idx >= 0) {
                    const float phase = std::fmod(static_cast<float>(s.anchor_col * 5 + s.anchor_row * 11) * 0.31f, 2.0f);
                    emit_item(item_idx, ac, ar, 0.0f, 0.0f, 1.0f, "idle", time_sec + phase, true);
                }
                break;
            }
            case SceneStructureKind::Bomb: {
                const size_t bteam = static_cast<size_t>(s.team_or_kind & 3u);
                const int32_t item_idx = bundle.find_item_index_by_chd_id(kBombChdId[bteam]);
                if (item_idx >= 0) {
                    const float phase = std::fmod(static_cast<float>(s.anchor_col * 3 + s.anchor_row * 7) * 0.43f, 1.5f);
                    emit_item(item_idx, ac, ar, 0.0f, 0.0f, 1.0f, "idle", time_sec + phase, true);
                }
                break;
            }
            case SceneStructureKind::Lunchbox: {
                if (lunchbox_item_idx_ >= 0) {
                    emit_item(lunchbox_item_idx_, ac, ar, 0.0f, 0.0f, 1.0f, nullptr, 0.0f, true);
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
                    emit_item(item_idx, ac, ar, spin_yaw, hover_y, 1.0f, "idle", time_sec + phase, true);
                }
                break;
            }
        }
    }

    // 2. Object-list plants (Block-1 clovers, flowers, droppers) from SceneList
    for (const ScenePlant& spr : scene.plants) {
        const float tx = static_cast<float>(spr.px) / 32.0f;
        const float tz = static_cast<float>(spr.py) / 32.0f;
        if (tx < min_tx - 5.0f || tx > max_tx + 5.0f || tz < min_tz - 5.0f || tz > max_tz + 5.0f) continue;

        int32_t item_idx = -1;
        const int32_t cell_c = static_cast<int32_t>(spr.col);
        const int32_t cell_r = static_cast<int32_t>(spr.row);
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

    // 3. Falling flower-dropper droplets (fog-gated by SceneList, strictly 0.78 s one-shot clamped)
    for (const SceneFlowerDropper& fd : scene.flower_droppers) {
        const size_t pt = fd.powerup_type < 5u ? static_cast<size_t>(fd.powerup_type) : 1u;
        const int32_t item_idx = bundle.find_item_index_by_name(kDropperItemNames[pt]);
        if (item_idx >= 0) {
            emit_item(item_idx, static_cast<float>(fd.drop_col), static_cast<float>(fd.drop_row),
                      0.0f, 0.0f, 1.0f, "idle", clamp_flower_dropper_time_sec(fd.elapsed_ms),
                      true, false /* loop_clip */, kFlowerDropperClampSec);
        }
    }

    // 4. Carried lunchboxes emitted by visible worker/thief ants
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
