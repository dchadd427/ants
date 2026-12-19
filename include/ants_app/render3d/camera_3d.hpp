#pragma once

// Zoom-dependent oblique orthographic 3D camera (pure C++17, zero SDL/GL headers).
//
// Design invariants:
//   - Default tactical pitch theta = 53.0 deg:
//       sin(theta) = 0.7986355f, cos(theta) = 0.6018150f, kLift = cot(53 deg) = 0.7535541f
//       u_isOrtho  = 1, u_viewDir = {0.0f, 0.7986355f, 0.6018150f}
//   - World scale: 1.0 unit = 1 tile = 32 world pixels; Y = 0 is the ground plane; +X east, +Y up, +Z south.
//   - Camera-relative projection matrix M_vp centered at (center_x, 0, center_z) with depth half-range
//       depth_r = max(half_h * cos(theta) + max(16, 7 / sin(theta)), 32)
//     preserving uniform 24-bit depth precision up to 2048x2048 Extended maps.
//   - Exact Y = 0 ground bijection matching ViewportCamera::world_x_at / world_y_at bit-for-bit across all zooms,
//     aspects (4:3..32:9), and map sizes (20x20..512x512..1024x256..2048x2048).
//   - Smooth zoom easing (~110 ms along zoom anchor, clamped via zoom::clamp_origin, instant mode for parity
//     tests) enforcing the exact same max_world_extent() cap between 2D and 3D on Extended maps.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "ants_app/screen_layout.hpp"
#include "ants_app/view_zoom.hpp"

namespace ants::app::render3d {

struct Vec3f {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
};

struct Vec4f {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    float w{1.0f};
};

/// OpenGL column-major 4x4 matrix (m[col * 4 + row]).
using Mat4f = std::array<float, 16>;

// Locked 53-degree oblique orthographic constants (NO rotation, NO orbit).
inline constexpr float kCameraPitchDeg = 53.0f;
inline constexpr float kSinTheta = 0.7986355f;
inline constexpr float kCosTheta = 0.6018150f;
inline constexpr float kLift = 0.7535541f; // cot(53 deg)
inline constexpr int32_t kIsOrtho = 1;
inline constexpr Vec3f kViewDir{0.0f, kSinTheta, kCosTheta};
inline constexpr float kTileWorldPx = 32.0f;
inline constexpr double kTileWorldPxD = 32.0;
inline constexpr float kSmoothZoomDurationMs = 110.0f;

/// Fixed 53-degree oblique orthographic 3D camera synchronized with the 2D ViewportCamera.
struct Camera3D {
    // Source 2D viewport camera state
    double origin_x_px{0.0};     // World X (pixels) at view top-left corner
    double origin_y_px{0.0};     // World Y (pixels) at view top-left corner
    int32_t origin_world_x{0};   // Integer origin used at zoom == 1 (matching ViewportCamera::world_x)
    int32_t origin_world_y{0};   // Integer origin used at zoom == 1 (matching ViewportCamera::world_y)
    float zoom{zoom::kNormal};
    LayoutRect view{ScreenLayout::kClassicViewX, ScreenLayout::kClassicViewY,
                    ScreenLayout::kClassicViewW, ScreenLayout::kClassicViewH};

    // Derived camera-relative 3D frame (tiles)
    double center_x_tiles{0.0};  // Ground center X (tiles)
    double center_z_tiles{0.0};  // Ground center Z (tiles)
    double half_w_tiles{0.0};    // Half visible width (tiles)
    double half_h_tiles{0.0};    // Half visible height (tiles)
    zoom::Pitch pitch{};
    float zoom_y() const noexcept { return zoom * pitch.scale; }
    float depth_r{32.0f};        // max(half_h * cos(theta) + max(16, 7 / sin(theta)), 32)

    // Column-major OpenGL projection matrices
    Mat4f vp_relative{};         // M_vp for camera-relative coords (x - center_x, y, z - center_z)
    Mat4f vp_world{};            // M_vp for absolute world coords (x, y, z)

    /// Build from explicit 2D camera origin (world pixels), zoom, and view rectangle.
    static Camera3D from_2d(double origin_x,
                            double origin_y,
                            float zoom_val,
                            const LayoutRect& view_rect, zoom::Tilt tilt = {}) noexcept;

    /// Build directly from ViewportCamera (header-only template so camera_3d.hpp has zero SDL dependency).
    template <typename ViewportCam>
    static Camera3D from_viewport_camera(const ViewportCam& cam) noexcept {
        const double ox =
            (cam.zoom == zoom::kNormal && cam.overscroll_px == 0) ? static_cast<double>(cam.world_x) : static_cast<double>(cam.x);
        const double oy =
            (cam.zoom == zoom::kNormal && cam.overscroll_px == 0) ? static_cast<double>(cam.world_y) : static_cast<double>(cam.y);
        Camera3D out = from_2d(ox, oy, cam.zoom, LayoutRect{cam.view_x, cam.view_y, cam.viewport_w, cam.viewport_h}, cam.tilt);
        if (cam.zoom == zoom::kNormal && cam.overscroll_px == 0) {
            out.origin_world_x = cam.world_x;
            out.origin_world_y = cam.world_y;
        }
        return out;
    }

    /// Shader uniforms
    Vec3f cam_origin() const noexcept {
        return Vec3f{static_cast<float>(center_x_tiles), 0.0f, static_cast<float>(center_z_tiles)};
    }
    Vec3f view_dir() const noexcept { return {0.0f, pitch.sine, pitch.cosine}; }
    static constexpr int32_t is_ortho() noexcept { return kIsOrtho; }
    float lift() const noexcept { return pitch.lift; }

    /// 24-bit depth buffer step size in world tiles (uniform across the whole map).
    double depth_step_24bit_tiles() const noexcept {
        return (2.0 * static_cast<double>(depth_r)) / 16777215.0;
    }

    /// Multiply camera-relative coordinates (dx, dy, dz) by vp_relative -> OpenGL NDC clip coords.
    Vec4f project_relative(float dx, float dy, float dz) const noexcept;

    /// Project absolute world tile coordinates (wx, wy, wz) using double-precision camera-relative subtraction.
    Vec4f project_world(double wx_tiles, double wy_tiles, double wz_tiles) const noexcept;

    /// Project using the float32 vp_world matrix directly.
    Vec4f project_world_matrix(float wx_tiles, float wy_tiles, float wz_tiles) const noexcept;

    /// Exact ground (Y = 0) world pixel under the center of screen pixel at offset from view top-left.
    /// Matches ViewportCamera::world_x_at / world_y_at bit-for-bit at every zoom and aspect.
    int32_t world_x_at(int32_t offset_x) const noexcept;
    int32_t world_y_at(int32_t offset_y) const noexcept;

    /// Exact ground (Y = 0) screen pixel -> integer world pixel (matching ViewportCamera::screen_to_world).
    bool screen_to_world_px(int32_t sx, int32_t sy, int32_t& wx_px, int32_t& wy_px) const noexcept;

    /// Exact ground (Y = 0) continuous screen coordinate -> continuous world tile coordinate (X, Z).
    bool screen_to_world_ground(double sx, double sy, double& wx_tiles, double& wz_tiles) const noexcept;

    /// Exact ground (Y = 0) integer world pixel -> screen pixel (matching ViewportCamera::world_to_screen).
    bool world_to_screen_px(int32_t wx_px, int32_t wy_px, int32_t& sx, int32_t& sy) const noexcept;

    /// Continuous 3D world tile coordinate (wx, wy, wz) -> continuous screen pixel coordinate.
    void world_to_screen_3d(double wx_tiles, double wy_tiles, double wz_tiles, double& sx, double& sy) const noexcept;

    /// Screen <-> OpenGL NDC conversions for the active view rectangle.
    void ndc_to_screen(double ndc_x, double ndc_y, double& sx, double& sy) const noexcept;
    void screen_to_ndc(double sx, double sy, double& ndc_x, double& ndc_y) const noexcept;

    /// Screen rectangle covered by a map of map_w_tiles x map_h_tiles (for hard GL scissor; matches Renderer::map_view_rect).
    LayoutRect map_view_rect(uint32_t map_w_tiles, uint32_t map_h_tiles) const noexcept;
};

// Map the actual GL viewport (including rounded backing-pixel edges) into HUD canvas coordinates.
struct OverlayProjection {
    Camera3D camera{};
    LayoutRect viewport{};
    float canvas_per_pixel_x{1.0f}, canvas_per_pixel_y{1.0f};

    struct Point { float x, y; };
    Point project(float x, float y, float z) const noexcept {
        const auto clip = camera.project_world_matrix(x, y, z);
        return {(static_cast<float>(viewport.x) + (1.0f + clip.x) * 0.5f * static_cast<float>(viewport.w)) * canvas_per_pixel_x,
                (static_cast<float>(viewport.y) + (1.0f - clip.y) * 0.5f * static_cast<float>(viewport.h)) * canvas_per_pixel_y};
    }
};

/// Optional Start-Menu-only diurnal sky, 3-layer clouds, sun, and distant city skyline configuration.
/// Default `enabled = false` guarantees zero behavior change for OnlineLobbies, MapSelect, Podium, gameplay, and replays.
struct StartBackdropStyle {
    bool enabled{false};
    float diurnal_phase{0.0f};                 // Cyclic [0, 1): Day -> Golden Hour -> Sunset -> Twilight -> Warm Dawn -> Day
    float cloud_time_sec{0.0f};                // Continuous cloud wind & twinkle clock (seconds)
};

/// Optional presentation-only 3D perspective drone/fly-over camera used exclusively for Start Menu and
/// Map Selection live 3D backdrops. Gameplay ALWAYS remains locked to the 53-degree orthographic Camera3D.
struct FlyoverCamera3D {
    bool active{false};
    float eye[3]{30.0f, 7.6f, 43.0f};          // Eye position in world tiles (+X east, +Y up, +Z south)
    float target[3]{30.0f, 0.25f, 29.0f};      // Look-at target in world tiles
    float fov_y_deg{43.0f};                    // Vertical FOV (degrees)
    float near_plane{0.25f};
    float far_plane{140.0f};
    float sky_top[3]{0.42f, 0.66f, 0.90f};     // Upper sunlit sky gradient tint (sRGB)
    float fog_color[3]{0.80f, 0.84f, 0.80f};   // Warm golden-hour horizon mist (sRGB)
    float fog_start{18.0f};                    // Distance (tiles) where aerial mist begins
    float fog_end{48.0f};                      // Distance (tiles) where distant map blends into horizon
    float edge_fade_tiles{5.5f};               // Soft map-border blend width into horizon mist (tiles)
    StartBackdropStyle start_backdrop{};       // Active strictly on AppState::StartMenu
};

/// Derived perspective view-projection matrix and camera basis vectors for FlyoverCamera3D.
struct FlyoverFrame3D {
    Mat4f view_proj{};
    float cam_right[3]{1.0f, 0.0f, 0.0f};
    float cam_up[3]{0.0f, 1.0f, 0.0f};
    float view_dir[3]{0.0f, 0.5f, 0.866f};     // Unit vector from target toward eye
};

/// Builds a right-handed OpenGL perspective * lookAt matrix and camera basis for `cam` at `aspect = w / h`.
FlyoverFrame3D build_flyover_frame(const FlyoverCamera3D& cam, float aspect) noexcept;

/// Smooth zoom easing helper (~110 ms along zoom anchor, clamped via zoom::clamp_origin, instant mode for parity tests).
/// Enforces identical max_world_extent() cap between 2D and 3D on Extended maps.
class SmoothZoom {
public:
    explicit SmoothZoom(float duration_ms = kSmoothZoomDurationMs) noexcept
        : duration_ms_(duration_ms > 0.0f ? duration_ms : kSmoothZoomDurationMs) {}

    /// Build the zoom::Fit enforcing identical max_world_extent() cap between 2D and 3D.
    static zoom::Fit make_fit(const LayoutRect& view,
                              uint32_t map_w_tiles,
                              uint32_t map_h_tiles,
                              int32_t max_world_extent = 0) noexcept;

    /// Offered discrete zoom levels (identical to 2D Application::zoom_levels()).
    static std::vector<float> offered_levels(const zoom::Fit& fit,
                                             const zoom::Limits& limits = zoom::Limits::any());

    /// Clamp a requested zoom to the nearest offered level obeying max_world_extent().
    static float clamp_target(float requested_zoom,
                              const zoom::Fit& fit,
                              const zoom::Limits& limits = zoom::Limits::any()) noexcept;

    /// Enable instant mode (0 ms easing, snaps immediately to zoom::zoomed() for parity tests).
    void set_instant(bool instant) noexcept { instant_mode_ = instant; }
    bool instant() const noexcept { return instant_mode_; }

    void set_duration_ms(float ms) noexcept { duration_ms_ = std::max(0.0f, ms); }
    float duration_ms() const noexcept { return duration_ms_; }

    bool active() const noexcept { return active_; }
    float target_zoom() const noexcept { return target_zoom_; }
    const zoom::Camera& current() const noexcept { return current_; }

    /// Synchronize immediately to a camera state and cancel any active easing.
    void reset(const zoom::Camera& camera) noexcept;
    void cancel() noexcept { active_ = false; }

    /// Begin easing (or snap immediately in instant mode) to `requested_zoom` anchored at `(anchor_dx, anchor_dy)`
    /// relative to the view top-left corner. Returns the resulting camera for this frame.
    zoom::Camera begin(const zoom::Camera& from,
                       float requested_zoom,
                       int32_t anchor_dx,
                       int32_t anchor_dy,
                       const zoom::Fit& fit,
                       bool centre_small,
                       const zoom::Limits& limits = zoom::Limits::any()) noexcept;

    /// Step one discrete zoom notch (+1 in / -1 out) from the current target (when active) or current zoom.
    zoom::Camera step_notch(const zoom::Camera& from,
                            int direction,
                            int32_t anchor_dx,
                            int32_t anchor_dy,
                            const zoom::Fit& fit,
                            bool centre_small,
                            const zoom::Limits& limits = zoom::Limits::any()) noexcept;

    /// Advance easing by `dt_ms` milliseconds, clamping origin via zoom::clamp_origin every frame.
    /// At completion lands bit-for-bit on zoom::zoomed().
    zoom::Camera update(float dt_ms, const zoom::Fit& fit, bool centre_small) noexcept;

private:
    float duration_ms_{kSmoothZoomDurationMs};
    float elapsed_ms_{0.0f};
    bool instant_mode_{false};
    bool active_{false};

    zoom::Camera start_{};
    zoom::Camera current_{};
    float target_zoom_{zoom::kNormal};
    double anchor_world_x_{0.0};
    double anchor_world_y_{0.0};
    int32_t anchor_dx_{0};
    int32_t anchor_dy_{0};
};

}  // namespace ants::app::render3d
