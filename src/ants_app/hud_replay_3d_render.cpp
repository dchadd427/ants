#include "ants_app/hud_replay_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "ants_app/text_layout.hpp"

namespace ants::app::hud_3d {

namespace {

using assets::ColorRGBA;

// Obsidian-and-gold 3D HUD palette (harmonized with hud_3d_render.cpp; zero 1998 sprite reuse).
constexpr ColorRGBA kDockGlass{10, 15, 21, 226};
constexpr ColorRGBA kDockDeep{7, 11, 16, 220};
constexpr ColorRGBA kDockShadow{3, 5, 8, 186};
constexpr ColorRGBA kDockBorder{162, 182, 204, 74};
constexpr ColorRGBA kDockTopGlint{255, 255, 255, 30};
constexpr ColorRGBA kDivider{148, 166, 186, 50};

constexpr ColorRGBA kGold{242, 192, 86, 255};
constexpr ColorRGBA kGoldBright{255, 226, 138, 255};
constexpr ColorRGBA kLiveRed{234, 68, 78, 255};
constexpr ColorRGBA kLiveRedSoft{255, 132, 138, 255};

constexpr ColorRGBA kTextPrimary{242, 246, 252, 255};
constexpr ColorRGBA kTextSecondary{178, 192, 208, 235};
constexpr ColorRGBA kTextMuted{122, 136, 154, 200};

constexpr ColorRGBA kBtnIdle{20, 28, 36, 214};
constexpr ColorRGBA kBtnHover{34, 46, 60, 236};
constexpr ColorRGBA kBtnPress{10, 16, 22, 244};
constexpr ColorRGBA kBtnActiveGold{54, 42, 18, 236};
constexpr ColorRGBA kBtnActiveRed{64, 20, 26, 236};

constexpr std::array<const char*, 5> kSpeedLabels = {{"0.5x", "1x", "2x", "4x", "8x"}};

constexpr uint32_t kSlotActivityBar = 100u;
constexpr uint32_t kSlotIconBase = 101u;

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

struct PremulPixel {
    float r{0.0f};
    float g{0.0f};
    float b{0.0f};
    float a{0.0f};
};

inline float smoothstep_f(float e0, float e1, float x) noexcept {
    const float denom = e1 - e0;
    const float t = std::clamp((x - e0) / (std::fabs(denom) > 1e-6f ? denom : 1.0f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline void fnv1a_u64(uint64_t& h, uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (i * 8)) & 0xFFu;
        h *= 1099511628211ull;
    }
}

inline void blend_over(PremulPixel& dst, float r, float g, float b, float a) noexcept {
    const float sa = std::clamp(a, 0.0f, 1.0f);
    if (sa <= 1e-5f) return;
    const float inv = 1.0f - sa;
    dst.r = r * sa + dst.r * inv;
    dst.g = g * sa + dst.g * inv;
    dst.b = b * sa + dst.b * inv;
    dst.a = sa + dst.a * inv;
}

inline void blend_over_c(PremulPixel& dst, ColorRGBA c, float cov = 1.0f) noexcept {
    constexpr float kInv = 1.0f / 255.0f;
    blend_over(dst, static_cast<float>(c.r) * kInv, static_cast<float>(c.g) * kInv,
               static_cast<float>(c.b) * kInv, static_cast<float>(c.a) * kInv * cov);
}

inline void store_rgba8(uint8_t* out, const PremulPixel& p) noexcept {
    const float a = std::clamp(p.a, 0.0f, 1.0f);
    if (a <= 1e-4f) {
        out[0] = 0u;
        out[1] = 0u;
        out[2] = 0u;
        out[3] = 0u;
        return;
    }
    const float scale = 255.0f / a;
    out[0] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(p.r * scale)), 0, 255));
    out[1] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(p.g * scale)), 0, 255));
    out[2] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(p.b * scale)), 0, 255));
    out[3] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(a * 255.0f)), 0, 255));
}

inline void blend_rgba8_over(uint8_t* rgba, int32_t w, int32_t h, int32_t ix, int32_t iy,
                             float sr, float sg, float sb, float sa) noexcept {
    if (ix < 0 || iy < 0 || ix >= w || iy >= h) return;
    const float a = std::clamp(sa, 0.0f, 1.0f);
    if (a <= 1e-4f) return;
    uint8_t* p = rgba + (static_cast<size_t>(iy) * static_cast<size_t>(w) + static_cast<size_t>(ix)) * 4u;
    constexpr float kInv = 1.0f / 255.0f;
    const float da = static_cast<float>(p[3]) * kInv;
    const float inv = 1.0f - a;
    const float out_a = a + da * inv;
    if (out_a <= 1e-4f) return;
    const float pr = sr * a + static_cast<float>(p[0]) * kInv * da * inv;
    const float pg = sg * a + static_cast<float>(p[1]) * kInv * da * inv;
    const float pb = sb * a + static_cast<float>(p[2]) * kInv * da * inv;
    const float scale = 255.0f / out_a;
    p[0] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(pr * scale)), 0, 255));
    p[1] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(pg * scale)), 0, 255));
    p[2] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(pb * scale)), 0, 255));
    p[3] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(out_a * 255.0f)), 0, 255));
}

inline float sd_round_box(float px, float py, float cx, float cy, float bx, float by, float r) noexcept {
    const float qx = std::fabs(px - cx) - (bx - r);
    const float qy = std::fabs(py - cy) - (by - r);
    const float ox = std::max(qx, 0.0f);
    const float oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

inline float sd_segment(float px, float py, float ax, float ay, float bx, float by) noexcept {
    const float pax = px - ax;
    const float pay = py - ay;
    const float bax = bx - ax;
    const float bay = by - ay;
    const float denom = bax * bax + bay * bay;
    const float h = (denom > 1e-6f) ? std::clamp((pax * bax + pay * bay) / denom, 0.0f, 1.0f) : 0.0f;
    const float dx = pax - bax * h;
    const float dy = pay - bay * h;
    return std::sqrt(dx * dx + dy * dy);
}

void stamp_glow_disc(uint8_t* rgba, int32_t w, int32_t h, float cx, float cy,
                     float halo_r, ColorRGBA halo_col, float core_r, ColorRGBA core_col,
                     float bezel_r = 0.0f, ColorRGBA bezel_col = ColorRGBA{0, 0, 0, 0},
                     float pearl_r = 0.0f, ColorRGBA pearl_col = ColorRGBA{255, 252, 240, 255}) noexcept {
    const float max_r = std::max({halo_r, bezel_r, core_r, pearl_r}) + 2.0f;
    const int32_t x0 = std::max<int32_t>(0, static_cast<int32_t>(std::floor(cx - max_r)));
    const int32_t x1 = std::min<int32_t>(w - 1, static_cast<int32_t>(std::ceil(cx + max_r)));
    const int32_t y0 = std::max<int32_t>(0, static_cast<int32_t>(std::floor(cy - max_r)));
    const int32_t y1 = std::min<int32_t>(h - 1, static_cast<int32_t>(std::ceil(cy + max_r)));
    constexpr float kInv = 1.0f / 255.0f;
    for (int32_t y = y0; y <= y1; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) - cy;
        for (int32_t x = x0; x <= x1; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - cx;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist > max_r) continue;
            if (halo_r > 0.0f && halo_col.a > 0u && dist < halo_r) {
                const float t = 1.0f - dist / halo_r;
                const float ga = t * t * static_cast<float>(halo_col.a) * kInv;
                blend_rgba8_over(rgba, w, h, x, y, static_cast<float>(halo_col.r) * kInv,
                                 static_cast<float>(halo_col.g) * kInv, static_cast<float>(halo_col.b) * kInv, ga);
            }
            if (bezel_r > 0.0f && bezel_col.a > 0u) {
                const float cov = smoothstep_f(bezel_r + 0.75f, bezel_r - 0.75f, dist);
                if (cov > 1e-4f) {
                    blend_rgba8_over(rgba, w, h, x, y, static_cast<float>(bezel_col.r) * kInv,
                                     static_cast<float>(bezel_col.g) * kInv, static_cast<float>(bezel_col.b) * kInv,
                                     cov * static_cast<float>(bezel_col.a) * kInv);
                }
            }
            if (core_r > 0.0f && core_col.a > 0u) {
                const float cov = smoothstep_f(core_r + 0.75f, core_r - 0.75f, dist);
                if (cov > 1e-4f) {
                    const float shade = std::clamp(1.06f - 0.14f * (dy / std::max(1.0f, core_r)), 0.88f, 1.12f);
                    blend_rgba8_over(rgba, w, h, x, y,
                                     std::min(1.0f, static_cast<float>(core_col.r) * kInv * shade),
                                     std::min(1.0f, static_cast<float>(core_col.g) * kInv * shade),
                                     std::min(1.0f, static_cast<float>(core_col.b) * kInv * shade),
                                     cov * static_cast<float>(core_col.a) * kInv);
                }
            }
            if (pearl_r > 0.0f && pearl_col.a > 0u) {
                const float cov = smoothstep_f(pearl_r + 0.75f, pearl_r - 0.75f, dist);
                if (cov > 1e-4f) {
                    blend_rgba8_over(rgba, w, h, x, y, static_cast<float>(pearl_col.r) * kInv,
                                     static_cast<float>(pearl_col.g) * kInv, static_cast<float>(pearl_col.b) * kInv,
                                     cov * static_cast<float>(pearl_col.a) * kInv);
                }
            }
        }
    }
}

enum class HiDpiIcon : uint8_t {
    StatusDot = 0,
    TeamGem,
    RewindChevrons,
    ForwardChevrons,
    PlayTriangle,
    PauseBars,
    RestartArc,
    PadlockLocked,
    PadlockUnlocked,
    VisionEye,
};

uint32_t pack_rgba(ColorRGBA c) noexcept {
    return (static_cast<uint32_t>(c.r) << 24) | (static_cast<uint32_t>(c.g) << 16) |
           (static_cast<uint32_t>(c.b) << 8) | static_cast<uint32_t>(c.a);
}

int32_t hidpi_scale_for(const IRenderer& renderer) noexcept {
    const double os = renderer.output_scale();
    const int32_t s = static_cast<int32_t>(std::ceil(std::isfinite(os) && os > 0.0 ? os : 1.0));
    return std::clamp(s, 2, 4);
}

void draw_dock_panel(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill, ColorRGBA border) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kDockShadow);
    renderer.fill_rect(r.x + 1, r.bottom(), r.w - 2, 2, ColorRGBA{3, 5, 8, 130});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kDockTopGlint);
    }
}

void draw_dock_corners(IRenderer& renderer, const LayoutRect& r, int32_t arm, ColorRGBA gold) {
    if (r.w < arm * 2 + 4 || r.h < arm * 2 + 4) return;
    const ColorRGBA glint{255, 240, 184, 235};
    renderer.fill_rect(r.x + 1, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.y + 1, 1, 1, glint);
    renderer.fill_rect(r.right() - arm, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 1, 1, glint);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, 1, 1, glint);
    renderer.fill_rect(r.right() - arm, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - 2, 1, 1, glint);
}

void draw_pill_bg(IRenderer& renderer,
                  const LayoutRect& r,
                  bool hovered,
                  bool pressed,
                  bool active,
                  ColorRGBA accent,
                  ColorRGBA active_fill = kBtnActiveGold) {
    if (r.w <= 2 || r.h <= 2) return;
    ColorRGBA bg = kBtnIdle;
    ColorRGBA border = ColorRGBA{148, 166, 186, 56};
    if (pressed) {
        bg = kBtnPress;
        border = accent;
    } else if (active) {
        bg = active_fill;
        border = accent;
    } else if (hovered) {
        bg = kBtnHover;
        border = with_alpha(accent, 195);
    }
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (active && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, with_alpha(accent, 220));
    } else if (!pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, hovered ? uint8_t{36} : uint8_t{18}});
    }
}

void draw_hidpi_icon(IRenderer& renderer,
                     uint32_t slot_offset,
                     std::vector<uint8_t>& rgba_buf,
                     uint64_t& cached_key,
                     uint64_t& cached_rev,
                     int32_t& cached_size,
                     HiDpiIcon kind,
                     int32_t cx,
                     int32_t cy,
                     int32_t logical_size,
                     ColorRGBA primary,
                     ColorRGBA secondary = ColorRGBA{0, 0, 0, 0},
                     uint8_t extra = 0u) {
    const int32_t s = hidpi_scale_for(renderer);
    const int32_t px_size = std::max(8, logical_size * s);
    uint64_t key = 1469598103934665603ull;
    fnv1a_u64(key, static_cast<uint64_t>(kind));
    fnv1a_u64(key, static_cast<uint64_t>(px_size));
    fnv1a_u64(key, static_cast<uint64_t>(pack_rgba(primary)));
    fnv1a_u64(key, static_cast<uint64_t>(pack_rgba(secondary)));
    fnv1a_u64(key, static_cast<uint64_t>(extra));

    const size_t bytes = static_cast<size_t>(px_size) * static_cast<size_t>(px_size) * 4u;
    if (cached_key != key || cached_size != px_size || rgba_buf.size() != bytes) {
        rgba_buf.assign(bytes, 0u);
        const float half = static_cast<float>(px_size) * 0.5f;
        const float sf = static_cast<float>(s);
        if (kind == HiDpiIcon::StatusDot) {
            const float r = (extra > 0u ? static_cast<float>(extra) : 3.0f) * sf;
            stamp_glow_disc(rgba_buf.data(), px_size, px_size, half, half,
                            r * 1.65f, with_alpha(primary, 92),
                            r, primary,
                            r + 0.55f * sf, ColorRGBA{6, 10, 14, 175});
        } else if (kind == HiDpiIcon::TeamGem) {
            const float r = 3.15f * sf;
            const bool classic_black = (extra != 0u);
            stamp_glow_disc(rgba_buf.data(), px_size, px_size, half, half,
                            r + 1.0f * sf, ColorRGBA{3, 6, 9, 140},
                            r, primary,
                            r + 0.5f * sf, ColorRGBA{4, 7, 10, 215},
                            r * 0.68f, secondary);
            stamp_glow_disc(rgba_buf.data(), px_size, px_size, half - 0.75f * sf, half - 0.9f * sf,
                            0.0f, ColorRGBA{0, 0, 0, 0},
                            0.95f * sf, ColorRGBA{255, 255, 255, classic_black ? uint8_t{115} : uint8_t{185}});
        } else {
            constexpr float kInv = 1.0f / 255.0f;
            const float cr = static_cast<float>(primary.r) * kInv;
            const float cg = static_cast<float>(primary.g) * kInv;
            const float cb = static_cast<float>(primary.b) * kInv;
            const float ca = static_cast<float>(primary.a) * kInv;
            for (int32_t iy = 0; iy < px_size; ++iy) {
                const float py = (static_cast<float>(iy) + 0.5f) - half;
                for (int32_t ix = 0; ix < px_size; ++ix) {
                    const float px = (static_cast<float>(ix) + 0.5f) - half;
                    float dist = 1e6f;
                    if (kind == HiDpiIcon::RewindChevrons || kind == HiDpiIcon::ForwardChevrons) {
                        const float dir = (kind == HiDpiIcon::ForwardChevrons) ? 1.0f : -1.0f;
                        const float stroke = 0.72f * sf;
                        for (int k = 0; k < 2; ++k) {
                            const float ox = (static_cast<float>(k) - 0.5f) * 4.2f * sf;
                            const float d1 = sd_segment(px, py, ox - 1.4f * dir * sf, -2.8f * sf, ox + 1.4f * dir * sf, 0.0f) - stroke;
                            const float d2 = sd_segment(px, py, ox + 1.4f * dir * sf, 0.0f, ox - 1.4f * dir * sf, 2.8f * sf) - stroke;
                            dist = std::min(dist, std::min(d1, d2));
                        }
                    } else if (kind == HiDpiIcon::PauseBars) {
                        const float d1 = sd_round_box(px, py, -2.2f * sf, 0.0f, 1.25f * sf, 4.1f * sf, 0.55f * sf);
                        const float d2 = sd_round_box(px, py, 2.2f * sf, 0.0f, 1.25f * sf, 4.1f * sf, 0.55f * sf);
                        dist = std::min(d1, d2);
                    } else if (kind == HiDpiIcon::PlayTriangle) {
                        const float ax = -2.6f * sf, ay = -3.9f * sf;
                        const float bx = 3.8f * sf, by = 0.0f;
                        const float cx_t = -2.6f * sf, cy_t = 3.9f * sf;
                        const float e1 = sd_segment(px, py, ax, ay, bx, by);
                        const float e2 = sd_segment(px, py, bx, by, cx_t, cy_t);
                        const float e3 = sd_segment(px, py, cx_t, cy_t, ax, ay);
                        const float d_edge = std::min({e1, e2, e3});
                        const float s1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
                        const float s2 = (cx_t - bx) * (py - by) - (cy_t - by) * (px - bx);
                        const float s3 = (ax - cx_t) * (py - cy_t) - (ay - cy_t) * (px - cx_t);
                        const bool inside = (s1 >= 0.0f && s2 >= 0.0f && s3 >= 0.0f);
                        dist = (inside ? -d_edge : d_edge) - 0.35f * sf;
                    } else if (kind == HiDpiIcon::RestartArc) {
                        const float rad = std::sqrt(px * px + py * py);
                        const float ang = std::atan2(py, px);
                        const bool gap = (ang > -0.45f && ang < 0.72f);
                        if (!gap) {
                            dist = std::min(dist, std::fabs(rad - 3.35f * sf) - 0.78f * sf);
                        }
                        const float ah1 = sd_segment(px, py, 3.2f * sf, -1.6f * sf, 1.3f * sf, -2.5f * sf) - 0.65f * sf;
                        const float ah2 = sd_segment(px, py, 3.2f * sf, -1.6f * sf, 3.6f * sf, -3.7f * sf) - 0.65f * sf;
                        dist = std::min(dist, std::min(ah1, ah2));
                    } else if (kind == HiDpiIcon::PadlockLocked || kind == HiDpiIcon::PadlockUnlocked) {
                        const bool closed = kind == HiDpiIcon::PadlockLocked;
                        const float x = px / sf;
                        const float y = py / sf;
                        const float body = sd_round_box(x, y, 0.0f, 2.25f, 4.0f, 2.75f, 1.0f);

                        // Keep the left foot seated as the open arch swings up and right.
                        const float ax = closed ? 0.0f : 0.8f;
                        const float ay = closed ? -2.0f : -2.5f;
                        const float dx_arc = x - ax;
                        const float dy_arc = y - ay;
                        const float arch = std::fabs(std::sqrt(dx_arc * dx_arc + dy_arc * dy_arc) - 2.1f);
                        const float left_leg = sd_segment(x, y, ax - 2.1f, ay, -2.1f, 0.0f);
                        const float right_leg = sd_segment(x, y, ax + 2.1f, ay, closed ? 2.1f : 3.15f,
                                                           closed ? 0.0f : -2.2f);
                        const float shackle = (dy_arc < 0.0f ? arch : std::min(left_leg, right_leg)) - 0.66f;
                        const float edge = std::min(body, shackle);
                        const float coverage = smoothstep_f(0.65f, -0.65f, edge * sf);
                        PremulPixel pixel{};
                        if (closed) {
                            const float halo = smoothstep_f(1.35f, 0.0f, edge);
                            blend_over_c(pixel, kGold, 0.24f * halo * halo);
                        }
                        const float shine = smoothstep_f(0.45f, -0.5f, y);
                        const float shade = 1.0f - 0.18f * smoothstep_f(0.0f, 5.0f, y);
                        blend_over(pixel, cr * shade, cg * shade, cb * shade, ca * coverage);
                        blend_over_c(pixel, ColorRGBA{255, 250, 228, 72}, shine * coverage);

                        const float pin_y = y - 1.7f;
                        const float pin = std::sqrt(x * x + pin_y * pin_y) - 0.94f;
                        const float slot = std::max(std::fabs(x) - (0.35f + 0.16f * pin_y),
                                                    std::fabs(pin_y - 1.0f) - 1.0f);
                        blend_over_c(pixel, secondary, smoothstep_f(0.6f, -0.6f, std::min(pin, slot) * sf));
                        const size_t offset = static_cast<size_t>(iy) * static_cast<size_t>(px_size) + static_cast<size_t>(ix);
                        store_rgba8(rgba_buf.data() + offset * 4u, pixel);
                        continue;
                    } else if (kind == HiDpiIcon::VisionEye) {
                        const bool lit = (extra & 1u) != 0u;
                        const bool classic_black = (extra & 2u) != 0u;
                        const float x = px / sf;
                        const float y = py / sf;
                        const float vx = std::fabs(x);
                        constexpr float kArcCy = 3.65f;
                        constexpr float kArcR = 6.15f;
                        const float x_tip = std::sqrt(kArcR * kArcR - kArcCy * kArcCy);

                        const float vy_u = y - kArcCy;
                        const float dist_u = ((-vy_u) * x_tip < vx * kArcCy)
                            ? std::sqrt((vx - x_tip) * (vx - x_tip) + y * y)
                            : std::fabs(std::sqrt(vx * vx + vy_u * vy_u) - kArcR);
                        const float vy_l = y + kArcCy;
                        const float dist_l = (vy_l * x_tip < vx * kArcCy)
                            ? std::sqrt((vx - x_tip) * (vx - x_tip) + y * y)
                            : std::fabs(std::sqrt(vx * vx + vy_l * vy_l) - kArcR);

                        const float d_lens = std::max(std::sqrt(x * x + vy_u * vy_u) - kArcR,
                                                      std::sqrt(x * x + vy_l * vy_l) - kArcR);
                        const float d_outline = std::min(dist_u, dist_l) - 0.62f;

                        PremulPixel pixel{};
                        const float sr = static_cast<float>(secondary.r) * kInv;
                        const float sg = static_cast<float>(secondary.g) * kInv;
                        const float sb = static_cast<float>(secondary.b) * kInv;
                        const float sa = static_cast<float>(secondary.a) * kInv;

                        if (lit) {
                            const float halo = smoothstep_f(1.45f, 0.0f, std::max(d_lens, d_outline));
                            blend_over(pixel, sr, sg, sb, 0.24f * halo * halo * sa);
                        }

                        const float inside_cov = smoothstep_f(0.55f, -0.55f, d_lens * sf);
                        if (inside_cov > 1e-4f) {
                            blend_over_c(pixel, ColorRGBA{8, 12, 18, lit ? uint8_t{224} : uint8_t{196}}, inside_cov);
                            if (lit) {
                                blend_over(pixel, sr, sg, sb, 0.16f * inside_cov * sa);
                            }
                            const float r_center = std::sqrt(x * x + y * y);
                            const float iris_cov = inside_cov * smoothstep_f(0.55f, -0.55f, (r_center - 1.92f) * sf);
                            if (iris_cov > 1e-4f) {
                                const float shade = std::clamp(1.08f - 0.14f * (y / 1.92f), 0.86f, 1.14f);
                                if (classic_black) {
                                    blend_over_c(pixel, ColorRGBA{46, 52, 64, 255}, iris_cov);
                                    const float ring_cov = inside_cov *
                                        smoothstep_f(0.55f, -0.55f, (std::fabs(r_center - 1.62f) - 0.34f) * sf);
                                    blend_over(pixel, sr, sg, sb, ring_cov * sa);
                                } else {
                                    blend_over(pixel,
                                               std::min(1.0f, sr * shade),
                                               std::min(1.0f, sg * shade),
                                               std::min(1.0f, sb * shade),
                                               iris_cov * sa);
                                }
                            }
                            const float pupil_cov = inside_cov * smoothstep_f(0.55f, -0.55f, (r_center - 0.80f) * sf);
                            if (pupil_cov > 1e-4f) {
                                blend_over_c(pixel, ColorRGBA{6, 9, 14, 248}, pupil_cov);
                            }
                            const float gx_d = x + 0.62f;
                            const float gy_d = y + 0.66f;
                            const float glint_cov = inside_cov *
                                smoothstep_f(0.55f, -0.55f, (std::sqrt(gx_d * gx_d + gy_d * gy_d) - 0.46f) * sf);
                            if (glint_cov > 1e-4f) {
                                blend_over_c(pixel, ColorRGBA{255, 255, 255, classic_black ? uint8_t{210} : uint8_t{242}},
                                             glint_cov);
                            }
                        }

                        const float rim_cov = smoothstep_f(0.65f, -0.65f, d_outline * sf);
                        if (rim_cov > 1e-4f) {
                            const float lid_shade = 1.0f - 0.14f * smoothstep_f(-2.5f, 2.5f, y);
                            blend_over(pixel, cr * lid_shade, cg * lid_shade, cb * lid_shade, ca * rim_cov);
                        }
                        const size_t offset = static_cast<size_t>(iy) * static_cast<size_t>(px_size) + static_cast<size_t>(ix);
                        store_rgba8(rgba_buf.data() + offset * 4u, pixel);
                        continue;
                    }
                    const float cov = smoothstep_f(0.7f, -0.7f, dist);
                    if (cov > 1e-4f) {
                        PremulPixel p{};
                        blend_over(p, cr, cg, cb, ca * cov);
                        store_rgba8(rgba_buf.data() + (static_cast<size_t>(iy) * static_cast<size_t>(px_size) + static_cast<size_t>(ix)) * 4u, p);
                    }
                }
            }
        }
        cached_key = key;
        cached_size = px_size;
        ++cached_rev;
        if (cached_rev == 0u) cached_rev = 1u;
    }
    const int32_t dx = cx - logical_size / 2;
    const int32_t dy = cy - logical_size / 2;
    renderer.draw_rgba_scaled_blended(dx, dy, logical_size, logical_size,
                                      px_size, px_size, rgba_buf.data(),
                                      cached_rev, kSlotIconBase + slot_offset);
}

void draw_vision_label(IRenderer& renderer,
                       const LayoutRect& rect,
                       ColorRGBA tint,
                       uint8_t extra_flags,
                       std::vector<uint8_t>& rgba_buf,
                       uint64_t& cached_key,
                       uint64_t& cached_rev,
                       int32_t& cached_size) {
    if (rect.w <= 8 || rect.h <= 4) return;
    const int32_t cx = rect.x + 8;
    const int32_t cy = rect.y + rect.h / 2;
    draw_hidpi_icon(renderer, 11u, rgba_buf, cached_key, cached_rev, cached_size,
                    HiDpiIcon::VisionEye, cx, cy, 13, kTextPrimary, tint, extra_flags);
    renderer.draw_text_squeezed("VISION", rect.x + 17, cy - font_cell_height(FontSize::Px10) / 2,
                                kTextSecondary, FontSize::Px10, std::max(12, rect.w - 17));
}

std::string short_colony_label(uint8_t seat,
                               const std::array<std::string, 4>& team_names,
                               const CustomTeamColors& custom) {
    const size_t idx = static_cast<size_t>(seat & 3u);
    std::string raw = team_names[idx];
    while (!raw.empty() && raw.front() == ' ') raw.erase(raw.begin());
    while (!raw.empty() && raw.back() == ' ') raw.pop_back();
    if (raw.empty()) return std::string(team_colors::color_name(seat, custom));
    if (raw.size() > 10) raw.resize(10);
    return raw;
}

}  // namespace

// =========================================================================
// ReplayDock3D Procedural Obsidian & Gold High-DPI Renderer
// =========================================================================

void ReplayDock3D::render(IRenderer& renderer, const ReplayDockState& state, uint32_t now_ms) const {
    if (!state.visible || layout_.panel.w < 220 || layout_.panel.h < 68) return;

    const LayoutRect& p = layout_.panel;
    const ColorRGBA frame_accent = state.is_live ? with_alpha(kLiveRed, 160) : with_alpha(kGold, 155);
    draw_dock_panel(renderer, p, kDockGlass, kDockBorder);
    draw_dock_corners(renderer, p, 8, frame_accent);

    // 1. Top Row: REPLAY / LIVE Badge + Player Action Follow-Cam Pills
    {
        const LayoutRect& br = layout_.badge;
        const bool paused = (state.state == ReplayState::Paused);
        const bool ended = (state.state == ReplayState::Ended || state.state == ReplayState::CutShort);
        const ColorRGBA badge_accent = state.is_live ? kLiveRed : (paused ? kGoldBright : kGold);
        const ColorRGBA badge_bg = state.is_live ? ColorRGBA{52, 16, 22, 228} : ColorRGBA{36, 29, 15, 224};
        renderer.fill_rect(br.x, br.y, br.w, br.h, badge_bg);
        renderer.draw_rect(br.x, br.y, br.w, br.h, with_alpha(badge_accent, 210));
        renderer.fill_rect(br.x + 1, br.y + 1, br.w - 2, 1, with_alpha(badge_accent, 90));

        const bool pulse_hi = ((now_ms / 550u) & 1u) == 0u;
        const ColorRGBA dot_col = state.is_live
            ? (pulse_hi ? ColorRGBA{255, 92, 98, 255} : ColorRGBA{200, 42, 50, 220})
            : (paused ? ColorRGBA{255, 224, 130, 255} : kGold);
        draw_hidpi_icon(renderer, 0u, icon_cache_[0].rgba, icon_cache_[0].key, icon_cache_[0].revision, icon_cache_[0].size,
                        HiDpiIcon::StatusDot, br.x + 9, br.y + br.h / 2, 10, dot_col, ColorRGBA{}, 3u);

        const std::string badge_text = state.is_live
            ? "LIVE"
            : (ended ? "ENDED" : (paused ? "PAUSED" : "REPLAY"));
        const int32_t tx = br.x + 16;
        const int32_t avail_w = std::max(12, br.right() - 4 - tx);
        const int32_t ty = br.y + (br.h - font_cell_height(FontSize::Px10)) / 2;
        renderer.draw_text_squeezed(badge_text, tx, ty, state.is_live ? kLiveRedSoft : kGoldBright, FontSize::Px10, avail_w);

        const auto draw_pill = [&](const LayoutRect& r, Control ctrl, const std::string& label,
                                   bool active, ColorRGBA accent, int team_dot) {
            if (r.w <= 4 || r.h <= 4) return;
            const bool hov = (hovered_ == ctrl);
            const bool prs = (pressed_ == ctrl);
            const ColorRGBA active_fill = (team_dot >= 0)
                ? ColorRGBA{static_cast<uint8_t>(14 + accent.r / 6),
                            static_cast<uint8_t>(18 + accent.g / 6),
                            static_cast<uint8_t>(22 + accent.b / 6), 232}
                : kBtnActiveGold;
            draw_pill_bg(renderer, r, hov, prs, active, accent, active_fill);

            int32_t text_x = r.x + 4;
            if (team_dot >= 0) {
                const uint8_t t = static_cast<uint8_t>(team_dot & 3);
                const size_t slot = 1u + static_cast<size_t>(t);
                const bool classic_black = (t == 3u && !custom_team_colors_[3].has_value());
                draw_hidpi_icon(renderer, static_cast<uint32_t>(slot),
                                icon_cache_[slot].rgba, icon_cache_[slot].key, icon_cache_[slot].revision, icon_cache_[slot].size,
                                HiDpiIcon::TeamGem, r.x + 8, r.y + r.h / 2, 10,
                                team_colors::accent(t, custom_team_colors_),
                                team_colors::core(t, custom_team_colors_),
                                classic_black ? 1u : 0u);
                text_x = r.x + 14;
            }
            const int32_t max_w = std::max(8, r.right() - 4 - text_x);
            const int32_t tw = std::min(max_w, renderer.get_text_width(label, FontSize::Px10));
            const int32_t ty_p = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
            const int32_t draw_x = (team_dot >= 0) ? text_x : (r.x + (r.w - tw) / 2);
            const ColorRGBA col = active ? ColorRGBA{255, 255, 255, 255}
                                         : (hov ? kTextPrimary : kTextSecondary);
            renderer.draw_text_squeezed(label, draw_x, ty_p, col, FontSize::Px10, max_w);
        };

        draw_pill(layout_.btn_free, Control::Free, "Free",
                  state.follow_target == FollowTarget::Free, kTextPrimary, -1);
        draw_pill(layout_.btn_auto, Control::Auto, "Auto",
                  state.follow_target == FollowTarget::Auto, kGold, -1);

        if (layout_.btn_lock.w > 4 && layout_.btn_lock.h > 4) {
            const LayoutRect& lr = layout_.btn_lock;
            const bool hov = (hovered_ == Control::Lock);
            const bool prs = (pressed_ == Control::Lock);
            const bool locked = state.camera_locked;
            const ColorRGBA rim = locked ? (hov ? kGoldBright : kGold) : kTextSecondary;
            const ColorRGBA fill = hov ? ColorRGBA{66, 49, 23, 246} : ColorRGBA{43, 34, 21, 244};
            draw_pill_bg(renderer, lr, hov, prs, locked, rim, fill);
            if (locked && !prs) {
                renderer.draw_rect(lr.x + 1, lr.y + 1, lr.w - 2, lr.h - 2, with_alpha(kGold, 54));
                renderer.fill_rect(lr.x + 2, lr.y + 2, lr.w - 4, 1, with_alpha(kGoldBright, 34));
            }
            const bool show_text = (lr.w >= 40);
            const int32_t label_width = show_text ? renderer.get_text_width("Lock", FontSize::Px10) : 0;
            const int32_t inset = std::max(2, (lr.w - 14 - label_width) / 2);
            const int32_t icon_x = lr.x + (show_text ? inset + 6 : lr.w / 2);
            const int32_t icon_y = lr.y + lr.h / 2 + (prs ? 1 : 0);
            const ColorRGBA icon_col = locked ? kGoldBright : (hov ? kTextPrimary : kTextSecondary);
            draw_hidpi_icon(renderer, 10u,
                            icon_cache_[10].rgba, icon_cache_[10].key, icon_cache_[10].revision, icon_cache_[10].size,
                            locked ? HiDpiIcon::PadlockLocked : HiDpiIcon::PadlockUnlocked,
                            icon_x, icon_y, 12, icon_col, ColorRGBA{17, 15, 13, 255});
            if (show_text) {
                const int32_t tx_l = icon_x + 8;
                const int32_t max_w = lr.right() - inset - tx_l;
                const int32_t ty_l = lr.y + (lr.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
                const ColorRGBA text_col = locked ? ColorRGBA{255, 245, 214, 255} : icon_col;
                renderer.draw_text_squeezed("Lock", tx_l, ty_l, text_col, FontSize::Px10, max_w);
            }
        }

        const LayoutRect& div_anchor = (layout_.btn_lock.w > 0) ? layout_.btn_lock : layout_.btn_auto;
        if ((state.roster_mask & 0x0Fu) != 0u && div_anchor.w > 0) {
            renderer.fill_rect(div_anchor.right() + 3, div_anchor.y + 3, 1, div_anchor.h - 6, kDivider);
        }
        for (uint8_t s = 0; s < 4u; ++s) {
            if (((state.roster_mask >> s) & 1u) == 0u) continue;
            const Control c = static_cast<Control>(static_cast<uint8_t>(Control::Player0) + s);
            const bool is_locked = (state.follow_target == static_cast<FollowTarget>(static_cast<int>(s)));
            const std::string lbl = short_colony_label(s, state.team_names, custom_team_colors_);
            const ColorRGBA accent = team_colors::accent(s, custom_team_colors_);
            const size_t idx = static_cast<size_t>(s);
            draw_pill(layout_.btn_players[idx], c, lbl, is_locked, accent, static_cast<int>(s));
        }

        // 1b. Compact Fog-of-War Vision strip (shown ONLY when Fog of War is active; zero duplicate player names).
        if (state.show_vision_controls() && layout_.btn_vision_all.w > 0) {
            const bool solo_active = (state.vision_seat >= 0 && state.vision_seat < 4);
            const uint8_t solo_seat = solo_active ? static_cast<uint8_t>(state.vision_seat) : 0u;
            const ColorRGBA eye_tint = solo_active
                ? team_colors::accent(solo_seat, custom_team_colors_)
                : kGoldBright;
            const bool solo_classic_black = solo_active && solo_seat == 3u && !custom_team_colors_[3].has_value();
            const uint8_t lbl_flags = static_cast<uint8_t>(1u | (solo_classic_black ? 2u : 0u));
            draw_vision_label(renderer, layout_.vision_label, eye_tint, lbl_flags,
                              icon_cache_[11].rgba, icon_cache_[11].key,
                              icon_cache_[11].revision, icon_cache_[11].size);
            draw_pill(layout_.btn_vision_all, Control::VisionAll, "All",
                      state.vision_seat == kReplayVisionAll, kGoldBright, -1);

            if ((state.roster_mask & 0x0Fu) != 0u) {
                renderer.fill_rect(layout_.btn_vision_all.right() + 3, layout_.btn_vision_all.y + 3, 1,
                                   std::max(4, layout_.btn_vision_all.h - 6), kDivider);
            }

            for (uint8_t s = 0; s < 4u; ++s) {
                if (((state.roster_mask >> s) & 1u) == 0u) continue;
                const size_t idx = static_cast<size_t>(s);
                const LayoutRect& vr = layout_.btn_vision_players[idx];
                if (vr.w <= 4 || vr.h <= 4) continue;
                const Control vctrl = static_cast<Control>(static_cast<uint8_t>(Control::VisionPlayer0) + s);
                const bool hov = (hovered_ == vctrl);
                const bool prs = (pressed_ == vctrl);
                const bool active = (state.vision_seat == static_cast<int>(s));
                const ColorRGBA accent = team_colors::accent(s, custom_team_colors_);
                const bool classic_black = (s == 3u && !custom_team_colors_[3].has_value());

                if (active) {
                    renderer.fill_rect(vr.x - 1, vr.y - 1, vr.w + 2, vr.h + 2, with_alpha(accent, 74));
                }
                const ColorRGBA active_fill{
                    static_cast<uint8_t>(14 + accent.r / 6),
                    static_cast<uint8_t>(18 + accent.g / 6),
                    static_cast<uint8_t>(22 + accent.b / 6),
                    234,
                };
                draw_pill_bg(renderer, vr, hov, prs, active, accent, active_fill);
                if (active) {
                    renderer.fill_rect(vr.x + 1, vr.y + 2, vr.w - 2, vr.h - 3, with_alpha(accent, 44));
                }
                if (vr.w > 8) {
                    const int32_t bar_w = std::max(6, vr.w - 8);
                    const int32_t bar_x = vr.x + (vr.w - bar_w) / 2;
                    renderer.fill_rect(bar_x, vr.bottom() - 2, bar_w, 1,
                                       active ? accent : with_alpha(accent, hov ? uint8_t{205} : uint8_t{138}));
                }

                const ColorRGBA lid_col = active ? ColorRGBA{255, 255, 255, 255}
                                                 : (hov ? kTextPrimary : kTextSecondary);
                const uint8_t eye_flags = static_cast<uint8_t>((active ? 1u : 0u) | (classic_black ? 2u : 0u));
                const size_t slot = 12u + idx;
                draw_hidpi_icon(renderer, static_cast<uint32_t>(slot),
                                icon_cache_[slot].rgba, icon_cache_[slot].key,
                                icon_cache_[slot].revision, icon_cache_[slot].size,
                                HiDpiIcon::VisionEye,
                                vr.x + vr.w / 2, vr.y + vr.h / 2 + (prs ? 1 : 0),
                                std::min(13, std::max(10, vr.h - 2)),
                                lid_col, accent, eye_flags);
            }
        }
    }

    // 2. Middle Zone: High-DPI Analytical SDF Activity Curve + Rounded Capsule Scrubber Rail
    const uint32_t display_turn = scrubbing_
        ? scrub_preview_turn_
        : (state.state == ReplayState::Jumping ? state.jump_target : state.turn);
    const uint32_t total_turns = std::max<uint32_t>(state.total_turns, state.limit_turns);
    const float play_frac = (total_turns > 0u)
        ? std::clamp(static_cast<float>(display_turn) / static_cast<float>(total_turns), 0.0f, 1.0f)
        : 0.0f;
    const float limit_frac = (total_turns > 0u && state.limit_turns > 0u)
        ? std::clamp(static_cast<float>(state.limit_turns) / static_cast<float>(total_turns), 0.0f, 1.0f)
        : 1.0f;

    {
        const LayoutRect& gr = layout_.activity_area;
        const LayoutRect& rr = layout_.scrubber_rail;
        const bool has_curve = (state.activity != nullptr && !state.activity->empty());

        constexpr int32_t kPadX = 4;
        constexpr int32_t kPadTop = 2;
        constexpr int32_t kPadBot = 2;
        const LayoutRect band{gr.x - kPadX, gr.y - kPadTop, gr.w + kPadX * 2, gr.h + rr.h + kPadTop + kPadBot};

        if (gr.w > 4 && gr.h > 4 && band.w > 8 && band.h > 8) {
            const int32_t scale = hidpi_scale_for(renderer);
            const int32_t tex_w = std::min<int32_t>(2560, band.w * scale);
            const int32_t tex_h = std::min<int32_t>(320, band.h * scale);
            const float sx = static_cast<float>(tex_w) / static_cast<float>(band.w);
            const float sy = static_cast<float>(tex_h) / static_cast<float>(band.h);
            const float sf = 0.5f * (sx + sy);

            const float gx0 = static_cast<float>(kPadX) * sx;
            const float gy0 = static_cast<float>(kPadTop) * sy;
            const float gw = static_cast<float>(gr.w) * sx;
            const float gh = static_cast<float>(gr.h) * sy;
            const float g_bot = gy0 + gh;
            const int32_t graph_px_w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(gw)));
            const int32_t graph_px_h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(gh)));

            const uint64_t curve_sig = has_curve ? state.activity->signature() : 0u;
            const float play_gx = play_frac * gw;
            const float hover_gx = scrub_hover_frac_ * gw;
            const int32_t play_hi_i = static_cast<int32_t>(std::lround(play_gx));
            const int32_t hover_hi_i = static_cast<int32_t>(std::lround(hover_gx));
            const int32_t limit_hi_i = static_cast<int32_t>(std::lround(limit_frac * gw));
            const uint32_t total_sec = total_turns / ReplayActivityCurve::kTurnsPerSecond;

            if (has_curve &&
                (activity_cache_.curve_sig != curve_sig ||
                 activity_cache_.curve_w != graph_px_w ||
                 activity_cache_.curve_h != graph_px_h ||
                 activity_cache_.curve_scale != scale)) {
                activity_cache_.curve_sig = curve_sig;
                activity_cache_.curve_w = graph_px_w;
                activity_cache_.curve_h = graph_px_h;
                activity_cache_.curve_scale = scale;
                activity_cache_.y_curve.resize(static_cast<size_t>(graph_px_w));
                activity_cache_.inv_norm.resize(static_cast<size_t>(graph_px_w));
                const float usable_h = std::max(2.0f, gh - 4.2f * sy);
                const float base_lift = 1.4f * sy;
                for (int32_t x = 0; x < graph_px_w; ++x) {
                    const float frac = (static_cast<float>(x) + 0.5f) / static_cast<float>(graph_px_w);
                    const float val = state.activity->evaluate(frac);
                    activity_cache_.y_curve[static_cast<size_t>(x)] = g_bot - (base_lift + val * usable_h);
                }
                for (int32_t x = 0; x < graph_px_w; ++x) {
                    const int32_t xl = std::max<int32_t>(0, x - 1);
                    const int32_t xr = std::min<int32_t>(graph_px_w - 1, x + 1);
                    const float dx = static_cast<float>(std::max<int32_t>(1, xr - xl));
                    const float slope = (activity_cache_.y_curve[static_cast<size_t>(xr)] -
                                         activity_cache_.y_curve[static_cast<size_t>(xl)]) / dx;
                    activity_cache_.inv_norm[static_cast<size_t>(x)] = 1.0f / std::sqrt(1.0f + slope * slope);
                }
                activity_cache_.peaks = state.activity->find_peaks(4u, 0.62f, 0.08f);
            } else if (!has_curve) {
                activity_cache_.curve_sig = 0u;
                activity_cache_.peaks.clear();
            }

            uint64_t frame_hash = 1469598103934665603ull;
            fnv1a_u64(frame_hash, curve_sig);
            fnv1a_u64(frame_hash, static_cast<uint64_t>(tex_w));
            fnv1a_u64(frame_hash, static_cast<uint64_t>(tex_h));
            fnv1a_u64(frame_hash, static_cast<uint64_t>(static_cast<uint32_t>(play_hi_i)));
            fnv1a_u64(frame_hash, (scrub_hovered_ || scrubbing_) ? static_cast<uint64_t>(static_cast<uint32_t>(hover_hi_i) + 1u) : 0u);
            fnv1a_u64(frame_hash, static_cast<uint64_t>(static_cast<uint32_t>(limit_hi_i)));
            fnv1a_u64(frame_hash, static_cast<uint64_t>(total_sec));
            fnv1a_u64(frame_hash, (state.is_live ? 1u : 0u) | (scrub_hovered_ ? 2u : 0u) | (scrubbing_ ? 4u : 0u));

            const size_t needed_bytes = static_cast<size_t>(tex_w) * static_cast<size_t>(tex_h) * 4u;
            if (activity_cache_.frame_hash != frame_hash ||
                activity_cache_.tex_w != tex_w ||
                activity_cache_.tex_h != tex_h ||
                activity_cache_.rgba.size() != needed_bytes) {
                activity_cache_.rgba.assign(needed_bytes, 0u);
                uint8_t* dst = activity_cache_.rgba.data();

                const float track_h = 4.0f * sy;
                const float track_cy = g_bot + static_cast<float>(rr.h) * sy * 0.5f;
                const float track_half_w = gw * 0.5f;
                const float track_half_h = track_h * 0.5f;
                const float track_cx = gx0 + track_half_w;
                const float track_r = track_half_h;

                const float well_cx = gx0 + gw * 0.5f;
                const float well_cy = gy0 + gh * 0.5f;
                const float well_r = 2.0f * sf;

                const int32_t grid_y1 = static_cast<int32_t>(std::lround(gy0 + gh * 0.34f));
                const int32_t grid_y2 = static_cast<int32_t>(std::lround(gy0 + gh * 0.67f));
                const int32_t top_line_y = static_cast<int32_t>(std::lround(gy0));
                const int32_t bot_line_y = static_cast<int32_t>(std::lround(g_bot - 1.0f));
                const int32_t hover_x_px = static_cast<int32_t>(std::lround(gx0 + std::clamp(hover_gx, 0.0f, gw - 1.0f)));
                const bool show_hover = scrub_hovered_ || scrubbing_;

                // Smooth perceptual palette stops in [0..1]
                const float pt_r = state.is_live ? 0.941f : 0.976f;
                const float pt_g = state.is_live ? 0.345f : 0.788f;
                const float pt_b = state.is_live ? 0.376f : 0.345f;
                const float pm_r = state.is_live ? 0.776f : 0.847f;
                const float pm_g = state.is_live ? 0.188f : 0.573f;
                const float pm_b = state.is_live ? 0.227f : 0.157f;
                const float pb_r = state.is_live ? 0.486f : 0.533f;
                const float pb_g = state.is_live ? 0.098f : 0.325f;
                const float pb_b = state.is_live ? 0.133f : 0.067f;

                const float ut_r = scrub_hovered_ ? 0.776f : 0.678f;
                const float ut_g = scrub_hovered_ ? 0.855f : 0.761f;
                const float ut_b = scrub_hovered_ ? 0.945f : 0.855f;
                const float ut_a = scrub_hovered_ ? 0.48f : 0.36f;
                const float ub_r = 0.290f, ub_g = 0.369f, ub_b = 0.467f;

                const float rp_r = 1.000f;
                const float rp_g = state.is_live ? 0.569f : 0.910f;
                const float rp_b = state.is_live ? 0.592f : 0.600f;
                const float ru_r = scrub_hovered_ ? 0.937f : 0.816f;
                const float ru_g = scrub_hovered_ ? 0.965f : 0.875f;
                const float ru_b = scrub_hovered_ ? 1.000f : 0.945f;
                const float ru_a = scrub_hovered_ ? 0.92f : 0.76f;

                const float stroke_hw = 0.72f * sf;
                const float glow_sigma = 1.85f * sf;
                const float inner_glow_depth = 3.6f * sf;

                for (int32_t iy = 0; iy < tex_h; ++iy) {
                    const float py = static_cast<float>(iy) + 0.5f;
                    const bool in_graph_y = (py >= gy0 - 1.0f && py <= g_bot + 1.0f);
                    const bool in_rail_y = (py >= track_cy - track_half_h - 2.0f && py <= track_cy + track_half_h + 2.0f);
                    const float well_v = std::clamp((py - gy0) / std::max(1.0f, gh), 0.0f, 1.0f);

                    for (int32_t ix = 0; ix < tex_w; ++ix) {
                        const float px = static_cast<float>(ix) + 0.5f;
                        PremulPixel out{};

                        if (in_graph_y && px >= gx0 - 1.0f && px <= gx0 + gw + 1.0f) {
                            const float sd_well = (py < well_cy)
                                ? sd_round_box(px, py, well_cx, well_cy, gw * 0.5f, gh * 0.5f, well_r)
                                : std::max(std::fabs(px - well_cx) - gw * 0.5f, py - g_bot);
                            const float well_cov = smoothstep_f(0.65f, -0.65f, sd_well);
                            if (well_cov > 1e-4f) {
                                // Smooth obsidian glass recessed background
                                const float bg_r = (5.0f + 4.0f * well_v) / 255.0f;
                                const float bg_g = (9.0f + 5.0f * well_v) / 255.0f;
                                const float bg_b = (14.0f + 7.0f * well_v) / 255.0f;
                                const float bg_a = (0.74f - 0.12f * well_v) * well_cov;
                                blend_over(out, bg_r, bg_g, bg_b, bg_a);

                                // 1-physical-pixel subtle reference hairlines
                                if (iy == top_line_y) {
                                    blend_over(out, 0.60f, 0.68f, 0.78f, 0.15f * well_cov);
                                } else if (iy == grid_y1 || iy == grid_y2) {
                                    blend_over(out, 0.58f, 0.66f, 0.76f, 0.07f * well_cov);
                                } else if (iy == bot_line_y) {
                                    blend_over(out, 0.58f, 0.66f, 0.76f, 0.14f * well_cov);
                                }

                                const float local_x = px - gx0;
                                if (has_curve && local_x >= 0.0f && local_x < gw) {
                                    const int32_t col = std::clamp(static_cast<int32_t>(std::floor(local_x)), 0, graph_px_w - 1);
                                    const float yc = activity_cache_.y_curve[static_cast<size_t>(col)];
                                    const float inv_n = activity_cache_.inv_norm[static_cast<size_t>(col)];
                                    const float dy = py - yc;
                                    const float d_perp = dy * inv_n;

                                    const float played_t = smoothstep_f(1.25f, -1.25f, local_x - play_gx);
                                    const float hover_span_t = (scrub_hovered_ && hover_gx > play_gx)
                                        ? (1.0f - played_t) * smoothstep_f(1.25f, -1.25f, local_x - hover_gx)
                                        : 0.0f;
                                    const float rest_t = std::max(0.0f, 1.0f - played_t - hover_span_t);

                                    const float fill_cov = smoothstep_f(-0.7f, 0.7f, d_perp) * well_cov;
                                    if (fill_cov > 1e-4f) {
                                        const float depth_raw = std::clamp(dy / std::max(1.0f, g_bot - yc), 0.0f, 1.0f);
                                        const float g1 = std::min(1.0f, depth_raw / 0.42f);
                                        const float g2 = std::clamp((depth_raw - 0.42f) / 0.58f, 0.0f, 1.0f);
                                        const float p_r = (depth_raw < 0.42f) ? (pt_r + (pm_r - pt_r) * g1) : (pm_r + (pb_r - pm_r) * g2);
                                        const float p_g = (depth_raw < 0.42f) ? (pt_g + (pm_g - pt_g) * g1) : (pm_g + (pb_g - pm_g) * g2);
                                        const float p_b = (depth_raw < 0.42f) ? (pt_b + (pm_b - pt_b) * g1) : (pm_b + (pb_b - pm_b) * g2);
                                        const float p_a = 0.68f * std::pow(1.0f - depth_raw, 0.85f) + 0.06f;

                                        const float h_r = 0.957f + (0.580f - 0.957f) * depth_raw;
                                        const float h_g = 0.800f + (0.400f - 0.800f) * depth_raw;
                                        const float h_b = 0.455f + (0.125f - 0.455f) * depth_raw;
                                        const float h_a = 0.48f * std::pow(1.0f - depth_raw, 0.88f) + 0.05f;

                                        const float u_r = ut_r + (ub_r - ut_r) * depth_raw;
                                        const float u_g = ut_g + (ub_g - ut_g) * depth_raw;
                                        const float u_b = ut_b + (ub_b - ut_b) * depth_raw;
                                        const float u_a = ut_a * std::pow(1.0f - depth_raw, 0.92f) + 0.04f;

                                        const float fr = p_r * played_t + h_r * hover_span_t + u_r * rest_t;
                                        const float fg = p_g * played_t + h_g * hover_span_t + u_g * rest_t;
                                        const float fb = p_b * played_t + h_b * hover_span_t + u_b * rest_t;
                                        const float fa = (p_a * played_t + h_a * hover_span_t + u_a * rest_t) * fill_cov;
                                        blend_over(out, fr, fg, fb, fa);

                                        if (d_perp >= 0.0f && d_perp < inner_glow_depth) {
                                            const float ig = 1.0f - d_perp / inner_glow_depth;
                                            const float ig_a = ig * ig * (0.28f * played_t + 0.16f * hover_span_t + 0.12f * rest_t) * fill_cov;
                                            blend_over(out,
                                                       rp_r * played_t + 0.97f * hover_span_t + ru_r * rest_t,
                                                       rp_g * played_t + 0.82f * hover_span_t + ru_g * rest_t,
                                                       rp_b * played_t + 0.44f * hover_span_t + ru_b * rest_t,
                                                       ig_a);
                                        }
                                    }

                                    // Soft outer/ridge halo + uniform-width perpendicular AA ridge stroke
                                    const float ad = std::fabs(d_perp);
                                    if (ad < glow_sigma * 2.4f) {
                                        const float rr_r = rp_r * played_t + 0.973f * hover_span_t + ru_r * rest_t;
                                        const float rr_g = rp_g * played_t + 0.800f * hover_span_t + ru_g * rest_t;
                                        const float rr_b = rp_b * played_t + 0.410f * hover_span_t + ru_b * rest_t;
                                        const float rr_a = 1.0f * played_t + 0.92f * hover_span_t + ru_a * rest_t;

                                        const float norm_d = ad / glow_sigma;
                                        const float glow_a = std::exp(-norm_d * norm_d) * (0.30f * played_t + 0.18f * hover_span_t + 0.12f * rest_t) * well_cov;
                                        blend_over(out, rr_r, rr_g, rr_b, glow_a);

                                        const float stroke_cov = smoothstep_f(stroke_hw + 0.7f, stroke_hw - 0.7f, ad) * well_cov;
                                        if (stroke_cov > 1e-4f) {
                                            blend_over(out, rr_r, rr_g, rr_b, rr_a * stroke_cov);
                                        }
                                    }
                                } else if (!has_curve && py >= g_bot - 2.0f * sy) {
                                    blend_over(out, 0.58f, 0.66f, 0.75f, 0.22f * well_cov);
                                }
                            }
                        }

                        // Rounded-capsule scrubber track rail flush below the activity graph
                        if (in_rail_y && px >= gx0 - 2.0f && px <= gx0 + gw + 2.0f) {
                            const float sd_track = sd_round_box(px, py, track_cx, track_cy, track_half_w, track_half_h, track_r);
                            const float track_cov = smoothstep_f(0.65f, -0.65f, sd_track);
                            if (track_cov > 1e-4f) {
                                blend_over_c(out, kDockDeep, track_cov);
                                const float local_x = px - gx0;
                                const float bar_t = smoothstep_f(0.8f, -0.8f, local_x - play_gx);
                                if (bar_t > 1e-4f) {
                                    const float rv = std::clamp((py - (track_cy - track_half_h)) / std::max(1.0f, track_h), 0.0f, 1.0f);
                                    const float top_r = 1.000f;
                                    const float top_g = state.is_live ? 0.525f : 0.906f;
                                    const float top_b = state.is_live ? 0.545f : 0.569f;
                                    const float bot_r = state.is_live ? 0.808f : 0.835f;
                                    const float bot_g = state.is_live ? 0.192f : 0.616f;
                                    const float bot_b = state.is_live ? 0.235f : 0.212f;
                                    blend_over(out, top_r + (bot_r - top_r) * rv,
                                               top_g + (bot_g - top_g) * rv,
                                               top_b + (bot_b - top_b) * rv,
                                               bar_t * track_cov);
                                }
                                const float border_cov = smoothstep_f(0.75f, -0.25f, std::fabs(sd_track + 0.5f)) * track_cov;
                                if (border_cov > 1e-4f) {
                                    blend_over(out, 0.62f, 0.70f, 0.79f, 0.28f * border_cov);
                                }
                            }
                        }

                        // Subtle 1-physical-pixel vertical hover guide spanning graph + rail
                        if (show_hover && py >= gy0 && py <= track_cy + track_half_h) {
                            const int32_t dx_h = std::abs(ix - hover_x_px);
                            if (dx_h == 0) {
                                blend_over(out, 1.0f, 0.95f, 0.82f, 0.78f);
                            } else if (dx_h == 1) {
                                blend_over(out, 1.0f, 0.94f, 0.78f, 0.18f);
                            }
                        }

                        if (out.a > 1e-4f) {
                            store_rgba8(dst + (static_cast<size_t>(iy) * static_cast<size_t>(tex_w) + static_cast<size_t>(ix)) * 4u, out);
                        }
                    }
                }

                // Minute / 30s rail tick hairlines (1 physical px wide)
                if (total_sec >= 60u && rr.w > 40) {
                    const uint32_t step = (total_sec > 540u) ? 60u : 30u;
                    const int32_t ty0 = static_cast<int32_t>(std::floor(track_cy - track_half_h));
                    const int32_t ty1 = static_cast<int32_t>(std::ceil(track_cy + track_half_h));
                    for (uint32_t sec = step; sec < total_sec; sec += step) {
                        const float tf = static_cast<float>(sec) / static_cast<float>(total_sec);
                        const int32_t tx_px = static_cast<int32_t>(std::lround(gx0 + tf * gw));
                        const bool major = (sec % 300u == 0u);
                        const int32_t ext = major ? std::max<int32_t>(1, scale / 2) : 0;
                        const float ta = major ? 0.46f : 0.22f;
                        for (int32_t y = ty0 - ext; y <= ty1 + ext; ++y) {
                            blend_rgba8_over(dst, tex_w, tex_h, tx_px, y, 0.85f, 0.90f, 0.96f, ta);
                        }
                    }
                }

                if (state.is_live && limit_frac < 0.995f) {
                    const float lx = gx0 + limit_frac * gw;
                    stamp_glow_disc(dst, tex_w, tex_h, lx, track_cy,
                                    3.2f * sf, with_alpha(kLiveRed, 110),
                                    1.6f * sf, kLiveRedSoft);
                }

                // Smooth radial SDF peak beacons along the curve
                if (has_curve) {
                    for (const auto& pk : activity_cache_.peaks) {
                        const float pk_local_x = pk.fraction * gw;
                        const int32_t col = std::clamp(static_cast<int32_t>(std::lround(pk_local_x)), 0, graph_px_w - 1);
                        const float pk_x = gx0 + pk_local_x;
                        const float pk_y = activity_cache_.y_curve[static_cast<size_t>(col)];
                        const bool near_hover = scrub_hovered_ && std::fabs(pk_local_x - hover_gx) <= 14.0f * sx;
                        stamp_glow_disc(dst, tex_w, tex_h, pk_x, pk_y,
                                        (near_hover ? 5.0f : 3.8f) * sf,
                                        with_alpha(kGold, near_hover ? uint8_t{150} : uint8_t{82}),
                                        (near_hover ? 1.85f : 1.25f) * sf,
                                        near_hover ? ColorRGBA{255, 252, 232, 255} : kGoldBright);
                    }
                }

                // Smooth circular hover indicator dot riding directly on the curve
                if (show_hover && has_curve) {
                    const float h_local_x = std::clamp(hover_gx, 0.0f, gw - 1.0f);
                    const int32_t col = std::clamp(static_cast<int32_t>(std::lround(h_local_x)), 0, graph_px_w - 1);
                    const float hx = gx0 + h_local_x;
                    const float hy = activity_cache_.y_curve[static_cast<size_t>(col)];
                    stamp_glow_disc(dst, tex_w, tex_h, hx, hy,
                                    5.4f * sf, with_alpha(kGold, 118),
                                    2.75f * sf, kGoldBright,
                                    3.65f * sf, ColorRGBA{5, 9, 14, 224},
                                    1.25f * sf, ColorRGBA{255, 252, 240, 255});
                }

                // Smooth metallic circular playhead thumb with soft radial shadow
                const float thumb_x = std::clamp(gx0 + play_gx, gx0 + 4.0f * sx, gx0 + gw - 4.0f * sx);
                const float thumb_r = (scrubbing_ || scrub_hovered_) ? (4.75f * sf) : (3.85f * sf);
                stamp_glow_disc(dst, tex_w, tex_h, thumb_x, track_cy,
                                thumb_r + 2.4f * sf, ColorRGBA{3, 5, 9, 168},
                                thumb_r, state.is_live ? kLiveRed : kGold,
                                thumb_r + 0.85f * sf, ColorRGBA{5, 8, 12, 236},
                                thumb_r * 0.46f, ColorRGBA{255, 252, 240, 255});

                activity_cache_.frame_hash = frame_hash;
                activity_cache_.tex_w = tex_w;
                activity_cache_.tex_h = tex_h;
                ++activity_cache_.revision;
                if (activity_cache_.revision == 0u) activity_cache_.revision = 1u;
            }

            renderer.draw_rgba_scaled_blended(band.x, band.y, band.w, band.h,
                                              activity_cache_.tex_w, activity_cache_.tex_h,
                                              activity_cache_.rgba.data(),
                                              activity_cache_.revision, kSlotActivityBar);
        }

        // Floating tooltip cleanly above the dock when hovering or scrubbing
        if (scrub_hovered_ || scrubbing_) {
            const int32_t hover_px = gr.x + static_cast<int32_t>(std::lround(scrub_hover_frac_ * static_cast<float>(gr.w)));
            const int32_t gx = std::clamp(hover_px, gr.x, gr.right() - 1);
            const std::string tip = has_curve
                ? state.activity->tooltip_at(scrub_hover_frac_)
                : ReplayActivityCurve::format_clock(turn_for_fraction(scrub_hover_frac_, state) / ReplayActivityCurve::kTurnsPerSecond);
            const size_t sep = tip.find(" · ");
            const std::string tip_time = (sep != std::string::npos) ? tip.substr(0u, sep) : tip;
            const std::string tip_rest = (sep != std::string::npos) ? tip.substr(sep) : std::string();
            const int32_t tip_tw = std::min(220, renderer.get_text_width(tip, FontSize::Px10));
            const int32_t tip_w = tip_tw + 14;
            const int32_t tip_h = 16;
            const int32_t tip_x = std::clamp(gx - tip_w / 2, p.x + 4, std::max(p.x + 4, p.right() - 4 - tip_w));
            const int32_t tip_y = p.y - tip_h - 6;
            const LayoutRect tip_r{tip_x, tip_y, tip_w, tip_h};
            draw_dock_panel(renderer, tip_r, ColorRGBA{8, 13, 19, 244}, with_alpha(kGold, 205));
            const int32_t ptr_x = std::clamp(gx, tip_r.x + 5, tip_r.right() - 6);
            renderer.fill_rect(ptr_x - 2, tip_r.bottom(), 5, 1, with_alpha(kGold, 195));
            renderer.fill_rect(ptr_x - 1, tip_r.bottom() + 1, 3, 1, with_alpha(kGold, 175));
            renderer.fill_rect(ptr_x, tip_r.bottom() + 2, 1, 1, with_alpha(kGold, 155));
            const int32_t time_w = renderer.get_text_width(tip_time, FontSize::Px10);
            const int32_t text_y = tip_r.y + (tip_r.h - font_cell_height(FontSize::Px10)) / 2;
            renderer.draw_text(tip_time, tip_r.x + 7, text_y, kGoldBright, FontSize::Px10);
            if (!tip_rest.empty()) {
                renderer.draw_text_squeezed(tip_rest, tip_r.x + 7 + time_w, text_y, kTextPrimary, FontSize::Px10,
                                            std::max(10, tip_r.w - 14 - time_w));
            }
        }
    }

    // 3. Bottom Row: Transport (-10s, Play/Pause, +10s / Go Live) + Clock + Speed Pills
    {
        {
            const LayoutRect& r = layout_.btn_rewind;
            const bool hov = hovered_ == Control::Rewind;
            const bool prs = pressed_ == Control::Rewind;
            draw_pill_bg(renderer, r, hov, prs, false, kGold);
            const ColorRGBA fg = prs ? kGoldBright : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
            const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
            draw_hidpi_icon(renderer, 5u, icon_cache_[5].rgba, icon_cache_[5].key, icon_cache_[5].revision, icon_cache_[5].size,
                            HiDpiIcon::RewindChevrons, r.x + 10, cy, 12, fg);
            const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
            renderer.draw_text_squeezed("10s", r.x + 18, ty, fg, FontSize::Px10, std::max(12, r.w - 20));
        }

        {
            const LayoutRect& r = layout_.btn_play;
            const bool hov = hovered_ == Control::Play;
            const bool prs = pressed_ == Control::Play;
            const bool playing = (state.state == ReplayState::Playing);
            const bool ended = (state.state == ReplayState::Ended || state.state == ReplayState::CutShort);
            draw_pill_bg(renderer, r, hov, prs, !playing, kGold, kBtnActiveGold);
            const ColorRGBA fg = (prs || !playing) ? kGoldBright : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
            const int32_t cx = r.x + r.w / 2;
            const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
            const HiDpiIcon icon = ended ? HiDpiIcon::RestartArc
                                         : (playing ? HiDpiIcon::PauseBars : HiDpiIcon::PlayTriangle);
            draw_hidpi_icon(renderer, 6u, icon_cache_[6].rgba, icon_cache_[6].key, icon_cache_[6].revision, icon_cache_[6].size,
                            icon, cx, cy, 12, fg);
        }

        {
            const LayoutRect& r = layout_.btn_forward;
            const bool hov = hovered_ == Control::Forward;
            const bool prs = pressed_ == Control::Forward;
            if (state.is_live) {
                const bool behind = !state.at_live_edge || state.state == ReplayState::Paused;
                draw_pill_bg(renderer, r, hov, prs, behind, kLiveRed, kBtnActiveRed);
                const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
                draw_hidpi_icon(renderer, 7u, icon_cache_[7].rgba, icon_cache_[7].key, icon_cache_[7].revision, icon_cache_[7].size,
                                HiDpiIcon::StatusDot, r.x + 8, cy, 10, behind ? kLiveRedSoft : kLiveRed, ColorRGBA{}, 2u);
                const std::string lbl = behind ? "Go Live" : "At Live";
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
                renderer.draw_text_squeezed(lbl, r.x + 14, ty,
                                            behind ? ColorRGBA{255, 240, 240, 255} : kTextSecondary,
                                            FontSize::Px10, std::max(16, r.w - 17));
            } else {
                draw_pill_bg(renderer, r, hov, prs, false, kGold);
                const ColorRGBA fg = prs ? kGoldBright : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
                const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
                renderer.draw_text_squeezed("10s", r.x + 5, ty, fg, FontSize::Px10, std::max(12, r.w - 20));
                draw_hidpi_icon(renderer, 7u, icon_cache_[7].rgba, icon_cache_[7].key, icon_cache_[7].revision, icon_cache_[7].size,
                                HiDpiIcon::ForwardChevrons, r.right() - 10, cy, 12, fg);
            }
        }

        {
            const LayoutRect& cr = layout_.clock_rect;
            const uint32_t cur_sec = display_turn / ReplayActivityCurve::kTurnsPerSecond;
            const uint32_t lim_sec = (state.is_live && state.limit_turns > 0u)
                ? (state.limit_turns / ReplayActivityCurve::kTurnsPerSecond)
                : (total_turns / ReplayActivityCurve::kTurnsPerSecond);
            const std::string cur_str = ReplayActivityCurve::format_clock(cur_sec);
            const int32_t ty = cr.y + (cr.h - font_cell_height(FontSize::Px12)) / 2;
            if (state.state == ReplayState::Jumping) {
                const std::string jmp = "Seek " + std::to_string(std::clamp(state.jump_percent, 0, 100)) + "%";
                renderer.draw_text_squeezed(jmp, cr.x, ty, kGoldBright, FontSize::Px12, cr.w);
            } else if (state.is_live && state.at_live_edge && state.state == ReplayState::Playing) {
                renderer.draw_text_squeezed(cur_str + " LIVE", cr.x, ty, kTextPrimary, FontSize::Px12, cr.w);
            } else {
                const int32_t cw = renderer.get_text_width(cur_str, FontSize::Px12);
                renderer.draw_text(cur_str, cr.x, ty, kTextPrimary, FontSize::Px12);
                const std::string tot_str = " / " + ReplayActivityCurve::format_clock(lim_sec);
                renderer.draw_text_squeezed(tot_str, cr.x + cw, ty, kTextMuted, FontSize::Px12,
                                            std::max(12, cr.w - cw));
            }
        }

        for (size_t i = 0; i < 5u; ++i) {
            const LayoutRect& sr = layout_.btn_speeds[i];
            const Control c = static_cast<Control>(static_cast<uint8_t>(Control::Speed0) + static_cast<uint8_t>(i));
            const bool active = (state.speed_100 == ReplayDockLayout::kSpeeds100[i]);
            const bool hov = (hovered_ == c);
            const bool prs = (pressed_ == c);
            draw_pill_bg(renderer, sr, hov, prs, active, kGold, kBtnActiveGold);
            const std::string lbl(kSpeedLabels[i]);
            const int32_t max_w = std::max(8, sr.w - 4);
            const int32_t tw = std::min(max_w, renderer.get_text_width(lbl, FontSize::Px10));
            const int32_t tx = sr.x + (sr.w - tw) / 2;
            const int32_t ty = sr.y + (sr.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
            const ColorRGBA col = active ? kGoldBright : (hov ? kTextPrimary : kTextSecondary);
            renderer.draw_text_squeezed(lbl, tx, ty, col, FontSize::Px10, max_w);
        }
    }
}

}  // namespace ants::app::hud_3d
