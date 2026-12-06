#include "ants_app/render3d/death_skull_3d.hpp"

#include "ants_sim/effect_specs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace ants::app::render3d {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kClipFps = 30.0f;

inline float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

inline float smooth01(float v) noexcept {
    const float c = clamp01(v);
    return c * c * (3.0f - 2.0f * c);
}

inline float lerpf(float a, float b, float u) noexcept {
    return a + (b - a) * u;
}

struct Vec3 {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
};

inline Vec3 operator+(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }

inline Vec3 cross3(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline Vec3 normalize3(Vec3 v) noexcept {
    const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-6f) return {0.0f, 1.0f, 0.0f};
    const float inv = 1.0f / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline Vec3 rot_x(Vec3 v, float rad) noexcept {
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {v.x, v.y * c - v.z * s, v.y * s + v.z * c};
}

inline Vec3 rot_y(Vec3 v, float rad) noexcept {
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}

inline Vec3 rot_z(Vec3 v, float rad) noexcept {
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    return {v.x * c - v.y * s, v.x * s + v.y * c, v.z};
}

// Applies exact glTF rotate_xyz(rx, ry, rz) = Rz * Ry * Rx (matches mesh_core.py / gameplay_clips.py).
inline Vec3 rotate_xyz(Vec3 v, Vec3 e) noexcept {
    return rot_z(rot_y(rot_x(v, e.x), e.y), e.z);
}

// Row-major 3x4 affine matrix: p' = M * p + t.
struct Mat3x4 {
    float m[12]{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f
    };
};

// Builds TRS matrix using exact R = Rz * Ry * Rx (X first, then Y, then Z) to match gameplay_clips.py 1:1.
Mat3x4 make_trs_xyz(Vec3 t, float rx, float ry, float rz, float scale) noexcept {
    const float s = std::max(scale, kAntSkeletonMinSafeScale);
    const float cx = std::cos(rx), sx = std::sin(rx);
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cz = std::cos(rz), sz = std::sin(rz);

    // Ry * Rx:
    const float b00 = cy,       b01 = sy * sx,  b02 = sy * cx;
    const float b10 = 0.0f,     b11 = cx,       b12 = -sx;
    const float b20 = -sy,      b21 = cy * sx,  b22 = cy * cx;

    // Rz * (Ry * Rx):
    Mat3x4 out{};
    out.m[0]  = (cz * b00 - sz * b10) * s;
    out.m[1]  = (cz * b01 - sz * b11) * s;
    out.m[2]  = (cz * b02 - sz * b12) * s;
    out.m[3]  = t.x;

    out.m[4]  = (sz * b00 + cz * b10) * s;
    out.m[5]  = (sz * b01 + cz * b11) * s;
    out.m[6]  = (sz * b02 + cz * b12) * s;
    out.m[7]  = t.y;

    out.m[8]  = b20 * s;
    out.m[9]  = b21 * s;
    out.m[10] = b22 * s;
    out.m[11] = t.z;
    return out;
}

Mat3x4 mul_mat3x4(const Mat3x4& a, const Mat3x4& b) noexcept {
    Mat3x4 r{};
    for (int row = 0; row < 3; ++row) {
        const float* ar = &a.m[row * 4];
        for (int col = 0; col < 3; ++col) {
            r.m[row * 4 + col] =
                ar[0] * b.m[0 + col] +
                ar[1] * b.m[4 + col] +
                ar[2] * b.m[8 + col];
        }
        r.m[row * 4 + 3] =
            ar[0] * b.m[3] +
            ar[1] * b.m[7] +
            ar[2] * b.m[11] +
            ar[3];
    }
    return r;
}

inline Vec3 xform_point(const Mat3x4& m, Vec3 p) noexcept {
    return {
        m.m[0] * p.x + m.m[1] * p.y + m.m[2] * p.z + m.m[3],
        m.m[4] * p.x + m.m[5] * p.y + m.m[6] * p.z + m.m[7],
        m.m[8] * p.x + m.m[9] * p.y + m.m[10] * p.z + m.m[11]
    };
}

struct SkeletonAnchors {
    Vec3 head{};
    Vec3 jaw_rel{};
    Vec3 thorax{};
    Vec3 gaster{};
    std::array<Vec3, 6> limb{};  // 0:ArmL, 1:ArmR, 2:MidL, 3:MidR, 4:RearL, 5:RearR
    float com_y{0.43f};
};

SkeletonAnchors make_anchors(bool is_combat) noexcept {
    SkeletonAnchors a{};
    if (is_combat) {
        a.head    = {0.0f, 0.80f, 0.11f};
        a.jaw_rel = {0.0f, -0.115f, 0.068f};
        a.thorax  = {0.0f, 0.50f, -0.02f};
        a.gaster  = {0.0f, 0.25f, -0.12f};
        a.limb[0] = {+0.275f, 0.625f, -0.010f};  // Arm L
        a.limb[1] = {-0.275f, 0.625f, -0.010f};  // Arm R
        a.limb[2] = {+0.145f, 0.285f, +0.025f};  // Mid Leg L
        a.limb[3] = {-0.145f, 0.285f, +0.025f};  // Mid Leg R
        a.limb[4] = {+0.135f, 0.265f, -0.055f};  // Rear Leg L
        a.limb[5] = {-0.135f, 0.265f, -0.055f};  // Rear Leg R
        a.com_y   = 0.40f;
    } else {
        a.head    = {0.0f, 0.70f, 0.03f};
        a.jaw_rel = {0.0f, -0.105f, 0.058f};
        a.thorax  = {0.0f, 0.39f, -0.01f};
        a.gaster  = {0.0f, 0.26f, -0.09f};
        a.limb[0] = {+0.092f, 0.460f, +0.012f};  // Arm L
        a.limb[1] = {-0.092f, 0.460f, +0.012f};  // Arm R
        a.limb[2] = {+0.074f, 0.295f, +0.015f};  // Mid Leg L
        a.limb[3] = {-0.074f, 0.295f, +0.015f};  // Mid Leg R
        a.limb[4] = {+0.070f, 0.275f, -0.045f};  // Rear Leg L
        a.limb[5] = {-0.070f, 0.275f, -0.045f};  // Rear Leg R
        a.com_y   = 0.43f;
    }
    return a;
}

class MeshBuilder {
public:
    explicit MeshBuilder(BakedGltfCpu& cpu) : cpu_(cpu) {}

    /// Adds a smooth ellipsoid rotated by (rx, ry, rz) in local node space.
    void add_ellipsoid(Vec3 center, Vec3 radii, Vec3 rot_rad,
                       uint8_t node_idx, uint8_t mat_idx,
                       int seg_u, int seg_v) {
        const uint32_t base = static_cast<uint32_t>(cpu_.vertices.size());
        for (int iv = 0; iv <= seg_v; ++iv) {
            const float phi = -0.5f * kPi + kPi * (static_cast<float>(iv) / static_cast<float>(seg_v));
            const float cphi = std::cos(phi);
            const float sphi = std::sin(phi);
            for (int iu = 0; iu <= seg_u; ++iu) {
                const float th = kTwoPi * (static_cast<float>(iu) / static_cast<float>(seg_u));
                const float cth = std::cos(th);
                const float sth = std::sin(th);
                Vec3 local{radii.x * cphi * cth, radii.y * sphi, radii.z * cphi * sth};
                Vec3 nrm{
                    cphi * cth / std::max(radii.x, 1e-4f),
                    sphi / std::max(radii.y, 1e-4f),
                    cphi * sth / std::max(radii.z, 1e-4f)
                };
                local = rotate_xyz(local, rot_rad);
                nrm = normalize3(rotate_xyz(nrm, rot_rad));
                push_vertex(center + local, nrm, node_idx, mat_idx);
            }
        }
        const uint32_t stride = static_cast<uint32_t>(seg_u + 1);
        for (int iv = 0; iv < seg_v; ++iv) {
            for (int iu = 0; iu < seg_u; ++iu) {
                const uint32_t a = base + static_cast<uint32_t>(iv) * stride + static_cast<uint32_t>(iu);
                const uint32_t b = a + 1u;
                const uint32_t c = a + stride;
                const uint32_t d = c + 1u;
                cpu_.indices.push_back(a); cpu_.indices.push_back(c); cpu_.indices.push_back(b);
                cpu_.indices.push_back(b); cpu_.indices.push_back(c); cpu_.indices.push_back(d);
            }
        }
    }

    /// Adds a sculpted rounded ant cranium dome with stylized cheeks and smooth recomputed normals.
    void add_ant_cranium(Vec3 radii, bool is_combat, uint8_t node_idx, uint8_t mat_idx,
                         int seg_u, int seg_v) {
        const uint32_t base = static_cast<uint32_t>(cpu_.vertices.size());
        const uint32_t stride = static_cast<uint32_t>(seg_u + 1);

        for (int iv = 0; iv <= seg_v; ++iv) {
            const float phi = -0.5f * kPi + kPi * (static_cast<float>(iv) / static_cast<float>(seg_v));
            const float cphi = std::cos(phi);
            const float sphi = std::sin(phi);
            for (int iu = 0; iu <= seg_u; ++iu) {
                const float th = kTwoPi * (static_cast<float>(iu) / static_cast<float>(seg_u));
                const float sx = cphi * std::cos(th);
                const float sy = sphi;
                const float sz = cphi * std::sin(th);

                float px = sx * radii.x;
                float py = sy * radii.y;
                float pz = sz * radii.z;

                // Stylized broad heart/oval upper ant cranium tapering cleanly to lower jaw
                const float upper_full = smooth01((sy - 0.04f) / 0.65f);
                px *= 1.0f + (is_combat ? 0.08f : 0.06f) * upper_full;

                const float lower_taper = smooth01((-sy - 0.22f) / 0.72f);
                px *= 1.0f - (is_combat ? 0.22f : 0.30f) * lower_taper;
                pz *= 1.0f - 0.14f * lower_taper;

                // Subtle cheek/zygomatic flare just below eye level
                const float cheek = (1.0f - smooth01(std::fabs(sy + 0.14f) / 0.38f)) *
                                    smooth01((std::fabs(sx) - 0.50f) / 0.42f) *
                                    smooth01((sz + 0.10f) / 0.75f);
                px += (sx >= 0.0f ? 1.0f : -1.0f) * (is_combat ? 0.018f : 0.012f) * cheek;

                // Gentle forehead ridge above eye sockets
                const float brow = (1.0f - smooth01(std::fabs(sy - 0.24f) / 0.30f)) *
                                   smooth01((sz - 0.42f) / 0.50f);
                pz += (is_combat ? 0.026f : 0.014f) * brow;

                push_vertex({px, py, pz}, {sx, sy, sz}, node_idx, mat_idx);
            }
        }

        const uint32_t idx_start = static_cast<uint32_t>(cpu_.indices.size());
        for (int iv = 0; iv < seg_v; ++iv) {
            for (int iu = 0; iu < seg_u; ++iu) {
                const uint32_t a = base + static_cast<uint32_t>(iv) * stride + static_cast<uint32_t>(iu);
                const uint32_t b = a + 1u;
                const uint32_t c = a + stride;
                const uint32_t d = c + 1u;
                cpu_.indices.push_back(a); cpu_.indices.push_back(c); cpu_.indices.push_back(b);
                cpu_.indices.push_back(b); cpu_.indices.push_back(c); cpu_.indices.push_back(d);
            }
        }
        recompute_smooth_normals(base, static_cast<uint32_t>(cpu_.vertices.size()), idx_start,
                                 static_cast<uint32_t>(cpu_.indices.size()), stride, seg_u, seg_v);
    }

    /// Adds a tapered cylindrical bone segment from `a` to `b` with strictly outward CCW winding.
    void add_tapered_tube(Vec3 a, Vec3 b, float rad_a, float rad_b,
                          uint8_t node_idx, uint8_t mat_idx, int sides) {
        const Vec3 d = b - a;
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (len < 1e-5f) return;
        const Vec3 f = d * (1.0f / len);
        const Vec3 up_ref = (std::fabs(f.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        const Vec3 r = normalize3(cross3(up_ref, f));
        const Vec3 u = normalize3(cross3(f, r));  // (r, u, f) right-handed: u x f = +r

        const uint32_t base = static_cast<uint32_t>(cpu_.vertices.size());
        for (int end = 0; end < 2; ++end) {
            const Vec3 p = (end == 0) ? a : b;
            const float rad = (end == 0) ? rad_a : rad_b;
            for (int s = 0; s < sides; ++s) {
                const float ang = kTwoPi * (static_cast<float>(s) / static_cast<float>(sides));
                const Vec3 nrm = normalize3(r * std::cos(ang) + u * std::sin(ang));
                push_vertex(p + nrm * rad, nrm, node_idx, mat_idx);
            }
        }
        for (int s = 0; s < sides; ++s) {
            const uint32_t next = static_cast<uint32_t>((s + 1) % sides);
            const uint32_t a0 = base + static_cast<uint32_t>(s);
            const uint32_t a1 = base + next;
            const uint32_t b0 = base + static_cast<uint32_t>(sides) + static_cast<uint32_t>(s);
            const uint32_t b1 = base + static_cast<uint32_t>(sides) + next;
            cpu_.indices.push_back(a0); cpu_.indices.push_back(a1); cpu_.indices.push_back(b0);
            cpu_.indices.push_back(a1); cpu_.indices.push_back(b1); cpu_.indices.push_back(b0);
        }
    }

    /// Adds a smooth polyline bone (ribs, curved antennae, jaw arcs) with spherical end caps.
    void add_bone_polyline(const std::vector<Vec3>& pts, const std::vector<float>& rads,
                           uint8_t node_idx, uint8_t mat_idx, int sides) {
        if (pts.size() < 2u || pts.size() != rads.size()) return;
        for (size_t i = 0u; i + 1u < pts.size(); ++i) {
            add_tapered_tube(pts[i], pts[i + 1u], rads[i], rads[i + 1u], node_idx, mat_idx, sides);
        }
        for (size_t i = 1u; i + 1u < pts.size(); ++i) {
            const float r = rads[i] * 1.04f;
            add_ellipsoid(pts[i], {r, r, r}, {0.0f, 0.0f, 0.0f}, node_idx, mat_idx, 6, 4);
        }
        const float r0 = rads.front();
        const float r1 = rads.back();
        add_ellipsoid(pts.front(), {r0, r0, r0}, {0.0f, 0.0f, 0.0f}, node_idx, mat_idx, 6, 4);
        add_ellipsoid(pts.back(),  {r1, r1, r1}, {0.0f, 0.0f, 0.0f}, node_idx, mat_idx, 6, 4);
    }

    /// Adds one pair of curved horizontal ivory ribs arcing from spine to sternum around a ribcage.
    void add_rib_pair(float y_back, float y_front, float z_back, float z_front,
                      float half_w, float rib_r, uint8_t node_idx, uint8_t mat_idx) {
        const float z_mid = 0.5f * (z_back + z_front);
        const float y_mid = 0.5f * (y_back + y_front) - 0.008f;
        for (float side : {-1.0f, +1.0f}) {
            std::vector<Vec3> pts = {
                {side * 0.022f,          y_back,  z_back},
                {side * (half_w * 0.72f), lerpf(y_back, y_mid, 0.5f), lerpf(z_back, z_mid, 0.45f) - 0.010f},
                {side * half_w,          y_mid,   z_mid},
                {side * (half_w * 0.78f), lerpf(y_mid, y_front, 0.6f), lerpf(z_mid, z_front, 0.75f)},
                {side * 0.022f,          y_front, z_front},
            };
            std::vector<float> rads = {
                rib_r * 0.90f, rib_r * 1.05f, rib_r * 1.12f, rib_r * 1.00f, rib_r * 0.86f
            };
            add_bone_polyline(pts, rads, node_idx, mat_idx, 7);
        }
    }

    /// Adds an articulated 3-segment bone limb (femur + knuckle + tibia + knuckle + foot/paw)
    /// anchored at local (0, 0, 0).
    void add_bone_limb(Vec3 joint_mid, Vec3 joint_end, Vec3 tip_end,
                       float rad_upper, float rad_lower, float knuckle_r,
                       uint8_t node_idx) {
        // Shoulder/hip socket cap (shaded aged ivory mat 2)
        add_ellipsoid({0.0f, 0.0f, 0.0f}, {knuckle_r * 1.05f, knuckle_r * 1.05f, knuckle_r * 1.05f},
                      {0.0f, 0.0f, 0.0f}, node_idx, 2u, 8, 5);
        // Femur / Humerus (bright ivory mat 0, pinched slightly at mid-shaft)
        const Vec3 mid_u = joint_mid * 0.5f;
        add_tapered_tube({0.0f, 0.0f, 0.0f}, mid_u, rad_upper * 1.12f, rad_upper * 0.86f, node_idx, 0u, 8);
        add_tapered_tube(mid_u, joint_mid, rad_upper * 0.86f, rad_upper * 1.10f, node_idx, 0u, 8);
        // Knee / Elbow double knuckle bulb (aged ivory mat 2)
        add_ellipsoid(joint_mid, {knuckle_r * 1.18f, knuckle_r * 1.08f, knuckle_r * 1.12f},
                      {0.0f, 0.0f, 0.0f}, node_idx, 2u, 8, 6);
        // Tibia / Forearm (bright ivory mat 0)
        const Vec3 mid_l = (joint_mid + joint_end) * 0.5f;
        add_tapered_tube(joint_mid, mid_l, rad_lower * 1.08f, rad_lower * 0.84f, node_idx, 0u, 8);
        add_tapered_tube(mid_l, joint_end, rad_lower * 0.84f, rad_lower * 1.02f, node_idx, 0u, 8);
        // Ankle / Wrist bulb (aged ivory mat 2)
        add_ellipsoid(joint_end, {knuckle_r * 0.92f, knuckle_r * 0.88f, knuckle_r * 0.92f},
                      {0.0f, 0.0f, 0.0f}, node_idx, 2u, 7, 5);
        // Bony paw / foot + twin toe knuckles (bright ivory mat 0)
        add_tapered_tube(joint_end, tip_end, rad_lower * 0.85f, rad_lower * 0.72f, node_idx, 0u, 7);
        add_ellipsoid(tip_end, {knuckle_r * 1.10f, knuckle_r * 0.72f, knuckle_r * 1.18f},
                      {0.0f, 0.0f, 0.0f}, node_idx, 0u, 7, 5);
    }

private:
    void push_vertex(Vec3 p, Vec3 n, uint8_t node_idx, uint8_t mat_idx) {
        RigidVertex v{};
        v.px = p.x; v.py = p.y; v.pz = p.z;
        v.nx = n.x; v.ny = n.y; v.nz = n.z;
        v.u = 0.0f; v.v = 0.0f;
        v.cr = 255u; v.cg = 255u; v.cb = 255u; v.ca = 255u;
        v.node_idx = node_idx;
        v.team_slot = 0u;  // strictly neutral bone/charcoal: never team-tinted
        v.mat_idx = mat_idx;
        v.flags = 0u;
        cpu_.vertices.push_back(v);
    }

    void recompute_smooth_normals(uint32_t v_begin, uint32_t v_end,
                                  uint32_t i_begin, uint32_t i_end,
                                  uint32_t stride, int seg_u, int seg_v) {
        const size_t count = static_cast<size_t>(v_end - v_begin);
        std::vector<Vec3> accum(count, Vec3{0.0f, 0.0f, 0.0f});
        for (uint32_t i = i_begin; i + 2u < i_end; i += 3u) {
            const uint32_t i0 = cpu_.indices[i + 0u];
            const uint32_t i1 = cpu_.indices[i + 1u];
            const uint32_t i2 = cpu_.indices[i + 2u];
            const RigidVertex& a = cpu_.vertices[i0];
            const RigidVertex& b = cpu_.vertices[i1];
            const RigidVertex& c = cpu_.vertices[i2];
            const Vec3 e1{b.px - a.px, b.py - a.py, b.pz - a.pz};
            const Vec3 e2{c.px - a.px, c.py - a.py, c.pz - a.pz};
            const Vec3 fn = cross3(e1, e2);
            accum[i0 - v_begin] = accum[i0 - v_begin] + fn;
            accum[i1 - v_begin] = accum[i1 - v_begin] + fn;
            accum[i2 - v_begin] = accum[i2 - v_begin] + fn;
        }
        for (int iv = 0; iv <= seg_v; ++iv) {
            const size_t left = static_cast<size_t>(iv) * stride;
            const size_t right = left + static_cast<size_t>(seg_u);
            const Vec3 merged = accum[left] + accum[right];
            accum[left] = merged;
            accum[right] = merged;
        }
        for (int pole_iv : {0, seg_v}) {
            Vec3 pole_sum{0.0f, 0.0f, 0.0f};
            const size_t row_base = static_cast<size_t>(pole_iv) * stride;
            for (int iu = 0; iu <= seg_u; ++iu) {
                pole_sum = pole_sum + accum[row_base + static_cast<size_t>(iu)];
            }
            for (int iu = 0; iu <= seg_u; ++iu) {
                accum[row_base + static_cast<size_t>(iu)] = pole_sum;
            }
        }
        for (size_t k = 0u; k < count; ++k) {
            const Vec3 n = normalize3(accum[k]);
            cpu_.vertices[v_begin + static_cast<uint32_t>(k)].nx = n.x;
            cpu_.vertices[v_begin + static_cast<uint32_t>(k)].ny = n.y;
            cpu_.vertices[v_begin + static_cast<uint32_t>(k)].nz = n.z;
        }
    }

    BakedGltfCpu& cpu_;
};

// Evaluates all 10 node world-model matrices before automatic floor-clamping & sink offset.
// variant < 0 -> upright rest pose; variant 0..3 -> exact Death1..Death4 fallen pose matching gameplay_clips.py.
std::array<Mat3x4, kAntSkeletonNodeCount> eval_raw_pose(const SkeletonAnchors& anc,
                                                        bool is_combat,
                                                        int variant,
                                                        float settle_t,
                                                        float root_scale) noexcept {
    std::array<Mat3x4, kAntSkeletonNodeCount> out{};

    Vec3 root_e{0.0f, 0.0f, 0.0f};
    Vec3 root_off{0.0f, 0.0f, 0.0f};
    Vec3 head_e{0.0f, 0.0f, 0.0f};
    float jaw_open = 0.14f;
    float gaster_rx = 0.0f;

    // Per-limb local Euler rotations (0:ArmL, 1:ArmR, 2:MidL, 3:MidR, 4:RearL, 5:RearR)
    std::array<Vec3, 6> limb_e{};

    const float limp = smooth01(settle_t);
    const float arm_splay_mul = is_combat ? 0.68f : 1.0f;

    if (variant == 0) {
        // Death1: collapsed onto back — Rx(-1.56) rotates +Z face STRAIGHT UP toward +Y (sky),
        // crown toward -Z, jaw/ribcage toward +Z (100% right-side-up!).
        root_e = {-1.56f, +0.08f, +0.04f};
        root_off = {0.0f, 0.0f, -0.16f};
        head_e = {+0.08f * limp, 0.0f, 0.0f};  // keeps skull face looking straight up (+Y > 0.98)
        jaw_open = 0.18f + 0.12f * limp;
        gaster_rx = -0.14f;
        // Limbs splayed relaxed out to the sides near the dirt
        limb_e[0] = {-0.48f, -0.10f, +0.78f * arm_splay_mul};
        limb_e[1] = {-0.44f, +0.12f, -0.74f * arm_splay_mul};
        limb_e[2] = {-0.26f, +0.10f, +0.46f};
        limb_e[3] = {-0.22f, -0.08f, -0.42f};
        limb_e[4] = {+0.18f, +0.06f, +0.34f};
        limb_e[5] = {+0.22f, -0.08f, -0.38f};
    } else if (variant == 1) {
        // Death2: sideways flank sprawl matching gameplay_clips.py (+0.08, +1.82, +1.54),
        // with face naturally rolled skyward (+Y > 0.90) so eyes, jaw & antennae stay crisp!
        root_e = {+0.08f, +1.82f, +1.54f};
        root_off = {0.0f, 0.0f, -0.08f};
        head_e = {+0.10f * limp, -0.10f, 0.0f};
        jaw_open = 0.16f + 0.10f * limp;
        gaster_rx = -0.12f;
        limb_e[0] = {-0.36f, 0.0f, +0.62f * arm_splay_mul};
        limb_e[1] = {-0.28f, 0.0f, -0.54f * arm_splay_mul};
        limb_e[2] = {-0.18f, 0.0f, +0.38f};
        limb_e[3] = {-0.14f, 0.0f, -0.34f};
        limb_e[4] = {+0.14f, 0.0f, +0.30f};
        limb_e[5] = {+0.18f, 0.0f, -0.28f};
    } else if (variant == 2) {
        // Death3: belly-up keel-over — Rx(-1.58) rotates +Z face STRAIGHT UP toward +Y (sky),
        // with jaunty Death3 roll/yaw (-0.14, -0.20), 100% right-side-up!
        root_e = {-1.58f, -0.14f, -0.20f};
        root_off = {0.0f, 0.0f, -0.14f};
        head_e = {+0.10f * limp, +0.04f, 0.0f};
        jaw_open = 0.20f + 0.10f * limp;
        gaster_rx = -0.16f;
        limb_e[0] = {-0.42f, +0.08f, +0.66f * arm_splay_mul};
        limb_e[1] = {-0.50f, -0.06f, -0.72f * arm_splay_mul};
        limb_e[2] = {-0.30f, 0.0f, +0.52f};
        limb_e[3] = {-0.24f, 0.0f, -0.46f};
        limb_e[4] = {+0.24f, 0.0f, +0.40f};
        limb_e[5] = {+0.20f, 0.0f, -0.36f};
    } else if (variant == 3) {
        // Death4: forward belly sprawl matching gameplay_clips.py (+1.50, +0.06, +0.08),
        // dorsal spine & curved ivory ribs facing up, head turned onto its cheek (+1.76 rad yaw)
        // so eye socket, teeth & bony antennae stay crisp and readable beside the ribcage!
        root_e = {+1.50f, +0.06f, +0.08f};
        root_off = {0.0f, 0.0f, +0.14f};
        head_e = {-0.14f, +1.76f, -0.08f};
        jaw_open = 0.16f + 0.08f * limp;
        gaster_rx = -0.10f;
        limb_e[0] = {+0.34f, 0.0f, +0.72f * arm_splay_mul};
        limb_e[1] = {+0.30f, 0.0f, -0.68f * arm_splay_mul};
        limb_e[2] = {+0.22f, 0.0f, +0.46f};
        limb_e[3] = {+0.18f, 0.0f, -0.44f};
        limb_e[4] = {-0.18f, 0.0f, +0.36f};
        limb_e[5] = {-0.14f, 0.0f, -0.34f};
    }

    // Rotate root around the ant's center-of-mass pivot (0, com_y, 0) just like gameplay_clips.py.
    const Vec3 pivot{0.0f, anc.com_y, 0.0f};
    const Mat3x4 to_pivot = make_trs_xyz({-pivot.x, -pivot.y, -pivot.z}, 0.0f, 0.0f, 0.0f, 1.0f);
    const Mat3x4 rot_root = make_trs_xyz({pivot.x + root_off.x, pivot.y + root_off.y, pivot.z + root_off.z},
                                         root_e.x, root_e.y, root_e.z, root_scale);
    const Mat3x4 root_m = mul_mat3x4(rot_root, to_pivot);

    // Node 0: Ant Skull + Bony Antennae
    const Mat3x4 head_m = mul_mat3x4(root_m, make_trs_xyz(anc.head, head_e.x, head_e.y, head_e.z, 1.0f));
    out[0] = head_m;

    // Node 1: Hinged Lower Jaw / Mandibles (parented cleanly to head)
    out[1] = mul_mat3x4(head_m, make_trs_xyz(anc.jaw_rel, jaw_open, 0.0f, 0.0f, 1.0f));

    // Node 2: Thorax Spine + Ribcage
    out[2] = mul_mat3x4(root_m, make_trs_xyz(anc.thorax, 0.0f, 0.0f, 0.0f, 1.0f));

    // Node 3: Gaster Tail Spine + Rib Rings
    out[3] = mul_mat3x4(root_m, make_trs_xyz(anc.gaster, gaster_rx, 0.0f, 0.0f, 1.0f));

    // Nodes 4..9: 6 Articulated Bone Limbs (Arm L/R, Mid Leg L/R, Rear Leg L/R)
    for (size_t li = 0u; li < 6u; ++li) {
        out[4u + li] = mul_mat3x4(root_m, make_trs_xyz(anc.limb[li], limb_e[li].x, limb_e[li].y, limb_e[li].z, 1.0f));
    }

    return out;
}

void measure_pose_y_bounds(const BakedGltfCpu& cpu,
                           const std::array<Mat3x4, kAntSkeletonNodeCount>& mats,
                           float& min_y_out,
                           float& max_y_out) noexcept {
    float lo = std::numeric_limits<float>::max();
    float hi = -std::numeric_limits<float>::max();
    for (const RigidVertex& v : cpu.vertices) {
        const Vec3 p = xform_point(mats[static_cast<size_t>(v.node_idx)], {v.px, v.py, v.pz});
        if (p.y < lo) lo = p.y;
        if (p.y > hi) hi = p.y;
    }
    min_y_out = lo;
    max_y_out = hi;
}

void write_pose_row(BakedGltfCpu& cpu, uint32_t row,
                    const std::array<Mat3x4, kAntSkeletonNodeCount>& mats) {
    const size_t row_off = static_cast<size_t>(row) * kAntSkeletonNodeCount * 12u;
    for (size_t n = 0u; n < kAntSkeletonNodeCount; ++n) {
        float* dst = cpu.pose_rgba32f.data() + row_off + n * 12u;
        for (int k = 0; k < 12; ++k) {
            dst[k] = mats[n].m[k];
        }
    }
}

}  // namespace

BakedGltfCpu build_ant_skeleton_cpu(bool is_combat) {
    BakedGltfCpu cpu{};
    cpu.material_count = kAntSkeletonMaterialCount;
    cpu.node_count = kAntSkeletonNodeCount;

    auto set_vec4 = [](float dst[4], float x, float y, float z, float w) noexcept {
        dst[0] = x; dst[1] = y; dst[2] = z; dst[3] = w;
    };

    // 3 strictly neutral PBR materials (team_slot = 0 on every vertex; matKind = 0 neutral dielectric)
    // mat 0: sculpted warm ivory bone (cranium, curved ribs, teeth, limbs, antennae tip bulbs)
    set_vec4(cpu.material_ubo.base_color[0], 0.88f, 0.84f, 0.75f, 1.0f);
    set_vec4(cpu.material_ubo.pbr[0],        0.02f, 0.36f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.emissive[0],   0.0f, 0.0f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.tex_layers[0], 0.0f, 0.0f, 0.0f, 0.0f);

    // mat 1: deep matte charcoal (large oval eye sockets, nasal cavity, tooth grooves, dark rib/gaster cores)
    set_vec4(cpu.material_ubo.base_color[1], 0.008f, 0.009f, 0.012f, 1.0f);
    set_vec4(cpu.material_ubo.pbr[1],        0.00f, 0.94f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.emissive[1],   0.0f, 0.0f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.tex_layers[1], 0.0f, 0.0f, 0.0f, 0.0f);

    // mat 2: warm shaded aged ivory (spine vertebrae, antennae stalks, elbow/knee knuckles & collars)
    set_vec4(cpu.material_ubo.base_color[2], 0.68f, 0.62f, 0.52f, 1.0f);
    set_vec4(cpu.material_ubo.pbr[2],        0.02f, 0.44f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.emissive[2],   0.0f, 0.0f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.tex_layers[2], 0.0f, 0.0f, 0.0f, 0.0f);

    const SkeletonAnchors anc = make_anchors(is_combat);
    MeshBuilder mb(cpu);

    // =========================================================================
    // Node 0: Stylized Ant Skull Cranium, Large Dark Oval Eye Sockets, Teeth & Bony Antennae
    // =========================================================================
    const Vec3 skull_r = is_combat ? Vec3{0.248f, 0.186f, 0.182f} : Vec3{0.218f, 0.174f, 0.168f};
    mb.add_ant_cranium(skull_r, is_combat, 0u, 0u, 20, 14);

    // Stern angled brow ridge (bolder on Combat commando silhouette)
    const float brow_y = is_combat ? 0.068f : 0.062f;
    const float brow_z = skull_r.z * 0.80f;
    const float brow_x = is_combat ? 0.098f : 0.088f;
    const float brow_scowl = is_combat ? 0.24f : 0.10f;
    mb.add_ellipsoid({-brow_x, brow_y, brow_z},
                     {is_combat ? 0.086f : 0.072f, is_combat ? 0.036f : 0.028f, 0.048f},
                     {0.06f, -0.22f, -brow_scowl}, 0u, 0u, 9, 6);
    mb.add_ellipsoid({+brow_x, brow_y, brow_z},
                     {is_combat ? 0.086f : 0.072f, is_combat ? 0.036f : 0.028f, 0.048f},
                     {0.06f, +0.22f, +brow_scowl}, 0u, 0u, 9, 6);

    // Large unmistakable deep matte charcoal oval eye sockets positioned proudly on +Z face
    const float eye_x = is_combat ? 0.098f : 0.088f;
    const float eye_y = is_combat ? 0.002f : 0.004f;
    const float eye_z = skull_r.z * 0.82f;
    const Vec3 eye_r = is_combat ? Vec3{0.074f, 0.064f, 0.048f} : Vec3{0.068f, 0.062f, 0.045f};
    mb.add_ellipsoid({-eye_x, eye_y, eye_z}, eye_r, {0.04f, -0.26f, -0.08f}, 0u, 1u, 12, 8);
    mb.add_ellipsoid({+eye_x, eye_y, eye_z}, eye_r, {0.04f, +0.26f, +0.08f}, 0u, 1u, 12, 8);

    // Subtle ivory nasal bridge + crisp tiny dark inverted-heart nasal cavity
    const float nose_z = skull_r.z * 0.94f;
    mb.add_ellipsoid({0.0f, -0.012f, nose_z - 0.004f}, {0.020f, 0.028f, 0.024f}, {0.0f, 0.0f, 0.0f}, 0u, 0u, 7, 5);
    mb.add_ellipsoid({0.0f, -0.052f, nose_z + 0.004f}, {0.019f, 0.026f, 0.022f}, {0.0f, 0.0f, 0.0f}, 0u, 1u, 7, 5);
    mb.add_ellipsoid({-0.016f, -0.070f, nose_z + 0.002f}, {0.017f, 0.024f, 0.020f}, {0.0f, -0.10f, +0.20f}, 0u, 1u, 7, 5);
    mb.add_ellipsoid({+0.016f, -0.070f, nose_z + 0.002f}, {0.017f, 0.024f, 0.020f}, {0.0f, +0.10f, -0.20f}, 0u, 1u, 7, 5);

    // Maxilla + dark oral cavity backing + gleaming upper tooth row with dark vertical grooves
    const float jaw_w = is_combat ? 0.132f : 0.112f;
    mb.add_ellipsoid({0.0f, -0.104f, skull_r.z * 0.56f}, {jaw_w, 0.052f, 0.082f}, {0.0f, 0.0f, 0.0f}, 0u, 0u, 10, 6);
    mb.add_ellipsoid({0.0f, -0.134f, skull_r.z * 0.54f}, {jaw_w * 0.88f, 0.044f, 0.068f}, {0.0f, 0.0f, 0.0f}, 0u, 1u, 9, 6);

    static constexpr float kUpperToothFrac[4] = {-0.62f, -0.21f, +0.21f, +0.62f};
    for (int i = 0; i < 4; ++i) {
        const float tx = kUpperToothFrac[i] * jaw_w;
        const float tz = skull_r.z * (0.86f - 0.12f * std::fabs(kUpperToothFrac[i]));
        mb.add_ellipsoid({tx, -0.142f, tz}, {0.016f, 0.032f, 0.020f}, {0.0f, 0.0f, 0.0f}, 0u, 0u, 6, 4);
    }
    static constexpr float kUpperGrooveFrac[3] = {-0.41f, 0.0f, +0.41f};
    for (int i = 0; i < 3; ++i) {
        const float gx = kUpperGrooveFrac[i] * jaw_w;
        const float gz = skull_r.z * (0.90f - 0.10f * std::fabs(kUpperGrooveFrac[i]));
        mb.add_ellipsoid({gx, -0.142f, gz}, {0.008f, 0.034f, 0.018f}, {0.0f, 0.0f, 0.0f}, 0u, 1u, 6, 4);
    }

    // Two slender jointed bony antennae with aged-ivory stalks, knee joints & bright ivory tip bulbs
    for (float side : {-1.0f, +1.0f}) {
        const float ant_r = is_combat ? 0.017f : 0.0135f;
        const Vec3 base_p = is_combat
            ? Vec3{side * 0.078f, +0.150f, +0.062f}
            : Vec3{side * 0.064f, +0.138f, +0.056f};
        const Vec3 mid_p = is_combat
            ? Vec3{side * 0.148f, +0.236f, +0.105f}
            : Vec3{side * 0.132f, +0.258f, +0.112f};
        const Vec3 tip_p = is_combat
            ? Vec3{side * 0.210f, +0.218f, +0.165f}
            : Vec3{side * 0.205f, +0.232f, +0.184f};
        // Socket collar + lower stalk + elbow knuckle + upper stalk + rounded ivory tip bulb
        mb.add_ellipsoid(base_p, {ant_r * 1.45f, ant_r * 1.15f, ant_r * 1.45f}, {0.0f, 0.0f, 0.0f}, 0u, 2u, 7, 5);
        mb.add_tapered_tube(base_p, mid_p, ant_r * 1.10f, ant_r * 0.88f, 0u, 2u, 7);
        mb.add_ellipsoid(mid_p, {ant_r * 1.32f, ant_r * 1.32f, ant_r * 1.32f}, {0.0f, 0.0f, 0.0f}, 0u, 0u, 7, 5);
        mb.add_tapered_tube(mid_p, tip_p, ant_r * 0.88f, ant_r * 0.72f, 0u, 2u, 7);
        mb.add_ellipsoid(tip_p, {ant_r * 1.65f, ant_r * 1.55f, ant_r * 1.65f}, {0.0f, 0.0f, 0.0f}, 0u, 0u, 8, 6);
    }

    // =========================================================================
    // Node 1: Hinged Bony Lower Jaw / Ant Mandibles (local origin = jaw hinge)
    // =========================================================================
    const float mand_w = is_combat ? 0.116f : 0.094f;
    mb.add_ellipsoid({0.0f, -0.072f, +0.080f}, {mand_w, 0.036f, 0.050f}, {0.0f, 0.0f, 0.0f}, 1u, 0u, 9, 6);
    mb.add_ellipsoid({0.0f, -0.086f, +0.056f}, {mand_w * 0.96f, 0.026f, 0.052f}, {0.0f, 0.0f, 0.0f}, 1u, 2u, 8, 5);
    mb.add_ellipsoid({0.0f, -0.052f, +0.058f}, {mand_w * 0.82f, 0.024f, 0.042f}, {0.0f, 0.0f, 0.0f}, 1u, 1u, 7, 5);
    // Curved bony side mandibles (heavier lobster-pincer jaws when Combat)
    const float pin_r = is_combat ? 0.028f : 0.020f;
    for (float side : {-1.0f, +1.0f}) {
        std::vector<Vec3> jaw_arc = {
            {side * (mand_w * 1.02f), -0.012f, +0.004f},
            {side * (mand_w * 0.98f), -0.068f, +0.048f},
            {side * (mand_w * 0.72f), -0.074f, +0.106f},
            {side * (mand_w * 0.24f), -0.072f, +0.132f},
        };
        std::vector<float> jaw_rad = {pin_r * 0.95f, pin_r * 1.10f, pin_r * 0.92f, pin_r * 0.56f};
        mb.add_bone_polyline(jaw_arc, jaw_rad, 1u, 0u, 7);
    }

    // =========================================================================
    // Node 2: Thorax Segmented Spine, Dark Chest Core & 4 Curved Ivory Rib Pairs
    // =========================================================================
    if (is_combat) {
        // Massive gorilla commando barrel ribcage
        // Segmented dorsal spine vertebrae + thick neck joint & pelvic bridge (aged ivory mat 2)
        for (int vi = 0; vi < 6; ++vi) {
            const float vf = static_cast<float>(vi) / 5.0f;
            const float vy = lerpf(-0.20f, +0.22f, vf);
            const float vz = lerpf(-0.085f, -0.140f, std::sin(vf * kPi));
            mb.add_ellipsoid({0.0f, vy, vz}, {0.046f, 0.036f, 0.046f}, {0.0f, 0.0f, 0.0f}, 2u, 2u, 8, 5);
            // Dorsal spinous process ridge (reads sharply in belly-down Death4!)
            mb.add_ellipsoid({0.0f, vy, vz - 0.042f}, {0.020f, 0.024f, 0.034f}, {0.0f, 0.0f, 0.0f}, 2u, 0u, 6, 4);
        }
        // Broad neck collar & shoulder clavicle yoke
        mb.add_ellipsoid({0.0f, +0.235f, +0.045f}, {0.088f, 0.048f, 0.076f}, {0.26f, 0.0f, 0.0f}, 2u, 2u, 9, 6);
        mb.add_tapered_tube({-0.255f, +0.125f, +0.015f}, {+0.255f, +0.125f, +0.015f}, 0.036f, 0.036f, 2u, 0u, 8);
        // Dark matte charcoal inner chest core so every curved white barrel rib pops crisply
        mb.add_ellipsoid({0.0f, +0.025f, -0.012f}, {0.188f, 0.155f, 0.118f}, {0.0f, 0.0f, 0.0f}, 2u, 1u, 12, 8);
        // Sculpted central ivory sternum breastplate
        mb.add_ellipsoid({0.0f, +0.035f, +0.132f}, {0.044f, 0.138f, 0.026f}, {0.08f, 0.0f, 0.0f}, 2u, 0u, 8, 6);
        // 4 pairs of bold curved barrel thorax ribs
        static constexpr float kRibY[4]     = {+0.135f, +0.058f, -0.020f, -0.098f};
        static constexpr float kRibW[4]     = {0.255f,  0.268f,  0.232f,  0.184f};
        static constexpr float kRibZBack[4] = {-0.125f, -0.138f, -0.128f, -0.105f};
        static constexpr float kRibZFr[4]   = {+0.130f, +0.142f, +0.130f, +0.105f};
        for (int ri = 0; ri < 4; ++ri) {
            mb.add_rib_pair(kRibY[ri], kRibY[ri] - 0.012f, kRibZBack[ri], kRibZFr[ri],
                            kRibW[ri], 0.024f, 2u, 0u);
        }
        // Heavy bony pelvis cradle
        mb.add_ellipsoid({0.0f, -0.215f, -0.030f}, {0.148f, 0.056f, 0.096f}, {0.0f, 0.0f, 0.0f}, 2u, 2u, 10, 6);
    } else {
        // Athletic Standard ant ribcage matching base_ant.py proportions
        for (int vi = 0; vi < 6; ++vi) {
            const float vf = static_cast<float>(vi) / 5.0f;
            const float vy = lerpf(-0.125f, +0.135f, vf);
            const float vz = lerpf(-0.048f, -0.072f, std::sin(vf * kPi));
            mb.add_ellipsoid({0.0f, vy, vz}, {0.028f, 0.024f, 0.028f}, {0.0f, 0.0f, 0.0f}, 2u, 2u, 7, 5);
            mb.add_ellipsoid({0.0f, vy, vz - 0.026f}, {0.014f, 0.016f, 0.022f}, {0.0f, 0.0f, 0.0f}, 2u, 0u, 6, 4);
        }
        // Neck joint collar & slender clavicle bar
        mb.add_ellipsoid({0.0f, +0.145f, +0.015f}, {0.046f, 0.036f, 0.046f}, {0.10f, 0.0f, 0.0f}, 2u, 2u, 8, 5);
        mb.add_tapered_tube({-0.095f, +0.078f, +0.016f}, {+0.095f, +0.078f, +0.016f}, 0.020f, 0.020f, 2u, 0u, 7);
        // Dark matte charcoal inner chest core so all 4 pairs of white thorax ribs stand out cleanly
        mb.add_ellipsoid({0.0f, +0.008f, +0.002f}, {0.076f, 0.102f, 0.056f}, {0.0f, 0.0f, 0.0f}, 2u, 1u, 10, 8);
        // Central ivory sternum bar
        mb.add_ellipsoid({0.0f, +0.014f, +0.074f}, {0.024f, 0.094f, 0.018f}, {0.05f, 0.0f, 0.0f}, 2u, 0u, 7, 5);
        // 4 pairs of curved gleaming ivory thorax ribs
        static constexpr float kRibY[4]     = {+0.092f, +0.038f, -0.016f, -0.068f};
        static constexpr float kRibW[4]     = {0.108f,  0.118f,  0.106f,  0.088f};
        static constexpr float kRibZBack[4] = {-0.064f, -0.070f, -0.066f, -0.056f};
        static constexpr float kRibZFr[4]   = {+0.072f, +0.080f, +0.074f, +0.062f};
        for (int ri = 0; ri < 4; ++ri) {
            mb.add_rib_pair(kRibY[ri], kRibY[ri] - 0.008f, kRibZBack[ri], kRibZFr[ri],
                            kRibW[ri], 0.0165f, 2u, 0u);
        }
        // Compact bony pelvis / waist cradle
        mb.add_ellipsoid({0.0f, -0.125f, -0.015f}, {0.076f, 0.036f, 0.056f}, {0.0f, 0.0f, 0.0f}, 2u, 2u, 8, 5);
    }

    // =========================================================================
    // Node 3: Gaster / Abdomen Tail Spine, Dark Core & 4 Curved Ivory Rib Rings
    // =========================================================================
    {
        const float g_sc = is_combat ? 1.14f : 1.00f;
        // Curved segmented tail spine running from petiole (0,0,0) back-downward to gaster tip
        static constexpr float kTailZ[5] = {0.00f, -0.065f, -0.135f, -0.205f, -0.265f};
        static constexpr float kTailY[5] = {0.00f, -0.022f, -0.052f, -0.086f, -0.116f};
        for (int ti = 0; ti < 5; ++ti) {
            const float r = (ti == 4 ? 0.022f : 0.028f) * g_sc;
            mb.add_ellipsoid({0.0f, kTailY[ti] * g_sc, kTailZ[ti] * g_sc},
                             {r, r * 0.92f, r * 1.15f}, {0.32f, 0.0f, 0.0f}, 3u, 2u, 7, 5);
        }
        // Dark matte charcoal gaster inner core tucked inside the rib rings
        mb.add_ellipsoid({0.0f, -0.058f * g_sc, -0.140f * g_sc},
                         {0.084f * g_sc, 0.076f * g_sc, 0.112f * g_sc},
                         {-0.30f, 0.0f, 0.0f}, 3u, 1u, 10, 7);

        // 4 curved gleaming ivory gaster rib rings matching the ant's tucked abdomen silhouette
        static constexpr float kRingZ[4] = {-0.052f, -0.112f, -0.172f, -0.226f};
        static constexpr float kRingY[4] = {-0.022f, -0.048f, -0.074f, -0.098f};
        static constexpr float kRingR[4] = {0.068f,  0.098f,  0.096f,  0.068f};
        const float ring_thick = is_combat ? 0.0175f : 0.015f;
        for (int ri = 0; ri < 4; ++ri) {
            const float cy = kRingY[ri] * g_sc;
            const float cz = kRingZ[ri] * g_sc;
            const float rr = kRingR[ri] * g_sc;
            constexpr int kArcSegs = 12;
            std::vector<Vec3> ring_pts;
            std::vector<float> ring_rads;
            ring_pts.reserve(static_cast<size_t>(kArcSegs + 1));
            ring_rads.reserve(static_cast<size_t>(kArcSegs + 1));
            for (int k = 0; k <= kArcSegs; ++k) {
                const float ang = kTwoPi * (static_cast<float>(k) / static_cast<float>(kArcSegs));
                // Tilted ring plane normal along the gaster axis (-0.30 rad around X)
                Vec3 p{std::cos(ang) * rr, std::sin(ang) * rr * 0.90f, 0.0f};
                p = rot_x(p, -0.32f);
                ring_pts.push_back({p.x, cy + p.y, cz + p.z});
                ring_rads.push_back(ring_thick);
            }
            mb.add_bone_polyline(ring_pts, ring_rads, 3u, 0u, 6);
        }
    }

    // =========================================================================
    // Nodes 4..9: 6 Individual Articulated Bone Limbs (Arm L/R, Mid L/R, Rear L/R)
    // =========================================================================
    for (int side_idx = 0; side_idx < 2; ++side_idx) {
        const float s = (side_idx == 0) ? +1.0f : -1.0f;
        const uint8_t arm_node  = static_cast<uint8_t>(4 + side_idx);
        const uint8_t mid_node  = static_cast<uint8_t>(6 + side_idx);
        const uint8_t rear_node = static_cast<uint8_t>(8 + side_idx);

        if (is_combat) {
            // Sweeping chunky gorilla bone arms
            mb.add_bone_limb({s * 0.185f, -0.145f, +0.055f},
                             {s * 0.155f, -0.340f, +0.165f},
                             {s * 0.125f, -0.405f, +0.215f},
                             0.040f, 0.036f, 0.044f, arm_node);
            // Stout crouched commando mid legs
            mb.add_bone_limb({s * 0.140f, -0.055f, +0.085f},
                             {s * 0.115f, -0.215f, +0.040f},
                             {s * 0.145f, -0.255f, +0.125f},
                             0.036f, 0.030f, 0.038f, mid_node);
            // Stout crouched commando rear legs
            mb.add_bone_limb({s * 0.145f, -0.045f, -0.085f},
                             {s * 0.125f, -0.200f, -0.120f},
                             {s * 0.155f, -0.240f, -0.055f},
                             0.036f, 0.030f, 0.038f, rear_node);
        } else {
            // Sleek athletic insect bone arms
            mb.add_bone_limb({s * 0.115f, -0.068f, +0.005f},
                             {s * 0.095f, -0.115f, +0.118f},
                             {s * 0.072f, -0.132f, +0.168f},
                             0.023f, 0.019f, 0.026f, arm_node);
            // Digitigrade insect mid legs
            mb.add_bone_limb({s * 0.125f, -0.045f, +0.075f},
                             {s * 0.105f, -0.215f, +0.035f},
                             {s * 0.135f, -0.265f, +0.115f},
                             0.024f, 0.019f, 0.026f, mid_node);
            // Digitigrade insect rear legs
            mb.add_bone_limb({s * 0.125f, -0.038f, -0.075f},
                             {s * 0.110f, -0.200f, -0.110f},
                             {s * 0.142f, -0.248f, -0.045f},
                             0.024f, 0.019f, 0.026f, rear_node);
        }
    }

    cpu.batches.push_back(BakedBatch{0u, static_cast<uint32_t>(cpu.indices.size()), false, false});
    cpu.bbox_min = is_combat ? std::array<float, 3>{-0.55f, 0.00f, -0.55f}
                             : std::array<float, 3>{-0.42f, 0.00f, -0.45f};
    cpu.bbox_max = is_combat ? std::array<float, 3>{+0.55f, 1.05f, +0.55f}
                             : std::array<float, 3>{+0.42f, 0.98f, +0.45f};

    // =========================================================================
    // Bake Row 0 (Rest Pose) + 4 Ground-Absorption Clips (death1..death4 at 30 fps)
    // =========================================================================
    static constexpr const char* kClipNames[kAntSkeletonClipCount] = {
        "Death1", "Death2", "Death3", "Death4"
    };
    static constexpr const char* kClipKeys[kAntSkeletonClipCount] = {
        "death1", "death2", "death3", "death4"
    };

    std::array<uint32_t, kAntSkeletonClipCount> clip_frames{};
    uint32_t total_rows = 1u;  // row 0 = rest pose
    for (uint32_t c = 0u; c < kAntSkeletonClipCount; ++c) {
        const float dur_sec = static_cast<float>(ants::sim::effect_spec::kDeathMs[c]) * 0.001f;
        const uint32_t frames = static_cast<uint32_t>(std::lround(dur_sec * kClipFps)) + 1u;
        clip_frames[c] = std::max<uint32_t>(frames, 2u);
        total_rows += clip_frames[c];
    }

    cpu.pose_rows = total_rows;
    cpu.pose_rgba32f.assign(static_cast<size_t>(total_rows) * kAntSkeletonNodeCount * 12u, 0.0f);

    // Row 0: grounded upright rest pose
    {
        auto rest_mats = eval_raw_pose(anc, is_combat, -1, 0.0f, 1.0f);
        float lo_y = 0.0f, hi_y = 0.0f;
        measure_pose_y_bounds(cpu, rest_mats, lo_y, hi_y);
        const float lift = 0.015f - lo_y;
        for (size_t n = 0u; n < kAntSkeletonNodeCount; ++n) {
            rest_mats[n].m[7] += lift;
        }
        write_pose_row(cpu, 0u, rest_mats);
    }

    // For each Death1..Death4 clip, solve exact resting floor lift + guaranteed full-submersion sink depth
    // so the skeleton rests cleanly at y >= 0.018 during hold (s = 0.14..0.44) and sinks smoothly
    // beneath the terrain (y < -0.14, well past the -0.035 shader discard) by s = 1.00!
    uint32_t cur_row = 1u;
    for (uint32_t c = 0u; c < kAntSkeletonClipCount; ++c) {
        const float dur_sec = static_cast<float>(ants::sim::effect_spec::kDeathMs[c]) * 0.001f;
        const uint32_t frames = clip_frames[c];

        // Measure settled resting pose bounds for exact ground flush lift & full absorption depth
        const auto hold_mats = eval_raw_pose(anc, is_combat, static_cast<int>(c), 1.0f, 1.0f);
        float rest_lo = 0.0f, rest_hi = 0.0f;
        measure_pose_y_bounds(cpu, hold_mats, rest_lo, rest_hi);
        const float floor_lift = 0.018f - rest_lo;
        const float settled_top_y = rest_hi + floor_lift;
        const float full_sink_depth = std::max(0.62f, settled_top_y + 0.16f);

        BakedClip clip{};
        clip.name = kClipNames[c];
        clip.key_lower = kClipKeys[c];
        clip.start_row = cur_row;
        clip.frame_count = frames;
        clip.duration = dur_sec;
        clip.sample_fps = kClipFps;
        cpu.clips.push_back(std::move(clip));

        for (uint32_t f = 0u; f < frames; ++f) {
            const float s = static_cast<float>(f) / static_cast<float>(frames - 1u);

            // Stage 2 Timeline across s in [0, 1]:
            //   s = 0.00..0.14: Smooth materialization out of the morph flash (scale 0.80 -> 1.00, gentle settle)
            //   s = 0.14..0.44: Clean full resting hold on the dirt (sink_y = 0, crisp soft shadows)
            //   s = 0.44..1.00: Smooth straight-down ground absorption (sink_y = 0 -> -full_sink_depth, scale = 1.0)
            const float mat_u = smooth01(s / 0.14f);
            const float sc = lerpf(0.80f, 1.00f, mat_u);
            const float settle_drop = (1.0f - mat_u) * 0.025f;
            const float sink_u = clamp01((s - 0.44f) / 0.56f);
            const float sink_y = -full_sink_depth * smooth01(sink_u);

            auto mats = eval_raw_pose(anc, is_combat, static_cast<int>(c), mat_u, sc);
            float frame_lo = 0.0f, frame_hi = 0.0f;
            measure_pose_y_bounds(cpu, mats, frame_lo, frame_hi);
            // Keep materialized rest pose grounded strictly at y = 0.018 + settle_drop, then descend by sink_y
            const float y_shift = (0.018f - frame_lo) + settle_drop + sink_y;
            for (size_t n = 0u; n < kAntSkeletonNodeCount; ++n) {
                mats[n].m[7] += y_shift;
            }
            write_pose_row(cpu, cur_row + f, mats);
        }
        cur_row += frames;
    }

    return cpu;
}

}  // namespace ants::app::render3d
