#include "ants_app/tutorial_overlay_3d.hpp"

#include "ants_app/text_layout.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace ants::app {

namespace {

using assets::ColorRGBA;

// Translucent obsidian-glass + brushed gold / cyan / emerald palette matching Hud3D & StartMenu3D (zero 1998 sprites).
constexpr ColorRGBA kObsidianFill{10, 15, 24, 218};
constexpr ColorRGBA kObsidianDeep{7, 11, 18, 232};
constexpr ColorRGBA kObsidianHeader{15, 22, 34, 232};
constexpr ColorRGBA kGlassBorder{160, 178, 198, 72};
constexpr ColorRGBA kGlassTopGlint{255, 255, 255, 26};
constexpr ColorRGBA kGlassShadow{3, 6, 11, 165};

constexpr ColorRGBA kGoldAccent{238, 190, 86, 255};
constexpr ColorRGBA kGoldBright{252, 220, 126, 255};

constexpr ColorRGBA kEmeraldFill{24, 158, 88, 238};
constexpr ColorRGBA kEmeraldHover{34, 188, 104, 246};
constexpr ColorRGBA kEmeraldRim{112, 244, 168, 220};

constexpr ColorRGBA kCyanAccent{62, 214, 242, 255};
constexpr ColorRGBA kCyanBright{138, 238, 255, 255};
constexpr ColorRGBA kCrimsonAccent{236, 86, 86, 255};
constexpr ColorRGBA kCrimsonBg{54, 18, 22, 228};

constexpr ColorRGBA kBtnIdle{18, 26, 38, 222};
constexpr ColorRGBA kBtnHover{30, 42, 58, 238};
constexpr ColorRGBA kBtnPress{10, 15, 22, 246};

constexpr ColorRGBA kTextPrimary{242, 246, 252, 255};
constexpr ColorRGBA kTextSecondary{192, 206, 222, 238};
constexpr ColorRGBA kTextMuted{136, 152, 172, 215};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

int32_t measure_text(const IRenderer* metrics, const std::string& text, FontSize size) {
    if (metrics != nullptr) return metrics->get_text_width(text, size);
    const int32_t px = (size == FontSize::Px10) ? 6
                     : (size == FontSize::Px12) ? 7
                     : (size == FontSize::Px14) ? 8 : 10;
    return static_cast<int32_t>(text.size()) * px;
}

int32_t tight_line_h(FontSize size) noexcept {
    switch (size) {
        case FontSize::Px10: return 12;
        case FontSize::Px12: return 14;
        case FontSize::Px14: return 16;
        default:             return 14;
    }
}

void draw_glass_button(IRenderer& renderer,
                       const LayoutRect& r,
                       const std::string& label,
                       bool hovered,
                       bool pressed,
                       bool primary_emerald,
                       bool danger_crimson,
                       bool accent_gold,
                       FontSize font = FontSize::Px10,
                       bool accent_cyan = false) {
    if (r.w <= 4 || r.h <= 4) return;
    ColorRGBA bg = pressed ? kBtnPress : (hovered ? kBtnHover : kBtnIdle);
    ColorRGBA bd = pressed ? kGoldAccent : (hovered ? with_alpha(kGoldAccent, 210) : kGlassBorder);
    ColorRGBA fg = hovered ? ColorRGBA{255, 255, 255, 255} : kTextPrimary;

    if (primary_emerald) {
        bg = pressed ? ColorRGBA{16, 112, 62, 244} : (hovered ? kEmeraldHover : kEmeraldFill);
        bd = kEmeraldRim;
        fg = ColorRGBA{255, 255, 255, 255};
    } else if (danger_crimson) {
        bg = pressed ? ColorRGBA{38, 12, 16, 244} : (hovered ? ColorRGBA{82, 24, 30, 240} : kCrimsonBg);
        bd = hovered ? ColorRGBA{255, 134, 138, 236} : with_alpha(kCrimsonAccent, 175);
        fg = hovered ? ColorRGBA{255, 234, 234, 255} : ColorRGBA{248, 202, 202, 255};
    } else if (accent_cyan) {
        bg = pressed ? ColorRGBA{14, 44, 58, 244} : (hovered ? ColorRGBA{24, 68, 86, 242} : ColorRGBA{16, 48, 62, 232});
        bd = with_alpha(kCyanAccent, hovered ? uint8_t{245} : uint8_t{195});
        fg = kCyanBright;
    } else if (accent_gold) {
        bg = pressed ? ColorRGBA{46, 34, 14, 244} : (hovered ? ColorRGBA{72, 54, 22, 240} : ColorRGBA{50, 38, 16, 230});
        bd = with_alpha(kGoldAccent, hovered ? uint8_t{240} : uint8_t{190});
        fg = kGoldBright;
    }

    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, bd);
    if (!pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1,
                           ColorRGBA{255, 255, 255, primary_emerald ? uint8_t{68} : uint8_t{22}});
    }
    const int32_t max_w = std::max(6, r.w - 6);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t th = renderer.get_text_height(font);
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - th) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, fg, font, max_w);
}

void draw_dashed_rect(IRenderer& renderer, int32_t x, int32_t y, int32_t w, int32_t h, ColorRGBA col) {
    if (w <= 2 || h <= 2) return;
    constexpr int32_t kDash = 6;
    constexpr int32_t kStep = 10;
    for (int32_t dx = 0; dx < w; dx += kStep) {
        const int32_t seg = std::min(kDash, w - dx);
        renderer.fill_rect(x + dx, y, seg, 2, col);
        renderer.fill_rect(x + dx, y + h - 2, seg, 2, col);
    }
    for (int32_t dy = 0; dy < h; dy += kStep) {
        const int32_t seg = std::min(kDash, h - dy);
        renderer.fill_rect(x, y + dy, 2, seg, col);
        renderer.fill_rect(x + w - 2, y + dy, 2, seg, col);
    }
}

void draw_drag_cursor_tip(IRenderer& renderer, int32_t px, int32_t py, ColorRGBA fill, ColorRGBA border) {
    for (int32_t row = 0; row < 8; ++row) {
        const int32_t w = std::max(1, 8 - row);
        renderer.fill_rect(px + row / 2, py + row, std::min(w, 6), 1, fill);
    }
    renderer.fill_rect(px, py, 2, 8, border);
    renderer.fill_rect(px, py, 8, 2, border);
    renderer.fill_rect(px + 4, py + 4, 4, 2, border);
}

bool point_in_tri(float px, float py,
                  float ax, float ay, float bx, float by, float cx, float cy) noexcept {
    const float d1 = (px - bx) * (ay - by) - (ax - bx) * (py - by);
    const float d2 = (px - cx) * (by - cy) - (bx - cx) * (py - cy);
    const float d3 = (px - ax) * (cy - ay) - (cx - ax) * (py - ay);
    const bool has_neg = (d1 < 0.0f) || (d2 < 0.0f) || (d3 < 0.0f);
    const bool has_pos = (d1 > 0.0f) || (d2 > 0.0f) || (d3 > 0.0f);
    return !(has_neg && has_pos);
}

// Rasterizes a sharp exact-angle filled directional chevron arrowhead pointing along unit vector (ux, uy).
void draw_directional_chevron(IRenderer& renderer,
                              float cx, float cy,
                              float ux, float uy,
                              float radius,
                              ColorRGBA fill,
                              ColorRGBA outline) {
    const float perp_x = -uy;
    const float perp_y = ux;

    auto rasterize = [&](float r, ColorRGBA col) {
        const float tip_x = ux * r;
        const float tip_y = uy * r;
        const float lw_x = -ux * (r * 0.72f) + perp_x * (r * 0.78f);
        const float lw_y = -uy * (r * 0.72f) + perp_y * (r * 0.78f);
        const float rw_x = -ux * (r * 0.72f) - perp_x * (r * 0.78f);
        const float rw_y = -uy * (r * 0.72f) - perp_y * (r * 0.78f);
        const float nc_x = -ux * (r * 0.22f);
        const float nc_y = -uy * (r * 0.22f);

        const int32_t lim = static_cast<int32_t>(std::ceil(r)) + 1;
        for (int32_t dy = -lim; dy <= lim; ++dy) {
            const float fy = static_cast<float>(dy);
            int32_t span_start = lim + 2;
            for (int32_t dx = -lim; dx <= lim + 1; ++dx) {
                const float fx = static_cast<float>(dx);
                const bool inside = (dx <= lim) &&
                    (point_in_tri(fx, fy, tip_x, tip_y, lw_x, lw_y, nc_x, nc_y) ||
                     point_in_tri(fx, fy, tip_x, tip_y, nc_x, nc_y, rw_x, rw_y));
                if (inside) {
                    if (span_start > lim) span_start = dx;
                } else if (span_start <= lim) {
                    renderer.fill_rect(static_cast<int32_t>(std::lround(cx)) + span_start,
                                       static_cast<int32_t>(std::lround(cy)) + dy,
                                       dx - span_start, 1, col);
                    span_start = lim + 2;
                }
            }
        }
    };

    rasterize(radius + 1.4f, outline);
    rasterize(radius, fill);
}

bool rects_overlap(const LayoutRect& a, const LayoutRect& b) noexcept {
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0) return false;
    return a.x < b.right() && a.right() > b.x && a.y < b.bottom() && a.bottom() > b.y;
}

void render_marquee_demo(IRenderer& renderer,
                         const LayoutRect& viewport,
                         const ViewportCamera& camera,
                         const TutorialHudSnapshot& snap,
                         const LayoutRect& card_rect,
                         const LayoutRect& drawer_rect,
                         bool drawer_open,
                         float time_sec) {
    const auto& g = snap.marquee_guide;
    if (!g.active) return;

    int32_t sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    camera.world_to_screen(g.min_tile_x * 32, g.min_tile_y * 32, sx0, sy0);
    camera.world_to_screen((g.max_tile_x + 1) * 32, (g.max_tile_y + 1) * 32, sx1, sy1);
    if (sx1 < sx0) std::swap(sx0, sx1);
    if (sy1 < sy0) std::swap(sy0, sy1);

    constexpr int32_t kPad = 18;
    int32_t x0 = sx0 - kPad;
    int32_t y0 = sy0 - kPad;
    int32_t x1 = sx1 + kPad;
    int32_t y1 = sy1 + kPad;
    if (x1 - x0 < 56) {
        const int32_t cx = (x0 + x1) / 2;
        x0 = cx - 28;
        x1 = cx + 28;
    }
    if (y1 - y0 < 48) {
        const int32_t cy = (y0 + y1) / 2;
        y0 = cy - 24;
        y1 = cy + 24;
    }
    if (x1 < viewport.x + 8 || x0 > viewport.right() - 8 ||
        y1 < viewport.y + 8 || y0 > viewport.bottom() - 8) {
        return;
    }

    const float cycle = std::fmod(std::max(0.0f, time_sec), 2.4f) / 2.4f;
    float alpha = 1.0f;
    float sweep = 0.0f;
    bool release_flash = false;
    if (cycle < 0.16f) {
        alpha = std::clamp(cycle / 0.10f, 0.25f, 1.0f);
        sweep = 0.0f;
    } else if (cycle < 0.64f) {
        const float u = (cycle - 0.16f) / 0.48f;
        const float inv = 1.0f - u;
        sweep = 1.0f - inv * inv * inv;
    } else if (cycle < 0.84f) {
        sweep = 1.0f;
        release_flash = true;
    } else {
        sweep = 1.0f;
        alpha = std::clamp((1.0f - cycle) / 0.16f, 0.0f, 1.0f);
    }

    const int32_t cur_x = x0 + static_cast<int32_t>(std::lround(static_cast<float>(x1 - x0) * sweep));
    const int32_t cur_y = y0 + static_cast<int32_t>(std::lround(static_cast<float>(y1 - y0) * sweep));
    const int32_t bw = cur_x - x0;
    const int32_t bh = cur_y - y0;

    const ColorRGBA accent = release_flash ? kEmeraldRim : kGoldBright;
    const uint8_t box_a = static_cast<uint8_t>(std::clamp(std::lround(225.0f * alpha), 0l, 255l));
    const uint8_t fill_a = static_cast<uint8_t>(std::clamp(std::lround((release_flash ? 38.0f : 26.0f) * alpha), 0l, 255l));

    if (bw >= 4 && bh >= 4) {
        renderer.fill_rect(x0, y0, bw, bh, with_alpha(accent, fill_a));
        draw_dashed_rect(renderer, x0, y0, bw, bh, with_alpha(accent, box_a));
        if (release_flash) {
            const ColorRGBA c = with_alpha(kEmeraldRim, box_a);
            renderer.fill_rect(x0 - 1, y0 - 1, 8, 2, c);
            renderer.fill_rect(x0 - 1, y0 - 1, 2, 8, c);
            renderer.fill_rect(cur_x - 7, cur_y - 1, 8, 2, c);
            renderer.fill_rect(cur_x - 1, cur_y - 7, 2, 8, c);
        }
    }

    const float pulse = 0.5f + 0.5f * std::sin(time_sec * 8.0f);
    const int32_t ring_r = 4 + static_cast<int32_t>(std::lround(pulse * 2.0f));
    renderer.draw_rect(x0 - ring_r, y0 - ring_r, ring_r * 2 + 1, ring_r * 2 + 1, with_alpha(kGoldAccent, box_a));
    renderer.fill_rect(x0 - 2, y0 - 2, 5, 5, with_alpha(kGoldBright, box_a));
    draw_drag_cursor_tip(renderer, cur_x, cur_y, with_alpha(kTextPrimary, box_a), with_alpha(kObsidianDeep, box_a));

    const std::string text = release_flash ? std::string("Release!") : g.caption;
    if (!text.empty()) {
        const int32_t tw = renderer.get_text_width(text, FontSize::Px10);
        const int32_t pw = std::clamp(tw + 14, 60, 210);
        const int32_t ph = 17;
        const int32_t px = std::clamp(x0, viewport.x + 8, viewport.right() - pw - 8);
        const int32_t py = std::clamp(y0 - ph - 6, viewport.y + 8, viewport.bottom() - ph - 8);
        const LayoutRect pill{px, py, pw, ph};
        const int32_t pcx = pill.x + pill.w / 2;
        const int32_t pcy = pill.y + pill.h / 2;
        if (!card_rect.contains(pcx, pcy) && !(drawer_open && drawer_rect.contains(pcx, pcy))) {
            renderer.fill_rect(pill.x - 1, pill.y - 1, pill.w + 2, pill.h + 2,
                               with_alpha(kGlassShadow, static_cast<uint8_t>(std::lround(160.0f * alpha))));
            renderer.fill_rect(pill.x, pill.y, pill.w, pill.h, with_alpha(kObsidianDeep, box_a));
            renderer.draw_rect(pill.x, pill.y, pill.w, pill.h, with_alpha(accent, box_a));
            renderer.fill_rect(pill.x + 1, pill.y + 1, 2, pill.h - 2, with_alpha(accent, box_a));
            const int32_t ty = pill.y + (pill.h - renderer.get_text_height(FontSize::Px10)) / 2;
            renderer.draw_text_squeezed(text, pill.x + 6, ty,
                                        with_alpha(release_flash ? kEmeraldRim : kGoldBright, box_a),
                                        FontSize::Px10, pill.w - 10);
        }
    }
}

ColorRGBA beacon_color(render3d::TutorialBeaconStyle style) noexcept {
    switch (style) {
        case render3d::TutorialBeaconStyle::PrimaryGold:     return kGoldBright;
        case render3d::TutorialBeaconStyle::ChainCyan:       return kCyanAccent;
        case render3d::TutorialBeaconStyle::AlertCrimson:    return kCrimsonAccent;
        case render3d::TutorialBeaconStyle::CompleteEmerald: return kEmeraldRim;
    }
    return kGoldBright;
}

std::string header_label_for(const TutorialHudSnapshot& snap) {
    if (snap.is_sandbox) {
        if (snap.graduation_mode == TutorialGraduationMode::BasicComplete) return "Basic Complete!";
        if (snap.graduation_mode == TutorialGraduationMode::AdvancedComplete) return "Advanced Complete!";
        return snap.graduated ? std::string("Graduated - Sandbox") : std::string("Sandbox Practice");
    }
    const char* prefix = (snap.track == TutorialTrack::Advanced) ? "ADV " : "BASIC ";
    return std::string(prefix) + std::to_string(static_cast<int>(snap.track_lesson_index) + 1) + "/" +
           std::to_string(static_cast<int>(std::max<uint8_t>(1u, snap.track_lesson_count))) +
           " - " + snap.title;
}

}  // namespace

void TutorialOverlay3D::reset() noexcept {
    collapsed_ = false;
    drawer_open_ = false;
    drawer_track_ = TutorialTrack::Basic;
    pointer_captured_ = false;
    pointer_x_ = -1000;
    pointer_y_ = -1000;
    hovered_ = ControlId::None;
    pressed_ = ControlId::None;
    card_rect_ = LayoutRect{};
    drawer_rect_ = LayoutRect{};
    toast_rect_ = LayoutRect{};
    offscreen_pill_ = LayoutRect{};
    btn_practice_187_ = LayoutRect{};
    btn_continue_advanced_ = LayoutRect{};
    btn_back_to_basic_ = LayoutRect{};
    btn_restart_tutorial_ = LayoutRect{};
    drawer_tab_basic_ = LayoutRect{};
    drawer_tab_advanced_ = LayoutRect{};
    drawer_sandbox_ = LayoutRect{};
    drawer_restart_tutorial_ = LayoutRect{};
    drawer_187_ = LayoutRect{};
}

bool TutorialOverlay3D::shields_point(int32_t x, int32_t y) const noexcept {
    if (card_rect_.w > 0 && card_rect_.h > 0 && card_rect_.contains(x, y)) return true;
    if (drawer_open_ && drawer_rect_.w > 0 && drawer_rect_.h > 0 && drawer_rect_.contains(x, y)) return true;
    if (offscreen_pill_.w > 0 && offscreen_pill_.h > 0 && offscreen_pill_.contains(x, y)) return true;
    return false;
}

void TutorialOverlay3D::compute_layout(const LayoutRect& viewport,
                                       const TutorialHudSnapshot& snap,
                                       const IRenderer* metrics) {
    last_viewport_ = viewport;
    btn_lessons_ = LayoutRect{};
    btn_collapse_ = LayoutRect{};
    btn_focus_ = LayoutRect{};
    btn_restart_ = LayoutRect{};
    btn_restart_tutorial_ = LayoutRect{};
    btn_skip_ = LayoutRect{};
    btn_practice_187_ = LayoutRect{};
    btn_continue_advanced_ = LayoutRect{};
    btn_back_to_basic_ = LayoutRect{};
    btn_exit_ = LayoutRect{};
    drawer_rect_ = LayoutRect{};
    drawer_tab_basic_ = LayoutRect{};
    drawer_tab_advanced_ = LayoutRect{};
    drawer_sandbox_ = LayoutRect{};
    drawer_restart_tutorial_ = LayoutRect{};
    drawer_187_ = LayoutRect{};
    toast_rect_ = LayoutRect{};
    drawer_rows_.clear();
    drawer_row_lessons_.clear();
    wrapped_objective_.clear();
    wrapped_tip_.clear();

    if (!snap.active || viewport.w < 120 || viewport.h < 120) {
        card_rect_ = LayoutRect{};
        return;
    }

    const int32_t x = viewport.x + 8;
    const int32_t y = viewport.y + 8;

    if (collapsed_) {
        const int32_t cw = std::clamp(viewport.w / 4, 196, 224);
        const int32_t ch = 24;
        card_rect_ = LayoutRect{x, y, cw, ch};
        const int32_t bw_exp = 20;
        const int32_t bw_les = 22;
        btn_collapse_ = LayoutRect{card_rect_.right() - bw_exp - 4, y + 3, bw_exp, 18};
        btn_lessons_ = LayoutRect{btn_collapse_.x - bw_les - 3, y + 3, bw_les, 18};
    } else {
        const int32_t cw = std::clamp((viewport.w * 29) / 100, 256, 294);
        const int32_t pad = 8;
        const int32_t inner_w = cw - pad * 2;
        if (metrics != nullptr) {
            wrapped_objective_ = wrap_label_fitted(*metrics, snap.objective, inner_w, FontSize::Px12, 3);
            if (!snap.tip.empty()) {
                wrapped_tip_ = wrap_label_fitted(*metrics, snap.tip, inner_w - 10, FontSize::Px10, 2);
            }
        } else {
            if (!snap.objective.empty()) wrapped_objective_.push_back(snap.objective);
            if (!snap.tip.empty()) wrapped_tip_.push_back(snap.tip);
        }

        const bool basic_grad = snap.is_sandbox && snap.graduation_mode == TutorialGraduationMode::BasicComplete;
        const bool adv_grad = snap.is_sandbox && snap.graduation_mode == TutorialGraduationMode::AdvancedComplete;

        const int32_t header_h = 22;
        const int32_t bar_h = 6;
        const int32_t obj_h = static_cast<int32_t>(std::max<size_t>(1u, wrapped_objective_.size())) * tight_line_h(FontSize::Px12) + 4;
        const int32_t tip_h = wrapped_tip_.empty()
            ? 0
            : (static_cast<int32_t>(wrapped_tip_.size()) * tight_line_h(FontSize::Px10) + 8);
        const int32_t chip_count = static_cast<int32_t>(std::min<size_t>(snap.chips.size(), 2u));
        const int32_t chips_h = (chip_count == 0) ? 0 : (chip_count * 18 + 3);
        const int32_t cta_h = basic_grad ? 48 : (snap.is_sandbox ? 24 : 0);
        const int32_t footer_h = 24;

        const int32_t ch = std::min(viewport.h - 32,
                                    header_h + bar_h + obj_h + tip_h + chips_h + cta_h + footer_h + 4);
        card_rect_ = LayoutRect{x, y, cw, ch};

        const int32_t col_w = 18;
        const int32_t les_w = 50;
        btn_collapse_ = LayoutRect{card_rect_.right() - col_w - 5, y + 3, col_w, 16};
        btn_lessons_ = LayoutRect{btn_collapse_.x - les_w - 4, y + 3, les_w, 16};

        const int32_t fh = 19;
        const int32_t fy = card_rect_.bottom() - fh - 4;
        const int32_t gap = 4;
        if (basic_grad) {
            btn_continue_advanced_ = LayoutRect{x + pad, fy - 48, inner_w, 20};
            btn_practice_187_ = LayoutRect{x + pad, fy - 24, inner_w, 20};
            const int32_t bw_sandbox = 56;
            const int32_t bw_restart_all = 68;
            const int32_t bw_focus = 50;
            const int32_t bw_exit = std::max(40, inner_w - bw_sandbox - bw_restart_all - bw_focus - gap * 3);
            btn_restart_ = LayoutRect{x + pad, fy, bw_sandbox, fh};
            btn_restart_tutorial_ = LayoutRect{btn_restart_.right() + gap, fy, bw_restart_all, fh};
            btn_focus_ = LayoutRect{btn_restart_tutorial_.right() + gap, fy, bw_focus, fh};
            btn_exit_ = LayoutRect{btn_focus_.right() + gap, fy, bw_exit, fh};
        } else if (adv_grad) {
            btn_practice_187_ = LayoutRect{x + pad, fy - 24, inner_w, 20};
            const int32_t bw_sandbox = 56;
            const int32_t bw_basic = 56;
            const int32_t bw_restart_all = 68;
            const int32_t bw_exit = std::max(40, inner_w - bw_sandbox - bw_basic - bw_restart_all - gap * 3);
            btn_restart_ = LayoutRect{x + pad, fy, bw_sandbox, fh};
            btn_back_to_basic_ = LayoutRect{btn_restart_.right() + gap, fy, bw_basic, fh};
            btn_restart_tutorial_ = LayoutRect{btn_back_to_basic_.right() + gap, fy, bw_restart_all, fh};
            btn_exit_ = LayoutRect{btn_restart_tutorial_.right() + gap, fy, bw_exit, fh};
        } else if (snap.is_sandbox) {
            btn_practice_187_ = LayoutRect{x + pad, fy - 24, inner_w, 20};
            const int32_t bw_reset = 50;
            const int32_t bw_restart_all = 68;
            const int32_t bw_focus = 52;
            const int32_t bw_exit = std::max(40, inner_w - bw_reset - bw_restart_all - bw_focus - gap * 3);
            btn_restart_ = LayoutRect{x + pad, fy, bw_reset, fh};
            btn_restart_tutorial_ = LayoutRect{btn_restart_.right() + gap, fy, bw_restart_all, fh};
            btn_focus_ = LayoutRect{btn_restart_tutorial_.right() + gap, fy, bw_focus, fh};
            btn_exit_ = LayoutRect{btn_focus_.right() + gap, fy, bw_exit, fh};
        } else {
            const int32_t bw_focus = 52;
            const int32_t bw_restart = 54;
            const int32_t bw_skip = 52;
            const int32_t bw_exit = std::max(44, inner_w - bw_focus - bw_restart - bw_skip - gap * 3);
            btn_focus_ = LayoutRect{x + pad, fy, bw_focus, fh};
            btn_restart_ = LayoutRect{btn_focus_.right() + gap, fy, bw_restart, fh};
            btn_skip_ = LayoutRect{btn_restart_.right() + gap, fy, bw_skip, fh};
            btn_exit_ = LayoutRect{btn_skip_.right() + gap, fy, bw_exit, fh};
        }
    }

    // Two-track Jump-to-Lesson drawer right below Coach Card when open
    if (drawer_open_) {
        const auto& catalog = tutorial_lesson_catalog();
        const TutorialTrack active_tab = (drawer_track_ == TutorialTrack::Advanced)
            ? TutorialTrack::Advanced : TutorialTrack::Basic;
        for (const auto& meta : catalog) {
            if (meta.track == active_tab) {
                drawer_row_lessons_.push_back(meta.id);
            }
        }
        const int32_t dw = std::max(card_rect_.w, 256);
        const int32_t pad = 6;
        const int32_t tab_h = 20;
        const int32_t row_h = 20;
        const int32_t foot_h = 44;  // Free-Practice Sandbox row + 187 Fight CTA
        const int32_t dh = pad + tab_h + 5 + static_cast<int32_t>(drawer_row_lessons_.size()) * row_h + 5 + foot_h + pad;
        const int32_t dy = std::min(card_rect_.bottom() + 4, std::max(viewport.y + 8, viewport.bottom() - dh - 8));
        drawer_rect_ = LayoutRect{card_rect_.x, dy, dw, dh};

        const int32_t tab_gap = 4;
        const int32_t tab_w = (dw - pad * 2 - tab_gap) / 2;
        drawer_tab_basic_ = LayoutRect{drawer_rect_.x + pad, drawer_rect_.y + pad, tab_w, tab_h};
        drawer_tab_advanced_ = LayoutRect{drawer_tab_basic_.right() + tab_gap, drawer_rect_.y + pad,
                                          dw - pad * 2 - tab_w - tab_gap, tab_h};

        const int32_t rows_y = drawer_tab_basic_.bottom() + 5;
        drawer_rows_.reserve(drawer_row_lessons_.size());
        for (size_t i = 0; i < drawer_row_lessons_.size(); ++i) {
            drawer_rows_.push_back(LayoutRect{drawer_rect_.x + pad, rows_y + static_cast<int32_t>(i) * row_h,
                                              dw - pad * 2, row_h - 2});
        }
        const int32_t foot_y = rows_y + static_cast<int32_t>(drawer_row_lessons_.size()) * row_h + 5;
        const int32_t foot_w = dw - pad * 2;
        const int32_t foot_gap = 4;
        const int32_t sb_w = (foot_w - foot_gap) * 44 / 100;
        drawer_sandbox_ = LayoutRect{drawer_rect_.x + pad, foot_y, sb_w, 19};
        drawer_restart_tutorial_ = LayoutRect{drawer_sandbox_.right() + foot_gap, foot_y, foot_w - sb_w - foot_gap, 19};
        drawer_187_ = LayoutRect{drawer_rect_.x + pad, foot_y + 23, foot_w, 20};
    }

    // Slim transient feedback toast pill right below Coach Card (or below drawer when open)
    if (snap.toast_alpha > 0.02f && !snap.toast_text.empty()) {
        const int32_t ty = (drawer_open_ ? drawer_rect_.bottom() : card_rect_.bottom()) + 4;
        const int32_t tw = std::clamp(measure_text(metrics, snap.toast_text, FontSize::Px10) + 22, 160, std::max(card_rect_.w, 294));
        const int32_t th = 22;
        if (ty + th < viewport.bottom() - 10) {
            toast_rect_ = LayoutRect{card_rect_.x, ty, tw, th};
        }
    }
}

TutorialOverlay3D::ControlId TutorialOverlay3D::hit_test(int32_t x, int32_t y, const TutorialHudSnapshot& snap) const noexcept {
    if (!snap.active) return ControlId::None;
    if (drawer_open_ && drawer_rect_.contains(x, y)) {
        if (drawer_tab_basic_.contains(x, y)) return ControlId::DrawerTabBasic;
        if (drawer_tab_advanced_.contains(x, y)) return ControlId::DrawerTabAdvanced;
        if (drawer_sandbox_.contains(x, y)) return ControlId::DrawerSandbox;
        if (drawer_restart_tutorial_.contains(x, y)) return ControlId::DrawerRestartTutorial;
        if (drawer_187_.contains(x, y)) return ControlId::DrawerPractice187;
        for (size_t i = 0; i < drawer_rows_.size(); ++i) {
            if (drawer_rows_[i].contains(x, y)) {
                return static_cast<ControlId>(static_cast<uint8_t>(ControlId::DrawerRowBase) + static_cast<uint8_t>(i));
            }
        }
        return ControlId::None;
    }
    if (btn_collapse_.w > 0 && btn_collapse_.contains(x, y)) return ControlId::CollapseToggle;
    if (btn_lessons_.w > 0 && btn_lessons_.contains(x, y)) return ControlId::LessonsToggle;
    if (btn_continue_advanced_.w > 0 && btn_continue_advanced_.contains(x, y)) return ControlId::ContinueAdvanced;
    if (btn_practice_187_.w > 0 && btn_practice_187_.contains(x, y)) return ControlId::StartPractice187;
    if (btn_back_to_basic_.w > 0 && btn_back_to_basic_.contains(x, y)) return ControlId::BackToBasic;
    if (btn_focus_.w > 0 && btn_focus_.contains(x, y)) return ControlId::Focus;
    if (btn_restart_.w > 0 && btn_restart_.contains(x, y)) {
        return snap.is_sandbox ? ControlId::ResetSandbox : ControlId::Restart;
    }
    if (btn_restart_tutorial_.w > 0 && btn_restart_tutorial_.contains(x, y)) return ControlId::RestartTutorial;
    if (btn_skip_.w > 0 && btn_skip_.contains(x, y)) return ControlId::Skip;
    if (btn_exit_.w > 0 && btn_exit_.contains(x, y)) return ControlId::ExitTutorial;
    if (offscreen_pill_.w > 0 && offscreen_pill_.contains(x, y)) return ControlId::OffscreenArrow;
    return ControlId::None;
}

bool TutorialOverlay3D::on_mouse_move(int32_t x, int32_t y, const TutorialHudSnapshot& snap) noexcept {
    pointer_x_ = x;
    pointer_y_ = y;
    hovered_ = hit_test(x, y, snap);
    return shields_point(x, y);
}

bool TutorialOverlay3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, const TutorialHudSnapshot& snap) noexcept {
    pointer_x_ = x;
    pointer_y_ = y;
    pointer_captured_ = false;
    if (!snap.active) return false;
    if (drawer_open_ && !drawer_rect_.contains(x, y) && !card_rect_.contains(x, y)) {
        drawer_open_ = false;
        pressed_ = ControlId::None;
        pointer_captured_ = true;
        return true;
    }
    if (!shields_point(x, y)) {
        pressed_ = ControlId::None;
        return false;
    }
    pointer_captured_ = true;
    if (button == SDL_BUTTON_LEFT) {
        hovered_ = hit_test(x, y, snap);
        pressed_ = hovered_;
    }
    return true;
}

TutorialOverlayAction TutorialOverlay3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, const TutorialHudSnapshot& snap) noexcept {
    TutorialOverlayAction out{};
    pointer_x_ = x;
    pointer_y_ = y;
    const ControlId was = pressed_;
    pressed_ = ControlId::None;
    pointer_captured_ = false;
    if (!snap.active || button != SDL_BUTTON_LEFT) return out;
    hovered_ = hit_test(x, y, snap);
    if (was == ControlId::None || was != hovered_) return out;

    if (static_cast<uint8_t>(was) >= static_cast<uint8_t>(ControlId::DrawerRowBase)) {
        const size_t idx = static_cast<size_t>(static_cast<uint8_t>(was) - static_cast<uint8_t>(ControlId::DrawerRowBase));
        if (idx < drawer_row_lessons_.size()) {
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::JumpToLesson;
            out.target_lesson = drawer_row_lessons_[idx];
        }
        return out;
    }

    switch (was) {
        case ControlId::LessonsToggle:
            drawer_open_ = !drawer_open_;
            if (drawer_open_) {
                if (snap.track == TutorialTrack::Advanced) drawer_track_ = TutorialTrack::Advanced;
                else if (snap.track == TutorialTrack::Basic) drawer_track_ = TutorialTrack::Basic;
            }
            compute_layout(last_viewport_, snap, nullptr);
            break;
        case ControlId::DrawerTabBasic:
            drawer_track_ = TutorialTrack::Basic;
            compute_layout(last_viewport_, snap, nullptr);
            break;
        case ControlId::DrawerTabAdvanced:
            drawer_track_ = TutorialTrack::Advanced;
            compute_layout(last_viewport_, snap, nullptr);
            break;
        case ControlId::DrawerSandbox:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::JumpToLesson;
            out.target_lesson = TutorialLessonId::GraduationSandbox;
            break;
        case ControlId::DrawerPractice187:
        case ControlId::StartPractice187:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::StartPractice187;
            break;
        case ControlId::ContinueAdvanced:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::JumpToLesson;
            out.target_lesson = TutorialLessonId::AdvWalkOverPowerUp;
            break;
        case ControlId::BackToBasic:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::JumpToLesson;
            out.target_lesson = TutorialLessonId::SelectAndMove;
            break;
        case ControlId::CollapseToggle:
            collapsed_ = !collapsed_;
            if (collapsed_) drawer_open_ = false;
            compute_layout(last_viewport_, snap, nullptr);
            break;
        case ControlId::Focus:
        case ControlId::OffscreenArrow:
            out.kind = TutorialOverlayActionKind::FocusCamera;
            break;
        case ControlId::Restart:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::RestartLesson;
            break;
        case ControlId::RestartTutorial:
        case ControlId::DrawerRestartTutorial:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::RestartTutorial;
            break;
        case ControlId::Skip:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::SkipLesson;
            break;
        case ControlId::ResetSandbox:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::ResetSandbox;
            break;
        case ControlId::ExitTutorial:
            drawer_open_ = false;
            out.kind = TutorialOverlayActionKind::ExitTutorial;
            break;
        default:
            break;
    }
    return out;
}

bool TutorialOverlay3D::on_escape() noexcept {
    if (drawer_open_) {
        drawer_open_ = false;
        pressed_ = ControlId::None;
        pointer_captured_ = false;
        return true;
    }
    return false;
}

void TutorialOverlay3D::render_world_callouts(IRenderer& renderer,
                                              const LayoutRect& viewport,
                                              const ViewportCamera& camera,
                                              const TutorialHudSnapshot& snap,
                                              float time_sec) {
    offscreen_pill_ = LayoutRect{};
    const float bob = std::sin(time_sec * 3.8f) * 2.5f;

    for (const auto& b : snap.beacons) {
        if (b.label.empty() && b.step_number == 0u) continue;
        const int32_t wx = static_cast<int32_t>(std::lround(b.tile_x * 32.0f));
        const int32_t wy = static_cast<int32_t>(std::lround(b.tile_y * 32.0f));
        int32_t sx = 0, sy = 0;
        camera.world_to_screen(wx, wy, sx, sy);
        if (sx < viewport.x + 12 || sx > viewport.right() - 12 ||
            sy < viewport.y + 24 || sy > viewport.bottom() - 12) {
            continue;
        }
        std::string text;
        if (b.step_number > 0u) {
            text = std::to_string(static_cast<int>(b.step_number));
            if (!b.label.empty()) text += " - " + b.label;
        } else {
            text = b.label;
        }
        const int32_t tw = renderer.get_text_width(text, FontSize::Px10);
        const int32_t pw = std::clamp(tw + 12, 22, 136);
        const int32_t ph = 16;
        const int32_t px = std::clamp(sx - pw / 2, viewport.x + 6, viewport.right() - pw - 6);
        const int32_t py = std::clamp(sy - 28 + static_cast<int32_t>(std::lround(bob)), viewport.y + 6, viewport.bottom() - ph - 6);
        const LayoutRect pill{px, py, pw, ph};
        if (card_rect_.contains(pill.x + pill.w / 2, pill.y + pill.h / 2) ||
            (drawer_open_ && drawer_rect_.contains(pill.x + pill.w / 2, pill.y + pill.h / 2))) {
            continue;
        }
        const ColorRGBA col = beacon_color(b.style);
        renderer.fill_rect(pill.x - 1, pill.y - 1, pill.w + 2, pill.h + 2, kGlassShadow);
        renderer.fill_rect(pill.x, pill.y, pill.w, pill.h, kObsidianDeep);
        renderer.draw_rect(pill.x, pill.y, pill.w, pill.h, with_alpha(col, 205));
        renderer.fill_rect(pill.x + 1, pill.y + 1, 2, pill.h - 2, col);
        const int32_t ty = pill.y + (pill.h - renderer.get_text_height(FontSize::Px10)) / 2;
        renderer.draw_text_squeezed(text, pill.x + 6, ty, kTextPrimary, FontSize::Px10, pill.w - 9);
    }

    if (!snap.has_primary_beacon) return;
    const int32_t pwx = static_cast<int32_t>(std::lround(snap.primary_beacon_tx * 32.0f));
    const int32_t pwy = static_cast<int32_t>(std::lround(snap.primary_beacon_ty * 32.0f));
    int32_t psx = 0, psy = 0;
    camera.world_to_screen(pwx, pwy, psx, psy);
    if (psx >= viewport.x + 14 && psx <= viewport.right() - 14 &&
        psy >= viewport.y + 14 && psy <= viewport.bottom() - 14) {
        return;
    }

    const float cx = static_cast<float>(viewport.x + viewport.w / 2);
    const float cy = static_cast<float>(viewport.y + viewport.h / 2);
    const float dx = static_cast<float>(psx) - cx;
    const float dy = static_cast<float>(psy) - cy;
    const float len = std::max(1.0f, std::hypot(dx, dy));
    const float ux = dx / len;
    const float uy = dy / len;

    const std::string lbl = !snap.primary_beacon_label.empty()
        ? snap.primary_beacon_label
        : (!snap.title.empty() ? snap.title : std::string("Objective"));
    constexpr int32_t kBadgeSize = 26;
    const int32_t text_w = renderer.get_text_width(lbl, FontSize::Px12);
    const int32_t pw = std::clamp(kBadgeSize + text_w + 18, 108, 206);
    const int32_t ph = 28;
    const float half_w = std::max(44.0f, static_cast<float>(viewport.w) * 0.5f - static_cast<float>(pw) * 0.5f - 18.0f);
    const float half_h = std::max(44.0f, static_cast<float>(viewport.h) * 0.5f - static_cast<float>(ph) * 0.5f - 40.0f);
    const float tx_scale = (std::abs(ux) > 1e-4f) ? (half_w / std::abs(ux)) : 1e6f;
    const float ty_scale = (std::abs(uy) > 1e-4f) ? (half_h / std::abs(uy)) : 1e6f;
    const float t = std::min(tx_scale, ty_scale);
    int32_t ax = std::clamp(static_cast<int32_t>(std::lround(cx + ux * t)) - pw / 2,
                            viewport.x + 12, viewport.right() - pw - 12);
    int32_t ay = std::clamp(static_cast<int32_t>(std::lround(cy + uy * t)) - ph / 2,
                            viewport.y + 38, viewport.bottom() - ph - 20);
    offscreen_pill_ = LayoutRect{ax, ay, pw, ph};

    // Keep the off-screen guide arrow cleanly out from under the Coach Card & open drawer.
    LayoutRect blocker = card_rect_;
    if (drawer_open_ && drawer_rect_.w > 0 && drawer_rect_.h > 0) {
        const int32_t bx0 = std::min(blocker.x, drawer_rect_.x);
        const int32_t by0 = std::min(blocker.y, drawer_rect_.y);
        const int32_t bx1 = std::max(blocker.right(), drawer_rect_.right());
        const int32_t by1 = std::max(blocker.bottom(), drawer_rect_.bottom());
        blocker = LayoutRect{bx0, by0, bx1 - bx0, by1 - by0};
    }
    if (rects_overlap(offscreen_pill_, blocker)) {
        if (std::abs(uy) >= std::abs(ux) && blocker.right() + 10 + pw <= viewport.right() - 12) {
            offscreen_pill_.x = blocker.right() + 10;
        } else if (blocker.bottom() + 10 + ph <= viewport.bottom() - 20) {
            offscreen_pill_.y = blocker.bottom() + 10;
        } else if (blocker.right() + 10 + pw <= viewport.right() - 12) {
            offscreen_pill_.x = blocker.right() + 10;
        }
    }

    const bool is_adv = (snap.track == TutorialTrack::Advanced);
    const bool hov = (hovered_ == ControlId::OffscreenArrow);
    const bool prs = (pressed_ == ControlId::OffscreenArrow);
    const ColorRGBA accent = is_adv ? kCyanAccent : kGoldAccent;
    const ColorRGBA bright = is_adv ? kCyanBright : kGoldBright;
    const float pulse = 0.5f + 0.5f * std::sin(time_sec * 5.2f);
    const float nudge = std::sin(time_sec * 5.6f) * 3.0f;
    const uint8_t halo_a = static_cast<uint8_t>(std::clamp(std::lround(45.0f + pulse * 95.0f), 0l, 255l));

    // Pulsing outer glow halo + obsidian-glass directional pill
    renderer.draw_rect(offscreen_pill_.x - 3, offscreen_pill_.y - 3,
                       offscreen_pill_.w + 6, offscreen_pill_.h + 6, with_alpha(accent, halo_a));
    renderer.fill_rect(offscreen_pill_.x - 1, offscreen_pill_.y - 1,
                       offscreen_pill_.w + 2, offscreen_pill_.h + 2, kGlassShadow);
    const ColorRGBA pill_bg = prs ? kBtnPress : (hov ? ColorRGBA{26, 36, 52, 244} : kObsidianDeep);
    renderer.fill_rect(offscreen_pill_.x, offscreen_pill_.y, offscreen_pill_.w, offscreen_pill_.h, pill_bg);
    renderer.draw_rect(offscreen_pill_.x, offscreen_pill_.y, offscreen_pill_.w, offscreen_pill_.h,
                       with_alpha(hov ? bright : accent, 235));
    renderer.fill_rect(offscreen_pill_.x + 1, offscreen_pill_.y + 1, offscreen_pill_.w - 2, 1,
                       ColorRGBA{255, 255, 255, 42});

    // Place directional chevron badge on the outward-facing side of the pill!
    const bool arrow_left = (ux < 0.0f);
    const int32_t badge_x = arrow_left
        ? (offscreen_pill_.x + 1)
        : (offscreen_pill_.right() - kBadgeSize - 1);
    const LayoutRect badge{badge_x, offscreen_pill_.y + 1, kBadgeSize, offscreen_pill_.h - 2};
    const ColorRGBA badge_bg = is_adv ? ColorRGBA{16, 56, 72, 238} : ColorRGBA{64, 46, 16, 238};
    renderer.fill_rect(badge.x, badge.y, badge.w, badge.h, badge_bg);
    renderer.draw_rect(badge.x, badge.y, badge.w, badge.h, with_alpha(accent, 185));

    const float arrow_cx = static_cast<float>(badge.x) + static_cast<float>(badge.w) * 0.5f + ux * nudge;
    const float arrow_cy = static_cast<float>(badge.y) + static_cast<float>(badge.h) * 0.5f + uy * nudge;
    draw_directional_chevron(renderer, arrow_cx, arrow_cy, ux, uy, 7.6f, bright, kObsidianDeep);

    const int32_t text_x = arrow_left ? (badge.right() + 7) : (offscreen_pill_.x + 8);
    const int32_t text_max_w = std::max(24, offscreen_pill_.w - kBadgeSize - 15);
    const int32_t text_y = offscreen_pill_.y + (offscreen_pill_.h - renderer.get_text_height(FontSize::Px12)) / 2;
    renderer.draw_text_squeezed(lbl, text_x, text_y, hov ? ColorRGBA{255, 255, 255, 255} : bright,
                                FontSize::Px12, text_max_w);
}

void TutorialOverlay3D::render(IRenderer& renderer,
                               const LayoutRect& viewport,
                               const ViewportCamera& camera,
                               const TutorialHudSnapshot& snap,
                               float time_sec) {
    if (!snap.active) {
        card_rect_ = LayoutRect{};
        drawer_rect_ = LayoutRect{};
        offscreen_pill_ = LayoutRect{};
        return;
    }

    compute_layout(viewport, snap, &renderer);
    render_marquee_demo(renderer, viewport, camera, snap, card_rect_, drawer_rect_, drawer_open_, time_sec);
    render_world_callouts(renderer, viewport, camera, snap, time_sec);

    if (card_rect_.w <= 0 || card_rect_.h <= 0) return;

    const bool is_adv = (snap.track == TutorialTrack::Advanced);
    const ColorRGBA trim = (snap.celebrating || snap.is_sandbox)
        ? kEmeraldRim
        : (is_adv ? kCyanAccent : kGoldAccent);
    const ColorRGBA title_col = snap.is_sandbox ? kEmeraldRim : (is_adv ? kCyanBright : kGoldBright);

    renderer.fill_rect(card_rect_.x - 2, card_rect_.y - 1, card_rect_.w + 4, card_rect_.h + 4, kGlassShadow);
    renderer.fill_rect(card_rect_.x, card_rect_.y, card_rect_.w, card_rect_.h, kObsidianFill);
    renderer.draw_rect(card_rect_.x, card_rect_.y, card_rect_.w, card_rect_.h, with_alpha(trim, 195));
    renderer.fill_rect(card_rect_.x + 1, card_rect_.y + 1, card_rect_.w - 2, 1, kGlassTopGlint);

    const std::string hdr = header_label_for(snap);

    if (collapsed_) {
        renderer.fill_rect(card_rect_.x + 1, card_rect_.y + 1, 2, card_rect_.h - 2, trim);
        const int32_t right_lim = btn_lessons_.x - 5;
        const int32_t ty = card_rect_.y + (card_rect_.h - renderer.get_text_height(FontSize::Px10)) / 2;
        renderer.draw_text_squeezed(hdr, card_rect_.x + 7, ty, title_col,
                                    FontSize::Px10, std::max(28, right_lim - card_rect_.x - 7));
        draw_glass_button(renderer, btn_lessons_, drawer_open_ ? "^" : "v",
                          hovered_ == ControlId::LessonsToggle, pressed_ == ControlId::LessonsToggle,
                          false, false, drawer_open_ && !is_adv, FontSize::Px10, drawer_open_ && is_adv);
        draw_glass_button(renderer, btn_collapse_, "+",
                          hovered_ == ControlId::CollapseToggle, pressed_ == ControlId::CollapseToggle,
                          false, false, !is_adv, FontSize::Px10, is_adv);
    } else {
        const int32_t pad = 8;
        const int32_t inner_w = card_rect_.w - pad * 2;

        renderer.fill_rect(card_rect_.x + 1, card_rect_.y + 1, card_rect_.w - 2, 21, kObsidianHeader);
        renderer.draw_gradient_h(card_rect_.x + 1, card_rect_.y + 1, 118, 21, with_alpha(trim, 26), false);
        renderer.fill_rect(card_rect_.x + 1, card_rect_.y + 1, card_rect_.w - 2, 1, trim);

        int32_t hdr_right = btn_lessons_.x - 5;
        if (!snap.is_sandbox) {
            const std::string step_s = std::to_string(static_cast<int>(snap.step_index) + 1) + "/" +
                                       std::to_string(static_cast<int>(std::max<uint8_t>(1u, snap.step_count)));
            const int32_t sw = std::min(28, renderer.get_text_width(step_s, FontSize::Px10));
            const int32_t sy = card_rect_.y + (22 - renderer.get_text_height(FontSize::Px10)) / 2;
            renderer.draw_text_squeezed(step_s, hdr_right - sw, sy, kTextMuted, FontSize::Px10, 28);
            hdr_right -= (sw + 6);
        }
        const int32_t hy = card_rect_.y + (22 - renderer.get_text_height(FontSize::Px12)) / 2;
        renderer.draw_text_squeezed(hdr, card_rect_.x + pad, hy, title_col,
                                    FontSize::Px12, std::max(40, hdr_right - card_rect_.x - pad));

        draw_glass_button(renderer, btn_lessons_, drawer_open_ ? "List ^" : "List v",
                          hovered_ == ControlId::LessonsToggle, pressed_ == ControlId::LessonsToggle,
                          false, false, drawer_open_ && !is_adv, FontSize::Px10, drawer_open_ && is_adv);
        draw_glass_button(renderer, btn_collapse_, "-",
                          hovered_ == ControlId::CollapseToggle, pressed_ == ControlId::CollapseToggle,
                          false, false, false);

        // Track-scoped 3 px segmented progress bar directly under header
        int32_t cy = card_rect_.y + 23;
        const int32_t pip_base = is_adv ? static_cast<int32_t>(kAdvancedFirstIndex) : 0;
        const int32_t pip_count = is_adv ? static_cast<int32_t>(kAdvancedLessonCount) : static_cast<int32_t>(kBasicLessonCount);
        const int32_t pip_gap = 3;
        const int32_t pip_w = std::max(6, (inner_w - pip_gap * (pip_count - 1)) / pip_count);
        for (int32_t i = 0; i < pip_count; ++i) {
            const bool done = (snap.completed_mask & (1u << static_cast<unsigned>(pip_base + i))) != 0u;
            const bool cur = (!snap.is_sandbox && static_cast<int32_t>(snap.track_lesson_index) == i);
            const ColorRGBA col = done ? kEmeraldFill : (cur ? trim : ColorRGBA{38, 50, 66, 185});
            const int32_t px = card_rect_.x + pad + i * (pip_w + pip_gap);
            renderer.fill_rect(px, cy, pip_w, 3, col);
        }
        cy += 6;

        for (const std::string& line : wrapped_objective_) {
            renderer.draw_text_squeezed(line, card_rect_.x + pad, cy, kTextPrimary, FontSize::Px12, inner_w);
            cy += tight_line_h(FontSize::Px12);
        }
        cy += 3;

        if (!wrapped_tip_.empty()) {
            const int32_t th = static_cast<int32_t>(wrapped_tip_.size()) * tight_line_h(FontSize::Px10) + 5;
            const ColorRGBA tip_bg = is_adv ? ColorRGBA{14, 28, 36, 208} : ColorRGBA{28, 24, 14, 200};
            const ColorRGBA tip_bar = is_adv ? kCyanAccent : kGoldAccent;
            const ColorRGBA tip_fg = is_adv ? kCyanBright : kGoldBright;
            renderer.fill_rect(card_rect_.x + pad, cy, inner_w, th, tip_bg);
            renderer.fill_rect(card_rect_.x + pad, cy, 2, th, tip_bar);
            int32_t ty = cy + 2;
            for (const std::string& line : wrapped_tip_) {
                renderer.draw_text_squeezed(line, card_rect_.x + pad + 6, ty, tip_fg, FontSize::Px10, inner_w - 10);
                ty += tight_line_h(FontSize::Px10);
            }
            cy += th + 3;
        }

        const size_t max_chips = std::min<size_t>(snap.chips.size(), 2u);
        for (size_t i = 0; i < max_chips; ++i) {
            const auto& chip = snap.chips[i];
            const int32_t kw = std::clamp(renderer.get_text_width(chip.key_badge, FontSize::Px10) + 10, 38, 134);
            const LayoutRect kr{card_rect_.x + pad, cy, kw, 15};
            renderer.fill_rect(kr.x, kr.y, kr.w, kr.h, ColorRGBA{22, 32, 46, 236});
            renderer.draw_rect(kr.x, kr.y, kr.w, kr.h, with_alpha(trim, 165));
            const int32_t ktw = std::min(kr.w - 6, renderer.get_text_width(chip.key_badge, FontSize::Px10));
            const int32_t kty = kr.y + (kr.h - renderer.get_text_height(FontSize::Px10)) / 2;
            renderer.draw_text_squeezed(chip.key_badge, kr.x + (kr.w - ktw) / 2, kty, title_col, FontSize::Px10, kr.w - 6);
            const int32_t ax = kr.right() + 6;
            const int32_t aw = std::max(20, card_rect_.right() - pad - ax);
            renderer.draw_text_squeezed(chip.action_text, ax, kty, kTextSecondary, FontSize::Px10, aw);
            cy += 18;
        }

        const bool basic_grad = snap.is_sandbox && snap.graduation_mode == TutorialGraduationMode::BasicComplete;
        const bool adv_grad = snap.is_sandbox && snap.graduation_mode == TutorialGraduationMode::AdvancedComplete;
        if (basic_grad) {
            draw_glass_button(renderer, btn_continue_advanced_, "Continue to Advanced Tech",
                              hovered_ == ControlId::ContinueAdvanced, pressed_ == ControlId::ContinueAdvanced,
                              true, false, false, FontSize::Px10);
            draw_glass_button(renderer, btn_practice_187_, "187 Fight vs Easy Bots",
                              hovered_ == ControlId::StartPractice187, pressed_ == ControlId::StartPractice187,
                              false, false, true, FontSize::Px10);
            renderer.fill_rect(card_rect_.x + pad, btn_restart_.y - 3, inner_w, 1, ColorRGBA{160, 178, 198, 42});
            draw_glass_button(renderer, btn_restart_, "Sandbox",
                              hovered_ == ControlId::ResetSandbox, pressed_ == ControlId::ResetSandbox, false, false, false);
            draw_glass_button(renderer, btn_restart_tutorial_, "Restart All",
                              hovered_ == ControlId::RestartTutorial, pressed_ == ControlId::RestartTutorial, false, false, true);
            draw_glass_button(renderer, btn_focus_, "Center",
                              hovered_ == ControlId::Focus, pressed_ == ControlId::Focus, false, false, false);
            draw_glass_button(renderer, btn_exit_, "Exit",
                              hovered_ == ControlId::ExitTutorial, pressed_ == ControlId::ExitTutorial, false, true, false);
        } else if (adv_grad) {
            draw_glass_button(renderer, btn_practice_187_, "187 Fight vs Easy Bots",
                              hovered_ == ControlId::StartPractice187, pressed_ == ControlId::StartPractice187,
                              true, false, false, FontSize::Px10);
            renderer.fill_rect(card_rect_.x + pad, btn_restart_.y - 3, inner_w, 1, ColorRGBA{160, 178, 198, 42});
            draw_glass_button(renderer, btn_restart_, "Sandbox",
                              hovered_ == ControlId::ResetSandbox, pressed_ == ControlId::ResetSandbox, false, false, false);
            draw_glass_button(renderer, btn_back_to_basic_, "Basic",
                              hovered_ == ControlId::BackToBasic, pressed_ == ControlId::BackToBasic, false, false, false);
            draw_glass_button(renderer, btn_restart_tutorial_, "Restart All",
                              hovered_ == ControlId::RestartTutorial, pressed_ == ControlId::RestartTutorial, false, false, true);
            draw_glass_button(renderer, btn_exit_, "Exit",
                              hovered_ == ControlId::ExitTutorial, pressed_ == ControlId::ExitTutorial, false, true, false);
        } else if (snap.is_sandbox) {
            draw_glass_button(renderer, btn_practice_187_, "187 Fight vs Easy Bots",
                              hovered_ == ControlId::StartPractice187, pressed_ == ControlId::StartPractice187,
                              true, false, false, FontSize::Px10);
            renderer.fill_rect(card_rect_.x + pad, btn_restart_.y - 3, inner_w, 1, ColorRGBA{160, 178, 198, 42});
            draw_glass_button(renderer, btn_restart_, "Reset",
                              hovered_ == ControlId::ResetSandbox, pressed_ == ControlId::ResetSandbox, false, false, false);
            draw_glass_button(renderer, btn_restart_tutorial_, "Restart All",
                              hovered_ == ControlId::RestartTutorial, pressed_ == ControlId::RestartTutorial, false, false, true);
            draw_glass_button(renderer, btn_focus_, "Center",
                              hovered_ == ControlId::Focus, pressed_ == ControlId::Focus, false, false, false);
            draw_glass_button(renderer, btn_exit_, "Exit",
                              hovered_ == ControlId::ExitTutorial, pressed_ == ControlId::ExitTutorial, false, true, false);
        } else {
            renderer.fill_rect(card_rect_.x + pad, btn_focus_.y - 3, inner_w, 1, ColorRGBA{160, 178, 198, 42});
            draw_glass_button(renderer, btn_focus_, "Focus",
                              hovered_ == ControlId::Focus, pressed_ == ControlId::Focus, false, false, !is_adv, FontSize::Px10, is_adv);
            draw_glass_button(renderer, btn_restart_, "Reset",
                              hovered_ == ControlId::Restart, pressed_ == ControlId::Restart, false, false, false);
            draw_glass_button(renderer, btn_skip_, snap.celebrating ? "Next >" : "Skip",
                              hovered_ == ControlId::Skip, pressed_ == ControlId::Skip, snap.celebrating, false, false);
            draw_glass_button(renderer, btn_exit_, "Exit",
                              hovered_ == ControlId::ExitTutorial, pressed_ == ControlId::ExitTutorial, false, true, false);
        }
    }

    // 2. Two-Track Jump-to-Lesson Drawer (Basic (8) | Advanced (7) tabs + Sandbox / Restart / 187 Practice)
    if (drawer_open_ && drawer_rect_.w > 0 && drawer_rect_.h > 0) {
        const bool adv_tab = (drawer_track_ == TutorialTrack::Advanced);
        const ColorRGBA drawer_accent = adv_tab ? kCyanAccent : kGoldAccent;
        renderer.fill_rect(drawer_rect_.x - 2, drawer_rect_.y - 1, drawer_rect_.w + 4, drawer_rect_.h + 4, kGlassShadow);
        renderer.fill_rect(drawer_rect_.x, drawer_rect_.y, drawer_rect_.w, drawer_rect_.h, kObsidianDeep);
        renderer.draw_rect(drawer_rect_.x, drawer_rect_.y, drawer_rect_.w, drawer_rect_.h, with_alpha(drawer_accent, 185));

        draw_glass_button(renderer, drawer_tab_basic_, "Basic (8)",
                          hovered_ == ControlId::DrawerTabBasic, pressed_ == ControlId::DrawerTabBasic,
                          false, false, !adv_tab, FontSize::Px10, false);
        draw_glass_button(renderer, drawer_tab_advanced_, "Advanced (7)",
                          hovered_ == ControlId::DrawerTabAdvanced, pressed_ == ControlId::DrawerTabAdvanced,
                          false, false, false, FontSize::Px10, adv_tab);

        const auto& catalog = tutorial_lesson_catalog();
        for (size_t i = 0; i < drawer_row_lessons_.size() && i < drawer_rows_.size(); ++i) {
            const LayoutRect& rr = drawer_rows_[i];
            const TutorialLessonId lid = drawer_row_lessons_[i];
            const uint8_t lidx = static_cast<uint8_t>(lid);
            const ControlId cid = static_cast<ControlId>(static_cast<uint8_t>(ControlId::DrawerRowBase) + static_cast<uint8_t>(i));
            const bool active_row = (snap.lesson == lid);
            const bool done = (snap.completed_mask & (1u << static_cast<unsigned>(lidx))) != 0u;
            const bool hov = (hovered_ == cid);
            const bool prs = (pressed_ == cid);
            if (active_row || hov || prs) {
                const ColorRGBA rbg = prs ? kBtnPress : (active_row ? ColorRGBA{36, 44, 58, 240} : kBtnHover);
                renderer.fill_rect(rr.x, rr.y, rr.w, rr.h, rbg);
                if (active_row) renderer.fill_rect(rr.x, rr.y, 2, rr.h, drawer_accent);
            }
            const ColorRGBA dot_col = done ? kEmeraldRim : (active_row ? drawer_accent : ColorRGBA{90, 106, 126, 190});
            renderer.fill_rect(rr.x + 7, rr.y + rr.h / 2 - 2, 5, 5, dot_col);
            const int32_t ty = rr.y + (rr.h - renderer.get_text_height(FontSize::Px10)) / 2;
            const ColorRGBA txt_col = active_row ? (adv_tab ? kCyanBright : kGoldBright)
                                                 : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
            renderer.draw_text_squeezed(catalog[lidx].short_title, rr.x + 17, ty, txt_col, FontSize::Px10, rr.w - 22);
        }

        // Bottom Sandbox + Restart Tutorial + 187 Practice quick actions
        renderer.fill_rect(drawer_rect_.x + 6, drawer_sandbox_.y - 3, drawer_rect_.w - 12, 1, ColorRGBA{160, 178, 198, 42});
        draw_glass_button(renderer, drawer_sandbox_, "Sandbox",
                          hovered_ == ControlId::DrawerSandbox, pressed_ == ControlId::DrawerSandbox,
                          false, false, snap.is_sandbox, FontSize::Px10);
        draw_glass_button(renderer, drawer_restart_tutorial_, "Restart Tutorial",
                          hovered_ == ControlId::DrawerRestartTutorial, pressed_ == ControlId::DrawerRestartTutorial,
                          false, false, false, FontSize::Px10);
        draw_glass_button(renderer, drawer_187_, "187 Fight vs Easy Bots",
                          hovered_ == ControlId::DrawerPractice187, pressed_ == ControlId::DrawerPractice187,
                          true, false, false, FontSize::Px10);
    }

    // 3. Slim transient feedback toast pill below card
    if (toast_rect_.w > 0 && toast_rect_.h > 0 && snap.toast_alpha > 0.02f) {
        const uint8_t a = static_cast<uint8_t>(std::clamp(std::lround(255.0f * snap.toast_alpha), 0l, 255l));
        const ColorRGBA accent = (snap.toast_tone == TutorialToastTone::SuccessEmerald)
            ? kEmeraldRim
            : (snap.toast_tone == TutorialToastTone::WarnCrimson ? kCrimsonAccent : kGoldBright);
        renderer.set_alpha_scale(a);
        renderer.fill_rect(toast_rect_.x - 2, toast_rect_.y - 1, toast_rect_.w + 4, toast_rect_.h + 4, kGlassShadow);
        renderer.fill_rect(toast_rect_.x, toast_rect_.y, toast_rect_.w, toast_rect_.h, kObsidianDeep);
        renderer.draw_rect(toast_rect_.x, toast_rect_.y, toast_rect_.w, toast_rect_.h, with_alpha(accent, 215));
        renderer.fill_rect(toast_rect_.x + 1, toast_rect_.y + 1, 3, toast_rect_.h - 2, accent);
        const int32_t ty = toast_rect_.y + (toast_rect_.h - renderer.get_text_height(FontSize::Px10)) / 2;
        renderer.draw_text_squeezed(snap.toast_text, toast_rect_.x + 9, ty,
                                    (snap.toast_tone == TutorialToastTone::InfoGold) ? kTextPrimary : accent,
                                    FontSize::Px10, toast_rect_.w - 14);
        renderer.set_alpha_scale(255);
    }
}

}  // namespace ants::app
