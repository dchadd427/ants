// Live 3D showcase rendering companion for Renderer3D (keeps renderer_3d.cpp <= 900 lines):
//   - render_podium_stage(): real-time perspective victory/defeat diorama with physical Rayleigh/Mie sky,
//     drifting clouds, sunlit/dusk meadow stage, real .glb anthill(s) (both allied hills on team victory),
//     backyard flora props, real-time directional shadow pass, soft contact shadows, and live animated
//     celebrating squads of real .glb ants.
//   - render_ant_portraits(): live animated real .glb ant portraits composited directly inside frosted-glass
//     scorecard medallions via scoped glViewport + glScissor + depth-only clear.

#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/canvas_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace ants::app::render3d {

namespace {

constexpr uint32_t kTeamUboBinding = 1u;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

struct ShowcaseLighting {
    float key_dir[3]{-0.56f, 0.72f, 0.40f};
    float fill_dir[3]{0.68f, 0.42f, 0.60f};
    float rim_dir[3]{0.35f, 0.56f, -0.75f};
    float sky_color[3]{0.56f, 0.75f, 1.00f};
    float ground_color[3]{0.26f, 0.30f, 0.20f};
    float key_color[3]{2.95f, 2.50f, 1.90f};
    float fill_color[3]{0.52f, 0.68f, 0.94f};
    float rim_color[3]{1.05f, 0.88f, 0.58f};
    float env_key_tint[3]{1.24f, 1.06f, 0.84f};
    float env_fill_tint[3]{0.46f, 0.66f, 0.98f};
    float env_rim_tint[3]{0.96f, 0.84f, 0.64f};
    float spot_params[3]{0.86f, 1.18f, 1.25f};
    float light_mix[4]{0.92f, 0.96f, 1.08f, 0.0f};
    float rim_boost{1.05f};
    float sky_top[3]{0.28f, 0.58f, 0.94f};
    float fog_color[3]{0.92f, 0.82f, 0.68f};
};

void normalize3(float v[3]) noexcept {
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-6f) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    }
}

void cross3(const float a[3], const float b[3], float out[3]) noexcept {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

float dot3(const float a[3], const float b[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void build_showcase_light_vp(const float key_dir[3],
                             float cx, float cz,
                             float shadow_half,
                             float out_m[16]) noexcept {
    float fwd[3]{-key_dir[0], -key_dir[1], -key_dir[2]};
    normalize3(fwd);
    const float world_up[3]{0.0f, 1.0f, 0.0f};
    float right[3]{};
    cross3(fwd, world_up, right);
    normalize3(right);
    float up[3]{};
    cross3(right, fwd, up);
    normalize3(up);

    const float sh = std::max(shadow_half, 4.5f);
    const float depth_half = std::max(sh * 2.0f, 18.0f);
    const float target[3]{cx, 0.0f, cz};
    const float tx = dot3(target, right);
    const float ty = dot3(target, up);
    const float tz = dot3(target, fwd);

    out_m[0] = right[0] / sh;  out_m[1] = up[0] / sh;  out_m[2] = fwd[0] / depth_half;  out_m[3] = 0.0f;
    out_m[4] = right[1] / sh;  out_m[5] = up[1] / sh;  out_m[6] = fwd[1] / depth_half;  out_m[7] = 0.0f;
    out_m[8] = right[2] / sh;  out_m[9] = up[2] / sh;  out_m[10] = fwd[2] / depth_half; out_m[11] = 0.0f;
    out_m[12] = -tx / sh;      out_m[13] = -ty / sh;   out_m[14] = -tz / depth_half;    out_m[15] = 1.0f;
}

ShowcaseLighting make_podium_lighting(bool victory) noexcept {
    ShowcaseLighting L{};
    if (victory) {
        L.key_dir[0] = -0.52f; L.key_dir[1] = 0.68f; L.key_dir[2] = 0.52f;
        L.fill_dir[0] = 0.72f; L.fill_dir[1] = 0.40f; L.fill_dir[2] = 0.57f;
        L.rim_dir[0] = 0.25f;  L.rim_dir[1] = 0.56f; L.rim_dir[2] = -0.79f;
        L.key_color[0] = 3.05f; L.key_color[1] = 2.58f; L.key_color[2] = 1.92f;
        L.fill_color[0] = 0.56f; L.fill_color[1] = 0.74f; L.fill_color[2] = 0.98f;
        L.rim_color[0] = 1.15f; L.rim_color[1] = 0.94f; L.rim_color[2] = 0.58f;
        L.sky_color[0] = 0.58f; L.sky_color[1] = 0.76f; L.sky_color[2] = 1.02f;
        L.ground_color[0] = 0.28f; L.ground_color[1] = 0.32f; L.ground_color[2] = 0.20f;
        L.sky_top[0] = 0.26f; L.sky_top[1] = 0.56f; L.sky_top[2] = 0.94f;
        L.fog_color[0] = 0.92f; L.fog_color[1] = 0.82f; L.fog_color[2] = 0.66f;
        L.light_mix[0] = 0.94f; L.light_mix[1] = 0.96f; L.light_mix[2] = 1.08f; L.light_mix[3] = 0.0f;
        L.rim_boost = 1.08f;
    } else {
        // Dramatic twilight-amber dusk lighting for Defeat: moody cool sky bounce + warm sunset key & rim
        L.key_dir[0] = -0.74f; L.key_dir[1] = 0.42f; L.key_dir[2] = 0.52f;
        L.fill_dir[0] = 0.66f; L.fill_dir[1] = 0.54f; L.fill_dir[2] = 0.52f;
        L.rim_dir[0] = 0.40f;  L.rim_dir[1] = 0.48f; L.rim_dir[2] = -0.78f;
        L.key_color[0] = 2.25f; L.key_color[1] = 1.24f; L.key_color[2] = 0.78f;
        L.fill_color[0] = 0.42f; L.fill_color[1] = 0.56f; L.fill_color[2] = 0.94f;
        L.rim_color[0] = 1.05f; L.rim_color[1] = 0.56f; L.rim_color[2] = 0.42f;
        L.sky_color[0] = 0.28f; L.sky_color[1] = 0.36f; L.sky_color[2] = 0.62f;
        L.ground_color[0] = 0.14f; L.ground_color[1] = 0.14f; L.ground_color[2] = 0.18f;
        L.env_key_tint[0] = 1.18f; L.env_key_tint[1] = 0.72f; L.env_key_tint[2] = 0.52f;
        L.env_fill_tint[0] = 0.36f; L.env_fill_tint[1] = 0.50f; L.env_fill_tint[2] = 0.92f;
        L.env_rim_tint[0] = 0.96f; L.env_rim_tint[1] = 0.52f; L.env_rim_tint[2] = 0.42f;
        L.sky_top[0] = 0.08f; L.sky_top[1] = 0.12f; L.sky_top[2] = 0.28f;
        L.fog_color[0] = 0.48f; L.fog_color[1] = 0.30f; L.fog_color[2] = 0.28f;
        L.light_mix[0] = 0.80f; L.light_mix[1] = 0.88f; L.light_mix[2] = 0.92f; L.light_mix[3] = 0.0f;
        L.rim_boost = 1.18f;
    }
    normalize3(L.key_dir);
    normalize3(L.fill_dir);
    normalize3(L.rim_dir);
    return L;
}

ShowcaseLighting make_portrait_lighting() noexcept {
    // Crisp 3-point studio portrait lighting aimed cleanly at the front-facing (+Z) ant face & carapace
    ShowcaseLighting L{};
    L.key_dir[0] = -0.44f; L.key_dir[1] = 0.56f; L.key_dir[2] = 0.70f;
    L.fill_dir[0] = 0.70f; L.fill_dir[1] = 0.34f; L.fill_dir[2] = 0.63f;
    L.rim_dir[0] = 0.22f;  L.rim_dir[1] = 0.64f; L.rim_dir[2] = -0.74f;
    L.key_color[0] = 2.85f; L.key_color[1] = 2.62f; L.key_color[2] = 2.30f;
    L.fill_color[0] = 0.78f; L.fill_color[1] = 0.92f; L.fill_color[2] = 1.18f;
    L.rim_color[0] = 1.24f; L.rim_color[1] = 1.06f; L.rim_color[2] = 0.82f;
    L.sky_color[0] = 0.62f; L.sky_color[1] = 0.76f; L.sky_color[2] = 0.96f;
    L.ground_color[0] = 0.24f; L.ground_color[1] = 0.26f; L.ground_color[2] = 0.30f;
    L.env_key_tint[0] = 1.22f; L.env_key_tint[1] = 1.10f; L.env_key_tint[2] = 0.94f;
    L.env_fill_tint[0] = 0.56f; L.env_fill_tint[1] = 0.74f; L.env_fill_tint[2] = 1.05f;
    L.env_rim_tint[0] = 0.94f; L.env_rim_tint[1] = 0.98f; L.env_rim_tint[2] = 1.14f;
    L.spot_params[0] = 0.90f; L.spot_params[1] = 1.16f; L.spot_params[2] = 1.15f;
    L.light_mix[0] = 1.04f; L.light_mix[1] = 1.02f; L.light_mix[2] = 1.14f; L.light_mix[3] = 0.0f;
    L.rim_boost = 1.22f;
    normalize3(L.key_dir);
    normalize3(L.fill_dir);
    normalize3(L.rim_dir);
    return L;
}

void sample_model_clip(const GlModelAsset& model,
                       const char* primary_clip,
                       const char* fallback_clip,
                       float time_sec,
                       float phase_sec,
                       float& pose_row_out,
                       float& clip_max_out) noexcept {
    pose_row_out = 0.0f;
    clip_max_out = 0.0f;
    const BakedClip* clip = primary_clip != nullptr ? model.find_clip(primary_clip) : nullptr;
    if (clip == nullptr && fallback_clip != nullptr) clip = model.find_clip(fallback_clip);
    if (clip == nullptr) clip = model.find_clip("idle");
    if (clip == nullptr && !model.clips().empty()) clip = &model.clips()[0];
    if (clip == nullptr || clip->frame_count <= 1u || clip->duration <= 1e-4f) return;

    const float local_t = std::fmod(std::max(0.0f, time_sec + phase_sec), clip->duration);
    const float u = std::clamp(local_t / clip->duration, 0.0f, 1.0f);
    pose_row_out = static_cast<float>(clip->start_row) + u * static_cast<float>(clip->frame_count - 1u);
    clip_max_out = static_cast<float>(clip->start_row + clip->frame_count - 1u);
}

// Smooth, collapse-free analytical eyelid blink closure weight in [0, 1] for podium ants & portraits
// (50 ms close, 130 ms crisp full-closed hold, 60 ms reopen, plus occasional alternating double-blink beat).
float eval_showcase_blink_envelope(float u) noexcept {
    const float c = std::clamp(u, 0.0f, 1.0f);
    if (c < 0.21f) {
        const float t = c / 0.21f;
        return t * t * (3.0f - 2.0f * t);
    }
    if (c <= 0.75f) return 1.0f;
    const float t = (c - 0.75f) / 0.25f;
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

float eval_showcase_blink(float time_sec, float phase_offset, float period_sec) noexcept {
    constexpr float kBlinkWindowSec = 0.24f;
    const float period = std::max(1.0f, period_sec);
    const float shifted = std::max(0.0f, time_sec + phase_offset);
    const float cyc = std::fmod(shifted, period);
    if (cyc < kBlinkWindowSec) {
        return eval_showcase_blink_envelope(cyc / kBlinkWindowSec);
    }
    const uint32_t cyc_idx = static_cast<uint32_t>(std::floor(shifted / period));
    if ((cyc_idx & 1u) == 1u && cyc >= 0.42f && cyc < (0.42f + 0.22f)) {
        return eval_showcase_blink_envelope((cyc - 0.42f) / 0.22f);
    }
    return 0.0f;
}

void restore_gl_state_after_showcase() noexcept {
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::depth_range(0.0f, 1.0f);
    gl::disable(gl::kDepthTest);
    gl::disable(gl::kCullFace);
    gl::disable(gl::kPolygonOffsetFill);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::disable(gl::kBlend);
    gl::disable(gl::kScissorTest);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    gl::bind_vertex_array(0u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);
    gl::use_program(0u);
    gl::active_texture(gl::kTexture5); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture4); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture3); gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture2); gl::bind_texture(gl::kTexture2DArray, 0u);
    gl::active_texture(gl::kTexture1); gl::bind_texture(gl::kTexture2DArray, 0u);
    gl::active_texture(gl::kTexture0); gl::bind_texture(gl::kTexture2DArray, 0u); gl::bind_texture(gl::kTexture2D, 0u);
}

struct ShowcaseBatch {
    const GlModelAsset* asset{nullptr};
    uint32_t base_instance{0};
    uint32_t count{0};
    bool skip_shadow{false};
};

}  // namespace

void Renderer3D::render_podium_stage(const PodiumStageParams& params) {
    if (!initialized_ || params.output_w <= 0 || params.output_h <= 0 ||
        params.viewport_rect.w <= 0 || params.viewport_rect.h <= 0) {
        return;
    }

    const int32_t log_w = std::max(1, params.canvas_w);
    const int32_t log_h = std::max(1, params.canvas_h);
    const CanvasFit fit = CanvasLayout{log_w, log_h}.fit(params.output_w, params.output_h);

    const double lx0 = static_cast<double>(params.picture.x + params.viewport_rect.x);
    const double ly0 = static_cast<double>(params.picture.y + params.viewport_rect.y);
    const int32_t vp_x0 = fit.viewport.x + static_cast<int32_t>(std::floor(lx0 * fit.scale));
    const int32_t vp_y0 = fit.viewport.y + static_cast<int32_t>(std::floor(ly0 * fit.scale));
    const int32_t vp_x1 = fit.viewport.x + static_cast<int32_t>(std::floor((lx0 + static_cast<double>(params.viewport_rect.w)) * fit.scale));
    const int32_t vp_y1 = fit.viewport.y + static_cast<int32_t>(std::floor((ly0 + static_cast<double>(params.viewport_rect.h)) * fit.scale));

    const int32_t sc_x0 = std::clamp(vp_x0, fit.viewport.x, fit.viewport.right());
    const int32_t sc_y0 = std::clamp(vp_y0, fit.viewport.y, fit.viewport.bottom());
    const int32_t sc_x1 = std::clamp(vp_x1, fit.viewport.x, fit.viewport.right());
    const int32_t sc_y1 = std::clamp(vp_y1, fit.viewport.y, fit.viewport.bottom());
    const int32_t sc_w = std::max(0, sc_x1 - sc_x0);
    const int32_t sc_h = std::max(0, sc_y1 - sc_y0);
    if (sc_w <= 2 || sc_h <= 2) return;

    const int32_t gl_vp_x = vp_x0;
    const int32_t gl_vp_y = params.output_h - vp_y1;
    const int32_t gl_vp_w = std::max(1, vp_x1 - vp_x0);
    const int32_t gl_vp_h = std::max(1, vp_y1 - vp_y0);
    const float aspect = static_cast<float>(gl_vp_w) / static_cast<float>(std::max(1, gl_vp_h));

    const bool allied = (params.winner_team_b < 4u) && (params.winner_team_b != params.winner_team_a);
    const float t = params.time_sec;

    // 1. Perspective podium camera framing the FULL anthill(s) + all 6 celebrating ants cleanly in the showcase window
    FlyoverCamera3D cam{};
    cam.active = true;
    cam.fov_y_deg = allied ? 35.0f : 33.5f;
    cam.near_plane = 0.25f;
    cam.far_plane = 120.0f;

    const float cam_dist = allied ? 12.6f : 10.6f;
    const float tan_half = std::tan(cam.fov_y_deg * 0.5f * kDegToRad);
    const float half_h = cam_dist * tan_half;
    const float half_w = half_h * aspect;
    const float shift_x = -params.stage_focus_x * half_w * 0.90f;
    const float sway_x = std::sin(t * 0.34f) * (params.stats_page ? 0.14f : 0.24f);
    const float sway_y = std::cos(t * 0.25f) * 0.05f;

    cam.eye[0] = shift_x + sway_x;
    cam.eye[1] = (allied ? 3.55f : 3.15f) + sway_y;
    cam.eye[2] = cam_dist;
    cam.target[0] = shift_x * 0.96f;
    cam.target[1] = std::clamp(0.70f - params.stage_focus_y * half_h * 0.96f, -0.50f, 1.35f);
    cam.target[2] = 0.05f;

    const ShowcaseLighting lit = make_podium_lighting(params.victory);
    for (int i = 0; i < 3; ++i) {
        cam.sky_top[i] = lit.sky_top[i];
        cam.fog_color[i] = lit.fog_color[i];
    }
    const FlyoverFrame3D frame = build_flyover_frame(cam, aspect);

    // 2. Gather REAL .glb podium instances: winner anthill(s), flora props, and celebrating animated ant squad(s)
    std::vector<InstanceData3D> instances;
    std::vector<ShowcaseBatch> batches;
    instances.reserve(24u);
    batches.reserve(16u);

    auto push_single = [&](const GlModelAsset* asset, const InstanceData3D& inst, bool skip_shadow) {
        if (asset == nullptr || !asset->valid() || asset->batches().empty()) return;
        const uint32_t base = static_cast<uint32_t>(instances.size());
        instances.push_back(inst);
        batches.push_back(ShowcaseBatch{asset, base, 1u, skip_shadow});
    };

    // 2a. Celebrating real .glb ant squad(s) FIRST so contact_shadow_prog_ covers instances [0..ant_count)
    struct AntPlacement {
        ants::sim::AntType type;
        uint8_t team;
        float x;
        float z;
        float yaw_deg;
        float scale_mul;
        float phase;
        const char* victory_clip;
    };

    std::vector<AntPlacement> squad;
    if (!allied) {
        const uint8_t wt = params.winner_team_a & 3u;
        squad = {
            {ants::sim::AntType::Combat,  wt, -0.44f, 1.48f,  10.0f, 1.00f, 0.15f, "attack"},
            {ants::sim::AntType::Fire,    wt,  0.46f, 1.44f, -12.0f, 0.96f, 0.72f, "idle"},
            {ants::sim::AntType::Worker,  wt, -1.24f, 1.14f,  20.0f, 0.94f, 1.35f, "harvest"},
            {ants::sim::AntType::Thief,   wt,  1.24f, 1.14f, -20.0f, 0.94f, 2.05f, "idlelookout"},
            {ants::sim::AntType::Bomber,  wt, -1.96f, 0.56f,  28.0f, 0.92f, 2.65f, "idle"},
            {ants::sim::AntType::Swimmer, wt,  1.96f, 0.56f, -28.0f, 0.92f, 3.10f, "idle"},
        };
    } else {
        const uint8_t ta = params.winner_team_a & 3u;
        const uint8_t tb = params.winner_team_b & 3u;
        squad = {
            {ants::sim::AntType::Combat,  ta, -0.52f, 1.48f,  12.0f, 0.98f, 0.20f, "attack"},
            {ants::sim::AntType::Combat,  tb,  0.52f, 1.48f, -12.0f, 0.98f, 0.90f, "attack"},
            {ants::sim::AntType::Worker,  ta, -1.42f, 1.12f,  22.0f, 0.94f, 1.45f, "harvest"},
            {ants::sim::AntType::Thief,   tb,  1.42f, 1.12f, -22.0f, 0.94f, 2.15f, "idlelookout"},
            {ants::sim::AntType::Bomber,  ta, -2.22f, 0.58f,  30.0f, 0.92f, 2.75f, "idle"},
            {ants::sim::AntType::Fire,    tb,  2.22f, 0.58f, -30.0f, 0.92f, 3.25f, "idle"},
        };
    }

    for (const AntPlacement& ap : squad) {
        const GlModelAsset* model = units_.model(ap.type, 0u);
        if (model == nullptr) continue;
        const float sc = UnitsRenderer3D::kAntScale * UnitsRenderer3D::class_scale_mul(ap.type) * ap.scale_mul * 0.80f;
        const float y_base = -model->bbox_min()[1] * sc;
        const char* clip_name = (params.victory && !params.waiting) ? ap.victory_clip : "idle";
        float pose_row = 0.0f;
        float clip_max = 0.0f;
        sample_model_clip(*model, clip_name, "idle", t, ap.phase, pose_row, clip_max);
        const float blink_w = (model->eyelid_closed_angle() > 0.01f)
            ? eval_showcase_blink(t, ap.phase * 1.7f, 4.4f)
            : 0.0f;

        const float bob = (params.victory && !params.waiting)
            ? std::max(0.0f, std::sin(t * 3.1f + ap.phase * 2.3f)) * 0.035f
            : 0.0f;
        const float sway_yaw = std::sin(t * 1.15f + ap.phase) * 0.10f;

        InstanceData3D inst{};
        inst.x = ap.x;
        inst.y = y_base + bob;
        inst.z = ap.z;
        inst.yaw = ap.yaw_deg * kDegToRad + sway_yaw;
        inst.pose_row = pose_row;
        inst.clip_max_row = clip_max;
        inst.scale = sc;
        inst.team_id = static_cast<float>(ap.team & 3u);
        inst.allow_underwater = 0.0f;
        inst.flags = 1.0f;  // fog_exempt
        inst.phase = blink_w;  // [0..1] analytical local +X eyelid blink closure in vertex shader
        push_single(model, inst, false);
    }
    const uint32_t ant_instance_count = static_cast<uint32_t>(instances.size());

    // 2b. Winner's REAL .glb Anthill(s)
    auto add_anthill = [&](uint8_t team_id, float wx, float wz, float yaw_rad, float scale_mul, float phase) {
        float metric_scale = 4.0f;
        const GlModelAsset* hill = items_.load_anthill_asset(team_id, bundle_, tex_lib_, instance_vbo_, &metric_scale);
        if (hill == nullptr) return;
        const float sc = metric_scale * scale_mul;
        float pose_row = 0.0f;
        float clip_max = 0.0f;
        sample_model_clip(*hill, "idle", nullptr, t, phase, pose_row, clip_max);
        InstanceData3D inst{};
        inst.x = wx;
        inst.y = -hill->bbox_min()[1] * sc;
        inst.z = wz;
        inst.yaw = yaw_rad;
        inst.pose_row = pose_row;
        inst.clip_max_row = clip_max;
        inst.scale = sc;
        inst.team_id = static_cast<float>(team_id & 3u);
        inst.allow_underwater = 0.0f;
        inst.flags = 1.0f;
        inst.phase = 0.0f;
        push_single(hill, inst, false);
    };

    if (!allied) {
        add_anthill(params.winner_team_a, 0.0f, -0.88f, -0.28f, 0.88f, 0.0f);
    } else {
        add_anthill(params.winner_team_a, -1.56f, -1.04f, -0.22f, 0.78f, 0.0f);
        add_anthill(params.winner_team_b,  1.56f, -1.04f,  0.26f, 0.78f, 0.6f);
    }

    if (!instances.empty()) {
        gl::bind_buffer(gl::kArrayBuffer, instance_vbo_);
        if (instances.size() > instance_vbo_cap_) {
            instance_vbo_cap_ = std::max(instances.size(), instance_vbo_cap_ * 2u);
        }
        gl::buffer_data(gl::kArrayBuffer,
                        static_cast<gl::GLsizeiptr>(instances.size() * sizeof(InstanceData3D)),
                        instances.data(), gl::kStreamDraw);
        gl::bind_buffer(gl::kArrayBuffer, 0u);
    }

    // 3. Tight directional shadow map pass for crisp podium self-shadows
    float light_vp[16]{};
    build_showcase_light_vp(lit.key_dir, 0.0f, 0.2f, allied ? 5.8f : 5.0f, light_vp);
    bool use_shadow = false;
    if (shadow_fbo_ != 0u && shadow_tex_ != 0u && !batches.empty()) {
        gl::bind_framebuffer(gl::kFramebuffer, shadow_fbo_);
        gl::viewport(0, 0, shadow_map_size_, shadow_map_size_);
        gl::disable(gl::kScissorTest);
        gl::disable(gl::kBlend);
        gl::enable(gl::kDepthTest);
        gl::depth_mask(gl::kTrue);
        gl::depth_func(gl::kLess);
        gl::enable(gl::kPolygonOffsetFill);
        gl::polygon_offset(1.1f, 1.5f);
        gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kFalse);
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);

        shadow_prog_.use();
        shadow_prog_.set_mat4("u_lightViewProj", light_vp);
        for (const ShowcaseBatch& sb : batches) {
            if (sb.skip_shadow || sb.asset == nullptr) continue;
            const uint32_t pose_rows = sb.asset->pose_rows();
            shadow_prog_.set_int("u_poseRows", static_cast<int32_t>(pose_rows));
            if (pose_rows > 0u && sb.asset->pose_tex() != 0u) {
                gl::active_texture(gl::kTexture4);
                gl::bind_texture(gl::kTexture2D, sb.asset->pose_tex());
            }
            bind_instance_attribs(*sb.asset, sb.base_instance);
            gl::enable(gl::kCullFace);
            gl::cull_face(gl::kBack);
            for (const GlDrawBatch& b : sb.asset->batches()) {
                if (b.is_blend || b.index_count == 0u) continue;
                if (b.double_sided) gl::disable(gl::kCullFace);
                else { gl::enable(gl::kCullFace); gl::cull_face(gl::kBack); }
                gl::draw_elements_instanced(
                    gl::kTriangles,
                    static_cast<gl::GLsizei>(b.index_count),
                    gl::kUnsignedInt,
                    reinterpret_cast<const void*>(static_cast<size_t>(b.first_index) * sizeof(uint32_t)),
                    static_cast<gl::GLsizei>(sb.count));
            }
        }
        gl::disable(gl::kPolygonOffsetFill);
        gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        use_shadow = true;
        shadow_valid_ = false;
    }

    // 4. Main perspective viewport & scissor
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    gl::viewport(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h);
    gl::enable(gl::kScissorTest);
    gl::scissor(sc_x0, params.output_h - sc_y1, sc_w, sc_h);
    gl::clear_depth(1.0f);
    gl::clear(gl::kDepthBufferBit);

    // 4a. Physical Rayleigh/Mie sky + drifting clouds + distant sunlit/dusk rolling hills
    if (sky_prog_ && sky_vao_ != 0u) {
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        gl::disable(gl::kBlend);
        const float cam_fwd[3]{-frame.view_dir[0], -frame.view_dir[1], -frame.view_dir[2]};
        sky_prog_.use();
        sky_prog_.set_vec3("u_camRight", frame.cam_right);
        sky_prog_.set_vec3("u_camUp", frame.cam_up);
        sky_prog_.set_vec3("u_camFwd", cam_fwd);
        sky_prog_.set_float("u_tanHalfFov", tan_half);
        sky_prog_.set_float("u_aspect", aspect);
        sky_prog_.set_vec3("u_keyDir", lit.key_dir);
        sky_prog_.set_float("u_time", t);
        sky_prog_.set_vec3("u_skyTop", lit.sky_top);
        sky_prog_.set_vec3("u_skyHorizon", lit.fog_color);
        gl::bind_vertex_array(sky_vao_);
        gl::draw_arrays(gl::kTriangles, 0, 3);
        gl::bind_vertex_array(0u);
    }

    // 4b. Lush sunlit/dusk grassy backyard podium apron feathering smoothly into horizon
    if (apron_prog_ && sky_vao_ != 0u) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        const float fly_fog4[4]{lit.fog_color[0], lit.fog_color[1], lit.fog_color[2], 1.0f};
        const float fly_dist3[3]{8.0f, 22.0f, 4.0f};
        apron_prog_.use();
        apron_prog_.set_mat4("u_viewProj", frame.view_proj.data());
        apron_prog_.set_vec2("u_mapSize", 0.0f, 0.0f);
        apron_prog_.set_float("u_apronSpan", 16.0f);
        apron_prog_.set_float("u_time", t);
        apron_prog_.set_vec3("u_cameraPos", cam.eye);
        apron_prog_.set_vec4("u_flyoverFog", fly_fog4);
        apron_prog_.set_vec3("u_flyoverFogDist", fly_dist3);
        apron_prog_.set_vec3("u_keyDir", lit.key_dir);
        apron_prog_.set_vec3("u_fillDir", lit.fill_dir);
        apron_prog_.set_vec3("u_keyColor", lit.key_color);
        apron_prog_.set_vec3("u_fillColor", lit.fill_color);
        apron_prog_.set_vec3("u_skyColor", lit.sky_color);
        apron_prog_.set_vec4("u_lightMix", lit.light_mix);
        apron_prog_.set_vec4("u_snowParams", 0.0f, 0.0f, 0.0f, 0.0f);
        gl::bind_vertex_array(sky_vao_);
        gl::draw_arrays(gl::kTriangles, 0, 24);
        gl::bind_vertex_array(0u);
    }

    // 4c. Soft grounded contact shadow AO directly beneath each celebrating ant
    if (ant_instance_count > 0u && contact_shadow_prog_ && contact_vao_ != 0u) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        contact_shadow_prog_.use();
        contact_shadow_prog_.set_mat4("u_viewProj", frame.view_proj.data());
        contact_shadow_prog_.set_int("u_fogEnabled", 0);
        contact_shadow_prog_.set_vec2("u_mapSize", 16.0f, 16.0f);
        contact_shadow_prog_.set_float("u_contactAlpha", params.victory ? 0.36f : 0.31f);
        gl::active_texture(gl::kTexture5);
        gl::bind_texture(gl::kTexture2D, tex_lib_.fallback_white());
        gl::bind_vertex_array(contact_vao_);
        gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(ant_instance_count));
        gl::bind_vertex_array(0u);
    }

    // 4d. PBR pass for real .glb anthill(s), flora, and live animated celebrating ant squad(s)
    if (!batches.empty()) {
        const float shadow_texel = 1.0f / static_cast<float>(std::max(1, shadow_map_size_));
        const float no_fog[4]{0.0f, 0.0f, 0.0f, 0.0f};
        const float no_dist[3]{20.0f, 60.0f, 6.0f};

        auto bind_pbr = [&]() {
            pbr_prog_.use();
            pbr_prog_.set_mat4("u_viewProj", frame.view_proj.data());
            pbr_prog_.set_mat4("u_lightViewProj", light_vp);
            pbr_prog_.set_vec3("u_cameraPos", cam.eye);
            pbr_prog_.set_vec3("u_viewDir", frame.view_dir);
            pbr_prog_.set_vec3("u_keyDir", lit.key_dir);
            pbr_prog_.set_vec3("u_fillDir", lit.fill_dir);
            pbr_prog_.set_vec3("u_rimDir", lit.rim_dir);
            pbr_prog_.set_vec3("u_skyColor", lit.sky_color);
            pbr_prog_.set_vec3("u_groundColor", lit.ground_color);
            pbr_prog_.set_vec3("u_keyColor", lit.key_color);
            pbr_prog_.set_vec3("u_fillColor", lit.fill_color);
            pbr_prog_.set_vec3("u_rimColor", lit.rim_color);
            pbr_prog_.set_vec3("u_envKeyTint", lit.env_key_tint);
            pbr_prog_.set_vec3("u_envFillTint", lit.env_fill_tint);
            pbr_prog_.set_vec3("u_envRimTint", lit.env_rim_tint);
            pbr_prog_.set_vec3("u_spotParams", lit.spot_params);
            pbr_prog_.set_vec4("u_lightMix", lit.light_mix);
            pbr_prog_.set_float("u_rimBoost", lit.rim_boost);
            pbr_prog_.set_float("u_shadowTexel", shadow_texel);
            pbr_prog_.set_float("u_shadowStrength", params.victory ? 0.76f : 0.56f);
            const float showcase_res_scale = static_cast<float>(std::max(1, shadow_map_size_)) / 2048.0f;
            pbr_prog_.set_float("u_shadowSoftness", params.victory ? 1.0f : (1.0f + 1.25f * showcase_res_scale));
            pbr_prog_.set_int("u_isOrtho", 0);
            pbr_prog_.set_int("u_useShadowMap", use_shadow ? 1 : 0);
            pbr_prog_.set_int("u_quality", 2);
            pbr_prog_.set_int("u_fogEnabled", 0);
            pbr_prog_.set_vec2("u_mapSize", 64.0f, 64.0f);
            pbr_prog_.set_vec4("u_flyoverFog", no_fog);
            pbr_prog_.set_vec3("u_flyoverFogDist", no_dist);
            pbr_prog_.set_vec4("u_stormParams", 0.0f, 0.0f, 0.0f, 0.0f);
            pbr_prog_.set_vec4("u_snowParams", 0.0f, 0.0f, 0.0f, 0.0f);

            units_.team_ubo().bind_base(kTeamUboBinding);
            gl::active_texture(gl::kTexture0);
            gl::bind_texture(gl::kTexture2DArray, tex_lib_.base_array());
            gl::active_texture(gl::kTexture1);
            gl::bind_texture(gl::kTexture2DArray, tex_lib_.normal_array());
            gl::active_texture(gl::kTexture2);
            gl::bind_texture(gl::kTexture2DArray, tex_lib_.mr_array());
            gl::active_texture(gl::kTexture3);
            gl::bind_texture(gl::kTexture2D, use_shadow
                ? shadow_tex_
                : (shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white()));
            gl::active_texture(gl::kTexture5);
            gl::bind_texture(gl::kTexture2D, tex_lib_.fallback_white());
        };

        uint32_t dummy_draws = 0u;
        gl::disable(gl::kBlend);
        gl::enable(gl::kDepthTest);
        gl::depth_mask(gl::kTrue);
        gl::depth_func(gl::kLess);
        bind_pbr();
        for (const ShowcaseBatch& sb : batches) {
            draw_model_pass(*sb.asset, sb.base_instance, sb.count, false, false, t, dummy_draws);
        }

        bool any_blend = false;
        for (const ShowcaseBatch& sb : batches) {
            if (sb.asset != nullptr && sb.asset->has_blend()) { any_blend = true; break; }
        }
        if (any_blend) {
            gl::enable(gl::kBlend);
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::enable(gl::kDepthTest);
            gl::depth_mask(gl::kFalse);
            gl::depth_func(gl::kLess);
            for (const ShowcaseBatch& sb : batches) {
                if (sb.asset != nullptr && sb.asset->has_blend()) {
                    draw_model_pass(*sb.asset, sb.base_instance, sb.count, true, false, t, dummy_draws);
                }
            }
        }
    }

    restore_gl_state_after_showcase();
}

void Renderer3D::render_ant_portraits(const std::vector<AntPortraitRequest>& requests,
                                      int32_t canvas_w,
                                      int32_t canvas_h,
                                      int32_t output_w,
                                      int32_t output_h,
                                      const LayoutRect& picture) {
    if (!initialized_ || requests.empty() || output_w <= 0 || output_h <= 0) return;

    const int32_t log_w = std::max(1, canvas_w);
    const int32_t log_h = std::max(1, canvas_h);
    const CanvasFit fit = CanvasLayout{log_w, log_h}.fit(output_w, output_h);

    struct PreparedPortrait {
        const GlModelAsset* model{nullptr};
        AntPortraitRequest req{};
        int32_t vp_x{0}, vp_y{0}, vp_w{0}, vp_h{0};
        int32_t sc_x{0}, sc_y{0}, sc_w{0}, sc_h{0};
        uint32_t inst_index{0};
    };

    std::vector<InstanceData3D> instances;
    std::vector<PreparedPortrait> prepared;
    instances.reserve(requests.size());
    prepared.reserve(requests.size());

    for (const AntPortraitRequest& req : requests) {
        if (req.rect.w <= 2 || req.rect.h <= 2) continue;
        const GlModelAsset* model = units_.model(req.ant_type, 0u);
        if (model == nullptr || !model->valid()) continue;

        const double lx0 = static_cast<double>(picture.x + req.rect.x);
        const double ly0 = static_cast<double>(picture.y + req.rect.y);
        const int32_t px0 = fit.viewport.x + static_cast<int32_t>(std::floor(lx0 * fit.scale));
        const int32_t py0 = fit.viewport.y + static_cast<int32_t>(std::floor(ly0 * fit.scale));
        const int32_t px1 = fit.viewport.x + static_cast<int32_t>(std::floor((lx0 + static_cast<double>(req.rect.w)) * fit.scale));
        const int32_t py1 = fit.viewport.y + static_cast<int32_t>(std::floor((ly0 + static_cast<double>(req.rect.h)) * fit.scale));

        const int32_t sc_x0 = std::clamp(px0, fit.viewport.x, fit.viewport.right());
        const int32_t sc_y0 = std::clamp(py0, fit.viewport.y, fit.viewport.bottom());
        const int32_t sc_x1 = std::clamp(px1, fit.viewport.x, fit.viewport.right());
        const int32_t sc_y1 = std::clamp(py1, fit.viewport.y, fit.viewport.bottom());
        const int32_t sc_w = std::max(0, sc_x1 - sc_x0);
        const int32_t sc_h = std::max(0, sc_y1 - sc_y0);
        if (sc_w <= 2 || sc_h <= 2) continue;

        const char* primary = (req.ant_type == ants::sim::AntType::Thief) ? "idlelookout" : "idle";
        float pose_row = 0.0f;
        float clip_max = 0.0f;
        sample_model_clip(*model, primary, "idle", req.time_sec, req.phase_offset, pose_row, clip_max);
        const float blink_w = (model->eyelid_closed_angle() > 0.01f)
            ? eval_showcase_blink(req.time_sec, req.phase_offset * 1.9f, 4.2f)
            : 0.0f;

        const float yaw_sway = std::sin(req.time_sec * 1.35f + req.phase_offset) * 0.14f;
        InstanceData3D inst{};
        inst.x = 0.0f;
        inst.y = -model->bbox_min()[1];
        inst.z = 0.0f;
        inst.yaw = req.yaw_deg * kDegToRad + yaw_sway;
        inst.pose_row = pose_row;
        inst.clip_max_row = clip_max;
        inst.scale = 1.0f;
        inst.team_id = static_cast<float>(req.team_id & 3u);
        inst.allow_underwater = 0.0f;
        inst.flags = 1.0f;
        inst.phase = blink_w;  // [0..1] analytical local +X eyelid blink closure in vertex shader

        PreparedPortrait pp{};
        pp.model = model;
        pp.req = req;
        pp.vp_x = px0;
        pp.vp_y = output_h - py1;
        pp.vp_w = std::max(1, px1 - px0);
        pp.vp_h = std::max(1, py1 - py0);
        pp.sc_x = sc_x0;
        pp.sc_y = output_h - sc_y1;
        pp.sc_w = sc_w;
        pp.sc_h = sc_h;
        pp.inst_index = static_cast<uint32_t>(instances.size());
        instances.push_back(inst);
        prepared.push_back(pp);
    }

    if (prepared.empty()) return;

    // Single GPU upload for all live portrait instances this frame
    gl::bind_buffer(gl::kArrayBuffer, instance_vbo_);
    if (instances.size() > instance_vbo_cap_) {
        instance_vbo_cap_ = std::max(instances.size(), instance_vbo_cap_ * 2u);
    }
    gl::buffer_data(gl::kArrayBuffer,
                    static_cast<gl::GLsizeiptr>(instances.size() * sizeof(InstanceData3D)),
                    instances.data(), gl::kStreamDraw);
    gl::bind_buffer(gl::kArrayBuffer, 0u);

    const ShowcaseLighting lit = make_portrait_lighting();
    const float identity[16]{
        1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1
    };
    const float no_fog[4]{0.0f, 0.0f, 0.0f, 0.0f};
    const float no_dist[3]{20.0f, 60.0f, 6.0f};

    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    gl::enable(gl::kScissorTest);
    gl::enable(gl::kDepthTest);
    gl::depth_func(gl::kLess);

    pbr_prog_.use();
    pbr_prog_.set_mat4("u_lightViewProj", identity);
    pbr_prog_.set_vec3("u_keyDir", lit.key_dir);
    pbr_prog_.set_vec3("u_fillDir", lit.fill_dir);
    pbr_prog_.set_vec3("u_rimDir", lit.rim_dir);
    pbr_prog_.set_vec3("u_skyColor", lit.sky_color);
    pbr_prog_.set_vec3("u_groundColor", lit.ground_color);
    pbr_prog_.set_vec3("u_keyColor", lit.key_color);
    pbr_prog_.set_vec3("u_fillColor", lit.fill_color);
    pbr_prog_.set_vec3("u_rimColor", lit.rim_color);
    pbr_prog_.set_vec3("u_envKeyTint", lit.env_key_tint);
    pbr_prog_.set_vec3("u_envFillTint", lit.env_fill_tint);
    pbr_prog_.set_vec3("u_envRimTint", lit.env_rim_tint);
    pbr_prog_.set_vec3("u_spotParams", lit.spot_params);
    pbr_prog_.set_vec4("u_lightMix", lit.light_mix);
    pbr_prog_.set_float("u_rimBoost", lit.rim_boost);
    pbr_prog_.set_float("u_shadowTexel", 1.0f / static_cast<float>(std::max(1, shadow_map_size_)));
    pbr_prog_.set_float("u_shadowStrength", 0.76f);
    pbr_prog_.set_float("u_shadowSoftness", 1.0f);
    pbr_prog_.set_int("u_isOrtho", 0);
    pbr_prog_.set_int("u_useShadowMap", 0);
    pbr_prog_.set_int("u_quality", 2);
    pbr_prog_.set_int("u_fogEnabled", 0);
    pbr_prog_.set_vec2("u_mapSize", 64.0f, 64.0f);
    pbr_prog_.set_vec4("u_flyoverFog", no_fog);
    pbr_prog_.set_vec3("u_flyoverFogDist", no_dist);
    pbr_prog_.set_vec4("u_stormParams", 0.0f, 0.0f, 0.0f, 0.0f);
    pbr_prog_.set_vec4("u_snowParams", 0.0f, 0.0f, 0.0f, 0.0f);

    units_.team_ubo().bind_base(kTeamUboBinding);
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2DArray, tex_lib_.base_array());
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2DArray, tex_lib_.normal_array());
    gl::active_texture(gl::kTexture2);
    gl::bind_texture(gl::kTexture2DArray, tex_lib_.mr_array());
    gl::active_texture(gl::kTexture3);
    gl::bind_texture(gl::kTexture2D, shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white());
    gl::active_texture(gl::kTexture5);
    gl::bind_texture(gl::kTexture2D, tex_lib_.fallback_white());

    uint32_t dummy_draws = 0u;
    for (const PreparedPortrait& pp : prepared) {
        gl::viewport(pp.vp_x, pp.vp_y, pp.vp_w, pp.vp_h);
        gl::scissor(pp.sc_x, pp.sc_y, pp.sc_w, pp.sc_h);
        gl::depth_mask(gl::kTrue);
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);

        const float aspect = static_cast<float>(pp.vp_w) / static_cast<float>(std::max(1, pp.vp_h));
        const float mh = std::max(0.28f, pp.model->size()[1]);
        const float mw = std::max(0.26f, std::max(pp.model->size()[0], pp.model->size()[2]));

        FlyoverCamera3D pcam{};
        pcam.active = true;
        pcam.fov_y_deg = pp.req.head_closeup ? 25.0f : 27.5f;
        pcam.near_plane = 0.08f;
        pcam.far_plane = 24.0f;

        const float tan_h = std::tan(pcam.fov_y_deg * 0.5f * kDegToRad);
        const float fit_h = pp.req.head_closeup ? (mh * 0.66f) : (mh * 1.02f);
        const float fit_w = pp.req.head_closeup ? (mw * 0.86f) : (mw * 1.04f);
        const float dist_v = (fit_h * 0.5f) / tan_h;
        const float dist_h = (fit_w * 0.5f) / std::max(0.15f, tan_h * aspect);
        const float dist = std::max(dist_v, dist_h) + mw * 0.26f;

        const float target_y = pp.req.head_closeup ? (mh * 0.65f) : (mh * 0.50f);
        pcam.target[0] = 0.0f;
        pcam.target[1] = target_y;
        pcam.target[2] = 0.0f;
        pcam.eye[0] = 0.0f;
        pcam.eye[1] = target_y + mh * (pp.req.head_closeup ? 0.12f : 0.18f);
        pcam.eye[2] = dist;

        const FlyoverFrame3D pframe = build_flyover_frame(pcam, aspect);
        pbr_prog_.set_mat4("u_viewProj", pframe.view_proj.data());
        pbr_prog_.set_vec3("u_cameraPos", pcam.eye);
        pbr_prog_.set_vec3("u_viewDir", pframe.view_dir);

        gl::disable(gl::kBlend);
        gl::depth_mask(gl::kTrue);
        draw_model_pass(*pp.model, pp.inst_index, 1u, false, false, pp.req.time_sec, dummy_draws);

        if (pp.model->has_blend()) {
            gl::enable(gl::kBlend);
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::depth_mask(gl::kFalse);
            draw_model_pass(*pp.model, pp.inst_index, 1u, true, false, pp.req.time_sec, dummy_draws);
        }
    }

    restore_gl_state_after_showcase();
}

void Renderer3D::render_hud_lunchbox_icon(const LayoutRect& well,
                                          float time_sec,
                                          int32_t canvas_w,
                                          int32_t canvas_h,
                                          int32_t output_w,
                                          int32_t output_h,
                                          const LayoutRect& picture) {
    if (!initialized_ || well.w <= 2 || well.h <= 2 || output_w <= 0 || output_h <= 0) return;

    const GlModelAsset* model = items_.load_item_asset_by_name("lunchbox", bundle_, tex_lib_, instance_vbo_);
    if (model == nullptr || !model->valid() || model->batches().empty()) return;

    const int32_t log_w = std::max(1, canvas_w);
    const int32_t log_h = std::max(1, canvas_h);
    const CanvasFit fit = CanvasLayout{log_w, log_h}.fit(output_w, output_h);

    const double lx0 = static_cast<double>(picture.x + well.x);
    const double ly0 = static_cast<double>(picture.y + well.y);
    const int32_t px0 = fit.viewport.x + static_cast<int32_t>(std::floor(lx0 * fit.scale));
    const int32_t py0 = fit.viewport.y + static_cast<int32_t>(std::floor(ly0 * fit.scale));
    const int32_t px1 = fit.viewport.x + static_cast<int32_t>(std::floor((lx0 + static_cast<double>(well.w)) * fit.scale));
    const int32_t py1 = fit.viewport.y + static_cast<int32_t>(std::floor((ly0 + static_cast<double>(well.h)) * fit.scale));

    const int32_t sc_x0 = std::clamp(px0, fit.viewport.x, fit.viewport.right());
    const int32_t sc_y0 = std::clamp(py0, fit.viewport.y, fit.viewport.bottom());
    const int32_t sc_x1 = std::clamp(px1, fit.viewport.x, fit.viewport.right());
    const int32_t sc_y1 = std::clamp(py1, fit.viewport.y, fit.viewport.bottom());
    const int32_t sc_w = std::max(0, sc_x1 - sc_x0);
    const int32_t sc_h = std::max(0, sc_y1 - sc_y0);
    if (sc_w <= 2 || sc_h <= 2) return;

    // `lunchbox.glb` is baked at -24 deg so yaw ~= +0.06 rad shows its yellow dome lid, handle, and brass clasp at 3/4.
    const float sway = std::sin(time_sec * 1.15f) * 0.12f;
    InstanceData3D inst{};
    inst.x = 0.0f;
    inst.y = -model->bbox_min()[1];
    inst.z = 0.0f;
    inst.yaw = 0.06f + sway;
    inst.pose_row = 0.0f;
    inst.clip_max_row = 0.0f;
    inst.scale = 1.0f;
    inst.team_id = 0.0f;
    inst.allow_underwater = 0.0f;
    inst.flags = 1.0f;
    inst.phase = 0.0f;

    gl::bind_buffer(gl::kArrayBuffer, instance_vbo_);
    if (instance_vbo_cap_ < 1u) instance_vbo_cap_ = 1u;
    gl::buffer_data(gl::kArrayBuffer,
                    static_cast<gl::GLsizeiptr>(sizeof(InstanceData3D)),
                    &inst, gl::kStreamDraw);
    gl::bind_buffer(gl::kArrayBuffer, 0u);

    const ShowcaseLighting lit = make_portrait_lighting();
    const float identity[16]{
        1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1
    };
    const float no_fog[4]{0.0f, 0.0f, 0.0f, 0.0f};
    const float no_dist[3]{20.0f, 60.0f, 6.0f};

    const int32_t vp_w = std::max(1, px1 - px0);
    const int32_t vp_h = std::max(1, py1 - py0);
    const float aspect = static_cast<float>(vp_w) / static_cast<float>(vp_h);
    const float mh = std::max(0.24f, model->size()[1]);
    const float mw = std::max(0.24f, std::max(model->size()[0], model->size()[2]));

    FlyoverCamera3D cam{};
    cam.active = true;
    cam.fov_y_deg = 28.0f;
    cam.near_plane = 0.05f;
    cam.far_plane = 16.0f;
    const float tan_h = std::tan(cam.fov_y_deg * 0.5f * kDegToRad);
    const float dist_v = (mh * 1.14f * 0.5f) / tan_h;
    const float dist_h = (mw * 1.24f * 0.5f) / std::max(0.15f, tan_h * aspect);
    const float dist = std::max(dist_v, dist_h) + mw * 0.34f;
    const float target_y = mh * 0.48f;
    cam.target[0] = 0.0f;
    cam.target[1] = target_y;
    cam.target[2] = 0.0f;
    cam.eye[0] = 0.0f;
    cam.eye[1] = target_y + mh * 0.30f;
    cam.eye[2] = dist;
    const FlyoverFrame3D frame = build_flyover_frame(cam, aspect);

    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    gl::enable(gl::kScissorTest);
    gl::viewport(px0, output_h - py1, vp_w, vp_h);
    gl::scissor(sc_x0, output_h - sc_y1, sc_w, sc_h);
    gl::enable(gl::kDepthTest);
    gl::depth_func(gl::kLess);
    gl::depth_mask(gl::kTrue);
    gl::clear_depth(1.0f);
    gl::clear(gl::kDepthBufferBit);

    pbr_prog_.use();
    pbr_prog_.set_mat4("u_viewProj", frame.view_proj.data());
    pbr_prog_.set_mat4("u_lightViewProj", identity);
    pbr_prog_.set_vec3("u_cameraPos", cam.eye);
    pbr_prog_.set_vec3("u_viewDir", frame.view_dir);
    pbr_prog_.set_vec3("u_keyDir", lit.key_dir);
    pbr_prog_.set_vec3("u_fillDir", lit.fill_dir);
    pbr_prog_.set_vec3("u_rimDir", lit.rim_dir);
    pbr_prog_.set_vec3("u_skyColor", lit.sky_color);
    pbr_prog_.set_vec3("u_groundColor", lit.ground_color);
    pbr_prog_.set_vec3("u_keyColor", lit.key_color);
    pbr_prog_.set_vec3("u_fillColor", lit.fill_color);
    pbr_prog_.set_vec3("u_rimColor", lit.rim_color);
    pbr_prog_.set_vec3("u_envKeyTint", lit.env_key_tint);
    pbr_prog_.set_vec3("u_envFillTint", lit.env_fill_tint);
    pbr_prog_.set_vec3("u_envRimTint", lit.env_rim_tint);
    pbr_prog_.set_vec3("u_spotParams", lit.spot_params);
    pbr_prog_.set_vec4("u_lightMix", lit.light_mix);
    pbr_prog_.set_float("u_rimBoost", lit.rim_boost);
    pbr_prog_.set_float("u_shadowTexel", 1.0f / static_cast<float>(std::max(1, shadow_map_size_)));
    pbr_prog_.set_float("u_shadowStrength", 0.72f);
    pbr_prog_.set_float("u_shadowSoftness", 1.0f);
    pbr_prog_.set_int("u_isOrtho", 0);
    pbr_prog_.set_int("u_useShadowMap", 0);
    pbr_prog_.set_int("u_quality", 2);
    pbr_prog_.set_int("u_fogEnabled", 0);
    pbr_prog_.set_vec2("u_mapSize", 64.0f, 64.0f);
    pbr_prog_.set_vec4("u_flyoverFog", no_fog);
    pbr_prog_.set_vec3("u_flyoverFogDist", no_dist);
    pbr_prog_.set_vec4("u_stormParams", 0.0f, 0.0f, 0.0f, 0.0f);
    pbr_prog_.set_vec4("u_snowParams", 0.0f, 0.0f, 0.0f, 0.0f);

    units_.team_ubo().bind_base(kTeamUboBinding);
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2DArray, tex_lib_.base_array());
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2DArray, tex_lib_.normal_array());
    gl::active_texture(gl::kTexture2);
    gl::bind_texture(gl::kTexture2DArray, tex_lib_.mr_array());
    gl::active_texture(gl::kTexture3);
    gl::bind_texture(gl::kTexture2D, shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white());
    gl::active_texture(gl::kTexture5);
    gl::bind_texture(gl::kTexture2D, tex_lib_.fallback_white());

    uint32_t dummy_draws = 0u;
    gl::disable(gl::kBlend);
    gl::depth_mask(gl::kTrue);
    draw_model_pass(*model, 0u, 1u, false, false, time_sec, dummy_draws);
    if (model->has_blend()) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::depth_mask(gl::kFalse);
        draw_model_pass(*model, 0u, 1u, true, false, time_sec, dummy_draws);
    }

    restore_gl_state_after_showcase();
}

}  // namespace ants::app::render3d
