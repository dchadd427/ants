// Epic #339 Stage 2 Milestone B: SDL_GPU 3D RHI + shader pipeline suite.
// Part 1 always runs (including SDL_VIDEO_DRIVER=dummy CI): embedded DXIL / SPIR-V / MSL catalogue for all
// 19 3D shaders, GL -> SDL_GPU clip conversion, light / projection math, FSR render-scale planning,
// heightfield encoding, constant-block packing, unit meshes, --gpu-backend parsing and uninitialised safety.
// Part 2 runs for every native driver that can be created (Direct3D 12, Vulkan, Metal): device init (debug
// / validation mode when the layers exist), all 11 pipelines, offscreen 3D frames (shadow + scene +
// composite, FSR 1 upscale, sub-rect composite), pass-isolation pixel checks, determinism, the real
// Camera3D matrices, zero SDL GPU errors/warnings, and a live hidden-window frame where the 3D world and
// the 2D HUD share ONE SDL_GPUDevice / canvas / swapchain.

#include "ants_app/application.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/render3d/gpu3d_device.hpp"
#include "ants_app/render3d/gpu3d_scene.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render_backend_gpu.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace ants::app;
using namespace ants::app::render3d;
using namespace ants::app::render3d::gpu;

int g_pass = 0;
std::vector<uint8_t> g_first_driver_frame;  // reference frame of the first driver, for cross-API parity
std::string g_first_driver;
int g_fail = 0;

void check(bool cond, const char* msg, int line) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "FAIL (line " << line << "): " << msg << "\n";
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

bool near_f(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

// ---- SDL log capture: any GPU-category warning / error during a render counts as a validation failure.
int g_gpu_log_issues = 0;
SDL_LogOutputFunction g_prev_log_fn = nullptr;
void* g_prev_log_ud = nullptr;

void SDLCALL capture_log(void* userdata, int category, SDL_LogPriority priority, const char* message) {
    if (category == SDL_LOG_CATEGORY_GPU && priority >= SDL_LOG_PRIORITY_WARN) {
        ++g_gpu_log_issues;
        std::cerr << "[test_gpu3d_rhi] SDL GPU log: " << (message != nullptr ? message : "") << "\n";
    }
    if (g_prev_log_fn != nullptr) g_prev_log_fn(userdata, category, priority, message);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8u) | (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

// ------------------------------------------------------------------------------------------------
// Test scene
// ------------------------------------------------------------------------------------------------
constexpr float kMapTiles = 64.0f;
constexpr uint32_t kHeightRes = 128u;
constexpr float kHeightScale = 6.0f;

float hill01(float x_tiles, float z_tiles) {
    const float h = 0.5f + 0.32f * std::sin(x_tiles * 0.17f) * std::cos(z_tiles * 0.13f) +
                    0.18f * std::sin((x_tiles + z_tiles) * 0.07f);
    return std::clamp(h, 0.0f, 1.0f);
}

struct TestScene {
    GpuTexture height;
    GpuTexture albedo;
    GpuTexture pose;
    GpuBuffer mesh_vb;
    GpuBuffer mesh_ib;
    GpuBuffer inst;
    uint32_t index_count{0};
    uint32_t instance_count{0};
    Gpu3DModelBatch batch{};
};

bool build_scene(Gpu3DDevice& dev, TestScene& s) {
    // Heightfield (R16_UNORM).
    Gpu3DTextureDesc hd{};
    hd.format = SDL_GPU_TEXTUREFORMAT_R16_UNORM;
    hd.width = kHeightRes;
    hd.height = kHeightRes;
    s.height = dev.create_texture(hd);
    std::vector<uint16_t> hp(static_cast<size_t>(kHeightRes) * kHeightRes);
    for (uint32_t z = 0; z < kHeightRes; ++z) {
        for (uint32_t x = 0; x < kHeightRes; ++x) {
            const float wx = (static_cast<float>(x) + 0.5f) / static_cast<float>(kHeightRes) * kMapTiles;
            const float wz = (static_cast<float>(z) + 0.5f) / static_cast<float>(kHeightRes) * kMapTiles;
            hp[static_cast<size_t>(z) * kHeightRes + x] = encode_height_unorm16(hill01(wx, wz));
        }
    }
    if (!s.height || !dev.upload_texture(s.height, 0u, hp.data(), hp.size() * sizeof(uint16_t))) return false;

    // Albedo 2D array: grass, dirt, rock, sand (16x16 each, a soft low-frequency checker so it does not alias).
    Gpu3DTextureDesc ad{};
    ad.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    ad.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    ad.width = 16u;
    ad.height = 16u;
    ad.layers = 4u;
    s.albedo = dev.create_texture(ad);
    if (!s.albedo) return false;
    const uint8_t base[4][3] = {{70u, 128u, 52u}, {120u, 88u, 58u}, {128u, 126u, 122u}, {200u, 178u, 128u}};
    for (uint32_t layer = 0; layer < 4u; ++layer) {
        std::vector<uint8_t> px(16u * 16u * 4u);
        for (uint32_t i = 0; i < 256u; ++i) {
            const int d = (((i % 16u) / 8u) + ((i / 16u) / 8u)) % 2u == 0u ? 8 : -8;
            for (uint32_t c = 0; c < 3u; ++c) {
                px[i * 4u + c] = static_cast<uint8_t>(std::clamp(static_cast<int>(base[layer][c]) + d, 0, 255));
            }
            px[i * 4u + 3u] = 255u;
        }
        if (!dev.upload_texture(s.albedo, layer, px.data(), px.size())) return false;
    }

    // Pose texture: 1 node, 4 frames (RGBA32F, 3 texels per node). Frame r bobs the node up by 0.1 r.
    Gpu3DTextureDesc pd{};
    pd.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
    pd.width = 3u;
    pd.height = 4u;
    s.pose = dev.create_texture(pd);
    std::vector<float> pose(3u * 4u * 4u, 0.0f);
    for (uint32_t r = 0; r < 4u; ++r) {
        float* row = pose.data() + r * 12u;
        row[0] = 1.0f;
        row[5] = 1.0f;
        row[7] = 0.1f * static_cast<float>(r);
        row[10] = 1.0f;
    }
    if (!s.pose || !dev.upload_texture(s.pose, 0u, pose.data(), pose.size() * sizeof(float))) return false;

    // Box mesh (24 verts / 36 indices), team-tinted.
    std::vector<Gpu3DModelVertex> verts;
    std::vector<uint16_t> idx;
    const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (uint32_t f = 0; f < 6u; ++f) {
        const float nx = n[f][0];
        const float ny = n[f][1];
        const float nz = n[f][2];
        const float ux = std::fabs(ny) > 0.5f ? 1.0f : 0.0f;
        const float uy = std::fabs(ny) > 0.5f ? 0.0f : 1.0f;
        // tangent t = up x n (or x-axis for top / bottom), bitangent b = n x t
        float tx = uy * nz - 0.0f * ny;
        float ty = 0.0f * nx - ux * nz;
        float tz = ux * ny - uy * nx;
        if (std::fabs(ny) > 0.5f) {
            tx = 1.0f;
            ty = 0.0f;
            tz = 0.0f;
        }
        const float bx = ny * tz - nz * ty;
        const float by = nz * tx - nx * tz;
        const float bz = nx * ty - ny * tx;
        const uint16_t first = static_cast<uint16_t>(verts.size());
        const float cs[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const auto& c : cs) {
            Gpu3DModelVertex v{};
            v.pos[0] = (nx + tx * c[0] + bx * c[1]) * 0.35f;
            v.pos[1] = (ny + ty * c[0] + by * c[1]) * 0.35f + 0.35f;
            v.pos[2] = (nz + tz * c[0] + bz * c[1]) * 0.35f;
            v.normal[0] = nx;
            v.normal[1] = ny;
            v.normal[2] = nz;
            v.uv[0] = c[0] * 0.5f + 0.5f;
            v.uv[1] = c[1] * 0.5f + 0.5f;
            v.color[0] = 0.8f;
            v.color[1] = 0.8f;
            v.color[2] = 0.8f;
            v.color[3] = 1.0f;
            v.meta[0] = 0u;
            v.meta[1] = 1u;
            v.meta[2] = 0u;
            v.meta[3] = 0u;
            verts.push_back(v);
        }
        idx.insert(idx.end(), {first, static_cast<uint16_t>(first + 1u), static_cast<uint16_t>(first + 2u), first,
                               static_cast<uint16_t>(first + 2u), static_cast<uint16_t>(first + 3u)});
    }
    const uint32_t vb_bytes = static_cast<uint32_t>(verts.size() * sizeof(Gpu3DModelVertex));
    const uint32_t ib_bytes = static_cast<uint32_t>(idx.size() * sizeof(uint16_t));
    s.mesh_vb = dev.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, vb_bytes);
    s.mesh_ib = dev.create_buffer(SDL_GPU_BUFFERUSAGE_INDEX, ib_bytes);
    if (!s.mesh_vb || !s.mesh_ib || !dev.upload_buffer(s.mesh_vb, verts.data(), vb_bytes) ||
        !dev.upload_buffer(s.mesh_ib, idx.data(), ib_bytes)) {
        return false;
    }
    s.index_count = static_cast<uint32_t>(idx.size());

    std::vector<Gpu3DModelInstance> inst;
    for (uint32_t z = 0; z < 8u; ++z) {
        for (uint32_t x = 0; x < 8u; ++x) {
            const float wx = 18.0f + static_cast<float>(x) * 4.0f;
            const float wz = 14.0f + static_cast<float>(z) * 4.0f;
            Gpu3DModelInstance in{};
            in.pos_yaw[0] = wx;
            in.pos_yaw[1] = hill01(wx, wz) * kHeightScale;
            in.pos_yaw[2] = wz;
            in.pos_yaw[3] = static_cast<float>(x + z) * 0.4f;
            in.anim_scale[0] = static_cast<float>((x + z) % 4u) + 0.5f;
            in.anim_scale[1] = 3.0f;
            in.anim_scale[2] = 2.2f;
            in.team_meta[0] = static_cast<float>((x + z) % 4u);
            in.team_meta[1] = 1.0f;
            inst.push_back(in);
        }
    }
    const uint32_t inst_bytes = static_cast<uint32_t>(inst.size() * sizeof(Gpu3DModelInstance));
    s.inst = dev.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, inst_bytes);
    if (!s.inst || !dev.upload_buffer(s.inst, inst.data(), inst_bytes)) return false;
    s.instance_count = static_cast<uint32_t>(inst.size());

    s.batch.vertices = &s.mesh_vb;
    s.batch.indices = &s.mesh_ib;
    s.batch.index_count = s.index_count;
    s.batch.index32 = false;
    s.batch.instances = &s.inst;
    s.batch.instance_count = s.instance_count;
    s.batch.pose_tex = &s.pose;
    s.batch.pose_rows = 4u;
    s.batch.casts_shadow = true;
    return true;
}

Gpu3DFrame make_frame(const TestScene& s, float aspect) {
    Gpu3DFrame f{};
    const Vec3f eye{32.0f, 45.0f, 85.0f};
    const Mat4f view = mat4_look_at(eye, Vec3f{32.0f, 0.0f, 30.0f}, Vec3f{0.0f, 1.0f, 0.0f});
    f.view_proj = mat4_mul(mat4_perspective_gpu(50.0f * 3.14159265f / 180.0f, aspect, 1.0f, 300.0f), view);
    f.eye = eye;
    f.cam_right = Vec3f{view[0], view[4], view[8]};
    f.cam_up = Vec3f{view[1], view[5], view[9]};
    f.time_sec = 1.25f;
    f.shadows = true;
    f.shadow_center = Vec3f{32.0f, 3.0f, 32.0f};
    f.shadow_radius = 48.0f;
    f.light.fog_density = 0.004f;
    f.terrain.height_tex = &s.height;
    f.terrain.albedo_array = &s.albedo;
    f.terrain.height_scale = kHeightScale;
    f.terrain.grid_cells = 128u;
    f.terrain.map_w_tiles = kMapTiles;
    f.terrain.map_h_tiles = kMapTiles;
    f.terrain.water_level = 2.2f;
    f.models = &s.batch;
    f.model_count = 1u;
    f.water.push_back(Gpu3DWaterRect{{0.0f, 0.0f, kMapTiles, kMapTiles}, {2.2f, 0.02f, 0.72f, 0.0f}});
    for (uint32_t i = 0; i < 18u; ++i) {
        const float a = static_cast<float>(i) * 0.7f;
        Gpu3DBillboard b{};
        b.pos_size[0] = 32.0f + std::cos(a) * 6.0f;
        b.pos_size[1] = 7.0f + static_cast<float>(i % 3u);
        b.pos_size[2] = 34.0f + std::sin(a) * 6.0f;
        b.pos_size[3] = 1.4f;
        const uint32_t kind = i % 3u;
        b.color[0] = kind == 0u ? 0.5f : 1.0f;
        b.color[1] = kind == 0u ? 0.5f : 0.45f;
        b.color[2] = kind == 0u ? 0.5f : 0.1f;
        b.color[3] = 0.9f;
        b.anim[0] = 0.2f;
        b.anim[1] = static_cast<float>(kind);
        b.anim[2] = a;
        b.anim[3] = static_cast<float>(i);
        f.billboards.push_back(b);
    }
    for (uint32_t i = 0; i < 4u; ++i) {
        const float wx = 22.0f + static_cast<float>(i) * 8.0f;
        const float wz = 30.0f;
        f.discs.push_back(Gpu3DDisc{{wx, hill01(wx, wz) * kHeightScale, wz, 1.6f},
                                    {0.2f, 1.0f, 0.3f, 0.9f},
                                    {0.18f, 0.5f, i % 2u == 0u ? 0.0f : 1.0f, 8.0f}});
    }
    f.beams.push_back(Gpu3DBeam{{26.0f, 24.0f, 30.0f, 0.35f}, {28.0f, 4.0f, 32.0f, 3.0f}, {0.6f, 0.7f, 1.0f, 1.0f}});
    f.beams.push_back(Gpu3DBeam{{40.0f, 24.0f, 36.0f, 0.35f}, {38.0f, 5.0f, 34.0f, 7.0f}, {0.6f, 0.7f, 1.0f, 1.0f}});
    f.render_scale = 1.0f;
    return f;
}

struct Offscreen {
    GpuTexture target;
    std::vector<uint8_t> px;
};

bool render_offscreen(Gpu3DDevice& dev, Gpu3DSceneRenderer& r, const Gpu3DFrame& f, Offscreen& out,
                      const SDL_Rect* dst = nullptr, bool clear = true) {
    Gpu3DContext ctx(dev);
    if (!ctx.begin()) return false;
    Gpu3DCompositeTarget t{};
    t.texture = out.target.get();
    t.format = out.target.format();
    t.tex_w = static_cast<int32_t>(out.target.width());
    t.tex_h = static_cast<int32_t>(out.target.height());
    if (dst != nullptr) t.dst = *dst;
    t.clear = clear;
    const bool ok = r.render(ctx, f, t);
    if (!ok) {
        std::cerr << "[test_gpu3d_rhi] render failed: " << r.last_error() << "\n";
        ctx.cancel();
        return false;
    }
    if (!ctx.submit(true)) return false;
    out.px.assign(static_cast<size_t>(out.target.width()) * out.target.height() * 4u, 0u);
    return dev.read_texture(out.target, 0u, out.px.data(), out.px.size());
}

size_t count_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int threshold) {
    size_t n = 0;
    for (size_t i = 0; i + 3u < a.size() && i + 3u < b.size(); i += 4u) {
        int d = 0;
        for (size_t c = 0; c < 3u; ++c) d = std::max(d, std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c])));
        if (d > threshold) ++n;
    }
    return n;
}

double mean_abs_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    double sum = 0.0;
    size_t n = 0;
    for (size_t i = 0; i + 3u < a.size() && i + 3u < b.size(); i += 4u) {
        for (size_t c = 0; c < 3u; ++c) {
            sum += std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c]));
            ++n;
        }
    }
    return n > 0 ? sum / static_cast<double>(n) : 0.0;
}

// ANTS_GPU3D_DUMP=<folder> writes the reference frames as PNG files for a visual check (never in CI).
void maybe_dump(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, const std::string& name) {
    const char* dir = std::getenv("ANTS_GPU3D_DUMP");
    if (dir == nullptr || *dir == '\0') return;
    std::vector<uint8_t> rgb;
    rgb.reserve(static_cast<size_t>(w) * h * 3u);
    for (size_t i = 0; i + 3u < rgba.size(); i += 4u) rgb.insert(rgb.end(), {rgba[i], rgba[i + 1u], rgba[i + 2u]});
    const std::string png = encode_png_rgb(rgb.data(), static_cast<int32_t>(w), static_cast<int32_t>(h));
    std::ofstream(std::string(dir) + "/" + name + ".png", std::ios::binary).write(png.data(), static_cast<std::streamsize>(png.size()));
}

void run_part2_driver(const char* driver) {
    Gpu3DDevice dev;
    bool debug = true;
    if (!dev.create_headless(driver, true)) {
        debug = false;
        if (!dev.create_headless(driver, false)) {
            std::cout << "[test_gpu3d_rhi] driver " << driver << " unavailable: " << dev.last_error() << "\n";
            return;
        }
    }
    std::cout << "[test_gpu3d_rhi] driver=" << dev.driver_name() << " debug_validation=" << (debug ? "on" : "off")
              << " shader_format=" << dev.shader_format() << " depth_format=" << dev.depth_format() << "\n";
    CHECK(dev.valid());
    CHECK(dev.owns_device());
    CHECK(dev.driver_name() == driver);
    CHECK(dev.shader_format() != 0u);
    g_gpu_log_issues = 0;

    Gpu3DSceneRenderer renderer;
    const bool init_ok = renderer.init(dev);
    if (!init_ok) std::cerr << "[test_gpu3d_rhi] init failed: " << renderer.last_error() << "\n";
    CHECK(init_ok);
    CHECK(renderer.pipeline_count() == 12u);
    if (!init_ok) return;

    TestScene scene;
    const bool scene_ok = build_scene(dev, scene);
    CHECK(scene_ok);
    if (!scene_ok) return;

    constexpr uint32_t kW = 256u;
    constexpr uint32_t kH = 192u;
    Gpu3DTextureDesc td{};
    td.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    td.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    td.width = kW;
    td.height = kH;
    auto new_target = [&]() {
        Offscreen o;
        o.target = dev.create_texture(td);
        return o;
    };

    const Gpu3DFrame full = make_frame(scene, static_cast<float>(kW) / static_cast<float>(kH));

    // Full frame: shadow + scene + composite.
    Offscreen ref = new_target();
    CHECK(render_offscreen(dev, renderer, full, ref));
    const Gpu3DSceneStats st = renderer.stats();
    CHECK(st.passes == 3u);
    // terrain + model shadows, sky, terrain, models, water, discs, alpha + additive billboards, beams, composite
    CHECK(st.draws == 11u);
    CHECK(st.render_w == static_cast<int32_t>(kW) && st.render_h == static_cast<int32_t>(kH));
    CHECK(!st.upscaled);
    {
        std::set<uint32_t> colors;
        bool opaque = true;
        for (size_t i = 0; i + 3u < ref.px.size(); i += 4u) {
            colors.insert(read_u32_le(&ref.px[i]) & 0x00FFFFFFu);
            opaque = opaque && ref.px[i + 3u] == 255u;
        }
        std::cout << "[test_gpu3d_rhi]   distinct colors=" << colors.size() << "\n";
        CHECK(colors.size() > 500u);
        CHECK(opaque);
    }

    maybe_dump(ref.px, kW, kH, std::string("gpu3d_") + driver);
    if (g_first_driver_frame.empty()) {
        g_first_driver_frame = ref.px;
        g_first_driver = driver;
    } else {
        // Cross-API parity: the same frame on Direct3D 12 / Vulkan / Metal must match closely.
        const double mad = mean_abs_diff(g_first_driver_frame, ref.px);
        const size_t big = count_diff(g_first_driver_frame, ref.px, 24);
        std::cout << "[test_gpu3d_rhi]   parity vs " << g_first_driver << ": mean_abs_diff=" << mad << " px_gt24=" << big << "\n";
        CHECK(mad < 1.0);
        CHECK(big < static_cast<size_t>(kW) * kH / 200u);
    }

    // Determinism.
    Offscreen again = new_target();
    CHECK(render_offscreen(dev, renderer, full, again));
    CHECK(count_diff(ref.px, again.px, 0) == 0u);

    // Pass isolation: shadows, models, VFX and water each change the picture.
    const size_t total = static_cast<size_t>(kW) * kH;
    {
        Gpu3DFrame f = full;
        f.shadows = false;
        Offscreen o = new_target();
        CHECK(render_offscreen(dev, renderer, f, o));
        CHECK(renderer.stats().passes == 2u);
        maybe_dump(o.px, kW, kH, std::string("gpu3d_noshadow_") + driver);
        const size_t d = count_diff(ref.px, o.px, 6);
        std::cout << "[test_gpu3d_rhi]   shadow-off diff px=" << d << "\n";
        CHECK(d > total / 100u);
    }
    {
        Gpu3DFrame f = full;
        f.model_count = 0u;
        Offscreen o = new_target();
        CHECK(render_offscreen(dev, renderer, f, o));
        const size_t d = count_diff(ref.px, o.px, 6);
        std::cout << "[test_gpu3d_rhi]   models-off diff px=" << d << "\n";
        CHECK(d > total / 100u);
    }
    {
        Gpu3DFrame f = full;
        f.billboards.clear();
        f.discs.clear();
        f.beams.clear();
        Offscreen o = new_target();
        CHECK(render_offscreen(dev, renderer, f, o));
        const size_t d = count_diff(ref.px, o.px, 6);
        std::cout << "[test_gpu3d_rhi]   vfx-off diff px=" << d << "\n";
        CHECK(d > total / 200u);
    }
    {
        Gpu3DFrame f = full;
        f.water.clear();
        Offscreen o = new_target();
        CHECK(render_offscreen(dev, renderer, f, o));
        const size_t d = count_diff(ref.px, o.px, 6);
        std::cout << "[test_gpu3d_rhi]   water-off diff px=" << d << "\n";
        CHECK(d > total / 100u);
    }
    {
        // Animated pose rows must move the instanced models.
        Gpu3DModelBatch still = scene.batch;
        still.pose_tex = nullptr;
        still.pose_rows = 0u;
        Gpu3DFrame f = full;
        f.models = &still;
        Offscreen o = new_target();
        CHECK(render_offscreen(dev, renderer, f, o));
        const size_t d = count_diff(ref.px, o.px, 6);
        std::cout << "[test_gpu3d_rhi]   pose-off diff px=" << d << "\n";
        CHECK(d > 0u);
    }

    // FSR 1 render scale: 0.75 -> 192x144 EASU + RCAS upscale that still matches the native frame closely.
    {
        Gpu3DFrame f = full;
        f.render_scale = 0.75f;
        Offscreen o = new_target();
        CHECK(render_offscreen(dev, renderer, f, o));
        CHECK(renderer.stats().upscaled);
        CHECK(renderer.stats().render_w == 192 && renderer.stats().render_h == 144);
        const double mad = mean_abs_diff(ref.px, o.px);
        std::cout << "[test_gpu3d_rhi]   fsr1 0.75 mean_abs_diff=" << mad << "\n";
        CHECK(mad < 12.0);
    }

    // Sub-rect composite over existing contents (how the 3D world lands under the HUD).
    {
        Offscreen o = new_target();
        std::vector<uint8_t> magenta(static_cast<size_t>(kW) * kH * 4u);
        for (size_t i = 0; i < magenta.size(); i += 4u) {
            magenta[i] = 255u;
            magenta[i + 1u] = 0u;
            magenta[i + 2u] = 255u;
            magenta[i + 3u] = 255u;
        }
        CHECK(dev.upload_texture(o.target, 0u, magenta.data(), magenta.size()));
        const SDL_Rect dst{32, 24, 160, 120};
        CHECK(render_offscreen(dev, renderer, full, o, &dst, false));
        auto px_at = [&](int32_t x, int32_t y) {
            return read_u32_le(&o.px[(static_cast<size_t>(y) * kW + static_cast<size_t>(x)) * 4u]);
        };
        CHECK(px_at(4, 4) == 0xFFFF00FFu);
        CHECK(px_at(250, 180) == 0xFFFF00FFu);
        CHECK(px_at(31, 60) == 0xFFFF00FFu);
        CHECK(px_at(32 + 80, 24 + 60) != 0xFFFF00FFu);
        CHECK(px_at(32 + 159, 24 + 119) != 0xFFFF00FFu);
    }

    // The real game camera (53-degree oblique ortho Camera3D) converted with gl_clip_to_gpu_clip.
    {
        const Camera3D cam = Camera3D::from_2d(32.0 * 32.0 - 128.0, 32.0 * 32.0 - 96.0, 1.0f,
                                               ants::app::LayoutRect{0, 0, static_cast<int32_t>(kW), static_cast<int32_t>(kH)});
        Gpu3DFrame f = full;
        f.view_proj = gl_clip_to_gpu_clip(cam.vp_world);
        const Vec3f c = cam.cam_origin();
        f.eye = Vec3f{c.x + kViewDir.x * 60.0f, kViewDir.y * 60.0f, c.z + kViewDir.z * 60.0f};
        f.cam_right = Vec3f{1.0f, 0.0f, 0.0f};
        f.cam_up = Vec3f{0.0f, kCosTheta, -kSinTheta};
        Offscreen o = new_target();
        CHECK(render_offscreen(dev, renderer, f, o));
        const uint32_t sky = read_u32_le(&ref.px[0]) & 0x00FFFFFFu;
        size_t non_sky = 0;
        for (size_t i = 0; i + 3u < o.px.size(); i += 4u) {
            const uint32_t v = read_u32_le(&o.px[i]) & 0x00FFFFFFu;
            int d = 0;
            for (uint32_t ch = 0; ch < 3u; ++ch) {
                d = std::max(d, std::abs(static_cast<int>((v >> (ch * 8u)) & 0xFFu) - static_cast<int>((sky >> (ch * 8u)) & 0xFFu)));
            }
            if (d > 8) ++non_sky;
        }
        std::cout << "[test_gpu3d_rhi]   Camera3D non-sky px=" << non_sky << "/" << total << "\n";
        CHECK(non_sky > total * 9u / 10u);
    }

    CHECK(g_gpu_log_issues == 0);
    renderer.shutdown();
    CHECK(!renderer.initialized());
}

// Live frame on a hidden window: SdlGpu2dBackend owns the device + swapchain, the 3D RHI attaches to it.
void run_live_shared_swapchain(const char* driver) {
    SDL_Window* win = SDL_CreateWindow("gpu3d_live", 320, 240, SDL_WINDOW_HIDDEN);
    if (win == nullptr) return;
    {
        SdlGpu2dBackend be;
        if (!be.init(win, driver)) {
            std::cout << "[test_gpu3d_rhi] live " << driver << " skipped: " << be.last_error() << "\n";
            SDL_DestroyWindow(win);
            return;
        }
        Gpu3DDevice dev;
        CHECK(dev.attach(be.gpu_device()));
        CHECK(dev.raw() == be.gpu_device());
        CHECK(!dev.owns_device());
        Gpu3DSceneRenderer renderer;
        const bool ok = renderer.init(dev, SdlGpu2dBackend::canvas_format());
        CHECK(ok);
        TestScene scene;
        const bool scene_ok = ok && build_scene(dev, scene);
        CHECK(scene_ok);
        int32_t cw = 0;
        int32_t ch = 0;
        CHECK(be.begin_external_target(cw, ch) != nullptr);
        if (scene_ok && cw > 0 && ch > 0) {
            g_gpu_log_issues = 0;
            be.set_logical_size(cw, ch);
            be.clear(10u, 12u, 14u, 255u);
            be.fill_rect(SDL_Rect{0, 0, cw, 20}, Color4u8{250u, 200u, 40u, 255u}, BlendMode::None);  // HUD top bar
            int32_t tw = 0;
            int32_t th = 0;
            SDL_GPUTexture* canvas = be.begin_external_target(tw, th);
            CHECK(canvas != nullptr && tw == cw && th == ch);
            Gpu3DContext ctx(dev);
            CHECK(ctx.begin());
            Gpu3DCompositeTarget t{};
            t.texture = canvas;
            t.format = SdlGpu2dBackend::canvas_format();
            t.tex_w = tw;
            t.tex_h = th;
            t.dst = SDL_Rect{0, 24, tw, th - 24};
            t.clear = false;
            Gpu3DFrame f = make_frame(scene, static_cast<float>(tw) / static_cast<float>(th - 24));
            f.render_scale = 0.8f;
            CHECK(renderer.render(ctx, f, t));
            CHECK(ctx.submit(false));
            be.fill_rect(SDL_Rect{cw - 40, ch - 30, 30, 20}, Color4u8{40u, 220u, 250u, 255u}, BlendMode::None);  // HUD on top
            std::vector<uint8_t> px(static_cast<size_t>(cw) * static_cast<size_t>(ch) * 4u);
            CHECK(be.read_pixels_rgba(nullptr, px.data(), cw * 4));
            maybe_dump(px, static_cast<uint32_t>(cw), static_cast<uint32_t>(ch), std::string("gpu3d_live_") + driver);
            auto at = [&](int32_t x, int32_t y) {
                return read_u32_le(&px[(static_cast<size_t>(y) * static_cast<size_t>(cw) + static_cast<size_t>(x)) * 4u]);
            };
            CHECK(at(cw / 2, 10) == 0xFF28C8FAu);        // HUD bar untouched by the 3D composite
            CHECK(at(cw / 2, 22) == 0xFF0E0C0Au);        // gap row keeps the 2D clear color
            CHECK(at(cw - 25, ch - 20) == 0xFFFADC28u);  // HUD drawn after the 3D pass sits on top
            const uint32_t mid = at(cw / 2, (ch + 24) / 2);
            CHECK(mid != 0xFF0E0C0Au && mid != 0xFF28C8FAu);  // 3D world landed in the canvas
            be.present();
            be.present();
            CHECK(g_gpu_log_issues == 0);
            std::cout << "[test_gpu3d_rhi] live shared swapchain on " << be.driver_name() << ": canvas " << cw << "x"
                      << ch << ", 3D render " << renderer.stats().render_w << "x" << renderer.stats().render_h
                      << " (FSR1), draws=" << renderer.stats().draws << "\n";
        }
        renderer.shutdown();
        dev.shutdown();
        be.shutdown();
    }
    SDL_DestroyWindow(win);
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    // 1. Embedded shader catalogue: every shader in every format, with the right magic / entry point.
    {
        const SDL_GPUShaderFormat formats[3] = {SDL_GPU_SHADERFORMAT_DXIL, SDL_GPU_SHADERFORMAT_SPIRV,
                                                SDL_GPU_SHADERFORMAT_MSL};
        size_t vertex_count = 0;
        for (size_t i = 0; i < kGpu3DShaderCount; ++i) {
            const Gpu3DShaderId id = static_cast<Gpu3DShaderId>(i);
            const std::string entry = gpu3d_shader_entry(id);
            CHECK(!entry.empty());
            for (const SDL_GPUShaderFormat fmt : formats) {
                const Gpu3DShaderBlob b = select_gpu3d_shader(id, fmt);
                CHECK(b.valid());
                CHECK(b.format == fmt);
                CHECK(b.size > 16u);
                CHECK(entry == b.entry);
                if (fmt == SDL_GPU_SHADERFORMAT_DXIL) {
                    CHECK(std::memcmp(b.code, "DXBC", 4u) == 0);
                } else if (fmt == SDL_GPU_SHADERFORMAT_SPIRV) {
                    CHECK(read_u32_le(b.code) == 0x07230203u);
                } else {
                    const std::string msl(reinterpret_cast<const char*>(b.code), b.size);
                    CHECK(msl.find("#include <metal_stdlib>") != std::string::npos);
                    CHECK(msl.find(entry + "(") != std::string::npos);
                    CHECK(msl.find('\0') == std::string::npos);
                }
            }
            const Gpu3DShaderBlob any = select_gpu3d_shader(id, SDL_GPU_SHADERFORMAT_DXIL);
            const bool is_vs = entry.rfind("vs_", 0) == 0;
            CHECK(is_vs == (any.stage == SDL_GPU_SHADERSTAGE_VERTEX));
            if (is_vs) ++vertex_count;
        }
        CHECK(kGpu3DShaderCount == 19u);
        CHECK(vertex_count == 9u);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::TerrainPs, gpu3d_supported_shader_formats()).format ==
              SDL_GPU_SHADERFORMAT_DXIL);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::TerrainPs, SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL).format ==
              SDL_GPU_SHADERFORMAT_SPIRV);
        CHECK(!select_gpu3d_shader(Gpu3DShaderId::TerrainPs, 0u).valid());
        CHECK(!select_gpu3d_shader(Gpu3DShaderId::Count, SDL_GPU_SHADERFORMAT_DXIL).valid());
        CHECK(select_gpu3d_shader(Gpu3DShaderId::TerrainVs, SDL_GPU_SHADERFORMAT_DXIL).num_samplers == 2u);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::TerrainPs, SDL_GPU_SHADERFORMAT_DXIL).num_samplers == 7u);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::SkyPs, SDL_GPU_SHADERFORMAT_DXIL).num_samplers == 1u);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::ModelPs, SDL_GPU_SHADERFORMAT_DXIL).num_samplers == 6u);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::WaterPs, SDL_GPU_SHADERFORMAT_DXIL).num_samplers == 3u);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::ModelVs, SDL_GPU_SHADERFORMAT_DXIL).num_samplers == 1u);
        CHECK(select_gpu3d_shader(Gpu3DShaderId::DepthOnlyPs, SDL_GPU_SHADERFORMAT_DXIL).num_uniform_buffers == 0u);
    }

    // 2. Clip-space conversion and matrix helpers.
    {
        const Mat4f id = mat4_identity();
        const Mat4f g = gl_clip_to_gpu_clip(id);
        const Vec4f near_p = mat4_transform(g, 0.0f, 0.0f, -1.0f);
        const Vec4f far_p = mat4_transform(g, 0.0f, 0.0f, 1.0f);
        CHECK(near_f(near_p.z / near_p.w, 0.0f));
        CHECK(near_f(far_p.z / far_p.w, 1.0f));
        const Mat4f prod = mat4_mul(id, g);
        CHECK(prod == g);

        const Camera3D cam = Camera3D::from_2d(1024.0 - 400.0, 1024.0 - 300.0, 1.0f, ants::app::LayoutRect{0, 0, 800, 600});
        const Mat4f gpu_vp = gl_clip_to_gpu_clip(cam.vp_world);
        const Vec4f gl_c = mat4_transform(cam.vp_world, 32.0f, 2.0f, 32.0f);
        const Vec4f gpu_c = mat4_transform(gpu_vp, 32.0f, 2.0f, 32.0f);
        CHECK(near_f(gl_c.x, gpu_c.x) && near_f(gl_c.y, gpu_c.y) && near_f(gl_c.w, gpu_c.w));
        CHECK(near_f(gpu_c.z / gpu_c.w, 0.5f * (gl_c.z / gl_c.w) + 0.5f, 1e-5f));
        CHECK(gpu_c.z / gpu_c.w > 0.0f && gpu_c.z / gpu_c.w < 1.0f);

        const Mat4f persp = mat4_perspective_gpu(1.0f, 1.5f, 2.0f, 100.0f);
        const Vec4f pn = mat4_transform(persp, 0.0f, 0.0f, -2.0f);
        const Vec4f pf = mat4_transform(persp, 0.0f, 0.0f, -100.0f);
        CHECK(near_f(pn.z / pn.w, 0.0f));
        CHECK(near_f(pf.z / pf.w, 1.0f));
        const Mat4f ortho = mat4_ortho_gpu(-4.0f, 4.0f, -2.0f, 2.0f, 1.0f, 9.0f);
        const Vec4f on = mat4_transform(ortho, 4.0f, -2.0f, -1.0f);
        const Vec4f of = mat4_transform(ortho, 0.0f, 0.0f, -9.0f);
        CHECK(near_f(on.x, 1.0f) && near_f(on.y, -1.0f) && near_f(on.z, 0.0f));
        CHECK(near_f(of.z, 1.0f));

        const Mat4f lvp = directional_light_view_proj(Vec3f{0.3f, 0.9f, 0.3f}, Vec3f{32.0f, 0.0f, 32.0f}, 40.0f);
        const Vec4f lc = mat4_transform(lvp, 32.0f, 0.0f, 32.0f);
        CHECK(near_f(lc.x, 0.0f, 1e-4f) && near_f(lc.y, 0.0f, 1e-4f));
        CHECK(lc.z > 0.0f && lc.z < 1.0f);
        const Vec4f lt = mat4_transform(lvp, 32.0f + 30.0f, 0.0f, 32.0f);
        CHECK(std::fabs(lt.x) < 1.0f);
        const Mat4f straight_down = directional_light_view_proj(Vec3f{0.0f, 1.0f, 0.0f}, Vec3f{0.0f, 0.0f, 0.0f}, 10.0f);
        const Vec4f sd = mat4_transform(straight_down, 0.0f, 0.0f, 0.0f);
        CHECK(std::isfinite(sd.x) && std::isfinite(sd.z) && sd.z > 0.0f && sd.z < 1.0f);
    }

    // 3. Render-scale planning, heightfield encoding, depth / texel format tables.
    {
        const RenderScalePlan p75 = plan_render_scale(1920, 1080, 0.75f);
        CHECK(p75.render_w == 1440 && p75.render_h == 810 && p75.upscale && near_f(p75.scale, 0.75f));
        const RenderScalePlan p1 = plan_render_scale(100, 80, 2.0f);
        CHECK(p1.render_w == 100 && p1.render_h == 80 && !p1.upscale && near_f(p1.scale, 1.0f));
        const RenderScalePlan plo = plan_render_scale(100, 80, 0.1f);
        CHECK(plo.render_w == 50 && plo.render_h == 40 && plo.upscale);
        const RenderScalePlan pnan = plan_render_scale(64, 64, std::nanf(""));
        CHECK(pnan.render_w == 64 && !pnan.upscale);
        const RenderScalePlan pzero = plan_render_scale(0, -5, 0.8f);
        CHECK(pzero.render_w == 1 && pzero.render_h == 1 && !pzero.upscale);

        CHECK(encode_height_unorm16(0.0f) == 0u);
        CHECK(encode_height_unorm16(1.0f) == 65535u);
        CHECK(encode_height_unorm16(0.5f) == 32768u);
        CHECK(encode_height_unorm16(-3.0f) == 0u);
        CHECK(encode_height_unorm16(7.0f) == 65535u);
        CHECK(encode_height_unorm16(std::nanf("")) == 0u);

        CHECK(choose_depth_format(true, true) == SDL_GPU_TEXTUREFORMAT_D32_FLOAT);
        CHECK(choose_depth_format(false, true) == SDL_GPU_TEXTUREFORMAT_D24_UNORM);
        CHECK(choose_depth_format(false, false) == SDL_GPU_TEXTUREFORMAT_D16_UNORM);
        CHECK(texel_bytes(SDL_GPU_TEXTUREFORMAT_R16_UNORM) == 2u);
        CHECK(texel_bytes(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM) == 4u);
        CHECK(texel_bytes(SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT) == 8u);
        CHECK(texel_bytes(SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT) == 16u);
        CHECK(texel_bytes(SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM) == 0u);
    }

    // 4. Constant-block packing and unit meshes.
    {
        Gpu3DFrame f{};
        f.time_sec = 3.5f;
        f.terrain.height_scale = 6.0f;
        f.terrain.grid_cells = 5000u;
        f.terrain.map_w_tiles = 80.0f;
        f.terrain.map_h_tiles = 40.0f;
        f.terrain.water_level = 1.5f;
        f.shadows = false;
        f.light.dir_to_light = Vec3f{0.0f, 2.0f, 0.0f};
        const Gpu3DFrameVS vs = Gpu3DSceneRenderer::pack_frame_vs(f, mat4_identity(), 9.0f, 4.0f, 256u, 128u);
        CHECK(near_f(vs.eye_time[3], 3.5f));
        CHECK(near_f(vs.cam_right[3], 80.0f) && near_f(vs.cam_up[3], 40.0f));
        CHECK(near_f(vs.terrain[0], 6.0f) && near_f(vs.terrain[1], 1024.0f));
        CHECK(near_f(vs.terrain[2], 1.0f / 256.0f) && near_f(vs.terrain[3], 1.0f / 128.0f));
        CHECK(near_f(vs.pose[0], 9.0f) && near_f(vs.pose[1], 4.0f) && near_f(vs.pose[3], 0.25f));
        const Gpu3DFrameVS rest = Gpu3DSceneRenderer::pack_frame_vs(f, mat4_identity(), 0.0f, 0.0f, 0u, 0u);
        CHECK(near_f(rest.pose[1], 0.0f) && near_f(rest.terrain[2], 1.0f));
        const Gpu3DFrameFS fs = Gpu3DSceneRenderer::pack_frame_fs(f);
        CHECK(near_f(fs.key_dir[1], 1.0f) && near_f(fs.key_dir[0], 0.0f));
        CHECK(near_f(fs.sky_color[3], 0.0f));
        CHECK(near_f(fs.key_color[3], 1.0f / static_cast<float>(Gpu3DSceneRenderer::kShadowMapSize)));
        CHECK(near_f(fs.eye_pos[3], 1.5f) && near_f(fs.scene[0], 6.0f) && near_f(fs.scene[1], 3.5f));
        CHECK(near_f(fs.materials[2][0], 0.9f));
        CHECK(near_f(fs.environment[0], 0.0f));
        f.terrain.volcano = true;
        CHECK(near_f(Gpu3DSceneRenderer::pack_frame_fs(f).world_fs[1], 2.0f));
        CHECK(near_f(Gpu3DSceneRenderer::pack_frame_vs(f, mat4_identity(), 0, 0, 1u, 1u).world[1], 2.0f));

        const std::vector<float> gv = Gpu3DSceneRenderer::make_terrain_grid_vertices(2u);
        const std::vector<uint32_t> gi = Gpu3DSceneRenderer::make_terrain_grid_indices(2u);
        CHECK(gv.size() == 18u && gi.size() == 24u);
        CHECK(*std::max_element(gi.begin(), gi.end()) == 8u);
        CHECK(near_f(gv[16], 2.0f) && near_f(gv[17], 2.0f));
        CHECK(Gpu3DSceneRenderer::make_terrain_grid_indices(0u).size() == 6u);
        const std::vector<float> beam = Gpu3DSceneRenderer::make_beam_ribbon_vertices(Gpu3DSceneRenderer::kBeamSegments);
        CHECK(beam.size() == Gpu3DSceneRenderer::kBeamSegments * 12u);
        CHECK(near_f(beam.front(), 0.0f) && near_f(beam[beam.size() - 4u], 1.0f));
    }

    // 5. CLI: --gpu-backend sdl-gpu|gl|sdl (Stage 2B spelling of --backend).
    {
        char a0[] = "ants";
        char f1[] = "--gpu-backend";
        char v1[] = "sdl-gpu";
        char* argv_gpu[] = {a0, f1, v1};
        const ApplicationConfig c1 = Application::parse_arguments(3, argv_gpu);
        CHECK(c1.startup_error.empty() && c1.gpu_backend && !c1.gl_backend);
        char eq_gl[] = "--gpu-backend=gl";
        char* argv_gl[] = {a0, eq_gl};
        const ApplicationConfig c2 = Application::parse_arguments(2, argv_gl);
        CHECK(c2.startup_error.empty() && !c2.gpu_backend && c2.gl_backend);
        char eq_sdlgpu[] = "--backend=sdl-gpu";
        char* argv_b[] = {a0, eq_sdlgpu};
        const ApplicationConfig c3 = Application::parse_arguments(2, argv_b);
        CHECK(c3.startup_error.empty() && c3.gpu_backend);
        char eq_bad[] = "--gpu-backend=vulkan9";
        char* argv_bad[] = {a0, eq_bad};
        CHECK(!Application::parse_arguments(2, argv_bad).startup_error.empty());
        char eq_empty[] = "--gpu-backend=";
        char* argv_empty[] = {a0, eq_empty};
        CHECK(!Application::parse_arguments(2, argv_empty).startup_error.empty());
    }

    // 6. Uninitialised safety.
    {
        Gpu3DDevice dev;
        CHECK(!dev.valid());
        CHECK(!dev.attach(nullptr));
        CHECK(!dev.last_error().empty());
        CHECK(!dev.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, 64u));
        CHECK(!dev.create_texture(Gpu3DTextureDesc{}));
        CHECK(!dev.create_sampler(GpuSamplerKind::LinearClamp));
        Gpu3DContext ctx(dev);
        CHECK(!ctx.begin());
        CHECK(!ctx.recording());
        CHECK(!ctx.submit());
        Gpu3DSceneRenderer r;
        CHECK(!r.init(dev));
        CHECK(!r.initialized());
        Gpu3DFrame f{};
        CHECK(!r.render(ctx, f, Gpu3DCompositeTarget{}));
        GpuBuffer moved_from;
        GpuBuffer moved_to(static_cast<GpuBuffer&&>(moved_from));
        CHECK(!moved_to && !moved_from);
    }

    // 7. Native hardware: every SDL_GPU driver that can be created here.
    if (SDL_Init(SDL_INIT_VIDEO)) {
        const char* vid = SDL_GetCurrentVideoDriver();
        const bool is_dummy = (vid != nullptr && std::strcmp(vid, "dummy") == 0);
        if (!is_dummy) {
            SDL_GetLogOutputFunction(&g_prev_log_fn, &g_prev_log_ud);
            SDL_SetLogOutputFunction(capture_log, g_prev_log_ud);
            const char* drivers[] = {"direct3d12", "vulkan", "metal"};
            for (const char* drv : drivers) {
                bool listed = false;
                for (int i = 0; i < SDL_GetNumGPUDrivers(); ++i) {
                    const char* name = SDL_GetGPUDriver(i);
                    if (name != nullptr && std::strcmp(name, drv) == 0) listed = true;
                }
                if (!listed) continue;
                run_part2_driver(drv);
                run_live_shared_swapchain(drv);
            }
            SDL_SetLogOutputFunction(g_prev_log_fn, g_prev_log_ud);
        } else {
            std::cout << "[test_gpu3d_rhi] dummy video driver: hardware SDL_GPU part skipped\n";
        }
        SDL_Quit();
    }

    std::cout << "[test_gpu3d_rhi] Passed: " << g_pass << ", Failed: " << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
