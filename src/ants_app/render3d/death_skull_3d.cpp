#include "ants_app/render3d/death_skull_3d.hpp"

#include "ants_sim/effect_specs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ants::app::render3d {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kClipFps = 30.0f;

// Base pitch (-28 deg around X) tilts the +Z skull face upward toward the 53 deg oblique camera
// so eye sockets, nasal cavity, cheekbones, teeth, and crossed femurs read boldly at every zoom.
constexpr float kEmblemTiltX = -0.48869219f;  // -28 degrees
constexpr float kSkullCenterY = 0.54f;
constexpr float kSkullCenterZ = 0.06f;
constexpr float kJawHingeY = 0.40f;
constexpr float kJawHingeZ = 0.09f;
constexpr float kCrossCenterY = 0.44f;
constexpr float kFemurFrontZ = -0.15f;
constexpr float kFemurBackZ = -0.23f;
constexpr float kFemurCrossAngle = 0.59341195f;  // 34 degrees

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

// Row-major 3x4 affine matrix: p' = M * p + t.
struct Mat3x4 {
    float m[12]{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f
    };
};

Mat3x4 make_trs(Vec3 t, float rx, float ry, float rz, float scale) noexcept {
    const float s = std::max(scale, kDeathSkullMinSafeScale);
    // Intrinsic Z -> X -> Y rotation order: R = Ry * Rx * Rz.
    const float cx = std::cos(rx), sx = std::sin(rx);
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cz = std::cos(rz), sz = std::sin(rz);

    // Rz = [cz -sz 0; sz cz 0; 0 0 1]
    // Rx * Rz:
    const float a00 = cz,       a01 = -sz,      a02 = 0.0f;
    const float a10 = cx * sz,  a11 = cx * cz,  a12 = -sx;
    const float a20 = sx * sz,  a21 = sx * cz,  a22 = cx;

    // Ry * (Rx * Rz):
    Mat3x4 out{};
    out.m[0]  = (cy * a00 + sy * a20) * s;
    out.m[1]  = (cy * a01 + sy * a21) * s;
    out.m[2]  = (cy * a02 + sy * a22) * s;
    out.m[3]  = t.x;

    out.m[4]  = a10 * s;
    out.m[5]  = a11 * s;
    out.m[6]  = a12 * s;
    out.m[7]  = t.y;

    out.m[8]  = (-sy * a00 + cy * a20) * s;
    out.m[9]  = (-sy * a01 + cy * a21) * s;
    out.m[10] = (-sy * a02 + cy * a22) * s;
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
                local = rot_y(rot_x(rot_z(local, rot_rad.z), rot_rad.x), rot_rad.y);
                nrm = normalize3(rot_y(rot_x(rot_z(nrm, rot_rad.z), rot_rad.x), rot_rad.y));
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

    /// Adds the anatomically sculpted skull cranium dome with parietal fullness, temporal hollows,
    /// brow fullness, and smooth recomputed vertex normals.
    void add_sculpted_cranium(uint8_t node_idx, uint8_t mat_idx, int seg_u, int seg_v) {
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

                // Base cranial proportions: broad domed top, gently tapered lower temple/base
                float px = sx * 0.275f;
                float py = 0.068f + sy * 0.258f;
                float pz = -0.025f + sz * 0.242f;

                // Subtle wide parietal dome on upper hemisphere
                const float upper_dome = smooth01((sy - 0.05f) / 0.65f);
                px *= 1.0f + 0.075f * upper_dome;
                pz *= 1.0f + 0.045f * upper_dome;

                // Crisp temporal narrowing on the lower-front sides for real skull silhouette
                const float temple_x = smooth01((std::fabs(sx) - 0.52f) / 0.42f);
                const float temple_y = 1.0f - smooth01((std::fabs(sy + 0.14f)) / 0.44f);
                const float temple_z = smooth01((sz + 0.20f) / 0.70f);
                px *= 1.0f - 0.16f * temple_x * temple_y * temple_z;

                // Taper lower occipital base smoothly into the upper jaw/neck
                const float lower_taper = smooth01((-sy - 0.25f) / 0.68f);
                px *= 1.0f - 0.28f * lower_taper;
                pz *= 1.0f - 0.18f * lower_taper;

                // Slight forehead fullness above the eye sockets
                const float brow_band = (1.0f - smooth01(std::fabs(sy - 0.22f) / 0.32f)) *
                                        smooth01((sz - 0.45f) / 0.50f);
                pz += 0.020f * brow_band;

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

    /// Adds a tapered cylindrical bone/strut segment from `a` to `b` with outward CCW winding.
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
            // (a1 - a0) x (b0 - a0) = (+u) x (+f) = +r (strictly outward CCW)
            cpu_.indices.push_back(a0); cpu_.indices.push_back(a1); cpu_.indices.push_back(b0);
            cpu_.indices.push_back(a1); cpu_.indices.push_back(b1); cpu_.indices.push_back(b0);
        }
    }

    /// Adds an anatomically tapered horizontal femur centered at (0, 0, 0) along local X
    /// with paired condyle knuckle bulbs at both ends (x = -0.50 and x = +0.50).
    void add_femur(uint8_t node_idx, uint8_t mat_idx) {
        static constexpr float kStationsX[7] = {
            -0.46f, -0.34f, -0.17f, 0.00f, +0.17f, +0.34f, +0.46f
        };
        static constexpr float kStationsR[7] = {
            0.068f, 0.052f, 0.044f, 0.041f, 0.044f, 0.052f, 0.068f
        };
        constexpr int kSides = 12;
        const uint32_t base = static_cast<uint32_t>(cpu_.vertices.size());

        // Shaft axis is +X, orthonormal radial plane is (Y, Z) with +Y x +Z = +X? Wait:
        // Let r = (0, 1, 0), u = (0, 0, 1), f = (1, 0, 0): u x f = (0,0,1) x (1,0,0) = (0,1,0) = +r!
        for (int st = 0; st < 7; ++st) {
            const float x = kStationsX[st];
            const float rad = kStationsR[st];
            // Compute axial slope for smooth flared-shaft normals
            const float dr = (st == 0) ? (kStationsR[1] - kStationsR[0]) / (kStationsX[1] - kStationsX[0])
                           : (st == 6) ? (kStationsR[6] - kStationsR[5]) / (kStationsX[6] - kStationsX[5])
                           : (kStationsR[st + 1] - kStationsR[st - 1]) / (kStationsX[st + 1] - kStationsX[st - 1]);
            for (int s = 0; s < kSides; ++s) {
                const float ang = kTwoPi * (static_cast<float>(s) / static_cast<float>(kSides));
                const float cy = std::cos(ang);
                const float cz = std::sin(ang);
                const Vec3 pos{x, cy * rad, cz * rad * 0.92f};
                const Vec3 nrm = normalize3({-dr, cy, cz / 0.92f});
                push_vertex(pos, nrm, node_idx, mat_idx);
            }
        }
        for (int st = 0; st < 6; ++st) {
            const uint32_t r0 = base + static_cast<uint32_t>(st * kSides);
            const uint32_t r1 = r0 + static_cast<uint32_t>(kSides);
            for (int s = 0; s < kSides; ++s) {
                const uint32_t next = static_cast<uint32_t>((s + 1) % kSides);
                const uint32_t a0 = r0 + static_cast<uint32_t>(s);
                const uint32_t a1 = r0 + next;
                const uint32_t b0 = r1 + static_cast<uint32_t>(s);
                const uint32_t b1 = r1 + next;
                cpu_.indices.push_back(a0); cpu_.indices.push_back(a1); cpu_.indices.push_back(b0);
                cpu_.indices.push_back(a1); cpu_.indices.push_back(b1); cpu_.indices.push_back(b0);
            }
        }

        // Paired sculpted condyle knuckle bulbs at both ends (iconic X-bone silhouette)
        for (float side : {-1.0f, +1.0f}) {
            add_ellipsoid({side * 0.445f, 0.0f, 0.0f}, {0.062f, 0.072f, 0.060f}, {0.0f, 0.0f, 0.0f},
                          node_idx, mat_idx, 10, 6);
            add_ellipsoid({side * 0.505f, +0.052f, 0.0f}, {0.074f, 0.068f, 0.066f}, {0.0f, 0.0f, side * 0.18f},
                          node_idx, mat_idx, 10, 7);
            add_ellipsoid({side * 0.505f, -0.052f, 0.0f}, {0.074f, 0.068f, 0.066f}, {0.0f, 0.0f, -side * 0.18f},
                          node_idx, mat_idx, 10, 7);
        }
    }

    /// Adds a compact angular faceted bone shard centered around local (0, 0, 0).
    void add_bone_shard(Vec3 radii, Vec3 tilt, uint8_t node_idx, uint8_t mat_idx) {
        add_ellipsoid({0.0f, 0.0f, 0.0f}, radii, tilt, node_idx, mat_idx, 7, 5);
        add_ellipsoid({radii.x * 0.45f, radii.y * 0.25f, 0.0f},
                      {radii.x * 0.62f, radii.y * 0.55f, radii.z * 0.70f},
                      {tilt.x + 0.3f, tilt.y - 0.2f, tilt.z + 0.5f},
                      node_idx, mat_idx, 6, 4);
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
        // Stitch seam vertices (iu == 0 and iu == seg_u) so no lighting crease appears at theta = 0
        for (int iv = 0; iv <= seg_v; ++iv) {
            const size_t left = static_cast<size_t>(iv) * stride;
            const size_t right = left + static_cast<size_t>(seg_u);
            const Vec3 merged = accum[left] + accum[right];
            accum[left] = merged;
            accum[right] = merged;
        }
        // Average north and south pole normals across the whole ring so the dome top has zero pinch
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
        for (size_t k = 0; k < count; ++k) {
            const Vec3 n = normalize3(accum[k]);
            cpu_.vertices[v_begin + static_cast<uint32_t>(k)].nx = n.x;
            cpu_.vertices[v_begin + static_cast<uint32_t>(k)].ny = n.y;
            cpu_.vertices[v_begin + static_cast<uint32_t>(k)].nz = n.z;
        }
    }

    BakedGltfCpu& cpu_;
};

// Evaluates all 8 node transforms for rest pose (variant < 0) or Stage 2 clip (variant 0..3, s in [0, 1]).
std::array<Mat3x4, kDeathSkullNodeCount> eval_pose(int variant, float s) noexcept {
    std::array<Mat3x4, kDeathSkullNodeCount> out{};

    // Emblem shared pivot: tilts back -28 deg around X toward the 53 deg oblique camera.
    float emb_tx = 0.0f;
    float emb_ty = 0.0f;
    float emb_tz = 0.0f;
    float emb_rx = kEmblemTiltX;
    float emb_ry = 0.0f;
    float emb_rz = 0.0f;
    float emb_scale = 1.0f;

    // Crossed-femur scissor opening angle during pop-in
    float cross_ang = kFemurCrossAngle;

    // Per-node overrides applied in emblem space or world space during disintegration
    Vec3 skull_off{0.0f, 0.0f, 0.0f};
    Vec3 skull_rot{0.0f, 0.0f, 0.0f};
    float skull_sc = 1.0f;

    Vec3 jaw_off{0.0f, 0.0f, 0.0f};
    float jaw_open_rx = 0.04f;  // subtle menacing grin gap at rest
    float jaw_rot_y = 0.0f;
    float jaw_rot_z = 0.0f;
    float jaw_sc = 1.0f;

    std::array<Vec3, 2> bone_off{{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}};
    std::array<Vec3, 2> bone_rot{{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}}};
    std::array<float, 2> bone_sc{1.0f, 1.0f};

    std::array<Vec3, 4> shard_pos{{
        {0.0f, kSkullCenterY, 0.0f},
        {0.0f, kSkullCenterY, 0.0f},
        {0.0f, kSkullCenterY, 0.0f},
        {0.0f, kSkullCenterY, 0.0f}
    }};
    std::array<Vec3, 4> shard_rot{};
    std::array<float, 4> shard_sc{
        kDeathSkullMinSafeScale, kDeathSkullMinSafeScale,
        kDeathSkullMinSafeScale, kDeathSkullMinSafeScale
    };

    if (variant >= 0) {
        s = clamp01(s);

        // 1. Shared Elastic Pop-In (s = 0.00..0.22): emerges out of the smoke puff right over the fallen ant
        if (s < 0.22f) {
            const float p = s / 0.22f;
            const float rise = smooth01(p);
            const float overshoot = std::sin(p * kPi) * 0.24f * (1.0f - 0.35f * p);
            emb_scale = std::max(0.06f, lerpf(0.06f, 1.0f, rise) + overshoot);
            emb_ty = lerpf(-0.14f, 0.0f, rise) + std::sin(p * kPi) * 0.07f;
            emb_rz = std::sin(p * kTwoPi) * 0.14f * (1.0f - p);
            cross_ang = lerpf(0.18f, kFemurCrossAngle, smooth01(p / 0.85f));
        }

        // 2. Living Hold Accent (s = 0.22..0.60) + 3. Distinct Variant Disintegrations (s = 0.60..1.00)
        const float hold_u = clamp01((s - 0.22f) / 0.38f);
        const float d_lin = clamp01((s - 0.60f) / 0.40f);
        const float d_sm = smooth01(d_lin);

        static constexpr float kShardDirX[4] = {-0.88f, +0.92f, -0.68f, +0.74f};
        static constexpr float kShardDirZ[4] = {+0.54f, +0.46f, -0.62f, -0.58f};

        if (variant == 0) {
            // death1 (0.92s): rattle + jaw drop + radial outward scatter of crossbones & shards
            if (s >= 0.22f && s < 0.60f) {
                const float rattle_env = smooth01((hold_u - 0.55f) / 0.45f);
                emb_rz += std::sin(hold_u * 6.0f * kPi) * 0.09f * rattle_env;
                jaw_open_rx += 0.12f * rattle_env * (0.5f + 0.5f * std::sin(hold_u * 8.0f * kPi));
            }
            if (d_lin > 0.0f) {
                const float shrink = 1.0f - smooth01((d_lin - 0.24f) / 0.76f);
                const float rattle = std::sin(d_lin * 5.0f * kPi) * (1.0f - d_lin);
                skull_off = {0.0f, 0.14f * std::sin(d_lin * kPi) - 0.10f * d_sm, -0.05f * d_sm};
                skull_rot = {-0.26f * d_sm, 0.22f * rattle, 0.28f * d_sm + 0.18f * rattle};
                skull_sc = std::max(kDeathSkullMinSafeScale, shrink);

                jaw_open_rx += 0.64f * smooth01(d_lin / 0.45f);
                jaw_off = {0.06f * d_sm, -0.18f * d_sm, 0.20f * d_sm};
                jaw_rot_y = -0.35f * d_sm;
                jaw_rot_z = 0.42f * d_sm;
                jaw_sc = std::max(kDeathSkullMinSafeScale, 1.0f - smooth01((d_lin - 0.16f) / 0.84f));

                for (size_t bi = 0u; bi < 2u; ++bi) {
                    const float dir = (bi == 0u) ? +1.0f : -1.0f;
                    const float arc_y = 0.24f * std::sin(d_lin * kPi) - 0.12f * d_sm;
                    bone_off[bi] = {dir * 0.46f * d_sm, arc_y, (bi == 0u ? 0.16f : -0.18f) * d_sm};
                    bone_rot[bi] = {dir * 0.42f * d_sm, dir * 0.78f * d_sm, dir * 1.15f * d_sm};
                    bone_sc[bi] = std::max(kDeathSkullMinSafeScale, 1.0f - smooth01((d_lin - 0.20f) / 0.80f));
                }

                const float sh_pop = smooth01(d_lin / 0.16f) * (1.0f - smooth01((d_lin - 0.34f) / 0.66f));
                for (size_t si = 0u; si < 4u; ++si) {
                    const float dist = 0.56f * std::pow(d_lin, 0.72f);
                    const float y = std::max(0.08f, kSkullCenterY + 0.34f * std::sin(d_lin * kPi) - 0.32f * d_lin * d_lin);
                    shard_pos[si] = {kShardDirX[si] * dist, y, kShardDirZ[si] * dist};
                    shard_rot[si] = {
                        (si % 2u == 0u ? 1.0f : -1.0f) * 2.2f * d_lin,
                        (si < 2u ? 1.0f : -1.0f) * 1.8f * d_lin,
                        (si % 2u == 0u ? -1.0f : 1.0f) * 2.4f * d_lin
                    };
                    shard_sc[si] = std::max(kDeathSkullMinSafeScale, sh_pop * (0.95f + 0.12f * static_cast<float>(si % 2u)));
                }
            }
        } else if (variant == 1) {
            // death2 (1.00s): gentle ethereal sway & upward spirit ascent (+1.25 Y) shrinking cleanly away
            if (s >= 0.22f && s < 0.60f) {
                emb_ty += 0.055f * std::sin(hold_u * kPi);
                emb_rz += 0.065f * std::sin(hold_u * kTwoPi);
            }
            if (d_lin > 0.0f) {
                const float ascent = std::pow(d_lin, 1.12f);
                const float fade = 1.0f - smooth01((d_lin - 0.22f) / 0.78f);
                emb_tx += 0.13f * std::sin(d_lin * 2.4f * kPi) * (1.0f - 0.45f * d_lin);
                emb_ty += 1.25f * ascent;
                emb_rz += 0.16f * std::cos(d_lin * 2.4f * kPi) * (1.0f - 0.3f * d_lin);
                emb_ry += 0.36f * std::sin(d_lin * 1.6f * kPi) * (1.0f - 0.4f * d_lin);
                emb_scale *= std::max(kDeathSkullMinSafeScale, fade);

                // Crossbones lag gently below the ascending spirit skull
                for (size_t bi = 0u; bi < 2u; ++bi) {
                    const float dir = (bi == 0u) ? +1.0f : -1.0f;
                    bone_off[bi] = {dir * 0.14f * d_sm, -0.18f * d_sm, 0.0f};
                    bone_rot[bi] = {0.0f, 0.0f, dir * 0.26f * d_sm};
                }

                // Ethereal floating spirit bone-motes spiraling gently upward
                const float sh_pop = smooth01(d_lin / 0.18f) * (1.0f - smooth01((d_lin - 0.38f) / 0.62f));
                for (size_t si = 0u; si < 4u; ++si) {
                    const float ang = static_cast<float>(si) * (0.5f * kPi) + d_lin * 2.8f;
                    const float rad = lerpf(0.16f, 0.36f, d_sm);
                    const float y = kSkullCenterY + 1.30f * ascent + 0.14f * (static_cast<float>(si) - 1.0f) * d_sm;
                    shard_pos[si] = {std::cos(ang) * rad, y, std::sin(ang) * rad};
                    shard_rot[si] = {0.8f * d_lin, ang, 0.6f * d_lin};
                    shard_sc[si] = std::max(kDeathSkullMinSafeScale, sh_pop * 0.72f);
                }
            }
        } else if (variant == 2) {
            // death3 (0.98s): crossbones drop & splay flat on the ground, skull tumbles/collapses down flat
            if (s >= 0.22f && s < 0.60f) {
                const float shiver = smooth01((hold_u - 0.50f) / 0.50f);
                emb_rz += std::sin(hold_u * 7.0f * kPi) * 0.075f * shiver;
            }
            if (d_lin > 0.0f) {
                const float drop = smooth01(d_lin / 0.48f);
                const float bounce = std::sin(clamp01((d_lin - 0.36f) / 0.26f) * kPi) * 0.06f * (d_lin >= 0.36f && d_lin <= 0.62f ? 1.0f : 0.0f);
                const float shrink = 1.0f - smooth01((d_lin - 0.44f) / 0.56f);

                // Skull collapses downward onto the dirt (keeps lowest point >= 0.04 above ground)
                skull_off = {0.06f * drop, -0.28f * drop + bounce, 0.10f * drop};
                skull_rot = {0.58f * drop, 0.28f * drop, 0.44f * drop};
                skull_sc = std::max(kDeathSkullMinSafeScale, shrink);

                jaw_open_rx += 0.48f * drop;
                jaw_off = {-0.08f * drop, -0.24f * drop, 0.22f * drop};
                jaw_rot_y = 0.38f * drop;
                jaw_rot_z = -0.32f * drop;
                jaw_sc = std::max(kDeathSkullMinSafeScale, shrink);

                // Crossbones drop & splay horizontally flat on the ground plane
                for (size_t bi = 0u; bi < 2u; ++bi) {
                    const float dir = (bi == 0u) ? +1.0f : -1.0f;
                    bone_off[bi] = {dir * 0.22f * drop, -0.32f * drop, (bi == 0u ? 0.14f : -0.10f) * drop};
                    bone_rot[bi] = {-1.02f * drop, dir * 0.34f * drop, dir * 0.45f * drop};
                    bone_sc[bi] = std::max(kDeathSkullMinSafeScale, shrink);
                }

                // Bone dust pebbles skittering flat across the ground
                const float sh_pop = smooth01(d_lin / 0.22f) * (1.0f - smooth01((d_lin - 0.46f) / 0.54f));
                for (size_t si = 0u; si < 4u; ++si) {
                    const float dist = 0.44f * smooth01(d_lin / 0.72f);
                    const float y = std::max(0.07f, 0.24f * (1.0f - drop) + 0.08f + 0.08f * std::sin(d_lin * kPi));
                    shard_pos[si] = {kShardDirX[si] * dist, y, kShardDirZ[si] * dist};
                    shard_rot[si] = {1.5f * d_lin, 1.2f * d_lin, (si % 2u == 0u ? 1.0f : -1.0f) * 1.8f * d_lin};
                    shard_sc[si] = std::max(kDeathSkullMinSafeScale, sh_pop * 0.85f);
                }
            }
        } else {
            // death4 (0.60s): snappy pop-in, quick wobble, and brisk upward shrink-poof vanish
            if (s >= 0.22f && s < 0.60f) {
                emb_rz += std::sin(hold_u * 3.0f * kPi) * 0.11f;
                emb_scale *= 1.0f + 0.06f * std::sin(hold_u * 2.0f * kPi);
            }
            if (d_lin > 0.0f) {
                const float puff = std::sin(clamp01(d_lin / 0.28f) * kPi) * 0.14f;
                const float vanish = 1.0f - smooth01((d_lin - 0.16f) / 0.84f);
                emb_ty += 0.56f * d_lin * d_lin;
                emb_ry += 1.45f * d_sm;
                emb_rz += 0.24f * std::sin(d_lin * 3.0f * kPi) * (1.0f - d_lin);
                emb_scale = std::max(kDeathSkullMinSafeScale, (emb_scale + puff) * vanish);

                const float sh_pop = smooth01(d_lin / 0.16f) * (1.0f - smooth01((d_lin - 0.28f) / 0.72f));
                for (size_t si = 0u; si < 4u; ++si) {
                    const float dist = 0.42f * std::pow(d_lin, 0.65f);
                    const float y = kSkullCenterY + 0.36f * d_lin + 0.16f * std::sin(d_lin * kPi);
                    shard_pos[si] = {kShardDirX[si] * dist, y, kShardDirZ[si] * dist};
                    shard_rot[si] = {2.0f * d_lin, -1.6f * d_lin, 2.2f * d_lin};
                    shard_sc[si] = std::max(kDeathSkullMinSafeScale, sh_pop * 0.88f);
                }
            }
        }
    }

    // Build shared emblem parent transform centered around (0, kCrossCenterY, 0)
    const Vec3 pivot{0.0f, kCrossCenterY, 0.0f};
    const Mat3x4 emb_m = make_trs({pivot.x + emb_tx, pivot.y + emb_ty, pivot.z + emb_tz},
                                  emb_rx, emb_ry, emb_rz, emb_scale);

    // Node 0: Cranium + upper face/teeth (relative to emblem pivot)
    const Vec3 skull_rel{skull_off.x, (kSkullCenterY - kCrossCenterY) + skull_off.y, kSkullCenterZ + skull_off.z};
    out[0] = mul_mat3x4(emb_m, make_trs(skull_rel, skull_rot.x, skull_rot.y, skull_rot.z, skull_sc));

    // Node 1: Articulated mandible / lower jaw hinged cleanly underneath maxilla
    const Vec3 jaw_rel{jaw_off.x, (kJawHingeY - kCrossCenterY) + jaw_off.y, kJawHingeZ + jaw_off.z};
    out[1] = mul_mat3x4(emb_m, make_trs(jaw_rel, jaw_open_rx, jaw_rot_y, jaw_rot_z, jaw_sc));

    // Node 2: Crossed femur A (/) slightly closer to skull
    const Vec3 f0_rel{bone_off[0].x, bone_off[0].y, kFemurFrontZ + bone_off[0].z};
    out[2] = mul_mat3x4(emb_m, make_trs(f0_rel, bone_rot[0].x, bone_rot[0].y, +cross_ang + bone_rot[0].z, bone_sc[0]));

    // Node 3: Crossed femur B (\) cleanly offset in -Z behind Node 2 to eliminate Z-fighting
    const Vec3 f1_rel{bone_off[1].x, bone_off[1].y, kFemurBackZ + bone_off[1].z};
    out[3] = mul_mat3x4(emb_m, make_trs(f1_rel, bone_rot[1].x, bone_rot[1].y, -cross_ang + bone_rot[1].z, bone_sc[1]));

    // Nodes 4..7: Bone shards in world-aligned model space
    for (size_t si = 0u; si < 4u; ++si) {
        out[4u + si] = make_trs(
            shard_pos[si], shard_rot[si].x, shard_rot[si].y, shard_rot[si].z, shard_sc[si]);
    }

    return out;
}

void write_pose_row(BakedGltfCpu& cpu, uint32_t row,
                    const std::array<Mat3x4, kDeathSkullNodeCount>& mats) {
    const size_t row_off = static_cast<size_t>(row) * kDeathSkullNodeCount * 12u;
    for (uint32_t n = 0; n < kDeathSkullNodeCount; ++n) {
        float* dst = cpu.pose_rgba32f.data() + row_off + static_cast<size_t>(n) * 12u;
        for (int k = 0; k < 12; ++k) {
            dst[k] = mats[n].m[k];
        }
    }
}

}  // namespace

BakedGltfCpu build_death_skull_cpu() {
    BakedGltfCpu cpu{};
    cpu.material_count = kDeathSkullMaterialCount;
    cpu.node_count = kDeathSkullNodeCount;

    auto set_vec4 = [](float dst[4], float x, float y, float z, float w) noexcept {
        dst[0] = x; dst[1] = y; dst[2] = z; dst[3] = w;
    };

    // 3 strictly neutral PBR materials (team_slot = 0 on every vertex; matKind = 0 neutral dielectric)
    // mat 0: sculpted warm ivory bone (bright skull face, teeth, bone shards)
    set_vec4(cpu.material_ubo.base_color[0], 0.88f, 0.84f, 0.75f, 1.0f);
    set_vec4(cpu.material_ubo.pbr[0],        0.02f, 0.36f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.emissive[0],   0.0f, 0.0f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.tex_layers[0], 0.0f, 0.0f, 0.0f, 0.0f);

    // mat 1: deep matte charcoal-black cavities (bold eye sockets, nasal cavity, tooth grooves)
    set_vec4(cpu.material_ubo.base_color[1], 0.008f, 0.009f, 0.012f, 1.0f);
    set_vec4(cpu.material_ubo.pbr[1],        0.00f, 0.94f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.emissive[1],   0.0f, 0.0f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.tex_layers[1], 0.0f, 0.0f, 0.0f, 0.0f);

    // mat 2: warm shaded ivory (crossed femurs behind/below skull + shaded jaw underside)
    set_vec4(cpu.material_ubo.base_color[2], 0.68f, 0.62f, 0.52f, 1.0f);
    set_vec4(cpu.material_ubo.pbr[2],        0.02f, 0.44f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.emissive[2],   0.0f, 0.0f, 0.0f, 0.0f);
    set_vec4(cpu.material_ubo.tex_layers[2], 0.0f, 0.0f, 0.0f, 0.0f);

    MeshBuilder mb(cpu);

    // =========================================================================
    // Node 0: Sculpted Cranium, Brow Ridge, Cheekbones, Maxilla, Teeth & Sockets
    // =========================================================================
    mb.add_sculpted_cranium(0u, 0u, 20, 14);

    // Prominent supraorbital brow arches + glabella keystone (bold scowl framing the eye sockets)
    mb.add_ellipsoid({-0.098f, +0.078f, +0.188f}, {0.095f, 0.042f, 0.064f},
                     {0.08f, -0.22f, -0.16f}, 0u, 0u, 10, 6);
    mb.add_ellipsoid({+0.098f, +0.078f, +0.188f}, {0.095f, 0.042f, 0.064f},
                     {0.08f, +0.22f, +0.16f}, 0u, 0u, 10, 6);
    mb.add_ellipsoid({0.0f, +0.068f, +0.200f}, {0.056f, 0.044f, 0.056f},
                     {0.0f, 0.0f, 0.0f}, 0u, 0u, 8, 5);

    // Sculpted zygomatic cheekbones + shaded zygomatic arches curving back toward temples
    mb.add_ellipsoid({-0.176f, -0.052f, +0.148f}, {0.090f, 0.062f, 0.082f},
                     {0.0f, -0.32f, +0.14f}, 0u, 0u, 10, 6);
    mb.add_ellipsoid({+0.176f, -0.052f, +0.148f}, {0.090f, 0.062f, 0.082f},
                     {0.0f, +0.32f, -0.14f}, 0u, 0u, 10, 6);
    mb.add_tapered_tube({-0.190f, -0.048f, +0.125f}, {-0.212f, -0.022f, -0.045f},
                        0.036f, 0.028f, 0u, 2u, 8);
    mb.add_tapered_tube({+0.190f, -0.048f, +0.125f}, {+0.212f, -0.022f, -0.045f},
                        0.036f, 0.028f, 0u, 2u, 8);

    // Nasal bridge ridge catching specular light cleanly between the two dark eyes
    mb.add_ellipsoid({0.0f, -0.014f, +0.220f}, {0.026f, 0.038f, 0.034f},
                     {-0.18f, 0.0f, 0.0f}, 0u, 0u, 8, 5);

    // Large, unmistakable deep matte charcoal-black oval eye sockets (positioned proudly so
    // they read with crisp high contrast at both 1.0x gameplay zoom and 2.4x close-up!)
    mb.add_ellipsoid({-0.102f, -0.002f, +0.198f}, {0.082f, 0.068f, 0.056f},
                     {0.04f, -0.26f, -0.10f}, 0u, 1u, 12, 8);
    mb.add_ellipsoid({+0.102f, -0.002f, +0.198f}, {0.082f, 0.068f, 0.056f},
                     {0.04f, +0.26f, +0.10f}, 0u, 1u, 12, 8);

    // Thin bright ivory lower orbital rims framing the bottom edge of each black socket
    mb.add_ellipsoid({-0.112f, -0.066f, +0.192f}, {0.068f, 0.022f, 0.042f},
                     {0.0f, -0.24f, +0.10f}, 0u, 0u, 8, 5);
    mb.add_ellipsoid({+0.112f, -0.066f, +0.192f}, {0.068f, 0.022f, 0.042f},
                     {0.0f, +0.24f, -0.10f}, 0u, 0u, 8, 5);

    // Crisp inverted-heart dark nasal cavity dead-center below the eye sockets
    mb.add_ellipsoid({0.0f, -0.056f, +0.228f}, {0.025f, 0.036f, 0.028f},
                     {0.0f, 0.0f, 0.0f}, 0u, 1u, 8, 6);
    mb.add_ellipsoid({-0.022f, -0.084f, +0.226f}, {0.024f, 0.036f, 0.028f},
                     {0.0f, -0.10f, +0.22f}, 0u, 1u, 8, 6);
    mb.add_ellipsoid({+0.022f, -0.084f, +0.226f}, {0.024f, 0.036f, 0.028f},
                     {0.0f, +0.10f, -0.22f}, 0u, 1u, 8, 6);

    // Maxilla (upper jaw bone) + dark mouth cavity backing plate
    mb.add_ellipsoid({0.0f, -0.132f, +0.134f}, {0.156f, 0.072f, 0.108f},
                     {0.0f, 0.0f, 0.0f}, 0u, 0u, 12, 8);
    mb.add_ellipsoid({0.0f, -0.186f, +0.128f}, {0.136f, 0.064f, 0.088f},
                     {0.0f, 0.0f, 0.0f}, 0u, 1u, 10, 6);

    // 6 gleaming ivory upper teeth arranged along a curved dental arch
    static constexpr float kUpperToothX[6] = {-0.108f, -0.066f, -0.023f, +0.023f, +0.066f, +0.108f};
    static constexpr float kUpperToothZ[6] = {+0.184f, +0.212f, +0.226f, +0.226f, +0.212f, +0.184f};
    for (int i = 0; i < 6; ++i) {
        const float yaw_t = (kUpperToothX[i] / 0.11f) * 0.42f;
        mb.add_ellipsoid({kUpperToothX[i], -0.196f, kUpperToothZ[i]},
                         {0.017f, 0.044f, 0.024f}, {0.0f, yaw_t, 0.0f}, 0u, 0u, 7, 5);
    }
    // 5 crisp dark vertical tooth-divider grooves so the grin reads cleanly from oblique distance
    static constexpr float kUpperGrooveX[5] = {-0.088f, -0.045f, 0.000f, +0.045f, +0.088f};
    static constexpr float kUpperGrooveZ[5] = {+0.198f, +0.220f, +0.230f, +0.220f, +0.198f};
    for (int i = 0; i < 5; ++i) {
        mb.add_ellipsoid({kUpperGrooveX[i], -0.196f, kUpperGrooveZ[i]},
                         {0.0085f, 0.046f, 0.022f}, {0.0f, 0.0f, 0.0f}, 0u, 1u, 6, 4);
    }

    // =========================================================================
    // Node 1: Articulated Lower Jaw / Mandible (local origin = mandibular hinge)
    // =========================================================================
    // Bright ivory chin front + shaded warm ivory jaw rami & underside keel
    mb.add_ellipsoid({0.0f, -0.128f, +0.132f}, {0.118f, 0.052f, 0.066f},
                     {0.0f, 0.0f, 0.0f}, 1u, 0u, 10, 7);
    mb.add_ellipsoid({0.0f, -0.146f, +0.100f}, {0.124f, 0.036f, 0.072f},
                     {0.0f, 0.0f, 0.0f}, 1u, 2u, 10, 6);
    mb.add_tapered_tube({-0.136f, -0.010f, +0.005f}, {-0.122f, -0.118f, +0.055f},
                        0.034f, 0.038f, 1u, 2u, 8);
    mb.add_tapered_tube({+0.136f, -0.010f, +0.005f}, {+0.122f, -0.118f, +0.055f},
                        0.034f, 0.038f, 1u, 2u, 8);
    mb.add_tapered_tube({-0.122f, -0.118f, +0.055f}, {-0.076f, -0.130f, +0.135f},
                        0.038f, 0.034f, 1u, 2u, 8);
    mb.add_tapered_tube({+0.122f, -0.118f, +0.055f}, {+0.076f, -0.130f, +0.135f},
                        0.038f, 0.034f, 1u, 2u, 8);
    // Dark inner jaw cavity + 4 gleaming lower teeth with crisp dividers
    mb.add_ellipsoid({0.0f, -0.094f, +0.098f}, {0.102f, 0.032f, 0.056f},
                     {0.0f, 0.0f, 0.0f}, 1u, 1u, 8, 5);
    static constexpr float kLowerToothX[4] = {-0.068f, -0.023f, +0.023f, +0.068f};
    static constexpr float kLowerToothZ[4] = {+0.162f, +0.178f, +0.178f, +0.162f};
    for (int i = 0; i < 4; ++i) {
        mb.add_ellipsoid({kLowerToothX[i], -0.086f, kLowerToothZ[i]},
                         {0.016f, 0.034f, 0.022f}, {0.0f, 0.0f, 0.0f}, 1u, 0u, 7, 5);
    }
    static constexpr float kLowerGrooveX[3] = {-0.045f, 0.000f, +0.045f};
    static constexpr float kLowerGrooveZ[3] = {+0.172f, +0.182f, +0.172f};
    for (int i = 0; i < 3; ++i) {
        mb.add_ellipsoid({kLowerGrooveX[i], -0.086f, kLowerGrooveZ[i]},
                         {0.008f, 0.036f, 0.020f}, {0.0f, 0.0f, 0.0f}, 1u, 1u, 6, 4);
    }

    // =========================================================================
    // Nodes 2 & 3: Two Crossed Femurs (warm shaded ivory mat 2)
    // =========================================================================
    mb.add_femur(2u, 2u);
    mb.add_femur(3u, 2u);

    // =========================================================================
    // Nodes 4..7: Four Sculpted Bone Shards (warm ivory mat 0)
    // =========================================================================
    mb.add_bone_shard({0.072f, 0.046f, 0.044f}, {0.20f, 0.30f, -0.15f}, 4u, 0u);
    mb.add_bone_shard({0.064f, 0.052f, 0.040f}, {-0.25f, 0.40f, 0.22f}, 5u, 0u);
    mb.add_bone_shard({0.078f, 0.042f, 0.046f}, {0.15f, -0.35f, 0.30f}, 6u, 0u);
    mb.add_bone_shard({0.062f, 0.048f, 0.048f}, {-0.18f, -0.28f, -0.26f}, 7u, 0u);

    cpu.batches.push_back(BakedBatch{0u, static_cast<uint32_t>(cpu.indices.size()), false, false});
    cpu.bbox_min = {-0.58f, 0.00f, -0.42f};
    cpu.bbox_max = {+0.58f, 0.96f, +0.42f};

    // =========================================================================
    // Bake Row 0 (Rest Pose) + 4 GPU Pose Clips (death1..death4 at 30 fps)
    // =========================================================================
    static constexpr const char* kClipNames[kDeathSkullClipCount] = {
        "Death1", "Death2", "Death3", "Death4"
    };
    static constexpr const char* kClipKeys[kDeathSkullClipCount] = {
        "death1", "death2", "death3", "death4"
    };

    std::array<uint32_t, kDeathSkullClipCount> clip_frames{};
    uint32_t total_rows = 1u;  // row 0 = rest pose
    for (uint32_t c = 0; c < kDeathSkullClipCount; ++c) {
        const float dur_sec = static_cast<float>(ants::sim::effect_spec::kDeathMs[c]) * 0.001f;
        const uint32_t frames = static_cast<uint32_t>(std::lround(dur_sec * kClipFps)) + 1u;
        clip_frames[c] = std::max<uint32_t>(frames, 2u);
        total_rows += clip_frames[c];
    }

    cpu.pose_rows = total_rows;
    cpu.pose_rgba32f.assign(static_cast<size_t>(total_rows) * kDeathSkullNodeCount * 12u, 0.0f);

    // Row 0: crisp bold rest pose
    write_pose_row(cpu, 0u, eval_pose(-1, 0.0f));

    uint32_t cur_row = 1u;
    for (uint32_t c = 0; c < kDeathSkullClipCount; ++c) {
        const float dur_sec = static_cast<float>(ants::sim::effect_spec::kDeathMs[c]) * 0.001f;
        const uint32_t frames = clip_frames[c];
        BakedClip clip{};
        clip.name = kClipNames[c];
        clip.key_lower = kClipKeys[c];
        clip.start_row = cur_row;
        clip.frame_count = frames;
        clip.duration = dur_sec;
        clip.sample_fps = kClipFps;
        cpu.clips.push_back(std::move(clip));

        for (uint32_t f = 0; f < frames; ++f) {
            const float s = static_cast<float>(f) / static_cast<float>(frames - 1u);
            write_pose_row(cpu, cur_row + f, eval_pose(static_cast<int>(c), s));
        }
        cur_row += frames;
    }

    return cpu;
}

}  // namespace ants::app::render3d
