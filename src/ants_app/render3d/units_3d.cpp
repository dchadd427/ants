#include "ants_app/render3d/units_3d.hpp"
#include "ants_app/health_changes.hpp"
#include "ants_app/health_marks.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ants::app::render3d {

namespace {

// Indexed by ants::sim::AntType: 0=Worker, 1=Bomber, 2=Fire, 3=Thief, 4=Combat, 5=Swimmer
constexpr const char* kAntClassNames[UnitsRenderer3D::kAntClassCount] = {
    "worker", "bomber", "fire", "thief", "combat", "swimmer"
};

// Exact 8-way compass yaw in radians (+Z = South = 0, +X = East = +pi/2, -Z = North = pi, -X = West = -pi/2)
constexpr float kFacingYawRad[8] = {
     3.14159265f,  // 0: North
     2.35619449f,  // 1: NorthEast
     1.57079633f,  // 2: East
     0.78539816f,  // 3: SouthEast
     0.00000000f,  // 4: South
    -0.78539816f,  // 5: SouthWest
    -1.57079633f,  // 6: West
    -2.35619449f   // 7: NorthWest
};

float srgb_to_linear(float c) noexcept {
    const float v = std::clamp(c, 0.0f, 1.0f);
    return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

void predict_ant_offset(const ants::sim::AntSnapshot& ant,
                        const ants::assets::AssetArchive* archive,
                        uint32_t sub_tick_ms,
                        int32_t& dx_out,
                        int32_t& dy_out) {
    dx_out = 0;
    dy_out = 0;
    if (archive == nullptr || ant.loco_clip == 0x7FFEu || ant.loco_clip >= archive->animation_count()) return;
    if (ant.state == ants::sim::UnitState::Burn) return;

    const ants::assets::AnimationSequence* seq = &archive->get_animation(ant.loco_clip);
    if (ant.loco_mirrored && seq->name.size() > 3u) {
        const char digit = seq->name[seq->name.size() - 3u];
        const int mirrored_dir = (digit == '2') ? 5 : (digit == '9') ? 6 : (digit == '8') ? 7 : -1;
        if (mirrored_dir >= 0) {
            const auto* mir = archive->get_directional_animation(
                seq->name.substr(0, seq->name.size() - 3u),
                static_cast<ants::assets::Direction>(mirrored_dir));
            if (mir != nullptr) seq = mir;
        }
    }
    if (seq->subitems.empty()) return;

    size_t frame = std::min<size_t>(ant.loco_frame, seq->subitems.size() - 1u);
    const bool loops = (ant.state == ants::sim::UnitState::Idle || ant.state == ants::sim::UnitState::GuardIdle);
    int32_t left = static_cast<int32_t>(ant.loco_left_ms);
    int32_t t = static_cast<int32_t>(sub_tick_ms);
    for (int guard = 0; guard < 64 && t >= left; ++guard) {
        if (frame + 1u < seq->subitems.size()) {
            t -= left;
            dx_out += seq->subitems[frame].val1;
            dy_out += seq->subitems[frame].val2;
            ++frame;
        } else if (loops) {
            t -= left;
            frame = 0u;
        } else {
            break;
        }
        left = std::max<int32_t>(1, static_cast<int32_t>(seq->subitems[frame].val3));
    }
}

const char* select_clip_name(const ants::sim::AntSnapshot& ant, float time_sec, bool& loops_out) noexcept {
    using S = ants::sim::UnitState;
    loops_out = true;
    switch (ant.state) {
        case S::Idle:
        case S::GuardIdle: {
            // Subtle periodic natural blink while idle
            const float blink_cycle = std::fmod(time_sec + static_cast<float>(ant.id) * 1.37f, 4.3f);
            if (blink_cycle < 0.16f) return "blink";
            if (ant.type == ants::sim::AntType::Thief && std::fmod(time_sec + static_cast<float>(ant.id) * 0.73f, 7.0f) > 5.0f) {
                return "idlelookout";
            }
            return "idle";
        }
        case S::Walking:           return "walk";
        case S::Attacking:         loops_out = false; return "attack";
        case S::Flinch:            loops_out = false; return "hit";
        case S::Knockback:         loops_out = false; return (ant.action == ants::sim::AntUnit::kActionBlast) ? "blownup" : "blownback";
        case S::Stunned:           return "stunned";
        case S::EnteringBase:      loops_out = false; return (ant.action == ants::sim::AntUnit::kActionHatch) ? "hatch" : "enter";
        case S::Drowning:          loops_out = false; return "drown";
        case S::Dead:              loops_out = false; return "blownup";
        case S::Swimming:          return "swim";
        case S::DivingInWater:     loops_out = false; return "dive";
        case S::ExitingWater:      loops_out = false; return "surface";
        case S::BuildingBridge:    return "shovelwater";
        case S::DemolishingBridge: return "shovel";
        case S::PlantingBomb:      loops_out = false; return "plantbomb";
        case S::DefusingBomb:      loops_out = false; return "defusebomb";
        case S::PlacingFire:       loops_out = false; return "startfire";
        case S::ExtinguishingFire: loops_out = false; return "extinguish";
        case S::Infiltrating:      return "steal";
        case S::CantGo:            loops_out = false; return "cantgo";
        case S::HarvestingFood:    loops_out = false; return "harvest";
        case S::Burn:              loops_out = false; return "blownup";
        case S::PoweringUp:        return "idle";
        default:                   return "idle";
    }
}

}  // namespace

UnitsRenderer3D::~UnitsRenderer3D() {
    shutdown();
}

bool UnitsRenderer3D::init(const ModelPack& ants_pack,
                           TextureLibrary3D& tex_lib,
                           gl::GLuint shared_instance_vbo,
                           std::string* error_out) {
    shutdown();
    if (!ants_pack.valid()) {
        if (error_out != nullptr) *error_out = "ants_3d.pack is not loaded";
        return false;
    }

    // 8-vec3 TeamColorBlock UBO (Green=0, Red=1, Blue=2, Black=3; 0..3=chitin_team, 4..7=chitin_dark)
    static constexpr float kTeamSrgb[8][3] = {
        {0.25f, 0.51f, 0.40f},  // 0: Green chitin_team
        {0.52f, 0.16f, 0.20f},  // 1: Red chitin_team
        {0.28f, 0.36f, 0.60f},  // 2: Blue chitin_team
        {0.39f, 0.40f, 0.45f},  // 3: Black chitin_team
        {0.13f, 0.28f, 0.25f},  // 4: Green chitin_dark
        {0.24f, 0.07f, 0.10f},  // 5: Red chitin_dark
        {0.12f, 0.17f, 0.33f},  // 6: Blue chitin_dark
        {0.17f, 0.18f, 0.22f}   // 7: Black chitin_dark
    };
    float team_linear[8][4] = {};
    for (int i = 0; i < 8; ++i) {
        team_linear[i][0] = srgb_to_linear(kTeamSrgb[i][0]);
        team_linear[i][1] = srgb_to_linear(kTeamSrgb[i][1]);
        team_linear[i][2] = srgb_to_linear(kTeamSrgb[i][2]);
        team_linear[i][3] = 1.0f;
    }
    if (!team_ubo_.create(sizeof(team_linear), team_linear, gl::kStaticDraw)) {
        if (error_out != nullptr) *error_out = "failed to create TeamColorBlock UBO";
        shutdown();
        return false;
    }

    static constexpr const char* kLodSuffix[kLodCount] = {"lod0", "lod1"};
    vram_bytes_ = sizeof(team_linear);
    for (size_t cls = 0; cls < kAntClassCount; ++cls) {
        for (size_t lod = 0; lod < kLodCount; ++lod) {
            const std::string entry_name =
                std::string("ant_") + kAntClassNames[cls] + "_" + kLodSuffix[lod] + ".glb";
            const uint8_t* ptr = nullptr;
            size_t sz = 0u;
            if (!ants_pack.read_entry(entry_name, ptr, sz)) {
                if (error_out != nullptr) *error_out = "ants_3d.pack missing " + entry_name;
                shutdown();
                return false;
            }
            BakedGltfCpu cpu{};
            if (!bake_glb_cpu(ptr, sz, true /* strip_root_xz */, cpu, error_out, 30.0f)) {
                shutdown();
                return false;
            }
            if (!models_[cls][lod].upload(cpu, tex_lib, shared_instance_vbo)) {
                if (error_out != nullptr) *error_out = "failed to upload ant GLB " + entry_name;
                shutdown();
                return false;
            }
            vram_bytes_ += models_[cls][lod].approx_vram_bytes();
        }
    }
    return true;
}

void UnitsRenderer3D::shutdown() noexcept {
    for (size_t cls = 0; cls < kAntClassCount; ++cls) {
        for (size_t lod = 0; lod < kLodCount; ++lod) {
            models_[cls][lod].destroy();
        }
        buckets_[cls].clear();
    }
    team_ubo_.destroy();
    flat_instances_.clear();
    draw_groups_.clear();
    flights_.clear();
    vram_bytes_ = 0u;
}

void UnitsRenderer3D::collect(const ants::sim::WorldState& world,
                              const ants::assets::AssetArchive* archive,
                              uint8_t hud_team_id,
                              float zoom,
                              float min_tx, float max_tx,
                              float min_tz, float max_tz,
                              float time_sec,
                              uint32_t sub_tick_ms,
                              std::vector<WaterRipple>& ripples_out,
                              std::vector<InstanceData3D>& carried_lunchboxes_out) {
    ++collect_epoch_;
    active_lod_ = (zoom >= kLodSwitchZoom) ? 0u : 1u;
    for (auto& b : buckets_) b.clear();
    flat_instances_.clear();
    draw_groups_.clear();

    constexpr float kCullMargin = 3.5f;
    for (const auto& ant : world.ants) {
        // Strict fog-of-war gating matching 2D Renderer::collect_ant_units
        if (!health::ant_drawn(world, hud_team_id, ant)) continue;
        if (ant.frozen) continue;

        int32_t pdx = 0;
        int32_t pdy = 0;
        predict_ant_offset(ant, archive, sub_tick_ms, pdx, pdy);
        float tx = static_cast<float>(ant.px + pdx) / 32.0f;
        float tz = static_cast<float>(ant.py + pdy) / 32.0f;

        // Presentation-only XZ ease for BlownBack / Hit flights (root XZ stripped from pose texture)
        FlightTrack& ft = flights_[ant.id];
        const bool is_flight_state = (ant.state == ants::sim::UnitState::Knockback ||
                                      ant.state == ants::sim::UnitState::Flinch);
        if (ft.last_seen == 0u) {
            ft.prev_tx = tx;
            ft.prev_tz = tz;
        }
        if (is_flight_state) {
            const float jump = std::hypot(tx - ft.prev_tx, tz - ft.prev_tz);
            if (!ft.active && jump > 0.55f) {
                ft.active = true;
                ft.start_tx = ft.prev_tx;
                ft.start_tz = ft.prev_tz;
                ft.target_tx = tx;
                ft.target_tz = tz;
                ft.start_time = time_sec;
                ft.duration = (ant.state == ants::sim::UnitState::Knockback) ? 0.45f : 0.22f;
            } else if (ft.active) {
                ft.target_tx = tx;
                ft.target_tz = tz;
            }
            if (ft.active) {
                const float elapsed = time_sec - ft.start_time;
                if (elapsed >= ft.duration || elapsed < 0.0f) {
                    ft.active = false;
                } else {
                    const float u = std::clamp(elapsed / ft.duration, 0.0f, 1.0f);
                    const float ease = 1.0f - (1.0f - u) * (1.0f - u);
                    tx = ft.start_tx + (ft.target_tx - ft.start_tx) * ease;
                    tz = ft.start_tz + (ft.target_tz - ft.start_tz) * ease;
                }
            }
        } else {
            ft.active = false;
        }
        ft.prev_tx = static_cast<float>(ant.px + pdx) / 32.0f;
        ft.prev_tz = static_cast<float>(ant.py + pdy) / 32.0f;
        ft.last_seen = collect_epoch_;

        if (tx < min_tx - kCullMargin || tx > max_tx + kCullMargin ||
            tz < min_tz - kCullMargin || tz > max_tz + kCullMargin) {
            continue;
        }

        const size_t cls_idx = static_cast<size_t>(ant.type) < kAntClassCount
            ? static_cast<size_t>(ant.type) : 0u;
        const GlModelAsset& model = models_[cls_idx][active_lod_];
        if (!model.valid()) continue;

        bool loops = true;
        const char* clip_key = select_clip_name(ant, time_sec, loops);
        const BakedClip* clip = model.find_clip(clip_key);
        if (clip == nullptr) clip = model.find_clip("idle");

        float pose_row = 0.0f;
        float clip_max_row = 0.0f;
        if (clip != nullptr && clip->frame_count > 1u && clip->duration > 1e-4f) {
            float local_t = 0.0f;
            if (loops) {
                const float phase = std::fmod(static_cast<float>(ant.id) * 0.61803399f, 1.0f);
                const float speed = (ant.state == ants::sim::UnitState::Walking) ? 1.45f : 1.0f;
                local_t = std::fmod(std::max(0.0f, time_sec * speed + phase * clip->duration), clip->duration);
            } else {
                // Synchronize non-looping action clips to simulation frame progress + sub-tick delta
                float approx_sec = static_cast<float>(ant.loco_frame) * 0.055f + static_cast<float>(sub_tick_ms) * 0.001f;
                if (ft.active) approx_sec = std::max(0.0f, time_sec - ft.start_time);
                local_t = std::clamp(approx_sec, 0.0f, clip->duration);
            }
            const float u = std::clamp(local_t / clip->duration, 0.0f, 1.0f);
            pose_row = static_cast<float>(clip->start_row) + u * static_cast<float>(clip->frame_count - 1u);
            clip_max_row = static_cast<float>(clip->start_row + clip->frame_count - 1u);
        }

        const float yaw = kFacingYawRad[ant.facing & 7u];
        const bool submerged = (ant.is_swimming || ant.state == ants::sim::UnitState::Swimming);
        const float y_base = -model.bbox_min()[1] * kAntScale + (submerged ? kSwimmerSubmergeY : 0.0f);

        InstanceData3D inst{};
        inst.x = tx;
        inst.y = y_base;
        inst.z = tz;
        inst.yaw = yaw;
        inst.pose_row = pose_row;
        inst.clip_max_row = clip_max_row;
        inst.scale = kAntScale;
        inst.extra = 0.0f;
        inst.team_id = static_cast<float>(ant.player_id & 3u);
        inst.allow_underwater = submerged ? 1.0f : 0.0f;
        inst.flags = 1.0f;  // fog_exempt: ant already strictly gated by health::ant_drawn
        inst.phase = std::fmod(static_cast<float>(ant.id) * 0.37f, 1.0f);
        buckets_[cls_idx].push_back(inst);

        if (submerged && ripples_out.size() < 8u) {
            ripples_out.push_back(WaterRipple{tx, tz, inst.phase, 0.78f});
        }

        if (ant.is_holding && !submerged) {
            const float bob = (ant.state == ants::sim::UnitState::Walking)
                ? 0.03f * std::abs(std::sin(time_sec * 12.0f + static_cast<float>(ant.id)))
                : 0.0f;
            InstanceData3D box{};
            box.x = tx + std::sin(yaw) * 0.28f;
            box.y = 0.44f + bob;
            box.z = tz + std::cos(yaw) * 0.28f;
            box.yaw = yaw;
            box.pose_row = 0.0f;
            box.clip_max_row = 0.0f;
            box.scale = 0.56f;
            box.extra = 0.0f;
            box.team_id = 0.0f;
            box.allow_underwater = 0.0f;
            box.flags = 1.0f;  // fog_exempt with carrier ant
            box.phase = 0.0f;
            carried_lunchboxes_out.push_back(box);
        }
    }

    // Prune stale flight tracks occasionally
    if (flights_.size() > 256u && (collect_epoch_ & 63u) == 0u) {
        for (auto it = flights_.begin(); it != flights_.end(); ) {
            it = (collect_epoch_ - it->second.last_seen > 60u) ? flights_.erase(it) : std::next(it);
        }
    }

    for (size_t cls = 0; cls < kAntClassCount; ++cls) {
        if (buckets_[cls].empty()) continue;
        const uint32_t base = static_cast<uint32_t>(flat_instances_.size());
        const uint32_t count = static_cast<uint32_t>(buckets_[cls].size());
        flat_instances_.insert(flat_instances_.end(), buckets_[cls].begin(), buckets_[cls].end());
        draw_groups_.push_back(DrawGroup{&models_[cls][active_lod_], base, count});
    }
}

}  // namespace ants::app::render3d
