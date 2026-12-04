#pragma once

// Smooth animated UI transitions and presentation-only 3D camera fly-in (pure C++17, zero SDL/GL headers).
//
// Presentation-only invariants:
//   - Zero impact on ants_sim, NetGame, lockstep hashes, or command streams.
//   - ScreenTransition: ~280 ms cubic ease-out cross-fade + subtle panel slide for Start Menu <-> Map Selection
//     and sub-panel switches.
//   - OpeningFlyIn: ~1.1 s smooth zoom-in camera fly-in from wide overview (~0.52x) down onto the player's
//     home anthill (target zoom, e.g. 1.0x) at interactive 3D match start while floating 3D HUD panels slide
//     gently into screen edges. Immediately interruptible (snaps cleanly to live control) on any click, wheel,
//     drag, or key press; completely bypassed in --headless and 2D/parity tests.
//   - ScorecardVignette: subtle gentle zoom-out + dark vignette fade behind the post-match scorecard in 3D.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "ants_app/screen_layout.hpp"
#include "ants_app/view_zoom.hpp"

namespace ants::app::ui_3d {

inline constexpr float kPanelTransitionMs = 280.0f;
inline constexpr float kPanelSlidePx = 18.0f;
inline constexpr float kOpeningFlyInMs = 1100.0f;
inline constexpr float kOpeningFlyInStartZoom = 0.52f;
inline constexpr float kScorecardVignetteMs = 450.0f;
inline constexpr float kScorecardZoomOutFactor = 0.88f;

/// Cubic ease-out curve in [0, 1].
inline float ease_out_cubic(float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - u;
    return 1.0f - inv * inv * inv;
}

/// Cubic ease-in-out curve in [0, 1].
inline float ease_in_out_cubic(float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    if (u < 0.5f) return 4.0f * u * u * u;
    const float inv = -2.0f * u + 2.0f;
    return 1.0f - (inv * inv * inv) * 0.5f;
}

/// Aspect-fill (cover crop) source rectangle matching destination aspect ratio with zero stretching.
inline void compute_cover_crop(int32_t img_w, int32_t img_h,
                               int32_t dst_w, int32_t dst_h,
                               int32_t& out_sx, int32_t& out_sy,
                               int32_t& out_sw, int32_t& out_sh) noexcept {
    if (img_w <= 0 || img_h <= 0 || dst_w <= 0 || dst_h <= 0) {
        out_sx = out_sy = out_sw = out_sh = 0;
        return;
    }
    const double img_aspect = static_cast<double>(img_w) / static_cast<double>(img_h);
    const double dst_aspect = static_cast<double>(dst_w) / static_cast<double>(dst_h);
    if (img_aspect > dst_aspect) {
        // Source is wider than destination: crop horizontally around center.
        out_sh = img_h;
        out_sw = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(img_h) * dst_aspect)), 1, img_w);
        out_sx = (img_w - out_sw) / 2;
        out_sy = 0;
    } else {
        // Source is taller than destination: crop vertically around center.
        out_sw = img_w;
        out_sh = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(img_w) / dst_aspect)), 1, img_h);
        out_sx = 0;
        out_sy = (img_h - out_sh) / 2;
    }
}

/// Smooth ~280 ms cubic ease-out cross-fade + panel slide between screens and sub-panels.
class ScreenTransition {
public:
    void trigger(float slide_direction = 1.0f,
                 float duration_ms = kPanelTransitionMs,
                 float slide_px = kPanelSlidePx) noexcept {
        direction_ = slide_direction;
        duration_ms_ = std::max(1.0f, duration_ms);
        slide_px_ = slide_px;
        elapsed_ms_ = 0.0f;
        active_ = true;
    }

    void snap_complete() noexcept {
        elapsed_ms_ = duration_ms_;
        active_ = false;
    }

    void update(float dt_seconds) noexcept {
        if (!active_) return;
        const float dt_ms = std::clamp(dt_seconds, 0.0f, 0.25f) * 1000.0f;
        elapsed_ms_ += dt_ms;
        if (elapsed_ms_ >= duration_ms_) {
            elapsed_ms_ = duration_ms_;
            active_ = false;
        }
    }

    bool active() const noexcept { return active_; }
    float raw_progress() const noexcept {
        if (!active_ || duration_ms_ <= 0.0f) return 1.0f;
        return std::clamp(elapsed_ms_ / duration_ms_, 0.0f, 1.0f);
    }
    float eased() const noexcept { return ease_out_cubic(raw_progress()); }

    int32_t alpha_u8() const noexcept {
        if (!active_) return 255;
        return std::clamp(static_cast<int32_t>(std::lround(255.0f * eased())), 0, 255);
    }

    int32_t slide_offset_px() const noexcept {
        if (!active_) return 0;
        return static_cast<int32_t>(std::lround(direction_ * slide_px_ * (1.0f - eased())));
    }

private:
    float duration_ms_{kPanelTransitionMs};
    float elapsed_ms_{kPanelTransitionMs};
    float direction_{1.0f};
    float slide_px_{kPanelSlidePx};
    bool active_{false};
};

/// Presentation-only ~1.1 s smooth zoom-in fly-in onto the player's home anthill at interactive 3D match start.
class OpeningFlyIn {
public:
    void reset() noexcept {
        active_ = false;
        interrupted_ = false;
        elapsed_ms_ = duration_ms_;
    }

    /// Starts the opening fly-in (or snaps directly when `bypass` is true, e.g. --headless / 2D / parity).
    void begin(float target_zoom,
               double target_origin_x,
               double target_origin_y,
               double focus_world_x,
               double focus_world_y,
               const LayoutRect& view,
               uint32_t map_w_tiles,
               uint32_t map_h_tiles,
               int32_t max_world_extent,
               bool centre_small_maps,
               bool bypass = false,
               float duration_ms = kOpeningFlyInMs) noexcept {
        interrupted_ = false;
        duration_ms_ = std::max(1.0f, duration_ms);
        target_zoom_ = target_zoom;
        target_origin_x_ = target_origin_x;
        target_origin_y_ = target_origin_y;
        focus_world_x_ = focus_world_x;
        focus_world_y_ = focus_world_y;
        view_ = view;
        map_w_px_ = static_cast<int64_t>(map_w_tiles) * 32;
        map_h_px_ = static_cast<int64_t>(map_h_tiles) * 32;
        centre_small_ = centre_small_maps;

        zoom::Fit fit{};
        fit.view_w = view.w;
        fit.view_h = view.h;
        fit.map_w = map_w_px_;
        fit.map_h = map_h_px_;
        fit.max_world = max_world_extent;

        const float min_allowed = std::max(zoom::kSmallest, zoom::floor_zoom(fit));
        start_zoom_ = std::clamp(target_zoom_ * kOpeningFlyInStartZoom, min_allowed, target_zoom_);

        if (bypass || view.w <= 0 || view.h <= 0 || map_w_px_ <= 0 || map_h_px_ <= 0 ||
            target_zoom_ <= start_zoom_ + 0.01f) {
            active_ = false;
            elapsed_ms_ = duration_ms_;
            return;
        }

        elapsed_ms_ = 0.0f;
        active_ = true;
    }

    bool active() const noexcept { return active_; }
    bool was_interrupted() const noexcept { return interrupted_; }
    float target_zoom() const noexcept { return target_zoom_; }
    float start_zoom() const noexcept { return start_zoom_; }
    double target_origin_x() const noexcept { return target_origin_x_; }
    double target_origin_y() const noexcept { return target_origin_y_; }

    float raw_progress() const noexcept {
        if (!active_ || duration_ms_ <= 0.0f) return 1.0f;
        return std::clamp(elapsed_ms_ / duration_ms_, 0.0f, 1.0f);
    }

    float camera_eased() const noexcept { return ease_out_cubic(raw_progress()); }

    /// Floating 3D HUD panel slide-in progress (0 = tucked off edges, 1 = fully landed at final corner anchors).
    float hud_slide_progress() const noexcept {
        if (!active_) return 1.0f;
        const float raw = raw_progress();
        const float delayed = std::clamp((raw - 0.12f) / 0.88f, 0.0f, 1.0f);
        return ease_out_cubic(delayed);
    }

    /// Evaluates current camera origin and zoom without advancing time.
    void evaluate(double& out_origin_x, double& out_origin_y, float& out_zoom) const noexcept {
        if (!active_) {
            out_origin_x = target_origin_x_;
            out_origin_y = target_origin_y_;
            out_zoom = target_zoom_;
            return;
        }
        const float e = camera_eased();
        // Perceptually uniform log-space zoom interpolation.
        const double ratio = static_cast<double>(target_zoom_) / static_cast<double>(start_zoom_);
        const float z = static_cast<float>(static_cast<double>(start_zoom_) * std::pow(ratio, static_cast<double>(e)));
        out_zoom = std::clamp(z, start_zoom_, target_zoom_);

        // Center smoothly around the home anthill at the wide start and converge onto exact target_origin_.
        const double vis_w = zoom::visible_exact(view_.w, out_zoom);
        const double vis_h = zoom::visible_exact(view_.h, out_zoom);
        double wide_ox = focus_world_x_ - vis_w * 0.5;
        double wide_oy = focus_world_y_ - vis_h * 0.5;
        wide_ox = zoom::clamp_origin(wide_ox, out_zoom, view_.w, map_w_px_, centre_small_);
        wide_oy = zoom::clamp_origin(wide_oy, out_zoom, view_.h, map_h_px_, centre_small_);

        const double ox = wide_ox + (target_origin_x_ - wide_ox) * static_cast<double>(e);
        const double oy = wide_oy + (target_origin_y_ - wide_oy) * static_cast<double>(e);
        out_origin_x = zoom::clamp_origin(ox, out_zoom, view_.w, map_w_px_, centre_small_);
        out_origin_y = zoom::clamp_origin(oy, out_zoom, view_.h, map_h_px_, centre_small_);
    }

    /// Advances the fly-in clock by dt_seconds and outputs the interpolated camera state.
    bool update(float dt_seconds, double& out_origin_x, double& out_origin_y, float& out_zoom) noexcept {
        if (!active_) return false;
        elapsed_ms_ += std::clamp(dt_seconds, 0.0f, 0.25f) * 1000.0f;
        if (elapsed_ms_ >= duration_ms_) {
            elapsed_ms_ = duration_ms_;
            active_ = false;
            out_origin_x = target_origin_x_;
            out_origin_y = target_origin_y_;
            out_zoom = target_zoom_;
            return true;
        }
        evaluate(out_origin_x, out_origin_y, out_zoom);
        return true;
    }

    /// Immediately cancels the fly-in on any user input and snaps cleanly to live target camera.
    bool interrupt(double& out_origin_x, double& out_origin_y, float& out_zoom) noexcept {
        if (!active_) return false;
        active_ = false;
        interrupted_ = true;
        elapsed_ms_ = duration_ms_;
        out_origin_x = target_origin_x_;
        out_origin_y = target_origin_y_;
        out_zoom = target_zoom_;
        return true;
    }

private:
    float duration_ms_{kOpeningFlyInMs};
    float elapsed_ms_{kOpeningFlyInMs};
    float start_zoom_{kOpeningFlyInStartZoom};
    float target_zoom_{zoom::kNormal};
    double target_origin_x_{0.0};
    double target_origin_y_{0.0};
    double focus_world_x_{0.0};
    double focus_world_y_{0.0};
    LayoutRect view_{};
    int64_t map_w_px_{0};
    int64_t map_h_px_{0};
    bool centre_small_{true};
    bool active_{false};
    bool interrupted_{false};
};

/// Gentle post-match 3D backdrop zoom-out + dark vignette behind the scorecard.
class ScorecardVignette {
public:
    void reset() noexcept {
        active_ = false;
        elapsed_ms_ = 0.0f;
    }

    void begin(float base_zoom, float floor_zoom, bool bypass = false) noexcept {
        base_zoom_ = base_zoom;
        target_zoom_ = std::max(floor_zoom, base_zoom * kScorecardZoomOutFactor);
        elapsed_ms_ = bypass ? kScorecardVignetteMs : 0.0f;
        active_ = true;
    }

    void update(float dt_seconds) noexcept {
        if (!active_) return;
        elapsed_ms_ = std::min(kScorecardVignetteMs, elapsed_ms_ + std::clamp(dt_seconds, 0.0f, 0.25f) * 1000.0f);
    }

    bool active() const noexcept { return active_; }
    float eased() const noexcept { return active_ ? ease_out_cubic(elapsed_ms_ / kScorecardVignetteMs) : 0.0f; }

    float current_zoom() const noexcept {
        const float e = eased();
        return base_zoom_ + (target_zoom_ - base_zoom_) * e;
    }

    uint8_t vignette_alpha() const noexcept {
        return static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(176.0f * eased())), 0, 255));
    }

private:
    float base_zoom_{zoom::kNormal};
    float target_zoom_{zoom::kNormal};
    float elapsed_ms_{0.0f};
    bool active_{false};
};

}  // namespace ants::app::ui_3d
