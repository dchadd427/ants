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

#include "units_3d_collect.inc"

}  // namespace ants::app::render3d
