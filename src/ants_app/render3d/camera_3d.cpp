#include "ants_app/render3d/camera_3d.hpp"

#include <algorithm>
#include <cmath>

namespace ants::app::render3d {

namespace {

Mat4f make_vp_relative(double half_w, double half_h, float depth_r, zoom::Pitch pitch) noexcept {
    Mat4f m{};
    const float inv_hw = (half_w > 0.0) ? static_cast<float>(1.0 / half_w) : 1.0f;
    const float inv_hh = (half_h > 0.0) ? static_cast<float>(1.0 / half_h) : 1.0f;
    const float inv_dr = (depth_r > 0.0f) ? (1.0f / depth_r) : (1.0f / 32.0f);

    // Column 0: X -> dx / half_w
    m[0] = inv_hw;

    // Column 1: Y -> (pitch.lift / half_h) on screen Y, (-sin(theta) / depth_r) on NDC Z
    m[5] = pitch.lift * inv_hh;
    m[6] = -pitch.sine * inv_dr;

    // Column 2: Z -> (-1 / half_h) on screen Y, (-cos(theta) / depth_r) on NDC Z
    m[9] = -inv_hh;
    m[10] = -pitch.cosine * inv_dr;

    // Column 3: homogeneous identity (camera-relative origin is (0, 0, 0))
    m[15] = 1.0f;
    return m;
}

Mat4f make_vp_world(double center_x, double center_z, double half_w, double half_h, float depth_r, zoom::Pitch pitch) noexcept {
    Mat4f m = make_vp_relative(half_w, half_h, depth_r, pitch);
    const double inv_hw = (half_w > 0.0) ? (1.0 / half_w) : 1.0;
    const double inv_hh = (half_h > 0.0) ? (1.0 / half_h) : 1.0;
    const double inv_dr = (depth_r > 0.0f) ? (1.0 / static_cast<double>(depth_r)) : (1.0 / 32.0);

    // Column 3 computed in double precision before narrowing to float32.
    m[12] = static_cast<float>(-center_x * inv_hw);
    m[13] = static_cast<float>(center_z * inv_hh);
    m[14] = static_cast<float>(center_z * static_cast<double>(pitch.cosine) * inv_dr);
    m[15] = 1.0f;
    return m;
}

Vec4f mul_mat4_vec4(const Mat4f& m, float x, float y, float z, float w) noexcept {
    Vec4f out{};
    out.x = m[0] * x + m[4] * y + m[8] * z + m[12] * w;
    out.y = m[1] * x + m[5] * y + m[9] * z + m[13] * w;
    out.z = m[2] * x + m[6] * y + m[10] * z + m[14] * w;
    out.w = m[3] * x + m[7] * y + m[11] * z + m[15] * w;
    return out;
}

}  // namespace

// ============================================================================
// Camera3D
// ============================================================================

Camera3D Camera3D::from_2d(double origin_x,
                           double origin_y,
                           float zoom_val,
                           const LayoutRect& view_rect, zoom::Tilt tilt) noexcept {
    Camera3D cam{};
    cam.origin_x_px = origin_x;
    cam.origin_y_px = origin_y;
    cam.origin_world_x = static_cast<int32_t>(std::floor(origin_x));
    cam.origin_world_y = static_cast<int32_t>(std::floor(origin_y));
    cam.zoom = (std::isfinite(zoom_val) && zoom_val > 0.0f) ? zoom_val : zoom::kNormal;
    cam.view = view_rect;
    cam.pitch = tilt.at(cam.zoom);

    const double vis_w_px = zoom::visible_exact(std::max<int32_t>(view_rect.w, 1), cam.zoom);
    const double vis_h_px = zoom::visible_exact(std::max<int32_t>(view_rect.h, 1), cam.zoom_y());
    cam.half_w_tiles = (vis_w_px * 0.5) / kTileWorldPxD;
    cam.half_h_tiles = (vis_h_px * 0.5) / kTileWorldPxD;
    cam.center_x_tiles = (origin_x + vis_w_px * 0.5) / kTileWorldPxD;
    cam.center_z_tiles = (origin_y + vis_h_px * 0.5) / kTileWorldPxD;

    const float raw_depth_r = static_cast<float>(cam.half_h_tiles) * cam.pitch.cosine + std::max(16.0f, 7.0f / cam.pitch.sine);
    cam.depth_r = std::max(raw_depth_r, 32.0f);

    cam.vp_relative = make_vp_relative(cam.half_w_tiles, cam.half_h_tiles, cam.depth_r, cam.pitch);
    cam.vp_world = make_vp_world(cam.center_x_tiles, cam.center_z_tiles, cam.half_w_tiles, cam.half_h_tiles, cam.depth_r, cam.pitch);
    return cam;
}

Vec4f Camera3D::project_relative(float dx, float dy, float dz) const noexcept {
    return mul_mat4_vec4(vp_relative, dx, dy, dz, 1.0f);
}

Vec4f Camera3D::project_world(double wx_tiles, double wy_tiles, double wz_tiles) const noexcept {
    const float dx = static_cast<float>(wx_tiles - center_x_tiles);
    const float dy = static_cast<float>(wy_tiles);
    const float dz = static_cast<float>(wz_tiles - center_z_tiles);
    return project_relative(dx, dy, dz);
}

Vec4f Camera3D::project_world_matrix(float wx_tiles, float wy_tiles, float wz_tiles) const noexcept {
    return mul_mat4_vec4(vp_world, wx_tiles, wy_tiles, wz_tiles, 1.0f);
}

int32_t Camera3D::world_x_at(int32_t offset_x) const noexcept {
    return zoom == zoom::kNormal && zoom_y() == zoom::kNormal ? origin_world_x + offset_x : zoom::world_at(origin_x_px, zoom, offset_x);
}

int32_t Camera3D::world_y_at(int32_t offset_y) const noexcept {
    return zoom == zoom::kNormal && zoom_y() == zoom::kNormal ? origin_world_y + offset_y : zoom::world_at(origin_y_px, zoom_y(), offset_y);
}

bool Camera3D::screen_to_world_px(int32_t sx, int32_t sy, int32_t& wx_px, int32_t& wy_px) const noexcept {
    if (!view.contains(sx, sy)) return false;
    wx_px = world_x_at(sx - view.x);
    wy_px = world_y_at(sy - view.y);
    return true;
}

bool Camera3D::screen_to_world_ground(double sx, double sy, double& wx_tiles, double& wz_tiles) const noexcept {
    if (sx < static_cast<double>(view.x) || sx >= static_cast<double>(view.right()) ||
        sy < static_cast<double>(view.y) || sy >= static_cast<double>(view.bottom())) {
        return false;
    }
    const double inv_z = 1.0 / static_cast<double>(zoom);
    wx_tiles = (origin_x_px + (sx - static_cast<double>(view.x)) * inv_z) / kTileWorldPxD;
    wz_tiles = (origin_y_px + (sy - static_cast<double>(view.y)) / static_cast<double>(zoom_y())) / kTileWorldPxD;
    return true;
}

bool Camera3D::world_to_screen_px(int32_t wx_px, int32_t wy_px, int32_t& sx, int32_t& sy) const noexcept {
    if (zoom == zoom::kNormal && zoom_y() == zoom::kNormal) {
        sx = view.x + (wx_px - origin_world_x);
        sy = view.y + (wy_px - origin_world_y);
        return sx >= view.x - 32 && sx <= view.x + view.w &&
               sy >= view.y - 32 && sy <= view.y + view.h;
    }
    const double z = static_cast<double>(zoom);
    sx = view.x + static_cast<int32_t>(std::floor((static_cast<double>(wx_px) - origin_x_px) * z));
    sy = view.y + static_cast<int32_t>(std::floor((static_cast<double>(wy_px) - origin_y_px) * static_cast<double>(zoom_y())));
    const int32_t margin = static_cast<int32_t>(kTileWorldPxD * z);
    return sx >= view.x - margin && sx <= view.x + view.w &&
           sy >= view.y - margin && sy <= view.y + view.h;
}

void Camera3D::world_to_screen_3d(double wx_tiles, double wy_tiles, double wz_tiles, double& sx, double& sy) const noexcept {
    const double z = static_cast<double>(zoom);
    sx = static_cast<double>(view.x) + (wx_tiles * kTileWorldPxD - origin_x_px) * z;
    sy = static_cast<double>(view.y) + ((wz_tiles - static_cast<double>(pitch.lift) * wy_tiles) * kTileWorldPxD - origin_y_px) * static_cast<double>(zoom_y());
}

void Camera3D::ndc_to_screen(double ndc_x, double ndc_y, double& sx, double& sy) const noexcept {
    sx = static_cast<double>(view.x) + (ndc_x + 1.0) * 0.5 * static_cast<double>(view.w);
    sy = static_cast<double>(view.y) + (1.0 - ndc_y) * 0.5 * static_cast<double>(view.h);
}

void Camera3D::screen_to_ndc(double sx, double sy, double& ndc_x, double& ndc_y) const noexcept {
    const double vw = static_cast<double>(std::max<int32_t>(view.w, 1));
    const double vh = static_cast<double>(std::max<int32_t>(view.h, 1));
    ndc_x = 2.0 * (sx - static_cast<double>(view.x)) / vw - 1.0;
    ndc_y = 1.0 - 2.0 * (sy - static_cast<double>(view.y)) / vh;
}

LayoutRect Camera3D::map_view_rect(uint32_t map_w_tiles, uint32_t map_h_tiles) const noexcept {
    if (map_w_tiles == 0 || map_h_tiles == 0) return view;
    int32_t left = 0;
    int32_t top = 0;
    int32_t map_screen_w = 0;
    int32_t map_screen_h = 0;
    if (zoom == zoom::kNormal && zoom_y() == zoom::kNormal) {
        left = view.x - origin_world_x;
        top = view.y - origin_world_y;
        map_screen_w = static_cast<int32_t>(map_w_tiles) * 32;
        map_screen_h = static_cast<int32_t>(map_h_tiles) * 32;
    } else {
        const double z = static_cast<double>(zoom);
        left = view.x + static_cast<int32_t>(std::floor(-origin_x_px * z));
        top = view.y + static_cast<int32_t>(std::floor(-origin_y_px * static_cast<double>(zoom_y())));
        map_screen_w = static_cast<int32_t>(std::lround(static_cast<double>(map_w_tiles) * kTileWorldPxD * z));
        map_screen_h = static_cast<int32_t>(std::lround(static_cast<double>(map_h_tiles) * kTileWorldPxD * static_cast<double>(zoom_y())));
    }
    const int32_t x0 = std::max(view.x, left);
    const int32_t y0 = std::max(view.y, top);
    const int32_t x1 = std::min(view.right(), left + map_screen_w);
    const int32_t y1 = std::min(view.bottom(), top + map_screen_h);
    return LayoutRect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

// ============================================================================
// SmoothZoom
// ============================================================================

zoom::Fit SmoothZoom::make_fit(const LayoutRect& view,
                               uint32_t map_w_tiles,
                               uint32_t map_h_tiles,
                               int32_t max_world_extent) noexcept {
    zoom::Fit fit{};
    fit.view_w = view.w;
    fit.view_h = view.h;
    fit.map_w = static_cast<int64_t>(map_w_tiles) * 32;
    fit.map_h = static_cast<int64_t>(map_h_tiles) * 32;
    fit.max_world = max_world_extent;
    return fit;
}

std::vector<float> SmoothZoom::offered_levels(const zoom::Fit& fit, const zoom::Limits& limits) {
    return zoom::levels(fit, limits);
}

float SmoothZoom::clamp_target(float requested_zoom, const zoom::Fit& fit, const zoom::Limits& limits) noexcept {
    return zoom::nearest(requested_zoom, zoom::levels(fit, limits));
}

void SmoothZoom::reset(const zoom::Camera& camera) noexcept {
    active_ = false;
    elapsed_ms_ = 0.0f;
    start_ = camera;
    current_ = camera;
    target_zoom_ = camera.zoom;
}

zoom::Camera SmoothZoom::begin(const zoom::Camera& from,
                               float requested_zoom,
                               int32_t anchor_dx,
                               int32_t anchor_dy,
                               const zoom::Fit& fit,
                               bool centre_small,
                               const zoom::Limits& limits) noexcept {
    const float clamped = clamp_target(requested_zoom, fit, limits);
    const int32_t adx = std::clamp(anchor_dx, 0, std::max<int32_t>(0, fit.view_w - 1));
    const int32_t ady = std::clamp(anchor_dy, 0, std::max<int32_t>(0, fit.view_h - 1));

    start_ = from;
    target_zoom_ = clamped;
    anchor_dx_ = adx;
    anchor_dy_ = ady;
    anchor_world_x_ = from.x + static_cast<double>(adx) / static_cast<double>(from.zoom);
    anchor_world_y_ = from.y + static_cast<double>(ady) / static_cast<double>(from.zoom);
    elapsed_ms_ = 0.0f;

    if (instant_mode_ || duration_ms_ <= 0.0f || std::fabs(clamped - from.zoom) < 1e-7f) {
        active_ = false;
        current_ = zoom::zoomed(from, clamped, adx, ady, fit.view_w, fit.view_h, fit.map_w, fit.map_h, centre_small);
        return current_;
    }

    active_ = true;
    current_ = from;
    return current_;
}

zoom::Camera SmoothZoom::step_notch(const zoom::Camera& from,
                                    int direction,
                                    int32_t anchor_dx,
                                    int32_t anchor_dy,
                                    const zoom::Fit& fit,
                                    bool centre_small,
                                    const zoom::Limits& limits) noexcept {
    const float base = active_ ? target_zoom_ : from.zoom;
    const float next = zoom::step(base, direction, fit, limits);
    return begin(from, next, anchor_dx, anchor_dy, fit, centre_small, limits);
}

zoom::Camera SmoothZoom::update(float dt_ms, const zoom::Fit& fit, bool centre_small) noexcept {
    if (!active_) return current_;
    if (dt_ms > 0.0f) elapsed_ms_ += dt_ms;

    if (elapsed_ms_ >= duration_ms_ || duration_ms_ <= 0.0f) {
        active_ = false;
        current_ = zoom::zoomed(start_, target_zoom_, anchor_dx_, anchor_dy_,
                                fit.view_w, fit.view_h, fit.map_w, fit.map_h, centre_small);
        return current_;
    }

    const double t = std::clamp(static_cast<double>(elapsed_ms_) / static_cast<double>(duration_ms_), 0.0, 1.0);
    const double inv = 1.0 - t;
    const double ease = 1.0 - inv * inv * inv; // Ease-out cubic

    const double log_z = std::log(static_cast<double>(start_.zoom)) * (1.0 - ease) +
                         std::log(static_cast<double>(target_zoom_)) * ease;
    const float lo = std::min(start_.zoom, target_zoom_);
    const float hi = std::max(start_.zoom, target_zoom_);
    const float z = std::clamp(static_cast<float>(std::exp(log_z)), lo, hi);

    const double raw_x = anchor_world_x_ - static_cast<double>(anchor_dx_) / static_cast<double>(z);
    const double raw_y = anchor_world_y_ - static_cast<double>(anchor_dy_) / static_cast<double>(z);
    current_.zoom = z;
    current_.x = zoom::clamp_origin(raw_x, z, fit.view_w, fit.map_w, centre_small);
    current_.y = zoom::clamp_origin(raw_y, z, fit.view_h, fit.map_h, centre_small);
    return current_;
}

FlyoverFrame3D build_flyover_frame(const FlyoverCamera3D& cam, float aspect) noexcept {
    FlyoverFrame3D out{};
    const float safe_aspect = (std::isfinite(aspect) && aspect > 0.05f) ? aspect : (16.0f / 9.0f);
    const float fov_deg = std::clamp(cam.fov_y_deg, 20.0f, 80.0f);
    const float near_p = std::max(0.05f, cam.near_plane);
    const float far_p = std::max(near_p + 1.0f, cam.far_plane);

    float fwd[3]{
        cam.target[0] - cam.eye[0],
        cam.target[1] - cam.eye[1],
        cam.target[2] - cam.eye[2],
    };
    const float flen = std::sqrt(fwd[0] * fwd[0] + fwd[1] * fwd[1] + fwd[2] * fwd[2]);
    if (flen > 1e-5f) {
        fwd[0] /= flen;
        fwd[1] /= flen;
        fwd[2] /= flen;
    } else {
        fwd[0] = 0.0f;
        fwd[1] = -0.5f;
        fwd[2] = -0.8660254f;
    }

    // World up = (0, 1, 0); right = normalize(cross(fwd, world_up))
    float right[3]{-fwd[2], 0.0f, fwd[0]};
    const float rlen = std::sqrt(right[0] * right[0] + right[2] * right[2]);
    if (rlen > 1e-5f) {
        right[0] /= rlen;
        right[2] /= rlen;
    } else {
        right[0] = 1.0f;
        right[1] = 0.0f;
        right[2] = 0.0f;
    }

    const float up[3]{
        right[1] * fwd[2] - right[2] * fwd[1],
        right[2] * fwd[0] - right[0] * fwd[2],
        right[0] * fwd[1] - right[1] * fwd[0],
    };

    out.cam_right[0] = right[0];
    out.cam_right[1] = right[1];
    out.cam_right[2] = right[2];
    out.cam_up[0] = up[0];
    out.cam_up[1] = up[1];
    out.cam_up[2] = up[2];
    out.view_dir[0] = -fwd[0];
    out.view_dir[1] = -fwd[1];
    out.view_dir[2] = -fwd[2];

    const float dot_r = right[0] * cam.eye[0] + right[1] * cam.eye[1] + right[2] * cam.eye[2];
    const float dot_u = up[0] * cam.eye[0] + up[1] * cam.eye[1] + up[2] * cam.eye[2];
    const float dot_f = fwd[0] * cam.eye[0] + fwd[1] * cam.eye[1] + fwd[2] * cam.eye[2];

    Mat4f v{};
    v[0] = right[0];  v[4] = right[1];  v[8] = right[2];   v[12] = -dot_r;
    v[1] = up[0];     v[5] = up[1];     v[9] = up[2];      v[13] = -dot_u;
    v[2] = -fwd[0];   v[6] = -fwd[1];   v[10] = -fwd[2];   v[14] = dot_f;
    v[3] = 0.0f;      v[7] = 0.0f;      v[11] = 0.0f;      v[15] = 1.0f;

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float f = 1.0f / std::tan(fov_deg * 0.5f * kDegToRad);
    const float inv_nf = 1.0f / (near_p - far_p);
    Mat4f p{};
    p[0] = f / safe_aspect;
    p[5] = f;
    p[10] = (far_p + near_p) * inv_nf;
    p[11] = -1.0f;
    p[14] = (2.0f * far_p * near_p) * inv_nf;

    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += p[static_cast<size_t>(k * 4 + row)] * v[static_cast<size_t>(col * 4 + k)];
            }
            out.view_proj[static_cast<size_t>(col * 4 + row)] = sum;
        }
    }
    return out;
}

}  // namespace ants::app::render3d
