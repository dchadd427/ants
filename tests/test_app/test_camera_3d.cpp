// Unit & parity tests for the fixed 53-degree LoL-style oblique orthographic Camera3D & SmoothZoom.
// Verifies:
//   1. Locked 53-degree constants (sin, cos, kLift=cot(53), u_isOrtho=1, u_viewDir), projection matrix
//      M_vp (ground corners, vertical lift, water/ground/pond-bed depth ordering).
//   2. Exact Y=0 ground bijection matching ViewportCamera::world_x_at / world_y_at / screen_to_world /
//      world_to_screen bit-for-bit across all 7 aspects (4:3..32:9), all offered zooms, and map sizes
//      (20x20, 31x31, 60x60, 512x512, 1024x256), plus float32 M_vp round-trip (< 1e-3 screen px).
//   3. Camera-centered depth half-range & uniform 24-bit depth precision at (1020, 250) on 1024x256 and
//      (2040, 2040) on 2048x2048 Extended maps (zero z-fighting between water Y=+0.004 and ground Y=0).
//   4. SmoothZoom easing (~110 ms along zoom anchor, zoom::clamp_origin every frame, bit-for-bit landing
//      on zoom::zoomed(), instant mode, identical max_world_extent() fairness cap between 2D and 3D).
//   5. Byte-identical sim::Command & CursorType parity firing hundreds of random left/right clicks,
//      Shift+clicks, drag boxes, minimap clicks/drags, and zooms across TINY, TREASURE, ISLANDS,
//      small 20x20, and synthetic 512x512 Extended maps between 2D and 3D Game Camera.

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ants_app/canvas_layout.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/render3d/units_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/view_zoom.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/command.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

using namespace ants;
using namespace ants::app;
using namespace ants::app::render3d;

namespace {

int g_checks = 0;
int g_failures = 0;
const char* g_group = "";

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        if (g_failures <= 60) std::fprintf(stderr, "  FAIL [%s]: %s\n", g_group, what.c_str());
    }
}

void group(const char* name, const char* desc) {
    g_group = name;
    std::printf("[%s] %s\n", name, desc);
}

struct Rng {
    uint64_t state{0x9E3779B97F4A7C15ull};
    uint32_t next() noexcept {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 32);
    }
    int32_t range(int32_t lo, int32_t hi) noexcept {
        if (hi <= lo) return lo;
        const uint32_t span = static_cast<uint32_t>(hi - lo) + 1u;
        return lo + static_cast<int32_t>(next() % span);
    }
};

class RecordingSink final : public sim::CommandSink {
public:
    explicit RecordingSink(sim::SimulationEngine& sim) : sim_(sim) {}
    sim::CommandResult submit(const sim::Command& c) override {
        log.push_back(c);
        sim::encode(c, wire);
        return sim_.apply_command(c);
    }
    std::vector<sim::Command> log;
    std::vector<uint8_t> wire;

private:
    sim::SimulationEngine& sim_;
};

zoom::Camera clamp_cam(const zoom::Camera& c, const zoom::Fit& fit, bool centre_small) noexcept {
    zoom::Camera out = c;
    out.x = zoom::clamp_origin(zoom::snap(out.x, out.zoom), out.zoom, fit.view_w, fit.map_w, centre_small);
    out.y = zoom::clamp_origin(zoom::snap(out.y, out.zoom), out.zoom, fit.view_h, fit.map_h, centre_small);
    return out;
}

zoom::Camera zoomed_fit(const zoom::Camera& c, float to, int32_t ax, int32_t ay, const zoom::Fit& fit,
                        bool centre_small) noexcept {
    return zoom::zoomed(c, to, ax, ay, fit.view_w, fit.view_h, fit.map_w, fit.map_h, centre_small);
}

void apply_zoom_camera(ViewportCamera& vp, const zoom::Camera& zc, const LayoutRect& view) noexcept {
    vp.view_x = view.x;
    vp.view_y = view.y;
    vp.viewport_w = view.w;
    vp.viewport_h = view.h;
    vp.zoom = zc.zoom;
    vp.x = static_cast<float>(zc.x);
    vp.y = static_cast<float>(zc.y);
    vp.world_x = static_cast<int32_t>(std::floor(zc.x));
    vp.world_y = static_cast<int32_t>(std::floor(zc.y));
}

assets::LevelData make_synthetic_map(uint32_t w, uint32_t h, bool extended) {
    assets::LevelData lvl;
    lvl.version = extended ? assets::LVL_EXTENDED_VERSION : assets::LVL_EXPECTED_VERSION;
    lvl.rules = extended ? assets::LVL_RULES_LONG_ORDERS : assets::LVL_RULES_ORIGINAL;
    lvl.game_mode = assets::LVL_GAME_MODE_STANDARD;
    lvl.default_minutes = 8;
    lvl.description = extended ? "Synthetic 512x512" : "Synthetic 20x20";
    lvl.tile_type_count = 300;
    lvl.tile_dictionary.assign(300, ".");
    lvl.tile_dictionary[1] = "grass1";
    lvl.tile_dictionary[245] = "BLACKHILL";
    lvl.tile_dictionary[246] = "BLUEHILL";
    lvl.tile_dictionary[247] = "REDHILL";
    lvl.tile_dictionary[248] = "GREENHILL";
    lvl.width.val = w;
    lvl.height.val = h;
    lvl.layer1_terrain.assign(static_cast<size_t>(w) * static_cast<size_t>(h), assets::MapCell{1u, 0u, 0u});
    lvl.layer2_interactive.assign(static_cast<size_t>(w) * static_cast<size_t>(h),
                                  assets::MapCell{assets::LVL_EMPTY_TILE, 0u, 0u});
    lvl.boundary_param = 5;

    auto add_hill = [&](uint32_t bx, uint32_t by, uint16_t hill_id, uint16_t start_id, uint8_t team) {
        for (uint32_t dy = 0; dy < 4; ++dy) {
            for (uint32_t dx = 0; dx < 4; ++dx) {
                const uint32_t x = bx + dx;
                const uint32_t y = by + dy;
                auto& c2 = lvl.layer2_interactive[static_cast<size_t>(y) * w + x];
                c2.tile_index = hill_id;
                c2.flags = (dx == 1 && dy == 1) ? 1u : 0u;
                if (extended) {
                    const uint8_t lo = static_cast<uint8_t>(static_cast<int8_t>(static_cast<int32_t>(by + 1) - static_cast<int32_t>(y)));
                    const uint8_t hi = static_cast<uint8_t>(static_cast<int8_t>(static_cast<int32_t>(bx + 1) - static_cast<int32_t>(x)));
                    c2.properties = static_cast<uint16_t>(lo | (static_cast<uint16_t>(hi) << 8));
                } else {
                    c2.properties = static_cast<uint16_t>(((by + 1) & 0xFFu) | (((bx + 1) & 0xFFu) << 8));
                }
            }
        }
        lvl.anthill_spawns.push_back(
            assets::AnthillSpawn{start_id, static_cast<uint16_t>(by + 2), static_cast<uint16_t>(bx + 2), team, 0u});
    };

    add_hill(3, 3, 248u, 154u, 0u);
    add_hill(w - 8, h - 8, 247u, 155u, 1u);
    return lvl;
}

// ============================================================================
// 1. Locked 53-degree constants & oblique ortho projection matrix
// ============================================================================
void test_constants_and_matrix() {
    group("constants-and-matrix", "locked 53 deg constants, oblique vertical lift kLift, and water/ground/pond depth order");

    check(kCameraPitchDeg == 53.0f, "pitch locked to 53.0 deg");
    check(kSinTheta == 0.7986355f, "sin(53 deg) == 0.7986355f");
    check(kCosTheta == 0.6018150f, "cos(53 deg) == 0.6018150f");
    check(kLift == 0.7535541f, "kLift == cot(53 deg) == 0.7535541f");
    check(kIsOrtho == 1 && Camera3D::is_ortho() == 1, "u_isOrtho == 1");
    check(Camera3D{}.view_dir().x == 0.0f && Camera3D{}.view_dir().y == kSinTheta && Camera3D{}.view_dir().z == kCosTheta,
          "u_viewDir == {0, 0.7986355f, 0.6018150f}");
    check(std::fabs(kSinTheta * kSinTheta + kCosTheta * kCosTheta - 1.0f) < 1e-6f, "sin^2 + cos^2 == 1");
    check(std::fabs(kLift - (kCosTheta / kSinTheta)) < 1e-6f, "kLift == cos/sin");

    const LayoutRect view = ScreenLayout::with_size(960, 540).view();
    const Camera3D cam = Camera3D::from_2d(320.0, 256.0, 1.0f, view);

    // Camera center (0, 0, 0) relative -> NDC (0, 0, 0, 1)
    const Vec4f c0 = cam.project_relative(0.0f, 0.0f, 0.0f);
    check(std::fabs(c0.x) < 1e-6f && std::fabs(c0.y) < 1e-6f && std::fabs(c0.z) < 1e-6f && c0.w == 1.0f,
          "relative center maps to NDC (0, 0, 0, 1)");

    // Ground corners (-half_w, 0, -half_h) -> (-1, +1) and (+half_w, 0, +half_h) -> (+1, -1)
    const Vec4f tl = cam.project_relative(static_cast<float>(-cam.half_w_tiles), 0.0f,
                                          static_cast<float>(-cam.half_h_tiles));
    const Vec4f br = cam.project_relative(static_cast<float>(cam.half_w_tiles), 0.0f,
                                          static_cast<float>(cam.half_h_tiles));
    check(std::fabs(tl.x - (-1.0f)) < 1e-5f && std::fabs(tl.y - 1.0f) < 1e-5f, "top-left ground corner -> NDC (-1, +1)");
    check(std::fabs(br.x - 1.0f) < 1e-5f && std::fabs(br.y - (-1.0f)) < 1e-5f, "bottom-right ground corner -> NDC (+1, -1)");

    // Vertical lift: (0, +1, 0) projects to the EXACT same screen (x, y) as ground (0, 0, -kLift), with nearer depth
    const Vec4f elevated = cam.project_relative(0.0f, 1.0f, 0.0f);
    const Vec4f north_ground = cam.project_relative(0.0f, 0.0f, -kLift);
    check(std::fabs(elevated.x - north_ground.x) < 1e-6f && std::fabs(elevated.y - north_ground.y) < 1e-5f,
          "vertical height Y=+1 lifts north by exact kLift = cot(53 deg)");
    check(elevated.z < north_ground.z, "elevated point is strictly closer in depth than ground behind it");

    // Water (Y=+0.004) < Ground (Y=0.0) < Pond bed (Y=-1.35) depth ordering
    const Vec4f p_water = cam.project_relative(0.0f, 0.004f, 0.0f);
    const Vec4f p_ground = cam.project_relative(0.0f, 0.0f, 0.0f);
    const Vec4f p_bed = cam.project_relative(0.0f, -1.35f, 0.0f);
    check(p_water.z < p_ground.z && p_ground.z < p_bed.z,
          "depth ordering: water (Y=+0.004) < ground (Y=0) < pond bed (Y=-1.35)");

    // vp_world matches project_world at moderate coordinates
    const Vec4f w_rel = cam.project_world(15.25, 0.5, 11.75);
    const Vec4f w_mat = cam.project_world_matrix(15.25f, 0.5f, 11.75f);
    check(std::fabs(w_rel.x - w_mat.x) < 1e-5f && std::fabs(w_rel.y - w_mat.y) < 1e-5f &&
              std::fabs(w_rel.z - w_mat.z) < 1e-5f,
          "vp_world matches camera-relative vp_relative");
}

// ============================================================================
// 2. Exact Y = 0 ground bijection across all aspects, zooms, and map sizes
// ============================================================================
void test_zoom_tilt() {
    const LayoutRect view{7, 13, 960, 540};
    auto fit = SmoothZoom::make_fit(view, 60u, 60u);
    fit.whole_map_3d = true;
    const auto levels = SmoothZoom::offered_levels(fit, zoom::Limits::any_3d());
    check(levels.front() == 16.0f && std::abs(levels.back() - 0.2025f) < 1e-6f, "expanded 3D range");
    check(zoom::Tilt{}.at(zoom::kDefault3D).lift == kLift, "unchanged match start");
    for (int preset : {0, 1, 2}) {
        const zoom::Tilt tilt{true, preset};
        const zoom::Tilt locked{false, preset};
        float last = tilt.at(2.0f).sine;
        for (int i = 1; i <= 140; ++i) {
            const float s = tilt.at(2.0f + static_cast<float>(i) * 0.1f).sine;
            check(s <= last && last - s < 0.02f, "pitch changes continuously toward horizon");
            last = s;
        }
        check(last < tilt.at(1.0f).sine && tilt.at(1.0f).sine == tilt.at(levels.back()).sine, "overhead restored");
        check(locked.at(16.0f).lift == locked.at(0.2f).lift, "fixed pitch");
        for (const float z : {levels.back(), 1.0f, 5.5f, 16.0f}) {
            const auto cam = Camera3D::from_2d(110.25, 240.75, z, view, tilt);
            const double x = cam.center_x_tiles;
            for (const double h : {0.0, 1.9, 3.912, 5.0}) {
                const double wz = cam.center_z_tiles + h * cam.lift();
                const auto clip = cam.project_world(x, h, wz);
                check(std::abs(clip.y) < 1e-5f && std::abs(clip.z) < 1.0f, "elevated ray in depth range");
                double sx, sy, gx, gz;
                cam.world_to_screen_3d(x, h, wz, sx, sy);
                check(cam.screen_to_world_ground(sx, sy, gx, gz) && std::abs(gx - x) < 1e-6 &&
                      std::abs(gz + h * cam.lift() - wz) < 1e-6, "inverse tilted ray");
            }
        }
    }
}

void test_ground_bijection() {
    group("bijection", "exact Y=0 screen_to_world / world_to_screen bijection across 4:3..32:9, all zooms, 20x20..1024x256");

    struct MapDim {
        const char* name;
        uint32_t w;
        uint32_t h;
    };
    const MapDim maps[] = {
        {"20x20", 20u, 20u},
        {"31x31", 31u, 31u},
        {"60x60", 60u, 60u},
        {"512x512", 512u, 512u},
        {"1024x256", 1024u, 256u},
    };

    Rng rng;
    int total_samples = 0;
    int mismatch_px = 0;
    int mismatch_s2w = 0;
    int mismatch_w2s = 0;
    double max_cont_err = 0.0;
    double max_mat_err = 0.0;

    for (const AspectRow& row : kAspectTable) {
        const ScreenLayout layout = ScreenLayout::with_size(row.width, row.height);
        const LayoutRect view = layout.view();

        for (const MapDim& m : maps) {
            const zoom::Fit fit = SmoothZoom::make_fit(view, m.w, m.h, 8192);
            const std::vector<float> levels = SmoothZoom::offered_levels(fit);
            check(!levels.empty(), std::string(row.name) + " " + m.name + " has offered zoom levels");

            for (float z : levels) {
                // Test three representative origins: top-left, center, and far bottom-right corner
                const std::array<std::pair<double, double>, 3> origins = {{
                    {0.0, 0.0},
                    {static_cast<double>(m.w) * 16.0, static_cast<double>(m.h) * 16.0},
                    {static_cast<double>(m.w) * 32.0, static_cast<double>(m.h) * 32.0},
                }};
                for (const auto& orig : origins) {
                    const zoom::Camera zc = clamp_cam(zoom::Camera{orig.first, orig.second, z}, fit, true);
                    ViewportCamera vp{};
                    apply_zoom_camera(vp, zc, view);
                    const Camera3D cam3d = Camera3D::from_viewport_camera(vp);

                    // Map view rect matches exact screen clip
                    const LayoutRect mvr = cam3d.map_view_rect(m.w, m.h);
                    check(mvr.x >= view.x && mvr.y >= view.y && mvr.right() <= view.right() &&
                              mvr.bottom() <= view.bottom() && mvr.w > 0 && mvr.h > 0,
                          "map_view_rect stays inside view");

                    for (int s = 0; s < 12; ++s) {
                        const int32_t dx = (s == 0) ? 0 : (s == 1) ? view.w - 1 : rng.range(0, view.w - 1);
                        const int32_t dy = (s == 0) ? 0 : (s == 1) ? view.h - 1 : rng.range(0, view.h - 1);
                        const int32_t sx = view.x + dx;
                        const int32_t sy = view.y + dy;
                        ++total_samples;

                        if (cam3d.world_x_at(dx) != vp.world_x_at(dx) || cam3d.world_y_at(dy) != vp.world_y_at(dy)) {
                            ++mismatch_px;
                        }

                        int32_t wx2 = 0, wy2 = 0, wx3 = 0, wy3 = 0;
                        const bool ok2 = vp.screen_to_world(sx, sy, wx2, wy2);
                        const bool ok3 = cam3d.screen_to_world_px(sx, sy, wx3, wy3);
                        if (ok2 != ok3 || wx2 != wx3 || wy2 != wy3) ++mismatch_s2w;

                        int32_t sx2 = 0, sy2 = 0, sx3 = 0, sy3 = 0;
                        const bool w2 = vp.world_to_screen(wx2, wy2, sx2, sy2);
                        const bool w3 = cam3d.world_to_screen_px(wx3, wy3, sx3, sy3);
                        if (w2 != w3 || sx2 != sx3 || sy2 != sy3) ++mismatch_w2s;

                        // Continuous bijection: screen -> ground -> 3D screen
                        double wxt = 0.0, wzt = 0.0;
                        cam3d.screen_to_world_ground(static_cast<double>(sx) + 0.5, static_cast<double>(sy) + 0.5, wxt, wzt);
                        double rt_sx = 0.0, rt_sy = 0.0;
                        cam3d.world_to_screen_3d(wxt, 0.0, wzt, rt_sx, rt_sy);
                        max_cont_err = std::max(max_cont_err,
                                                std::max(std::fabs(rt_sx - (sx + 0.5)), std::fabs(rt_sy - (sy + 0.5))));

                        // Float32 M_vp projection round-trip
                        const Vec4f ndc = cam3d.project_world(wxt, 0.0, wzt);
                        double mat_sx = 0.0, mat_sy = 0.0;
                        cam3d.ndc_to_screen(ndc.x, ndc.y, mat_sx, mat_sy);
                        max_mat_err = std::max(max_mat_err,
                                               std::max(std::fabs(mat_sx - (sx + 0.5)), std::fabs(mat_sy - (sy + 0.5))));
                    }
                }
            }
        }
    }

    check(total_samples > 3000, "tested thousands of aspect/map/zoom/pixel combinations");
    check(mismatch_px == 0, "world_x_at/world_y_at bit-for-bit identical to ViewportCamera across all samples");
    check(mismatch_s2w == 0, "screen_to_world_px bit-for-bit identical to ViewportCamera across all samples");
    check(mismatch_w2s == 0, "world_to_screen_px bit-for-bit identical to ViewportCamera across all samples");
    check(max_cont_err < 1e-9, "continuous ground bijection error < 1e-9 screen px");
    check(max_mat_err < 1e-3, "float32 M_vp camera-relative round-trip error < 1e-3 screen px");
}

// ============================================================================
// 3. 24-bit depth precision at Extended map far corners (1020, 250) & (2040, 2040)
// ============================================================================
void test_depth_precision_extended() {
    group("depth-precision", "uniform camera-centered 24-bit depth precision at (1020, 250) and (2040, 2040)");

    const LayoutRect view = ScreenLayout::with_size(1920, 540).view(); // widest 32:9 stress case
    const float zooms[] = {2.0f, 1.0f, 0.5f, 0.25f};

    for (float z : zooms) {
        const Camera3D cam_origin = Camera3D::from_2d(10.0 * 32.0, 10.0 * 32.0, z, view);
        const Camera3D cam_1024 = Camera3D::from_2d(1020.0 * 32.0 - view.w / (2.0 * z),
                                                    250.0 * 32.0 - view.h / (2.0 * z), z, view);
        const Camera3D cam_2048 = Camera3D::from_2d(2040.0 * 32.0 - view.w / (2.0 * z),
                                                    2040.0 * 32.0 - view.h / (2.0 * z), z, view);

        const float expected_r = std::max(static_cast<float>(cam_1024.half_h_tiles) * kCosTheta + 16.0f, 32.0f);
        check(std::fabs(cam_1024.depth_r - expected_r) < 1e-5f,
              "depth_r == max(half_h * cos(theta) + 16, 32)");
        check(cam_1024.depth_r == cam_origin.depth_r && cam_2048.depth_r == cam_origin.depth_r,
              "depth_r invariant across map coordinates");

        auto check_corner = [&](const Camera3D& cam, double tx, double tz, const char* tag) {
            const Vec4f g = cam.project_world(tx, 0.0, tz);
            const Vec4f w = cam.project_world(tx, 0.004, tz);
            const Vec4f top_edge = cam.project_world(cam.center_x_tiles, 0.0, cam.center_z_tiles - cam.half_h_tiles);
            const Vec4f bot_edge = cam.project_world(cam.center_x_tiles, 0.0, cam.center_z_tiles + cam.half_h_tiles);
            check(top_edge.z > -0.95f && top_edge.z < 0.95f && bot_edge.z > -0.95f && bot_edge.z < 0.95f,
                  std::string(tag) + " ground plane strictly inside clip depth (-1, +1)");

            // Convert OpenGL NDC z in [-1, 1] to 24-bit depth buffer units [0, 2^24 - 1]
            const double d_g = (static_cast<double>(g.z) * 0.5 + 0.5) * 16777215.0;
            const double d_w = (static_cast<double>(w.z) * 0.5 + 0.5) * 16777215.0;
            const double sep_units = d_g - d_w;
            check(sep_units > 500.0, std::string(tag) + " water/ground separation > 500 24-bit depth units");
            return sep_units;
        };

        const double sep_orig = check_corner(cam_origin, cam_origin.center_x_tiles, cam_origin.center_z_tiles, "origin");
        const double sep_1024 = check_corner(cam_1024, 1020.0, 250.0, "(1020, 250)");
        const double sep_2048 = check_corner(cam_2048, 2040.0, 2040.0, "(2040, 2040)");
        check(std::fabs(sep_1024 - sep_orig) < 1.0 && std::fabs(sep_2048 - sep_orig) < 1.0,
              "24-bit depth precision at (1020, 250) and (2040, 2040) identical to origin");
    }
}

// ============================================================================
// 4. SmoothZoom easing, instant mode, and max_world_extent() fairness parity
// ============================================================================
void test_smooth_zoom_and_fairness() {
    group("smooth-zoom", "~110 ms easing along anchor, zoom::clamp_origin every frame, instant mode, max_world_extent parity");

    const LayoutRect view = ScreenLayout::with_size(960, 540).view();

    // 4a. Identical max_world_extent() fairness cap between 2D and 3D on Extended maps
    for (const auto& m : std::array<std::pair<uint32_t, uint32_t>, 3>{{{512u, 512u}, {1024u, 256u}, {20u, 20u}}}) {
        for (int32_t cap : {0, 4096, 8192}) {
            const zoom::Fit fit2d{view.w, view.h, static_cast<int32_t>(m.first) * 32, static_cast<int32_t>(m.second) * 32, cap};
            const zoom::Fit fit3d = SmoothZoom::make_fit(view, m.first, m.second, cap);
            check(SmoothZoom::offered_levels(fit3d) == zoom::levels(fit2d, zoom::Limits::any()),
                  "3D offered zoom levels identical to 2D under max_world_extent cap");
            // Verify zoomed-out extent never exceeds max_world_extent when cap > 0
            if (cap > 0) {
                for (float z : SmoothZoom::offered_levels(fit3d)) {
                    check(zoom::visible(view.w, z) <= cap && zoom::visible(view.h, z) <= cap,
                          "every offered zoom obeys max_world_extent fairness cap");
                }
            }
        }
    }

    // 4b. Smooth easing (~110 ms) along anchor, clamped every frame, exact landing on zoom::zoomed()
    const zoom::Fit fit = SmoothZoom::make_fit(view, 512u, 512u, 4096);
    const zoom::Camera start = clamp_cam(zoom::Camera{4200.0, 3100.0, 1.0f}, fit, true);
    const int32_t anchor_dx = 317;
    const int32_t anchor_dy = 211;
    const float target_z = 2.0f;
    const zoom::Camera expected_end = zoomed_fit(start, target_z, anchor_dx, anchor_dy, fit, true);

    SmoothZoom sz(kSmoothZoomDurationMs);
    check(!sz.instant() && sz.duration_ms() == 110.0f, "default SmoothZoom duration is 110 ms");
    zoom::Camera cur = sz.begin(start, target_z, anchor_dx, anchor_dy, fit, true);
    check(sz.active(), "SmoothZoom active after begin");
    check(cur.zoom == start.zoom, "frame 0 starts at initial zoom");

    float prev_z = cur.zoom;
    const double anchor_wx = start.x + static_cast<double>(anchor_dx) / static_cast<double>(start.zoom);
    const double anchor_wy = start.y + static_cast<double>(anchor_dy) / static_cast<double>(start.zoom);
    for (int step = 0; step < 6; ++step) {
        cur = sz.update(16.0f, fit, true);
        check(cur.zoom >= prev_z && cur.zoom <= target_z, "smooth zoom monotonically approaches target");
        prev_z = cur.zoom;
        const double cx = zoom::clamp_origin(cur.x, cur.zoom, fit.view_w, fit.map_w, true);
        const double cy = zoom::clamp_origin(cur.y, cur.zoom, fit.view_h, fit.map_h, true);
        check(cur.x == cx && cur.y == cy, "every intermediate frame clamped via zoom::clamp_origin");
        check(std::fabs((cur.x + static_cast<double>(anchor_dx) / static_cast<double>(cur.zoom)) - anchor_wx) < 1e-6 &&
                  std::fabs((cur.y + static_cast<double>(anchor_dy) / static_cast<double>(cur.zoom)) - anchor_wy) < 1e-6,
              "smooth zoom holds world point pinned under anchor");
    }
    // Finish remaining duration (> 110 ms total)
    cur = sz.update(20.0f, fit, true);
    check(!sz.active(), "SmoothZoom finishes at >= 110 ms");
    check(cur.zoom == expected_end.zoom && cur.x == expected_end.x && cur.y == expected_end.y,
          "SmoothZoom lands bit-for-bit on zoom::zoomed()");

    // 4c. Instant mode snaps immediately in 0 ms
    SmoothZoom sz_inst;
    sz_inst.set_instant(true);
    const zoom::Camera snapped = sz_inst.begin(start, target_z, anchor_dx, anchor_dy, fit, true);
    check(!sz_inst.active(), "instant mode completes immediately");
    check(snapped.zoom == expected_end.zoom && snapped.x == expected_end.x && snapped.y == expected_end.y,
          "instant mode matches zoom::zoomed() bit-for-bit");

    // 4d. Notch stepping & small 20x20 map centering
    const zoom::Fit fit_small = SmoothZoom::make_fit(view, 20u, 20u, 4096);
    const zoom::Camera small_start = clamp_cam(zoom::Camera{0.0, 0.0, 1.0f}, fit_small, true);
    const zoom::Camera notched = sz_inst.step_notch(small_start, +1, view.w / 2, view.h / 2, fit_small, true);
    const float next_z = zoom::step(small_start.zoom, +1, fit_small, zoom::Limits::any());
    const zoom::Camera exp_notched = zoomed_fit(small_start, next_z, view.w / 2, view.h / 2, fit_small, true);
    check(notched.zoom == exp_notched.zoom && notched.x == exp_notched.x && notched.y == exp_notched.y,
          "step_notch matches zoom::step + zoom::zoomed bit-for-bit on 20x20");
}

// ============================================================================
// 5. Byte-identical sim::Command & CursorType parity (2D vs 3D Game Camera)
// ============================================================================
struct ParityRig {
    sim::SimulationEngine sim;
    HUD hud;
    ViewportCamera cam;
    std::unique_ptr<RecordingSink> sink;

    bool init(const assets::LevelData& lvl, const ScreenLayout& layout, uint32_t seed) {
        sim.init(lvl, seed, 0x0Fu);
        if (sim.grid().width() == 0 || sim.grid().height() == 0) return false;
        hud.set_layout(layout);
        hud.init(0, false);
        hud.set_sim_query(&sim);
        sink = std::make_unique<RecordingSink>(sim);
        hud.set_command_sink(sink.get());
        // Spawn a handful of extra friendly & enemy ants near player 0's anthill so clicks hit real ants, food, hills & ground
        int32_t hx = 6, hy = 6;
        for (const auto& h : sim.grid().anthills()) {
            if (h.team_id == 0) {
                hx = static_cast<int32_t>(h.x);
                hy = static_cast<int32_t>(h.y);
                break;
            }
        }
        const int32_t mw = static_cast<int32_t>(sim.grid().width());
        const int32_t mh = static_cast<int32_t>(sim.grid().height());
        auto spawn_near = [&](uint8_t team, sim::AntType type, int32_t ox, int32_t oy) {
            const int32_t tx = std::clamp(hx + ox, 1, mw - 2);
            const int32_t ty = std::clamp(hy + oy, 1, mh - 2);
            const auto& cell = sim.grid().get_cell(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty));
            if (cell.is_passable()) sim.spawn_unit(team, type, sim::TileCoord{tx, ty});
        };
        spawn_near(0, sim::AntType::Worker, 3, 1);
        spawn_near(0, sim::AntType::Combat, 4, 2);
        spawn_near(0, sim::AntType::Bomber, 2, 4);
        spawn_near(0, sim::AntType::Worker, -3, 2);
        spawn_near(1, sim::AntType::Worker, 5, 3);
        spawn_near(1, sim::AntType::Combat, 6, 1);
        sim.tick();

        const LayoutRect v = layout.view();
        const zoom::Fit fit = SmoothZoom::make_fit(v, sim.grid().width(), sim.grid().height(), 8192);
        const zoom::Camera zc = clamp_cam(
            zoom::Camera{static_cast<double>(hx * 32 - v.w / 2), static_cast<double>(hy * 32 - v.h / 2), 1.0f}, fit,
            true);
        apply_zoom_camera(cam, zc, v);
        return true;
    }
};

void run_command_parity_scenario(const char* name,
                                 const assets::LevelData& lvl,
                                 const ScreenLayout& layout,
                                 uint32_t seed,
                                 int action_count) {
    ParityRig r2d;
    ParityRig r3d;
    check(r2d.init(lvl, layout, seed) && r3d.init(lvl, layout, seed),
          std::string(name) + " parity rig init");

    const LayoutRect view = layout.view();
    const LayoutRect mini = layout.minimap_for_map(static_cast<int32_t>(lvl.width), static_cast<int32_t>(lvl.height));
    const zoom::Fit fit = SmoothZoom::make_fit(view, lvl.width, lvl.height, 8192);
    const std::vector<float> offered = SmoothZoom::offered_levels(fit);
    SmoothZoom sz3d;
    sz3d.set_instant(true);

    Rng rng;
    rng.state ^= static_cast<uint64_t>(seed) * 0xBF58476D1CE4E5B9ull;

    int cursor_mismatches = 0;
    int pick_mismatches = 0;
    int sel_mismatches = 0;
    int cmd_mismatches = 0;

    // Helper: pick screen point (sx, sy) through 3D camera M_vp on Y=0, assert bit-for-bit pick parity with 2D,
    // and return the exact screen pixel reconstructed from 3D world projection.
    auto verify_3d_pick = [&](int32_t sx, int32_t sy, int32_t& out_sx3d, int32_t& out_sy3d) {
        out_sx3d = sx;
        out_sy3d = sy;
        if (!view.contains(sx, sy)) return;
        const Camera3D c3 = Camera3D::from_viewport_camera(r3d.cam);
        int32_t wx2 = 0, wy2 = 0, wx3 = 0, wy3 = 0;
        const bool ok2 = r2d.cam.screen_to_world(sx, sy, wx2, wy2);
        const bool ok3 = c3.screen_to_world_px(sx, sy, wx3, wy3);
        if (ok2 != ok3 || wx2 != wx3 || wy2 != wy3) ++pick_mismatches;

        // Also invert M_vp on Y=0 directly from NDC and round-trip back to screen pixel
        double ndc_x = 0.0, ndc_y = 0.0;
        c3.screen_to_ndc(static_cast<double>(sx) + 0.5, static_cast<double>(sy) + 0.5, ndc_x, ndc_y);
        const double rel_x = ndc_x / static_cast<double>(c3.vp_relative[0]);
        const double rel_z = ndc_y / static_cast<double>(c3.vp_relative[9]);
        double sx_f = 0.0, sy_f = 0.0;
        c3.world_to_screen_3d(c3.center_x_tiles + rel_x, 0.0, c3.center_z_tiles + rel_z, sx_f, sy_f);
        out_sx3d = static_cast<int32_t>(std::floor(sx_f));
        out_sy3d = static_cast<int32_t>(std::floor(sy_f));
        if (out_sx3d != sx || out_sy3d != sy) ++pick_mismatches;
    };

    for (int step = 0; step < action_count; ++step) {
        const uint32_t op = rng.next() % 100u;

        if (op < 12u && offered.size() > 1) {
            // Zoom change at random playfield anchor (2D uses zoom::zoomed, 3D uses SmoothZoom instant mode)
            const float target_z = offered[rng.next() % offered.size()];
            const int32_t adx = rng.range(0, view.w - 1);
            const int32_t ady = rng.range(0, view.h - 1);
            const zoom::Camera cur2{r2d.cam.x, r2d.cam.y, r2d.cam.zoom};
            const zoom::Camera cur3{r3d.cam.x, r3d.cam.y, r3d.cam.zoom};
            apply_zoom_camera(r2d.cam, zoomed_fit(cur2, target_z, adx, ady, fit, true), view);
            apply_zoom_camera(r3d.cam, sz3d.begin(cur3, target_z, adx, ady, fit, true), view);
        } else if (op < 26u) {
            // Minimap click / drag or minimap right-click order
            const int32_t mx = rng.range(mini.x + 1, mini.right() - 2);
            const int32_t my = rng.range(mini.y + 1, mini.bottom() - 2);
            const uint8_t btn = (op < 20u) ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
            r2d.hud.handle_mouse_down(mx, my, btn, r2d.sim, r2d.cam, 0);
            r3d.hud.handle_mouse_down(mx, my, btn, r3d.sim, r3d.cam, 0);
            if (btn == SDL_BUTTON_LEFT) {
                const int32_t mx2 = rng.range(mini.x + 1, mini.right() - 2);
                const int32_t my2 = rng.range(mini.y + 1, mini.bottom() - 2);
                r2d.hud.handle_mouse_motion(mx2, my2, r2d.sim, r2d.cam);
                r3d.hud.handle_mouse_motion(mx2, my2, r3d.sim, r3d.cam);
                r2d.hud.handle_mouse_up(mx2, my2, btn, r2d.sim, r2d.cam, 0);
                r3d.hud.handle_mouse_up(mx2, my2, btn, r3d.sim, r3d.cam, 0);
            } else {
                r2d.hud.handle_mouse_up(mx, my, btn, r2d.sim, r2d.cam, 0);
                r3d.hud.handle_mouse_up(mx, my, btn, r3d.sim, r3d.cam, 0);
            }
        } else if (op < 48u) {
            // Rubber-band drag box (normal or Shift+drag)
            const int32_t x0 = rng.range(view.x + 2, view.right() - 3);
            const int32_t y0 = rng.range(view.y + 2, view.bottom() - 3);
            const int32_t x1 = rng.range(view.x + 2, view.right() - 3);
            const int32_t y1 = rng.range(view.y + 2, view.bottom() - 3);
            const uint16_t mod = (op >= 40u) ? static_cast<uint16_t>(SDL_KMOD_LSHIFT) : uint16_t{0};
            int32_t x0_3 = 0, y0_3 = 0, x1_3 = 0, y1_3 = 0;
            verify_3d_pick(x0, y0, x0_3, y0_3);
            verify_3d_pick(x1, y1, x1_3, y1_3);

            r2d.hud.handle_mouse_down(x0, y0, SDL_BUTTON_LEFT, r2d.sim, r2d.cam, mod);
            r3d.hud.handle_mouse_down(x0_3, y0_3, SDL_BUTTON_LEFT, r3d.sim, r3d.cam, mod);
            r2d.hud.handle_mouse_motion(x1, y1, r2d.sim, r2d.cam);
            r3d.hud.handle_mouse_motion(x1_3, y1_3, r3d.sim, r3d.cam);
            r2d.hud.handle_mouse_up(x1, y1, SDL_BUTTON_LEFT, r2d.sim, r2d.cam, mod);
            r3d.hud.handle_mouse_up(x1_3, y1_3, SDL_BUTTON_LEFT, r3d.sim, r3d.cam, mod);
        } else {
            // Left click, Shift+left click, or Right click — half aimed directly at live visible ants, half random playfield
            int32_t sx = rng.range(view.x + 1, view.right() - 2);
            int32_t sy = rng.range(view.y + 1, view.bottom() - 2);
            const auto& ants = r2d.sim.get_world_state().ants;
            if (!ants.empty() && (op % 2u == 0u)) {
                const auto& target = ants[rng.next() % ants.size()];
                int32_t asx = 0, asy = 0;
                if (r2d.cam.world_to_screen(target.px, target.py, asx, asy) && view.contains(asx, asy)) {
                    sx = asx;
                    sy = asy;
                }
            }
            int32_t sx3 = 0, sy3 = 0;
            verify_3d_pick(sx, sy, sx3, sy3);

            const CursorType c2 = r2d.hud.evaluate_cursor(sx, sy, r2d.sim.get_world_state(), r2d.sim.grid(), r2d.cam);
            const CursorType c3 = r3d.hud.evaluate_cursor(sx3, sy3, r3d.sim.get_world_state(), r3d.sim.grid(), r3d.cam);
            if (c2 != c3) ++cursor_mismatches;

            const uint8_t btn = (op >= 76u) ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            const uint16_t mod = (btn == SDL_BUTTON_LEFT && op >= 64u) ? static_cast<uint16_t>(SDL_KMOD_LSHIFT) : uint16_t{0};
            r2d.hud.handle_mouse_down(sx, sy, btn, r2d.sim, r2d.cam, mod);
            r3d.hud.handle_mouse_down(sx3, sy3, btn, r3d.sim, r3d.cam, mod);
            r2d.hud.handle_mouse_up(sx, sy, btn, r2d.sim, r2d.cam, mod);
            r3d.hud.handle_mouse_up(sx3, sy3, btn, r3d.sim, r3d.cam, mod);
        }

        if (r2d.hud.get_selected_ant_ids() != r3d.hud.get_selected_ant_ids() ||
            r2d.hud.get_selected_base_team_id() != r3d.hud.get_selected_base_team_id()) {
            ++sel_mismatches;
        }
        if (r2d.sink->wire != r3d.sink->wire) ++cmd_mismatches;

        if ((step % 5) == 4) {
            r2d.sim.tick();
            r3d.sim.tick();
            r2d.hud.update(r2d.sim.get_world_state(), 1);
            r3d.hud.update(r3d.sim.get_world_state(), 1);
        }
    }

    check(pick_mismatches == 0, std::string(name) + ": 0 ground pick mismatches between 2D and 3D M_vp");
    check(cursor_mismatches == 0, std::string(name) + ": 0 CursorType mismatches between 2D and 3D");
    check(sel_mismatches == 0, std::string(name) + ": 0 selection mismatches between 2D and 3D");
    check(cmd_mismatches == 0, std::string(name) + ": 100% byte-identical sim::Command wire stream");
    check(!r2d.sink->log.empty(), std::string(name) + ": actually issued real sim::Commands (" +
                                      std::to_string(r2d.sink->log.size()) + ")");
    check(r2d.sim.state_hash() == r3d.sim.state_hash(), std::string(name) + ": identical simulation state_hash()");
}

void test_command_parity() {
    group("command-parity", "byte-identical sim::Command & CursorType parity across TINY, TREASURE, ISLANDS, 20x20, 512x512");

    auto load_map = [](const char* file) {
        assets::LevelData lvl;
        const bool ok = lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/" + file);
        check(ok, std::string("load ") + file);
        return lvl;
    };

    const assets::LevelData tiny = load_map("TINY.LVL");
    const assets::LevelData treasure = load_map("TREASURE.LVL");
    const assets::LevelData islands = load_map("ISLANDS.LVL");
    const assets::LevelData small20 = make_synthetic_map(20u, 20u, false);
    const assets::LevelData ext512 = make_synthetic_map(512u, 512u, true);

    run_command_parity_scenario("TINY (4:3)", tiny, ScreenLayout::classic(), 101u, 150);
    run_command_parity_scenario("TREASURE (16:9)", treasure, ScreenLayout::with_size(960, 540), 202u, 150);
    run_command_parity_scenario("ISLANDS (21:9)", islands, ScreenLayout::with_size(1260, 540), 303u, 150);
    run_command_parity_scenario("small-20x20 (16:9)", small20, ScreenLayout::with_size(960, 540), 404u, 120);
    run_command_parity_scenario("extended-512x512 (32:9)", ext512, ScreenLayout::with_size(1920, 540), 505u, 120);
}

void test_overlay_motion() {
    group("HUD", "Fractional viewport panning and 120 Hz tracking of 20 Hz ant targets");
    for (float zoom_level : {0.55f, 1.0f, 1.75f}) {
        OverlayProjection projection{{}, {27, 41, 1577, 1133}, 640.0f / 1920.0f, 480.0f / 1440.0f};
        OverlayProjection::Point previous{};
        for (int frame = 0; frame <= 32; ++frame) {
            const double offset = static_cast<double>(frame) / 32.0;
            projection.camera = Camera3D::from_2d(200.0 + offset, 220.0 + offset, zoom_level, {9, 14, 526, 378});
            const auto p = projection.project(10.0f, 0.0f, 11.0f);
            if (frame != 0) {
                check(p.x < previous.x && p.y < previous.y, "stationary hill tracks every pan sample");
                check(std::abs((previous.x - p.x) - zoom_level * 1577.0f / (526.0f * 96.0f)) < 0.0002f,
                      "constant fractional pan speed");
            }
            previous = p;
        }

        // Collection runs the real walk filter before checking GPU model availability.
        UnitsRenderer3D units;
        SceneList scene{};
        auto& ant = scene.ants.emplace_back();
        ant.id = 17u;
        ant.state = sim::UnitState::Walking;
        ant.draw_x = 320;
        ant.draw_y = 352;
        std::vector<WaterRipple> ripples;
        std::vector<InstanceData3D> boxes;
        for (int frame = 0; frame <= 18; ++frame) {
            if (frame % 6 == 1) ++ant.draw_x;
            units.collect(scene, zoom_level, 0, 30, 0, 30, static_cast<float>(frame) / 120.0f, ripples, boxes);
            const auto* a = units.overlay_anchor(ant.id);
            check(a != nullptr, "current walk anchor");
            if (!a) return;
            const auto p = projection.project(a->x, a->y, a->z);
            const auto clip = projection.camera.project_world_matrix(a->x, a->y, a->z);
            check(std::abs(p.x * 3.0f - (27.0f + (clip.x + 1.0f) * 788.5f)) < 0.0002f,
                  "same backing pixel as the mesh");
            if (frame != 0) check(p.x > previous.x && p.x - previous.x < 0.5f, "continuous between ticks");
            previous = p;
        }
        scene.ants.clear();
        units.collect(scene, zoom_level, 0, 30, 0, 30, 0.2f, ripples, boxes);
        check(!units.overlay_anchor(17u), "no stale anchor after disappearance");
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    test_overlay_motion();
    test_constants_and_matrix();
    test_zoom_tilt();
    test_ground_bijection();
    test_depth_precision_extended();
    test_smooth_zoom_and_fairness();
    test_command_parity();

    std::printf("\n=======================================================\n");
    std::printf("test_camera_3d: %d checks, %d failures\n", g_checks, g_failures);
    std::printf("=======================================================\n");
    return g_failures == 0 ? 0 : 1;
}
