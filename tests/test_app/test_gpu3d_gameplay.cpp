// Epic #339 Stage 2 Milestone C (suite 3.61): live 3D gameplay on the SDL_GPU RHI.
//
//   1. Headless pure checks (run everywhere, including SDL_VIDEO_DRIVER=dummy): procedural fallback meshes, material
//      slots, facing yaw, clip selection and pose rows, the level heightfield / water mask / dirty signature on real
//      levels, canvas placement + NDC crop math, procedural terrain albedo, GLB conversion (when models_3d is present).
//   2. Headless devices per native driver (Direct3D 12, Vulkan; debug validation on, also under dummy video):
//      Gpu3DWorldRenderer renders real simulation frames of ISLANDS.LVL (terrain, water, ants, structures, VFX) into an
//      offscreen RGBA8 target: non-blank, distinct colors, dirty-tracked terrain uploads, bit-exact determinism,
//      FSR 1 render scale, zero SDL GPU warnings, cross-API parity.
//   3. Live hidden window per driver (skipped under dummy): a real Renderer on SdlGpu2dBackend boots the 3D view
//      (enable_view_3d), renders TREASURE.LVL simulation frames with the HUD on top through the normal Renderer /
//      HUD path, reads the canvas back (3D world + HUD), checks overlay projection, frame pacing and validation.
//
// Options: --dump <dir> (PNG frames), --models <dir> (models_3d packs), --proof <png> (1920x1080 Direct3D 12 frame).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

#include <SDL3/SDL.h>

#include "ants_app/hud.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/render3d/gpu3d_world.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render_backend_gpu.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

using namespace ants::app;
using namespace ants::app::render3d;
using namespace ants::app::render3d::gpu;

namespace {

int g_pass = 0;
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

bool near_f(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

int g_gpu_log_issues = 0;
SDL_LogOutputFunction g_prev_log_fn = nullptr;
void* g_prev_log_ud = nullptr;

void SDLCALL capture_log(void* userdata, int category, SDL_LogPriority priority, const char* message) {
    if (category == SDL_LOG_CATEGORY_GPU && priority >= SDL_LOG_PRIORITY_WARN) {
        ++g_gpu_log_issues;
        std::cerr << "[test_gpu3d_gameplay] SDL GPU log: " << (message != nullptr ? message : "") << "\n";
    }
    if (g_prev_log_fn != nullptr) g_prev_log_fn(userdata, category, priority, message);
}

bool dummy_video() {
    const char* d = SDL_getenv_unsafe("SDL_VIDEO_DRIVER");
    return d != nullptr && std::strcmp(d, "dummy") == 0;
}

size_t distinct_colors(const std::vector<uint8_t>& px, int32_t w, const SDL_Rect& r) {
    std::unordered_set<uint32_t> set;
    for (int32_t y = r.y; y < r.y + r.h; ++y) {
        for (int32_t x = r.x; x < r.x + r.w; ++x) {
            const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
            set.insert(static_cast<uint32_t>(px[o]) | (static_cast<uint32_t>(px[o + 1u]) << 8) |
                       (static_cast<uint32_t>(px[o + 2u]) << 16));
        }
    }
    return set.size();
}

void write_png(const std::string& path, const std::vector<uint8_t>& rgba, int32_t w, int32_t h) {
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * static_cast<size_t>(h) * 3u);
    for (size_t i = 0, n = static_cast<size_t>(w) * static_cast<size_t>(h); i < n; ++i) {
        rgb[i * 3u] = rgba[i * 4u];
        rgb[i * 3u + 1u] = rgba[i * 4u + 1u];
        rgb[i * 3u + 2u] = rgba[i * 4u + 2u];
    }
    const std::string png = encode_png_rgb(rgb.data(), w, h);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(png.data(), static_cast<std::streamsize>(png.size()));
}

struct Options {
    std::string dump_dir;
    std::string models_dir;
    std::string proof_path;
    std::string proof_islands;
    std::string proof_canyon, proof_volcano, photo_dir;
};

bool load_level(const char* name, ants::assets::LevelData& out) {
    if (out.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/" + name)) return true;
    return out.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/" + name);
}

// ------------------------------------------------------------------------------------------------
// 1. Headless pure checks
// ------------------------------------------------------------------------------------------------
void test_pure(const Options& opt) {
    // Procedural meshes.
    for (uint32_t cls = 0; cls < kGpuWorldAntClasses; ++cls) {
        const Gpu3DMeshCpu m = make_procedural_ant_mesh(cls);
        CHECK(m.valid());
        CHECK(m.indices.size() % 3u == 0u);
        bool in_range = true;
        bool team1 = false;
        bool team2 = false;
        for (uint32_t i : m.indices) in_range = in_range && i < m.vertices.size();
        for (const Gpu3DModelVertex& v : m.vertices) {
            team1 = team1 || v.meta[1] == 1u;
            team2 = team2 || v.meta[1] == 2u;
        }
        CHECK(in_range);
        CHECK(team1 && team2);
        CHECK(near_f(m.bbox_min[1], 0.0f, 0.02f));  // feet on the ground
        CHECK(m.bbox_max[1] > 0.25f && m.bbox_max[1] < 0.5f);
    }
    for (uint8_t s = 0; s < static_cast<uint8_t>(Gpu3DItemShape::Count); ++s) {
        const Gpu3DMeshCpu m = make_procedural_item_mesh(static_cast<Gpu3DItemShape>(s));
        CHECK(m.valid());
        bool in_range = true;
        for (uint32_t i : m.indices) in_range = in_range && i < m.vertices.size();
        CHECK(in_range);
    }
    // Materials, yaw, clips.
    CHECK(material_slot_for(0.0f, 0.55f, 0.0f) == 0u);
    CHECK(material_slot_for(0.0f, 0.20f, 0.0f) == 1u);
    CHECK(material_slot_for(0.95f, 0.30f, 0.0f) == 2u);
    CHECK(material_slot_for(0.0f, 0.90f, 0.0f) == 3u);
    CHECK(material_slot_for(0.0f, 0.50f, 0.8f) == 7u);
    CHECK(world_material_table()[7].z > 1.0f);
    CHECK(near_f(ant_facing_yaw(4u), 0.0f));
    CHECK(near_f(ant_facing_yaw(2u), 1.5707963f));
    CHECK(near_f(ant_facing_yaw(0u), 3.1415926f));
    CHECK(near_f(ant_facing_yaw(14u), ant_facing_yaw(6u)));
    SceneAnt a{};
    bool loops = false;
    a.state = ants::sim::UnitState::Walking;
    CHECK(std::strcmp(ant_clip_key(a, loops), "walk") == 0 && loops);
    a.is_holding = true;
    CHECK(std::strcmp(ant_clip_key(a, loops), "carrywalk") == 0);
    a.is_holding = false;
    a.state = ants::sim::UnitState::Attacking;
    CHECK(std::strcmp(ant_clip_key(a, loops), "attack") == 0 && !loops);
    a.state = ants::sim::UnitState::Dead;
    a.id = 6u;
    CHECK(std::strcmp(ant_clip_key(a, loops), "death3") == 0 && !loops);
    a.state = ants::sim::UnitState::Idle;
    CHECK(std::strcmp(ant_clip_key(a, loops), "idle") == 0 && loops);
    const Gpu3DClip clip{"walk", 10u, 11u, 1.0f};
    CHECK(near_f(clip_pose_row(clip, 0.0f, true), 10.0f));
    CHECK(near_f(clip_pose_row(clip, 0.5f, true), 15.0f));
    CHECK(near_f(clip_pose_row(clip, 1.25f, true), 12.5f));
    CHECK(near_f(clip_pose_row(clip, 3.0f, false), 20.0f));

    // Heightfield + water mask + signature on real levels.
    ants::assets::LevelData islands;
    CHECK(load_level("ISLANDS.LVL", islands));
    ants::sim::SimulationEngine sim;
    sim.init(islands, 7u);
    Gpu3DHeightfield hf;
    build_heightfield(sim.grid(), hf);
    CHECK(hf.width == sim.grid().width() && hf.height == sim.grid().height());
    CHECK(hf.texels.size() == static_cast<size_t>(hf.width) * hf.height);
    CHECK(!hf.water.empty());
    CHECK(near_f(hf.lift, kGpuWorldWaterDepth, 1e-3f));
    CHECK(hf.water_level < hf.lift && hf.water_level > 0.0f);
    float area = 0.0f;
    for (const Gpu3DWaterRect& r : hf.water) area += r.rect[2] * r.rect[3];
    uint32_t water_cells = 0u;
    uint32_t land_x = 0u;
    uint32_t land_z = 0u;
    uint32_t wet_x = 0u;
    uint32_t wet_z = 0u;
    for (uint32_t z = 0; z < sim.grid().height(); ++z) {
        for (uint32_t x = 0; x < sim.grid().width(); ++x) {
            const auto& c = sim.grid().get_cell(x, z);
            const bool wet = c.terrain_type == ants::sim::TERRAIN_WATER || c.surface_type == ants::sim::SurfaceType::Water;
            if (wet) {
                ++water_cells;
                wet_x = x;
                wet_z = z;
            } else {
                land_x = x;
                land_z = z;
            }
        }
    }
    CHECK(near_f(area, static_cast<float>(water_cells), 0.5f));
    CHECK(near_f(hf.sample(static_cast<float>(land_x) + 0.5f, static_cast<float>(land_z) + 0.5f), hf.lift, 1e-3f));
    CHECK(hf.sample(static_cast<float>(wet_x) + 0.5f, static_cast<float>(wet_z) + 0.5f) < hf.lift - 0.1f);
    CHECK(terrain_signature(sim.grid()) == hf.signature);
    ants::sim::Grid edited = sim.grid();
    edited.set_terrain(static_cast<int32_t>(land_x), static_cast<int32_t>(land_z), ants::sim::TERRAIN_WATER);
    CHECK(terrain_signature(edited) != hf.signature);

    ants::assets::LevelData treasure;
    CHECK(load_level("TREASURE.LVL", treasure));
    ants::sim::SimulationEngine sim_t;
    sim_t.init(treasure, 7u);
    Gpu3DHeightfield flat;
    build_heightfield(sim_t.grid(), flat);
    CHECK(!flat.has_elevation);  // #405: classic maps stay flat
    CHECK(near_f(flat.sample_gameplay(3.5f, 3.5f), 0.0f, 1e-3f) || !flat.water.empty());

    // Placement: a 960x540 canvas fitted into a 1920x1080 target doubles every rectangle.
    const Gpu3DWorldPlacement p = compute_world_placement(960, 540, 1920, 1080, LayoutRect{0, 0, 960, 540}, 10, 20, 600, 400);
    CHECK(p.valid);
    CHECK(p.dst.x == 20 && p.dst.y == 40 && p.dst.w == 1200 && p.dst.h == 800);
    CHECK(near_f(p.canvas_per_pixel_x, 0.5f) && near_f(p.canvas_per_pixel_y, 0.5f));
    CHECK(p.crop == mat4_identity());
    const Gpu3DWorldPlacement pc = compute_world_placement(960, 540, 960, 540, LayoutRect{0, 0, 960, 540}, 760, 0, 400, 540);
    CHECK(pc.valid && pc.dst.w == 200 && pc.crop != mat4_identity());
    const Mat4f crop = ndc_crop_matrix(0.0f, -1.0f, 1.0f, 1.0f);
    const Vec4f c0 = mat4_transform(crop, 0.0f, 0.0f, 0.3f);
    const Vec4f c1 = mat4_transform(crop, 1.0f, 1.0f, 0.3f);
    CHECK(near_f(c0.x, -1.0f) && near_f(c1.x, 1.0f) && near_f(c1.y, 1.0f) && near_f(c0.z, 0.3f));
    // The right half of a 400-wide viewport cropped to its first 200 pixels maps NDC x 0 -> +1.
    const Vec4f e = mat4_transform(pc.crop, 0.0f, 0.0f, 0.0f);
    CHECK(near_f(e.x, 1.0f, 1e-3f));

    // Terrain albedo layers (8 Hyperrealism layers) and Stage 2D pure helpers.
    const auto g = make_terrain_albedo_layer(0u, 32u);
    const auto r = make_terrain_albedo_layer(2u, 32u);
    const auto mud = make_terrain_albedo_layer(4u, 32u);
    const auto mesa = make_terrain_albedo_layer(6u, 32u);
    CHECK(g.size() == 32u * 32u * 4u && g != r && mud != mesa);
    CHECK(g[0] > g[1] && g[1] > g[2]);  // dry grass and loam stay earthy without photos
    CHECK(mesa[0] > mesa[2]);           // sandstone mesa is warm ochre

    // Rounded organic material & shoreline map on ISLANDS.LVL.
    CHECK(hf.material_rgba.size() == static_cast<size_t>(hf.width) * hf.height * 4u);
    bool has_water_alpha = false;
    bool has_shore_grad = false;
    bool has_dry_inland = false;
    for (size_t i = 0u; i < static_cast<size_t>(hf.width) * hf.height; ++i) {
        const uint8_t alpha = hf.material_rgba[i * 4u + 3u];
        if (alpha >= 230u) has_water_alpha = true;
        else if (alpha > 15u && alpha < 230u) has_shore_grad = true;
        else if (alpha == 0u) has_dry_inland = true;
    }
    CHECK(has_water_alpha && has_shore_grad && has_dry_inland);

    // #406 overhead prop/foliage classification parity.
    {
        ItemMetric m{};
        m.scale = 1.0f;
        m.size[1] = 0.2f;
        m.key_lower = "flower01";
        CHECK(gpu_is_overhead_prop(m));
        m.key_lower = "grassmed1";
        CHECK(gpu_is_overhead_prop(m));
        m.key_lower = "clover02";
        CHECK(gpu_is_overhead_prop(m));
        m.key_lower = "mush01";
        CHECK(gpu_is_overhead_prop(m));
        m.key_lower = "bolt01";
        m.size[1] = 0.9f;
        CHECK(!gpu_is_overhead_prop(m));
        m.key_lower = "screw02";
        CHECK(!gpu_is_overhead_prop(m));
        m.key_lower = "bridge_h";
        m.is_bridge = true;
        CHECK(!gpu_is_overhead_prop(m));
        m.is_bridge = false;
        m.key_lower = "rockbig";
        m.size[1] = 0.75f;
        CHECK(gpu_is_overhead_prop(m));
        m.size[1] = 0.30f;
        CHECK(!gpu_is_overhead_prop(m));
    }

    // Outer surround berm (0 inside map, rises outside, keeps Grand Canyon gorge open).
    CHECK(near_f(gpu_surround_berm(10.0f, 10.0f, 44.0f, 36.0f, false, 0.0f), 0.0f, 1e-5f));
    CHECK(gpu_surround_berm(-4.0f, 10.0f, 44.0f, 36.0f, false, 0.0f) > 0.15f);
    CHECK(near_f(gpu_surround_berm(22.0f, -4.0f, 44.0f, 36.0f, true, 0.0f), 0.0f, 1e-5f));
    CHECK(gpu_surround_berm(-4.0f, 10.0f, 44.0f, 36.0f, true, kGpuWorldCanyonRim) > 0.05f);

    // Grand Canyon 4x3 moving platform deck, piers, and heightfield (#379/#400/#417).
    {
        const Gpu3DMeshCpu deck = make_canyon_deck_mesh();
        const Gpu3DMeshCpu piers = make_canyon_piers_mesh();
        CHECK(deck.valid() && piers.valid());
        CHECK(deck.bbox_max[0] - deck.bbox_min[0] > 3.9f && deck.bbox_max[2] - deck.bbox_min[2] > 2.9f);
        ants::assets::LevelData canyon_lvl;
        CHECK(load_level("GRANDCANYON.LVL", canyon_lvl));
        ants::sim::SimulationEngine sim_c;
        sim_c.init(canyon_lvl, 7u);
        Gpu3DHeightfield chf;
        build_heightfield(sim_c.grid(), chf);
        CHECK(chf.canyon && chf.has_elevation && chf.water.empty());
        CHECK(near_f(chf.sample_gameplay(4.5f, 10.5f), kGpuWorldCanyonRim, 0.05f));
        CHECK(near_f(chf.sample_gameplay(22.5f, 18.5f), 0.0f, 0.05f));
        CHECK(near_f(chf.sample_gameplay(16.5f, 8.5f), kGpuWorldCanyonRim, 0.05f));  // flush dock berth
    }

    // Real GLB conversion + Stage 2D per-pixel Texture2DArray packing when a models_3d pack is installed.
    const std::string dir = discover_models_3d_dir(ANTS_SOURCE_DIR, opt.models_dir);
    ModelPackBundle bundle;
    if (!dir.empty() && bundle.load_from_dir(dir, false, nullptr)) {
        const uint8_t* ptr = nullptr;
        size_t sz = 0u;
        CHECK(bundle.ants_pack().read_entry("ant_worker_lod1.glb", ptr, sz));
        BakedGltfCpu cpu{};
        CHECK(bake_glb_cpu(ptr, sz, true, cpu, nullptr, 30.0f));
        Gpu3DMeshCpu mesh;
        CHECK(convert_baked_glb(cpu, {}, mesh));
        CHECK(mesh.valid() && mesh.pose_rows > 0u && mesh.pose_width == cpu.node_count * 3u);
        CHECK(mesh.find_clip("walk") != nullptr && mesh.find_clip("idle") != nullptr);
        bool team = false;
        for (const Gpu3DModelVertex& v : mesh.vertices) team = team || v.meta[1] != 0u;
        CHECK(team);
        // Synthetic texture pack check on a real GLB item.
        const std::vector<uint8_t> synth(16u * 16u * 4u, 200u);
        std::vector<Gpu3DBakeTexture> btex(cpu.material_count, Gpu3DBakeTexture{16, 16, synth.data()});
        Gpu3DMeshCpu tmesh;
        Gpu3DTextureArrayCpu tarr;
        CHECK(convert_baked_glb(cpu, btex, tmesh, &tarr));
        CHECK(tarr.valid() && tarr.layers >= 1u);
        std::cout << "[test_gpu3d_gameplay] GLB worker: " << mesh.vertices.size() << " vertices, " << mesh.pose_rows
                  << " pose rows, " << mesh.clips.size() << " clips\n";
    } else {
        std::cout << "[test_gpu3d_gameplay] models_3d packs not found: GLB conversion skipped (procedural meshes)\n";
    }
}

// ------------------------------------------------------------------------------------------------
// 2. Headless device per driver
// ------------------------------------------------------------------------------------------------
struct HeadlessResult {
    bool ran{false};
    std::vector<uint8_t> pixels;
};

void build_scene(const ants::sim::SimulationEngine& sim, const SceneLevelCache& cache,
                 const ants::assets::AssetArchive& archive, int32_t cam_x, int32_t cam_y, SceneList& out) {
    SceneInputs in{};
    in.cam_x = cam_x;
    in.cam_y = cam_y;
    in.view_w = 960;
    in.view_h = 540;
    in.cull_enabled = true;
    in.cull_margin_tiles = kScene3DCullMarginTiles;
    in.archive = &archive;
    in.include_terrain = false;
    in.include_fog = false;
    scene_list::build(sim.get_world_state(), sim.grid(), cache, in, out);
}

HeadlessResult run_headless(const char* driver, const Options& opt, const ants::assets::AssetArchive& archive) {
    HeadlessResult res;
    Gpu3DWorldRenderer world;
    std::string err;
    if (!world.init_headless(driver, true, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, ANTS_SOURCE_DIR, opt.models_dir, &err)) {
        std::cout << "[test_gpu3d_gameplay] headless " << driver << " skipped: " << err << "\n";
        return res;
    }
    res.ran = true;
    ants::assets::LevelData level;
    CHECK(load_level("ISLANDS.LVL", level));
    ants::sim::SimulationEngine sim;
    sim.init(level, 42u);
    const SceneLevelCache cache = SceneLevelCache::build(level, &archive);
    const auto& ants0 = sim.get_world_state().ants;
    CHECK(!ants0.empty());
    const int32_t cam_x = (ants0.empty() ? 0 : ants0[0].px) - 480;
    const int32_t cam_y = (ants0.empty() ? 0 : ants0[0].py) - 270;

    constexpr int32_t kW = 960;
    constexpr int32_t kH = 540;
    Gpu3DTextureDesc td{};
    td.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    td.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    td.width = kW;
    td.height = kH;
    GpuTexture target = world.device().create_texture(td);
    CHECK(static_cast<bool>(target));

    Gpu3DWorldView view{};
    view.canvas_w = kW;
    view.canvas_h = kH;
    view.picture = LayoutRect{0, 0, kW, kH};
    view.viewport_w = kW;
    view.viewport_h = kH;
    view.cam_x_px = static_cast<float>(cam_x);
    view.cam_y_px = static_cast<float>(cam_y);
    Gpu3DCompositeTarget tgt{};
    tgt.texture = target.get();
    tgt.tex_w = kW;
    tgt.tex_h = kH;
    tgt.clear = true;

    SceneList scene;
    bool all_ok = true;
    for (int f = 0; f < 12; ++f) {
        for (int t = 0; t < 3; ++t) sim.tick();
        build_scene(sim, cache, archive, cam_x, cam_y, scene);
        view.time_sec = static_cast<float>(f) * 0.05f;
        all_ok = world.render_world(sim.get_world_state(), sim.grid(), scene, &archive, view, tgt) && all_ok;
    }
    CHECK(all_ok);
    if (!all_ok) std::cerr << "render_world: " << world.last_error() << "\n";
    const Gpu3DWorldStats st = world.stats();
    CHECK(st.terrain_uploads == 1u);  // static terrain uploaded once across 12 frames
    CHECK(st.ant_instances > 0u);
    CHECK(st.item_instances > 0u);
    CHECK(st.surround_instances > 0u);
    CHECK(st.water_rects > 0u);
    CHECK(st.passes == 3u && st.draws >= 4u);  // shadow, scene, composite
    world.device().wait_idle();

    res.pixels.assign(static_cast<size_t>(kW) * kH * 4u, 0u);
    CHECK(world.device().read_texture(target, 0u, res.pixels.data(), res.pixels.size()));
    const size_t colors = distinct_colors(res.pixels, kW, SDL_Rect{0, 0, kW, kH});
    CHECK(colors > 2000u);

    // Determinism: the same frame twice is bit-exact.
    CHECK(world.render_world(sim.get_world_state(), sim.grid(), scene, &archive, view, tgt));
    world.device().wait_idle();
    std::vector<uint8_t> again(res.pixels.size());
    CHECK(world.device().read_texture(target, 0u, again.data(), again.size()));
    CHECK(again == res.pixels);

    // Ants change the image: an empty scene differs from the populated one.
    SceneList empty;
    empty.map_width = scene.map_width;
    empty.map_height = scene.map_height;
    CHECK(world.render_world(sim.get_world_state(), sim.grid(), empty, &archive, view, tgt));
    world.device().wait_idle();
    std::vector<uint8_t> bare(res.pixels.size());
    CHECK(world.device().read_texture(target, 0u, bare.data(), bare.size()));
    CHECK(bare != res.pixels);

    // FSR 1 at 0.75: upscaled, close to native.
    view.render_scale = 0.75f;
    CHECK(world.render_world(sim.get_world_state(), sim.grid(), scene, &archive, view, tgt));
    CHECK(world.stats().upscaled && world.stats().render_w == 720);
    world.device().wait_idle();
    std::vector<uint8_t> fsr(res.pixels.size());
    CHECK(world.device().read_texture(target, 0u, fsr.data(), fsr.size()));
    double diff = 0.0;
    for (size_t i = 0; i < fsr.size(); ++i) diff += std::abs(static_cast<int>(fsr[i]) - static_cast<int>(res.pixels[i]));
    diff /= static_cast<double>(fsr.size());
    CHECK(diff < 12.0);

    // The same dynamic pitch drives the near-camera projection and sky uniforms.
    Gpu3DWorldView closeup = view;
    closeup.zoom = 16.0f;
    CHECK(world.render_world(sim.get_world_state(), sim.grid(), scene, &archive, closeup, tgt));
    world.device().wait_idle();
    CHECK(near_f(world.frame().cam_up.y, closeup.tilt.at(16.0f).cosine, 0.0001f));
    CHECK(world.frame().cam_up.y > 0.95f);

    // Dirty tracking: a terrain edit is picked up by the periodic signature check.
    ants::sim::Grid edited = sim.grid();
    edited.set_terrain(1, 1, edited.get_cell(1u, 1u).terrain_type == ants::sim::TERRAIN_WATER ? ants::sim::TERRAIN_WALKABLE
                                                                                                : ants::sim::TERRAIN_WATER);
    for (int i = 0; i < 61; ++i) CHECK(world.build_frame(sim.get_world_state(), edited, scene, &archive, view, kW, kH));
    CHECK(world.stats().terrain_uploads == 2u);

    // Grand Canyon headless rendering (#379/#400): sandstone cliffs + 3 moving 4x3 decks + centerpiece pizza.
    {
        ants::assets::LevelData canyon_lvl;
        CHECK(load_level("GRANDCANYON.LVL", canyon_lvl));
        ants::sim::SimulationEngine sim_c;
        sim_c.init(canyon_lvl, 42u);
        for (int t = 0; t < 110; ++t) sim_c.tick();  // move platforms mid-gorge
        const SceneLevelCache ccache = SceneLevelCache::build(canyon_lvl, &archive);
        SceneList cscene;
        const int32_t ccx = 22 * 32 - 480;
        const int32_t ccy = 18 * 32 - 270;
        build_scene(sim_c, ccache, archive, ccx, ccy, cscene);
        Gpu3DWorldView cview = view;
        cview.cam_x_px = static_cast<float>(ccx);
        cview.cam_y_px = static_cast<float>(ccy);
        cview.render_scale = 1.0f;
        world.on_level_changed();
        CHECK(world.render_world(sim_c.get_world_state(), sim_c.grid(), cscene, &archive, cview, tgt));
        world.device().wait_idle();
        const Gpu3DWorldStats cst = world.stats();
        CHECK(cst.canyon_decks == 3u);
        CHECK(cst.item_instances > 0u);
        const auto& decks = sim_c.grid().platforms();
        const float deck_cx = static_cast<float>(decks[1].x256) / 256.0f + 2.0f;
        const float deck_cz = static_cast<float>(decks[1].row) + 1.5f;
        CHECK(near_f(world.sample_sim_elevation(deck_cx, deck_cz), kGpuWorldCanyonRim, 0.05f));
        std::vector<uint8_t> cpx(static_cast<size_t>(kW) * kH * 4u, 0u);
        CHECK(world.device().read_texture(target, 0u, cpx.data(), cpx.size()));
        CHECK(distinct_colors(cpx, kW, SDL_Rect{0, 0, kW, kH}) > 2000u);
    }

    // The first splash overlaps the second vent's telegraph. Exercise both even without photo assets.
    {
        ants::assets::LevelData vent_level;
        CHECK(load_level("VOLCANO.LVL", vent_level));
        ants::sim::SimulationEngine volcano;
        volcano.init(vent_level, 42u);
        for (int tick = 0; tick < ants::sim::MapHazardSystem::kStartDelay + 102; ++tick) volcano.tick();
        const SceneLevelCache vent_cache = SceneLevelCache::build(vent_level, &archive);
        SceneList list;
        build_scene(volcano, vent_cache, archive, 0, 0, list);
        world.on_level_changed();
        CHECK(world.render_world(volcano.get_world_state(), volcano.grid(), list, &archive, view, tgt));
        world.device().wait_idle();
        CHECK(world.frame().terrain.volcano && world.frame().water.empty());
        CHECK(world.stats().canyon_decks == 3u);
        bool pool = false;
        bool warning = false;
        for (const auto& disc : world.frame().discs) {
            pool |= disc.params[2] == 2.0f && near_f(disc.pos_radius[0], 4.5f, 0.01f);
            warning |= disc.params[2] == 0.0f && near_f(disc.pos_radius[2], 20.5f, 0.01f);
        }
        CHECK(pool && warning);
    }

    if (!opt.dump_dir.empty()) write_png(opt.dump_dir + "/gpu3d_gameplay_headless_" + driver + ".png", res.pixels, kW, kH);
    std::cout << "[test_gpu3d_gameplay] headless " << world.device().driver_name() << ": " << st.ant_instances << " ants, "
              << st.item_instances << " items (" << st.overhead_instances << " overhead), " << st.surround_instances
              << " surround, " << st.water_rects << " water rects, " << st.billboards << " billboards, "
              << st.model_batches << " batches, " << st.draws << " draws, " << colors << " colors, FSR diff " << diff
              << (st.glb_models ? ", GLB packs" : ", procedural meshes") << "\n";
    world.shutdown();
    return res;
}

// ------------------------------------------------------------------------------------------------
// 3. Live hidden window: Renderer + SdlGpu2dBackend + HUD
// ------------------------------------------------------------------------------------------------
void run_live(const char* driver, const Options& opt, const ants::assets::AssetArchive& archive, int32_t win_w,
              int32_t win_h, const std::string& proof_path, const char* level_name = "TREASURE.LVL",
              bool showcase_swimmer = false) {
    SDL_SetHint(SDL_HINT_GPU_DRIVER, driver);
    SDL_Window* win = SDL_CreateWindow("ants_gpu3d_gameplay", win_w, win_h, SDL_WINDOW_HIDDEN);
    if (win == nullptr) {
        std::cout << "[test_gpu3d_gameplay] live " << driver << " skipped: no window\n";
        return;
    }
    {
        Renderer renderer;
        if (!renderer.init(win, archive, BackendKind::Gpu2d)) {
            std::cout << "[test_gpu3d_gameplay] live " << driver << " skipped: SdlGpu2dBackend unavailable\n";
            SDL_DestroyWindow(win);
            return;
        }
        auto* gpu = static_cast<SdlGpu2dBackend*>(renderer.backend());
        CHECK(gpu->driver_name() == driver);
        gpu->set_swap_interval(0);
        renderer.set_canvas_size(960, 540);
        const ScreenLayout layout = ScreenLayout::full_bleed_size(960, 540);
        renderer.set_layout(layout);
        ants::assets::LevelData level;
        CHECK(load_level(level_name, level));
        ants::sim::SimulationEngine sim;
        sim.init(level, 42u);
        const int warmup_ticks = sim.grid().volcano() ? ants::sim::MapHazardSystem::kStartDelay + 72 : (sim.grid().canyon() ? 115 : 20);
        for (int t = 0; t < warmup_ticks; ++t) sim.tick();
        renderer.set_level(level);
        if (sim.grid().canyon()) {
            // Frame Grand Canyon gorge, sandstone cliffs, and mid-crossing 4x3 moving platform + centerpiece pizza.
            renderer.camera().zoom = sim.grid().volcano() ? 0.46f : 0.55f;
            renderer.camera().center_on(22 * 32, 18 * 32, level.width, level.height);
        } else if (showcase_swimmer) {
            // ISLANDS.LVL: frame outer backyard surround + lush island + smooth rounded shoreline + clear pond + Swimmer + flowers + foods.
            renderer.camera().zoom = 0.86f;
            const auto& snap0 = sim.get_world_state();
            if (!snap0.ants.empty()) {
                renderer.camera().center_on(snap0.ants[0].px + 72, snap0.ants[0].py + 48, level.width, level.height);
            }
        } else {
            const auto& snap0 = sim.get_world_state();
            if (!snap0.ants.empty()) renderer.camera().center_on(snap0.ants[0].px, snap0.ants[0].py, level.width, level.height);
        }
        std::string err;
        const bool ok3d = renderer.enable_view_3d(opt.models_dir, &err);
        if (!ok3d) std::cerr << "enable_view_3d: " << err << "\n";
        CHECK(ok3d);
        CHECK(renderer.is_view_3d_active());
        CHECK(renderer.gpu_world_3d() != nullptr && renderer.renderer_3d() == nullptr);
        if (!ok3d || renderer.gpu_world_3d() == nullptr) {
            renderer.shutdown();
            SDL_DestroyWindow(win);
            return;
        }
        renderer.set_render_scale_3d(proof_path.empty() ? 0.8f : 1.0f);

        HUD hud;
        hud.set_text_metrics(&renderer);
        hud.set_modern_3d_hud(true);
        hud.set_map_name(level.description);
        hud.set_layout(layout);
        CHECK(!renderer.load_hyper_photo_assets(""));
        if (!opt.photo_dir.empty()) {
            CHECK(renderer.load_hyper_photo_assets(opt.photo_dir));
            CHECK(!renderer.load_hyper_photo_assets(opt.photo_dir + "/missing"));
        }
        hud.init(0);

        // Locate a clear pond water tile near the camera centre for the ISLANDS.LVL Swimmer visibility proof.
        int32_t swim_px = 0;
        int32_t swim_py = 0;
        bool has_swim_spot = false;
        if (showcase_swimmer) {
            const int32_t cx_t = static_cast<int32_t>((renderer.camera().x + static_cast<float>(renderer.camera().viewport_w) * 0.5f) / 32.0f);
            const int32_t cy_t = static_cast<int32_t>((renderer.camera().y + static_cast<float>(renderer.camera().viewport_h) * 0.5f) / 32.0f);
            int32_t best_d2 = 999999;
            for (uint32_t r = 1u; r + 1u < sim.grid().height(); ++r) {
                for (uint32_t c = 1u; c + 1u < sim.grid().width(); ++c) {
                    const auto& cell = sim.grid().get_cell(c, r);
                    if (cell.terrain_type != ants::sim::TERRAIN_WATER) continue;
                    // Prefer an interior pond cell next to a shoreline so water clarity + shore bank read together.
                    bool adj_land = false;
                    for (int dr = -2; dr <= 2; ++dr) {
                        for (int dc = -2; dc <= 2; ++dc) {
                            const int32_t nc = static_cast<int32_t>(c) + dc;
                            const int32_t nr = static_cast<int32_t>(r) + dr;
                            if (sim.grid().in_bounds(nc, nr) &&
                                sim.grid().get_cell(static_cast<uint32_t>(nc), static_cast<uint32_t>(nr)).terrain_type != ants::sim::TERRAIN_WATER) {
                                adj_land = true;
                            }
                        }
                    }
                    if (!adj_land) continue;
                    const int32_t dx = static_cast<int32_t>(c) - cx_t;
                    const int32_t dy = static_cast<int32_t>(r) - cy_t;
                    const int32_t d2 = dx * dx + dy * dy;
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        swim_px = static_cast<int32_t>(c) * 32 + 16;
                        swim_py = static_cast<int32_t>(r) * 32 + 16;
                        has_swim_spot = true;
                    }
                }
            }
        }

        constexpr int kFrames = 30;
        std::vector<double> frame_ms;
        for (int f = 0; f < kFrames; ++f) {
            sim.tick();
            ants::sim::WorldState snap = sim.get_world_state();
            if (showcase_swimmer && has_swim_spot) {
                ants::sim::AntSnapshot swimmer{};
                swimmer.id = 99001u;
                swimmer.player_id = 0u;
                swimmer.type = ants::sim::AntType::Swimmer;
                swimmer.raw_type = ants::sim::AntType::Swimmer;
                swimmer.state = ants::sim::UnitState::Swimming;
                swimmer.is_swimming = true;
                swimmer.facing = 3u;  // SE facing shows snorkel, goggles, oxygen tank & flippers clearly
                swimmer.px = swim_px;
                swimmer.py = swim_py;
                swimmer.tile_x = swim_px / 32;
                swimmer.tile_y = swim_py / 32;
                swimmer.hp = 10u;
                swimmer.max_hp = 10u;
                snap.ants.push_back(swimmer);
            }
            const auto t0 = std::chrono::steady_clock::now();
            renderer.pin_animation_clock(static_cast<uint32_t>(1000 + f * 33));
            renderer.begin_frame();
            renderer.render_world(snap, sim.grid(), snap.ants.empty() ? -1 : static_cast<int32_t>(snap.ants[0].id), {},
                                  false, false, -1, -1, -1, 0.0f);
            hud.render(renderer, archive, snap, renderer.camera());
            if (f == kFrames - 1 && !proof_path.empty()) renderer.request_screenshot(proof_path);
            renderer.end_frame();
            frame_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        const Gpu3DWorldStats& st = renderer.gpu_world_3d()->stats();
        if (sim.grid().canyon()) {
            CHECK(st.canyon_decks == 3u);
        } else {
            CHECK(st.ant_instances > 0u);
        }
        CHECK(st.item_instances > 0u);
        if (!opt.photo_dir.empty()) CHECK(renderer.gpu_world_3d()->frame().terrain.photos != nullptr);
        CHECK(st.passes == 3u);
        CHECK(st.terrain_uploads == 1u);

        // Read back the whole canvas (output pixels): 3D world under the HUD.
        int32_t ow = 0;
        int32_t oh = 0;
        renderer.backend()->get_output_size(ow, oh);
        std::vector<uint8_t> px(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u);
        CHECK(renderer.backend()->read_pixels_rgba(nullptr, px.data(), ow * 4));
        const Gpu3DWorldPlacement& pl = renderer.gpu_world_3d()->placement();
        CHECK(pl.valid && pl.dst.w > 0 && pl.dst.h > 0);
        const size_t world_colors = distinct_colors(px, ow, pl.dst);
        CHECK(world_colors > 1500u);
        CHECK(hud.modern_3d_hud() && pl.dst.h == oh);
        const int32_t hud_y = oh - oh / 6;
        const SDL_Rect hud_rect{0, hud_y, ow, std::max(1, oh - hud_y)};
        const size_t hud_colors = hud_rect.h > 4 ? distinct_colors(px, ow, hud_rect) : 0u;
        CHECK(hud_colors > 16u);
        // Overlay projection: when centred on ants[0], the selected ant projects inside the 3D view (canvas units).
        const auto& snap = sim.get_world_state();
        if (!sim.grid().canyon() && !showcase_swimmer && !snap.ants.empty()) {
            const auto pt = renderer.gpu_world_3d()->ant_point(snap.ants[0].id, snap.ants[0].px, snap.ants[0].py);
            CHECK(pt.x > 0.0f && pt.x < 960.0f && pt.y > 0.0f && pt.y < 540.0f);
        }
        std::vector<double> sorted = frame_ms;
        std::sort(sorted.begin(), sorted.end());
        const double median = sorted[sorted.size() / 2u];
        CHECK(sorted.back() < 2000.0);
        if (!opt.dump_dir.empty()) write_png(opt.dump_dir + "/gpu3d_gameplay_live_" + driver + ".png", px, ow, oh);
        std::cout << "[test_gpu3d_gameplay] live " << gpu->driver_name() << " " << ow << "x" << oh << ": "
                  << st.ant_instances << " ants, " << st.item_instances << " items, " << world_colors
                  << " world colors, " << hud_colors << " HUD colors, render " << st.render_w << "x" << st.render_h
                  << (st.upscaled ? " (FSR 1)" : "") << ", median frame " << median << " ms"
                  << (st.glb_models ? ", GLB packs" : ", procedural meshes") << "\n";
        // Issue #443: verify 3D hardware cursor loading, hidden-cursor race recovery, and software fallback on SDL_GPU 3D.
        renderer.set_hardware_cursor_enabled(true);
        CHECK(renderer.uses_hardware_cursor_3d());
        SDL_HideCursor();
        renderer.apply_hardware_cursor_3d(CursorType::Normal);
        CHECK(SDL_CursorVisible());
        CHECK(renderer.applied_hardware_cursor_3d() == static_cast<int32_t>(CursorType::Normal));
        renderer.set_hardware_cursor_enabled(false);
        CHECK(!renderer.uses_hardware_cursor_3d());
        CHECK(renderer.applied_hardware_cursor_3d() == -1);
        const uint64_t sw_before = renderer.software_cursor_draws();
        renderer.begin_frame();
        renderer.render_software_cursor(CursorType::Normal, 480, 270, 0u);
        renderer.end_frame();
        CHECK(renderer.software_cursor_draws() == sw_before + 1u);
        renderer.set_hardware_cursor_enabled(true);
        CHECK(renderer.uses_hardware_cursor_3d());
        renderer.restore_default_cursor();
        SDL_ShowCursor();

        renderer.shutdown();
    }
    SDL_DestroyWindow(win);
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc) opt.dump_dir = argv[++i];
        else if (std::strcmp(argv[i], "--models") == 0 && i + 1 < argc) opt.models_dir = argv[++i];
        else if (std::strcmp(argv[i], "--proof") == 0 && i + 1 < argc) opt.proof_path = argv[++i];
        else if (std::strcmp(argv[i], "--proof-islands") == 0 && i + 1 < argc) opt.proof_islands = argv[++i];
        else if (std::strcmp(argv[i], "--photo-dir") == 0 && i + 1 < argc) opt.photo_dir = argv[++i];
        else if (std::strcmp(argv[i], "--proof-volcano") == 0 && i + 1 < argc) opt.proof_volcano = argv[++i];
        else if (std::strcmp(argv[i], "--proof-canyon") == 0 && i + 1 < argc) opt.proof_canyon = argv[++i];
    }
    std::cout << "=== test_gpu3d_gameplay (suite 3.61) ===\n";
    test_pure(opt);

    ants::assets::AssetArchive archive;
    CHECK(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));

    if (SDL_Init(SDL_INIT_VIDEO)) {
        SDL_GetLogOutputFunction(&g_prev_log_fn, &g_prev_log_ud);
        SDL_SetLogOutputFunction(capture_log, g_prev_log_ud);
        SDL_setenv_unsafe("ANTS_GPU_DEBUG", "1", 1);

        HeadlessResult d3d = run_headless("direct3d12", opt, archive);
        HeadlessResult vk = run_headless("vulkan", opt, archive);
        if (d3d.ran && vk.ran) {
            double diff = 0.0;
            for (size_t i = 0; i < d3d.pixels.size(); ++i) {
                diff += std::abs(static_cast<int>(d3d.pixels[i]) - static_cast<int>(vk.pixels[i]));
            }
            diff /= static_cast<double>(d3d.pixels.size());
            std::cout << "[test_gpu3d_gameplay] Direct3D 12 vs Vulkan mean difference " << diff << " / 255\n";
            CHECK(diff < 2.0);
        }
        if (!dummy_video()) {
            run_live("direct3d12", opt, archive, 960, 540, {});
            run_live("vulkan", opt, archive, 960, 540, {});
            if (!opt.proof_path.empty()) run_live("direct3d12", opt, archive, 1920, 1080, opt.proof_path);
            if (!opt.proof_islands.empty()) {
                run_live("direct3d12", opt, archive, 1920, 1080, opt.proof_islands, "ISLANDS.LVL", true);
            }
            if (!opt.proof_volcano.empty()) {
                run_live("direct3d12", opt, archive, 1920, 1080, opt.proof_volcano, "VOLCANO.LVL", false);
            }
            if (!opt.proof_canyon.empty()) {
                run_live("direct3d12", opt, archive, 1920, 1080, opt.proof_canyon, "GRANDCANYON.LVL", false);
            }
        } else {
            std::cout << "[test_gpu3d_gameplay] dummy video driver: live window checks skipped\n";
        }
        CHECK(g_gpu_log_issues == 0);
        SDL_SetLogOutputFunction(g_prev_log_fn, g_prev_log_ud);
        SDL_Quit();
    } else {
        std::cout << "[test_gpu3d_gameplay] SDL_Init failed: GPU checks skipped (" << SDL_GetError() << ")\n";
    }

    std::cout << "test_gpu3d_gameplay: " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
