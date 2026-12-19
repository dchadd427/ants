#include "ants_app/render3d/units_3d.hpp"
#include "ants_app/render3d/ant_blink.hpp"
#include "ants_app/render3d/death_skull_3d.hpp"
#include "ants_app/render3d/emote_pose_3d.hpp"
#include "anthill_ambient.hpp"
#include "ants_sim/effect_specs.hpp"
#include "ants_sim/movement_tables.hpp"
#include "cgltf.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ants::app::render3d {

namespace {

// Indexed by ants::sim::AntType: 0=Worker, 1=Bomber, 2=Fire, 3=Thief, 4=Combat, 5=Swimmer
constexpr const char* kAntClassNames[UnitsRenderer3D::kAntClassCount] = {
    "worker", "bomber", "fire", "thief", "combat", "swimmer"
};

// Per-class visual scale multipliers matched to original 1998 2D sprite proportions (Combat compact hunched height)
constexpr float kAntClassScaleMul[UnitsRenderer3D::kAntClassCount] = {
    1.015f,  // 0: Worker
    0.985f,  // 1: Bomber
    0.960f,  // 2: Fire
    0.985f,  // 3: Thief
    0.945f,  // 4: Combat
    0.960f   // 5: Swimmer
};

// Exact no-slip world tiles traveled per full 2-step walk cycle: (2 * stride_z * ant_scale) / duty.
// Matches shared_clips_loco.py _WALK_GAIT_CFG so stance soles stay 100% locked on normal ground, diagonals & mud.
constexpr float kStrideTilesPerCycle[UnitsRenderer3D::kAntClassCount] = {
    0.916f,  // 0: Worker
    0.798f,  // 1: Bomber
    0.889f,  // 2: Fire
    0.880f,  // 3: Thief
    0.850f,  // 4: Combat
    0.796f   // 5: Swimmer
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

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
float smooth01(float v) noexcept { const float c = clamp01(v); return c * c * (3.0f - 2.0f * c); }
float quintic01(float v) noexcept {
    const float c = clamp01(v);
    return c * c * c * (c * (c * 6.0f - 15.0f) + 10.0f);
}

// Gentle continuous buoyant surface float (in scaled ant-height fractions) so an idle
// Swimmer softly rides the water instead of freezing rigidly at hover or peek depth.
float eval_swimmer_buoyant_bob(uint32_t ant_id, float time_sec, float idle_peek) noexcept {
    const float t = std::max(0.0f, time_sec);
    const float p1 = std::fmod(static_cast<float>(ant_id) * 2.3999632f, 6.2831853f);
    const float p2 = std::fmod(static_cast<float>(ant_id) * 1.6180340f + 1.1f, 6.2831853f);
    const float wave = 0.014f * std::sin(t * 1.25f + p1) + 0.007f * std::cos(t * 1.97f + p2);
    return wave * (0.45f + 0.55f * idle_peek);
}
float lerpf(float a, float b, float u) noexcept { return a + (b - a) * u; }

struct LunchboxRigInfo {
    std::vector<std::array<float, 3>> socket_rows;
    std::vector<uint8_t> embedded_vis_rows;
};

// Extracts per-pose-row model-space position of `"lunchbox_socket"` (legacy packs) AND per-pose-row visibility
// of an embedded animated `"Lunchbox"` mesh node (hyperreal packs) from the baked RGBA32F pose texture (#378).
LunchboxRigInfo extract_lunchbox_rig_info(const uint8_t* glb_bytes,
                                          size_t glb_size,
                                          const BakedGltfCpu& cpu) {
    LunchboxRigInfo info{};
    if (glb_bytes == nullptr || glb_size < 20u || cpu.node_count == 0u || cpu.pose_rows == 0u) {
        return info;
    }
    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, glb_bytes, glb_size, &data) != cgltf_result_success || data == nullptr) {
        return info;
    }
    auto eq_ci_str = [](const char* a, const char* b) noexcept -> bool {
        if (a == nullptr || b == nullptr) return false;
        while (*a != '\0' && *b != '\0') {
            unsigned char ca = static_cast<unsigned char>(*a++);
            unsigned char cb = static_cast<unsigned char>(*b++);
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + ('a' - 'A'));
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + ('a' - 'A'));
            if (ca != cb) return false;
        }
        return *a == '\0' && *b == '\0';
    };
    int32_t sock_idx = -1;
    int32_t embedded_idx = -1;
    const size_t limit = std::min<size_t>(data->nodes_count, cpu.node_count);
    for (size_t i = 0; i < limit; ++i) {
        const char* nm = data->nodes[i].name;
        if (nm == nullptr) continue;
        if (sock_idx < 0 && std::strcmp(nm, "lunchbox_socket") == 0) {
            sock_idx = static_cast<int32_t>(i);
        }
        if (embedded_idx < 0 && data->nodes[i].mesh != nullptr && eq_ci_str(nm, "lunchbox")) {
            embedded_idx = static_cast<int32_t>(i);
        }
    }
    cgltf_free(data);
    const size_t row_floats = static_cast<size_t>(cpu.node_count) * 12u;
    if (cpu.pose_rgba32f.size() < static_cast<size_t>(cpu.pose_rows) * row_floats) {
        return info;
    }
    if (sock_idx >= 0) {
        const size_t node_off = static_cast<size_t>(sock_idx) * 12u;
        info.socket_rows.resize(cpu.pose_rows);
        for (uint32_t r = 0; r < cpu.pose_rows; ++r) {
            const float* n = cpu.pose_rgba32f.data() + static_cast<size_t>(r) * row_floats + node_off;
            info.socket_rows[r] = {n[3], n[7], n[11]};
        }
    }
    if (embedded_idx >= 0) {
        const size_t node_off = static_cast<size_t>(embedded_idx) * 12u;
        info.embedded_vis_rows.assign(cpu.pose_rows, 0u);
        for (uint32_t r = 0; r < cpu.pose_rows; ++r) {
            const float* n = cpu.pose_rgba32f.data() + static_cast<size_t>(r) * row_floats + node_off;
            // First column of 3x4 affine matrix carries X basis length == effective node scale.
            const float sx = std::sqrt(n[0] * n[0] + n[4] * n[4] + n[8] * n[8]);
            info.embedded_vis_rows[r] = (sx > 0.05f) ? 1u : 0u;
        }
    }
    return info;
}

constexpr bool is_swimmer_swim_clip(uint16_t loco_clip) noexcept {
    return loco_clip >= 996u && loco_clip <= 1000u;
}
constexpr bool is_swimmer_idle_water_clip(uint16_t loco_clip) noexcept {
    return loco_clip >= 1002u && loco_clip <= 1006u;
}

const char* select_clip_name(const SceneAnt& ant,
                             bool walk_grace_active,
                             bool& loops_out,
                             const char*& fallback_out) noexcept {
    using S = ants::sim::UnitState;
    fallback_out = "idle";
    if (ant.is_powering_up()) {
        loops_out = true;
        return "idle";
    }
    const bool is_drowning = ant.is_drowning || ant.state == S::Drowning;
    if (!is_drowning && (ant.state == S::Dead || (ant.loco_clip >= 102u && ant.loco_clip <= 105u))) {
        static constexpr const char* kDeathClips[4] = {"death1", "death2", "death3", "death4"};
        loops_out = false;
        fallback_out = "blownup";
        const uint32_t variant = (ant.loco_clip >= 102u && ant.loco_clip <= 105u)
            ? static_cast<uint32_t>(ant.loco_clip - 102u)
            : (ant.id & 3u);
        return kDeathClips[variant & 3u];
    }
    if (ant.state == S::Burn || ant.burn_elapsed_ms >= 0) {
        loops_out = false;
        return "blownup";
    }
    loops_out = true;
    switch (ant.state) {
        case S::Idle:
        case S::GuardIdle: {
            if (ant.is_swimming || is_swimmer_idle_water_clip(ant.loco_clip)) {
                fallback_out = "swim";
                return "idlewater";
            }
            if (walk_grace_active) {
                if (ant.is_holding) {
                    fallback_out = "walk";
                    return "carrywalk";
                }
                return "walk";
            }
            if (ant.is_holding) {
                return "carryidle";
            }
            // Stay continuously on "idle" (every class's Idle clip loops with 0.00000 seam,
            // Thief's Idle already drives left/right eye glances, and blinks overlay purely on
            // the eyelid hinge via analytical_blink -> inst.phase without popping body poses).
            return "idle";
        }
        case S::Walking:
            if (ant.is_swimming || is_swimmer_swim_clip(ant.loco_clip)) {
                return "swim";
            }
            if (ant.is_holding) {
                fallback_out = "walk";
                return "carrywalk";
            }
            return "walk";
        case S::Attacking:         loops_out = false; return "attack";
        case S::Flinch:            loops_out = false; return "hit";
        case S::Knockback:         loops_out = false; return "blownback";
        case S::Stunned:           return "stunned";
        case S::EnteringBase:      loops_out = false; return (ant.action == ants::sim::AntUnit::kActionHatch) ? "hatch" : "enter";
        case S::Drowning:          loops_out = false; return "drown";
        case S::Dead: {
            static constexpr const char* kDeathClips[4] = {"death1", "death2", "death3", "death4"};
            loops_out = false;
            fallback_out = "blownup";
            const uint32_t variant = (ant.loco_clip >= 102u && ant.loco_clip <= 105u)
                ? static_cast<uint32_t>(ant.loco_clip - 102u)
                : (ant.id & 3u);
            return kDeathClips[variant];
        }
        case S::Swimming:
            if (is_swimmer_swim_clip(ant.loco_clip)) {
                return "swim";
            }
            fallback_out = "swim";
            return "idlewater";
        case S::DivingInWater:     loops_out = false; return "dive";
        case S::ExitingWater:      loops_out = false; return "surface";
        case S::BuildingBridge: {
            const bool in_water = ant.is_swimming ||
                                  ant.loco_clip == 1037u || ant.loco_clip == 1040u || ant.loco_clip == 1041u;
            fallback_out = in_water ? "shovel" : "shovelwater";
            return in_water ? "shovelwater" : "shovel";
        }
        case S::DemolishingBridge: {
            const bool in_water = ant.is_swimming ||
                                  ant.loco_clip == 1035u || ant.loco_clip == 1036u || ant.loco_clip == 1039u;
            fallback_out = in_water ? "shovelwater" : "shovel";
            return in_water ? "bridgedemolishwater" : "bridgedemolishland";
        }
        case S::PlantingBomb:      loops_out = false; return "plantbomb";
        case S::DefusingBomb:      loops_out = false; return "defusebomb";
        case S::PlacingFire:       loops_out = false; return "startfire";
        case S::ExtinguishingFire: loops_out = false; return "extinguish";
        case S::Infiltrating:      loops_out = false; return "steal";
        case S::CantGo:            loops_out = false; return "cantgo";
        case S::HarvestingFood:    loops_out = false; return "harvest";
        case S::Burn:              loops_out = false; return "blownup";
        case S::PoweringUp:        loops_out = true;  return "idle";
        default:                   return "idle";
    }
}

/// Builds a lightweight 100% procedural 3D realistic crawling backyard ant-bug mesh (horizontal
/// 3-segment insect body: gaster + thorax + head, 2 antennae, and 6 splayed crawling legs split
/// across 2 alternating tripod-gait rigid nodes) for ambient anthill mound swarms.
BakedGltfCpu build_ambient_bug_cpu() {
    BakedGltfCpu cpu{};
    cpu.material_count = 1u;
    // Glossy dark natural insect chitin; team_slot=2 tints subtly with the colony's dark chitin UBO
    cpu.material_ubo.base_color[0][0] = 0.08f;
    cpu.material_ubo.base_color[0][1] = 0.07f;
    cpu.material_ubo.base_color[0][2] = 0.06f;
    cpu.material_ubo.base_color[0][3] = 1.0f;
    cpu.material_ubo.pbr[0][0] = 0.06f;  // metallic
    cpu.material_ubo.pbr[0][1] = 0.34f;  // smooth glossy insect shell
    cpu.material_ubo.pbr[0][2] = 0.0f;   // normalScale
    cpu.material_ubo.pbr[0][3] = 2.0f;   // matKind = chitin

    auto add_ellipsoid = [&](float cx, float cy, float cz, float rx, float ry, float rz,
                             uint8_t node_idx, int seg_u, int seg_v) {
        constexpr float kPi = 3.14159265358979323846f;
        const uint32_t base = static_cast<uint32_t>(cpu.vertices.size());
        for (int iv = 0; iv <= seg_v; ++iv) {
            const float phi = -0.5f * kPi + kPi * (static_cast<float>(iv) / static_cast<float>(seg_v));
            const float cphi = std::cos(phi);
            const float sphi = std::sin(phi);
            for (int iu = 0; iu <= seg_u; ++iu) {
                const float th = 2.0f * kPi * (static_cast<float>(iu) / static_cast<float>(seg_u));
                const float cth = std::cos(th);
                const float sth = std::sin(th);
                const float nx = cphi * cth / std::max(rx, 1e-4f);
                const float ny = sphi / std::max(ry, 1e-4f);
                const float nz = cphi * sth / std::max(rz, 1e-4f);
                const float nlen = std::sqrt(nx * nx + ny * ny + nz * nz);
                RigidVertex v{};
                v.px = cx + rx * cphi * cth;
                v.py = cy + ry * sphi;
                v.pz = cz + rz * cphi * sth;
                v.nx = (nlen > 1e-5f) ? (nx / nlen) : 0.0f;
                v.ny = (nlen > 1e-5f) ? (ny / nlen) : 1.0f;
                v.nz = (nlen > 1e-5f) ? (nz / nlen) : 0.0f;
                v.node_idx = node_idx;
                v.team_slot = 2u;  // dark chitin tint matching colony color
                v.mat_idx = 0u;
                cpu.vertices.push_back(v);
            }
        }
        const uint32_t stride = static_cast<uint32_t>(seg_u + 1);
        for (int iv = 0; iv < seg_v; ++iv) {
            for (int iu = 0; iu < seg_u; ++iu) {
                const uint32_t a = base + static_cast<uint32_t>(iv) * stride + static_cast<uint32_t>(iu);
                const uint32_t b = a + 1u;
                const uint32_t c = a + stride;
                const uint32_t d = c + 1u;
                cpu.indices.push_back(a); cpu.indices.push_back(c); cpu.indices.push_back(b);
                cpu.indices.push_back(b); cpu.indices.push_back(c); cpu.indices.push_back(d);
            }
        }
    };

    auto add_strut = [&](float ax, float ay, float az, float bx, float by, float bz,
                         float rad, uint8_t node_idx) {
        const float dx = bx - ax, dy = by - ay, dz = bz - az;
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len < 1e-4f) return;
        const float fx = dx / len, fy = dy / len, fz = dz / len;
        // Orthonormal frame around strut axis
        float ux = (std::fabs(fy) < 0.9f) ? 0.0f : 1.0f;
        float uy = (std::fabs(fy) < 0.9f) ? 1.0f : 0.0f;
        float uz = 0.0f;
        float rx = uy * fz - uz * fy, ry = uz * fx - ux * fz, rz = ux * fy - uy * fx;
        const float rlen = std::sqrt(rx * rx + ry * ry + rz * rz);
        rx /= std::max(rlen, 1e-5f); ry /= std::max(rlen, 1e-5f); rz /= std::max(rlen, 1e-5f);
        ux = fy * rz - fz * ry; uy = fz * rx - fx * rz; uz = fx * ry - fy * rx;

        constexpr int kSides = 4;
        constexpr float kTwoPi = 6.28318530718f;
        const uint32_t base = static_cast<uint32_t>(cpu.vertices.size());
        for (int end = 0; end < 2; ++end) {
            const float px = (end == 0) ? ax : bx;
            const float py = (end == 0) ? ay : by;
            const float pz = (end == 0) ? az : bz;
            const float r_end = (end == 0) ? rad : (rad * 0.72f);
            for (int s = 0; s < kSides; ++s) {
                const float ang = kTwoPi * (static_cast<float>(s) / static_cast<float>(kSides));
                const float cs = std::cos(ang), sn = std::sin(ang);
                const float nx = rx * cs + ux * sn;
                const float ny = ry * cs + uy * sn;
                const float nz = rz * cs + uz * sn;
                RigidVertex v{};
                v.px = px + nx * r_end;
                v.py = py + ny * r_end;
                v.pz = pz + nz * r_end;
                v.nx = nx; v.ny = ny; v.nz = nz;
                v.node_idx = node_idx;
                v.team_slot = 2u;
                v.mat_idx = 0u;
                cpu.vertices.push_back(v);
            }
        }
        for (int s = 0; s < kSides; ++s) {
            const uint32_t n = static_cast<uint32_t>((s + 1) % kSides);
            const uint32_t a0 = base + static_cast<uint32_t>(s);
            const uint32_t a1 = base + n;
            const uint32_t b0 = base + static_cast<uint32_t>(kSides) + static_cast<uint32_t>(s);
            const uint32_t b1 = base + static_cast<uint32_t>(kSides) + n;
            cpu.indices.push_back(a0); cpu.indices.push_back(b0); cpu.indices.push_back(a1);
            cpu.indices.push_back(a1); cpu.indices.push_back(b0); cpu.indices.push_back(b1);
        }
    };

    // Node 0: Horizontal 3-segment real backyard ant body (facing +Z, flat on all 6 legs)
    add_ellipsoid(0.0f, 0.115f, -0.34f, 0.145f, 0.105f, 0.225f, 0u, 8, 5);  // Gaster (abdomen)
    add_ellipsoid(0.0f, 0.095f,  0.00f, 0.088f, 0.072f, 0.145f, 0u, 8, 4);  // Thorax (alitrunk)
    add_ellipsoid(0.0f, 0.105f,  0.27f, 0.110f, 0.082f, 0.118f, 0u, 8, 4);  // Head
    // Delicate splayed forward antennae
    add_strut(-0.045f, 0.125f, 0.34f, -0.155f, 0.140f, 0.52f, 0.018f, 0u);
    add_strut(+0.045f, 0.125f, 0.34f, +0.155f, 0.140f, 0.52f, 0.018f, 0u);

    // 6 splayed insect legs split into alternating tripod gait nodes:
    // Node 1 = Tripod A (Front-Left, Mid-Right, Rear-Left)
    // Node 2 = Tripod B (Front-Right, Mid-Left, Rear-Right)
    struct LegSpec { float sx; float z0; float kz; float fz; uint8_t node; };
    static constexpr LegSpec kLegs[6] = {
        {-1.0f, +0.08f, +0.20f, +0.34f, 1u},  // FL
        {+1.0f, +0.08f, +0.20f, +0.34f, 2u},  // FR
        {-1.0f,  0.00f,  0.00f, -0.02f, 2u},  // ML
        {+1.0f,  0.00f,  0.00f, -0.02f, 1u},  // MR
        {-1.0f, -0.08f, -0.24f, -0.40f, 1u},  // RL
        {+1.0f, -0.08f, -0.24f, -0.40f, 2u},  // RR
    };
    for (const LegSpec& lg : kLegs) {
        const float hx = lg.sx * 0.065f, hy = 0.085f, hz = lg.z0;
        const float kx = lg.sx * 0.215f, ky = 0.125f, kz = lg.kz;
        const float fx = lg.sx * 0.330f, fy = 0.004f, fz = lg.fz;
        add_strut(hx, hy, hz, kx, ky, kz, 0.022f, lg.node);
        add_strut(kx, ky, kz, fx, fy, fz, 0.018f, lg.node);
    }

    cpu.batches.push_back(BakedBatch{0u, static_cast<uint32_t>(cpu.indices.size()), false, false});
    cpu.bbox_min = {-0.34f, 0.0f, -0.57f};
    cpu.bbox_max = {+0.34f, 0.23f, +0.53f};
    cpu.size = {0.68f, 0.23f, 1.10f};

    // Bake 3 nodes x 9 pose rows (row 0 = rest, rows 1..8 = crisp alternating tripod scurry loop)
    cpu.node_count = 3u;
    cpu.pose_rows = 9u;
    cpu.pose_rgba32f.resize(static_cast<size_t>(cpu.pose_rows) * cpu.node_count * 12u, 0.0f);
    auto write_node_yaw_y = [&](uint32_t row, uint32_t node, float yaw_rad, float dy, float dz) {
        const float cs = std::cos(yaw_rad);
        const float sn = std::sin(yaw_rad);
        float* p = cpu.pose_rgba32f.data() + (static_cast<size_t>(row) * cpu.node_count + node) * 12u;
        p[0] = cs;   p[1] = 0.0f; p[2] = sn;   p[3] = 0.0f;
        p[4] = 0.0f; p[5] = 1.0f; p[6] = 0.0f; p[7] = dy;
        p[8] = -sn;  p[9] = 0.0f; p[10] = cs;  p[11] = dz;
    };
    write_node_yaw_y(0u, 0u, 0.0f, 0.0f, 0.0f);
    write_node_yaw_y(0u, 1u, 0.0f, 0.0f, 0.0f);
    write_node_yaw_y(0u, 2u, 0.0f, 0.0f, 0.0f);

    constexpr float kTwoPi = 6.28318530718f;
    for (uint32_t f = 0u; f < 8u; ++f) {
        const float ph = kTwoPi * (static_cast<float>(f) / 7.0f);
        const float s = std::sin(ph);
        const float c = std::cos(ph);
        // Subtle scurrying body wiggle + lively alternating tripod leg strides
        write_node_yaw_y(1u + f, 0u, 0.055f * s, 0.008f * std::fabs(s), 0.0f);
        write_node_yaw_y(1u + f, 1u, 0.24f * s, std::max(0.0f, c) * 0.024f, 0.045f * s);
        write_node_yaw_y(1u + f, 2u, -0.24f * s, std::max(0.0f, -c) * 0.024f, -0.045f * s);
    }
    cpu.clips.push_back(BakedClip{"Walk", "walk", 1u, 8u, 0.28f, 28.0f});
    return cpu;
}

}  // namespace

UnitsRenderer3D::~UnitsRenderer3D() {
    shutdown();
}

std::array<std::array<float, 4>, 8> UnitsRenderer3D::compute_team_ubo_data(const CustomTeamColors& overrides) noexcept {
    return team_colors::build_ubo_linear(overrides);
}

void UnitsRenderer3D::set_team_colors(const CustomTeamColors& overrides) {
    custom_team_colors_ = overrides;
    if (static_cast<bool>(team_ubo_)) {
        const auto team_linear = compute_team_ubo_data(custom_team_colors_);
        team_ubo_.upload(team_linear.data(), sizeof(team_linear), 0u);
    }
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

    // Naturalistic, rich 8-vec4 TeamColorBlock UBO (Green=0, Red=1, Blue=2, Black=3; 0..3=chitin_team, 4..7=chitin_dark)
    // with optional custom per-seat RGB overrides applied live via set_team_colors().
    const auto team_linear = compute_team_ubo_data(custom_team_colors_);
    if (!team_ubo_.create(sizeof(team_linear), team_linear.data(), gl::kDynamicDraw)) {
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
            LunchboxRigInfo lb_info = extract_lunchbox_rig_info(ptr, sz, cpu);
            lunchbox_sockets_[cls][lod] = std::move(lb_info.socket_rows);
            lunchbox_embedded_vis_[cls][lod] = std::move(lb_info.embedded_vis_rows);
            vram_bytes_ += models_[cls][lod].approx_vram_bytes();
        }
    }
    // Upload lightweight procedural tiny 6-legged crawling insect ant for ambient anthill swarms
    {
        const BakedGltfCpu bug_cpu = build_ambient_bug_cpu();
        if (ambient_bug_model_.upload(bug_cpu, tex_lib, shared_instance_vbo)) {
            vram_bytes_ += ambient_bug_model_.approx_vram_bytes();
        }
    }
    // Upload 100% original procedural body-matched 3D PBR Ant Skeletons (Standard + Combat)
    // for Stage 2 of land-death animations with smooth ground absorption.
    {
        const BakedGltfCpu std_skel_cpu = build_ant_skeleton_cpu(false);
        if (ant_skeleton_model_.upload(std_skel_cpu, tex_lib, shared_instance_vbo)) {
            vram_bytes_ += ant_skeleton_model_.approx_vram_bytes();
        }
        const BakedGltfCpu cbt_skel_cpu = build_ant_skeleton_cpu(true);
        if (combat_skeleton_model_.upload(cbt_skel_cpu, tex_lib, shared_instance_vbo)) {
            vram_bytes_ += combat_skeleton_model_.approx_vram_bytes();
        }
    }
    return true;
}

void UnitsRenderer3D::shutdown() noexcept {
    for (size_t cls = 0; cls < kAntClassCount; ++cls) {
        for (size_t lod = 0; lod < kLodCount; ++lod) {
            models_[cls][lod].destroy();
            lunchbox_sockets_[cls][lod].clear();
            lunchbox_embedded_vis_[cls][lod].clear();
        }
        buckets_[cls].clear();
    }
    ambient_bug_model_.destroy();
    ambient_bug_bucket_.clear();
    ant_skeleton_model_.destroy();
    ant_skeleton_bucket_.clear();
    combat_skeleton_model_.destroy();
    combat_skeleton_bucket_.clear();
    team_ubo_.destroy();
    flat_instances_.clear();
    draw_groups_.clear();
    shadow_pose_hash_ = 14695981039346656037ull;
    flights_.clear();
    walks_.clear();
    last_normal_type_.clear();
    linger_deaths_.clear();
    cliff_impacts_.clear();
    has_collect_time_ = false;
    last_collect_time_ = 0.0f;
    last_map_w_ = 0u;
    last_map_h_ = 0u;
    vram_bytes_ = 0u;
}

const GlModelAsset* UnitsRenderer3D::model(ants::sim::AntType type, uint32_t lod) const noexcept {
    const size_t cls = static_cast<size_t>(type);
    const size_t lod_idx = lod < kLodCount ? static_cast<size_t>(lod) : 0u;
    if (cls >= kAntClassCount) return nullptr;
    const GlModelAsset& asset = models_[cls][lod_idx];
    return asset.valid() ? &asset : nullptr;
}

float UnitsRenderer3D::class_scale_mul(ants::sim::AntType type) noexcept {
    const size_t cls = static_cast<size_t>(type);
    return cls < kAntClassCount ? kAntClassScaleMul[cls] : 1.0f;
}

float UnitsRenderer3D::swimmer_idle_water_clip_u(uint32_t ant_id, float time_sec) noexcept {
    constexpr float kTwoPi = 6.2831853f;
    const float t = std::max(0.0f, time_sec);
    const float phase1 = std::fmod(static_cast<float>(ant_id) * 0.61803399f, 1.0f);
    const float phase2 = std::fmod(static_cast<float>(ant_id) * 0.38196601f + 0.27f, 1.0f);
    const float p1 = phase1 * kTwoPi;
    const float p2 = phase2 * kTwoPi;
    // Strictly monotonic organic time warp (~0.48x avg speed, ~9.1 s average cycle):
    // two incommensurate slow frequencies vary each rise/submerge cadence naturally
    // while keeping d(warped_t)/dt in [0.33, 0.63] > 0 so skeletal poses never reverse.
    const float drift =
        0.42f * (std::sin(t * 0.20f + p1) - std::sin(p1)) +
        0.20f * (std::cos(t * 0.33f + p2) - std::cos(p2));
    const float warped_t = std::max(0.0f, t * 0.48f + drift + phase1 * kSwimmerIdleWaterDurationSec);
    const float local_t = std::fmod(warped_t, kSwimmerIdleWaterDurationSec);
    return clamp01(local_t / kSwimmerIdleWaterDurationSec);
}

float UnitsRenderer3D::eval_swimmer_idle_peek(float clip_u) noexcept {
    // C2-smooth quintic buoyant rise (~1.3 s real) -> gentle surface float pause (~1.3 s real)
    // -> smooth buoyant ease back underwater (~1.3 s real).
    const float t = clamp01(clip_u) * kSwimmerIdleWaterDurationSec;
    if (t <= 2.500f) return 0.0f;
    if (t < 3.120f) return quintic01((t - 2.500f) / 0.620f);
    if (t <= 3.745f) return 1.0f;
    return 1.0f - quintic01((t - 3.745f) / 0.620f);
}

namespace {

template <typename IsWaterFn>
UnitsRenderer3D::SwimmerShoreClearance eval_shoreline_clearance(float tx, float tz, IsWaterFn&& is_water) noexcept {
    UnitsRenderer3D::SwimmerShoreClearance out{};
    const int32_t tc = static_cast<int32_t>(std::floor(tx));
    const int32_t tr = static_cast<int32_t>(std::floor(tz));
    if (!is_water(tc, tr)) {
        out.parallax_z = UnitsRenderer3D::kSwimmerSubmergeParallaxZ;
        return out;
    }
    const float fx = tx - static_cast<float>(tc);
    const float fz = tz - static_cast<float>(tr);
    const bool land_w = !is_water(tc - 1, tr);
    const bool land_e = !is_water(tc + 1, tr);
    const bool land_n = !is_water(tc, tr - 1);
    const bool land_s = !is_water(tc, tr + 1);

    // Distance-to-edge falloff reaches 0 at the opposite tile boundary (zero pop across tile crossings)
    // and cancels symmetrically inside narrow 1-tile channels bordered on opposite sides.
    const float ww = land_w ? smooth01((1.0f - fx) / 0.55f) : 0.0f;
    const float we = land_e ? smooth01(fx / 0.55f) : 0.0f;
    const float wn = land_n ? smooth01((1.0f - fz) / 0.55f) : 0.0f;
    const float ws = land_s ? smooth01(fz / 0.55f) : 0.0f;
    float nx = 0.22f * ww - 0.22f * we;
    float nz = 0.24f * wn - 0.26f * ws;

    static constexpr int32_t kCorner[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (size_t i = 0; i < 4u; ++i) {
        const int32_t dx = kCorner[i][0];
        const int32_t dz = kCorner[i][1];
        const bool adj_x = (dx < 0) ? land_w : land_e;
        const bool adj_z = (dz < 0) ? land_n : land_s;
        if (!adj_x && !adj_z && !is_water(tc + dx, tr + dz)) {
            const float cx = static_cast<float>(tc + (dx > 0 ? 1 : 0));
            const float cz = static_cast<float>(tr + (dz > 0 ? 1 : 0));
            const float wc = smooth01((1.0f - std::hypot(tx - cx, tz - cz)) / 0.35f);
            nx -= static_cast<float>(dx) * (0.14f * wc);
            nz -= static_cast<float>(dz) * (0.14f * wc);
        }
    }
    out.nudge_x = nx;
    out.nudge_z = nz;
    out.parallax_z = UnitsRenderer3D::kSwimmerSubmergeParallaxZ * (1.0f - wn);
    return out;
}

}  // namespace

UnitsRenderer3D::SwimmerShoreClearance UnitsRenderer3D::compute_shoreline_clearance(
    const ants::sim::Grid* grid, float tx, float tz) noexcept {
    if (grid == nullptr || grid->width() == 0u || grid->height() == 0u) {
        return SwimmerShoreClearance{0.0f, 0.0f, kSwimmerSubmergeParallaxZ};
    }
    return eval_shoreline_clearance(tx, tz, [&](int32_t c, int32_t r) noexcept -> bool {
        if (c < 0 || r < 0 ||
            static_cast<uint32_t>(c) >= grid->width() ||
            static_cast<uint32_t>(r) >= grid->height()) {
            return false;
        }
        return grid->get_cell(static_cast<uint32_t>(c), static_cast<uint32_t>(r)).terrain_type ==
               ants::sim::TERRAIN_WATER;
    });
}

UnitsRenderer3D::SwimmerShoreClearance UnitsRenderer3D::compute_shoreline_clearance(
    const ants::sim::WorldState* world, float tx, float tz) noexcept {
    if (world == nullptr || world->width == 0u || world->height == 0u ||
        world->cells.size() < static_cast<size_t>(world->width) * static_cast<size_t>(world->height)) {
        return SwimmerShoreClearance{0.0f, 0.0f, kSwimmerSubmergeParallaxZ};
    }
    return eval_shoreline_clearance(tx, tz, [&](int32_t c, int32_t r) noexcept -> bool {
        if (c < 0 || r < 0 ||
            static_cast<uint32_t>(c) >= world->width ||
            static_cast<uint32_t>(r) >= world->height) {
            return false;
        }
        const size_t idx = static_cast<size_t>(r) * static_cast<size_t>(world->width) + static_cast<size_t>(c);
        return world->cells[idx].terrain_type == ants::sim::TERRAIN_WATER;
    });
}

void UnitsRenderer3D::collect(const SceneList& scene,
                              float zoom,
                              float min_tx, float max_tx,
                              float min_tz, float max_tz,
                              float time_sec,
                              std::vector<WaterRipple>& ripples_out,
                              std::vector<InstanceData3D>& carried_lunchboxes_out,
                              const ants::sim::Grid* grid,
                              int32_t quality,
                              bool is_mobile_web,
                              const TerrainRenderer3D* hyper_terrain,
                              bool tight_main_cull) {
    ++collect_epoch_;
    const uint32_t cur_map_w = (grid != nullptr) ? grid->width() : 0u;
    const uint32_t cur_map_h = (grid != nullptr) ? grid->height() : 0u;
    const bool map_changed =
        (last_map_w_ != 0u && cur_map_w != 0u && (cur_map_w != last_map_w_ || cur_map_h != last_map_h_));
    if (cur_map_w != 0u && cur_map_h != 0u) {
        last_map_w_ = cur_map_w;
        last_map_h_ = cur_map_h;
    }
    const bool clock_rewound = (has_collect_time_ && time_sec + 0.05f < last_collect_time_);
    if (map_changed || clock_rewound) {
        flights_.clear();
        linger_deaths_.clear();
        cliff_impacts_.clear();
        has_collect_time_ = false;
    }
    const float frame_dt = has_collect_time_
        ? std::clamp(time_sec - last_collect_time_, 0.0f, 0.15f)
        : 0.0f;
    const bool live_frame = (frame_dt > 1e-4f);
    last_collect_time_ = time_sec;
    has_collect_time_ = true;

    constexpr float kLingerLaydownSec = 1.05f;
    constexpr float kLingerLunchboxHideSec = 0.78f;
    constexpr float kLingerBodyFadeEndSec = 1.32f;
    constexpr float kLingerSkelStartSec = 1.10f;
    constexpr float kLingerSkelRiseEndSec = 1.32f;
    constexpr float kLingerSkelHoldEndSec = 2.30f;
    constexpr float kLingerSkelEndSec = 3.15f;
    constexpr float kSplatSec = 0.30f;
    constexpr float kCliffImpactDurSec = 0.72f;

    if (live_frame) {
        for (auto it = linger_deaths_.begin(); it != linger_deaths_.end(); ) {
            it->second.elapsed += frame_dt;
            if (it->second.elapsed >= kLingerSkelEndSec) {
                it = linger_deaths_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = cliff_impacts_.begin(); it != cliff_impacts_.end(); ) {
            it->elapsed += frame_dt;
            if (it->elapsed >= kCliffImpactDurSec) {
                it = cliff_impacts_.erase(it);
            } else {
                ++it;
            }
        }
    }

    auto emit_cliff_impact = [&](uint32_t ant_id, float ix, float iy, float iz, float idrop_h) {
        if (cliff_impacts_.size() >= 24u) {
            cliff_impacts_.erase(cliff_impacts_.begin());
        }
        cliff_impacts_.push_back(CliffImpactVfx{ant_id, ix, iy, iz, idrop_h, 0.0f});
    };

    auto emit_carried_lunchbox = [&](uint32_t ant_id,
                                     ants::sim::AntType ant_type,
                                     size_t cls_idx,
                                     uint32_t cls_lod,
                                     float render_wx,
                                     float y_base,
                                     float render_wz,
                                     float floor_y,
                                     float yaw,
                                     float ant_scale,
                                     float pose_row,
                                     float clip_max_row,
                                     float clip_u,
                                     bool is_carry_walk,
                                     bool apply_tilt,
                                     float tilt_pitch,
                                     float tilt_roll,
                                     float box_fade) {
        // Issue #378: never draw a second standalone `lunchbox.glb` when the ant's own embedded
        // animated `"Lunchbox"` mesh node is already visible at this pose row (all 6 hyperreal classes).
        const auto& emb = lunchbox_embedded_vis_[cls_idx][cls_lod];
        if (!emb.empty()) {
            const int max_r = static_cast<int>(emb.size()) - 1;
            const float pr = std::clamp(pose_row, 0.0f, static_cast<float>(max_r));
            const int rA = static_cast<int>(std::floor(pr));
            const int rCap = std::clamp(static_cast<int>(std::floor(clip_max_row + 0.5f)), rA, max_r);
            const int rB = std::min(rA + 1, rCap);
            if (emb[static_cast<size_t>(rA)] != 0u || emb[static_cast<size_t>(rB)] != 0u) {
                return;
            }
        }
        // Attach lunchbox top handle grip (`y = 0.698` in lunchbox.glb) directly inside the
        // animated `lunchbox_socket` node (under `forearm_left`) using exact GPU pose-row interpolation!
        constexpr float kLunchboxHandleGripY = 0.698f;
        // +114 deg cancels lunchbox.glb's -24 deg bake -> +90 deg so handle runs front-to-back & clasp faces outward.
        constexpr float kLunchboxSideYawOffset = 1.98967535f;
        const float box_scale = 0.455f * ant_scale * box_fade;

        const auto& sock_rows = lunchbox_sockets_[cls_idx][cls_lod];
        float mp_x = (ant_type == ants::sim::AntType::Combat) ? 0.46f : 0.26f;
        float mp_y = 0.41f;
        float mp_z = (ant_type == ants::sim::AntType::Combat) ? 0.40f : 0.16f;
        if (!sock_rows.empty()) {
            const int max_r = static_cast<int>(sock_rows.size()) - 1;
            const float pr = std::clamp(pose_row, 0.0f, static_cast<float>(max_r));
            const int rA = static_cast<int>(std::floor(pr));
            const int rCap = std::clamp(static_cast<int>(std::floor(clip_max_row + 0.5f)), rA, max_r);
            const int rB = std::min(rA + 1, rCap);
            const float frac = pr - std::floor(pr);
            const auto& pA = sock_rows[static_cast<size_t>(rA)];
            const auto& pB = sock_rows[static_cast<size_t>(rB)];
            mp_x = lerpf(pA[0], pB[0], frac);
            mp_y = lerpf(pA[1], pB[1], frac);
            mp_z = lerpf(pA[2], pB[2], frac);
        }

        if (apply_tilt) {
            const float bcr = std::cos(tilt_roll);
            const float bsr = std::sin(tilt_roll);
            const float tx_r = mp_x * bcr - mp_y * bsr;
            const float ty_r = mp_x * bsr + mp_y * bcr;
            mp_x = tx_r;
            mp_y = ty_r;
            const float bcp = std::cos(tilt_pitch);
            const float bsp = std::sin(tilt_pitch);
            const float ty_p = mp_y * bcp + mp_z * bsp;
            const float tz_p = -mp_y * bsp + mp_z * bcp;
            mp_y = ty_p;
            mp_z = tz_p;
        }
        const float cs = std::cos(yaw);
        const float sn = std::sin(yaw);
        const float sock_wx = render_wx + (mp_x * cs + mp_z * sn) * ant_scale;
        const float sock_wy = y_base + mp_y * ant_scale;
        const float sock_wz = render_wz + (-mp_x * sn + mp_z * cs) * ant_scale;

        // Natural side-pendulum swing tilt aligned strictly to the ant's travel axis (compensating lunchbox.glb's
        // -24 deg bake) with exact top-handle pivot math so the handle stays locked inside the swinging hand!
        constexpr float kTwoPi = 6.283185307f;
        float swing_fwd = 0.0f;
        float swing_out = 0.06f;
        if (is_carry_walk) {
            const float ph = kTwoPi * clip_u;
            swing_fwd = 0.50f * std::sin(ph - 0.28f);  // ~ +/-29 deg fore-and-aft pendulum swing at the side
            swing_out = 0.09f + 0.035f * std::cos(2.0f * ph);
        } else {
            swing_fwd = 0.065f * std::sin(time_sec * 2.6f + static_cast<float>(ant_id) * 1.13f);
        }
        // Decompose ant-local (swing_fwd along +Z, swing_out along +X) into lunchbox.glb local (roll, pitch)
        // accounting for lunchbox.glb's -24 deg bake (cos(-24)=0.913545, sin(-24)=-0.406737).
        const float roll_rad = -0.913545f * swing_fwd - 0.406737f * swing_out;
        const float pitch_rad = -0.406737f * swing_fwd + 0.913545f * swing_out;
        const float box_yaw = yaw + kLunchboxSideYawOffset;

        // Exact top-handle grip `(0, kLunchboxHandleGripY, 0)` after shader's roll -> pitch -> yaw -> scale.
        const float cr = std::cos(roll_rad);
        const float sr = std::sin(roll_rad);
        const float cp = std::cos(pitch_rad);
        const float sp = std::sin(pitch_rad);
        const float hx = -kLunchboxHandleGripY * sr;
        const float hy1 = kLunchboxHandleGripY * cr;
        const float hy = hy1 * cp;
        const float hz = -hy1 * sp;
        const float cby = std::cos(box_yaw);
        const float sby = std::sin(box_yaw);
        const float rot_hx = (hx * cby + hz * sby) * box_scale;
        const float rot_hy = hy * box_scale;
        const float rot_hz = (-hx * sby + hz * cby) * box_scale;

        InstanceData3D box{};
        box.x = sock_wx - rot_hx;
        box.y = std::max(floor_y + 0.015f, sock_wy - rot_hy);
        box.z = sock_wz - rot_hz;
        box.yaw = box_yaw;
        box.pose_row = 0.0f;
        box.clip_max_row = 0.0f;
        box.scale = box_scale;
        box.extra = pitch_rad;
        box.team_id = 0.0f;
        box.allow_underwater = 0.0f;
        box.flags = 2.0f;  // fog_exempt (>= 0.5) + per-instance pitch/roll tilt (> 1.5) in PBR & shadow passes
        box.phase = roll_rad;
        carried_lunchboxes_out.push_back(box);
    };
#if defined(__EMSCRIPTEN__)
    active_lod_ = web_lod_for(zoom, quality, is_mobile_web);
#else
    (void)quality;
    (void)is_mobile_web;
    active_lod_ = (zoom >= kLodSwitchZoom) ? 0u : 1u;
#endif
    for (auto& b : buckets_) b.clear();
    ambient_bug_bucket_.clear();
    ant_skeleton_bucket_.clear();
    combat_skeleton_bucket_.clear();
    flat_instances_.clear();
    draw_groups_.clear();
    shadow_pose_hash_ = 14695981039346656037ull;

    constexpr float kCullMargin = 9.0f;

    // Collect active anthill mounds so ants climb ON TOP of the 3D volcano slope & enter/hatch via the top crater
    std::vector<AnthillSurface> anthills;
    anthills.reserve(4u);
    for (const SceneStructure& s : scene.structures) {
        if (s.kind != SceneStructureKind::Anthill) continue;
        anthills.push_back(make_anthill_surface(s.anchor_col, s.anchor_row, s.team_or_kind));
    }

    for (const SceneAnt& ant : scene.ants) {
        // Fog of War & OthersView are already strictly gated by SceneList (single source of truth).
        // Never hide dud-bomb Burn ants (a.frozen is set for 2D burn overlay suppression, but 3D plays BlownUp!).
        const bool is_burn_overlay = (ant.state == ants::sim::UnitState::Burn || ant.burn_elapsed_ms >= 0);
        if (ant.frozen && !is_burn_overlay) continue;

        if (!ant.is_powering_up()) {
            last_normal_type_[ant.id] = ant.type;
        }

        float base_tx = static_cast<float>(ant.draw_x) / 32.0f;
        const float base_tz = static_cast<float>(ant.draw_y) / 32.0f;
        if (hyper_terrain) base_tx += hyper_terrain->deck_offset(base_tx, base_tz);
        const float target_yaw = kFacingYawRad[ant.facing & 7u];
        // Issue #298: Calibrated dynamic head tilt toward 53-deg overhead camera on S/SE/SW facings
        // (Fire Ant has -15.5 deg helmet brim -> S +6.0 deg, SE/SW +5.0 deg; other 5 classes -> S +14.0 deg, SE/SW +11.5 deg).
        const uint8_t fdir = ant.facing & 7u;
        const bool is_fire_ant = (ant.type == ants::sim::AntType::Fire);
        constexpr float kDegToRad = 3.14159265f / 180.0f;
        const float target_head_pitch = (fdir == 4u)
            ? ((is_fire_ant ? 6.0f : 14.0f) * kDegToRad)
            : ((fdir == 3u || fdir == 5u) ? ((is_fire_ant ? 5.0f : 11.5f) * kDegToRad) : 0.0f);

        // Per-ant distance-synchronized walk phase + presentation-only XZ/yaw smoothing between
        // discrete sim/sprite steps (zero moonwalking and zero tick-stepping jitter, never alters sim state).
        WalkTrack& wt = walks_[ant.id];
        const size_t raw_cls = static_cast<size_t>(ant.type) < kAntClassCount ? static_cast<size_t>(ant.type) : 0u;
        const float stride_tiles = kStrideTilesPerCycle[raw_cls];
        bool pos_settled = true;
        bool yaw_settled = true;
        float slope_dt = 0.0f;
        if (wt.last_seen == 0u || time_sec + 0.05f < wt.last_time) {
            wt.prev_tx = base_tx;
            wt.prev_tz = base_tz;
            wt.smooth_tx = base_tx;
            wt.smooth_tz = base_tz;
            wt.smooth_yaw = target_yaw;
            wt.smooth_head_pitch = target_head_pitch;
            wt.smooth_slope_pitch = 0.0f;
            wt.smooth_slope_roll = 0.0f;
            wt.last_time = time_sec;
            wt.time_since_step = 0.0f;
            wt.est_speed = ant.is_on_mud ? 1.04f : 2.50f;
            wt.accum_dist = 0.0;
            wt.total_cycles = static_cast<double>(std::fmod(static_cast<float>(ant.id) * 0.61803399f, 1.0f));
        } else {
            const float dt = std::clamp(time_sec - wt.last_time, 0.0f, 0.15f);
            slope_dt = dt;
            const float delta_dist = std::hypot(base_tx - wt.prev_tx, base_tz - wt.prev_tz);
            const bool is_walk_state = (ant.state == ants::sim::UnitState::Walking);
            if (delta_dist > 1.5f) {
                // Teleport guard (e.g., knockback/respawn): snap without spinning legs.
                wt.time_since_step = 0.0f;
                wt.smooth_tx = base_tx;
                wt.smooth_tz = base_tz;
                wt.smooth_yaw = target_yaw;
                wt.smooth_head_pitch = target_head_pitch;
            } else {
                if (delta_dist > 1e-4f && is_walk_state) {
                    wt.accum_dist += static_cast<double>(delta_dist);
                    const float step_dt = std::max(0.016f, wt.time_since_step + dt);
                    const float inst_speed = std::clamp(delta_dist / step_dt, 0.55f, 4.5f);
                    wt.est_speed = lerpf(wt.est_speed, inst_speed, 0.35f);
                    wt.time_since_step = 0.0f;
                    wt.last_move_time = time_sec;
                } else if (is_walk_state) {
                    wt.time_since_step = std::min(wt.time_since_step + dt, 0.12f);
                    const float target_spd = ant.is_on_mud ? 1.04f : 2.50f;
                    wt.est_speed = lerpf(wt.est_speed, target_spd, std::min(1.0f, dt * 4.0f));
                } else {
                    wt.time_since_step = 0.0f;
                }

                if (dt <= 1e-5f) {
                    wt.smooth_tx = base_tx;
                    wt.smooth_tz = base_tz;
                    wt.smooth_yaw = target_yaw;
                    wt.smooth_head_pitch = target_head_pitch;
                } else {
                    constexpr float kPosSmoothRate = 22.0f;
                    const float pos_err = std::hypot(base_tx - wt.smooth_tx, base_tz - wt.smooth_tz);
                    if (pos_err < 1e-3f) {
                        wt.smooth_tx = base_tx;
                        wt.smooth_tz = base_tz;
                    } else {
                        const float pos_alpha = 1.0f - std::exp(-kPosSmoothRate * dt);
                        wt.smooth_tx = lerpf(wt.smooth_tx, base_tx, pos_alpha);
                        wt.smooth_tz = lerpf(wt.smooth_tz, base_tz, pos_alpha);
                        pos_settled = false;
                    }

                    constexpr float kYawSmoothRate = 22.0f;
                    constexpr float kPiYaw = 3.14159265f;
                    constexpr float kTwoPiYaw = 6.28318531f;
                    float yaw_diff = target_yaw - wt.smooth_yaw;
                    while (yaw_diff > kPiYaw) yaw_diff -= kTwoPiYaw;
                    while (yaw_diff < -kPiYaw) yaw_diff += kTwoPiYaw;
                    if (std::fabs(yaw_diff) < 1e-3f) {
                        wt.smooth_yaw = target_yaw;
                    } else {
                        const float yaw_alpha = 1.0f - std::exp(-kYawSmoothRate * dt);
                        wt.smooth_yaw += yaw_diff * yaw_alpha;
                        yaw_settled = false;
                    }
                    const float pitch_alpha = 1.0f - std::exp(-dt / 0.10f);
                    wt.smooth_head_pitch += (target_head_pitch - wt.smooth_head_pitch) * pitch_alpha;
                }
            }
            const double smooth_dist = wt.accum_dist +
                (is_walk_state ? static_cast<double>(std::min(wt.time_since_step, 0.085f) * wt.est_speed) : 0.0);
            const double smooth_cycles = smooth_dist / static_cast<double>(stride_tiles);
            if (smooth_cycles > wt.total_cycles) {
                wt.total_cycles = smooth_cycles;
            } else if (!is_walk_state) {
                wt.accum_dist = wt.total_cycles * static_cast<double>(stride_tiles);
            }
            wt.prev_tx = base_tx;
            wt.prev_tz = base_tz;
            wt.last_time = time_sec;
        }
        wt.last_seen = collect_epoch_;
        const bool walk_grace = (time_sec >= wt.last_move_time) && ((time_sec - wt.last_move_time) < 0.11f);
        const float walk_phase = static_cast<float>(wt.total_cycles - std::floor(wt.total_cycles));
        float tx = wt.smooth_tx;
        float tz = wt.smooth_tz;

        // Presentation-only ballistic XZ + parabolic gravity arc for BlownBack / Hit / Cliff-Fall flights.
        const float base_ground_y = (hyper_terrain != nullptr)
            ? hyper_terrain->sample_hyper_height(base_tx, base_tz + kGroundAnchorZOffset)
            : 0.0f;
        FlightTrack& ft = flights_[ant.id];
        const bool is_flight_state = (ant.state == ants::sim::UnitState::Knockback ||
                                      ant.state == ants::sim::UnitState::Flinch);
        if (ft.last_seen == 0u) {
            ft.prev_tx = base_tx;
            ft.prev_tz = base_tz;
            ft.prev_y = base_ground_y;
        }
        bool flight_in_air = false;
        bool flight_cliff_fall = false;
        bool flight_flip = false;  // sheer-cliff somersault; ramp-sized drops only get a gentle lean
        float flight_drop_eff = 0.0f;
        constexpr float kFlipDropTiles = 1.75f;
        float flight_u = 0.0f;
        float flight_y = base_ground_y;
        auto compute_flight_duration = [](bool is_kb, bool is_cliff, int16_t drop_elev, float drop_h) noexcept -> float {
            const float base_dur = is_kb ? 0.40f : 0.22f;
            if (drop_elev >= 200) {
                const float extra = std::clamp(static_cast<float>(drop_elev - 150) * 0.0011f, 0.22f, 0.88f);
                return base_dur + extra;
            }
            if (is_cliff) {
                // Issue #369: fall time grows smoothly with sqrt(drop) (free-fall), so a modest ramp hop is brisk and a sheer cliff hangs.
                return base_dur + std::clamp(0.14f + 0.30f * std::sqrt(std::max(0.0f, drop_h)), 0.25f, 0.76f);
            }
            return base_dur;
        };
        auto touch_down = [&]() {
            emit_cliff_impact(ant.id, ft.target_tx, ft.target_y, ft.target_tz, ft.drop_eff);
            ft.impact_time = time_sec;
            tx = wt.smooth_tx = ft.target_tx;
            tz = wt.smooth_tz = ft.target_tz;
        };
        if (is_flight_state) {
            const float jump = std::hypot(base_tx - ft.prev_tx, base_tz - ft.prev_tz);
            const bool trigger_flight =
                !ft.active && (jump > 0.55f || (ant.flight_drop_elev >= 200 && jump > 0.25f));
            if (trigger_flight) {
                ft.impact_time = -10.0f;
                ft.active = true;
                ft.start_tx = ft.prev_tx;
                ft.start_tz = ft.prev_tz;
                ft.start_y = ft.prev_y;
                ft.target_tx = base_tx;
                ft.target_tz = base_tz;
                ft.target_y = base_ground_y;
                ft.drop_h = std::max(0.0f, ft.start_y - ft.target_y);
                ft.drop_eff = std::max(ft.drop_h, static_cast<float>(ant.flight_drop_elev) * 0.001f);
                ft.is_knockback = (ant.state == ants::sim::UnitState::Knockback);
                ft.is_cliff_fall = (ft.drop_h > 0.65f || ant.flight_drop_elev >= 200);
                ft.start_time = time_sec;
                ft.duration = compute_flight_duration(ft.is_knockback, ft.is_cliff_fall, ant.flight_drop_elev, ft.drop_h);
            } else if (ft.active) {
                ft.target_tx = base_tx;
                ft.target_tz = base_tz;
                ft.target_y = base_ground_y;
                ft.drop_h = std::max(0.0f, ft.start_y - ft.target_y);
                ft.drop_eff = std::max(ft.drop_eff, std::max(ft.drop_h, static_cast<float>(ant.flight_drop_elev) * 0.001f));
                if (!ft.is_cliff_fall && (ft.drop_h > 0.65f || ant.flight_drop_elev >= 200)) {
                    ft.is_cliff_fall = true;
                    ft.duration = std::max(ft.duration,
                        compute_flight_duration(ft.is_knockback, true, ant.flight_drop_elev, ft.drop_h));
                }
            }
            if (ft.active) {
                const float elapsed = time_sec - ft.start_time;
                if (elapsed >= ft.duration || elapsed < 0.0f) {
                    if (ft.is_cliff_fall && elapsed >= ft.duration) {
                        touch_down();
                    }
                    ft.active = false;
                } else {
                    flight_in_air = true;
                    flight_cliff_fall = ft.is_cliff_fall;
                    flight_drop_eff = ft.drop_eff;
                    flight_flip = ft.is_cliff_fall && ft.drop_eff >= kFlipDropTiles;
                    flight_u = std::clamp(elapsed / std::max(0.05f, ft.duration), 0.0f, 1.0f);
                    tx = lerpf(ft.start_tx, ft.target_tx, flight_u);
                    tz = lerpf(ft.start_tz, ft.target_tz, flight_u);
                    // Issue #369: peak height scales smoothly with the drop (a ramp hop stays low, a sheer cliff arcs high).
                    const float arc_peak = ft.is_cliff_fall
                        ? std::clamp(0.22f + ft.drop_eff * 0.20f, 0.30f, 1.10f)
                        : (ft.is_knockback ? 0.45f : 0.18f);
                    // True parabolic gravity arc: launches up & out over cliff lip, hangs over abyss,
                    // then accelerates sharply downward under gravity (u*u) to slam onto target_y at u = 1.0.
                    flight_y = ft.start_y + (ft.target_y - ft.start_y) * (flight_u * flight_u) +
                               4.0f * arc_peak * flight_u * (1.0f - flight_u);
                    wt.smooth_tx = tx;
                    wt.smooth_tz = tz;
                }
            }
        } else {
            if (ft.active && ft.is_cliff_fall) {
                touch_down();
            }
            ft.active = false;
        }
        ft.prev_tx = base_tx;
        ft.prev_tz = base_tz;
        ft.prev_y = base_ground_y;
        ft.last_seen = collect_epoch_;
        wt.anchor = {tx, flight_in_air ? flight_y : base_ground_y, tz};

        const bool is_drowning = ant.is_drowning || ant.state == ants::sim::UnitState::Drowning;
        const float impact_age = time_sec - ft.impact_time;
        const bool splatting = impact_age >= 0.0f && impact_age < kSplatSec;
        // Canyon knock-offs end as Drowning in the sim. Keep ordinary swimming deaths untouched.
        const bool canyon_fatal = is_drowning && grid && grid->canyon() &&
            (impact_age < kLingerSkelEndSec || linger_deaths_.count(ant.id) != 0u);
        const bool is_land_death = canyon_fatal ||
            ((ant.state == ants::sim::UnitState::Dead || (ant.loco_clip >= 102u && ant.loco_clip <= 105u)) &&
             !is_drowning);
        if (!is_land_death) {
            linger_deaths_.erase(ant.id);
        }

        if (tx < min_tx - kCullMargin || tx > max_tx + kCullMargin ||
            tz < min_tz - kCullMargin || tz > max_tz + kCullMargin) {
            continue;
        }

        // Two-stage land death, also used after a fatal canyon drop.
        // - Live gameplay (dt > 0 or already tracked in linger_deaths_): presentation-only unhurried
        //   choreography that persists cleanly after world.ants removes the ant at kDeathMs:
        //     Stage 1 (0.00..1.32 s): full Death1..Death4 lay-down over 1.05 s, hides carried lunchbox
        //       at 0.78 s, smoothly shrinks/cross-fades out across 1.05..1.32 s.
        //     Stage 2 (1.10..3.15 s): body-matched 3D PBR Ant Skeleton materializes at (x, hill_y + ground_y, z)
        //       in the exact fallen yaw, rests on the dirt (1.10..2.30 s), then gently sinks into the ground (2.30..3.15 s).
        // - Frozen single-frame harness (dt == 0 and no prior live entry): preserves exact death_u staging
        //   (0.35 / 0.40 / 0.96) plus elevated ground_y for deterministic unit-test coverage.
        float death_u = 0.0f;
        if (is_land_death) {
            const uint32_t death_variant = (ant.loco_clip >= 102u && ant.loco_clip <= 105u)
                ? static_cast<uint32_t>(ant.loco_clip - 102u)
                : (ant.id & 3u);
            const float sk_wz = tz + kGroundAnchorZOffset;
            float sk_hill_y = 0.0f;
            for (const AnthillSurface& hill : anthills) {
                const float dome_y = anthill_surface_y(hill, tx, sk_wz);
                if (dome_y > sk_hill_y) sk_hill_y = dome_y;
            }
            const float sk_ground_y = (hyper_terrain != nullptr)
                ? hyper_terrain->sample_hyper_height(tx, sk_wz)
                : 0.0f;

            auto ldit = linger_deaths_.find(ant.id);
            if (ldit != linger_deaths_.end() || live_frame || splatting) {
                if (ldit == linger_deaths_.end()) {
                    LingerDeath ld{};
                    ld.id = ant.id;
                    ld.player_id = ant.player_id;
                    ld.type = ant.type;
                    ld.variant = death_variant & 3u;
                    ld.tx = tx;
                    ld.tz = tz;
                    ld.yaw = wt.smooth_yaw;
                    ld.hill_y = sk_hill_y;
                    ld.ground_y = sk_ground_y;
                    ld.is_holding = ant.is_holding;
                    if (splatting) ld.splat_age = impact_age;
                    ld.elapsed = splatting ? 0.0f : std::clamp(static_cast<float>(ant.clip_elapsed_ms) * 0.001f, 0.0f, 0.15f);
                    ld.last_sim_epoch = collect_epoch_;
                    linger_deaths_.emplace(ant.id, ld);
                } else {
                    LingerDeath& ld = ldit->second;
                    ld.last_sim_epoch = collect_epoch_;
                    if (ld.elapsed < 0.20f) {
                        ld.tx = tx;
                        ld.tz = tz;
                        ld.yaw = wt.smooth_yaw;
                        ld.hill_y = sk_hill_y;
                        ld.ground_y = sk_ground_y;
                    }
                }
                wt.anchor = {tx, sk_hill_y + sk_ground_y, tz};
                continue;
            }

            const float dur_ms = static_cast<float>(ants::sim::effect_spec::kDeathMs[death_variant & 3u]);
            death_u = static_cast<float>(ant.clip_elapsed_ms) / std::max(1.0f, dur_ms);

            if (death_u >= 0.96f) {
                continue;
            }
            const bool is_combat_skel = (ant.type == ants::sim::AntType::Combat);
            const GlModelAsset& sk_model = is_combat_skel ? combat_skeleton_model_ : ant_skeleton_model_;
            if (death_u >= 0.35f && sk_model.valid()) {
                static constexpr const char* kSkelClips[4] = {"death1", "death2", "death3", "death4"};
                const BakedClip* sclip = sk_model.find_clip(kSkelClips[death_variant & 3u]);
                const float skel_s = clamp01((death_u - 0.35f) / 0.61f);
                float s_pose_row = 0.0f;
                float s_max_row = 0.0f;
                if (sclip != nullptr && sclip->frame_count > 1u) {
                    s_pose_row = static_cast<float>(sclip->start_row) +
                                 skel_s * static_cast<float>(sclip->frame_count - 1u);
                    s_max_row = static_cast<float>(sclip->start_row + sclip->frame_count - 1u);
                }
                const size_t sk_cls_idx = static_cast<size_t>(ant.type) < kAntClassCount
                    ? static_cast<size_t>(ant.type) : 0u;
                InstanceData3D sk{};
                sk.x = tx;
                sk.y = sk_hill_y + sk_ground_y;
                sk.z = sk_wz;
                sk.yaw = wt.smooth_yaw;  // inherits the fallen ant's exact facing!
                sk.pose_row = s_pose_row;
                sk.clip_max_row = s_max_row;
                sk.scale = kAntScale * kAntClassScaleMul[sk_cls_idx];
                sk.extra = 0.0f;
                sk.team_id = 0.0f;
                sk.allow_underwater = 0.0f;  // crisp ground-absorption discard at world y < -0.035
                sk.flags = 1.0f;             // fog_exempt: ant already strictly gated by health::ant_drawn
                sk.phase = std::fmod(static_cast<float>(ant.id) * 0.37f, 1.0f);
                if (is_combat_skel) {
                    combat_skeleton_bucket_.push_back(sk);
                } else {
                    ant_skeleton_bucket_.push_back(sk);
                }
                const uint64_t sqx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.x * 64.0f)));
                const uint64_t sqy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.y * 64.0f)));
                const uint64_t sqz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.z * 64.0f)));
                const uint64_t sqp = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.pose_row * 4.0f)));
                shadow_pose_hash_ ^= (static_cast<uint64_t>(ant.id) * UINT64_C(0x517CC1B727220A95)) ^
                                     (sqx * UINT64_C(0x9E3779B97F4A7C15)) ^ (sqy * UINT64_C(0xD6E8FEB86659FD93)) ^
                                     (sqz * UINT64_C(0xBF58476D1CE4E5B9)) ^
                                     (sqp * UINT64_C(0x2545F4914F6CDD1D)) ^ UINT64_C(0xCAFEBABE00000001);
                shadow_pose_hash_ *= UINT64_C(1099511628211);
            }
            if (death_u >= 0.40f) {
                continue;
            }
        }

        // `getpow` (CHD 55): morph swaps rendered ant class cleanly at 50% (385 ms) inside glowing morph aura,
        // with subtle heroic vertical lift (+0.14 world Y at peak) and elastic emergence overshoot on u in [0.50, 0.78].
        ants::sim::AntType render_type = ant.type;
        float morph_scale_mul = 1.0f;
        float morph_yaw_add = 0.0f;
        float morph_y_lift = 0.0f;
        if (ant.is_powering_up()) {
            constexpr float kPi = 3.14159265f;
            const auto prev_it = last_normal_type_.find(ant.id);
            const ants::sim::AntType prev_type =
                (prev_it != last_normal_type_.end()) ? prev_it->second : ants::sim::AntType::Worker;
            render_type = resolve_getpow_render_class(prev_type, ant.type, ant.clip_elapsed_ms);
            const float u = std::clamp(static_cast<float>(ant.clip_elapsed_ms) / static_cast<float>(kGetPowDurationMs), 0.0f, 1.0f);
            const float sin_u = (u > 0.0f && u < 1.0f) ? std::sin(kPi * u) : 0.0f;
            morph_y_lift = 0.14f * sin_u;
            const float pinch = sin_u * std::exp(-std::pow((u - 0.50f) / 0.10f, 2.0f));
            float emerge_pop = 0.0f;
            if (u > 0.50f && u < 0.78f) {
                const float pop_u = (u - 0.50f) / 0.28f;
                const float pop_s = std::sin(kPi * pop_u);
                emerge_pop = 0.16f * pop_s * pop_s;
            }
            morph_scale_mul = 1.0f - 0.20f * pinch + emerge_pop;
            morph_yaw_add = u * (2.0f * kPi);
        }

        const size_t cls_idx = static_cast<size_t>(render_type) < kAntClassCount
            ? static_cast<size_t>(render_type) : 0u;
        // Guard against inverted-polycount LOD1 packs: only use LOD1 when it is actually lighter than LOD0.
        const uint32_t cls_lod =
            (active_lod_ == 1u && models_[cls_idx][1u].valid() &&
             models_[cls_idx][1u].opaque_index_count() < models_[cls_idx][0u].opaque_index_count())
                ? 1u : 0u;
        const GlModelAsset& model = models_[cls_idx][cls_lod];
        if (!model.valid()) continue;

        bool loops = true;
        const char* fallback_key = "idle";
        const char* clip_key = select_clip_name(ant, walk_grace, loops, fallback_key);
        const bool flailing = flight_in_air && flight_cliff_fall;
        const bool recovering = splatting && !flight_in_air && !is_drowning && !ant.is_swimming &&
            !is_burn_overlay && !ant.is_powering_up() && model.find_clip("splat") != nullptr;
        if (flailing) {
            clip_key = "fall";
            fallback_key = "blownup";
        } else if (recovering) {
            clip_key = "splat";
        }
        const BakedClip* clip = model.find_clip(clip_key);
        if (clip == nullptr && fallback_key != nullptr) {
            clip = model.find_clip(fallback_key);
        }
        if (clip == nullptr) {
            clip = model.find_clip("idle");
            loops = true;
        }

        const bool is_walk_clip = (std::strcmp(clip_key, "walk") == 0 || std::strcmp(clip_key, "carrywalk") == 0);
        const bool is_bridge_work =
            (ant.state == ants::sim::UnitState::BuildingBridge ||
             ant.state == ants::sim::UnitState::DemolishingBridge);
        float pose_row = 0.0f;
        float clip_max_row = 0.0f;
        float clip_u = 0.0f;
        float analytical_blink = 0.0f;
        if (clip != nullptr && clip->frame_count > 1u && clip->duration > 1e-4f) {
            if (flailing) {
                clip_u = std::fmod(flight_u * ft.duration / clip->duration, 1.0f);
            } else if (recovering) {
                clip_u = impact_age / kSplatSec;
            } else if (is_walk_clip) {
                clip_u = walk_phase;
            } else if (is_bridge_work) {
                // Sync shovel build/remove cycle directly to sim clip_elapsed_ms (matching gravel/water audio & VFX).
                const auto mc = ants::sim::movement::clip_by_chd(ant.loco_clip, ant.loco_mirrored);
                const float sim_dur = (mc.valid() && mc.total_duration_ms() > 0u)
                    ? (static_cast<float>(mc.total_duration_ms()) * 0.001f)
                    : clip->duration;
                const float denom = std::max(0.05f, sim_dur);
                const float elapsed_sec = static_cast<float>(ant.clip_elapsed_ms) * 0.001f;
                const float local_t = std::fmod(std::max(0.0f, elapsed_sec), denom);
                clip_u = std::clamp(local_t / denom, 0.0f, 1.0f);
            } else if (clip->key_lower == "idlewater") {
                clip_u = swimmer_idle_water_clip_u(ant.id, time_sec);
            } else if (loops) {
                const float phase = std::fmod(static_cast<float>(ant.id) * 0.61803399f, 1.0f);
                const float local_t = std::fmod(std::max(0.0f, time_sec + phase * clip->duration), clip->duration);
                clip_u = std::clamp(local_t / clip->duration, 0.0f, 1.0f);
            } else if (is_land_death) {
                // Stage 1: complete existing Death1..Death4 lay-down cleanly by u = 0.36
                clip_u = clamp01(death_u / 0.36f);
            } else if (is_burn_overlay) {
                const auto burn_mc = ants::sim::movement::action_clip(
                    ants::sim::movement::ActionClip::Burn, static_cast<uint8_t>(cls_idx), 0u, false);
                const float total_sec = (burn_mc.valid() && burn_mc.total_duration_ms() > 0u)
                    ? (static_cast<float>(burn_mc.total_duration_ms()) * 0.001f)
                    : clip->duration;
                const float elapsed_sec = static_cast<float>(std::max<int32_t>(0, ant.burn_elapsed_ms)) * 0.001f;
                clip_u = std::clamp(elapsed_sec / std::max(0.05f, total_sec), 0.0f, 1.0f);
            } else if (ant.state == ants::sim::UnitState::EnteringBase) {
                // Frame-normalized progress handles Fire's 1.24s afh0 AND wounded-ant stretched heal frames cleanly!
                const auto mc = ants::sim::movement::clip_by_chd(ant.loco_clip, ant.loco_mirrored);
                if (mc.valid() && mc.count > 1u) {
                    const float sub_frac = (ant.frame_dur_ms > 0u)
                        ? std::clamp(static_cast<float>(ant.sub_frame_ms) / static_cast<float>(ant.frame_dur_ms), 0.0f, 1.0f)
                        : 0.0f;
                    clip_u = std::clamp((static_cast<float>(ant.loco_frame) + sub_frac) / static_cast<float>(mc.count), 0.0f, 1.0f);
                } else {
                    clip_u = std::clamp((static_cast<float>(ant.clip_elapsed_ms) * 0.001f) / clip->duration, 0.0f, 1.0f);
                }
            } else {
                const auto mc = ants::sim::movement::clip_by_chd(ant.loco_clip, ant.loco_mirrored);
                const float sim_dur = (mc.valid() && mc.total_duration_ms() > 0u)
                    ? (static_cast<float>(mc.total_duration_ms()) * 0.001f)
                    : clip->duration;
                const float approx_sec = static_cast<float>(ant.clip_elapsed_ms) * 0.001f;
                clip_u = std::clamp(approx_sec / std::max(0.05f, sim_dur), 0.0f, 1.0f);
            }
            float sample_u = clip_u;
            if (ant.state == ants::sim::UnitState::EnteringBase &&
                ant.action != ants::sim::AntUnit::kActionHatch) {
                // A delivery has two halves. Only switch clips while fully hidden.
                sample_u = 2.0f * std::min(clip_u, 1.0f - clip_u);
                if (clip_u > 0.5f) {
                    if (const auto* hatch = model.find_clip("hatch"); hatch && hatch->frame_count > 0u) {
                        clip = hatch;
                        sample_u = 1.0f - sample_u;
                    }
                }
            }
            pose_row = static_cast<float>(clip->start_row) + sample_u * static_cast<float>(clip->frame_count - 1u);
            clip_max_row = static_cast<float>(clip->start_row + clip->frame_count - 1u);
        }

        // Per-ant procedural blink (human-like irregular 2.6-8.2 s intervals, ~15% quick double blinks, seeded by the
        // entity id so ants never blink in unison). Replays the model's Blink-clip eyelids in the vertex shader on top
        // of any awake pose (Idle / Walk / Carry / Attack / Harvest / Swim), so body motion never pops.
        if (model.has_eyelid_blink() && !recovering && !is_land_death && !is_burn_overlay && !is_drowning &&
            !ant.is_powering_up()) {
            const bool awake_state =
                (ant.state == ants::sim::UnitState::Idle ||
                 ant.state == ants::sim::UnitState::GuardIdle ||
                 ant.state == ants::sim::UnitState::Walking ||
                 ant.state == ants::sim::UnitState::Swimming ||
                 ant.state == ants::sim::UnitState::Attacking ||
                 ant.state == ants::sim::UnitState::HarvestingFood);
            if (awake_state) {
                analytical_blink = ant_blink::weight(static_cast<uint32_t>(ant.id), time_sec);
            }
        }

        using S = ants::sim::UnitState;
        float yaw = wt.smooth_yaw + morph_yaw_add;
        const bool clip_is_swim = (clip != nullptr && clip->key_lower == "swim");
        const bool clip_is_idlewater = (clip != nullptr && clip->key_lower == "idlewater");
        const bool is_diving = (ant.state == S::DivingInWater);
        const bool is_exiting = (ant.state == S::ExitingWater);
        const bool is_water_work =
            (ant.state == S::BuildingBridge || ant.state == S::DemolishingBridge) &&
            (ant.is_swimming || (clip != nullptr &&
                (clip->key_lower == "shovelwater" || clip->key_lower == "bridgedemolishwater")));
        const bool in_water_pose = clip_is_swim || clip_is_idlewater || is_diving || is_exiting || is_water_work;
        const bool submerged = clip_is_swim || clip_is_idlewater || is_water_work ||
                               ((ant.is_swimming || ant.state == S::Swimming) && !is_diving && !is_exiting);
        const bool water_wake = in_water_pose || ant.state == S::Drowning;
        float ant_scale = kAntScale * kAntClassScaleMul[cls_idx] * morph_scale_mul;
        if (is_land_death && death_u > 0.33f) {
            const float shrink = 1.0f - smooth01((death_u - 0.33f) / 0.07f);
            if (shrink <= 0.01f) {
                continue;
            }
            ant_scale *= shrink;
        }
        const SwimmerShoreClearance shore =
            (in_water_pose || submerged) ? compute_shoreline_clearance(grid, tx, tz) : SwimmerShoreClearance{};
        float water_y_offset = 0.0f;
        float com_back_frac = 0.0f;
        float shore_w = submerged ? 1.0f : 0.0f;
        float z_anchor_offset = submerged ? shore.parallax_z : kGroundAnchorZOffset;
        float idle_peek = 0.0f;
        if (clip_is_swim) {
            water_y_offset = kSwimmerSwimDepthFrac * ant_scale;
            com_back_frac = 0.42f;
            shore_w = 1.0f;
            z_anchor_offset = shore.parallax_z;
        } else if (clip_is_idlewater) {
            idle_peek = eval_swimmer_idle_peek(clip_u);
            const float buoyant_bob = eval_swimmer_buoyant_bob(ant.id, time_sec, idle_peek);
            water_y_offset =
                (lerpf(kSwimmerIdleHoverDepthFrac, kSwimmerIdlePeekDepthFrac, idle_peek) + buoyant_bob) * ant_scale;
            com_back_frac = lerpf(0.415f, 0.045f, idle_peek);
            shore_w = 1.0f;
            z_anchor_offset = lerpf(shore.parallax_z, 0.0f, idle_peek);
        } else if (is_diving) {
            const float plunge = smooth01((clip_u - 0.52f) / 0.43f);
            water_y_offset = lerpf(0.0f, kSwimmerSwimDepthFrac * ant_scale, plunge);
            const float arch_back = 0.25f * std::sin(clamp01((clip_u - 0.20f) / 0.48f) * 3.14159265f);
            com_back_frac = lerpf(arch_back, 0.42f, plunge);
            shore_w = plunge;
            z_anchor_offset = lerpf(kGroundAnchorZOffset, shore.parallax_z, plunge);
        } else if (is_exiting) {
            const float rise = smooth01(clip_u / 0.45f);
            water_y_offset = lerpf(kSwimmerExitStartDepthFrac * ant_scale, 0.0f, rise);
            shore_w = 1.0f - rise;
            z_anchor_offset = lerpf(shore.parallax_z, kGroundAnchorZOffset, smooth01(clip_u / 0.55f));
        } else if (is_water_work) {
            water_y_offset = kSwimmerWorkDepthFrac * ant_scale;
            shore_w = 0.75f;
            z_anchor_offset = 0.0f;
        } else if (submerged) {
            water_y_offset = kSwimmerSwimDepthFrac * ant_scale;
            shore_w = 1.0f;
            z_anchor_offset = shore.parallax_z;
        }
        // Cancel `strip_root_xz` forward lurch and nudge away from adjacent solid land banks.
        const float water_cx = tx + shore.nudge_x * shore_w;
        const float water_cz = tz + shore.nudge_z * shore_w;
        float render_wx = water_cx - std::sin(yaw) * (com_back_frac * ant_scale);
        float render_wz = water_cz + z_anchor_offset - std::cos(yaw) * (com_back_frac * ant_scale);
        float hill_y = 0.0f;
        const AnthillSurface* support = nullptr;
        float burrow_depth = 0.0f;

        if (!submerged && !anthills.empty()) {
            const bool is_entering = (ant.state == ants::sim::UnitState::EnteringBase);
            const bool is_infiltrating = (ant.state == ants::sim::UnitState::Infiltrating);
            for (const AnthillSurface& hill : anthills) {
                const float dx_ent = tx - (hill.anchor_c + 0.5f);
                const float dz_ent = tz - (hill.anchor_r + 0.5f);
                const float dist_ent = std::hypot(dx_ent, dz_ent);
                const float dx_cap = tx - (hill.anchor_c + 2.5f);
                const float dz_cap = tz - (hill.anchor_r + 1.5f);
                const float dist_cap = std::hypot(dx_cap, dz_cap);

                if (is_entering && dist_ent < 1.60f) {
                    const auto pose = eval_anthill_burrow_pose(hill, tx, tz, kGroundAnchorZOffset, clip_u,
                        ant.action == ants::sim::AntUnit::kActionHatch);
                    render_wx = pose.wx;
                    render_wz = pose.wz;
                    hill_y = pose.hill_y;
                    burrow_depth = pose.burrow_depth;
                    support = &hill;
                    // Restore the negative local Z stripped from the root as the
                    // body pitches into the shaft. Combat has a longer pivot.
                    const float plunge = ant.action == ants::sim::AntUnit::kActionHatch
                        ? 1.0f - clip_u : 2.0f * std::min(clip_u, 1.0f - clip_u);
                    const float travel = render_type == ants::sim::AntType::Combat ? 0.53f : 0.389f;
                    const float offset = travel * ant_scale * smooth01(plunge / 0.53f);
                    render_wx -= std::sin(yaw) * offset;
                    render_wz -= std::cos(yaw) * offset;
                    ant_scale *= pose.scale_mul;
                    break;
                }
                if (is_infiltrating && dist_cap < 2.25f) {
                    // Authentic 1998 Thief Raid (`atcr501`, 3.51s) synced 1:1 to `Steal` clip & hinged bottlecap:
                    // Phase 1 (0.00..1.66s): lookout + two straining pry-yanks right outside the bottlecap rim
                    // Phase 2 (1.66..2.22s): cap pops open -> EXPLOSIVE FLY-BACK arc away from the hole (steala.wav)
                    // Phase 3 (2.22..2.38s): crouched landing recoil & coiled spring-up far back from hole
                    // Phase 4 (2.38..2.80s): FAST headfirst Superman torpedo dive straight down into dark pit (stealb.wav)
                    // Phase 5 (2.80..3.22s): completely underground rummaging inside enemy anthill
                    // Phase 6 (3.22..3.51s): snappy pop-out hop straight out of pit before cap slams shut (stealc.wav)
                    const float stand_wx = hill.cap_wx + 0.44f;
                    const float stand_wz = hill.cap_wz + 0.26f;
                    yaw = std::atan2(hill.cap_wx - stand_wx, hill.cap_wz - stand_wz);
                    const float back_x = -std::sin(yaw);
                    const float back_z = -std::cos(yaw);
                    // Dead-center of dark circular pit mouth (slightly SE of exact center to stay well clear of NW hinge).
                    const float pit_wx = hill.cap_wx + back_x * 0.08f;
                    const float pit_wz = hill.cap_wz + back_z * 0.08f;
                    const float flyback_wx = stand_wx + back_x * 0.86f;
                    const float flyback_wz = stand_wz + back_z * 0.86f;
                    const float stand_y = std::max(anthill_surface_y(hill, stand_wx, stand_wz), 0.12f) + 0.02f;
                    const float flyback_y = anthill_surface_y(hill, flyback_wx, flyback_wz);
                    const float hole_y = std::max(anthill_surface_y(hill, pit_wx, pit_wz), 0.16f);
                    const float t_sec = clip_u * 3.51f;

                    // Piecewise-linear pitch matching `Steal` root_eulers so we compensate `strip_root_xz`
                    // foot-pivot displacement and keep Thief's COM & head aimed dead-center into the dark pit!
                    auto sample_steal_pitch = [](float t) noexcept -> float {
                        static constexpr float kT[12] = {
                            1.44f, 1.66f, 1.78f, 1.94f, 2.08f, 2.22f,
                            2.38f, 2.50f, 2.62f, 2.72f, 2.80f, 3.22f
                        };
                        static constexpr float kRx[12] = {
                            +0.20f, -0.34f, -0.68f, -0.96f, -0.64f, -0.14f,
                            +0.34f, +1.48f, +2.38f, +2.86f, +3.02f, +3.02f
                        };
                        if (t <= kT[0]) return 0.0f;
                        for (int i = 0; i < 11; ++i) {
                            if (t <= kT[i + 1]) {
                                const float frac = (t - kT[i]) / std::max(1e-4f, kT[i + 1] - kT[i]);
                                return lerpf(kRx[i], kRx[i + 1], frac);
                            }
                        }
                        return 0.0f;
                    };

                    if (t_sec < 1.66f) {
                        // Subtle pull-back brace during Yank #1 (1.06..1.36s) and Straining Yank #2 (1.46..1.66s).
                        float pull_back = 0.0f;
                        if (t_sec >= 1.06f && t_sec < 1.36f) {
                            pull_back = 0.08f * std::sin(((t_sec - 1.06f) / 0.30f) * 3.14159265f);
                        } else if (t_sec >= 1.46f) {
                            pull_back = 0.14f * smooth01((t_sec - 1.46f) / 0.20f);
                        }
                        render_wx = stand_wx + back_x * pull_back;
                        render_wz = stand_wz + back_z * pull_back;
                        hill_y = std::max(anthill_surface_y(hill, render_wx, render_wz), 0.08f) + 0.02f;
                    } else if (t_sec < 2.22f) {
                        // Explosive fly-back off the snapping bottlecap! COM glides smoothly back while clip flips in air.
                        const float u = clamp01((t_sec - 1.66f) / 0.56f);
                        const float fly_t = 1.0f - (1.0f - u) * (1.0f - u);
                        const float com_wx = lerpf(stand_wx + back_x * 0.14f, flyback_wx, fly_t);
                        const float com_wz = lerpf(stand_wz + back_z * 0.14f, flyback_wz, fly_t);
                        const float com_comp = 0.43f * std::sin(sample_steal_pitch(t_sec)) * ant_scale;
                        render_wx = com_wx + back_x * com_comp;
                        render_wz = com_wz + back_z * com_comp;
                        const float slope_clear = 0.06f * std::sin(u * 3.14159265f);
                        hill_y = lerpf(stand_y, flyback_y, fly_t) + slope_clear;
                    } else if (t_sec < 2.38f) {
                        // Crisp crouched landing beat & spring-up coil before rocketing into the dive!
                        const float u = smooth01((t_sec - 2.22f) / 0.16f);
                        const float com_wx = lerpf(flyback_wx, flyback_wx - back_x * 0.10f, u);
                        const float com_wz = lerpf(flyback_wz, flyback_wz - back_z * 0.10f, u);
                        const float com_comp = 0.43f * std::sin(sample_steal_pitch(t_sec)) * ant_scale;
                        render_wx = com_wx + back_x * com_comp;
                        render_wz = com_wz + back_z * com_comp;
                        hill_y = anthill_surface_y(hill, com_wx, com_wz);
                    } else if (t_sec < 2.80f) {
                        // FAST headfirst Superman torpedo dive straight down into the open dark bottlecap pit!
                        // Keeps Thief near full size (no toy shrinking) while dropping deep into the opaque pit
                        // so head -> torso -> kicking legs vanish naturally into the dark opening just like 1998!
                        const float u = clamp01((t_sec - 2.38f) / 0.42f);
                        const float dive_t = smooth01(u / 0.78f);
                        const float com_wx = lerpf(flyback_wx - back_x * 0.10f, pit_wx, dive_t);
                        const float com_wz = lerpf(flyback_wz - back_z * 0.10f, pit_wz, dive_t);
                        burrow_depth = smooth01((t_sec - 2.56f) / 0.24f);
                        ant_scale *= lerpf(1.0f, 0.78f, burrow_depth * burrow_depth);
                        const float com_comp = 0.43f * std::sin(sample_steal_pitch(t_sec)) * ant_scale;
                        render_wx = com_wx + back_x * com_comp;
                        render_wz = com_wz + back_z * com_comp;
                        const float dive_arc = 0.12f * std::sin(clamp01(u / 0.60f) * 3.14159265f);
                        hill_y = lerpf(flyback_y, hole_y, dive_t) + dive_arc - 1.18f * burrow_depth;
                    } else if (t_sec < 3.22f) {
                        render_wx = pit_wx;
                        render_wz = pit_wz;
                        burrow_depth = 1.0f;
                        ant_scale *= 0.78f;
                        hill_y = hole_y - 1.18f;
                    } else {
                        // Snappy pop-out hop straight up out of dark pit right before bottlecap slams shut!
                        const float u = smooth01((t_sec - 3.22f) / 0.29f);
                        render_wx = lerpf(pit_wx, stand_wx, u);
                        render_wz = lerpf(pit_wz, stand_wz, u);
                        burrow_depth = 1.0f - smooth01((t_sec - 3.22f) / 0.14f);
                        ant_scale *= lerpf(1.0f, 0.78f, burrow_depth * burrow_depth);
                        hill_y = lerpf(hole_y, stand_y, u) - 0.96f * burrow_depth;
                    }
                    break;
                }
                // 360-degree smooth volcano climb/descent for own-team ants approaching or leaving the entrance crater!
                if ((ant.player_id & 3u) == hill.team_id && dist_ent < 1.40f) {
                    const auto arrival = eval_anthill_burrow_pose(hill, tx, tz, kGroundAnchorZOffset, 0.0f, false);
                    render_wx = arrival.wx;
                    render_wz = arrival.wz;
                    support = &hill;
                    hill_y = std::max(hill_y, arrival.hill_y);
                    break;
                }
                // Any other ant (including raiding Thief walking up to/away from the bottlecap) rides on the mound surface!
                const float dome_y = anthill_surface_y(hill, render_wx, render_wz);
                if (dome_y > hill_y) hill_y = dome_y;
            }
        }

        // Completely underground inside the anthill nest / healing chamber: skip drawing so nothing pokes through walls!
        if (burrow_depth > 0.94f) {
            continue;
        }

        if (hyper_terrain != nullptr && hyper_terrain->hyperrealism_active() && (in_water_pose || submerged)) {
            water_y_offset += kHyperWaterY;
        }
        const float ground_y = (hyper_terrain != nullptr && !in_water_pose && !submerged)
            ? hyper_terrain->sample_hyper_height(support ? support->origin_x : render_wx,
                                                 support ? support->origin_z : render_wz)
            : 0.0f;
        const float effective_ground_y = (flight_in_air && !in_water_pose && !submerged)
            ? flight_y
            : ground_y;
        const float y_base = -model.bbox_min()[1] * ant_scale +
                             ((in_water_pose || submerged) ? water_y_offset : (hill_y + effective_ground_y)) +
                             morph_y_lift;

        // Smooth natural terrain slope alignment (full-body pitch & roll in kPbrInstancedVs / kShadowInstancedVs),
        // or dramatic head-over-heels tumbling rotation during sheer cliff falls.
        float target_slope_pitch = 0.0f;
        float target_slope_roll = 0.0f;
        const bool apply_slope_tilt =
            (hyper_terrain != nullptr && hyper_terrain->has_sim_elevation() &&
             !flight_in_air && !is_land_death && !in_water_pose && !submerged &&
             burrow_depth < 0.05f && hill_y < 0.02f);
        if (apply_slope_tilt) {
            float dh_dx = 0.0f;
            float dh_dz = 0.0f;
            hyper_terrain->sample_slope_gradient(render_wx, render_wz, dh_dx, dh_dz);
            const float sy = std::sin(yaw);
            const float cy = std::cos(yaw);
            const float slope_fwd = dh_dx * sy + dh_dz * cy;
            const float slope_right = dh_dx * cy - dh_dz * sy;
            target_slope_pitch = std::clamp(std::atan(slope_fwd), -0.42f, 0.42f);
            target_slope_roll = std::clamp(std::atan(slope_right), -0.42f, 0.42f);
        }
        const float slope_alpha = (slope_dt > 1e-5f) ? (1.0f - std::exp(-slope_dt / 0.10f)) : 1.0f;
        wt.smooth_slope_pitch += (target_slope_pitch - wt.smooth_slope_pitch) * slope_alpha;
        wt.smooth_slope_roll += (target_slope_roll - wt.smooth_slope_roll) * slope_alpha;
        bool use_body_tilt = apply_slope_tilt &&
            (std::fabs(wt.smooth_slope_pitch) > 0.008f || std::fabs(wt.smooth_slope_roll) > 0.008f);
        float body_tilt_pitch = wt.smooth_slope_pitch;
        float body_tilt_roll = wt.smooth_slope_roll;
        if (flight_in_air && flight_cliff_fall) {
            // Issue #369: every term below returns to exactly 0 (or a full 2*pi turn) at touchdown (u = 1) so the ant
            // lands cleanly upright with no pop. Ramp-sized drops get a gentle back-lean + shoulder roll; only a sheer
            // cliff (>= kFlipDropTiles) earns the head-over-heels somersault.
            constexpr float kFallPi = 3.14159265f;
            const float spin_dir = ((ant.id & 1u) != 0u) ? 1.0f : -1.0f;
            const float su = std::sin(kFallPi * flight_u);
            if (flight_flip) {
                const float ease = smooth01(flight_u);
                yaw += spin_dir * 1.2f * su;
                body_tilt_pitch = -2.0f * kFallPi * ease;
                body_tilt_roll = 0.45f * spin_dir * su * std::sin(4.0f * kFallPi * flight_u);
            } else {
                const float tl = smooth01((flight_drop_eff - 0.25f) / 1.5f);
                yaw += spin_dir * (0.20f + 0.35f * tl) * su;
                body_tilt_pitch = -(0.28f + 0.42f * tl) * su;
                body_tilt_roll = (0.10f + 0.22f * tl) * spin_dir * su * std::sin(2.0f * kFallPi * flight_u);
            }
            use_body_tilt = true;
        }

        // Ctrl+1..4 emotes (Issue #422): procedural yaw / hop / lean / squash on top of the idle pose. The sim ends an emote the tick the ant stops being idle,
        // so nothing here can delay an order; the render clock is restarted whenever the kind changes or the sim restarts the emote.
        float emote_hop = 0.0f;
        float emote_scale_mul = 1.0f;
        const bool emote_ok = ant.emote_kind != 0 && !flight_in_air && !is_land_death && !is_burn_overlay && !recovering && !is_diving && !is_exiting && !ant.is_powering_up();
        if (emote_ok) {
            const float sim_age = static_cast<float>(ant.emote_elapsed_ticks) * 0.05f;
            if (wt.emote_kind != ant.emote_kind || time_sec - wt.emote_start < sim_age - 0.12f || time_sec - wt.emote_start > sim_age + 0.25f) {
                wt.emote_kind = ant.emote_kind;
                wt.emote_start = time_sec - sim_age;
            }
            const EmotePose ep = eval_emote_pose(static_cast<ants::sim::EmoteKind>(ant.emote_kind), ant.type, time_sec - wt.emote_start);
            yaw += ep.yaw;
            body_tilt_pitch += ep.pitch;
            body_tilt_roll += ep.roll;
            use_body_tilt = true;
            emote_hop = ep.hop * ant_scale;
            emote_scale_mul = ep.scale_mul;
            if (ep.clip_key != nullptr && !in_water_pose && !submerged && !ant.is_holding) {
                if (const BakedClip* eclip = model.find_clip(ep.clip_key); eclip != nullptr && eclip->frame_count > 1u) {
                    const float su = std::clamp(ep.clip_u, 0.0f, 1.0f);
                    pose_row = static_cast<float>(eclip->start_row) + su * static_cast<float>(eclip->frame_count - 1u);
                    clip_max_row = static_cast<float>(eclip->start_row + eclip->frame_count - 1u);
                }
            }
        } else {
            wt.emote_kind = 0;
        }

        const float wake_phase = std::fmod(static_cast<float>(ant.id) * 0.37f, 1.0f);
        InstanceData3D inst{};
        inst.x = render_wx;
        inst.y = y_base + emote_hop;
        inst.z = render_wz;
        // Undo model pivot compensation. Keep the tactical anchor at the feet, midair flight arc, or water surface.
        wt.anchor = (in_water_pose || submerged) ? Anchor{water_cx, 0.0f, water_cz}
            : Anchor{inst.x, hill_y + effective_ground_y + morph_y_lift, inst.z - z_anchor_offset};
        inst.yaw = yaw;
        inst.pose_row = pose_row;
        inst.clip_max_row = clip_max_row;
        inst.scale = ant_scale * emote_scale_mul;
        inst.team_id = static_cast<float>(ant.player_id & 3u);
        inst.allow_underwater = (in_water_pose || submerged) ? 1.0f : 0.0f;
        // Issue #369: the S/SE/SW head tilt (#298) must survive slope tilt. Level ants carry it in `extra`; slope ants
        // already spend `extra` on body pitch and `phase` on roll, so their head pitch rides in the fraction of the
        // tilt flag (2.0 + pitch, pitch in [0, 0.5] rad) which the shaders decode. This keeps the head seated on the
        // neck and removes the pop that happened when the ant crossed the slope threshold.
        const float head_pitch_out = (!is_land_death && !submerged && burrow_depth < 0.05f && !flailing && !recovering)
            ? std::clamp(wt.smooth_head_pitch, 0.0f, 0.5f) : 0.0f;
        if (use_body_tilt) {
            inst.extra = body_tilt_pitch;
            inst.flags = 2.0f + head_pitch_out;  // > 1.5 activates full-body pitch/roll while >= 0.5 preserves fog_exempt
            inst.phase = body_tilt_roll;
        } else {
            inst.extra = head_pitch_out;
            inst.flags = 1.0f;  // fog_exempt: ant already strictly gated by health::ant_drawn
            inst.phase = analytical_blink;  // [0..1] analytical local +X eyelid blink closure in vertex shader
        }
        buckets_[cls_idx].push_back(inst);

        // Hash rendered 3D pose for shadow synchronization: idle settled ants omit pose_row so subtle
        // idle breathing never busts the shadow cache, while moving/turning/acting ants lock 1:1.
        const bool ant_is_static_idle =
            (ant.state == S::Idle || ant.state == S::GuardIdle) && ant.emote_kind == 0 &&
            !walk_grace && !ant.is_powering_up() && !is_burn_overlay &&
            !is_land_death && !ft.active && !recovering && !submerged && pos_settled && yaw_settled;
        const uint64_t qx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(render_wx * 64.0f)));
        const uint64_t qy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(y_base * 64.0f)));
        const uint64_t qz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(render_wz * 64.0f)));
        const uint64_t qyaw = static_cast<uint64_t>(static_cast<int32_t>(std::floor(yaw * 32.0f)));
        const uint64_t qscale = static_cast<uint64_t>(static_cast<int32_t>(std::floor(ant_scale * 32.0f)));
        const uint64_t qpose = ant_is_static_idle
            ? uint64_t{0}
            : static_cast<uint64_t>(static_cast<int32_t>(std::floor(pose_row * 4.0f)));
        const uint64_t qtilt = use_body_tilt
            ? ((static_cast<uint64_t>(static_cast<int32_t>(std::floor(body_tilt_pitch * 32.0f))) * UINT64_C(0x9E3779B97F4A7C15)) ^
               (static_cast<uint64_t>(static_cast<int32_t>(std::floor(body_tilt_roll * 32.0f))) * UINT64_C(0xBF58476D1CE4E5B9)))
            : uint64_t{0};
        const uint64_t qst = static_cast<uint64_t>(static_cast<uint8_t>(ant.state));
        shadow_pose_hash_ ^= (static_cast<uint64_t>(ant.id) * UINT64_C(0x517CC1B727220A95)) ^
                             (qx * UINT64_C(0x9E3779B97F4A7C15)) ^ (qy * UINT64_C(0xD6E8FEB86659FD93)) ^
                             (qz * UINT64_C(0xBF58476D1CE4E5B9)) ^ (qyaw * UINT64_C(0x94D049BB133111EB)) ^
                             (qpose * UINT64_C(0x2545F4914F6CDD1D)) ^ (qscale * UINT64_C(0xA0761D6478BD642F)) ^
                             qtilt ^ (qst << 48u);
        shadow_pose_hash_ *= UINT64_C(1099511628211);

        if (water_wake && ripples_out.size() < 32u) {
            const float strength = (ant.state == S::Drowning) ? 1.05f : (0.88f + 0.22f * idle_peek);
            ripples_out.push_back(WaterRipple{water_cx, water_cz, wake_phase, strength});
        }

        // Hide lunchbox smoothly before the ant pitches head-first into the dark crater throat
        // or once the fallen ant begins morphing into the 3D Ant Skeleton (u >= 0.30).
        const bool hide_death_lunchbox = is_land_death && death_u >= 0.30f;
        if (ant.is_holding && !submerged && !is_diving && !is_exiting && !is_burn_overlay &&
            !hide_death_lunchbox && burrow_depth < 0.18f) {
            const float box_fade = 1.0f - smooth01(burrow_depth / 0.18f);
            const bool is_carry_walk = (std::strcmp(clip_key, "carrywalk") == 0);
            emit_carried_lunchbox(
                ant.id, ant.type, cls_idx, cls_lod,
                render_wx, y_base, render_wz, hill_y + effective_ground_y,
                yaw, ant_scale, pose_row, clip_max_row, clip_u,
                is_carry_walk, use_body_tilt, body_tilt_pitch, body_tilt_roll, box_fade);
        }
    }

    // Presentation-only unhurried lingering 3D land deaths (Stage 1 body lay-down 0.00..1.32 s +
    // Stage 2 body-matched PBR skeleton resting on ground 1.10..2.30 s and sinking cleanly 2.30..3.15 s).
    static constexpr const char* kDeathClipKeys[4] = {"death1", "death2", "death3", "death4"};
    for (const auto& kv : linger_deaths_) {
        const LingerDeath& ld = kv.second;
        if (ld.tx < min_tx - kCullMargin || ld.tx > max_tx + kCullMargin ||
            ld.tz < min_tz - kCullMargin || ld.tz > max_tz + kCullMargin) {
            continue;
        }
        const size_t cls_idx = static_cast<size_t>(ld.type) < kAntClassCount
            ? static_cast<size_t>(ld.type) : 0u;
        const uint32_t cls_lod =
            (active_lod_ == 1u && models_[cls_idx][1u].valid() &&
             models_[cls_idx][1u].opaque_index_count() < models_[cls_idx][0u].opaque_index_count())
                ? 1u : 0u;
        const float fog_flag = (ld.last_sim_epoch == collect_epoch_ || !scene.fog_enabled) ? 1.0f : 0.0f;
        const float ld_wz = ld.tz + kGroundAnchorZOffset;
        const float base_scale = kAntScale * kAntClassScaleMul[cls_idx];

        // Stage 1: Full Death1..Death4 lay-down over 1.05 s, shrinking smoothly across 1.05..1.32 s.
        if (ld.elapsed < kLingerBodyFadeEndSec) {
            const GlModelAsset& model = models_[cls_idx][cls_lod];
            const float shrink = (ld.elapsed > kLingerLaydownSec)
                ? (1.0f - smooth01((ld.elapsed - kLingerLaydownSec) / (kLingerBodyFadeEndSec - kLingerLaydownSec)))
                : 1.0f;
            if (model.valid() && shrink > 0.01f) {
                const BakedClip* clip = model.find_clip(kDeathClipKeys[ld.variant & 3u]);
                if (clip == nullptr) clip = model.find_clip("blownup");
                if (clip == nullptr) clip = model.find_clip("idle");
                // Fit the impact into the lay-down stage without shifting the skeleton or sink timing.
                const BakedClip* splat = ld.splat_age >= 0.0f ? model.find_clip("splat") : nullptr;
                const float delay = splat ? kSplatSec - ld.splat_age : 0.0f;
                float clip_u = clamp01((ld.elapsed - delay) / (kLingerLaydownSec - delay));
                if (ld.elapsed < delay) {
                    clip = splat;
                    clip_u = (ld.elapsed + ld.splat_age) / kSplatSec;
                }
                float pose_row = 0.0f;
                float clip_max_row = 0.0f;
                if (clip != nullptr && clip->frame_count > 1u) {
                    pose_row = static_cast<float>(clip->start_row) +
                               clip_u * static_cast<float>(clip->frame_count - 1u);
                    clip_max_row = static_cast<float>(clip->start_row + clip->frame_count - 1u);
                }
                const float ant_scale = base_scale * shrink;
                const float y_base = -model.bbox_min()[1] * ant_scale + ld.hill_y + ld.ground_y;
                InstanceData3D inst{};
                inst.x = ld.tx;
                inst.y = y_base;
                inst.z = ld_wz;
                inst.yaw = ld.yaw;
                inst.pose_row = pose_row;
                inst.clip_max_row = clip_max_row;
                inst.scale = ant_scale;
                inst.extra = 0.0f;
                inst.team_id = static_cast<float>(ld.player_id & 3u);
                inst.allow_underwater = 0.0f;
                inst.flags = fog_flag;
                inst.phase = 0.0f;
                buckets_[cls_idx].push_back(inst);

                const uint64_t qx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.x * 64.0f)));
                const uint64_t qy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.y * 64.0f)));
                const uint64_t qz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.z * 64.0f)));
                const uint64_t qyaw = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.yaw * 32.0f)));
                const uint64_t qscale = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.scale * 32.0f)));
                const uint64_t qpose = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.pose_row * 4.0f)));
                shadow_pose_hash_ ^= (static_cast<uint64_t>(ld.id) * UINT64_C(0x517CC1B727220A95)) ^
                                     (qx * UINT64_C(0x9E3779B97F4A7C15)) ^ (qy * UINT64_C(0xD6E8FEB86659FD93)) ^
                                     (qz * UINT64_C(0xBF58476D1CE4E5B9)) ^ (qyaw * UINT64_C(0x94D049BB133111EB)) ^
                                     (qpose * UINT64_C(0x2545F4914F6CDD1D)) ^ (qscale * UINT64_C(0xA0761D6478BD642F)) ^
                                     UINT64_C(0xDEAD000100000001);
                shadow_pose_hash_ *= UINT64_C(1099511628211);

                if (ld.is_holding && ld.elapsed < kLingerLunchboxHideSec) {
                    emit_carried_lunchbox(
                        ld.id, ld.type, cls_idx, cls_lod,
                        ld.tx, y_base, ld_wz, ld.hill_y + ld.ground_y,
                        ld.yaw, ant_scale, pose_row, clip_max_row, clip_u,
                        false, false, 0.0f, 0.0f, 1.0f);
                }
            }
        }

        // Stage 2: Body-matched 3D PBR Ant Skeleton materializes (1.10..1.32 s), rests clearly
        // on elevated or flat dirt (1.32..2.30 s), then sinks straight into the dirt (2.30..3.15 s).
        if (ld.elapsed >= kLingerSkelStartSec && ld.elapsed < kLingerSkelEndSec) {
            const bool is_combat_skel = (ld.type == ants::sim::AntType::Combat);
            const GlModelAsset& sk_model = is_combat_skel ? combat_skeleton_model_ : ant_skeleton_model_;
            if (sk_model.valid()) {
                const BakedClip* sclip = sk_model.find_clip(kDeathClipKeys[ld.variant & 3u]);
                // Piecewise-linear mapping aligned 1:1 with death_skull_3d.cpp baked phases:
                // [0.00..0.14] materialize, [0.14..0.44] full resting hold, [0.44..1.00] straight-down sink.
                float skel_s = 0.0f;
                if (ld.elapsed < kLingerSkelRiseEndSec) {
                    skel_s = ((ld.elapsed - kLingerSkelStartSec) /
                              (kLingerSkelRiseEndSec - kLingerSkelStartSec)) * 0.14f;
                } else if (ld.elapsed < kLingerSkelHoldEndSec) {
                    skel_s = 0.14f + ((ld.elapsed - kLingerSkelRiseEndSec) /
                                      (kLingerSkelHoldEndSec - kLingerSkelRiseEndSec)) * 0.30f;
                } else {
                    skel_s = 0.44f + ((ld.elapsed - kLingerSkelHoldEndSec) /
                                      (kLingerSkelEndSec - kLingerSkelHoldEndSec)) * 0.56f;
                }
                skel_s = clamp01(skel_s);
                float s_pose_row = 0.0f;
                float s_max_row = 0.0f;
                if (sclip != nullptr && sclip->frame_count > 1u) {
                    s_pose_row = static_cast<float>(sclip->start_row) +
                                 skel_s * static_cast<float>(sclip->frame_count - 1u);
                    s_max_row = static_cast<float>(sclip->start_row + sclip->frame_count - 1u);
                }
                InstanceData3D sk{};
                sk.x = ld.tx;
                sk.y = ld.hill_y + ld.ground_y;
                sk.z = ld_wz;
                sk.yaw = ld.yaw;
                sk.pose_row = s_pose_row;
                sk.clip_max_row = s_max_row;
                sk.scale = base_scale;
                sk.extra = 0.0f;
                sk.team_id = 0.0f;
                sk.allow_underwater = 0.0f;
                sk.flags = fog_flag;
                sk.phase = std::fmod(static_cast<float>(ld.id) * 0.37f, 1.0f);
                if (is_combat_skel) {
                    combat_skeleton_bucket_.push_back(sk);
                } else {
                    ant_skeleton_bucket_.push_back(sk);
                }
                const uint64_t sqx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.x * 64.0f)));
                const uint64_t sqy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.y * 64.0f)));
                const uint64_t sqz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.z * 64.0f)));
                const uint64_t sqyaw = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.yaw * 32.0f)));
                const uint64_t sqp = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.pose_row * 4.0f)));
                shadow_pose_hash_ ^= (static_cast<uint64_t>(ld.id) * UINT64_C(0x517CC1B727220A95)) ^
                                     (sqx * UINT64_C(0x9E3779B97F4A7C15)) ^ (sqy * UINT64_C(0xD6E8FEB86659FD93)) ^
                                     (sqz * UINT64_C(0xBF58476D1CE4E5B9)) ^ (sqyaw * UINT64_C(0x94D049BB133111EB)) ^
                                     (sqp * UINT64_C(0x2545F4914F6CDD1D)) ^ UINT64_C(0xCAFEBABE00000002);
                shadow_pose_hash_ *= UINT64_C(1099511628211);
            }
        }
    }

    // Ambient tiny realistic 6-legged backyard ant bugs scurrying in/out of each visible anthill crater
    // with exact surface-tangent pitch/roll matching the dirt slope (1 single instanced draw call total!).
    if (!anthills.empty() && ambient_bug_model_.valid()) {
        const BakedClip* walk_clip = ambient_bug_model_.find_clip("walk");
        const float walk_start = walk_clip ? static_cast<float>(walk_clip->start_row) : 0.0f;
        const float walk_span = (walk_clip && walk_clip->frame_count > 1u)
            ? static_cast<float>(walk_clip->frame_count - 1u) : 0.0f;
        const float walk_max = walk_start + walk_span;

        for (const AnthillSurface& hill : anthills) {
            if (hill.origin_x < min_tx - kCullMargin || hill.origin_x > max_tx + kCullMargin ||
                hill.origin_z < min_tz - kCullMargin || hill.origin_z > max_tz + kCullMargin) {
                continue;
            }
            for (int bi = 0; bi < kAmbientBugsPerHill; ++bi) {
                const AmbientBugPose pose = eval_ambient_bug_pose(hill, bi, time_sec);
                if (!pose.visible) {
                    continue;
                }
                InstanceData3D inst{};
                inst.x = pose.x;
                inst.y = pose.y;
                inst.z = pose.z;
                inst.yaw = pose.yaw;
                inst.pose_row = walk_start + pose.stride_phase * walk_span;
                inst.clip_max_row = walk_max;
                inst.scale = pose.scale;
                inst.extra = pose.pitch;
                inst.team_id = static_cast<float>(hill.team_id & 3u);
                inst.allow_underwater = 0.0f;
                inst.flags = kInstanceFlagTiltFogGated;  // enables shader pitch/roll while strictly respecting fog
                inst.phase = pose.roll;
                ambient_bug_bucket_.push_back(inst);
            }
        }
    }

    // Prune stale flight/walk/morph tracks periodically so long matches never grow maps unboundedly.
    if ((collect_epoch_ & 63u) == 0u) {
        if (flights_.size() > 64u) {
            for (auto it = flights_.begin(); it != flights_.end(); ) {
                if (collect_epoch_ - it->second.last_seen > 60u) {
                    last_normal_type_.erase(it->first);
                    it = flights_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (walks_.size() > 64u) {
            for (auto it = walks_.begin(); it != walks_.end(); ) {
                if (collect_epoch_ - it->second.last_seen > 60u) {
                    it = walks_.erase(it);
                } else {
                    ++it;
                }
            }
        }
    }

    auto in_main_view = [&](const InstanceData3D& inst) noexcept -> bool {
        if (!tight_main_cull) return true;
        return inst.x >= min_tx - 2.2f && inst.x <= max_tx + 2.2f &&
               inst.z >= min_tz - 1.8f && inst.z <= max_tz + 3.2f;
    };
    auto append_group = [&](const std::vector<InstanceData3D>& vec,
                            const GlModelAsset* main_asset,
                            const GlModelAsset* shadow_asset,
                            bool is_ambient_bug) {
        if (vec.empty() || main_asset == nullptr) return;
        const uint32_t base = static_cast<uint32_t>(flat_instances_.size());
        const uint32_t count = static_cast<uint32_t>(vec.size());
        uint32_t main_count = 0u;
        if (tight_main_cull) {
            for (const InstanceData3D& inst : vec) {
                if (in_main_view(inst)) {
                    flat_instances_.push_back(inst);
                    ++main_count;
                }
            }
            for (const InstanceData3D& inst : vec) {
                if (!in_main_view(inst)) {
                    flat_instances_.push_back(inst);
                }
            }
        } else {
            flat_instances_.insert(flat_instances_.end(), vec.begin(), vec.end());
            main_count = count;
        }
        draw_groups_.push_back(DrawGroup{main_asset, shadow_asset, base, count, main_count, is_ambient_bug});
    };

    for (size_t cls = 0; cls < kAntClassCount; ++cls) {
        if (!buckets_[cls].empty()) {
            const uint32_t cls_lod =
                (active_lod_ == 1u && models_[cls][1u].valid() &&
                 models_[cls][1u].opaque_index_count() < models_[cls][0u].opaque_index_count())
                    ? 1u : 0u;
            const GlModelAsset* main_asset = &models_[cls][cls_lod];
#if defined(__EMSCRIPTEN__)
            const GlModelAsset* shadow_asset =
                (quality >= 2 || !models_[cls][1u].valid() ||
                 models_[cls][1u].opaque_index_count() >= models_[cls][0u].opaque_index_count())
                    ? main_asset : &models_[cls][1u];
#else
            const GlModelAsset* shadow_asset = main_asset;
#endif
            append_group(buckets_[cls], main_asset, shadow_asset, false);
        }
    }
    if (!ambient_bug_bucket_.empty() && ambient_bug_model_.valid()) {
        append_group(ambient_bug_bucket_, &ambient_bug_model_, &ambient_bug_model_, true);
    }
    if (!ant_skeleton_bucket_.empty() && ant_skeleton_model_.valid()) {
        append_group(ant_skeleton_bucket_, &ant_skeleton_model_, &ant_skeleton_model_, false);
    }
    if (!combat_skeleton_bucket_.empty() && combat_skeleton_model_.valid()) {
        append_group(combat_skeleton_bucket_, &combat_skeleton_model_, &combat_skeleton_model_, false);
    }
}

}  // namespace ants::app::render3d
