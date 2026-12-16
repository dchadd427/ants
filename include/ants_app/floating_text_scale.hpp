#pragma once

// Pure HiDPI / Retina floating-text sizing and logical-canvas projection helpers.
// Keeps floating combat, health, food deposit, and heal numbers at consistent physical
// proportions across 1x (Windows/Linux) and 2x+ HiDPI (macOS Retina / WebGL2) displays
// while rasterizing glyphs at native physical framebuffer resolution and drawing in
// logical canvas coordinates (avoiding logical-window vs physical-drawable mismatches).

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "ants_app/canvas_layout.hpp"

namespace ants::app::floating_text {

struct ScaleMetrics {
    double output_scale{1.0};      // physical framebuffer pixels per logical canvas pixel
    double dpi_scale{1.0};         // physical framebuffer pixels per logical window point (e.g. 2.0 on Retina)
    bool valid{false};
};

/// Computes physical framebuffer pixels per logical canvas pixel and per logical window point.
/// `output_scale` is derived strictly from fitting the logical canvas into the physical drawable
/// framebuffer (CanvasLayout::fit), matching both Gl2dBackend (3D desktop & WebGL2) and Sdl2dBackend.
inline ScaleMetrics compute_scale(int32_t canvas_w, int32_t canvas_h,
                                  int32_t out_w, int32_t out_h,
                                  int32_t win_w = 0, int32_t win_h = 0) noexcept {
    ScaleMetrics m{};
    if (canvas_w <= 0 || canvas_h <= 0 || out_w <= 0 || out_h <= 0) return m;
    const CanvasFit fit = CanvasLayout{canvas_w, canvas_h}.fit(out_w, out_h);
    if (fit.scale <= 0.0) return m;
    m.output_scale = fit.scale;
    if (win_w > 0 && win_h > 0) {
        const double sx = static_cast<double>(out_w) / static_cast<double>(win_w);
        const double sy = static_cast<double>(out_h) / static_cast<double>(win_h);
        m.dpi_scale = (sx > 0.0 && sy > 0.0) ? std::min(sx, sy) : 1.0;
    } else {
        m.dpi_scale = 1.0;
    }
    m.valid = true;
    return m;
}

/// Metrics for plain (borderless) floating digits: ant health numbers and damage/heal popups.
/// Computing `(frame_canvas - 2 * margin_canvas) * output_scale` before rounding avoids the
/// double-rounding drift between 1x (e.g. 1.5x canvas scale) and 2x HiDPI (3.0x canvas scale).
struct PlainDigitMetrics {
    int32_t digit_px{2};           // raster glyph height in physical output pixels
    double margin_px{1.0};         // continuous single-side margin in physical output pixels
    int32_t inset_px{2};           // top-left inset (2 * margin) in physical output pixels
};

inline PlainDigitMetrics plain_digit_metrics(double frame_canvas_px,
                                             double margin_canvas_px,
                                             double output_scale) noexcept {
    const double s = output_scale > 0.0 ? output_scale : 1.0;
    const double margin_px = std::max(0.5, margin_canvas_px * s);
    const double digit_exact = std::max(2.0, (frame_canvas_px - 2.0 * margin_canvas_px) * s);
    PlainDigitMetrics out{};
    out.digit_px = std::max<int32_t>(2, static_cast<int32_t>(std::lround(digit_exact)));
    out.margin_px = margin_px;
    out.inset_px = std::max<int32_t>(2, static_cast<int32_t>(std::lround(2.0 * margin_canvas_px * s)));
    return out;
}

/// Horizontal squeeze factor for floating combat/score glyphs.
/// Lower bound 0.55 avoids a width-snap discontinuity at HiDPI scales (~3x-5x) where bold TrueType
/// glyphs hover right near 0.70 of the classic raster width.
inline double squeeze_ratio(double want_width_px, int32_t natural_box_w) noexcept {
    if (want_width_px <= 0.0 || natural_box_w <= 0) return 1.0;
    const double k = want_width_px / static_cast<double>(natural_box_w);
    return (k > 0.55 && k < 1.45) ? k : 1.0;
}

struct LogicalRectF {
    float x{0.0f};
    float y{0.0f};
    float w{0.0f};
    float h{0.0f};
};

/// Projects a texture rasterized at `output_scale` physical pixels per canvas pixel back into
/// logical canvas coordinates, snapped to physical pixel boundaries so 1 texel maps 1:1 to
/// 1 physical framebuffer pixel without disabling logical presentation (`set_logical_size(0, 0)`).
inline LogicalRectF place_number_box_logical(double canvas_x, double canvas_y,
                                             bool centre_x, bool centre_y,
                                             int32_t tex_w, int32_t tex_h,
                                             int32_t box_x, int32_t box_y,
                                             int32_t box_w, int32_t box_h,
                                             double sx, int32_t shift_px,
                                             double output_scale) noexcept {
    const double s = output_scale > 0.0 ? output_scale : 1.0;
    const double inv_s = 1.0 / s;
    const int32_t scaled_box_w = static_cast<int32_t>(std::lround(static_cast<double>(box_w) * sx));
    int32_t dx_px = static_cast<int32_t>(std::lround(canvas_x * s)) + shift_px;
    int32_t dy_px = static_cast<int32_t>(std::lround(canvas_y * s)) + shift_px;
    if (centre_x) dx_px -= scaled_box_w / 2;
    if (centre_y) dy_px -= box_h / 2;
    const int32_t rx_px = dx_px - static_cast<int32_t>(std::lround(static_cast<double>(box_x) * sx));
    const int32_t ry_px = dy_px - box_y;
    const int32_t rw_px = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(tex_w) * sx)));
    const int32_t rh_px = std::max<int32_t>(1, tex_h);
    return LogicalRectF{
        static_cast<float>(static_cast<double>(rx_px) * inv_s),
        static_cast<float>(static_cast<double>(ry_px) * inv_s),
        static_cast<float>(static_cast<double>(rw_px) * inv_s),
        static_cast<float>(static_cast<double>(rh_px) * inv_s)
    };
}

/// Projects aligned number text (food deposit popups, HUD scores, match clock, world labels)
/// rasterized at `output_scale` back into logical canvas coordinates.
/// `align_mode`: 0 = Left, 1 = Right, 2 = Centre.
inline LogicalRectF place_aligned_text_logical(double canvas_x, double canvas_y,
                                               int32_t box_w_canvas, int32_t ink_h_canvas,
                                               int align_mode,
                                               int32_t tex_w, int32_t tex_h,
                                               int32_t box_x, int32_t box_y,
                                               int32_t box_w, int32_t box_h,
                                               double output_scale) noexcept {
    const double s = output_scale > 0.0 ? output_scale : 1.0;
    const double inv_s = 1.0 / s;
    const int32_t avail_px = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(box_w_canvas) * s)));
    const double k = (box_w > avail_px && box_w > 0)
        ? (static_cast<double>(avail_px) / static_cast<double>(box_w))
        : 1.0;
    const int32_t shown_w_px = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(box_w) * k)));
    const int32_t back_px = (align_mode == 1) ? shown_w_px : ((align_mode == 2) ? shown_w_px / 2 : 0);
    const int32_t left_px = static_cast<int32_t>(std::lround(canvas_x * s)) - back_px;
    const int32_t mid_px = static_cast<int32_t>(std::lround((canvas_y + static_cast<double>(ink_h_canvas) * 0.5) * s));
    const int32_t rx_px = left_px - static_cast<int32_t>(std::lround(static_cast<double>(box_x) * k));
    const int32_t ry_px = mid_px - box_h / 2 - box_y;
    const int32_t rw_px = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(tex_w) * k)));
    const int32_t rh_px = std::max<int32_t>(1, tex_h);
    return LogicalRectF{
        static_cast<float>(static_cast<double>(rx_px) * inv_s),
        static_cast<float>(static_cast<double>(ry_px) * inv_s),
        static_cast<float>(static_cast<double>(rw_px) * inv_s),
        static_cast<float>(static_cast<double>(rh_px) * inv_s)
    };
}

}  // namespace ants::app::floating_text
