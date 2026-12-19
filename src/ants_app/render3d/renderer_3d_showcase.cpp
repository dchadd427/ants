// Live 3D showcase rendering companion for Renderer3D (keeps renderer_3d.cpp <= 900 lines):
//   - render_podium_stage(): real-time low-angle perspective victory/defeat diorama with procedural
//     golden-hour/twilight cityscape skyline (start_sky_prog_), drifting clouds, sunlit/dusk meadow stage,
//     real .glb anthill(s) (both allied hills on team victory), curated depth-layered real .glb park &
//     backyard flora/rock/spoils props, real-time directional shadow pass, soft contact shadows, and live
//     animated celebrating squads of real .glb ants.
//   - render_ant_portraits(): live animated real .glb ant portraits composited directly inside frosted-glass
//     scorecard medallions via scoped glViewport + glScissor + depth-only clear.

#include "ants_app/render3d/ant_blink.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render3d/start_backdrop_mood.hpp"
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
constexpr float kTau = 2.0f * kPi;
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

void upload_showcase_instances(gl::GLuint vbo, size_t& cap,
                               const InstanceData3D* data, size_t count) noexcept {
    if (vbo == 0u || data == nullptr || count == 0u) return;
    gl::bind_buffer(gl::kArrayBuffer, vbo);
#if defined(__EMSCRIPTEN__)
    // Never shrink instance_vbo_ below cap * sizeof(InstanceData3D): render_world() relies on
    // instance_vbo_cap_ matching the GPU buffer allocation when it uses glBufferSubData on WebGL2.
    // Orphan at full capacity to avoid ANGLE stalls against prior world/showcase draws while
    // preserving the backing allocation size.
    if (count > cap) {
        cap = std::max<size_t>(std::max(count, cap * 2u), 512u);
    } else if (cap == 0u) {
        cap = 512u;
    }
    gl::buffer_data(gl::kArrayBuffer,
                    static_cast<gl::GLsizeiptr>(cap * sizeof(InstanceData3D)),
                    nullptr, gl::kDynamicDraw);
    gl::buffer_sub_data(gl::kArrayBuffer, 0,
                        static_cast<gl::GLsizeiptr>(count * sizeof(InstanceData3D)),
                        data);
#else
    if (count > cap) {
        cap = std::max(count, cap * 2u);
    }
    gl::buffer_data(gl::kArrayBuffer,
                    static_cast<gl::GLsizeiptr>(count * sizeof(InstanceData3D)),
                    data, gl::kStreamDraw);
#endif
    gl::bind_buffer(gl::kArrayBuffer, 0u);
}

float dot3(const float a[3], const float b[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void rotate_xz(const float in[3], float ca, float sa, float out[3]) noexcept {
    out[0] = in[0] * ca - in[2] * sa;
    out[1] = in[1];
    out[2] = in[0] * sa + in[2] * ca;
}

void dir_from_az_deg_and_elev(float az_deg, float sky_elev, float out[3]) noexcept {
    const float az = az_deg * kDegToRad;
    const float y = std::clamp(sky_elev, -0.5f, 0.95f);
    const float hz = std::sqrt(std::max(1.0f - y * y, 1e-5f));
    out[0] = std::cos(az) * hz;
    out[1] = y;
    out[2] = std::sin(az) * hz;
    normalize3(out);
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

StartBackdropMood make_podium_sky_mood(bool victory) noexcept {
    StartBackdropMood M{};
    if (victory) {
        // Radiant golden-hour park-overlooking-the-city vista:
        // vivid cerulean zenith, warm honey-gold horizon glow, crisp high-contrast architectural skyscrapers,
        // and sunlit park treeline. Sun sits at uAngle=0.566 (-156.2 deg, elev=0.242) cleanly in the open
        // sky gap above the anthill & between the left and right tower clusters (never bleaching the spires).
        dir_from_az_deg_and_elev(-156.2f, 0.242f, M.sun_dir);
        M.fog_color_srgb[0] = 0.73f; M.fog_color_srgb[1] = 0.75f; M.fog_color_srgb[2] = 0.66f;
        M.sky_zenith[0] = 0.032f;    M.sky_zenith[1] = 0.155f;    M.sky_zenith[2] = 0.520f;
        M.sky_mid[0] = 0.140f;       M.sky_mid[1] = 0.355f;       M.sky_mid[2] = 0.720f;
        M.horizon_cool[0] = 0.460f;  M.horizon_cool[1] = 0.560f;  M.horizon_cool[2] = 0.640f;
        M.horizon_warm[0] = 0.880f;  M.horizon_warm[1] = 0.590f;  M.horizon_warm[2] = 0.300f;
        M.sun_color[0] = 1.38f;      M.sun_color[1] = 1.02f;      M.sun_color[2] = 0.54f;
        M.cloud_lit[0] = 1.16f;      M.cloud_lit[1] = 0.98f;      M.cloud_lit[2] = 0.76f;
        M.cloud_shadow[0] = 0.19f;   M.cloud_shadow[1] = 0.27f;   M.cloud_shadow[2] = 0.48f;
        M.cloud_rim[0] = 1.44f;      M.cloud_rim[1] = 1.08f;      M.cloud_rim[2] = 0.56f;
        M.city_far_color[0] = 0.20f; M.city_far_color[1] = 0.23f; M.city_far_color[2] = 0.33f;
        M.city_near_color[0] = 0.12f; M.city_near_color[1] = 0.14f; M.city_near_color[2] = 0.22f;
        M.hill_color[0] = 0.12f;     M.hill_color[1] = 0.24f;     M.hill_color[2] = 0.12f;
        // Crisp limb-darkened golden sun, warm early-evening office glints, zero stars, controlled crisp haze
        M.atmosphere_params[0] = 0.92f;
        M.atmosphere_params[1] = 0.18f;
        M.atmosphere_params[2] = 0.00f;
        M.atmosphere_params[3] = 0.48f;
    } else {
        // Atmospheric twilight/dusk cityscape for Defeat:
        // deep twilight indigo zenith, moody amber-rose horizon glow, warmly lit twinkling skyline windows & stars.
        dir_from_az_deg_and_elev(-159.1f, 0.055f, M.sun_dir);
        M.fog_color_srgb[0] = 0.54f; M.fog_color_srgb[1] = 0.40f; M.fog_color_srgb[2] = 0.46f;
        M.sky_zenith[0] = 0.022f;    M.sky_zenith[1] = 0.024f;    M.sky_zenith[2] = 0.105f;
        M.sky_mid[0] = 0.118f;       M.sky_mid[1] = 0.068f;       M.sky_mid[2] = 0.195f;
        M.horizon_cool[0] = 0.195f;  M.horizon_cool[1] = 0.105f;  M.horizon_cool[2] = 0.210f;
        M.horizon_warm[0] = 0.760f;  M.horizon_warm[1] = 0.265f;  M.horizon_warm[2] = 0.215f;
        M.sun_color[0] = 1.08f;      M.sun_color[1] = 0.44f;      M.sun_color[2] = 0.29f;
        M.cloud_lit[0] = 0.78f;      M.cloud_lit[1] = 0.34f;      M.cloud_lit[2] = 0.33f;
        M.cloud_shadow[0] = 0.045f;  M.cloud_shadow[1] = 0.032f;  M.cloud_shadow[2] = 0.105f;
        M.cloud_rim[0] = 1.12f;      M.cloud_rim[1] = 0.49f;      M.cloud_rim[2] = 0.37f;
        M.city_far_color[0] = 0.082f; M.city_far_color[1] = 0.054f; M.city_far_color[2] = 0.120f;
        M.city_near_color[0] = 0.044f; M.city_near_color[1] = 0.034f; M.city_near_color[2] = 0.074f;
        M.hill_color[0] = 0.052f;    M.hill_color[1] = 0.054f;    M.hill_color[2] = 0.080f;
        // Sun below horizon, full warm twinkling office windows + crowns + beacons, upper-sky twilight stars
        M.atmosphere_params[0] = 0.00f;
        M.atmosphere_params[1] = 1.00f;
        M.atmosphere_params[2] = 0.95f;
        M.atmosphere_params[3] = 0.64f;
    }
    return M;
}

ShowcaseLighting make_podium_lighting(bool victory) noexcept {
    ShowcaseLighting L{};
    if (victory) {
        // Golden-hour sunlight with crisp warm rim matching the sunlit cityscape behind the celebrating ants
        L.key_dir[0] = -0.52f; L.key_dir[1] = 0.62f; L.key_dir[2] = 0.58f;
        L.fill_dir[0] = 0.72f; L.fill_dir[1] = 0.44f; L.fill_dir[2] = 0.54f;
        L.rim_dir[0] = 0.34f;  L.rim_dir[1] = 0.50f; L.rim_dir[2] = -0.80f;
        L.key_color[0] = 3.20f; L.key_color[1] = 2.60f; L.key_color[2] = 1.84f;
        L.fill_color[0] = 0.54f; L.fill_color[1] = 0.72f; L.fill_color[2] = 0.98f;
        L.rim_color[0] = 1.45f; L.rim_color[1] = 1.08f; L.rim_color[2] = 0.56f;
        L.sky_color[0] = 0.58f; L.sky_color[1] = 0.74f; L.sky_color[2] = 1.00f;
        L.ground_color[0] = 0.28f; L.ground_color[1] = 0.31f; L.ground_color[2] = 0.19f;
        L.env_key_tint[0] = 1.32f; L.env_key_tint[1] = 1.06f; L.env_key_tint[2] = 0.76f;
        L.env_fill_tint[0] = 0.48f; L.env_fill_tint[1] = 0.68f; L.env_fill_tint[2] = 1.00f;
        L.env_rim_tint[0] = 1.18f; L.env_rim_tint[1] = 0.92f; L.env_rim_tint[2] = 0.56f;
        L.sky_top[0] = 0.24f; L.sky_top[1] = 0.52f; L.sky_top[2] = 0.90f;
        L.fog_color[0] = 0.73f; L.fog_color[1] = 0.75f; L.fog_color[2] = 0.66f;
        L.light_mix[0] = 0.94f; L.light_mix[1] = 0.96f; L.light_mix[2] = 1.08f; L.light_mix[3] = 0.0f;
        L.rim_boost = 0.72f;
    } else {
        // Dramatic twilight-amber dusk lighting for Defeat: moody indigo sky bounce + warm dusk key & sunset rim
        L.key_dir[0] = -0.68f; L.key_dir[1] = 0.44f; L.key_dir[2] = 0.58f;
        L.fill_dir[0] = 0.66f; L.fill_dir[1] = 0.54f; L.fill_dir[2] = 0.52f;
        L.rim_dir[0] = 0.28f;  L.rim_dir[1] = 0.46f; L.rim_dir[2] = -0.84f;
        L.key_color[0] = 2.35f; L.key_color[1] = 1.38f; L.key_color[2] = 0.92f;
        L.fill_color[0] = 0.44f; L.fill_color[1] = 0.58f; L.fill_color[2] = 1.04f;
        L.rim_color[0] = 1.22f; L.rim_color[1] = 0.66f; L.rim_color[2] = 0.48f;
        L.sky_color[0] = 0.30f; L.sky_color[1] = 0.38f; L.sky_color[2] = 0.70f;
        L.ground_color[0] = 0.14f; L.ground_color[1] = 0.14f; L.ground_color[2] = 0.20f;
        L.env_key_tint[0] = 1.22f; L.env_key_tint[1] = 0.76f; L.env_key_tint[2] = 0.56f;
        L.env_fill_tint[0] = 0.38f; L.env_fill_tint[1] = 0.52f; L.env_fill_tint[2] = 0.98f;
        L.env_rim_tint[0] = 1.08f; L.env_rim_tint[1] = 0.58f; L.env_rim_tint[2] = 0.44f;
        L.sky_top[0] = 0.08f; L.sky_top[1] = 0.11f; L.sky_top[2] = 0.28f;
        L.fog_color[0] = 0.54f; L.fog_color[1] = 0.40f; L.fog_color[2] = 0.46f;
        L.light_mix[0] = 0.82f; L.light_mix[1] = 0.90f; L.light_mix[2] = 0.94f; L.light_mix[3] = 0.0f;
        L.rim_boost = 0.82f;
    }
    normalize3(L.key_dir);
    normalize3(L.fill_dir);
    normalize3(L.rim_dir);
    return L;
}

ShowcaseLighting make_portrait_lighting() noexcept {
    // Warm sunlight and cooler sky fill on the front-facing (+Z) ant.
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
    L.light_mix[0] = 0.91f; L.light_mix[1] = 0.76f; L.light_mix[2] = 1.02f; L.light_mix[3] = 0.0f;
    L.rim_boost = 0.64f;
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

    const bool hyper = hyperrealism_preview_ && podium_ground_prog_ && ensure_hyper_hdr_fbo(gl_vp_w, gl_vp_h);
    hyper_active_ = hyper;
    const bool allied = (params.winner_team_b < 4u) && (params.winner_team_b != params.winner_team_a);
    const float t = params.time_sec;

    // 1. Heroic low-angle perspective podium camera framing the celebrating ants, anthill(s),
    //    flanking backyard props and distant ridges.
    FlyoverCamera3D cam{};
    cam.active = true;
    cam.fov_y_deg = allied ? 39.0f : 37.5f;
    cam.near_plane = 0.25f;
    cam.far_plane = 120.0f;

    const float cam_dist = allied ? 13.3f : 11.5f;
    const float tan_half = std::tan(cam.fov_y_deg * 0.5f * kDegToRad);
    const float half_h = cam_dist * tan_half;
    const float half_w = half_h * aspect;
    const float shift_x = -params.stage_focus_x * half_w * 0.96f;
    const float sway_x = std::sin(t * 0.34f) * (params.stats_page ? 0.14f : 0.22f);
    const float sway_y = std::cos(t * 0.25f) * 0.04f;

    cam.eye[0] = shift_x + sway_x;
    cam.eye[1] = (allied ? 1.70f : 1.50f) + sway_y;
    if (hyper) cam.eye[1] += 1.10f;
    cam.eye[2] = cam_dist;
    cam.target[0] = shift_x * 0.98f;
    cam.target[1] = std::clamp(0.84f - params.stage_focus_y * half_h * 0.98f, -0.55f, 1.85f);
    cam.target[2] = 0.05f;

    const ShowcaseLighting lit = make_podium_lighting(params.victory);
    const StartBackdropMood sky_mood = make_podium_sky_mood(params.victory);
    for (int i = 0; i < 3; ++i) {
        cam.sky_top[i] = lit.sky_top[i];
        cam.fog_color[i] = sky_mood.fog_color_srgb[i];
    }
    const FlyoverFrame3D frame = build_flyover_frame(cam, aspect);

    // 2. Gather REAL .glb podium instances: celebrating ants, winner anthill(s), and curated park/backyard props
    std::vector<InstanceData3D> instances;
    std::vector<ShowcaseBatch> batches;
    instances.reserve(hyper ? 448u : 48u);
    batches.reserve(40u);

    auto push_single = [&](const GlModelAsset* asset, const InstanceData3D& inst, bool skip_shadow) {
        if (asset == nullptr || !asset->valid() || asset->batches().empty()) return;
        const uint32_t base = static_cast<uint32_t>(instances.size());
        instances.push_back(inst);
        if (!batches.empty() && batches.back().asset == asset && batches.back().skip_shadow == skip_shadow) {
            ++batches.back().count;
        } else {
            batches.push_back(ShowcaseBatch{asset, base, 1u, skip_shadow});
        }
    };

    // 2a. Celebrating real .glb ant squad(s) FIRST so contact_shadow_prog_ covers [0..grounded_shadow_count)
    struct AntPlacement {
        ants::sim::AntType type;
        uint8_t team;
        float x;
        float z;
        float yaw_deg;
        float scale_mul;
        float phase;
        float hop_freq;
        float anim_speed;
        const char* victory_clip;
        const char* victory_fallback;
    };

    const std::array<AntPlacement, 6> squad = [&]() -> std::array<AntPlacement, 6> {
        if (!allied) {
            const uint8_t wt = params.winner_team_a & 3u;
            return {{
                {ants::sim::AntType::Combat,  wt, -0.44f, 1.48f,  10.0f, 1.00f, 0.15f, 3.25f, 0.80f, "attack",      "idle"},
                {ants::sim::AntType::Fire,    wt,  0.46f, 1.44f, -12.0f, 0.96f, 0.72f, 2.95f, 0.95f, "startfire",   "attack"},
                {ants::sim::AntType::Worker,  wt, -1.24f, 1.14f,  20.0f, 0.94f, 1.35f, 3.45f, 0.76f, "harvest",     "idle"},
                {ants::sim::AntType::Thief,   wt,  1.24f, 1.14f, -20.0f, 0.94f, 2.05f, 2.75f, 1.00f, "idlelookout", "idle"},
                {ants::sim::AntType::Bomber,  wt, -1.96f, 0.56f,  28.0f, 0.92f, 2.65f, 3.10f, 0.74f, "attack",      "idle"},
                {ants::sim::AntType::Swimmer, wt,  1.96f, 0.56f, -28.0f, 0.92f, 3.10f, 2.85f, 0.76f, "harvest",     "idle"},
            }};
        }
        const uint8_t ta = params.winner_team_a & 3u;
        const uint8_t tb = params.winner_team_b & 3u;
        return {{
            {ants::sim::AntType::Combat,  ta, -0.52f, 1.48f,  12.0f, 0.98f, 0.20f, 3.30f, 0.80f, "attack",      "idle"},
            {ants::sim::AntType::Combat,  tb,  0.52f, 1.48f, -12.0f, 0.98f, 0.90f, 3.05f, 0.80f, "attack",      "idle"},
            {ants::sim::AntType::Worker,  ta, -1.42f, 1.12f,  22.0f, 0.94f, 1.45f, 3.45f, 0.76f, "harvest",     "idle"},
            {ants::sim::AntType::Thief,   tb,  1.42f, 1.12f, -22.0f, 0.94f, 2.15f, 2.75f, 1.00f, "idlelookout", "idle"},
            {ants::sim::AntType::Bomber,  ta, -2.22f, 0.58f,  30.0f, 0.92f, 2.75f, 3.15f, 0.74f, "attack",      "idle"},
            {ants::sim::AntType::Fire,    tb,  2.22f, 0.58f, -30.0f, 0.92f, 3.25f, 2.90f, 0.95f, "startfire",   "attack"},
        }};
    }();

    const bool celebrating = params.victory && !params.waiting;
    for (size_t i = 0; i < squad.size(); ++i) {
        const AntPlacement& ap = squad[i];
        const GlModelAsset* model = units_.model(ap.type, 0u);
        if (model == nullptr) continue;
        const float sc = UnitsRenderer3D::kAntScale * UnitsRenderer3D::class_scale_mul(ap.type) * ap.scale_mul * 0.80f;
        const float y_base = -model->bbox_min()[1] * sc;
        const char* clip_name = celebrating ? ap.victory_clip : "idle";
        const char* fallback_clip = celebrating ? ap.victory_fallback : "idle";
        const float clip_t = celebrating ? (t * ap.anim_speed) : (t * 0.82f);
        float pose_row = 0.0f;
        float clip_max = 0.0f;
        sample_model_clip(*model, clip_name, fallback_clip, clip_t, ap.phase, pose_row, clip_max);
        const float blink_w = model->has_eyelid_blink()
            ? ant_blink::weight(static_cast<uint32_t>(std::lround(ap.phase * 977.0f)), t)
            : 0.0f;

        float bob = 0.0f;
        if (celebrating) {
            const float hop_sin = std::max(0.0f, std::sin(t * ap.hop_freq + ap.phase * 2.15f));
            bob = std::pow(hop_sin, 1.6f) * 0.052f;
        }
        const float sway_rate = celebrating ? (1.15f + 0.11f * static_cast<float>(i)) : 0.58f;
        const float sway_amp = celebrating ? 0.13f : 0.045f;
        const float sway_yaw = std::sin(t * sway_rate + ap.phase) * sway_amp;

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

    // 2c. Hand-composed, depth-layered ring of REAL .glb backyard/park props framing the podium flanks
    //     and midground ridge (100% unobstructed foreground for all 6 ants & open skyline corridor above).
    struct DioramaProp {
        const char* item_name;
        float x;
        float z;
        float yaw_deg;
        float scale_mul;
    };

    auto add_diorama_prop = [&](const DioramaProp& dp) {
        float metric_scale = 1.0f;
        const GlModelAsset* asset = items_.load_item_asset_by_name(
            dp.item_name, bundle_, tex_lib_, instance_vbo_, &metric_scale);
        if (asset == nullptr) return;
        const float sc = metric_scale * dp.scale_mul;
        InstanceData3D inst{};
        inst.x = dp.x;
        inst.y = -asset->bbox_min()[1] * sc;
        inst.z = dp.z;
        inst.yaw = dp.yaw_deg * kDegToRad;
        inst.pose_row = 0.0f;
        inst.clip_max_row = 0.0f;
        inst.scale = sc;
        inst.team_id = static_cast<float>(params.winner_team_a & 3u);
        inst.allow_underwater = 0.0f;
        inst.flags = 1.0f;
        inst.phase = 0.0f;
        push_single(asset, inst, false);
    };

    const float flank = allied ? 1.24f : 0.0f;
    const float outer_r = allied ? 0.68f : 0.0f;

    // Grounded props (receive BOTH directional shadow-map shadows AND soft radial contact shadow AO on the grass)
    const DioramaProp shared_grounded[] = {
        // Left flank mossy rock & lush backyard foliage framing the outer left of stage_window
        {"medrock6",  -2.98f - flank,          -0.35f,  26.0f, 0.72f},
        {"clover2",   -2.62f - flank,          -2.10f,  18.0f, 0.52f},
        {"grass3",    -3.10f - flank,          -3.12f,  14.0f, 0.46f},

        // Right flank boulders, clover, grass tuft & backyard mushroom framed cleanly inside the right edge
        {"medrock2",   3.22f + outer_r * 1.05f, -0.22f, -32.0f, 0.74f},
        {"clover1",    3.12f + outer_r * 0.95f, -1.82f, -22.0f, 0.60f},
        {"grass4",     2.75f + outer_r * 0.85f, -2.78f, -18.0f, 0.44f},
        {"mush2a",     3.84f + outer_r * 0.72f, -1.06f, -24.0f, 0.25f},

        // Low midground hilltop ridge behind anthill(s) grounding the meadow into the park treeline
        // (kept low so the towering city skyline rises heroically unobstructed above!)
        {"bigrock1",  -1.88f - flank * 0.48f,   -3.28f,  12.0f, 0.52f},
        {"medrock1",   1.82f + flank * 0.45f,   -3.28f, -16.0f, 0.68f},
        {"clover3",   -0.75f - flank * 0.28f,   -3.65f,  34.0f, 0.62f},
        {"clover4",    0.96f + flank * 0.28f,   -3.52f, -28.0f, 0.62f},
        {"medrock3",   0.10f,                   -3.92f,   8.0f, 0.66f},
        {"grassmed3",  3.25f + outer_r * 0.82f, -3.72f, -12.0f, 0.29f},

        // Far-left park meadow silhouettes softly visible behind/around the translucent left standings cards
        {"bigrock4",  -5.35f - flank,           -1.55f,  22.0f, 0.74f},
        {"grass3",    -5.05f - flank,           -3.05f,  16.0f, 0.52f},
        {"clover2",   -5.85f - flank,           -0.45f, -14.0f, 0.60f},
    };
    for (const DioramaProp& dp : shared_grounded) add_diorama_prop(dp);

    if (params.victory) {
        // Spoils of victory nestled proudly beside the victorious anthill(s): picnic snacks & iconic lunchbox
        const DioramaProp victory_spoils[] = {
            {"fdpizz1",  -2.26f - flank,           -1.22f,  28.0f, 0.40f},
            {"lunchbox", -2.30f - flank * 0.88f,    0.04f,  16.0f, 1.38f},
            {"fdpretz1",  2.36f + flank * 0.97f,   -1.08f, -24.0f, 0.39f},
            {"botcap1",   2.48f + outer_r * 1.00f,  0.14f, -18.0f, 0.43f},
        };
        for (const DioramaProp& dp : victory_spoils) add_diorama_prop(dp);
    } else {
        // Quiet mossy stones flanking the hilltop under the twilight cityscape on Defeat
        const DioramaProp defeat_stones[] = {
            {"medrock4", -2.25f - flank,           -1.15f,  36.0f, 0.68f},
            {"medrock4",  2.36f + flank * 0.88f,   -1.08f, -44.0f, 0.64f},
        };
        for (const DioramaProp& dp : defeat_stones) add_diorama_prop(dp);
    }

    const uint32_t grounded_shadow_count = static_cast<uint32_t>(instances.size());

    // Delicate/flat accent props placed after grounded_shadow_count (cast real directional shadows in shadow_prog_
    // without an oversized circular contact-shadow disc)
    const DioramaProp accent_pebbles[] = {
        {"smlrock2", -2.58f - flank,           0.58f,  18.0f, 0.85f},
        {"smlrock1", -2.22f - flank,           1.32f, -24.0f, 0.82f},
        {"smlrock5",  2.78f + outer_r * 1.05f, 0.58f, -15.0f, 0.80f},
        {"smlrock4",  2.40f + outer_r * 1.00f, 1.28f,  28.0f, 0.78f},
    };
    for (const DioramaProp& dp : accent_pebbles) add_diorama_prop(dp);

    if (params.victory) {
        // Sunlit backyard wildflowers framing the far outer left/right edges (keeping central skyline wide open)
        const DioramaProp victory_blooms[] = {
            {"flower3a", -3.55f - flank,           -1.55f,  18.0f, 0.50f},
            {"flower3b",  3.92f + outer_r * 0.70f, -2.28f, -22.0f, 0.42f},
        };
        for (const DioramaProp& dp : victory_blooms) add_diorama_prop(dp);
    } else {
        // Subtle quiet fallen leaf & twig on the flanks for the reflective twilight Defeat mood
        const DioramaProp defeat_accents[] = {
            {"leaf3",  -2.12f - flank,           -0.08f,  34.0f, 0.24f},
            {"stick1",  2.45f + outer_r * 0.92f,  0.06f, -28.0f, 0.21f},
        };
        for (const DioramaProp& dp : defeat_accents) add_diorama_prop(dp);
    }

    if (hyper) {
        // Group each species into one instanced draw. Keep the nearest blades below the dancers.
        struct Scatter { const char* name; int count; float scale; };
        constexpr Scatter scatter[] = {
            {"smlrock2", 90, 0.15f}, {"smlrock4", 55, 0.11f}, {"stick1", 24, 0.10f},
            {"grass3", 112, 0.105f}, {"clover2", 48, 0.11f}
        };
        uint32_t seed = 386u;
        const auto sample = [&seed]() {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(seed >> 8u) / 16777216.0f;
        };
        for (const auto& kind : scatter) {
            for (int i = 0; i < kind.count; ++i) {
                const float z = sample() * 11.0f - 4.0f;
                const float x = (sample() - 0.5f) * 13.0f + std::min(z, 0.0f) * 0.15f
                              + shift_x * std::max(z, 0.0f) / cam_dist;
                if (std::abs(x) < 2.0f + flank && z < 1.55f && z > -2.5f) continue;
                const float size = kind.scale * (0.32f + 1.28f * sample()) * (z > 1.5f ? 0.68f : 1.0f);
                add_diorama_prop({kind.name, x, z, sample() * 360.0f, size});
            }
        }
    }

    if (!instances.empty()) {
        upload_showcase_instances(instance_vbo_, instance_vbo_cap_, instances.data(), instances.size());
    }

    // 3. Directional shadow map pass covering all 6 ants, anthill(s), and flanking/ridge diorama props
    float light_vp[16]{};
    build_showcase_light_vp(lit.key_dir, 0.0f, -0.45f, allied ? 7.8f : 6.8f, light_vp);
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
        shadow_prog_.set_int("u_weatherGear", 0);
#if defined(__EMSCRIPTEN__)
        shadow_prog_.set_int("u_prepassMode", 0);
#endif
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
#if defined(__EMSCRIPTEN__)
        shadow_dyn_valid_ = false;
#endif
    }

    // 4. Main perspective viewport & scissor
    gl::bind_framebuffer(gl::kFramebuffer, hyper ? hyper_fbo_ : 0u);
    gl::viewport(hyper ? 0 : gl_vp_x, hyper ? 0 : gl_vp_y, gl_vp_w, gl_vp_h);
    if (hyper) {
        gl::disable(gl::kScissorTest);
    } else {
        gl::enable(gl::kScissorTest);
        gl::scissor(sc_x0, params.output_h - sc_y1, sc_w, sc_h);
    }
    gl::depth_mask(gl::kTrue);
    gl::clear_depth(1.0f);
    gl::clear(gl::kDepthBufferBit);

    // 4a. Procedural golden-hour / twilight cityscape skyline + sunlit/dusk clouds + park treeline
    if (sky_vao_ != 0u && (start_sky_prog_ || sky_prog_)) {
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        gl::disable(gl::kBlend);
        const float cam_fwd[3]{-frame.view_dir[0], -frame.view_dir[1], -frame.view_dir[2]};
        if (start_sky_prog_) {
            // Azimuth-rotate ONLY the sky-dome camera basis around Y so the primary hero downtown skyline
            // cluster (uAngle = 0.558 in kStartBackdropSkyFs) rises heroically dead-center behind the anthill(s)
            // inside stage_window (and stays centered on stats_page / waiting when stage_focus_x == 0).
            constexpr float kHeroCityU = 0.558f;
            const float az_ref = std::atan2(-1.0f, params.stage_focus_x * tan_half * aspect);
            const float delta_az = kHeroCityU * kTau - az_ref;
            const float ca = std::cos(delta_az);
            const float sa = std::sin(delta_az);
            float sky_right[3]{};
            float sky_up[3]{};
            float sky_fwd[3]{};
            rotate_xz(frame.cam_right, ca, sa, sky_right);
            rotate_xz(frame.cam_up, ca, sa, sky_up);
            rotate_xz(cam_fwd, ca, sa, sky_fwd);

            start_sky_prog_.use();
            start_sky_prog_.set_int("u_hyperrealism", hyper ? 1 : 0);
            start_sky_prog_.set_vec3("u_camRight", sky_right);
            start_sky_prog_.set_vec3("u_camUp", sky_up);
            start_sky_prog_.set_vec3("u_camFwd", sky_fwd);
            start_sky_prog_.set_float("u_tanHalfFov", tan_half);
            start_sky_prog_.set_float("u_aspect", aspect);
            start_sky_prog_.set_float("u_time", t);
            start_sky_prog_.set_int("u_quality", 2);
            start_sky_prog_.set_vec3("u_skyHorizon", sky_mood.fog_color_srgb);
            start_sky_prog_.set_vec3("u_zenithColor", sky_mood.sky_zenith);
            start_sky_prog_.set_vec3("u_midSkyColor", sky_mood.sky_mid);
            start_sky_prog_.set_vec3("u_horizonCool", sky_mood.horizon_cool);
            start_sky_prog_.set_vec3("u_horizonWarm", sky_mood.horizon_warm);
            start_sky_prog_.set_vec3("u_sunDir", sky_mood.sun_dir);
            start_sky_prog_.set_vec3("u_sunColor", sky_mood.sun_color);
            start_sky_prog_.set_vec3("u_cloudLit", sky_mood.cloud_lit);
            start_sky_prog_.set_vec3("u_cloudShadow", sky_mood.cloud_shadow);
            start_sky_prog_.set_vec3("u_cloudRim", sky_mood.cloud_rim);
            start_sky_prog_.set_vec3("u_cityFarColor", sky_mood.city_far_color);
            start_sky_prog_.set_vec3("u_cityNearColor", sky_mood.city_near_color);
            start_sky_prog_.set_vec3("u_hillColor", sky_mood.hill_color);
            start_sky_prog_.set_vec4("u_atmosphere", sky_mood.atmosphere_params);
        } else {
            sky_prog_.use();
            sky_prog_.set_int("u_hyperrealism", hyper ? 1 : 0);
            sky_prog_.set_vec3("u_camRight", frame.cam_right);
            sky_prog_.set_vec3("u_camUp", frame.cam_up);
            sky_prog_.set_vec3("u_camFwd", cam_fwd);
            sky_prog_.set_float("u_tanHalfFov", tan_half);
            sky_prog_.set_float("u_aspect", aspect);
            sky_prog_.set_vec3("u_keyDir", lit.key_dir);
            sky_prog_.set_float("u_time", t);
            sky_prog_.set_vec3("u_skyTop", lit.sky_top);
            sky_prog_.set_vec3("u_skyHorizon", sky_mood.fog_color_srgb);
        }
        gl::bind_vertex_array(sky_vao_);
        gl::draw_arrays(gl::kTriangles, 0, 3);
        gl::bind_vertex_array(0u);
    }

    // 4b. Lush sunlit/dusk grassy backyard podium apron feathering seamlessly into the park treeline & cityscape mist
    if (hyper && sky_vao_ != 0u) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::enable(gl::kDepthTest);
        gl::depth_func(gl::kLess);
        gl::depth_mask(gl::kTrue);
        gl::disable(gl::kCullFace);
        bind_hyper_terrain_textures(true);
        gl::active_texture(gl::kTexture3);
        gl::bind_texture(gl::kTexture2D, use_shadow ? shadow_tex_ : shadow_fallback_tex_);
        auto& ground = podium_ground_prog_;
        ground.use();
        ground.set_mat4("u_viewProj", frame.view_proj.data());
        ground.set_mat4("u_lightVP", light_vp);
        ground.set_vec3("u_eye", cam.eye);
        ground.set_vec3("u_key", lit.key_dir);
        ground.set_vec3("u_sun", lit.key_color);
        ground.set_vec3("u_sky", lit.sky_color);
        ground.set_vec3("u_mist", sky_mood.fog_color_srgb);
        ground.set_int("u_shadow", 3);
        ground.set_int("u_garden", 7);
        ground.set_int("u_albedo", 8);
        ground.set_int("u_normal", 9);
        ground.set_int("u_rh", 10);
        ground.set_int("u_hasShadow", use_shadow ? 1 : 0);
        ground.set_int("u_hasGarden", hyper_hdri_tex_ != 0u ? 1 : 0);
        ground.set_int("u_hasPhoto", hyper_photo_albedo_ && hyper_photo_normal_ && hyper_photo_rh_ ? 1 : 0);
        ground.set_float("u_texel", 1.0f / static_cast<float>(std::max(1, shadow_map_size_)));
        gl::bind_vertex_array(sky_vao_);
        gl::draw_arrays(gl::kTriangles, 0, 192 * 96 * 6);
        gl::bind_vertex_array(0u);
    } else if (apron_prog_ && sky_vao_ != 0u) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        const float center_dist = std::sqrt(cam.eye[0] * cam.eye[0] +
                                            cam.eye[1] * cam.eye[1] +
                                            cam.eye[2] * cam.eye[2]);
        const float fly_fog4[4]{
            sky_mood.fog_color_srgb[0],
            sky_mood.fog_color_srgb[1],
            sky_mood.fog_color_srgb[2],
            1.0f
        };
        const float fly_dist3[3]{
            std::max(4.5f, center_dist - 2.2f),
            center_dist + 5.2f,
            4.0f
        };
        apron_prog_.use();
        apron_prog_.set_int("u_hyperrealism", 0);
        apron_prog_.set_int("u_volcano", 0);
        apron_prog_.set_int("u_vista", 0);
        apron_prog_.set_mat4("u_viewProj", frame.view_proj.data());
        apron_prog_.set_vec2("u_mapSize", 0.0f, 0.0f);
        apron_prog_.set_float("u_apronSpan", 18.0f);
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

    // 4c. Soft grounded contact shadow AO directly beneath each celebrating ant, anthill, and grounded prop
    if (grounded_shadow_count > 0u && contact_shadow_prog_ && contact_vao_ != 0u) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::disable(gl::kDepthTest);
        gl::depth_mask(gl::kFalse);
        gl::disable(gl::kCullFace);
        contact_shadow_prog_.use();
        contact_shadow_prog_.set_mat4("u_viewProj", frame.view_proj.data());
        contact_shadow_prog_.set_int("u_fogEnabled", 0);
        contact_shadow_prog_.set_int("u_hasSimElev", 0);  // Never sample the previous match's heightfield.
        contact_shadow_prog_.set_vec2("u_mapSize", 16.0f, 16.0f);
        contact_shadow_prog_.set_float("u_contactAlpha", params.victory ? 0.34f : 0.28f);
        gl::active_texture(gl::kTexture5);
        gl::bind_texture(gl::kTexture2D, tex_lib_.fallback_white());
        gl::bind_vertex_array(contact_vao_);
        gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(grounded_shadow_count));
        gl::bind_vertex_array(0u);
    }

    // 4d. PBR pass for real .glb anthill(s), flora, and live animated celebrating ant squad(s)
    if (!batches.empty()) {
        const float shadow_texel = 1.0f / static_cast<float>(std::max(1, shadow_map_size_));
        const float no_fog[4]{0.0f, 0.0f, 0.0f, 0.0f};
        const float no_dist[3]{20.0f, 60.0f, 6.0f};

        auto bind_pbr = [&]() {
            pbr_prog_.use();
            const bool garden = hyperrealism_preview_ && !use_glsl_es300();
            pbr_prog_.set_int("u_hyperrealism", hyper ? 1 : (garden ? 2 : 0));
            bind_hyper_pbr_extras(hyper || garden, t);
            pbr_prog_.set_int("u_glowCount", 0);
            pbr_prog_.set_float("u_waterY", kHyperWaterY);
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
            pbr_prog_.set_int("u_weatherGear", 0);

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
#if defined(__EMSCRIPTEN__)
            pbr_prog_.set_float("u_shadowDynTexel", 1.0f / static_cast<float>(kWebDynShadowMapSize));
            pbr_prog_.set_int("u_useShadowDynMap", 0);
            gl::active_texture(gl::kTexture6);
            gl::bind_texture(gl::kTexture2D, shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white());
#endif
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

    if (hyper) {
        composite_hyper_hdr(gl_vp_x, gl_vp_y, gl_vp_w, gl_vp_h, {sc_x0, params.output_h - sc_y1, sc_w, sc_h},
                            0.0f, cam.near_plane, cam.far_plane, 8.0f, frame.view_proj.data(),
                            0.0f, 0.0f, lit.key_dir, t);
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
        const float blink_w = model->has_eyelid_blink()
            ? ant_blink::weight(static_cast<uint32_t>(std::lround(req.phase_offset * 983.0f)), req.time_sec)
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
    upload_showcase_instances(instance_vbo_, instance_vbo_cap_, instances.data(), instances.size());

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
    const bool garden = hyperrealism_preview_ && !use_glsl_es300();
    pbr_prog_.set_int("u_hyperrealism", garden ? 2 : 0);
    bind_hyper_pbr_extras(garden, requests.front().time_sec);
    pbr_prog_.set_int("u_glowCount", 0);
    pbr_prog_.set_float("u_waterY", kHyperWaterY);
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
    pbr_prog_.set_int("u_weatherGear", 0);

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
#if defined(__EMSCRIPTEN__)
    pbr_prog_.set_float("u_shadowDynTexel", 1.0f / static_cast<float>(kWebDynShadowMapSize));
    pbr_prog_.set_int("u_useShadowDynMap", 0);
    gl::active_texture(gl::kTexture6);
    gl::bind_texture(gl::kTexture2D, shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white());
#endif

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

void Renderer3D::render_hud_item_icon(const char* item_name,
                                      float base_yaw,
                                      float eye_pitch_rad,
                                      float dist_mul,
                                      const LayoutRect& well,
                                      float time_sec,
                                      int32_t canvas_w,
                                      int32_t canvas_h,
                                      int32_t output_w,
                                      int32_t output_h,
                                      const LayoutRect& picture) {
    if (!initialized_ || item_name == nullptr || well.w <= 2 || well.h <= 2 || output_w <= 0 || output_h <= 0) return;

    const GlModelAsset* model = items_.load_item_asset_by_name(item_name, bundle_, tex_lib_, instance_vbo_);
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

    const float sway = std::sin(time_sec * 1.15f) * 0.12f;
    InstanceData3D inst{};
    inst.x = 0.0f;
    inst.y = -model->bbox_min()[1];
    inst.z = 0.0f;
    inst.yaw = base_yaw + sway;
    inst.pose_row = 0.0f;
    inst.clip_max_row = 0.0f;
    inst.scale = 1.0f;
    inst.team_id = 0.0f;
    inst.allow_underwater = 0.0f;
    inst.flags = 1.0f;
    inst.phase = 0.0f;

    upload_showcase_instances(instance_vbo_, instance_vbo_cap_, &inst, 1u);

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
    const float radius = (std::max(dist_v, dist_h) + mw * 0.34f) * dist_mul;
    const float target_y = mh * 0.46f;
    cam.target[0] = 0.0f;
    cam.target[1] = target_y;
    cam.target[2] = 0.0f;
    cam.eye[0] = 0.0f;
    cam.eye[1] = target_y + radius * std::sin(eye_pitch_rad);
    cam.eye[2] = radius * std::cos(eye_pitch_rad);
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
    pbr_prog_.set_int("u_hyperrealism", 0);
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
    pbr_prog_.set_int("u_weatherGear", 0);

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
#if defined(__EMSCRIPTEN__)
    pbr_prog_.set_float("u_shadowDynTexel", 1.0f / static_cast<float>(kWebDynShadowMapSize));
    pbr_prog_.set_int("u_useShadowDynMap", 0);
    gl::active_texture(gl::kTexture6);
    gl::bind_texture(gl::kTexture2D, shadow_fallback_tex_ != 0u ? shadow_fallback_tex_ : tex_lib_.fallback_white());
#endif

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

void Renderer3D::render_hud_lunchbox_icon(const LayoutRect& well,
                                          float time_sec,
                                          int32_t canvas_w,
                                          int32_t canvas_h,
                                          int32_t output_w,
                                          int32_t output_h,
                                          const LayoutRect& picture) {
    render_hud_item_icon("lunchbox", 0.06f, 0.14f, 1.00f, well, time_sec, canvas_w, canvas_h, output_w, output_h, picture);
}

void Renderer3D::render_hud_powerup_icon(const LayoutRect& well,
                                         uint8_t powerup_type,
                                         float time_sec,
                                         int32_t canvas_w,
                                         int32_t canvas_h,
                                         int32_t output_w,
                                         int32_t output_h,
                                         const LayoutRect& picture) {
    // 1=Bomber, 2=Fire, 3=Thief, 4=Combat, 5=Swimmer
    const char* name = nullptr;
    float base_yaw = 0.14f;
    float pitch_rad = 0.56f;
    float dist_mul = 0.86f;
    switch (powerup_type) {
        case 1u: name = "pu_bomb";  base_yaw = 0.08f;  pitch_rad = 0.52f; dist_mul = 0.88f; break;
        case 2u: name = "pu_mason"; base_yaw = -0.10f; pitch_rad = 0.64f; dist_mul = 0.80f; break;
        case 3u: name = "pu_thief"; base_yaw = 0.06f;  pitch_rad = 0.56f; dist_mul = 0.84f; break;
        case 4u: name = "pu_comb";  base_yaw = 0.00f;  pitch_rad = 1.06f; dist_mul = 0.80f; break;
        case 5u: name = "pu_swim";  base_yaw = -0.06f; pitch_rad = 0.56f; dist_mul = 0.86f; break;
        default: return;
    }
    render_hud_item_icon(name, base_yaw, pitch_rad, dist_mul, well, time_sec, canvas_w, canvas_h, output_w, output_h, picture);
}

bool Renderer3D::ensure_scene_fbo(int32_t width, int32_t height) {
    if (width <= 0 || height <= 0 || !gl::loaded()) return false;
    if (scene_fbo_ != 0u && scene_color_tex_ != 0u && scene_depth_rbo_ != 0u &&
        scene_fbo_w_ == width && scene_fbo_h_ == height) {
        return true;
    }
    if (scene_fbo_failed_ && failed_scene_fbo_w_ == width && failed_scene_fbo_h_ == height) {
        return false;
    }

    destroy_scene_fbo();
    const gl::GLsizei w = static_cast<gl::GLsizei>(width);
    const gl::GLsizei h = static_cast<gl::GLsizei>(height);

    gl::gen_textures(1, &scene_color_tex_);
    gl::gen_renderbuffers(1, &scene_depth_rbo_);
    gl::gen_framebuffers(1, &scene_fbo_);
    if (scene_color_tex_ == 0u || scene_depth_rbo_ == 0u || scene_fbo_ == 0u) {
        destroy_scene_fbo();
        scene_fbo_failed_ = true;
        failed_scene_fbo_w_ = width;
        failed_scene_fbo_h_ = height;
        return false;
    }

    gl::bind_texture(gl::kTexture2D, scene_color_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), w, h, 0,
                     gl::kRgba, gl::kUnsignedByte, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_renderbuffer(gl::kRenderbuffer, scene_depth_rbo_);
    gl::renderbuffer_storage(gl::kRenderbuffer, gl::kDepthComponent24, w, h);
    gl::bind_renderbuffer(gl::kRenderbuffer, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, scene_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, scene_color_tex_, 0);
    gl::framebuffer_renderbuffer(gl::kFramebuffer, gl::kDepthAttachment, gl::kRenderbuffer, scene_depth_rbo_);
    const gl::GLenum color_buf = gl::kColorAttachment0;
    gl::draw_buffers(1, &color_buf);
    gl::read_buffer(gl::kColorAttachment0);
    const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);

    if (status != gl::kFramebufferComplete) {
        destroy_scene_fbo();
        scene_fbo_failed_ = true;
        failed_scene_fbo_w_ = width;
        failed_scene_fbo_h_ = height;
        return false;
    }

    scene_fbo_w_ = width;
    scene_fbo_h_ = height;
    scene_fbo_failed_ = false;
    failed_scene_fbo_w_ = 0;
    failed_scene_fbo_h_ = 0;
    return true;
}

void Renderer3D::destroy_scene_fbo() noexcept {
#if defined(__EMSCRIPTEN__)
    destroy_scene_fxaa_fbo();
#endif
    if (gl::loaded()) {
        if (scene_fbo_ != 0u) gl::delete_framebuffers(1, &scene_fbo_);
        if (scene_color_tex_ != 0u) gl::delete_textures(1, &scene_color_tex_);
        if (scene_depth_rbo_ != 0u) gl::delete_renderbuffers(1, &scene_depth_rbo_);
    }
    scene_fbo_ = 0u;
    scene_color_tex_ = 0u;
    scene_depth_rbo_ = 0u;
    scene_fbo_w_ = 0;
    scene_fbo_h_ = 0;
    scene_fbo_failed_ = false;
    failed_scene_fbo_w_ = 0;
    failed_scene_fbo_h_ = 0;
}

bool Renderer3D::ensure_scene_msaa_fbo(int32_t width, int32_t height, int32_t samples) {
    if (width <= 0 || height <= 0 || samples < 2 || !gl::loaded()) return false;
    if (scene_msaa_fbo_ != 0u && scene_msaa_color_rbo_ != 0u && scene_msaa_depth_rbo_ != 0u &&
        scene_msaa_resolve_fbo_ != 0u && scene_msaa_resolve_tex_ != 0u &&
        scene_msaa_fbo_w_ == width && scene_msaa_fbo_h_ == height && scene_msaa_fbo_samples_ == samples) {
        return true;
    }
    if (scene_msaa_fbo_failed_ && failed_scene_msaa_w_ == width &&
        failed_scene_msaa_h_ == height && failed_scene_msaa_samples_ == samples) {
        return false;
    }

    destroy_scene_msaa_fbo();
    while (gl::get_error() != gl::kNoError) {}
    const gl::GLsizei w = static_cast<gl::GLsizei>(width);
    const gl::GLsizei h = static_cast<gl::GLsizei>(height);
    const gl::GLsizei s = static_cast<gl::GLsizei>(samples);
    gl::gen_renderbuffers(1, &scene_msaa_color_rbo_);
    gl::gen_renderbuffers(1, &scene_msaa_depth_rbo_);
    gl::gen_framebuffers(1, &scene_msaa_fbo_);
    gl::gen_textures(1, &scene_msaa_resolve_tex_);
    gl::gen_framebuffers(1, &scene_msaa_resolve_fbo_);
    if (scene_msaa_color_rbo_ == 0u || scene_msaa_depth_rbo_ == 0u || scene_msaa_fbo_ == 0u ||
        scene_msaa_resolve_tex_ == 0u || scene_msaa_resolve_fbo_ == 0u) {
        destroy_scene_msaa_fbo();
        scene_msaa_fbo_failed_ = true;
        failed_scene_msaa_w_ = width;
        failed_scene_msaa_h_ = height;
        failed_scene_msaa_samples_ = samples;
        return false;
    }
    gl::bind_renderbuffer(gl::kRenderbuffer, scene_msaa_color_rbo_);
    gl::renderbuffer_storage_multisample(gl::kRenderbuffer, s, gl::kRgba8, w, h);
    gl::bind_renderbuffer(gl::kRenderbuffer, scene_msaa_depth_rbo_);
    gl::renderbuffer_storage_multisample(gl::kRenderbuffer, s, gl::kDepthComponent24, w, h);
    gl::bind_renderbuffer(gl::kRenderbuffer, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, scene_msaa_fbo_);
    gl::framebuffer_renderbuffer(gl::kFramebuffer, gl::kColorAttachment0, gl::kRenderbuffer, scene_msaa_color_rbo_);
    gl::framebuffer_renderbuffer(gl::kFramebuffer, gl::kDepthAttachment, gl::kRenderbuffer, scene_msaa_depth_rbo_);
    const gl::GLenum color_buf = gl::kColorAttachment0;
    gl::draw_buffers(1, &color_buf);
    gl::read_buffer(gl::kColorAttachment0);
    const gl::GLenum msaa_status = gl::check_framebuffer_status(gl::kFramebuffer);

    // Matching single-sampled GL_RGBA8 resolve FBO (color-only, no depth RBO): WebGL2 forbids
    // multisample glBlitFramebuffer directly from GL_RGBA8 into an alpha:false (GL_RGB8) FBO 0.
    gl::bind_texture(gl::kTexture2D, scene_msaa_resolve_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), w, h, 0,
                     gl::kRgba, gl::kUnsignedByte, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, scene_msaa_resolve_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, scene_msaa_resolve_tex_, 0);
    gl::draw_buffers(1, &color_buf);
    gl::read_buffer(gl::kColorAttachment0);
    const gl::GLenum resolve_status = gl::check_framebuffer_status(gl::kFramebuffer);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);

    if (gl::get_error() != gl::kNoError ||
        msaa_status != gl::kFramebufferComplete ||
        resolve_status != gl::kFramebufferComplete) {
        destroy_scene_msaa_fbo();
        scene_msaa_fbo_failed_ = true;
        failed_scene_msaa_w_ = width;
        failed_scene_msaa_h_ = height;
        failed_scene_msaa_samples_ = samples;
        return false;
    }
    scene_msaa_fbo_w_ = width;
    scene_msaa_fbo_h_ = height;
    scene_msaa_fbo_samples_ = samples;
    return true;
}

void Renderer3D::destroy_scene_msaa_fbo() noexcept {
    if (gl::loaded()) {
        if (scene_msaa_fbo_ != 0u) gl::delete_framebuffers(1, &scene_msaa_fbo_);
        if (scene_msaa_color_rbo_ != 0u) gl::delete_renderbuffers(1, &scene_msaa_color_rbo_);
        if (scene_msaa_depth_rbo_ != 0u) gl::delete_renderbuffers(1, &scene_msaa_depth_rbo_);
        if (scene_msaa_resolve_fbo_ != 0u) gl::delete_framebuffers(1, &scene_msaa_resolve_fbo_);
        if (scene_msaa_resolve_tex_ != 0u) gl::delete_textures(1, &scene_msaa_resolve_tex_);
    }
    scene_msaa_fbo_ = scene_msaa_color_rbo_ = scene_msaa_depth_rbo_ = 0u;
    scene_msaa_resolve_fbo_ = scene_msaa_resolve_tex_ = 0u;
    scene_msaa_fbo_w_ = scene_msaa_fbo_h_ = scene_msaa_fbo_samples_ = 0;
    scene_msaa_fbo_failed_ = false;
    failed_scene_msaa_w_ = failed_scene_msaa_h_ = failed_scene_msaa_samples_ = 0;
}

bool Renderer3D::init_shadow_fallback() {
    if (shadow_fallback_tex_ != 0u) return true;
    gl::gen_textures(1, &shadow_fallback_tex_);
    if (shadow_fallback_tex_ == 0u) return false;

    gl::bind_texture(gl::kTexture2D, shadow_fallback_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::GLint>(gl::kCompareRefToTexture));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::GLint>(gl::kLequal));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                     1, 1, 0, gl::kDepthComponent, gl::kUnsignedInt, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::GLuint tmp_fbo = 0u;
    gl::gen_framebuffers(1, &tmp_fbo);
    if (tmp_fbo != 0u) {
        gl::bind_framebuffer(gl::kFramebuffer, tmp_fbo);
        gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_fallback_tex_, 0);
        const gl::GLenum none_buf = gl::kNone;
        gl::draw_buffers(1, &none_buf);
        gl::read_buffer(gl::kNone);
        if (gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete) {
            gl::viewport(0, 0, 1, 1);
            gl::disable(gl::kScissorTest);
            gl::depth_mask(gl::kTrue);
            gl::clear_depth(1.0f);
            gl::clear(gl::kDepthBufferBit);
        }
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        gl::delete_framebuffers(1, &tmp_fbo);
    }
    return true;
}

bool Renderer3D::init_shadow_target(int32_t size, std::string* error_out) {
    destroy_shadow_target();
    const int32_t target_size = std::clamp(size, 256, 4096);
    shadow_target_failed_ = true;
    failed_shadow_size_ = target_size;
    gl::gen_textures(1, &shadow_tex_);
    gl::gen_framebuffers(1, &shadow_fbo_);
    if (shadow_tex_ == 0u || shadow_fbo_ == 0u) {
        if (error_out != nullptr) *error_out = "failed to generate shadow FBO/texture";
        return false;
    }

    gl::bind_texture(gl::kTexture2D, shadow_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::GLint>(gl::kCompareRefToTexture));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::GLint>(gl::kLequal));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                     target_size, target_size, 0,
                     gl::kDepthComponent, gl::kUnsignedInt, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, shadow_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_tex_, 0);
    const gl::GLenum none_buf = gl::kNone;
    gl::draw_buffers(1, &none_buf);
    gl::read_buffer(gl::kNone);
    const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
    if (status == gl::kFramebufferComplete) {
        gl::viewport(0, 0, target_size, target_size);
        gl::disable(gl::kScissorTest);
        gl::depth_mask(gl::kTrue);
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);
    }
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    if (status != gl::kFramebufferComplete) {
        if (error_out != nullptr) *error_out = "shadow FBO incomplete";
        return false;
    }
    shadow_map_size_ = target_size;
    shadow_target_failed_ = false;
    failed_shadow_size_ = 0;
#if !defined(__EMSCRIPTEN__)
    // Static shadow cache (best effort: when it cannot be created the renderer falls back to one combined pass).
    gl::gen_textures(1, &shadow_static_tex_);
    gl::gen_framebuffers(1, &shadow_static_fbo_);
    bool static_ok = shadow_static_tex_ != 0u && shadow_static_fbo_ != 0u;
    if (static_ok) {
        gl::bind_texture(gl::kTexture2D, shadow_static_tex_);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                         target_size, target_size, 0, gl::kDepthComponent, gl::kUnsignedInt, nullptr);
        gl::bind_texture(gl::kTexture2D, 0u);
        gl::bind_framebuffer(gl::kFramebuffer, shadow_static_fbo_);
        gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_static_tex_, 0);
        gl::draw_buffers(1, &none_buf);
        gl::read_buffer(gl::kNone);
        static_ok = gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete;
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
    }
    if (!static_ok) {
        if (shadow_static_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_static_fbo_);
        if (shadow_static_tex_ != 0u) gl::delete_textures(1, &shadow_static_tex_);
        shadow_static_fbo_ = 0u;
        shadow_static_tex_ = 0u;
    }
    shadow_static_valid_ = false;
#endif
    return true;
}

void Renderer3D::destroy_shadow_target() noexcept {
    if (gl::loaded()) {
        if (shadow_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_fbo_);
        if (shadow_tex_ != 0u) gl::delete_textures(1, &shadow_tex_);
        if (shadow_static_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_static_fbo_);
        if (shadow_static_tex_ != 0u) gl::delete_textures(1, &shadow_static_tex_);
    }
    shadow_fbo_ = 0u;
    shadow_tex_ = 0u;
    shadow_static_fbo_ = 0u;
    shadow_static_tex_ = 0u;
    shadow_static_valid_ = false;
    shadow_valid_ = false;
    last_shadow_cx_ = last_shadow_cz_ = -1e9f;
    last_shadow_half_ = -1.0f;
    last_shadow_match_ms_ = UINT32_MAX;
    last_shadow_time_sec_ = -1e9f;
    last_shadow_fog_ = false;
    last_shadow_hud_team_ = 255u;
    last_shadow_lighting_ = LightingPreset::Day;
    last_shadow_quality_ = kDefaultGraphicsQuality;
    last_shadow_grass_ = false;
    last_shadow_units_ = 0u;
    last_shadow_items_ = 0u;
    last_shadow_pose_hash_ = 0u;
#if defined(__EMSCRIPTEN__)
    destroy_shadow_dyn_target();
#endif
}

#if defined(__EMSCRIPTEN__)
bool Renderer3D::init_shadow_dyn_target() {
    if (shadow_dyn_fbo_ != 0u && shadow_dyn_tex_ != 0u) return true;
    if (shadow_dyn_failed_ || !gl::loaded()) return false;
    destroy_shadow_dyn_target();
    shadow_dyn_failed_ = true;
    gl::gen_textures(1, &shadow_dyn_tex_);
    gl::gen_framebuffers(1, &shadow_dyn_fbo_);
    if (shadow_dyn_tex_ == 0u || shadow_dyn_fbo_ == 0u) {
        destroy_shadow_dyn_target();
        shadow_dyn_failed_ = true;
        return false;
    }
    gl::bind_texture(gl::kTexture2D, shadow_dyn_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::GLint>(gl::kCompareRefToTexture));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::GLint>(gl::kLequal));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                     kWebDynShadowMapSize, kWebDynShadowMapSize, 0,
                     gl::kDepthComponent, gl::kUnsignedInt, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, shadow_dyn_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_dyn_tex_, 0);
    const gl::GLenum none_buf = gl::kNone;
    gl::draw_buffers(1, &none_buf);
    gl::read_buffer(gl::kNone);
    const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
    if (status == gl::kFramebufferComplete) {
        gl::viewport(0, 0, kWebDynShadowMapSize, kWebDynShadowMapSize);
        gl::disable(gl::kScissorTest);
        gl::depth_mask(gl::kTrue);
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);
    }
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    if (status != gl::kFramebufferComplete) {
        destroy_shadow_dyn_target();
        shadow_dyn_failed_ = true;
        return false;
    }
    shadow_dyn_failed_ = false;
    return true;
}

void Renderer3D::destroy_shadow_dyn_target() noexcept {
    if (gl::loaded()) {
        if (shadow_dyn_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_dyn_fbo_);
        if (shadow_dyn_tex_ != 0u) gl::delete_textures(1, &shadow_dyn_tex_);
    }
    shadow_dyn_fbo_ = 0u;
    shadow_dyn_tex_ = 0u;
    shadow_dyn_valid_ = false;
    shadow_dyn_failed_ = false;
    last_shadow_dyn_time_sec_ = -1e9f;
}

void Renderer3D::draw_shadow_dyn_pass(size_t items_offset,
                                      const float light_view_proj[16],
                                      bool high_detail_units,
                                      int32_t weather_gear) {
    if (shadow_dyn_fbo_ == 0u || shadow_dyn_tex_ == 0u) return;
    gl::bind_framebuffer(gl::kFramebuffer, shadow_dyn_fbo_);
    gl::viewport(0, 0, kWebDynShadowMapSize, kWebDynShadowMapSize);
    gl::disable(gl::kScissorTest);
    gl::disable(gl::kBlend);
    gl::enable(gl::kCullFace);
    gl::cull_face(gl::kBack);
    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::enable(gl::kPolygonOffsetFill);
    gl::polygon_offset(1.25f, 1.8f);
    gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kFalse);
    gl::clear_depth(1.0f);
    gl::clear(gl::kDepthBufferBit);

    shadow_prog_.use();
    shadow_prog_.set_mat4("u_lightViewProj", light_view_proj);
    shadow_prog_.set_int("u_weatherGear", weather_gear);
    shadow_prog_.set_int("u_prepassMode", 0);

    bool cull_on = true;
    auto draw_dyn_asset = [&](const GlModelAsset& shadow_model, uint32_t base_inst, uint32_t count) {
        if (!shadow_model.valid() || count == 0u) return;
        const uint32_t pose_rows = shadow_model.pose_rows();
        shadow_prog_.set_int("u_poseRows", static_cast<int32_t>(pose_rows));
        shadow_prog_.set_vec3("u_headPivot", shadow_model.head_pivot().data());
        gl::active_texture(gl::kTexture4);
        gl::bind_texture(gl::kTexture2D,
                         (pose_rows > 0u && shadow_model.pose_tex() != 0u) ? shadow_model.pose_tex() : tex_lib_.fallback_white());
        bind_instance_attribs(shadow_model, base_inst);
        bool any_double = false;
        for (const GlDrawBatch& b : shadow_model.batches()) {
            if (!b.is_blend && b.double_sided) { any_double = true; break; }
        }
        const bool want_cull = !any_double;
        if (want_cull != cull_on) {
            if (want_cull) { gl::enable(gl::kCullFace); gl::cull_face(gl::kBack); }
            else { gl::disable(gl::kCullFace); }
            cull_on = want_cull;
        }
        if (shadow_model.opaque_index_count() > 0u) {
            gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(shadow_model.opaque_index_count()),
                                        gl::kUnsignedInt, nullptr, static_cast<gl::GLsizei>(count));
            ++stats_.shadow_draw_calls;
        } else {
            for (const GlDrawBatch& b : shadow_model.batches()) {
                if (b.is_blend || b.index_count == 0u) continue;
                gl::draw_elements_instanced(
                    gl::kTriangles, static_cast<gl::GLsizei>(b.index_count), gl::kUnsignedInt,
                    reinterpret_cast<const void*>(static_cast<size_t>(b.first_index) * sizeof(uint32_t)),
                    static_cast<gl::GLsizei>(count));
                ++stats_.shadow_draw_calls;
            }
        }
    };
    for (const auto& g : units_.draw_groups()) {
        if (!high_detail_units && g.is_ambient_bug) continue;
        const GlModelAsset* shadow_model =
            (high_detail_units || g.shadow_asset == nullptr) ? g.asset : g.shadow_asset;
        if (shadow_model != nullptr) draw_dyn_asset(*shadow_model, g.base_instance, g.instance_count);
    }
    for (const auto& g : items_.draw_groups()) {
        if (g.asset != nullptr && g.is_dynamic_shadow && !g.skip_shadow) {
            draw_dyn_asset(*g.asset,
                           static_cast<uint32_t>(items_offset) + g.base_instance,
                           g.instance_count);
        }
    }
    gl::disable(gl::kPolygonOffsetFill);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    shadow_dyn_valid_ = true;
}

void Renderer3D::draw_earlyz_prepass(size_t items_offset,
                                     const float view_proj[16],
                                     int32_t weather_gear,
                                     bool fog_enabled,
                                     gl::GLuint fog_tex,
                                     float map_w,
                                     float map_h) {
    if (items_.draw_groups().empty() && units_.draw_groups().empty()) return;
    gl::disable(gl::kBlend);
    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::enable(gl::kPolygonOffsetFill);
    gl::polygon_offset(1.0f, 1.0f);
    gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kFalse);

    shadow_prog_.use();
    shadow_prog_.set_mat4("u_lightViewProj", view_proj);
    shadow_prog_.set_int("u_weatherGear", weather_gear);
    shadow_prog_.set_int("u_prepassMode", 1);
    shadow_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
    shadow_prog_.set_vec2("u_mapSize", map_w, map_h);
    gl::active_texture(gl::kTexture5);
    gl::bind_texture(gl::kTexture2D, fog_tex);

    auto draw_depth_only = [&](const GlModelAsset& asset, uint32_t base_inst, uint32_t count) {
        if (!asset.valid() || count == 0u) return;
        const uint32_t pose_rows = asset.pose_rows();
        shadow_prog_.set_int("u_poseRows", static_cast<int32_t>(pose_rows));
        // Must match the color pass: the head-tilt hinge pivots here. A stale pivot puts prepass depth
        // of tilted ant heads at the wrong spot so the color pass fails depth test and leaves black holes.
        shadow_prog_.set_vec3("u_headPivot", asset.head_pivot().data());
        gl::active_texture(gl::kTexture4);
        gl::bind_texture(gl::kTexture2D,
                         (pose_rows > 0u && asset.pose_tex() != 0u) ? asset.pose_tex() : tex_lib_.fallback_white());
        bind_instance_attribs(asset, base_inst);
        for (const GlDrawBatch& b : asset.batches()) {
            if (b.is_blend || b.index_count == 0u) continue;
            if (b.double_sided) { gl::disable(gl::kCullFace); }
            else { gl::enable(gl::kCullFace); gl::cull_face(gl::kBack); }
            gl::draw_elements_instanced(
                gl::kTriangles, static_cast<gl::GLsizei>(b.index_count), gl::kUnsignedInt,
                reinterpret_cast<const void*>(static_cast<size_t>(b.first_index) * sizeof(uint32_t)),
                static_cast<gl::GLsizei>(count));
        }
    };

    for (const auto& g : items_.draw_groups()) {
        if (g.asset == nullptr || g.is_powerup || g.is_jello || g.is_canopy || g.is_grass) continue;
        draw_depth_only(*g.asset, static_cast<uint32_t>(items_offset) + g.base_instance, g.instance_count);
    }
    for (const auto& g : units_.draw_groups()) {
        if (g.asset == nullptr) continue;
        draw_depth_only(*g.asset, g.base_instance, g.instance_count);
    }

    shadow_prog_.set_int("u_prepassMode", 0);
    gl::disable(gl::kPolygonOffsetFill);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::bind_vertex_array(0u);
}
#endif

}  // namespace ants::app::render3d
