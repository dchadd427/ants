// Epic #339 Stage 2 Milestone C: GPU-free helpers of the SDL_GPU live-world bridge (gpu3d_world.hpp):
// procedural fallback meshes, GLB -> Gpu3DModelVertex conversion, the level heightfield / water mask,
// procedural terrain albedo, clip selection and the canvas placement math. Unit-tested headlessly.

#include "ants_app/render3d/gpu3d_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ants_app/canvas_layout.hpp"
#include "ants_app/render3d/gltf_asset.hpp"

namespace ants::app::render3d::gpu {
namespace {

constexpr float kPi = 3.14159265358979f;

struct Rgb {
    float r;
    float g;
    float b;
};

float srgb_to_linear(float c) noexcept {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

Rgb lin(float r, float g, float b) noexcept { return Rgb{srgb_to_linear(r), srgb_to_linear(g), srgb_to_linear(b)}; }

// Neutral base of team-slot vertices: the PBR shader tints with albedo * team * 1.6, so 1 / 1.6 reproduces
// the team color exactly.
constexpr float kTeamNeutral = 0.625f;

uint16_t to_u16(uint32_t v) noexcept { return static_cast<uint16_t>(std::min<uint32_t>(v, 0xFFFFu)); }

class MeshBuilder {
public:
    explicit MeshBuilder(Gpu3DMeshCpu& m) noexcept : m_(m) {}

    uint32_t vertex(const Vec3f& p, const Vec3f& n, const Rgb& c, uint16_t team, uint16_t mat) {
        Gpu3DModelVertex v{};
        v.pos[0] = p.x;
        v.pos[1] = p.y;
        v.pos[2] = p.z;
        const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        const float inv = len > 1e-6f ? 1.0f / len : 0.0f;
        v.normal[0] = n.x * inv;
        v.normal[1] = len > 1e-6f ? n.y * inv : 1.0f;
        v.normal[2] = n.z * inv;
        v.color[0] = team != 0u ? kTeamNeutral : c.r;
        v.color[1] = team != 0u ? kTeamNeutral : c.g;
        v.color[2] = team != 0u ? kTeamNeutral : c.b;
        v.color[3] = 1.0f;
        v.meta[0] = 0u;
        v.meta[1] = team;
        v.meta[2] = mat;
        v.meta[3] = 0u;
        m_.vertices.push_back(v);
        return static_cast<uint32_t>(m_.vertices.size() - 1u);
    }

    void tri(uint32_t a, uint32_t b, uint32_t c) {
        m_.indices.push_back(a);
        m_.indices.push_back(b);
        m_.indices.push_back(c);
    }

    // UV sphere scaled by radii (ellipsoid).
    void ellipsoid(const Vec3f& c, const Vec3f& r, const Rgb& col, uint16_t team, uint16_t mat, uint32_t seg = 12u,
                   uint32_t rings = 8u) {
        const uint32_t base = static_cast<uint32_t>(m_.vertices.size());
        for (uint32_t i = 0; i <= rings; ++i) {
            const float th = kPi * static_cast<float>(i) / static_cast<float>(rings);
            for (uint32_t j = 0; j <= seg; ++j) {
                const float ph = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(seg);
                const Vec3f d{std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph)};
                vertex(Vec3f{c.x + d.x * r.x, c.y + d.y * r.y, c.z + d.z * r.z},
                       Vec3f{d.x / std::max(r.x, 1e-4f), d.y / std::max(r.y, 1e-4f), d.z / std::max(r.z, 1e-4f)}, col,
                       team, mat);
            }
        }
        for (uint32_t i = 0; i < rings; ++i) {
            for (uint32_t j = 0; j < seg; ++j) {
                const uint32_t a = base + i * (seg + 1u) + j;
                const uint32_t b = a + seg + 1u;
                tri(a, a + 1u, b);
                tri(a + 1u, b + 1u, b);
            }
        }
    }

    // Capped cone / frustum along +Y (r1 = 0 gives a cone).
    void frustum(const Vec3f& base_c, float r0, float r1, float h, const Rgb& col, uint16_t team, uint16_t mat,
                 uint32_t seg = 12u) {
        const float slope = (r0 - r1) / std::max(h, 1e-4f);
        for (uint32_t j = 0; j < seg; ++j) {
            const float a0 = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(seg);
            const float a1 = 2.0f * kPi * static_cast<float>(j + 1u) / static_cast<float>(seg);
            const Vec3f n0{std::cos(a0), slope, std::sin(a0)};
            const Vec3f n1{std::cos(a1), slope, std::sin(a1)};
            const uint32_t p0 = vertex(Vec3f{base_c.x + r0 * std::cos(a0), base_c.y, base_c.z + r0 * std::sin(a0)}, n0, col, team, mat);
            const uint32_t p1 = vertex(Vec3f{base_c.x + r0 * std::cos(a1), base_c.y, base_c.z + r0 * std::sin(a1)}, n1, col, team, mat);
            const uint32_t p2 = vertex(Vec3f{base_c.x + r1 * std::cos(a1), base_c.y + h, base_c.z + r1 * std::sin(a1)}, n1, col, team, mat);
            const uint32_t p3 = vertex(Vec3f{base_c.x + r1 * std::cos(a0), base_c.y + h, base_c.z + r1 * std::sin(a0)}, n0, col, team, mat);
            tri(p0, p2, p1);
            tri(p0, p3, p2);
            if (r1 > 1e-4f) {
                const uint32_t top = vertex(Vec3f{base_c.x, base_c.y + h, base_c.z}, Vec3f{0.0f, 1.0f, 0.0f}, col, team, mat);
                const uint32_t t0 = vertex(Vec3f{base_c.x + r1 * std::cos(a0), base_c.y + h, base_c.z + r1 * std::sin(a0)},
                                           Vec3f{0.0f, 1.0f, 0.0f}, col, team, mat);
                const uint32_t t1 = vertex(Vec3f{base_c.x + r1 * std::cos(a1), base_c.y + h, base_c.z + r1 * std::sin(a1)},
                                           Vec3f{0.0f, 1.0f, 0.0f}, col, team, mat);
                tri(top, t1, t0);
            }
        }
    }

    // Axis-aligned box.
    void box(const Vec3f& lo, const Vec3f& hi, const Rgb& col, uint16_t team, uint16_t mat) {
        const Vec3f n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (const Vec3f& f : n) {
            Vec3f c[4];
            const Vec3f u = (std::fabs(f.y) > 0.5f) ? Vec3f{1, 0, 0} : Vec3f{0, 1, 0};
            const Vec3f v{f.y * u.z - f.z * u.y, f.z * u.x - f.x * u.z, f.x * u.y - f.y * u.x};
            const float su[4] = {-1, 1, 1, -1};
            const float sv[4] = {-1, -1, 1, 1};
            for (int k = 0; k < 4; ++k) {
                const float px = f.x + u.x * su[k] + v.x * sv[k];
                const float py = f.y + u.y * su[k] + v.y * sv[k];
                const float pz = f.z + u.z * su[k] + v.z * sv[k];
                c[k] = Vec3f{lo.x + (px * 0.5f + 0.5f) * (hi.x - lo.x), lo.y + (py * 0.5f + 0.5f) * (hi.y - lo.y),
                             lo.z + (pz * 0.5f + 0.5f) * (hi.z - lo.z)};
            }
            const uint32_t a = vertex(c[0], f, col, team, mat);
            const uint32_t b = vertex(c[1], f, col, team, mat);
            const uint32_t cc = vertex(c[2], f, col, team, mat);
            const uint32_t d = vertex(c[3], f, col, team, mat);
            tri(a, cc, b);
            tri(a, d, cc);
        }
    }

    // Thin hexagonal prism between two points (legs, antennae, stems).
    void segment(const Vec3f& p0, const Vec3f& p1, float radius, const Rgb& col, uint16_t team, uint16_t mat) {
        const Vec3f d{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (len < 1e-5f) return;
        const Vec3f a{d.x / len, d.y / len, d.z / len};
        const Vec3f ref = std::fabs(a.y) < 0.9f ? Vec3f{0, 1, 0} : Vec3f{1, 0, 0};
        Vec3f u{a.y * ref.z - a.z * ref.y, a.z * ref.x - a.x * ref.z, a.x * ref.y - a.y * ref.x};
        const float ul = std::sqrt(u.x * u.x + u.y * u.y + u.z * u.z);
        u = Vec3f{u.x / ul, u.y / ul, u.z / ul};
        const Vec3f v{a.y * u.z - a.z * u.y, a.z * u.x - a.x * u.z, a.x * u.y - a.y * u.x};
        constexpr uint32_t kSides = 6u;
        for (uint32_t j = 0; j < kSides; ++j) {
            const float a0 = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(kSides);
            const float a1 = 2.0f * kPi * static_cast<float>(j + 1u) / static_cast<float>(kSides);
            const Vec3f n0{u.x * std::cos(a0) + v.x * std::sin(a0), u.y * std::cos(a0) + v.y * std::sin(a0),
                           u.z * std::cos(a0) + v.z * std::sin(a0)};
            const Vec3f n1{u.x * std::cos(a1) + v.x * std::sin(a1), u.y * std::cos(a1) + v.y * std::sin(a1),
                           u.z * std::cos(a1) + v.z * std::sin(a1)};
            const uint32_t q0 = vertex(Vec3f{p0.x + n0.x * radius, p0.y + n0.y * radius, p0.z + n0.z * radius}, n0, col, team, mat);
            const uint32_t q1 = vertex(Vec3f{p0.x + n1.x * radius, p0.y + n1.y * radius, p0.z + n1.z * radius}, n1, col, team, mat);
            const uint32_t q2 = vertex(Vec3f{p1.x + n1.x * radius, p1.y + n1.y * radius, p1.z + n1.z * radius}, n1, col, team, mat);
            const uint32_t q3 = vertex(Vec3f{p1.x + n0.x * radius, p1.y + n0.y * radius, p1.z + n0.z * radius}, n0, col, team, mat);
            tri(q0, q1, q2);
            tri(q0, q2, q3);
        }
    }

private:
    Gpu3DMeshCpu& m_;
};

void finish_bbox(Gpu3DMeshCpu& m) noexcept {
    if (m.vertices.empty()) return;
    m.bbox_min = {m.vertices[0].pos[0], m.vertices[0].pos[1], m.vertices[0].pos[2]};
    m.bbox_max = m.bbox_min;
    for (const Gpu3DModelVertex& v : m.vertices) {
        for (size_t k = 0; k < 3u; ++k) {
            m.bbox_min[k] = std::min(m.bbox_min[k], v.pos[k]);
            m.bbox_max[k] = std::max(m.bbox_max[k], v.pos[k]);
        }
    }
}

uint64_t fnv(uint64_t h, uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (i * 8)) & 0xFFu;
        h *= 1099511628211ull;
    }
    return h;
}

uint32_t hash2(uint32_t x, uint32_t y, uint32_t seed) noexcept {
    uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// Tileable value noise in [0, 1].
float value_noise(float x, float y, uint32_t period, uint32_t seed) noexcept {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const float tx = x - fx;
    const float ty = y - fy;
    const uint32_t p = std::max(period, 1u);
    const uint32_t x0 = static_cast<uint32_t>(static_cast<int64_t>(fx) % static_cast<int64_t>(p) + p) % p;
    const uint32_t y0 = static_cast<uint32_t>(static_cast<int64_t>(fy) % static_cast<int64_t>(p) + p) % p;
    const uint32_t x1 = (x0 + 1u) % p;
    const uint32_t y1 = (y0 + 1u) % p;
    auto h = [&](uint32_t a, uint32_t b) { return static_cast<float>(hash2(a, b, seed) & 0xFFFFu) / 65535.0f; };
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sy = ty * ty * (3.0f - 2.0f * ty);
    const float a = h(x0, y0) + (h(x1, y0) - h(x0, y0)) * sx;
    const float b = h(x0, y1) + (h(x1, y1) - h(x0, y1)) * sx;
    return a + (b - a) * sy;
}

}  // namespace

// ------------------------------------------------------------------------------------------------
// Meshes
// ------------------------------------------------------------------------------------------------
const Gpu3DClip* Gpu3DMeshCpu::find_clip(const char* key) const noexcept {
    if (key == nullptr) return nullptr;
    for (const Gpu3DClip& c : clips) {
        if (c.key == key) return &c;
    }
    return nullptr;
}

Gpu3DMeshCpu make_procedural_ant_mesh(uint32_t ant_class) {
    Gpu3DMeshCpu m;
    MeshBuilder b(m);
    const uint32_t cls = ant_class % kGpuWorldAntClasses;
    // Worker, Bomber, Fire, Thief, Combat, Swimmer: abdomen / head scale and accent color.
    static constexpr float kAbdomen[kGpuWorldAntClasses] = {1.00f, 1.18f, 1.00f, 0.92f, 1.05f, 1.00f};
    static constexpr float kHead[kGpuWorldAntClasses] = {1.00f, 1.00f, 1.00f, 0.95f, 1.22f, 1.00f};
    static constexpr float kAccent[kGpuWorldAntClasses][3] = {{0.55f, 0.42f, 0.25f}, {0.25f, 0.25f, 0.27f},
                                                               {0.95f, 0.45f, 0.10f}, {0.30f, 0.25f, 0.40f},
                                                               {0.55f, 0.20f, 0.15f}, {0.20f, 0.55f, 0.75f}};
    const Rgb chitin = lin(0.16f, 0.12f, 0.10f);
    const Rgb accent = lin(kAccent[cls][0], kAccent[cls][1], kAccent[cls][2]);
    const Rgb eye = lin(0.04f, 0.04f, 0.05f);
    const float sa = kAbdomen[cls];
    const float sh = kHead[cls];
    // Body along +Z (head forward), feet at y = 0.
    b.ellipsoid(Vec3f{0.0f, 0.20f, -0.20f}, Vec3f{0.14f * sa, 0.12f * sa, 0.19f * sa}, chitin, 1u, 4u);   // abdomen (team)
    b.ellipsoid(Vec3f{0.0f, 0.20f, 0.02f}, Vec3f{0.075f, 0.07f, 0.10f}, chitin, 2u, 4u);                    // thorax (dark team)
    b.ellipsoid(Vec3f{0.0f, 0.23f, 0.17f}, Vec3f{0.085f * sh, 0.075f * sh, 0.08f * sh}, chitin, 1u, 4u);    // head (team)
    b.ellipsoid(Vec3f{0.055f * sh, 0.26f, 0.21f}, Vec3f{0.025f, 0.025f, 0.025f}, eye, 0u, 1u, 8u, 6u);
    b.ellipsoid(Vec3f{-0.055f * sh, 0.26f, 0.21f}, Vec3f{0.025f, 0.025f, 0.025f}, eye, 0u, 1u, 8u, 6u);
    b.ellipsoid(Vec3f{0.0f, 0.30f, -0.22f}, Vec3f{0.06f * sa, 0.03f, 0.08f * sa}, accent, 0u, 5u, 8u, 6u);  // class marking
    for (int side = -1; side <= 1; side += 2) {
        const float s = static_cast<float>(side);
        for (int leg = 0; leg < 3; ++leg) {
            const float z = 0.08f - 0.07f * static_cast<float>(leg);
            const Vec3f hip{0.05f * s, 0.18f, z};
            const Vec3f knee{0.17f * s, 0.24f, z + 0.03f * static_cast<float>(1 - leg)};
            const Vec3f foot{0.25f * s, 0.0f, z + 0.08f * static_cast<float>(1 - leg)};
            b.segment(hip, knee, 0.016f, chitin, 2u, 4u);
            b.segment(knee, foot, 0.013f, chitin, 2u, 4u);
        }
        b.segment(Vec3f{0.03f * s, 0.27f, 0.22f}, Vec3f{0.09f * s, 0.36f, 0.30f}, 0.008f, chitin, 2u, 4u);
        b.segment(Vec3f{0.09f * s, 0.36f, 0.30f}, Vec3f{0.12f * s, 0.33f, 0.38f}, 0.007f, chitin, 2u, 4u);
    }
    finish_bbox(m);
    return m;
}

Gpu3DMeshCpu make_procedural_item_mesh(Gpu3DItemShape shape) {
    Gpu3DMeshCpu m;
    MeshBuilder b(m);
    switch (shape) {
        case Gpu3DItemShape::Rock: {
            const Rgb stone = lin(0.50f, 0.47f, 0.42f);
            b.ellipsoid(Vec3f{0.0f, 0.16f, 0.0f}, Vec3f{0.42f, 0.30f, 0.38f}, stone, 0u, 3u, 9u, 6u);
            b.ellipsoid(Vec3f{0.22f, 0.10f, 0.18f}, Vec3f{0.18f, 0.14f, 0.16f}, lin(0.43f, 0.41f, 0.38f), 0u, 3u, 8u, 5u);
            break;
        }
        case Gpu3DItemShape::Food: {
            b.ellipsoid(Vec3f{0.0f, 0.18f, 0.0f}, Vec3f{0.24f, 0.20f, 0.24f}, lin(0.86f, 0.22f, 0.15f), 0u, 1u);
            b.ellipsoid(Vec3f{0.20f, 0.12f, 0.14f}, Vec3f{0.14f, 0.12f, 0.14f}, lin(0.95f, 0.75f, 0.20f), 0u, 1u);
            b.ellipsoid(Vec3f{-0.18f, 0.11f, 0.12f}, Vec3f{0.13f, 0.11f, 0.13f}, lin(0.45f, 0.75f, 0.25f), 0u, 1u);
            b.segment(Vec3f{0.0f, 0.36f, 0.0f}, Vec3f{0.03f, 0.46f, 0.02f}, 0.02f, lin(0.35f, 0.25f, 0.12f), 0u, 0u);
            break;
        }
        case Gpu3DItemShape::Anthill: {
            b.frustum(Vec3f{0.0f, 0.0f, 0.0f}, 1.25f, 0.30f, 0.75f, lin(0.55f, 0.40f, 0.26f), 0u, 3u, 16u);
            b.frustum(Vec3f{0.0f, 0.75f, 0.0f}, 0.30f, 0.12f, 0.12f, lin(0.20f, 0.15f, 0.10f), 0u, 3u, 12u);
            b.segment(Vec3f{0.35f, 0.70f, 0.0f}, Vec3f{0.35f, 1.55f, 0.0f}, 0.03f, lin(0.45f, 0.35f, 0.20f), 0u, 0u);
            b.box(Vec3f{0.37f, 1.22f, -0.02f}, Vec3f{0.85f, 1.52f, 0.02f}, lin(1.0f, 1.0f, 1.0f), 1u, 0u);  // team flag
            break;
        }
        case Gpu3DItemShape::Plant: {
            const Rgb stem = lin(0.20f, 0.45f, 0.15f);
            b.segment(Vec3f{0.0f, 0.0f, 0.0f}, Vec3f{0.0f, 0.55f, 0.0f}, 0.025f, stem, 0u, 3u);
            for (int i = 0; i < 5; ++i) {
                const float a = 2.0f * kPi * static_cast<float>(i) / 5.0f;
                b.ellipsoid(Vec3f{0.12f * std::cos(a), 0.60f, 0.12f * std::sin(a)}, Vec3f{0.10f, 0.03f, 0.10f},
                            lin(0.95f, 0.85f, 0.95f), 0u, 0u, 8u, 5u);
            }
            b.ellipsoid(Vec3f{0.0f, 0.62f, 0.0f}, Vec3f{0.07f, 0.05f, 0.07f}, lin(0.98f, 0.80f, 0.15f), 0u, 0u, 8u, 5u);
            b.ellipsoid(Vec3f{0.14f, 0.18f, 0.0f}, Vec3f{0.14f, 0.025f, 0.06f}, stem, 0u, 3u, 8u, 5u);
            b.ellipsoid(Vec3f{-0.13f, 0.30f, 0.03f}, Vec3f{0.13f, 0.025f, 0.06f}, stem, 0u, 3u, 8u, 5u);
            break;
        }
        case Gpu3DItemShape::PowerUp: {
            const Rgb glow = lin(0.40f, 0.85f, 1.00f);
            b.frustum(Vec3f{0.0f, 0.30f, 0.0f}, 0.20f, 0.0f, 0.26f, glow, 0u, 7u, 6u);
            b.frustum(Vec3f{0.0f, 0.30f, 0.0f}, 0.20f, 0.0f, -0.26f, glow, 0u, 7u, 6u);
            break;
        }
        case Gpu3DItemShape::Bomb: {
            b.ellipsoid(Vec3f{0.0f, 0.20f, 0.0f}, Vec3f{0.20f, 0.20f, 0.20f}, lin(1.0f, 1.0f, 1.0f), 1u, 2u);
            b.segment(Vec3f{0.0f, 0.38f, 0.0f}, Vec3f{0.05f, 0.50f, 0.0f}, 0.02f, lin(0.75f, 0.70f, 0.60f), 0u, 0u);
            break;
        }
        case Gpu3DItemShape::FireBed: {
            const Rgb ember = lin(0.85f, 0.30f, 0.06f);
            for (int i = 0; i < 4; ++i) {
                const float a = 2.0f * kPi * static_cast<float>(i) / 4.0f + 0.4f;
                b.segment(Vec3f{0.32f * std::cos(a), 0.05f, 0.32f * std::sin(a)},
                          Vec3f{-0.32f * std::cos(a), 0.05f, -0.32f * std::sin(a)}, 0.05f, lin(0.30f, 0.18f, 0.10f), 0u, 3u);
            }
            b.ellipsoid(Vec3f{0.0f, 0.04f, 0.0f}, Vec3f{0.30f, 0.05f, 0.30f}, ember, 0u, 6u, 10u, 5u);
            break;
        }
        case Gpu3DItemShape::Bridge: {
            const Rgb wood = lin(0.55f, 0.38f, 0.20f);
            for (int i = 0; i < 4; ++i) {
                const float z0 = -0.48f + 0.25f * static_cast<float>(i);
                b.box(Vec3f{-0.50f, 0.0f, z0}, Vec3f{0.50f, 0.06f, z0 + 0.22f}, wood, 0u, 3u);
            }
            break;
        }
        case Gpu3DItemShape::Count:
            break;
    }
    finish_bbox(m);
    return m;
}

// ------------------------------------------------------------------------------------------------
// GLB conversion
// ------------------------------------------------------------------------------------------------
uint16_t material_slot_for(float metallic, float roughness, float emissive_luma) noexcept {
    if (emissive_luma > 0.25f) return 7u;
    if (metallic >= 0.5f) return 2u;
    if (roughness < 0.40f) return 1u;
    if (roughness > 0.72f) return 3u;
    return 0u;
}

std::array<Vec4f, 8> world_material_table() noexcept {
    return {{{0.0f, 0.55f, 0.0f, -1.0f},    // 0 default
             {0.0f, 0.35f, 0.0f, -1.0f},    // 1 glossy (food, fruit skins)
             {0.9f, 0.30f, 0.0f, -1.0f},    // 2 metal
             {0.0f, 0.85f, 0.0f, -1.0f},    // 3 rough (soil, stone, wood)
             {0.0f, 0.42f, 0.0f, -1.0f},    // 4 chitin
             {0.0f, 0.60f, 0.08f, -1.0f},   // 5 class markings
             {0.0f, 0.70f, 0.60f, -1.0f},   // 6 embers
             {0.0f, 0.40f, 1.50f, -1.0f}}};  // 7 emissive
}

bool convert_baked_glb(const BakedGltfCpu& cpu, const std::vector<Gpu3DBakeTexture>& material_textures,
                       Gpu3DMeshCpu& out) {
    out = Gpu3DMeshCpu{};
    if (cpu.vertices.empty() || cpu.indices.empty()) return false;
    const size_t nv = cpu.vertices.size();
    out.vertices.resize(nv);
    for (size_t i = 0; i < nv; ++i) {
        const RigidVertex& s = cpu.vertices[i];
        Gpu3DModelVertex& d = out.vertices[i];
        d.pos[0] = s.px;
        d.pos[1] = s.py;
        d.pos[2] = s.pz;
        d.normal[0] = s.nx;
        d.normal[1] = s.ny;
        d.normal[2] = s.nz;
        d.uv[0] = s.u;
        d.uv[1] = s.v;
        const uint32_t mi = std::min<uint32_t>(s.mat_idx, kMaxMaterialsPerAsset - 1u);
        const float* bc = cpu.material_ubo.base_color[mi];
        const float* pbr = cpu.material_ubo.pbr[mi];
        const float* em = cpu.material_ubo.emissive[mi];
        float r = bc[0] * static_cast<float>(s.cr) / 255.0f;
        float g = bc[1] * static_cast<float>(s.cg) / 255.0f;
        float b = bc[2] * static_cast<float>(s.cb) / 255.0f;
        if ((s.flags & kRigidFlagHasUv) != 0u && mi < material_textures.size()) {
            const Gpu3DBakeTexture& t = material_textures[mi];
            if (t.rgba != nullptr && t.width > 0 && t.height > 0) {
                const float fu = s.u - std::floor(s.u);
                const float fv = s.v - std::floor(s.v);
                const int32_t tx = std::clamp(static_cast<int32_t>(fu * static_cast<float>(t.width)), 0, t.width - 1);
                const int32_t ty = std::clamp(static_cast<int32_t>(fv * static_cast<float>(t.height)), 0, t.height - 1);
                const size_t o = (static_cast<size_t>(ty) * static_cast<size_t>(t.width) + static_cast<size_t>(tx)) * 4u;
                r *= srgb_to_linear(static_cast<float>(t.rgba[o + 0u]) / 255.0f);
                g *= srgb_to_linear(static_cast<float>(t.rgba[o + 1u]) / 255.0f);
                b *= srgb_to_linear(static_cast<float>(t.rgba[o + 2u]) / 255.0f);
            }
        }
        const bool team = s.team_slot != 0u;
        d.color[0] = team ? kTeamNeutral : r;
        d.color[1] = team ? kTeamNeutral : g;
        d.color[2] = team ? kTeamNeutral : b;
        d.color[3] = 1.0f;
        const bool skinned = (s.flags & kRigidFlagSkinned) != 0u;
        d.meta[0] = skinned ? s.j0 : static_cast<uint16_t>(s.node_idx);
        d.meta[1] = static_cast<uint16_t>(std::min<uint8_t>(s.team_slot, 2u));
        const float em_luma = 0.2126f * em[0] + 0.7152f * em[1] + 0.0722f * em[2];
        d.meta[2] = team ? uint16_t{4u} : material_slot_for(pbr[0], pbr[1], em_luma);
        d.meta[3] = 0u;  // textures are baked into the vertex color
    }
    // Opaque batches only (blend batches - glass, wings - would need sorting the Stage 2B model pass lacks).
    for (const BakedBatch& bt : cpu.batches) {
        if (bt.is_blend) continue;
        const uint32_t end = std::min<uint32_t>(bt.first_index + bt.index_count, static_cast<uint32_t>(cpu.indices.size()));
        for (uint32_t i = bt.first_index; i < end; ++i) out.indices.push_back(cpu.indices[i]);
    }
    if (out.indices.empty()) out.indices = cpu.indices;
    for (uint32_t idx : out.indices) {
        if (idx >= nv) return false;
    }
    if (cpu.pose_rows > 0u && cpu.node_count > 0u) {
        out.pose_width = cpu.node_count * 3u;
        out.pose_rows = cpu.pose_rows;
        const size_t floats = static_cast<size_t>(out.pose_width) * out.pose_rows * 4u;
        if (cpu.pose_rgba32f.size() < floats) return false;
        out.pose_rgba32f.assign(cpu.pose_rgba32f.begin(), cpu.pose_rgba32f.begin() + static_cast<std::ptrdiff_t>(floats));
    }
    for (const BakedClip& c : cpu.clips) {
        out.clips.push_back(Gpu3DClip{c.key_lower, c.start_row, std::max(c.frame_count, 1u), c.duration});
    }
    out.bbox_min = cpu.bbox_min;
    out.bbox_max = cpu.bbox_max;
    return true;
}

// ------------------------------------------------------------------------------------------------
// Animation
// ------------------------------------------------------------------------------------------------
float ant_facing_yaw(uint8_t facing) noexcept {
    static constexpr float kYaw[8] = {3.14159265f, 2.35619449f, 1.57079633f, 0.78539816f,
                                      0.0f,        -0.78539816f, -1.57079633f, -2.35619449f};
    return kYaw[facing & 7u];
}

const char* ant_clip_key(const SceneAnt& ant, bool& loops) noexcept {
    using S = ants::sim::UnitState;
    loops = true;
    if (ant.is_powering_up()) return "idle";
    const bool drowning = ant.is_drowning || ant.state == S::Drowning;
    if (!drowning && (ant.state == S::Dead || (ant.loco_clip >= 102u && ant.loco_clip <= 105u))) {
        static constexpr const char* kDeath[4] = {"death1", "death2", "death3", "death4"};
        loops = false;
        const uint32_t variant = (ant.loco_clip >= 102u && ant.loco_clip <= 105u) ? static_cast<uint32_t>(ant.loco_clip - 102u)
                                                                                  : (ant.id & 3u);
        return kDeath[variant & 3u];
    }
    if (ant.state == S::Burn || ant.burn_elapsed_ms >= 0) {
        loops = false;
        return "blownup";
    }
    switch (ant.state) {
        case S::Walking:
            if (ant.is_swimming) return "swim";
            return ant.is_holding ? "carrywalk" : "walk";
        case S::Swimming: return "swim";
        case S::Attacking: loops = false; return "attack";
        case S::Flinch: loops = false; return "hit";
        case S::Knockback: loops = false; return "blownback";
        case S::Stunned: return "stunned";
        case S::Drowning: loops = false; return "drown";
        default:
            if (ant.is_swimming) return "idlewater";
            return ant.is_holding ? "carryidle" : "idle";
    }
}

float clip_pose_row(const Gpu3DClip& clip, float elapsed_sec, bool loops) noexcept {
    const float start = static_cast<float>(clip.start_row);
    if (clip.frame_count <= 1u || clip.duration <= 1e-4f) return start;
    const float t = std::max(0.0f, elapsed_sec);
    const float u = loops ? std::fmod(t, clip.duration) / clip.duration : std::clamp(t / clip.duration, 0.0f, 1.0f);
    return start + u * static_cast<float>(clip.frame_count - 1u);
}

// ------------------------------------------------------------------------------------------------
// Terrain
// ------------------------------------------------------------------------------------------------
float Gpu3DHeightfield::sample(float x_tiles, float z_tiles) const noexcept {
    if (width == 0u || height == 0u || texels.empty()) return lift;
    const float fx = std::clamp(x_tiles - 0.5f, 0.0f, static_cast<float>(width - 1u));
    const float fz = std::clamp(z_tiles - 0.5f, 0.0f, static_cast<float>(height - 1u));
    const uint32_t x0 = static_cast<uint32_t>(fx);
    const uint32_t z0 = static_cast<uint32_t>(fz);
    const uint32_t x1 = std::min(x0 + 1u, width - 1u);
    const uint32_t z1 = std::min(z0 + 1u, height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    auto at = [&](uint32_t x, uint32_t z) {
        return static_cast<float>(texels[static_cast<size_t>(z) * width + x]) / 65535.0f * height_scale;
    };
    const float a = at(x0, z0) + (at(x1, z0) - at(x0, z0)) * tx;
    const float b = at(x0, z1) + (at(x1, z1) - at(x0, z1)) * tx;
    return a + (b - a) * tz;
}

uint64_t terrain_signature(const ants::sim::Grid& grid) noexcept {
    uint64_t h = 1469598103934665603ull;
    h = fnv(h, grid.width());
    h = fnv(h, grid.height());
    for (uint32_t y = 0; y < grid.height(); ++y) {
        for (uint32_t x = 0; x < grid.width(); ++x) {
            const ants::sim::TileCell& c = grid.get_cell(x, y);
            const uint64_t v = static_cast<uint64_t>(c.terrain_type) | (static_cast<uint64_t>(c.surface_type) << 8) |
                               (static_cast<uint64_t>(static_cast<uint16_t>(c.elevation)) << 16);
            h = fnv(h, v);
        }
    }
    return h;
}

void build_heightfield(const ants::sim::Grid& grid, Gpu3DHeightfield& out) {
    out = Gpu3DHeightfield{};
    const uint32_t w = grid.width();
    const uint32_t hgt = grid.height();
    out.width = w;
    out.height = hgt;
    out.has_elevation = grid.has_elevation();
    out.signature = terrain_signature(grid);
    if (w == 0u || hgt == 0u) return;

    const size_t n = static_cast<size_t>(w) * hgt;
    std::vector<float> ys(n, 0.0f);
    std::vector<uint8_t> water(n, 0u);
    float lo = 0.0f;
    float hi = 0.0f;
    bool any_water = false;
    for (uint32_t z = 0; z < hgt; ++z) {
        for (uint32_t x = 0; x < w; ++x) {
            const ants::sim::TileCell& c = grid.get_cell(x, z);
            const size_t i = static_cast<size_t>(z) * w + x;
            const bool wet = c.terrain_type == ants::sim::TERRAIN_WATER || c.surface_type == ants::sim::SurfaceType::Water;
            water[i] = wet ? 1u : 0u;
            any_water = any_water || wet;
            const float elev = static_cast<float>(c.elevation) * 0.001f;
            ys[i] = elev - (wet ? kGpuWorldWaterDepth : 0.0f);
            lo = std::min(lo, ys[i]);
            hi = std::max(hi, ys[i]);
        }
    }
    out.lift = -lo;
    // At least one tile: the terrain shader blends dirt above 55 % of the scale, so flat land stays grass.
    out.height_scale = std::max(hi + out.lift, 1.0f);
    out.texels.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const float v = (ys[i] + out.lift) / out.height_scale;
        out.texels[i] = encode_height_unorm16(v);
    }
    out.water_surface = out.lift - 0.05f;
    out.water_level = any_water ? out.lift - 0.14f : -1.0f;

    // Merge horizontal runs of water tiles with the same elevation into rectangles.
    for (uint32_t z = 0; z < hgt; ++z) {
        uint32_t x = 0;
        while (x < w) {
            const size_t i = static_cast<size_t>(z) * w + x;
            if (water[i] == 0u) {
                ++x;
                continue;
            }
            const int16_t e = grid.get_cell(x, z).elevation;
            uint32_t end = x + 1u;
            while (end < w && water[static_cast<size_t>(z) * w + end] != 0u && grid.get_cell(end, z).elevation == e) ++end;
            Gpu3DWaterRect r{};
            r.rect[0] = static_cast<float>(x);
            r.rect[1] = static_cast<float>(z);
            r.rect[2] = static_cast<float>(end - x);
            r.rect[3] = 1.0f;
            r.params[0] = static_cast<float>(e) * 0.001f + out.water_surface;
            r.params[1] = 0.012f;
            r.params[2] = 0.90f;
            r.params[3] = 0.0f;
            out.water.push_back(r);
            x = end;
        }
    }
}

std::vector<uint8_t> make_terrain_albedo_layer(uint32_t layer, uint32_t size) {
    const uint32_t s = std::max(size, 4u);
    std::vector<uint8_t> px(static_cast<size_t>(s) * s * 4u);
    static constexpr float kBase[4][3] = {{0.36f, 0.50f, 0.20f},   // grass
                                          {0.48f, 0.36f, 0.22f},   // dirt
                                          {0.52f, 0.50f, 0.46f},   // rock
                                          {0.78f, 0.70f, 0.50f}};  // sand
    const uint32_t l = layer & 3u;
    const float cells = 8.0f;
    for (uint32_t y = 0; y < s; ++y) {
        for (uint32_t x = 0; x < s; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(s) * cells;
            const float v = static_cast<float>(y) / static_cast<float>(s) * cells;
            const float n1 = value_noise(u, v, 8u, l * 7u + 1u);
            const float n2 = value_noise(u * 4.0f, v * 4.0f, 32u, l * 7u + 2u);
            const float speck = static_cast<float>(hash2(x, y, l + 11u) & 0xFFu) / 255.0f;
            const float k = 0.78f + 0.28f * n1 + 0.14f * (n2 - 0.5f) + (l == 0u ? 0.10f : 0.06f) * (speck - 0.5f);
            const size_t o = (static_cast<size_t>(y) * s + x) * 4u;
            for (uint32_t c = 0; c < 3u; ++c) {
                float cv = kBase[l][c] * k;
                if (l == 0u && c == 1u) cv += 0.06f * (n2 - 0.5f);  // grass hue variation
                px[o + c] = static_cast<uint8_t>(std::clamp(cv, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
            px[o + 3u] = 255u;
        }
    }
    return px;
}

// ------------------------------------------------------------------------------------------------
// Placement
// ------------------------------------------------------------------------------------------------
Mat4f ndc_crop_matrix(float x0, float y0, float x1, float y1) noexcept {
    Mat4f m = mat4_identity();
    const float sx = 2.0f / std::max(x1 - x0, 1e-6f);
    const float sy = 2.0f / std::max(y1 - y0, 1e-6f);
    const float cx = 0.5f * (x0 + x1);
    const float cy = 0.5f * (y0 + y1);
    m[0] = sx;
    m[5] = sy;
    m[12] = -sx * cx;
    m[13] = -sy * cy;
    return m;
}

Gpu3DWorldPlacement compute_world_placement(int32_t canvas_w, int32_t canvas_h, int32_t target_w, int32_t target_h,
                                            const LayoutRect& picture, int32_t view_x, int32_t view_y,
                                            int32_t viewport_w, int32_t viewport_h) noexcept {
    Gpu3DWorldPlacement p{};
    p.crop = mat4_identity();
    if (target_w <= 0 || target_h <= 0 || viewport_w <= 0 || viewport_h <= 0) return p;
    const int32_t log_w = std::max(1, canvas_w);
    const int32_t log_h = std::max(1, canvas_h);
    const CanvasFit fit = CanvasLayout{log_w, log_h}.fit(target_w, target_h);
    const double lx0 = static_cast<double>(picture.x + view_x);
    const double ly0 = static_cast<double>(picture.y + view_y);
    const int32_t x0 = fit.viewport.x + static_cast<int32_t>(std::floor(lx0 * fit.scale));
    const int32_t y0 = fit.viewport.y + static_cast<int32_t>(std::floor(ly0 * fit.scale));
    const int32_t x1 = fit.viewport.x + static_cast<int32_t>(std::floor((lx0 + static_cast<double>(viewport_w)) * fit.scale));
    const int32_t y1 = fit.viewport.y + static_cast<int32_t>(std::floor((ly0 + static_cast<double>(viewport_h)) * fit.scale));
    const int32_t fw = std::max(1, x1 - x0);
    const int32_t fh = std::max(1, y1 - y0);
    p.overlay_viewport = LayoutRect{x0 - fit.viewport.x, y0 - fit.viewport.y, fw, fh};
    p.canvas_per_pixel_x = static_cast<float>(log_w) / static_cast<float>(std::max(1, fit.viewport.w));
    p.canvas_per_pixel_y = static_cast<float>(log_h) / static_cast<float>(std::max(1, fit.viewport.h));

    const int32_t cx0 = std::clamp(x0, 0, target_w);
    const int32_t cy0 = std::clamp(y0, 0, target_h);
    const int32_t cx1 = std::clamp(x0 + fw, 0, target_w);
    const int32_t cy1 = std::clamp(y0 + fh, 0, target_h);
    if (cx1 <= cx0 || cy1 <= cy0) return p;
    p.dst = SDL_Rect{cx0, cy0, cx1 - cx0, cy1 - cy0};
    if (cx0 != x0 || cy0 != y0 || cx1 != x0 + fw || cy1 != y0 + fh) {
        const float nx0 = static_cast<float>(cx0 - x0) / static_cast<float>(fw) * 2.0f - 1.0f;
        const float nx1 = static_cast<float>(cx1 - x0) / static_cast<float>(fw) * 2.0f - 1.0f;
        const float ny_top = 1.0f - static_cast<float>(cy0 - y0) / static_cast<float>(fh) * 2.0f;
        const float ny_bot = 1.0f - static_cast<float>(cy1 - y0) / static_cast<float>(fh) * 2.0f;
        p.crop = ndc_crop_matrix(nx0, ny_bot, nx1, ny_top);
    }
    p.valid = true;
    return p;
}

}  // namespace ants::app::render3d::gpu
