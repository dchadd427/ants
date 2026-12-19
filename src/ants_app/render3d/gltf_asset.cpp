#include "ants_app/render3d/gltf_asset.hpp"
#include "cgltf.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <map>
#include <tuple>
#include <utility>

namespace ants::app::render3d {

namespace {

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool starts_with(std::string_view s, std::string_view prefix) noexcept {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

struct Mat4 {
    float m[16]{
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };
};

Mat4 mat4_mul(const Mat4& a, const Mat4& b) noexcept {
    Mat4 out{};
    for (int c = 0; c < 4; ++c) {
        const float b0 = b.m[c * 4 + 0];
        const float b1 = b.m[c * 4 + 1];
        const float b2 = b.m[c * 4 + 2];
        const float b3 = b.m[c * 4 + 3];
        out.m[c * 4 + 0] = a.m[0] * b0 + a.m[4] * b1 + a.m[8] * b2 + a.m[12] * b3;
        out.m[c * 4 + 1] = a.m[1] * b0 + a.m[5] * b1 + a.m[9] * b2 + a.m[13] * b3;
        out.m[c * 4 + 2] = a.m[2] * b0 + a.m[6] * b1 + a.m[10] * b2 + a.m[14] * b3;
        out.m[c * 4 + 3] = a.m[3] * b0 + a.m[7] * b1 + a.m[11] * b2 + a.m[15] * b3;
    }
    return out;
}

/// Eyelid nodes whose closure is authored as translation/scale keys in the "Blink" clip (not a +X hinge rotation).
bool is_blink_lid_name(std::string_view lower) noexcept {
    static constexpr std::string_view kEyeParts[] = {"closing lid", "eyelid", "iris", "ivory", "pupil",
                                                     "highlight", "catchlight", "glint", "eyes", "socket"};
    for (const std::string_view part : kEyeParts) {
        if (lower.find(part) != std::string_view::npos) return true;
    }
    return false;
}

Mat4 mat4_from_trs(const float t[3], const float q[4], const float s[3]) noexcept {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;
    Mat4 out{};
    out.m[0]  = (1.0f - 2.0f * (yy + zz)) * s[0];
    out.m[1]  = 2.0f * (xy + wz) * s[0];
    out.m[2]  = 2.0f * (xz - wy) * s[0];
    out.m[3]  = 0.0f;
    out.m[4]  = 2.0f * (xy - wz) * s[1];
    out.m[5]  = (1.0f - 2.0f * (xx + zz)) * s[1];
    out.m[6]  = 2.0f * (yz + wx) * s[1];
    out.m[7]  = 0.0f;
    out.m[8]  = 2.0f * (xz + wy) * s[2];
    out.m[9]  = 2.0f * (yz - wx) * s[2];
    out.m[10] = (1.0f - 2.0f * (xx + yy)) * s[2];
    out.m[11] = 0.0f;
    out.m[12] = t[0];
    out.m[13] = t[1];
    out.m[14] = t[2];
    out.m[15] = 1.0f;
    return out;
}

void quat_slerp(const float a[4], const float b[4], float u, float out[4]) noexcept {
    float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    float dot = a[0] * bx + a[1] * by + a[2] * bz + a[3] * bw;
    if (dot < 0.0f) {
        dot = -dot;
        bx = -bx; by = -by; bz = -bz; bw = -bw;
    }
    float s0 = 1.0f - u;
    float s1 = u;
    if (1.0f - dot > 1e-4f) {
        const float om = std::acos(std::clamp(dot, -1.0f, 1.0f));
        const float inv = 1.0f / std::sin(om);
        s0 = std::sin((1.0f - u) * om) * inv;
        s1 = std::sin(u * om) * inv;
    }
    const float rx = s0 * a[0] + s1 * bx;
    const float ry = s0 * a[1] + s1 * by;
    const float rz = s0 * a[2] + s1 * bz;
    const float rw = s0 * a[3] + s1 * bw;
    const float len = std::sqrt(rx * rx + ry * ry + rz * rz + rw * rw);
    const float inv_l = len > 1e-6f ? (1.0f / len) : 1.0f;
    out[0] = rx * inv_l;
    out[1] = ry * inv_l;
    out[2] = rz * inv_l;
    out[3] = rw * inv_l;
}

uint8_t extract_team_slot(const cgltf_data* data, const cgltf_material* mat, bool is_anthill) {
    if (mat == nullptr) return 0u;
    if (mat->name != nullptr) {
        const std::string_view n(mat->name);
        if (n == "chitin_team" || n == "chitin_gaster" || n == "weather_team_patch") return 1u;
        if (starts_with(n, "chitin_dark")) return 2u;
        if (n == "item_hyper_soil_berm" || n == "anthill_mound_soil") return 4u;
        // Anthill-only custom colony recoloring slots (checked BEFORE extras.team_slot == 0,
        // and active in shader ONLY when seat has a custom color override):
        //   slot 3 = vivid waving colony banner flag, cap & primary team accents
        //   slot 4 = earthen mound clay harmonized subtly toward the custom colony color
        if (is_anthill) {
            if (starts_with(n, "item_flag_") || n == "item_bottle_teal" ||
                n == "item_sword_blue" || n == "item_plastic_blue" || n == "item_rubber_blue") {
                return 3u;
            }
            if (n == "item_soil_mound" || n == "item_soil_pink" || n == "item_soil_grey") {
                return 4u;
            }
        }
    }
    if (mat->extras.data != nullptr) {
        const std::string_view ex(mat->extras.data);
        const size_t kpos = ex.find("\"team_slot\"");
        if (kpos != std::string_view::npos) {
            size_t p = ex.find(':', kpos + 11u);
            if (p != std::string_view::npos) {
                ++p;
                while (p < ex.size() && (ex[p] == ' ' || ex[p] == '\t')) ++p;
                if (p < ex.size() && ex[p] >= '0' && ex[p] <= '4') {
                    return static_cast<uint8_t>(ex[p] - '0');
                }
            }
        }
    } else if (data != nullptr && mat->extras.start_offset < mat->extras.end_offset) {
        size_t sz = mat->extras.end_offset - mat->extras.start_offset;
        std::string buf(sz + 1u, '\0');
        if (cgltf_copy_extras_json(data, &mat->extras, buf.data(), &sz) == cgltf_result_success) {
            const std::string_view ex(buf.data(), sz);
            const size_t kpos = ex.find("\"team_slot\"");
            if (kpos != std::string_view::npos) {
                size_t p = ex.find(':', kpos + 11u);
                if (p != std::string_view::npos) {
                    ++p;
                    while (p < ex.size() && (ex[p] == ' ' || ex[p] == '\t')) ++p;
                    if (p < ex.size() && ex[p] >= '0' && ex[p] <= '4') {
                        return static_cast<uint8_t>(ex[p] - '0');
                    }
                }
            }
        }
    }
    return 0u;
}

float classify_mat_kind(std::string_view n, float metallic, float roughness, bool has_normal_tex) noexcept {
    if (starts_with(n, "item_egg_") || n == "item_cola_spill" || n == "item_milk_spill" ||
        n == "item_nectar_gold" || starts_with(n, "item_jello") || n == "item_pizza_sauce" ||
        n == "item_water_puddle" || n == "Marinara" || n == "mat_dewdrop" ||
        n == "macro_dewdrop" || n == "mat_raindrop" || starts_with(n, "Lime ") || starts_with(n, "Peach ") ||
        n == "mint" || n == "chip" ||
        n == "Pork" || n == "Salami" || n == "Mozzarella" || n == "spray_cheese_cheddar") {
        return 6.0f;
    }
    if (n == "item_stone_granite" || n == "item_stone_quartz" || n == "granite") return 5.0f;
    if (n == "solar veil" || n == "solar core" || n == "ember" || n == "sparkle") return 10.0f;
    if (n == "eye_white") return 7.0f;
    if (n == "eye_iris") return 8.0f;
    if (n == "eye_pupil") return 9.0f;
    if (starts_with(n, "eye_") || starts_with(n, "glass_") || starts_with(n, "item_tomato") ||
        starts_with(n, "item_candy") || n == "item_mustard" || n == "item_pickle" ||
        starts_with(n, "item_skit_") || n == "item_bowl_yellow" ||
        starts_with(n, "rain_poncho_") || n == "ivory" || n == "scarlet" || n == "pink" || n == "interior" ||
        n == "kosher_salt" || n == "salt" ||
        (metallic < 0.35f && roughness < 0.24f && !has_normal_tex)) {
        return 1.0f;
    }
    if (starts_with(n, "chitin_")) return 2.0f;
    if (starts_with(n, "item_leaf") || starts_with(n, "item_grass") || starts_with(n, "item_petal") ||
        n == "item_lettuce" || n == "item_stem_green" || n == "item_onion" ||
        starts_with(n, "mat_clover_") || starts_with(n, "lily_") || n == "mat_stem_leaf" ||
        n == "mat_calyx" || starts_with(n, "mat_petal_") || starts_with(n, "mat_pollen_") ||
        n == "mat_stipule" || n == "meadow_grass" || n == "blade") {
        return 3.0f;
    }
    if (starts_with(n, "item_bun") || starts_with(n, "item_chicken") || starts_with(n, "item_corndog") ||
        starts_with(n, "item_beef") || starts_with(n, "item_hotdog") || starts_with(n, "item_mush") ||
        starts_with(n, "item_bear") || starts_with(n, "item_flag") || starts_with(n, "cloth_") ||
        starts_with(n, "fur_") || starts_with(n, "winter_jacket_") || n == "weather_team_patch" ||
        n == "item_banana_slice" || n == "item_groucho_nose" ||
        n == "item_tongue_pink" || n == "item_cotton_fluff" || n == "item_cheese" ||
        n == "item_doll_skin" || n == "item_frog_green" || starts_with(n, "item_wax_") ||
        starts_with(n, "item_twinkie") || starts_with(n, "item_cracker") || n == "item_cream_white" ||
        n == "item_pb_swirl" || n == "item_steak_paste" || n == "item_fish_green" ||
        n == "item_potted_fill" || n == "item_pizza_dough" || n == "item_chocolate" ||
        n == "item_pretzel_crust" || starts_with(n, "item_pez_") ||
        n == "Crust" || n == "cracker_baked" ||
        n == "mat_scarlet_cloth" || n == "mat_blue_cloth" || n == "mat_black_cloth" || n == "emerald_canvas" ||
        n == "crust" || n == "crumb" || n == "rim" || n == "paper") {
        return 4.0f;
    }
    return 0.0f;
}

void write_pose_row(std::vector<float>& dst, uint32_t row, uint32_t node_count, const std::vector<Mat4>& world_mats) {
    const size_t row_floats = static_cast<size_t>(node_count) * 3u * 4u;
    float* p = dst.data() + static_cast<size_t>(row) * row_floats;
    for (uint32_t ni = 0; ni < node_count; ++ni) {
        const float* m = world_mats[ni].m;
        float* n = p + static_cast<size_t>(ni) * 12u;
        // Row 0 of affine 4x3 matrix (column-major source m[col*4 + row])
        n[0]  = m[0]; n[1]  = m[4]; n[2]  = m[8];  n[3]  = m[12];
        // Row 1
        n[4]  = m[1]; n[5]  = m[5]; n[6]  = m[9];  n[7]  = m[13];
        // Row 2
        n[8]  = m[2]; n[9]  = m[6]; n[10] = m[10]; n[11] = m[14];
    }
}

struct NodeRest {
    int32_t parent{-1};
    bool has_matrix{false};
    Mat4 matrix{};
    float t[3]{0.0f, 0.0f, 0.0f};
    float r[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float s[3]{1.0f, 1.0f, 1.0f};
};

// Model-space rotations keep mirrored limbs symmetric even under differently oriented parents.
using Pivot = std::array<float, 3>;
Mat4 swing(const Pivot& p, float pitch, float yaw, float roll) {
    const float x = std::sin(pitch), y = std::sin(yaw), z = std::sin(roll);
    const float a = std::cos(pitch), b = std::cos(yaw), c = std::cos(roll);
    Mat4 m{{b*c, b*z, -y, 0, x*y*c-a*z, x*y*z+a*c, x*b, 0,
            a*y*c+x*z, a*y*z-x*c, a*b, 0, 0, 0, 0, 1}};
    for (size_t k = 0; k < 3u; ++k)
        m.m[12u+k] = p[k] - m.m[k]*p[0] - m.m[4u+k]*p[1] - m.m[8u+k]*p[2];
    return m;
}

// #376. Build deltas about bind-pose pivots, then inherit the parent delta before skinning.
// The compact rig has foot-origin rigid legs. The articulated rig has independent foot targets.
struct FallRig {
    std::map<std::string, uint32_t> nodes;
    std::vector<Pivot> pivots;
    std::vector<Mat4> delta;
    std::vector<std::pair<uint32_t, uint32_t>> foot_targets;

    void prepare(const cgltf_data& data, const std::vector<Mat4>& bind, const BakedGltfCpu& cpu) {
        pivots.resize(bind.size());
        delta.resize(bind.size());
        for (uint32_t i = 0; i < bind.size(); ++i) {
            if (data.nodes[i].name) nodes.emplace(lower_ascii(data.nodes[i].name), i);
            pivots[i] = {bind[i].m[12], bind[i].m[13], bind[i].m[14]};
        }
        for (const char* leg : {"mid_left", "mid_right", "rear_left", "rear_right"}) {
            auto knee = nodes.find(std::string("knee_") + leg);
            if (knee == nodes.end()) continue;
            for (const auto& target : {std::string("ankle_") + leg, std::string("move_leg_") + leg + "_pad"}) {
                auto foot = nodes.find(target);
                if (foot == nodes.end()) continue;
                for (uint32_t i = 0; i < bind.size(); ++i) {
                    if (i == foot->second || data.nodes[i].parent == &data.nodes[foot->second])
                        foot_targets.emplace_back(i, knee->second);
                }
            }
        }
        // Find the actual mesh attachment for rigid hips and model-origin feeler controls.
        for (const auto& [name, i] : nodes) {
            const bool hip = starts_with(name, "leg_");
            if (!hip && !starts_with(name, "move_feel_")) continue;
            float best = -std::numeric_limits<float>::max();
            for (const auto& v : cpu.vertices) {
                const uint32_t j = v.node_idx;
                if (j != i && data.nodes[j].parent != &data.nodes[i]) continue;
                const auto& m = bind[j].m;
                const float y = m[1]*v.px + m[5]*v.py + m[9]*v.pz + m[13];
                const float score = hip ? y : -y;
                if (score <= best) continue;
                best = score;
                pivots[i] = {m[0]*v.px + m[4]*v.py + m[8]*v.pz + m[12], y,
                             m[2]*v.px + m[6]*v.py + m[10]*v.pz + m[14]};
            }
        }
    }

    void pose(float u, bool splat, float floor_y, const std::vector<NodeRest>& rest,
              const std::vector<uint32_t>& order, const std::vector<Mat4>& bind,
              std::vector<Mat4>& world) {
        std::fill(delta.begin(), delta.end(), Mat4{});
        auto turn = [&](const std::string& name, float x, float y, float z) {
            auto it = nodes.find(name);
            if (it != nodes.end()) delta[it->second] = swing(pivots[it->second], x, y, z);
        };
        constexpr float tau = 6.28318531f;
        const float phase = tau * (u == 1.0f ? 0.0f : u);
        const float wave = std::sin(phase);
        const float beat = std::cos(phase);
        const float settle = 1.0f - u;
        const float tilt = splat ? 0.55f * settle : -0.38f + 0.16f * beat;
        for (const char* head : {"head_group", "neck pivot"})
            turn(head, tilt, 0.0f, splat ? wave * settle * 0.4f : wave * 0.2f);
        const float twist = 0.44f * wave * (splat ? settle : 1.0f);
        turn("upper_body", 0.0f, twist, 0.18f * wave);
        turn("move_body", 0.0f, twist, 0.0f);
        for (float side : {-1.0f, 1.0f}) {
            const std::string hand = side > 0 ? "left" : "right";
            // The bind forearms point forward and inward. Open them out before sweeping
            // the shoulders so the hands stay visible on either side of the face.
            const float reach = splat ? 0.40f * settle : 0.74f + 0.42f * beat + 0.68f * side * wave;
            const float sweep = splat ? 0.0f : 0.72f * side * wave;
            turn("arm_" + hand, sweep, splat ? 0.0f : 0.64f * wave, side * reach);
            turn("shoulder " + hand, sweep, splat ? 0.0f : 0.64f * wave, side * reach);
            const float bend = splat ? 0.0f : -0.12f + 0.44f * side * wave;
            const float spread = side * (splat ? 1.86f * settle : 1.95f + 0.24f * side * wave);
            turn("forearm_" + hand, bend, spread, 0.0f);
            turn("elbow " + hand, bend, spread, 0.0f);
            for (const char* prefix : {"antenna_", "move_feel_"})
                turn(prefix + hand, splat ? settle : -0.55f + side * 0.36f * wave, 0.0f,
                     -side * (splat ? settle : 0.22f + 0.16f * beat));
            for (bool rear : {false, true}) {
                const std::string leg = (rear ? "rear_" : "mid_") + hand;
                const float kick = side * (rear ? -1.0f : 1.0f);
                const float pedal = splat ? 0.0f : (rear ? 0.42f : -0.60f) + kick * (0.78f * wave + 0.52f * beat);
                const float out = side * (splat ? 0.65f * settle : 0.37f + kick * (0.22f * beat - 0.14f * wave));
                turn("leg_" + leg, pedal, 0.0f, out);
                turn("move_leg_" + leg, pedal, 0.0f, out);
                turn("knee_" + leg, splat ? 0.0f : 0.55f * kick * beat, 0.0f, 0.0f);
            }
        }
        for (uint32_t i : order) {
            if (rest[i].parent >= 0)
                delta[i] = mat4_mul(delta[static_cast<uint32_t>(rest[i].parent)], delta[i]);
        }
        for (const auto& [foot, knee] : foot_targets) delta[foot] = delta[knee];
        Mat4 squash{};
        if (splat) {
            const float compression = 0.78f * settle * settle * std::cos(1.5f * tau * u);
            squash.m[0] = squash.m[10] = 1.0f + 0.48f * compression;
            squash.m[5] = 1.0f - compression;
            squash.m[13] = floor_y * compression + 0.085f * std::max(0.0f, wave);
        }
        for (uint32_t i : order) world[i] = mat4_mul(squash, mat4_mul(delta[i], bind[i]));
    }
};

struct ChannelSample {
    uint32_t node_idx{0};
    cgltf_animation_path_type path{cgltf_animation_path_type_invalid};
    cgltf_interpolation_type interp{cgltf_interpolation_type_linear};
    std::vector<float> times;
    std::vector<float> values;  // flattened 3 or 4 floats per keyframe (x3 if cubic)
};

void sample_channel_at(const ChannelSample& ch, float t, float out[4]) noexcept {
    const size_t n = ch.times.size();
    if (n == 0u) return;
    const size_t dim = (ch.path == cgltf_animation_path_type_rotation) ? 4u : 3u;
    const bool cubic = (ch.interp == cgltf_interpolation_type_cubic_spline);
    auto read_key = [&](size_t idx, float dst[4]) {
        const size_t off = (cubic ? (idx * 3u + 1u) : idx) * dim;
        if (off + dim > ch.values.size()) {
            for (size_t k = 0; k < dim; ++k) dst[k] = (dim == 4u && k == 3u) ? 1.0f : 0.0f;
            return;
        }
        for (size_t k = 0; k < dim; ++k) dst[k] = ch.values[off + k];
    };
    if (n == 1u || t <= ch.times[0]) {
        read_key(0u, out);
        return;
    }
    if (t >= ch.times[n - 1u]) {
        read_key(n - 1u, out);
        return;
    }
    auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
    const size_t idx = (it == ch.times.begin()) ? 0u : static_cast<size_t>((it - ch.times.begin()) - 1);
    if (ch.interp == cgltf_interpolation_type_step || idx + 1u >= n) {
        read_key(idx, out);
        return;
    }
    const float span = ch.times[idx + 1u] - ch.times[idx];
    const float u = span > 1e-6f ? std::clamp((t - ch.times[idx]) / span, 0.0f, 1.0f) : 0.0f;
    float v0[4] = {}, v1[4] = {};
    read_key(idx, v0);
    read_key(idx + 1u, v1);
    if (dim == 4u) {
        quat_slerp(v0, v1, u, out);
    } else {
        for (size_t k = 0; k < 3u; ++k) out[k] = v0[k] + (v1[k] - v0[k]) * u;
    }
}

void compute_fallback_normals(std::vector<RigidVertex>& verts, const std::vector<uint32_t>& indices, size_t v_base, size_t i_base) {
    std::vector<float> acc((verts.size() - v_base) * 3u, 0.0f);
    for (size_t i = i_base; i + 2u < indices.size(); i += 3u) {
        const uint32_t i0 = indices[i + 0u];
        const uint32_t i1 = indices[i + 1u];
        const uint32_t i2 = indices[i + 2u];
        const RigidVertex& a = verts[i0];
        const RigidVertex& b = verts[i1];
        const RigidVertex& c = verts[i2];
        const float ux = b.px - a.px, uy = b.py - a.py, uz = b.pz - a.pz;
        const float vx = c.px - a.px, vy = c.py - a.py, vz = c.pz - a.pz;
        const float nx = uy * vz - uz * vy;
        const float ny = uz * vx - ux * vz;
        const float nz = ux * vy - uy * vx;
        const uint32_t ids[3] = {i0, i1, i2};
        for (uint32_t id : ids) {
            const size_t k = (static_cast<size_t>(id) - v_base) * 3u;
            acc[k + 0u] += nx;
            acc[k + 1u] += ny;
            acc[k + 2u] += nz;
        }
    }
    for (size_t v = v_base; v < verts.size(); ++v) {
        const size_t k = (v - v_base) * 3u;
        const float len = std::sqrt(acc[k] * acc[k] + acc[k + 1u] * acc[k + 1u] + acc[k + 2u] * acc[k + 2u]);
        if (len > 1e-6f) {
            verts[v].nx = acc[k] / len;
            verts[v].ny = acc[k + 1u] / len;
            verts[v].nz = acc[k + 2u] / len;
        } else {
            verts[v].nx = 0.0f;
            verts[v].ny = 1.0f;
            verts[v].nz = 0.0f;
        }
    }
}

uint8_t float_to_u8(float v) noexcept {
    const float c = std::clamp(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(std::lround(c * 255.0f));
}

}  // namespace

const BakedClip* BakedGltfCpu::find_clip(std::string_view lower_name) const noexcept {
    for (const BakedClip& c : clips) {
        if (c.key_lower == lower_name) return &c;
    }
    return nullptr;
}

bool bake_glb_cpu(const uint8_t* glb_bytes,
                  size_t glb_size,
                  bool strip_root_xz,
                  BakedGltfCpu& out,
                  std::string* error_out,
                  float sample_fps) {
    out = BakedGltfCpu{};
    if (glb_bytes == nullptr || glb_size < 20u) {
        if (error_out != nullptr) *error_out = "GLB buffer too small";
        return false;
    }

    cgltf_options opts{};
    cgltf_data* data = nullptr;
    const cgltf_result pr = cgltf_parse(&opts, glb_bytes, glb_size, &data);
    if (pr != cgltf_result_success || data == nullptr) {
        if (error_out != nullptr) *error_out = "cgltf_parse failed";
        return false;
    }
    struct DataGuard {
        cgltf_data* ptr;
        ~DataGuard() { if (ptr != nullptr) cgltf_free(ptr); }
    } guard{data};

    if (cgltf_load_buffers(&opts, data, nullptr) != cgltf_result_success) {
        if (error_out != nullptr) *error_out = "cgltf_load_buffers failed";
        return false;
    }
    if (cgltf_validate(data) != cgltf_result_success) {
        if (error_out != nullptr) *error_out = "cgltf_validate failed";
        return false;
    }

    const uint32_t node_count = static_cast<uint32_t>(std::min<size_t>(data->nodes_count, kMaxNodesPerAsset));
    if (node_count == 0u) {
        if (error_out != nullptr) *error_out = "GLB has zero nodes";
        return false;
    }
    out.node_count = node_count;

    // 1. Extract node hierarchy and topological evaluation order (parents before children).
    std::vector<NodeRest> rest(node_count);
    int32_t root_bone_idx = -1;
    for (uint32_t i = 0; i < node_count; ++i) {
        const cgltf_node& cn = data->nodes[i];
        if (cn.parent != nullptr) {
            const ptrdiff_t pid = cn.parent - data->nodes;
            if (pid >= 0 && static_cast<uint32_t>(pid) < node_count) {
                rest[i].parent = static_cast<int32_t>(pid);
            }
        }
        if (cn.has_matrix) {
            rest[i].has_matrix = true;
            std::memcpy(rest[i].matrix.m, cn.matrix, sizeof(float) * 16u);
        } else {
            if (cn.has_translation) std::memcpy(rest[i].t, cn.translation, sizeof(float) * 3u);
            if (cn.has_rotation) std::memcpy(rest[i].r, cn.rotation, sizeof(float) * 4u);
            if (cn.has_scale) std::memcpy(rest[i].s, cn.scale, sizeof(float) * 3u);
        }
        if (cn.name != nullptr && std::strcmp(cn.name, "root") == 0) {
            root_bone_idx = static_cast<int32_t>(i);
        }
    }
    if (root_bone_idx < 0) {
        if (data->scenes_count > 0 && data->scenes[0].nodes_count > 0 && data->scenes[0].nodes[0] != nullptr) {
            const ptrdiff_t rid = data->scenes[0].nodes[0] - data->nodes;
            if (rid >= 0 && static_cast<uint32_t>(rid) < node_count) root_bone_idx = static_cast<int32_t>(rid);
        }
        if (root_bone_idx < 0) root_bone_idx = 0;
    }

    std::vector<uint32_t> node_order;
    node_order.reserve(node_count);
    std::vector<uint8_t> visited(node_count, 0u);
    auto visit_node = [&](auto&& self, uint32_t ni) -> void {
        if (ni >= node_count || visited[ni] != 0u) return;
        if (rest[ni].parent >= 0 && visited[static_cast<uint32_t>(rest[ni].parent)] == 0u) {
            self(self, static_cast<uint32_t>(rest[ni].parent));
        }
        visited[ni] = 1u;
        node_order.push_back(ni);
    };
    for (uint32_t i = 0; i < node_count; ++i) visit_node(visit_node, i);

    // Eye parts (lids, eyeballs, glints) squash/inflate in the "Blink" clip via translation/scale keys. They are replayed
    // by the per-ant procedural blink, so the same squash keys baked into "Idle" would blink every ant in unison.
    bool has_legacy_eyelid = false;
    for (uint32_t ni = 0; ni < node_count && ni < data->nodes_count; ++ni) {
        if (data->nodes[ni].name != nullptr && starts_with(lower_ascii(data->nodes[ni].name), "eyelid_")) {
            has_legacy_eyelid = true;
            break;
        }
    }
    std::vector<uint8_t> blink_node(node_count, 0u);
    if (!has_legacy_eyelid) {
        for (size_t ai = 0; ai < data->animations_count; ++ai) {
            const cgltf_animation& anim = data->animations[ai];
            if (anim.name == nullptr || lower_ascii(anim.name) != "blink") continue;
            for (size_t ci = 0; ci < anim.channels_count; ++ci) {
                const cgltf_animation_channel& ch = anim.channels[ci];
                if (ch.target_node == nullptr || ch.target_node->name == nullptr) continue;
                if (ch.target_path != cgltf_animation_path_type_translation &&
                    ch.target_path != cgltf_animation_path_type_scale) continue;
                const ptrdiff_t nid = ch.target_node - data->nodes;
                if (nid >= 0 && static_cast<uint32_t>(nid) < node_count &&
                    is_blink_lid_name(lower_ascii(ch.target_node->name))) {
                    blink_node[static_cast<size_t>(nid)] = 1u;
                }
            }
        }
    }
    std::vector<Mat4> base_world(node_count);
    for (uint32_t ni : node_order) {
        const Mat4 local = rest[ni].has_matrix ? rest[ni].matrix : mat4_from_trs(rest[ni].t, rest[ni].r, rest[ni].s);
        base_world[ni] = (rest[ni].parent >= 0) ? mat4_mul(base_world[static_cast<uint32_t>(rest[ni].parent)], local) : local;
    }

    // 1b. Register glTF skin joint slots (joint_world(t) * IBM_j) immediately after rigid node slots in pose_tex.
    struct SkinJointSlot {
        uint32_t joint_node{0};
        Mat4 ibm{{1.0f, 0.0f, 0.0f, 0.0f,
                  0.0f, 1.0f, 0.0f, 0.0f,
                  0.0f, 0.0f, 1.0f, 0.0f,
                  0.0f, 0.0f, 0.0f, 1.0f}};
    };
    std::vector<SkinJointSlot> skin_slots;
    std::vector<uint32_t> skin_base_slot(data->skins_count, 0u);
    for (size_t si = 0; si < data->skins_count; ++si) {
        const cgltf_skin& sk = data->skins[si];
        skin_base_slot[si] = node_count + static_cast<uint32_t>(skin_slots.size());
        for (size_t ji = 0; ji < sk.joints_count; ++ji) {
            SkinJointSlot slot{};
            if (sk.joints[ji] != nullptr) {
                const ptrdiff_t idx = sk.joints[ji] - data->nodes;
                if (idx >= 0 && static_cast<uint32_t>(idx) < node_count) {
                    slot.joint_node = static_cast<uint32_t>(idx);
                }
            }
            if (sk.inverse_bind_matrices != nullptr && ji < sk.inverse_bind_matrices->count) {
                cgltf_accessor_read_float(sk.inverse_bind_matrices, ji, slot.ibm.m, 16u);
            }
            skin_slots.push_back(slot);
        }
    }
    const uint32_t total_pose_slots = node_count + static_cast<uint32_t>(skin_slots.size());
    out.node_count = total_pose_slots;
    std::vector<Mat4> base_full_pose(total_pose_slots);
    for (uint32_t i = 0; i < node_count; ++i) base_full_pose[i] = base_world[i];
    for (size_t s = 0; s < skin_slots.size(); ++s) {
        base_full_pose[node_count + static_cast<uint32_t>(s)] =
            mat4_mul(base_world[skin_slots[s].joint_node], skin_slots[s].ibm);
    }

    // 2. Capture any embedded buffer_view images (standalone GLB fallback).
    std::vector<int32_t> img_embedded_idx(data->images_count, -1);
    std::vector<std::string> img_uri(data->images_count);
    for (size_t i = 0; i < data->images_count; ++i) {
        const cgltf_image& im = data->images[i];
        if (im.uri != nullptr && im.uri[0] != '\0') {
            img_uri[i] = im.uri;
        } else if (im.buffer_view != nullptr && im.buffer_view->buffer != nullptr && im.buffer_view->buffer->data != nullptr) {
            const auto* src = static_cast<const uint8_t*>(im.buffer_view->buffer->data) + im.buffer_view->offset;
            const size_t len = im.buffer_view->size;
            img_embedded_idx[i] = static_cast<int32_t>(out.embedded_pngs.size());
            out.embedded_pngs.emplace_back(src, src + len);
        }
    }

    // 3. Extract materials into std140 MaterialBlockUbo (up to 64 per GLB).
    struct MatInfo {
        uint8_t team_slot{0};
        bool is_blend{false};
        bool double_sided{false};
        bool is_fire_volume{false};
        bool is_spark_volume{false};
        bool is_spark_ember{false};
    };
    const uint32_t mat_count = static_cast<uint32_t>(std::min<size_t>(std::max<size_t>(1u, data->materials_count), kMaxMaterialsPerAsset));
    out.material_count = mat_count;
    std::vector<MatInfo> mat_infos(mat_count);

    auto resolve_img = [&](const cgltf_texture_view& tv, std::string& uri_out, int32_t& emb_out) {
        uri_out.clear();
        emb_out = -1;
        if (tv.texture == nullptr || tv.texture->image == nullptr) return;
        const ptrdiff_t idx = tv.texture->image - data->images;
        if (idx < 0 || static_cast<size_t>(idx) >= data->images_count) return;
        uri_out = img_uri[static_cast<size_t>(idx)];
        emb_out = img_embedded_idx[static_cast<size_t>(idx)];
    };

    bool is_anthill_model = false;
    bool has_spray_horn = false;
    for (size_t ni = 0; ni < data->nodes_count; ++ni) {
        if (data->nodes[ni].name != nullptr) {
            const std::string_view nn(data->nodes[ni].name);
            if (nn == "Spray horn") has_spray_horn = true;
            if (nn == "anthill" || nn == "item_greenhill" || nn == "item_redhill" ||
                nn == "item_bluehill" || nn == "item_blackhill") {
                is_anthill_model = true;
                break;
            }
        }
    }

    if (data->materials_count == 0u) {
        out.material_ubo.base_color[0][0] = 0.75f;
        out.material_ubo.base_color[0][1] = 0.78f;
        out.material_ubo.base_color[0][2] = 0.82f;
        out.material_ubo.base_color[0][3] = 1.0f;
        out.material_ubo.pbr[0][0] = 0.05f;
        out.material_ubo.pbr[0][1] = 0.50f;
        out.material_ubo.pbr[0][2] = 0.0f;
        out.material_ubo.pbr[0][3] = 0.0f;
    } else {
        for (uint32_t mi = 0; mi < mat_count; ++mi) {
            const cgltf_material& cm = data->materials[mi];
            MatInfo& info = mat_infos[mi];
            BakedMatTexRef& tref = out.material_tex_refs[mi];
            const std::string_view mname = cm.name != nullptr ? std::string_view(cm.name) : std::string_view{};
            if (mname == "item_jello_ruby") out.is_jello = true;
            if (mname == "item_fire_volume") info.is_fire_volume = true;
            info.is_spark_ember = mname == "spark_ember";
            if (mname == "item_spark_volume") info.is_spark_volume = true;

            float bc[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            float metallic = 0.05f;
            float roughness = 0.50f;
            if (cm.has_pbr_metallic_roughness) {
                std::memcpy(bc, cm.pbr_metallic_roughness.base_color_factor, sizeof(bc));
                metallic = cm.pbr_metallic_roughness.metallic_factor;
                roughness = cm.pbr_metallic_roughness.roughness_factor;
                resolve_img(cm.pbr_metallic_roughness.base_color_texture, tref.base_uri, tref.emb_base);
                resolve_img(cm.pbr_metallic_roughness.metallic_roughness_texture, tref.mr_uri, tref.emb_mr);
            }
            resolve_img(cm.normal_texture, tref.normal_uri, tref.emb_normal);
            const bool has_norm = !tref.normal_uri.empty() || tref.emb_normal >= 0;
            const float norm_scale = has_norm ? (cm.normal_texture.scale > 0.0f ? cm.normal_texture.scale : 1.0f) : 0.0f;

            info.team_slot = extract_team_slot(data, &cm, is_anthill_model);
            info.is_blend = (cm.alpha_mode == cgltf_alpha_mode_blend) || (bc[3] < 0.99f);
            info.double_sided = (cm.double_sided != 0) || info.is_blend;
            if (!info.is_blend && (mname == "glass_tinted" || mname == "glass_clear")) {
                bc[3] = (mname == "glass_tinted") ? 0.30f : 0.22f;
                info.is_blend = true;
                info.double_sided = true;
            }
            if (info.is_blend && !info.is_fire_volume && !info.is_spark_volume) {
                out.has_blend = true;
            }

            std::memcpy(out.material_ubo.base_color[mi], bc, sizeof(bc));
            out.material_ubo.pbr[mi][0] = metallic;
            out.material_ubo.pbr[mi][1] = roughness;
            out.material_ubo.pbr[mi][2] = norm_scale;
            out.material_ubo.pbr[mi][3] = classify_mat_kind(mname, metallic, roughness, has_norm);
            out.material_ubo.emissive[mi][0] = cm.emissive_factor[0];
            out.material_ubo.emissive[mi][1] = cm.emissive_factor[1];
            out.material_ubo.emissive[mi][2] = cm.emissive_factor[2];
            out.material_ubo.emissive[mi][3] = has_norm ? 1.0f : 0.0f;
        }
    }

    // 4. Collect primitives grouped strictly by render-state (is_blend, double_sided); textures resolve via 2D arrays.
    //    Volumetric fire/spark proxy volumes are harvested for emitter bounds instead of emitted as PBR meshes.
    using BatchKey = std::pair<bool, bool>;
    struct PrimRef {
        uint32_t node_idx;
        uint32_t mat_idx;
        const cgltf_primitive* prim;
        bool sunbeam;
        bool core;
    };
    std::map<BatchKey, std::vector<PrimRef>> grouped;

    float fmin[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float fmax[3] = {-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    bool has_fire_vol = false;
    float smin[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float smax[3] = {-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    bool has_spark_vol = false;

    auto accum_emitter_bounds = [&](uint32_t ni, const cgltf_primitive& prm, float emin[3], float emax[3], bool& flag) {
        const cgltf_accessor* acc_pos = nullptr;
        for (size_t ai = 0; ai < prm.attributes_count; ++ai) {
            if (prm.attributes[ai].type == cgltf_attribute_type_position) {
                acc_pos = prm.attributes[ai].data;
                break;
            }
        }
        if (acc_pos == nullptr || acc_pos->count == 0u) return;
        const Mat4& wm = base_world[ni];
        for (size_t v = 0; v < acc_pos->count; ++v) {
            float p3[3] = {0.0f, 0.0f, 0.0f};
            cgltf_accessor_read_float(acc_pos, v, p3, 3u);
            const float wx = wm.m[0] * p3[0] + wm.m[4] * p3[1] + wm.m[8] * p3[2] + wm.m[12];
            const float wy = wm.m[1] * p3[0] + wm.m[5] * p3[1] + wm.m[9] * p3[2] + wm.m[13];
            const float wz = wm.m[2] * p3[0] + wm.m[6] * p3[1] + wm.m[10] * p3[2] + wm.m[14];
            emin[0] = std::min(emin[0], wx); emax[0] = std::max(emax[0], wx);
            emin[1] = std::min(emin[1], wy); emax[1] = std::max(emax[1], wy);
            emin[2] = std::min(emin[2], wz); emax[2] = std::max(emax[2], wz);
            flag = true;
        }
    };

    for (uint32_t ni = 0; ni < node_count; ++ni) {
        const cgltf_node& cn = data->nodes[ni];
        if (cn.mesh == nullptr) continue;
        // Standalone StartFire previews use model-local FX. In gameplay only the
        // collector knows the target tile and whether it is visible through fog.
        const std::string_view node_name = cn.name != nullptr ? cn.name : "";
        // World-space effects replace the Fire Ant's fixed, ground-level foam meshes.
        if (node_name == "fire_sunbeam" || node_name == "fire_spark" ||
            (has_spray_horn && starts_with(node_name, "Foam ") && node_name.size() > 5u &&
             node_name[5] >= '0' && node_name[5] <= '9')) continue;
        for (size_t pi = 0; pi < cn.mesh->primitives_count; ++pi) {
            const cgltf_primitive& prm = cn.mesh->primitives[pi];
            if (prm.type != cgltf_primitive_type_triangles) continue;
            uint32_t mi = 0u;
            if (prm.material != nullptr && data->materials_count > 0u) {
                const ptrdiff_t diff = prm.material - data->materials;
                if (diff >= 0 && static_cast<uint32_t>(diff) < mat_count) mi = static_cast<uint32_t>(diff);
            }
            const MatInfo& minfo = mat_infos[mi];
            if (minfo.is_fire_volume) {
                accum_emitter_bounds(ni, prm, fmin, fmax, has_fire_vol);
                continue;
            }
            if (minfo.is_spark_volume || minfo.is_spark_ember) {
                accum_emitter_bounds(ni, prm, smin, smax, has_spark_vol);
            }
            if (minfo.is_spark_volume) {
                continue;
            }
            // Procedural Fire LODs share opaque materials with the body. Only override
            // their beam primitives. Imported solar materials can share kind 10 with sparks.
            const std::string_view name = prm.material && prm.material->name ? prm.material->name : "";
            // Skip glass-refraction dewdrop/meniscus proxy blobs on plants: OpenGL PBR has no screen-space
            // transmission, so they otherwise render as opaque white/grey bumps on flower petals (#358).
            if (name == "mat_dewdrop" || name == "item_dewdrop" || name == "macro_dewdrop" ||
                name == "mat_meniscus" || name == "item_meniscus") {
                continue;
            }
            // Fire Ant magnifying-glass sunbeam is emitted as a true world-space cone by the VFX collector
            // (#362); the baked mesh is short/crooked on facings and ramps, so drop it entirely.
            if ((cn.name && std::string_view(cn.name) == "fire_sunbeam") ||
                name == "solar veil" || name == "solar core") {
                continue;
            }
            const bool core = name == "eye_catchlight";
            const BatchKey key{minfo.is_blend, minfo.double_sided};
            grouped[key].push_back(PrimRef{ni, mi, &prm, false, core});
        }
    }

    if (has_fire_vol) {
        out.has_fire_emitter = true;
        for (int k = 0; k < 3; ++k) {
            out.fire_min[static_cast<size_t>(k)] = fmin[k];
            out.fire_max[static_cast<size_t>(k)] = fmax[k];
        }
    }
    if (has_spark_vol) {
        out.has_spark_emitter = true;
        for (int k = 0; k < 3; ++k) {
            out.spark_center[static_cast<size_t>(k)] = 0.5f * (smin[k] + smax[k]);
        }
        const float span = std::max({smax[0] - smin[0], smax[1] - smin[1], smax[2] - smin[2]});
        out.spark_radius = std::max(0.045f, span * 0.5f);
    }

    float bmin[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float bmax[3] = {-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    bool has_bounds = false;

    for (const auto& kv : grouped) {
        BakedBatch batch{};
        batch.is_blend = kv.first.first;
        batch.double_sided = kv.first.second;
        batch.first_index = static_cast<uint32_t>(out.indices.size());

        for (const PrimRef& ref : kv.second) {
            const cgltf_accessor* acc_pos = nullptr;
            const cgltf_accessor* acc_nrm = nullptr;
            const cgltf_accessor* acc_uv = nullptr;
            const cgltf_accessor* acc_col = nullptr;
            const cgltf_accessor* acc_joints = nullptr;
            const cgltf_accessor* acc_weights = nullptr;
            for (size_t ai = 0; ai < ref.prim->attributes_count; ++ai) {
                const cgltf_attribute& at = ref.prim->attributes[ai];
                if (at.type == cgltf_attribute_type_position) acc_pos = at.data;
                else if (at.type == cgltf_attribute_type_normal) acc_nrm = at.data;
                else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) acc_uv = at.data;
                else if (at.type == cgltf_attribute_type_color && at.index == 0) acc_col = at.data;
                else if (at.type == cgltf_attribute_type_joints && at.index == 0) acc_joints = at.data;
                else if (at.type == cgltf_attribute_type_weights && at.index == 0) acc_weights = at.data;
            }
            if (acc_pos == nullptr || acc_pos->count == 0u) continue;

            const cgltf_skin* node_skin = (ref.node_idx < data->nodes_count) ? data->nodes[ref.node_idx].skin : nullptr;
            uint32_t skin_base = 0u;
            bool is_skinned = false;
            if (node_skin != nullptr && node_skin->joints_count > 0u && acc_joints != nullptr && acc_weights != nullptr) {
                const ptrdiff_t sidx = node_skin - data->skins;
                if (sidx >= 0 && static_cast<size_t>(sidx) < skin_base_slot.size()) {
                    skin_base = skin_base_slot[static_cast<size_t>(sidx)];
                    is_skinned = true;
                }
            }

            const size_t v_base = out.vertices.size();
            const size_t i_base = out.indices.size();
            const size_t v_count = acc_pos->count;
            out.vertices.resize(v_base + v_count);

            const Mat4& wm = base_world[ref.node_idx];
            // Skip tiny collapsed effect nodes (scale ~0.0001 at rest) and conditional weather outfits
            // when computing visible base body bounds so ground alignment and framing never drift.
            const float sx_len = std::sqrt(wm.m[0] * wm.m[0] + wm.m[1] * wm.m[1] + wm.m[2] * wm.m[2]);

            const uint8_t team_slot = mat_infos[ref.mat_idx].team_slot;
            const char* node_nm = (ref.node_idx < data->nodes_count && data->nodes[ref.node_idx].name != nullptr)
                ? data->nodes[ref.node_idx].name : "";
            const std::string node_lower = lower_ascii(node_nm);
            const bool is_eyelid_node = starts_with(node_lower, "eyelid_") ||
                (ref.node_idx < node_count && blink_node[ref.node_idx] != 0u);
            bool is_winter_gear = starts_with(node_lower, "weather_winter_");
            bool is_rain_gear = starts_with(node_lower, "weather_rain_");
            // Issue #369: the animated `Move_face` node compensates its `Neck pivot` parent, so its own rest origin sits
            // near the FLOOR (y ~ 0..0.1) while the neck is ~0.5 above it. Tilting the head about the floor origin swung
            // the whole skull (and antennae) forward and tore it off the neck on S/SE/SW facings, so a `Move_face` head
            // tilts about its parent neck joint instead; explicit `head_pivot`/`head_root` nodes keep their own origin.
            auto head_pivot_of = [&](uint32_t head_node) -> std::array<float, 3> {
                uint32_t pivot_node = head_node;
                if (head_node < data->nodes_count && data->nodes[head_node].name != nullptr &&
                    lower_ascii(data->nodes[head_node].name) == "move_face" && rest[head_node].parent >= 0 &&
                    static_cast<uint32_t>(rest[head_node].parent) < node_count) {
                    pivot_node = static_cast<uint32_t>(rest[head_node].parent);
                }
                return {base_world[pivot_node].m[12], base_world[pivot_node].m[13], base_world[pivot_node].m[14]};
            };
            bool is_head_node = (node_lower == "move_face" || node_lower == "head_pivot" || node_lower == "head_root");
            if (is_head_node) {
                out.head_pivot = head_pivot_of(ref.node_idx);
            }
            auto check_head_ancestors = [&](uint32_t start_node) -> bool {
                int32_t cur = static_cast<int32_t>(start_node);
                for (uint32_t depth = 0u; cur >= 0 && depth < node_count; ++depth) {
                    const uint32_t up = static_cast<uint32_t>(cur);
                    if (up >= node_count) break;
                    if (up < data->nodes_count && data->nodes[up].name != nullptr) {
                        const std::string p_lower = lower_ascii(data->nodes[up].name);
                        if (p_lower == "move_face" || p_lower == "head_pivot" || p_lower == "head_root") {
                            out.head_pivot = head_pivot_of(up);
                            return true;
                        }
                    }
                    cur = rest[up].parent;
                }
                return false;
            };
            int32_t cur_parent = rest[ref.node_idx].parent;
            for (uint32_t depth = 0u;
                 cur_parent >= 0 && depth < node_count;
                 ++depth) {
                const uint32_t up = static_cast<uint32_t>(cur_parent);
                if (up >= node_count) break;
                if (up < data->nodes_count && data->nodes[up].name != nullptr) {
                    const std::string p_lower = lower_ascii(data->nodes[up].name);
                    if (starts_with(p_lower, "weather_winter_")) is_winter_gear = true;
                    else if (starts_with(p_lower, "weather_rain_")) is_rain_gear = true;
                    if (!is_head_node && (p_lower == "move_face" || p_lower == "head_pivot" || p_lower == "head_root")) {
                        is_head_node = true;
                        out.head_pivot = head_pivot_of(up);
                    }
                }
                cur_parent = rest[up].parent;
            }
            // For skinned head accessories sitting at root level (e.g. Thief's Tied mask / Folded top / Hem
            // skinned to Sash pin 0..4 under Move_face), inherit kRigidFlagHead from their skin joints!
            if (is_skinned && !is_head_node) {
                for (size_t ji = 0; ji < node_skin->joints_count; ++ji) {
                    if (node_skin->joints[ji] == nullptr) continue;
                    const ptrdiff_t jni = node_skin->joints[ji] - data->nodes;
                    if (jni >= 0 && static_cast<uint32_t>(jni) < node_count &&
                        check_head_ancestors(static_cast<uint32_t>(jni))) {
                        is_head_node = true;
                        break;
                    }
                }
            }
            const bool include_in_bounds = (is_skinned || sx_len > 0.01f) && !is_winter_gear && !is_rain_gear;
            // glTF POSITION bounds give a stable axis even when a beam is animated,
            // rotated or authored without UVs. The procedural shaft runs along +Y.
            size_t axis = 1u;
            float origin = 0.0f;
            float span = 0.456f;
            if (ref.sunbeam && acc_pos->has_min && acc_pos->has_max) {
                for (size_t k = 0u; k < 3u; ++k) {
                    if (acc_pos->max[k] - acc_pos->min[k] > acc_pos->max[axis] - acc_pos->min[axis]) axis = k;
                }
                origin = acc_pos->min[axis];
                span = std::max(1.0e-6f, acc_pos->max[axis] - origin);
            }
            const uint8_t flags = static_cast<uint8_t>(
                (ref.sunbeam ? kRigidFlagSunbeam : 0u) |
                (acc_uv != nullptr ? kRigidFlagHasUv : 0u) |
                (is_eyelid_node ? kRigidFlagEyelid : 0u) |
                (is_winter_gear ? kRigidFlagWeatherWinter : 0u) |
                (is_rain_gear ? kRigidFlagWeatherRain : 0u) |
                (is_head_node ? kRigidFlagHead : 0u) |
                (is_skinned ? kRigidFlagSkinned : 0u));
            for (size_t v = 0; v < v_count; ++v) {
                RigidVertex rv{};
                float p3[3] = {0.0f, 0.0f, 0.0f};
                cgltf_accessor_read_float(acc_pos, v, p3, 3u);
                rv.px = p3[0]; rv.py = p3[1]; rv.pz = p3[2];

                if (acc_nrm != nullptr) {
                    float n3[3] = {0.0f, 1.0f, 0.0f};
                    cgltf_accessor_read_float(acc_nrm, v, n3, 3u);
                    rv.nx = n3[0]; rv.ny = n3[1]; rv.nz = n3[2];
                }
                if (acc_uv != nullptr) {
                    float uv2[2] = {0.0f, 0.0f};
                    cgltf_accessor_read_float(acc_uv, v, uv2, 2u);
                    rv.u = uv2[0]; rv.v = uv2[1];
                }
                if (ref.sunbeam) {
                    rv.u = (p3[axis] - origin) / span;
                    rv.v = ref.core ? 1.0f : 0.0f;
                }
                if (acc_col != nullptr) {
                    float c4[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                    cgltf_accessor_read_float(acc_col, v, c4, 4u);
                    rv.cr = float_to_u8(c4[0]);
                    rv.cg = float_to_u8(c4[1]);
                    rv.cb = float_to_u8(c4[2]);
                    rv.ca = float_to_u8(c4[3]);
                }
                rv.node_idx = static_cast<uint8_t>(ref.node_idx);
                rv.team_slot = team_slot;
                rv.mat_idx = static_cast<uint8_t>(ref.mat_idx);
                rv.flags = flags;
                float sw[4] = {1.0f, 0.0f, 0.0f, 0.0f};
                uint16_t sj[4] = {static_cast<uint16_t>(ref.node_idx), 0u, 0u, 0u};
                if (is_skinned) {
                    cgltf_uint j4[4] = {0u, 0u, 0u, 0u};
                    cgltf_accessor_read_uint(acc_joints, v, j4, 4u);
                    cgltf_accessor_read_float(acc_weights, v, sw, 4u);
                    float wsum = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        sw[k] = std::max(0.0f, sw[k]);
                        wsum += sw[k];
                    }
                    if (wsum > 1e-6f) {
                        for (int k = 0; k < 4; ++k) sw[k] /= wsum;
                    } else {
                        sw[0] = 1.0f; sw[1] = sw[2] = sw[3] = 0.0f;
                    }
                    const uint32_t max_j = static_cast<uint32_t>(node_skin->joints_count - 1u);
                    int max_k = 0;
                    int qsum = 0;
                    int qw[4] = {0, 0, 0, 0};
                    for (int k = 0; k < 4; ++k) {
                        const uint32_t clamped_j = std::min<uint32_t>(static_cast<uint32_t>(j4[k]), max_j);
                        sj[k] = static_cast<uint16_t>(skin_base + clamped_j);
                        qw[k] = static_cast<int>(std::lround(sw[k] * 255.0f));
                        qsum += qw[k];
                        if (sw[k] > sw[max_k]) max_k = k;
                    }
                    qw[max_k] = std::clamp(qw[max_k] + (255 - qsum), 0, 255);
                    rv.j0 = sj[0]; rv.j1 = sj[1]; rv.j2 = sj[2]; rv.j3 = sj[3];
                    rv.w0 = static_cast<uint8_t>(qw[0]);
                    rv.w1 = static_cast<uint8_t>(qw[1]);
                    rv.w2 = static_cast<uint8_t>(qw[2]);
                    rv.w3 = static_cast<uint8_t>(qw[3]);
                } else {
                    rv.j0 = static_cast<uint16_t>(ref.node_idx);
                    rv.j1 = rv.j2 = rv.j3 = 0u;
                    rv.w0 = 255u; rv.w1 = rv.w2 = rv.w3 = 0u;
                }
                out.vertices[v_base + v] = rv;

                if (include_in_bounds) {
                    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
                    if (is_skinned) {
                        for (int k = 0; k < 4; ++k) {
                            if (sw[k] <= 1e-6f) continue;
                            const Mat4& jm = base_full_pose[sj[k]];
                            wx += sw[k] * (jm.m[0] * p3[0] + jm.m[4] * p3[1] + jm.m[8] * p3[2] + jm.m[12]);
                            wy += sw[k] * (jm.m[1] * p3[0] + jm.m[5] * p3[1] + jm.m[9] * p3[2] + jm.m[13]);
                            wz += sw[k] * (jm.m[2] * p3[0] + jm.m[6] * p3[1] + jm.m[10] * p3[2] + jm.m[14]);
                        }
                    } else {
                        wx = wm.m[0] * p3[0] + wm.m[4] * p3[1] + wm.m[8] * p3[2] + wm.m[12];
                        wy = wm.m[1] * p3[0] + wm.m[5] * p3[1] + wm.m[9] * p3[2] + wm.m[13];
                        wz = wm.m[2] * p3[0] + wm.m[6] * p3[1] + wm.m[10] * p3[2] + wm.m[14];
                    }
                    bmin[0] = std::min(bmin[0], wx); bmax[0] = std::max(bmax[0], wx);
                    bmin[1] = std::min(bmin[1], wy); bmax[1] = std::max(bmax[1], wy);
                    bmin[2] = std::min(bmin[2], wz); bmax[2] = std::max(bmax[2], wz);
                    has_bounds = true;
                }
            }

            if (ref.prim->indices != nullptr) {
                const size_t ic = ref.prim->indices->count;
                out.indices.reserve(out.indices.size() + ic);
                for (size_t k = 0; k < ic; ++k) {
                    const cgltf_size idx = cgltf_accessor_read_index(ref.prim->indices, k);
                    if (idx < v_count) out.indices.push_back(static_cast<uint32_t>(v_base + idx));
                }
            } else {
                out.indices.reserve(out.indices.size() + v_count);
                for (size_t k = 0; k < v_count; ++k) {
                    out.indices.push_back(static_cast<uint32_t>(v_base + k));
                }
            }

            if (acc_nrm == nullptr) {
                compute_fallback_normals(out.vertices, out.indices, v_base, i_base);
            }
        }

        batch.index_count = static_cast<uint32_t>(out.indices.size()) - batch.first_index;
        if (batch.index_count > 0u) out.batches.push_back(std::move(batch));
    }

    if (out.vertices.empty() || out.indices.empty()) {
        if (error_out != nullptr) *error_out = "GLB produced zero renderable triangles";
        return false;
    }

    if (has_bounds) {
        for (int k = 0; k < 3; ++k) {
            out.bbox_min[static_cast<size_t>(k)] = bmin[k];
            out.bbox_max[static_cast<size_t>(k)] = bmax[k];
            out.size[static_cast<size_t>(k)] = std::max(0.001f, bmax[k] - bmin[k]);
        }
    }

    // 5. Pre-extract animation clips and bake row 0 (rest pose) + all clips into RGBA32F pose texture.
    const float fps = std::clamp(sample_fps, 10.0f, 60.0f);
    struct PreparedClip {
        BakedClip meta;
        std::vector<ChannelSample> channels;
        bool synthetic{false};
    };
    std::vector<PreparedClip> prepared;
    prepared.reserve(data->animations_count);
    constexpr uint32_t kMaxTotalPoseRows = 4096u;
    uint32_t total_rows = 1u;  // Row 0 = rest pose

    for (size_t ai = 0; ai < data->animations_count; ++ai) {
        const cgltf_animation& anim = data->animations[ai];
        PreparedClip pc{};
        pc.meta.name = (anim.name != nullptr && anim.name[0] != '\0') ? anim.name : ("clip_" + std::to_string(ai));
        pc.meta.key_lower = lower_ascii(pc.meta.name);
        pc.meta.sample_fps = fps;

        float max_t = 0.0f;
        for (size_t ci = 0; ci < anim.channels_count; ++ci) {
            const cgltf_animation_channel& ch = anim.channels[ci];
            if (ch.target_node == nullptr || ch.sampler == nullptr ||
                ch.sampler->input == nullptr || ch.sampler->output == nullptr) {
                continue;
            }
            if (ch.target_path != cgltf_animation_path_type_translation &&
                ch.target_path != cgltf_animation_path_type_rotation &&
                ch.target_path != cgltf_animation_path_type_scale) {
                continue;
            }
            const ptrdiff_t nid = ch.target_node - data->nodes;
            if (nid < 0 || static_cast<uint32_t>(nid) >= node_count) continue;

            const size_t key_count = ch.sampler->input->count;
            if (key_count == 0u) continue;
            const size_t dim = (ch.target_path == cgltf_animation_path_type_rotation) ? 4u : 3u;
            const bool cubic = (ch.sampler->interpolation == cgltf_interpolation_type_cubic_spline);
            const size_t out_count = ch.sampler->output->count;
            if ((cubic && key_count > (std::numeric_limits<size_t>::max() / 3u)) ||
                out_count < (cubic ? (key_count * 3u) : key_count) ||
                out_count > (std::numeric_limits<size_t>::max() / dim)) {
                continue;
            }
            ChannelSample cs{};
            cs.node_idx = static_cast<uint32_t>(nid);
            cs.path = ch.target_path;
            cs.interp = ch.sampler->interpolation;
            cs.times.resize(key_count);
            for (size_t k = 0; k < key_count; ++k) {
                cgltf_accessor_read_float(ch.sampler->input, k, &cs.times[k], 1u);
            }
            if (std::isfinite(cs.times.back()) && cs.times.back() > max_t) {
                max_t = cs.times.back();
            }

            cs.values.resize(out_count * dim, 0.0f);
            for (size_t k = 0; k < out_count; ++k) {
                cgltf_accessor_read_float(ch.sampler->output, k, cs.values.data() + k * dim, dim);
            }
            if (pc.meta.key_lower == "idle" && blink_node[static_cast<size_t>(nid)] != 0u &&
                cs.path != cgltf_animation_path_type_rotation) {
                // Drop the baked eye squash (scale -> ~0 / compensating translation) so Idle never blinks on its own.
                bool squash = false;
                for (const float v : cs.values) {
                    if ((cs.path == cgltf_animation_path_type_scale && v < 0.05f) ||
                        (cs.path == cgltf_animation_path_type_translation && std::fabs(v) > 0.3f)) {
                        squash = true;
                        break;
                    }
                }
                if (squash) continue;
            }
            if (pc.meta.key_lower == "blink" && cs.path == cgltf_animation_path_type_rotation) {
                const char* tnm = (ch.target_node->name != nullptr) ? ch.target_node->name : "";
                if (starts_with(lower_ascii(tnm), "eyelid_")) {
                    const bool cubic_k = (cs.interp == cgltf_interpolation_type_cubic_spline);
                    for (size_t k = 0; k < key_count; ++k) {
                        const size_t ko = (cubic_k ? (k * 3u + 1u) : k) * 4u;
                        if (ko + 3u < cs.values.size()) {
                            const float qx = std::fabs(cs.values[ko + 0u]);
                            const float qw = std::fabs(cs.values[ko + 3u]);
                            const float ang = 2.0f * std::atan2(qx, std::max(qw, 1e-6f));
                            if (ang > out.eyelid_closed_angle) out.eyelid_closed_angle = ang;
                        }
                    }
                }
            }
            pc.channels.push_back(std::move(cs));
        }

        if (pc.channels.empty()) continue;
        pc.meta.duration = std::isfinite(max_t) && max_t > 0.0f ? max_t : 0.0f;
        uint32_t frames = 2u;
        if (pc.meta.duration > 1e-4f && std::isfinite(fps) && fps > 0.0f) {
            const double raw_frames = std::ceil(static_cast<double>(pc.meta.duration) * static_cast<double>(fps)) + 1.0;
            const double clamped = std::clamp(raw_frames, 2.0, 128.0);
            frames = static_cast<uint32_t>(clamped);
        }
        if (frames > kMaxTotalPoseRows - total_rows) {
            if (error_out != nullptr) *error_out = "glTF animation pose table exceeds row limit";
            return false;
        }
        pc.meta.start_row = total_rows;
        pc.meta.frame_count = frames;
        total_rows += frames;
        prepared.push_back(std::move(pc));
    }

    FallRig rig;
    if (!prepared.empty() && std::any_of(data->nodes, data->nodes + node_count, [](const cgltf_node& node) {
            const std::string_view name = node.name ? node.name : "";
            return name == "upper_body" || name == "Move_body";
        })) {
        rig.prepare(*data, base_world, out);
        if (rig.nodes.count("arm_left") || rig.nodes.count("shoulder left")) {
            auto append = [&](const char* key, float duration) {
                for (const auto& existing : prepared)
                    if (existing.meta.key_lower == key) return;
                PreparedClip pc{};
                pc.synthetic = true;
                pc.meta.name = pc.meta.key_lower = key;
                pc.meta.sample_fps = fps;
                pc.meta.duration = duration;
                pc.meta.frame_count = 1u + static_cast<uint32_t>(std::ceil(duration * fps));
                if (pc.meta.frame_count > kMaxTotalPoseRows - total_rows) return;
                pc.meta.start_row = total_rows;
                total_rows += pc.meta.frame_count;
                prepared.push_back(std::move(pc));
            };
            append("fall", 0.40f);
            append("splat", 0.30f);
        }
    }

    // Capture the open -> fully-closed local pose of every translation/scale-driven eyelid in the "Blink" clip so the
    // GPU can replay it per ant (irregular human-like timing) on top of whatever body clip is playing.
    for (const PreparedClip& pc : prepared) {
        if (pc.meta.key_lower != "blink") continue;
        for (uint32_t ni = 0; ni < node_count && out.eyelid_blinks.size() < kMaxEyelidBlinks; ++ni) {
            if (blink_node[ni] == 0u) continue;
            std::vector<const ChannelSample*> chans;
            std::vector<float> key_times;
            for (const ChannelSample& cs : pc.channels) {
                if (cs.node_idx != ni) continue;
                chans.push_back(&cs);
                key_times.insert(key_times.end(), cs.times.begin(), cs.times.end());
            }
            if (chans.empty() || key_times.empty()) continue;
            struct Trs { float t[3]; float r[4]; float s[3]; };
            auto eval = [&](float time_s) noexcept {
                Trs v{};
                std::memcpy(v.t, rest[ni].t, sizeof(v.t));
                std::memcpy(v.r, rest[ni].r, sizeof(v.r));
                std::memcpy(v.s, rest[ni].s, sizeof(v.s));
                for (const ChannelSample* cs : chans) {
                    float tmp[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                    sample_channel_at(*cs, time_s, tmp);
                    if (cs->path == cgltf_animation_path_type_translation) std::memcpy(v.t, tmp, sizeof(v.t));
                    else if (cs->path == cgltf_animation_path_type_rotation) std::memcpy(v.r, tmp, sizeof(v.r));
                    else if (cs->path == cgltf_animation_path_type_scale) std::memcpy(v.s, tmp, sizeof(v.s));
                }
                return v;
            };
            const float t_open = *std::min_element(key_times.begin(), key_times.end());
            const Trs open = eval(t_open);
            Trs closed = open;
            float best = 1e-4f;
            for (const float kt : key_times) {
                const Trs cand = eval(kt);
                float dev = 0.0f;
                for (int k = 0; k < 3; ++k) {
                    dev += std::fabs(cand.t[k] - open.t[k]) + std::fabs(cand.s[k] - open.s[k]);
                }
                dev += 1.0f - std::fabs(cand.r[0] * open.r[0] + cand.r[1] * open.r[1] + cand.r[2] * open.r[2] + cand.r[3] * open.r[3]);
                if (dev > best) { best = dev; closed = cand; }
            }
            if (best <= 1e-4f) continue;
            EyelidBlink lid{};
            lid.node = static_cast<int32_t>(ni);
            lid.parent = rest[ni].parent;
            const Mat4 mo = mat4_from_trs(open.t, open.r, open.s);
            const Mat4 mc = mat4_from_trs(closed.t, closed.r, closed.s);
            for (size_t row = 0; row < 3u; ++row) {
                for (size_t col = 0; col < 4u; ++col) {
                    lid.open[row * 4u + col] = mo.m[col * 4u + row];
                    lid.closed[row * 4u + col] = mc.m[col * 4u + row];
                }
            }
            out.eyelid_blinks.push_back(lid);
        }
        break;
    }

    if (prepared.empty()) {
        // Static rest-pose asset: pre-bake base_world[node_idx] (or blended skin rest pose) directly into vertex
        // positions and cofactor-transformed normals so GPU shaders skip all pose texelFetch + 3x3 cofactor math!
        for (RigidVertex& rv : out.vertices) {
            Mat4 wm{};
            if ((rv.flags & kRigidFlagSkinned) != 0u) {
                std::memset(wm.m, 0, sizeof(wm.m));
                const uint16_t js[4] = {rv.j0, rv.j1, rv.j2, rv.j3};
                const float ws[4] = {
                    static_cast<float>(rv.w0) / 255.0f, static_cast<float>(rv.w1) / 255.0f,
                    static_cast<float>(rv.w2) / 255.0f, static_cast<float>(rv.w3) / 255.0f
                };
                for (int k = 0; k < 4; ++k) {
                    if (ws[k] <= 1e-6f) continue;
                    const Mat4& jm = base_full_pose[std::min<uint32_t>(js[k], total_pose_slots - 1u)];
                    for (int c = 0; c < 16; ++c) wm.m[c] += ws[k] * jm.m[c];
                }
                rv.flags = static_cast<uint8_t>(rv.flags & ~kRigidFlagSkinned);
            } else {
                wm = base_world[std::min<uint32_t>(rv.node_idx, node_count - 1u)];
            }
            const float px = rv.px, py = rv.py, pz = rv.pz;
            rv.px = wm.m[0] * px + wm.m[4] * py + wm.m[8] * pz + wm.m[12];
            rv.py = wm.m[1] * px + wm.m[5] * py + wm.m[9] * pz + wm.m[13];
            rv.pz = wm.m[2] * px + wm.m[6] * py + wm.m[10] * pz + wm.m[14];

            const float c0x = wm.m[0], c0y = wm.m[1], c0z = wm.m[2];
            const float c1x = wm.m[4], c1y = wm.m[5], c1z = wm.m[6];
            const float c2x = wm.m[8], c2y = wm.m[9], c2z = wm.m[10];
            const float n0x = c1y * c2z - c1z * c2y;
            const float n0y = c1z * c2x - c1x * c2z;
            const float n0z = c1x * c2y - c1y * c2x;
            const float n1x = c2y * c0z - c2z * c0y;
            const float n1y = c2z * c0x - c2x * c0z;
            const float n1z = c2x * c0y - c2y * c0x;
            const float n2x = c0y * c1z - c0z * c1y;
            const float n2y = c0z * c1x - c0x * c1z;
            const float n2z = c0x * c1y - c0y * c1x;
            const float det = c0x * n0x + c0y * n0y + c0z * n0z;
            if (std::fabs(det) > 1e-10f) {
                const float sgn = (det < 0.0f) ? -1.0f : 1.0f;
                const float nx = (n0x * rv.nx + n1x * rv.ny + n2x * rv.nz) * sgn;
                const float ny = (n0y * rv.nx + n1y * rv.ny + n2y * rv.nz) * sgn;
                const float nz = (n0z * rv.nx + n1z * rv.ny + n2z * rv.nz) * sgn;
                const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len > 1e-6f) {
                    rv.nx = nx / len;
                    rv.ny = ny / len;
                    rv.nz = nz / len;
                }
            }
            rv.node_idx = 0u;
        }
        out.pose_rows = 0u;
        out.pose_rgba32f.clear();
        return true;
    }

    out.pose_rows = total_rows;
    out.pose_rgba32f.resize(static_cast<size_t>(total_pose_slots) * 3u * static_cast<size_t>(total_rows) * 4u, 0.0f);
    write_pose_row(out.pose_rgba32f, 0u, total_pose_slots, base_full_pose);

    struct NodeTrs {
        float t[3];
        float r[4];
        float s[3];
        bool overridden;
    };
    std::vector<NodeTrs> frame_trs(node_count);
    std::vector<Mat4> frame_world(node_count);
    std::vector<Mat4> frame_full_pose(total_pose_slots);

    auto store_frame = [&](uint32_t row) {
        for (uint32_t ni = 0; ni < node_count; ++ni) frame_full_pose[ni] = frame_world[ni];
        for (size_t s = 0; s < skin_slots.size(); ++s) {
            frame_full_pose[node_count + static_cast<uint32_t>(s)] =
                mat4_mul(frame_world[skin_slots[s].joint_node], skin_slots[s].ibm);
        }
        write_pose_row(out.pose_rgba32f, row, total_pose_slots, frame_full_pose);
    };

    for (const PreparedClip& pc : prepared) {
        out.clips.push_back(pc.meta);
        const uint32_t frames = pc.meta.frame_count;
        for (uint32_t fi = 0; fi < frames; ++fi) {
            const float u = (frames > 1u) ? (static_cast<float>(fi) / static_cast<float>(frames - 1u)) : 0.0f;
            if (pc.synthetic) {
                rig.pose(u, pc.meta.key_lower == "splat", out.bbox_min[1], rest, node_order, base_world, frame_world);
                store_frame(pc.meta.start_row + fi);
                continue;
            }
            const float sample_t = u * pc.meta.duration;

            for (uint32_t ni = 0; ni < node_count; ++ni) {
                std::memcpy(frame_trs[ni].t, rest[ni].t, sizeof(float) * 3u);
                std::memcpy(frame_trs[ni].r, rest[ni].r, sizeof(float) * 4u);
                std::memcpy(frame_trs[ni].s, rest[ni].s, sizeof(float) * 3u);
                frame_trs[ni].overridden = false;
            }
            for (const ChannelSample& cs : pc.channels) {
                float val[4] = {};
                sample_channel_at(cs, sample_t, val);
                NodeTrs& nt = frame_trs[cs.node_idx];
                nt.overridden = true;
                if (cs.path == cgltf_animation_path_type_translation) {
                    nt.t[0] = val[0];
                    nt.t[1] = val[1];
                    nt.t[2] = val[2];
                } else if (cs.path == cgltf_animation_path_type_rotation) {
                    nt.r[0] = val[0];
                    nt.r[1] = val[1];
                    nt.r[2] = val[2];
                    nt.r[3] = val[3];
                } else if (cs.path == cgltf_animation_path_type_scale) {
                    nt.s[0] = val[0];
                    nt.s[1] = val[1];
                    nt.s[2] = val[2];
                }
            }
            if (strip_root_xz && root_bone_idx >= 0) {
                // Preserve vertical Y jump/bounce and tumble rotation, strip horizontal XZ drift.
                NodeTrs& rt = frame_trs[static_cast<uint32_t>(root_bone_idx)];
                rt.t[0] = rest[static_cast<uint32_t>(root_bone_idx)].t[0];
                rt.t[2] = rest[static_cast<uint32_t>(root_bone_idx)].t[2];
            }
            for (uint32_t ni : node_order) {
                const Mat4 local = (!frame_trs[ni].overridden && rest[ni].has_matrix)
                    ? rest[ni].matrix
                    : mat4_from_trs(frame_trs[ni].t, frame_trs[ni].r, frame_trs[ni].s);
                frame_world[ni] = (rest[ni].parent >= 0)
                    ? mat4_mul(frame_world[static_cast<uint32_t>(rest[ni].parent)], local)
                    : local;
            }
            store_frame(pc.meta.start_row + fi);
        }
    }

    return true;
}

}  // namespace ants::app::render3d
