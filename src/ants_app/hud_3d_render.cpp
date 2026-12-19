#include "ants_app/hud_3d.hpp"
#include "backyard_3d.hpp"
#include "ants_app/hud.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "ants_app/display_name.hpp"
#include "ants_app/text_layout.hpp"

namespace ants::app::hud_3d {

namespace {

using assets::ColorRGBA;

// Sun-warmed slate, oak and brass.
constexpr ColorRGBA kPanelFill{38, 35, 26, 204};
constexpr ColorRGBA kPanelDeep{21, 22, 16, 224};         // recessed wells / input box
constexpr ColorRGBA kPanelShadow{15, 9, 3, 170};        // crisp outer halo
constexpr ColorRGBA kPanelBorder{221, 177, 104, 66};    // thin brass edge
constexpr ColorRGBA kPanelTopGlint{255, 227, 158, 28};  // subtle inner top highlight
constexpr ColorRGBA kDivider{207, 172, 113, 44};

constexpr ColorRGBA kAmber{240, 188, 86, 255};
constexpr ColorRGBA kTextPrimary{255, 245, 219, 255};
constexpr ColorRGBA kTextMuted{194, 180, 151, 190};

constexpr ColorRGBA kEmeraldFill{28, 178, 98, 255};
constexpr ColorRGBA kAllyBadgeText{134, 246, 188, 255};

constexpr ColorRGBA kBtnIdle{53, 40, 26, 210};
constexpr ColorRGBA kBtnHover{91, 66, 35, 232};
constexpr ColorRGBA kBtnPress{29, 21, 14, 240};
constexpr ColorRGBA kBtnActive{52, 42, 22, 228};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

/// Draws a sleek slate floating panel with outer drop shadow, thin border, and inner top glint.
void draw_framed_panel(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill = kPanelFill,
                      ColorRGBA border = kPanelBorder) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kPanelShadow);
    renderer.fill_rect(r.x + 1, r.bottom(), r.w - 2, 2, ColorRGBA{3, 5, 8, 120});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    backyard::surface(renderer, r);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kPanelTopGlint);
    }
}

constexpr uint32_t kSlotGearIcon = 900u;  // 4 cached state slots: 900..903

struct GearIconBitmap {
    bool ready{false};
    ColorRGBA fg{};
    uint64_t revision{0u};
    std::array<uint8_t, 64u * 64u * 4u> px{};
};

inline float gear_smoothstep(float e0, float e1, float x) noexcept {
    const float denom = e1 - e0;
    const float t = std::clamp((x - e0) / (std::fabs(denom) > 1e-6f ? denom : 1.0f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Rasterizes a crisp 64x64 4x4-supersampled machined 8-tooth metallic cogwheel RGBA texture
/// with beveled outer rim, recessed machined flange, inner axle bore highlight, anti-aliased
/// flat-topped trapezoidal teeth, and soft drop shadow (zero 1998 sprite reuse).
const GearIconBitmap& gear_icon_rgba(int state_idx, ColorRGBA fg) noexcept {
    static std::array<GearIconBitmap, 4> cache{};
    static uint64_t next_revision = 1u;
    const size_t slot = static_cast<size_t>(std::clamp(state_idx, 0, 3));
    GearIconBitmap& e = cache[slot];
    if (e.ready && e.fg.r == fg.r && e.fg.g == fg.g && e.fg.b == fg.b && e.fg.a == fg.a) {
        return e;
    }

    constexpr int kSz = 64;
    constexpr float kCx = 32.0f;
    constexpr float kCy = 32.0f;
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kTwoPi = 2.0f * kPi;
    constexpr float kSector = kTwoPi / 8.0f;  // 8 evenly-spaced mechanical teeth
    constexpr float kTipR = 27.6f;
    constexpr float kBodyR = 19.6f;
    constexpr float kBoreR = 8.4f;
    constexpr float kChamfer = 0.9f;
    // Outward unit normal for the sloped trapezoid flank from (19.0, 4.6) to (27.6, 3.3).
    constexpr float kSideNx = 0.149464f;
    constexpr float kSideNy = 0.988767f;

    auto smin = [](float a, float b, float k) noexcept -> float {
        const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
        return std::min(a, b) - h * h * k * 0.25f;
    };

    auto sd_gear_outer = [&](float dx, float dy) noexcept -> float {
        const float r = std::sqrt(dx * dx + dy * dy);
        const float d_body = r - kBodyR;
        float ang = std::atan2(dy, dx);
        if (ang < 0.0f) ang += kTwoPi;
        const float rel = std::fabs(std::fmod(ang + kSector * 0.5f, kSector) - kSector * 0.5f);
        const float tx = r * std::cos(rel);
        const float ty = r * std::sin(rel);
        const float d_side = (tx - 19.0f) * kSideNx + (ty - 4.6f) * kSideNy + kChamfer;
        const float d_tip = (tx - kTipR) + kChamfer;
        const float ox = std::max(d_tip, 0.0f);
        const float oy = std::max(d_side, 0.0f);
        const float d_tooth = std::sqrt(ox * ox + oy * oy) + std::min(std::max(d_tip, d_side), 0.0f) - kChamfer;
        const float d_tooth_clamped = std::max(d_tooth, 12.0f - tx);
        return smin(d_body, d_tooth_clamped, 1.4f);
    };

    auto sd_gear = [&](float dx, float dy) noexcept -> float {
        const float r = std::sqrt(dx * dx + dy * dy);
        return std::max(sd_gear_outer(dx, dy), kBoreR - r);
    };

    constexpr float kInv255 = 1.0f / 255.0f;
    const float base_r = static_cast<float>(fg.r) * kInv255;
    const float base_g = static_cast<float>(fg.g) * kInv255;
    const float base_b = static_cast<float>(fg.b) * kInv255;
    const float base_a = static_cast<float>(fg.a) * kInv255;

    for (int py = 0; py < kSz; ++py) {
        for (int px_i = 0; px_i < kSz; ++px_i) {
            float acc_r = 0.0f;
            float acc_g = 0.0f;
            float acc_b = 0.0f;
            float acc_a = 0.0f;
            for (int sy = 0; sy < 4; ++sy) {
                const float fy = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * 0.25f - kCy;
                for (int sx = 0; sx < 4; ++sx) {
                    const float fx = static_cast<float>(px_i) + (static_cast<float>(sx) + 0.5f) * 0.25f - kCx;
                    const float r = std::sqrt(fx * fx + fy * fy);
                    const float d_outer = sd_gear_outer(fx, fy);
                    const float d_bore = kBoreR - r;
                    const float d = std::max(d_outer, d_bore);

                    float sr = 0.0f;
                    float sg = 0.0f;
                    float sb = 0.0f;
                    float sa = 0.0f;

                    // Soft grounded drop shadow behind the cogwheel.
                    const float d_sh = sd_gear(fx - 0.55f, fy - 2.65f);
                    const float sh_a = gear_smoothstep(2.4f, -0.5f, d_sh) * 0.58f * base_a;
                    if (sh_a > 1e-4f) {
                        sr = (4.0f * kInv255) * sh_a;
                        sg = (7.0f * kInv255) * sh_a;
                        sb = (11.0f * kInv255) * sh_a;
                        sa = sh_a;
                    }

                    if (d < 0.0f) {
                        // Top-left studio metallic face gradient.
                        float shade = 1.08f - 0.20f * ((fy + kTipR) / (2.0f * kTipR)) - 0.04f * (fx / kTipR);

                        // Subtle machined concentric flange recess between bore collar and tooth root ring.
                        const float groove_in = gear_smoothstep(11.4f, 12.6f, r);
                        const float groove_out = 1.0f - gear_smoothstep(15.2f, 16.4f, r);
                        const float groove = groove_in * groove_out;
                        shade -= 0.075f * groove;
                        // Crisp bright chamfer lip along the machined flange ridge.
                        const float flange_lip = std::exp(-((r - 16.2f) * (r - 16.2f)) / 1.4f);
                        const float inv_r = (r > 1e-4f) ? (1.0f / r) : 0.0f;
                        const float top_dot = (-fx * 0.35f - fy * 0.937f) * inv_r;
                        shade += flange_lip * (0.04f + 0.07f * top_dot);

                        // Clean beveled outer rim along teeth & cog body perimeter.
                        const float edge_d = -d_outer;
                        if (edge_d < 2.8f) {
                            constexpr float kEps = 0.45f;
                            const float gx_d = sd_gear_outer(fx + kEps, fy) - sd_gear_outer(fx - kEps, fy);
                            const float gy_d = sd_gear_outer(fx, fy + kEps) - sd_gear_outer(fx, fy - kEps);
                            const float glen = std::sqrt(gx_d * gx_d + gy_d * gy_d);
                            const float nx = (glen > 1e-5f) ? (gx_d / glen) : (fx * inv_r);
                            const float ny = (glen > 1e-5f) ? (gy_d / glen) : (fy * inv_r);
                            const float rim_dot = -nx * 0.35f - ny * 0.937f;
                            const float rim_w = 1.0f - edge_d / 2.8f;
                            shade += rim_w * (rim_dot >= 0.0f ? 0.17f * rim_dot : 0.20f * rim_dot);
                        }

                        // Crisp inner axle bore highlight (bottom-right inner wall catches top-left key light).
                        const float bore_d = r - kBoreR;
                        if (bore_d < 3.0f) {
                            const float bore_w = 1.0f - bore_d / 3.0f;
                            const float bore_dot = (fx * 0.35f + fy * 0.937f) * inv_r;
                            shade += bore_w * (bore_dot >= 0.0f ? 0.22f * bore_dot : 0.16f * bore_dot);
                        }

                        const float spec = std::clamp((shade - 1.10f) * 0.45f, 0.0f, 0.22f);
                        const float cr = std::clamp(base_r * shade + spec, 0.0f, 1.0f);
                        const float cg = std::clamp(base_g * shade + spec, 0.0f, 1.0f);
                        const float cb = std::clamp(base_b * shade + spec, 0.0f, 1.0f);
                        const float inv = 1.0f - base_a;
                        sr = cr * base_a + sr * inv;
                        sg = cg * base_a + sg * inv;
                        sb = cb * base_a + sb * inv;
                        sa = base_a + sa * inv;
                    }

                    acc_r += sr;
                    acc_g += sg;
                    acc_b += sb;
                    acc_a += sa;
                }
            }
            constexpr float kInv16 = 1.0f / 16.0f;
            const float pr = acc_r * kInv16;
            const float pg = acc_g * kInv16;
            const float pb = acc_b * kInv16;
            const float pa = acc_a * kInv16;
            const size_t off = static_cast<size_t>((py * kSz + px_i) * 4);
            if (pa > 1e-4f) {
                const float scale = 255.0f / pa;
                e.px[off + 0] = static_cast<uint8_t>(std::clamp(std::lround(pr * scale), 0L, 255L));
                e.px[off + 1] = static_cast<uint8_t>(std::clamp(std::lround(pg * scale), 0L, 255L));
                e.px[off + 2] = static_cast<uint8_t>(std::clamp(std::lround(pb * scale), 0L, 255L));
                e.px[off + 3] = static_cast<uint8_t>(std::clamp(std::lround(pa * 255.0f), 0L, 255L));
            } else {
                e.px[off + 0] = e.px[off + 1] = e.px[off + 2] = e.px[off + 3] = 0u;
            }
        }
    }
    e.fg = fg;
    e.revision = next_revision++;
    if (e.revision == 0u) e.revision = next_revision++;
    e.ready = true;
    return e;
}

/// Draws a crisp 100% procedural 8-tooth machined Gear icon button (zero 1998 sprites) that opens the Escape / Game Menu.
void draw_gear_button(IRenderer& renderer, const LayoutRect& r, bool hovered, bool pressed, bool active) {
    if (r.w <= 4 || r.h <= 4) return;
    ColorRGBA bg = kBtnIdle;
    ColorRGBA border = ColorRGBA{148, 166, 186, 56};
    ColorRGBA fg = ColorRGBA{214, 224, 236, 240};
    int state_idx = 0;
    if (pressed) {
        bg = kBtnPress;
        border = kAmber;
        fg = kAmber;
        state_idx = 3;
    } else if (active) {
        bg = kBtnActive;
        border = kAmber;
        fg = kAmber;
        state_idx = 2;
    } else if (hovered) {
        bg = kBtnHover;
        border = with_alpha(kAmber, 200);
        fg = ColorRGBA{252, 226, 152, 255};
        state_idx = 1;
    }

    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    backyard::surface(renderer, r);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (!pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1,
                           ColorRGBA{255, 255, 255, hovered ? uint8_t{36} : uint8_t{18}});
    }

    const int32_t gx = r.x + (r.w - 16) / 2;
    const int32_t gy = r.y + (r.h - 16) / 2 + (pressed ? 1 : 0);
    const GearIconBitmap& icon = gear_icon_rgba(state_idx, fg);
    renderer.draw_rgba_scaled_blended(gx, gy, 16, 16, 64, 64, icon.px.data(),
                                      icon.revision, kSlotGearIcon + static_cast<uint32_t>(state_idx));
}

/// Draws the unobtrusive translucent corner chip shown while 3D chat is auto-hidden.
void draw_chat_chip(IRenderer& renderer, const LayoutRect& chip, bool chat_writable, bool hovered) {
    if (chip.w <= 4 || chip.h <= 4) return;
    renderer.fill_rect(chip.x - 1, chip.y - 1, chip.w + 2, chip.h + 2, ColorRGBA{4, 7, 10, 72});
    renderer.fill_rect(chip.x, chip.y, chip.w, chip.h,
                       ColorRGBA{14, 19, 24, hovered ? uint8_t{188} : uint8_t{140}});
    renderer.draw_rect(chip.x, chip.y, chip.w, chip.h,
                       hovered ? with_alpha(kAmber, 180) : ColorRGBA{160, 178, 198, 72});
    if (chip.w > 4) {
        renderer.fill_rect(chip.x + 1, chip.y + 1, chip.w - 2, 1, ColorRGBA{255, 255, 255, 22});
    }
    const int32_t px = chip.x + 6;
    const int32_t py = chip.y + (chip.h - 4) / 2;
    renderer.fill_rect(px, py, 5, 4, with_alpha(kAmber, hovered ? uint8_t{230} : uint8_t{175}));
    renderer.fill_rect(px + 1, py + 4, 2, 1, with_alpha(kAmber, hovered ? uint8_t{200} : uint8_t{140}));

    const std::string label = chat_writable ? "Chat [Enter]" : "Chat";
    const int32_t text_x = px + 8;
    const int32_t max_w = std::max(8, chip.right() - 4 - text_x);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, FontSize::Px10));
    const int32_t ty = chip.y + (chip.h - font_cell_height(FontSize::Px10)) / 2;
    const ColorRGBA col = hovered ? ColorRGBA{244, 248, 252, 240} : ColorRGBA{212, 222, 234, 188};
    renderer.draw_text_squeezed(label, text_x + std::max(0, (max_w - tw) / 2), ty, col, FontSize::Px10, max_w);
}

/// Draws chamfered warm-gold L-brackets at all four corners of a tactical bezel frame.
void draw_corner_brackets(IRenderer& renderer, const LayoutRect& r, int32_t arm,
                          ColorRGBA gold, ColorRGBA glint, ColorRGBA shadow) {
    if (r.w < arm * 2 + 4 || r.h < arm * 2 + 4) return;
    // Top-left
    renderer.fill_rect(r.x - 1, r.y - 1, arm + 2, 3, shadow);
    renderer.fill_rect(r.x - 1, r.y - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.x + 1, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.y + 1, 1, 1, glint);
    // Top-right
    renderer.fill_rect(r.right() - arm - 1, r.y - 1, arm + 2, 3, shadow);
    renderer.fill_rect(r.right() - 2, r.y - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.right() - arm, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 1, 1, glint);
    // Bottom-left
    renderer.fill_rect(r.x - 1, r.bottom() - 2, arm + 2, 3, shadow);
    renderer.fill_rect(r.x - 1, r.bottom() - arm - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, 1, 1, glint);
    // Bottom-right
    renderer.fill_rect(r.right() - arm - 1, r.bottom() - 2, arm + 2, 3, shadow);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.right() - arm, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - 2, 1, 1, glint);
}

/// Draws a sleek interactive pill button with hover/press/active amber states.
void draw_framed_button(IRenderer& renderer,
                       const LayoutRect& r,
                       const std::string& label,
                       bool hovered,
                       bool pressed,
                       bool active,
                       bool enabled = true,
                       FontSize font = FontSize::Px12,
                       ColorRGBA accent = kAmber) {
    if (r.w <= 2 || r.h <= 2) return;
    ColorRGBA bg = kBtnIdle;
    ColorRGBA border = kPanelBorder;
    ColorRGBA text_col = kTextPrimary;
    if (!enabled) {
        bg = ColorRGBA{14, 19, 24, 150};
        border = ColorRGBA{110, 124, 140, 42};
        text_col = kTextMuted;
    } else if (pressed) {
        bg = kBtnPress;
        border = accent;
        text_col = accent;
    } else if (active) {
        bg = kBtnActive;
        border = accent;
        text_col = accent;
    } else if (hovered) {
        bg = kBtnHover;
        border = with_alpha(accent, 195);
        text_col = ColorRGBA{255, 255, 255, 255};
    }

    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    backyard::surface(renderer, r);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (enabled && !pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, hovered ? uint8_t{40} : uint8_t{20}});
    }

    const int32_t max_w = std::max(4, r.w - 6);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t th = font_cell_height(font);
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - th) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, text_col, font, max_w);
}

/// Draws a crisp circular team dot (8x8 octagonal circle with rim & specular glint).
void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team, bool dimmed,
                   const CustomTeamColors& custom) {
    const size_t t = static_cast<size_t>(team & 3u);
    const bool classic_black = (t == 3u && !custom[3].has_value());
    ColorRGBA rim = dimmed ? ColorRGBA{76, 84, 96, 150} : team_colors::accent(team, custom);
    ColorRGBA core = dimmed ? ColorRGBA{42, 48, 56, 150} : team_colors::core(team, custom);
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 2, cy - 3, 4, 6, rim);
    renderer.fill_rect(cx - 3, cy - 2, 6, 4, rim);
    renderer.fill_rect(cx - 2, cy - 2, 4, 4, core);
    if (!dimmed) {
        const uint8_t glint_a = classic_black ? uint8_t{105} : uint8_t{165};
        renderer.fill_rect(cx - 1, cy - 2, classic_black ? 1 : 2, 1, ColorRGBA{255, 255, 255, glint_a});
    }
}

/// Draws the sculpted earthen mound + golden egg emblem inside the 38x38 own-Anthill badge.
void draw_anthill_emblem(IRenderer& renderer, const LayoutRect& box, uint8_t team,
                         const CustomTeamColors& custom) {
    const ColorRGBA accent = team_colors::accent(team, custom);
    renderer.fill_rect(box.x, box.y, box.w, box.h, kPanelDeep);
    renderer.draw_rect(box.x, box.y, box.w, box.h, with_alpha(accent, 180));
    renderer.fill_rect(box.x + 1, box.y + 1, 3, box.h - 2, accent);
    renderer.fill_rect(box.x + 4, box.y + 1, box.w - 5, 1, ColorRGBA{255, 255, 255, 26});

    const int32_t cx = box.x + 2 + (box.w - 2) / 2;
    const int32_t cy = box.y + box.h / 2;
    renderer.fill_rect(cx - 9, cy + 2, 18, 6, ColorRGBA{142, 102, 62, 255});
    renderer.fill_rect(cx - 7, cy - 2, 14, 5, ColorRGBA{168, 122, 74, 255});
    renderer.fill_rect(cx - 4, cy - 5, 8, 4, ColorRGBA{186, 138, 86, 255});
    renderer.fill_rect(cx - 2, cy - 3, 4, 3, ColorRGBA{28, 20, 14, 240});
    renderer.fill_rect(cx - 3, cy - 9, 6, 5, ColorRGBA{246, 214, 118, 255});
    renderer.fill_rect(cx - 2, cy - 10, 4, 2, ColorRGBA{255, 242, 186, 255});
}

struct SelectedCarrySummary {
    uint32_t selected_friendly{0u};
    uint32_t carrying_count{0u};
};

SelectedCarrySummary summarize_selected_carrying(const sim::WorldState& world,
                                                 const RenderParams& params) noexcept {
    SelectedCarrySummary out{};
    if (params.selected_base_team_id >= 0) return out;
    const bool has_vec = (params.selected_ant_ids != nullptr && !params.selected_ant_ids->empty());
    if (!has_vec && params.selected_ant_id == 0u) return out;

    auto is_selected = [&](uint32_t id) noexcept -> bool {
        if (has_vec) {
            return std::find(params.selected_ant_ids->begin(), params.selected_ant_ids->end(), id) !=
                   params.selected_ant_ids->end();
        }
        return id == params.selected_ant_id;
    };

    for (const sim::AntSnapshot& a : world.ants) {
        if (a.hp == 0u || a.state == sim::UnitState::Dead ||
            a.state == sim::UnitState::Drowning || a.is_drowning) {
            continue;
        }
        if (a.player_id != params.local_team) continue;
        if (!is_selected(a.id)) continue;
        ++out.selected_friendly;
        if (a.is_holding) {
            ++out.carrying_count;
        }
    }
    return out;
}

struct SelectedPowerupSummary {
    uint32_t selected_friendly{0u};
    uint32_t specialized_count{0u};
    uint32_t dominant_count{0u};
    uint8_t dominant_type{0u};  // 1=Bomber, 2=Fire, 3=Thief, 4=Combat, 5=Swimmer
};

SelectedPowerupSummary summarize_selected_powerup(const sim::WorldState& world,
                                                  const RenderParams& params) noexcept {
    SelectedPowerupSummary out{};
    if (params.selected_base_team_id >= 0) return out;
    const bool has_vec = (params.selected_ant_ids != nullptr && !params.selected_ant_ids->empty());
    if (!has_vec && params.selected_ant_id == 0u) return out;

    auto is_selected = [&](uint32_t id) noexcept -> bool {
        if (has_vec) {
            return std::find(params.selected_ant_ids->begin(), params.selected_ant_ids->end(), id) !=
                   params.selected_ant_ids->end();
        }
        return id == params.selected_ant_id;
    };

    std::array<uint32_t, 6> class_counts{};
    uint8_t primary_type = 0u;
    for (const sim::AntSnapshot& a : world.ants) {
        if (a.hp == 0u || a.state == sim::UnitState::Dead ||
            a.state == sim::UnitState::Drowning || a.is_drowning) {
            continue;
        }
        if (a.player_id != params.local_team) continue;
        if (!is_selected(a.id)) continue;
        ++out.selected_friendly;
        const uint8_t t = static_cast<uint8_t>(a.type);
        if (t >= 1u && t <= 5u) {
            ++out.specialized_count;
            ++class_counts[t];
            if (a.id == params.selected_ant_id) primary_type = t;
        }
    }
    if (out.specialized_count == 0u) return out;

    uint8_t best_t = 0u;
    uint32_t best_c = 0u;
    for (uint8_t t = 1u; t <= 5u; ++t) {
        if (class_counts[t] > best_c || (class_counts[t] == best_c && best_c > 0u && t == primary_type)) {
            best_c = class_counts[t];
            best_t = t;
        }
    }
    out.dominant_type = best_t;
    out.dominant_count = best_c;
    return out;
}

ColorRGBA powerup_badge_accent(uint8_t ptype) noexcept {
    switch (ptype) {
        case 1u: return ColorRGBA{255, 102, 46, 255};   // Bomber: blast orange-red
        case 2u: return ColorRGBA{255, 194, 48, 255};   // Fire: solar gold
        case 3u: return ColorRGBA{76, 232, 146, 255};   // Thief: stealth emerald
        case 4u: return ColorRGBA{255, 74, 118, 255};   // Combat: crimson-rose
        case 5u: return ColorRGBA{62, 214, 255, 255};   // Swimmer: ocean aqua
        default: return kAmber;
    }
}

std::string trim_spaces(std::string s) {
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

std::string fit_player_label(const IRenderer& renderer,
                             const std::string& base_name,
                             bool append_you,
                             int32_t max_w) {
    if (max_w <= 8) return {};
    if (!append_you) {
        return fit_name(renderer, base_name, max_w, FontSize::Px12);
    }
    const std::string suffix = " (You)";
    const std::string full = base_name + suffix;
    if (renderer.get_text_width(full, FontSize::Px12) <= max_w) {
        return full;
    }
    const int32_t suffix_w = renderer.get_text_width(suffix, FontSize::Px12);
    if (max_w <= suffix_w + 18) {
        return fit_name(renderer, full, max_w, FontSize::Px12);
    }
    return fit_name(renderer, base_name, max_w - suffix_w, FontSize::Px12) + suffix;
}

/// Renders the slate Individual Scores hover popover anchored cleanly below `layout.top_bar`.
void draw_score_hover_popover(IRenderer& renderer,
                              const Layout& layout,
                              const sim::WorldState& world,
                              const RenderParams& params,
                              const CustomTeamColors& custom,
                              const ReplayDockState& replay_dock_state,
                              int8_t hovered_score_group) {
    const uint8_t masked_roster = static_cast<uint8_t>(params.roster_mask & 0x0Fu);
    const bool spectating_dock = replay_dock_state.visible;
    const int followed_seat = static_cast<int>(replay_dock_state.follow_target);
    auto seat_is_highlighted = [&](uint8_t seat) noexcept -> bool {
        return spectating_dock
            ? (followed_seat >= 0 && followed_seat == static_cast<int>(seat))
            : (seat == params.local_team);
    };
    auto seat_is_you = [&](uint8_t seat) noexcept -> bool {
        return !spectating_dock && (seat == params.local_team);
    };

    struct VisibleGroup {
        uint8_t group_index{0u};
        Layout::ScoreGroup group{};
    };
    std::array<VisibleGroup, 4> visible{};
    uint8_t visible_count = 0u;
    for (uint8_t i = 0; i < layout.score_group_count; ++i) {
        const Layout::ScoreGroup& g = layout.score_groups[i];
        if (g.is_allied) {
            visible[visible_count++] = VisibleGroup{i, g};
        } else {
            const bool exists = (g.team_a < 4u) && (((masked_roster >> g.team_a) & 1u) != 0u);
            if (!exists) continue;
            visible[visible_count++] = VisibleGroup{i, g};
        }
    }
    if (visible_count == 0u) return;

    auto resolve_seat_name = [&](uint8_t seat) -> std::string {
        std::string raw;
        if (params.team_names != nullptr && seat < params.team_names->size()) {
            raw = trim_spaces((*params.team_names)[seat]);
        }
        if (raw.empty() && seat_is_you(seat) && !params.player_name.empty()) {
            raw = trim_spaces(params.player_name);
        }
        if (raw.empty() && spectating_dock && seat < replay_dock_state.team_names.size()) {
            raw = trim_spaces(replay_dock_state.team_names[seat]);
        }
        if (raw.empty()) {
            raw = std::string(team_colors::color_name(seat, custom));
        }
        return raw;
    };

    auto format_individual_score = [&](uint8_t seat, bool is_allied, bool active) -> std::string {
        if (!active) return "Out";
        if (world.has_individual_scores) {
            const int32_t s = (seat < world.player_individual_scores.size())
                ? std::clamp(world.player_individual_scores[seat], -999999, 999999) : 0;
            return std::to_string(s);
        }
        if (!is_allied) {
            const int32_t s = (seat < world.player_scores.size())
                ? std::clamp(world.player_scores[seat], 0, 999999) : 0;
            return std::to_string(s);
        }
        return "-";
    };

    auto format_team_score = [&](uint8_t team_a) -> std::string {
        const int32_t s = (team_a < world.player_scores.size())
            ? std::clamp(world.player_scores[team_a], 0, 999999) : 0;
        return std::to_string(s);
    };

    // Measure text extents so names & scores breathe cleanly without overlap at any resolution.
    int32_t max_score_w = renderer.get_text_width("Out", FontSize::Px10);
    int32_t max_name_w = 0;
    auto measure_seat = [&](uint8_t seat, bool is_allied, bool active) {
        const std::string base = resolve_seat_name(seat);
        const std::string full = seat_is_you(seat) ? (base + " (You)") : base;
        max_name_w = std::max(max_name_w, renderer.get_text_width(full, FontSize::Px12));
        const std::string sc = format_individual_score(seat, is_allied, active);
        const FontSize sc_font = active ? FontSize::Px12 : FontSize::Px10;
        max_score_w = std::max(max_score_w, renderer.get_text_width(sc, sc_font));
    };
    for (uint8_t idx = 0; idx < visible_count; ++idx) {
        const Layout::ScoreGroup& g = visible[idx].group;
        if (g.is_allied) {
            measure_seat(g.team_a, true, true);
            measure_seat(g.team_b, true, true);
            if (g.has_third()) measure_seat(g.team_c, true, true);
            const std::string ts = format_team_score(g.team_a);
            max_score_w = std::max(max_score_w, renderer.get_text_width(ts, FontSize::Px10));
        } else {
            measure_seat(g.team_a, false, g.active);
        }
    }

    const int32_t canvas_w = std::max(layout.canvas.w, ScreenLayout::kClassicWidth);
    const bool compact = (canvas_w < 760);
    const int32_t score_col_w = std::max(32, max_score_w);
    const int32_t min_card_w = compact ? 196 : 216;
    const int32_t max_card_w = std::min(compact ? 228 : 254, std::max(160, canvas_w - 12));
    const int32_t desired_w = 6 + 20 + max_name_w + 12 + score_col_w + 7 + 6;
    const int32_t card_w = std::clamp(std::max(min_card_w, desired_w),
                                      std::min(min_card_w, max_card_w), max_card_w);

    constexpr int32_t kHeaderH = 20;
    constexpr int32_t kPadTop = 6;
    constexpr int32_t kPadBottom = 6;
    constexpr int32_t kAlliedRowH = 19;
    constexpr int32_t kAlliedFootH = 16;
    constexpr int32_t kSoloRowH = 21;
    constexpr int32_t kGroupGap = 5;
    auto allied_block_h = [](const Layout::ScoreGroup& g) noexcept -> int32_t {
        const int32_t members = g.has_third() ? 3 : 2;
        return 1 + members * (kAlliedRowH + 1) + kAlliedFootH + 1;
    };

    int32_t body_h = 0;
    for (uint8_t idx = 0; idx < visible_count; ++idx) {
        body_h += visible[idx].group.is_allied ? allied_block_h(visible[idx].group) : kSoloRowH;
        if (idx + 1u < visible_count) body_h += kGroupGap;
    }
    const int32_t card_h = kHeaderH + 1 + kPadTop + body_h + kPadBottom;

    const int32_t card_y = layout.top_bar.bottom() + 6;
    const int32_t card_x = std::clamp(layout.top_bar.right() - card_w, 6, std::max(6, canvas_w - 6 - card_w));
    const LayoutRect card{card_x, card_y, card_w, card_h};

    // Outer drop shadow + frosted dark slate card.
    renderer.fill_rect(card.x - 1, card.y - 1, card.w + 2, card.h + 2, ColorRGBA{3, 6, 10, 195});
    renderer.fill_rect(card.x + 1, card.bottom(), card.w - 2, 3, ColorRGBA{3, 5, 8, 130});
    renderer.fill_rect(card.x, card.y, card.w, card.h, ColorRGBA{12, 17, 22, 236});
    backyard::surface(renderer, card);
    renderer.draw_rect(card.x, card.y, card.w, card.h, ColorRGBA{165, 185, 208, 95});
    if (card.w > 4) {
        renderer.fill_rect(card.x + 1, card.y + 1, card.w - 2, 1, ColorRGBA{255, 255, 255, 34});
    }

    // Compact header strip.
    renderer.fill_rect(card.x + 1, card.y + 2, card.w - 2, kHeaderH - 2, ColorRGBA{8, 12, 17, 156});
    const int32_t hdr_ty = card.y + 1 + (kHeaderH - font_cell_height(FontSize::Px10)) / 2;
    const int32_t bx = card.x + 6;
    const int32_t bw = card.w - 12;
    const int32_t score_right = bx + bw - 7;
    const char* right_hdr = "PTS";
    const int32_t right_hdr_w = renderer.get_text_width(right_hdr, FontSize::Px10);
    const int32_t title_max_w = std::max(40, (score_right - right_hdr_w - 8) - (card.x + 8));
    renderer.draw_text_squeezed("INDIVIDUAL SCORES", card.x + 8, hdr_ty,
                                ColorRGBA{168, 186, 206, 232}, FontSize::Px10, title_max_w);
    renderer.draw_text(right_hdr, score_right - right_hdr_w, hdr_ty,
                       ColorRGBA{128, 146, 166, 205}, FontSize::Px10);
    renderer.fill_rect(card.x + 1, card.y + kHeaderH, card.w - 2, 1, ColorRGBA{148, 166, 186, 54});

    const int32_t name_x = bx + 20;
    const int32_t max_name_w_box = std::max(36, (score_right - score_col_w - 10) - name_x);
    const int32_t th12 = font_cell_height(FontSize::Px12);
    const int32_t th10 = font_cell_height(FontSize::Px10);

    int32_t cy = card.y + kHeaderH + 1 + kPadTop;
    for (uint8_t idx = 0; idx < visible_count; ++idx) {
        const VisibleGroup& vg = visible[idx];
        const Layout::ScoreGroup& g = vg.group;
        const bool group_hovered = (hovered_score_group == static_cast<int8_t>(vg.group_index));

        if (g.is_allied) {
            const bool group_local = seat_is_highlighted(g.team_a) || seat_is_highlighted(g.team_b) ||
                                     (g.has_third() && seat_is_highlighted(g.team_c));
            const ColorRGBA col_a = team_colors::accent(g.team_a, custom);
            const ColorRGBA col_b = team_colors::accent(g.team_b, custom);
            const ColorRGBA col_c = g.has_third() ? team_colors::accent(g.team_c, custom) : col_b;
            const int32_t block_h = allied_block_h(g);

            const ColorRGBA box_bg = group_hovered
                ? ColorRGBA{26, 36, 48, 226}
                : ColorRGBA{16, 23, 31, 198};
            const ColorRGBA box_border = group_hovered
                ? (group_local ? ColorRGBA{255, 224, 128, 240} : ColorRGBA{198, 218, 240, 190})
                : (group_local ? with_alpha(kAmber, 125u) : ColorRGBA{140, 160, 184, 62});
            renderer.fill_rect(bx, cy, bw, block_h, box_bg);

            auto draw_allied_member = [&](uint8_t seat, int32_t row_y, ColorRGBA accent_col) {
                const bool is_you = seat_is_you(seat);
                const bool is_hi = seat_is_highlighted(seat);
                if (is_hi) {
                    renderer.fill_rect(bx + 3, row_y, bw - 4, kAlliedRowH, ColorRGBA{240, 188, 86, 20});
                }
                renderer.fill_rect(bx + 1, row_y, 2, kAlliedRowH, accent_col);
                draw_team_dot(renderer, bx + 11, row_y + kAlliedRowH / 2, seat, false, custom);

                const std::string label = fit_player_label(renderer, resolve_seat_name(seat), is_you, max_name_w_box);
                const ColorRGBA name_col = is_hi ? ColorRGBA{255, 234, 168, 255} : kTextPrimary;
                const int32_t text_y = row_y + (kAlliedRowH - th12) / 2;
                renderer.draw_text_squeezed(label, name_x, text_y, name_col, FontSize::Px12, max_name_w_box);

                const std::string sc = format_individual_score(seat, true, true);
                const int32_t sc_w = std::min(score_col_w, renderer.get_text_width(sc, FontSize::Px12));
                renderer.draw_text_squeezed(sc, score_right - sc_w, text_y,
                                            ColorRGBA{255, 255, 255, 255}, FontSize::Px12, score_col_w);
            };

            int32_t row_y = cy + 1;
            draw_allied_member(g.team_a, row_y, col_a);
            row_y += kAlliedRowH;
            renderer.fill_rect(bx + 4, row_y, bw - 8, 1, ColorRGBA{148, 166, 186, 28});
            row_y += 1;
            draw_allied_member(g.team_b, row_y, col_b);
            row_y += kAlliedRowH;
            if (g.has_third()) {
                renderer.fill_rect(bx + 4, row_y, bw - 8, 1, ColorRGBA{148, 166, 186, 28});
                row_y += 1;
                draw_allied_member(g.team_c, row_y, col_c);
                row_y += kAlliedRowH;
            }
            renderer.fill_rect(bx + 1, row_y, bw - 2, 1, ColorRGBA{148, 166, 186, 46});
            const int32_t foot_y = row_y + 1;

            // Subtle combined team subtotal strip.
            renderer.fill_rect(bx + 1, foot_y, bw - 2, kAlliedFootH, ColorRGBA{9, 13, 19, 212});
            const int32_t tick_y = foot_y + (kAlliedFootH - 3) / 2;
            if (g.has_third()) {
                renderer.fill_rect(bx + 6, tick_y, 3, 3, col_a);
                renderer.fill_rect(bx + 9, tick_y, 3, 3, col_b);
                renderer.fill_rect(bx + 12, tick_y, 3, 3, col_c);
            } else {
                renderer.fill_rect(bx + 7, tick_y, 4, 3, col_a);
                renderer.fill_rect(bx + 11, tick_y, 4, 3, col_b);
            }
            const int32_t foot_ty = foot_y + (kAlliedFootH - th10) / 2;
            const ColorRGBA team_lbl_col = group_local
                ? ColorRGBA{236, 198, 112, 238}
                : ColorRGBA{164, 182, 202, 225};
            renderer.draw_text("Team", name_x, foot_ty, team_lbl_col, FontSize::Px10);

            const std::string total_str = format_team_score(g.team_a);
            const int32_t total_w = std::min(score_col_w, renderer.get_text_width(total_str, FontSize::Px10));
            const ColorRGBA total_col = group_local
                ? ColorRGBA{255, 228, 140, 255}
                : ColorRGBA{218, 230, 244, 245};
            renderer.draw_text_squeezed(total_str, score_right - total_w, foot_ty, total_col, FontSize::Px10, score_col_w);

            renderer.draw_rect(bx, cy, bw, block_h, box_border);
            cy += block_h;
        } else {
            const uint8_t t = g.team_a;
            const bool active = g.active;
            const bool is_you = seat_is_you(t);
            const bool is_hi = seat_is_highlighted(t);
            const ColorRGBA col_t = team_colors::accent(t, custom);

            if (group_hovered) {
                renderer.fill_rect(bx, cy, bw, kSoloRowH, ColorRGBA{26, 36, 48, 224});
            } else {
                renderer.fill_rect(bx, cy, bw, kSoloRowH,
                                   ColorRGBA{16, 22, 30, active ? uint8_t{172} : uint8_t{120}});
                if (is_hi && active) {
                    renderer.fill_rect(bx + 3, cy + 1, bw - 4, kSoloRowH - 2,
                                       ColorRGBA{col_t.r, col_t.g, col_t.b, 26});
                }
            }

            const ColorRGBA stripe_col = active ? col_t : ColorRGBA{80, 90, 104, 130};
            renderer.fill_rect(bx + 1, cy + 1, 2, kSoloRowH - 2, stripe_col);
            draw_team_dot(renderer, bx + 11, cy + kSoloRowH / 2, t, !active, custom);

            const std::string label = fit_player_label(renderer, resolve_seat_name(t), is_you, max_name_w_box);
            const ColorRGBA name_col = !active
                ? ColorRGBA{128, 140, 154, 185}
                : (is_hi ? ColorRGBA{255, 234, 168, 255} : kTextPrimary);
            const int32_t text_y = cy + (kSoloRowH - th12) / 2;
            renderer.draw_text_squeezed(label, name_x, text_y, name_col, FontSize::Px12, max_name_w_box);

            const std::string sc = format_individual_score(t, false, active);
            if (active) {
                const int32_t sc_w = std::min(score_col_w, renderer.get_text_width(sc, FontSize::Px12));
                renderer.draw_text_squeezed(sc, score_right - sc_w, text_y,
                                            ColorRGBA{255, 255, 255, 255}, FontSize::Px12, score_col_w);
            } else {
                const int32_t sc_w = std::min(score_col_w, renderer.get_text_width(sc, FontSize::Px10));
                const int32_t out_y = cy + (kSoloRowH - th10) / 2;
                renderer.draw_text_squeezed(sc, score_right - sc_w, out_y,
                                            ColorRGBA{146, 158, 172, 190}, FontSize::Px10, score_col_w);
            }

            const ColorRGBA row_border = group_hovered
                ? (is_hi ? ColorRGBA{255, 224, 128, 240} : ColorRGBA{196, 216, 238, 180})
                : (is_hi ? with_alpha(kAmber, 128u) : ColorRGBA{140, 158, 178, active ? uint8_t{48} : uint8_t{26}});
            renderer.draw_rect(bx, cy, bw, kSoloRowH, row_border);
            cy += kSoloRowH;
        }

        if (idx + 1u < visible_count) {
            cy += kGroupGap;
        }
    }
}

}  // namespace

void Hud3D::render(IRenderer& renderer,
                   const sim::WorldState& world,
                   const RenderParams& params,
                   const std::function<void(const LayoutRect&)>& draw_radar_fn) {
    size_t chat_count = 0u;
    uint32_t newest_chat_ms = 0u;
    if (params.chat_items != nullptr && !params.chat_items->empty()) {
        chat_count = params.chat_items->size();
        for (const ChatItem& item : *params.chat_items) {
            if (item.posted_ms > newest_chat_ms) newest_chat_ms = item.posted_ms;
        }
    }
    sync_chat_activity(params.now_ms, chat_count, newest_chat_ms, !params.chat_input.empty());

    // Keep top-bar alliance grouping strictly in sync with live world state (never render stale grouping).
    const uint8_t masked_roster = static_cast<uint8_t>(params.roster_mask & 0x0Fu);
    if (score_alliances_ != world.player_alliances ||
        score_alliance_masks_ != world.player_alliance_masks ||
        score_roster_mask_ != masked_roster ||
        score_dropped_mask_ != world.dropped_mask) {
        score_alliances_ = world.player_alliances;
        score_alliance_masks_ = world.player_alliance_masks;
        score_roster_mask_ = masked_roster;
        score_dropped_mask_ = world.dropped_mask;
        if (layout_.canvas.w > 0) {
            layout_.compute_top_bar(&score_alliances_, score_roster_mask_, score_dropped_mask_, &score_alliance_masks_);
            if (hovered_score_group_ >= static_cast<int8_t>(layout_.score_group_count)) {
                hovered_score_group_ = -1;
            }
        }
    }

    const bool animating_in = entrance_progress_ < 0.999f;
    const bool show_score_popover = (scores_hovered_ || score_tab_held_) && !animating_in && !params.menu_latched &&
                                    !params.modal_open && layout_.score_group_count > 0u;
    const float off = animating_in ? (1.0f - std::clamp(entrance_progress_, 0.0f, 1.0f)) : 0.0f;
    const int32_t hud_alpha = animating_in
        ? std::clamp(static_cast<int32_t>(std::lround(255.0f * std::clamp(entrance_progress_, 0.0f, 1.0f))), 0, 255)
        : 255;
    if (animating_in) {
        renderer.set_alpha_scale(hud_alpha);
    }

    // 1. Unified Top-Right League-of-Legends-Style Compact Widget (Grouped/Solo Team Scores | Timer | Procedural Gear Button)
    {
        if (animating_in) renderer.set_origin(0, -static_cast<int32_t>(std::lround(24.0f * off)));
        const LayoutRect& tb = layout_.top_bar;
        draw_framed_panel(renderer, tb, kPanelFill, kPanelBorder);

        const bool spectating_dock = replay_dock_state_.visible;
        const int followed_seat = static_cast<int>(replay_dock_state_.follow_target);
        auto seat_is_local = [&](uint8_t seat) noexcept -> bool {
            return spectating_dock
                ? (followed_seat >= 0 && followed_seat == static_cast<int>(seat))
                : (seat == params.local_team);
        };

        for (uint8_t i = 0; i < layout_.score_group_count; ++i) {
            const Layout::ScoreGroup& g = layout_.score_groups[i];
            const LayoutRect& pr = layout_.score_pills[i];
            const bool pill_hovered = scores_hovered_ && show_score_popover && (hovered_score_group_ == static_cast<int8_t>(i));

            if (g.is_allied) {
                const bool is_local = seat_is_local(g.team_a) || seat_is_local(g.team_b) ||
                                      (g.has_third() && seat_is_local(g.team_c));
                const ColorRGBA col_a = team_colors::accent(g.team_a, custom_team_colors_);
                const ColorRGBA col_b = team_colors::accent(g.team_b, custom_team_colors_);
                const ColorRGBA col_c = g.has_third() ? team_colors::accent(g.team_c, custom_team_colors_) : col_b;
                const int32_t ix = pr.x + 1;
                const int32_t iy = pr.y + 1;
                const int32_t iw = std::max(0, pr.w - 2);
                const int32_t ih = std::max(0, pr.h - 2);

                // Dark glass base + seamless split multi-color glass fill (2-way or 3-way).
                // Classic Black (unoverridden seat 3) uses a deeper obsidian-slate wash so it reads as Black rather than pale gray.
                auto split_wash_color = [&](uint8_t seat, ColorRGBA accent_col) noexcept -> ColorRGBA {
                    if (seat == 3u && !custom_team_colors_[3].has_value()) {
                        return ColorRGBA{84, 92, 108, 66};
                    }
                    return with_alpha(accent_col, 60u);
                };
                renderer.fill_rect(ix, iy, iw, ih, ColorRGBA{10, 14, 19, 222});
                if (g.has_third()) {
                    const int32_t w1 = iw / 3;
                    const int32_t w2 = iw / 3;
                    const int32_t w3 = iw - w1 - w2;
                    renderer.fill_rect(ix, iy, w1, ih, split_wash_color(g.team_a, col_a));
                    renderer.fill_rect(ix + w1, iy, w2, ih, split_wash_color(g.team_b, col_b));
                    renderer.fill_rect(ix + w1 + w2, iy, w3, ih, split_wash_color(g.team_c, col_c));
                    if (ih >= 4) {
                        renderer.fill_rect(ix, iy, w1, 2, with_alpha(col_a, 240u));
                        renderer.fill_rect(ix + w1, iy, w2, 2, with_alpha(col_b, 240u));
                        renderer.fill_rect(ix + w1 + w2, iy, w3, 2, with_alpha(col_c, 240u));
                        renderer.fill_rect(ix, pr.bottom() - 2, w1, 1, with_alpha(col_a, 145u));
                        renderer.fill_rect(ix + w1, pr.bottom() - 2, w2, 1, with_alpha(col_b, 145u));
                        renderer.fill_rect(ix + w1 + w2, pr.bottom() - 2, w3, 1, with_alpha(col_c, 145u));
                    }
                } else {
                    const int32_t half_w = iw / 2;
                    const int32_t right_w = iw - half_w;
                    renderer.fill_rect(ix, iy, half_w, ih, split_wash_color(g.team_a, col_a));
                    renderer.fill_rect(ix + half_w, iy, right_w, ih, split_wash_color(g.team_b, col_b));
                    if (ih >= 4) {
                        renderer.fill_rect(ix, iy, half_w, 2, with_alpha(col_a, 240u));
                        renderer.fill_rect(ix + half_w, iy, right_w, 2, with_alpha(col_b, 240u));
                        renderer.fill_rect(ix, pr.bottom() - 2, half_w, 1, with_alpha(col_a, 145u));
                        renderer.fill_rect(ix + half_w, pr.bottom() - 2, right_w, 1, with_alpha(col_b, 145u));
                    }
                }
                if (pill_hovered) {
                    renderer.fill_rect(ix, iy, iw, ih, ColorRGBA{255, 255, 255, 24});
                }

                // Warm gold highlight for local/followed alliance, clean crisp border for enemy alliances.
                const ColorRGBA border_col = pill_hovered
                    ? (is_local ? ColorRGBA{255, 224, 128, 255} : ColorRGBA{222, 236, 252, 220})
                    : (is_local ? with_alpha(kAmber, 225u) : ColorRGBA{175, 196, 218, 120});
                renderer.draw_rect(pr.x, pr.y, pr.w, pr.h, border_col);

                // Linked team dots (2 or 3) with crisp 2 px bright link bridge(s).
                const int32_t dot_cy = pr.y + pr.h / 2;
                const int32_t dot_a_x = pr.x + 7;
                const int32_t dot_b_x = pr.x + 17;
                const int32_t dot_c_x = pr.x + 27;
                const ColorRGBA link_col = is_local ? ColorRGBA{255, 226, 136, 245} : ColorRGBA{222, 234, 248, 235};
                draw_team_dot(renderer, dot_a_x, dot_cy, g.team_a, false, custom_team_colors_);
                draw_team_dot(renderer, dot_b_x, dot_cy, g.team_b, false, custom_team_colors_);
                const int32_t bridge1_x = dot_a_x + 3;
                const int32_t bridge1_w = std::max(2, (dot_b_x - 3) - bridge1_x);
                renderer.fill_rect(bridge1_x, dot_cy - 2, bridge1_w, 4, ColorRGBA{4, 7, 10, 230});
                renderer.fill_rect(bridge1_x, dot_cy - 1, bridge1_w, 2, link_col);
                int32_t last_dot_x = dot_b_x;
                if (g.has_third()) {
                    draw_team_dot(renderer, dot_c_x, dot_cy, g.team_c, false, custom_team_colors_);
                    const int32_t bridge2_x = dot_b_x + 3;
                    const int32_t bridge2_w = std::max(2, (dot_c_x - 3) - bridge2_x);
                    renderer.fill_rect(bridge2_x, dot_cy - 2, bridge2_w, 4, ColorRGBA{4, 7, 10, 230});
                    renderer.fill_rect(bridge2_x, dot_cy - 1, bridge2_w, 2, link_col);
                    last_dot_x = dot_c_x;
                }

                // world.player_scores[team_a] ALREADY holds the combined allied score (get_display_score; never double-add).
                const int32_t score = (g.team_a < world.player_scores.size())
                    ? std::clamp(world.player_scores[g.team_a], 0, 999999) : 0;
                const std::string score_str = std::to_string(score);
                const int32_t right_limit = pr.right() - 3;
                const int32_t text_min_x = last_dot_x + 7;
                const int32_t avail_w = std::max(10, right_limit - text_min_x);
                const int32_t sw = std::min(avail_w, renderer.get_text_width(score_str, FontSize::Px12));
                const int32_t sy = pr.y + (pr.h - font_cell_height(FontSize::Px12)) / 2;
                renderer.draw_text_squeezed(score_str, right_limit - sw, sy, ColorRGBA{255, 255, 255, 255}, FontSize::Px12, avail_w);
            } else {
                const uint8_t t = g.team_a;
                const bool active_team = g.active;
                const bool is_local = seat_is_local(t);

                if (is_local) {
                    const ColorRGBA ta = team_colors::accent(t, custom_team_colors_);
                    renderer.fill_rect(pr.x, pr.y, pr.w, pr.h,
                                       ColorRGBA{ta.r, ta.g, ta.b, pill_hovered ? uint8_t{64} : uint8_t{38}});
                    renderer.draw_rect(pr.x, pr.y, pr.w, pr.h,
                                       pill_hovered ? ColorRGBA{255, 224, 128, 255} : with_alpha(kAmber, 215));
                    renderer.fill_rect(pr.x + 1, pr.y + 1, pr.w - 2, 1, ta);
                } else {
                    renderer.fill_rect(pr.x, pr.y, pr.w, pr.h,
                                       pill_hovered
                                           ? ColorRGBA{26, 36, 48, active_team ? uint8_t{208} : uint8_t{140}}
                                           : ColorRGBA{9, 13, 18, active_team ? uint8_t{152} : uint8_t{92}});
                    renderer.draw_rect(pr.x, pr.y, pr.w, pr.h,
                                       pill_hovered
                                           ? ColorRGBA{204, 220, 238, active_team ? uint8_t{168} : uint8_t{92}}
                                           : ColorRGBA{140, 158, 178, active_team ? uint8_t{40} : uint8_t{20}});
                }

                draw_team_dot(renderer, pr.x + 7, pr.y + pr.h / 2, t, !active_team, custom_team_colors_);

                const int32_t score = (t < world.player_scores.size()) ? std::clamp(world.player_scores[t], 0, 999999) : 0;
                const std::string score_str = active_team ? std::to_string(score) : "-";
                const int32_t right_limit = pr.right() - 3;
                const int32_t avail_w = std::max(10, right_limit - (pr.x + 13));
                const int32_t sw = std::min(avail_w, renderer.get_text_width(score_str, FontSize::Px12));
                const int32_t sy = pr.y + (pr.h - font_cell_height(FontSize::Px12)) / 2;
                const ColorRGBA scol = is_local ? ColorRGBA{255, 255, 255, 255}
                                                : (active_team ? kTextPrimary : kTextMuted);
                renderer.draw_text_squeezed(score_str, right_limit - sw, sy, scol, FontSize::Px12, avail_w);
            }
        }

        const int32_t div1_x = (layout_.score_group_count > 0u)
            ? (layout_.score_pills[layout_.score_group_count - 1u].right() + 4)
            : (layout_.timer_rect.x - 5);
        renderer.fill_rect(div1_x, tb.y + 5, 1, tb.h - 10, kDivider);

        const uint32_t total_sec = world.match_time_remaining_ms / 1000u;
        char timer_buf[16];
        std::snprintf(timer_buf, sizeof(timer_buf), "%u:%02u", total_sec / 60u, total_sec % 60u);
        const LayoutRect& tr = layout_.timer_rect;
        const int32_t tw = std::min(tr.w, renderer.get_text_width(timer_buf, FontSize::Px12));
        const int32_t ty = tr.y + (tr.h - font_cell_height(FontSize::Px12)) / 2;
        renderer.draw_text_squeezed(timer_buf, tr.x + (tr.w - tw) / 2, ty, kTextPrimary, FontSize::Px12, tr.w);

        const int32_t div2_x = tr.right() + 4;
        renderer.fill_rect(div2_x, tb.y + 5, 1, tb.h - 10, kDivider);

        draw_gear_button(renderer, layout_.btn_options,
                         hovered_ == Control::Options, pressed_ == Control::Options, params.menu_latched);

        // 1b. Ultra-compact top-right real 3D `lunchbox.glb` carrying badge (zero "Carrying Food" text!)
        const SelectedCarrySummary carry = summarize_selected_carrying(world, params);
        const bool show_carry = (carry.carrying_count > 0u && carry.selected_friendly > 0u);
        int32_t carry_right_shift = 0;
        if (show_carry) {
            const bool group_mode = (carry.selected_friendly >= 2u);
            const LayoutRect& badge = group_mode ? layout_.carry_badge_group : layout_.carry_badge_single;
            const LayoutRect& well = group_mode ? layout_.carry_icon_group : layout_.carry_icon_single;
            carry_right_shift = badge.w + 6;
            draw_framed_panel(renderer, badge, ColorRGBA{12, 17, 22, 218}, with_alpha(kAmber, 210));
            if (badge.w > 4) {
                renderer.fill_rect(badge.x + 2, badge.bottom() - 2, badge.w - 4, 1, with_alpha(kAmber, 95));
            }
            renderer.fill_rect(well.x, well.y, well.w, well.h, ColorRGBA{8, 12, 17, 132});
            renderer.draw_hud_lunchbox_icon(well, static_cast<float>(params.now_ms) * 0.001f);
            if (group_mode) {
                const int32_t div_x = well.right() + 2;
                renderer.fill_rect(div_x, badge.y + 6, 1, badge.h - 12, kDivider);
                const std::string frac = std::to_string(carry.carrying_count) + "/" +
                                         std::to_string(carry.selected_friendly);
                const int32_t tx_min = div_x + 3;
                const int32_t avail_w = std::max(12, badge.right() - 4 - tx_min);
                const int32_t fw = std::min(avail_w, renderer.get_text_width(frac, FontSize::Px14));
                const int32_t fy = badge.y + (badge.h - font_cell_height(FontSize::Px14)) / 2;
                renderer.draw_text_squeezed(frac, tx_min + (avail_w - fw) / 2, fy,
                                            ColorRGBA{255, 246, 216, 255}, FontSize::Px14, avail_w);
            }
        }

        // 1c. Ultra-compact top-right real 3D Power-Up class badge for selected specialized ants (Issue #214)
        const SelectedPowerupSummary pu = summarize_selected_powerup(world, params);
        if (pu.dominant_type >= 1u && pu.dominant_type <= 5u && pu.selected_friendly > 0u) {
            const bool group_mode = (pu.selected_friendly >= 2u);
            LayoutRect badge = group_mode ? layout_.powerup_badge_group : layout_.powerup_badge_single;
            LayoutRect well = group_mode ? layout_.powerup_icon_group : layout_.powerup_icon_single;
            badge.x -= carry_right_shift;
            well.x -= carry_right_shift;
            const ColorRGBA accent = powerup_badge_accent(pu.dominant_type);
            draw_framed_panel(renderer, badge, ColorRGBA{12, 17, 22, 218}, with_alpha(accent, 215));
            if (badge.w > 4) {
                renderer.fill_rect(badge.x + 2, badge.bottom() - 2, badge.w - 4, 1, with_alpha(accent, 105));
            }
            renderer.fill_rect(well.x, well.y, well.w, well.h, ColorRGBA{8, 12, 17, 138});
            renderer.draw_hud_powerup_icon(well, pu.dominant_type, static_cast<float>(params.now_ms) * 0.001f);
            if (group_mode) {
                const int32_t div_x = well.right() + 2;
                renderer.fill_rect(div_x, badge.y + 6, 1, badge.h - 12, kDivider);
                const std::string count_txt = (pu.dominant_count == pu.selected_friendly)
                    ? std::to_string(pu.dominant_count)
                    : (std::to_string(pu.dominant_count) + "/" + std::to_string(pu.selected_friendly));
                const int32_t tx_min = div_x + 3;
                const int32_t avail_w = std::max(12, badge.right() - 4 - tx_min);
                const int32_t fw = std::min(avail_w, renderer.get_text_width(count_txt, FontSize::Px14));
                const int32_t fy = badge.y + (badge.h - font_cell_height(FontSize::Px14)) / 2;
                renderer.draw_text_squeezed(count_txt, tx_min + (avail_w - fw) / 2, fy,
                                            ColorRGBA{255, 246, 216, 255}, FontSize::Px14, avail_w);
            }
        }
    }

    // 2. Bottom-Left Auto-Hiding Translucent Chat Feed + Toggleable LoL-Style Input Bar
    if (chat_visible_) {
        if (animating_in) renderer.set_origin(0, static_cast<int32_t>(std::lround(32.0f * off)));
        if (chat_panel_active()) {
            const float eff_alpha = chat_input_open_ ? 1.0f : chat_alpha_;
            const int32_t chat_scale = std::clamp(
                static_cast<int32_t>(std::lround(static_cast<float>(hud_alpha) * eff_alpha)), 0, 255);
            const bool fade_chat = (chat_scale != hud_alpha);
            if (fade_chat) renderer.set_alpha_scale(chat_scale);

            const bool active_chat = chat_input_open_ || chat_hovered_ || !params.chat_input.empty();
            const uint8_t panel_alpha = active_chat ? uint8_t{208} : uint8_t{168};
            draw_framed_panel(renderer, layout_.chat_panel, ColorRGBA{14, 19, 24, panel_alpha});

            const LayoutRect& feed = layout_.chat_feed;
            if (params.chat_items != nullptr && !params.chat_items->empty()) {
                struct RenderedLine {
                    std::string text;
                    ColorRGBA color;
                };
                const int32_t line_h = font_cell_height(FontSize::Px12) + 1;
                const size_t max_lines = static_cast<size_t>(std::max(1, feed.h / line_h));
                std::vector<RenderedLine> lines;
                const size_t n = params.chat_items->size();
                const size_t start = (n > 8) ? (n - 8) : 0;
                for (size_t idx = start; idx < n; ++idx) {
                    const ChatItem& item = (*params.chat_items)[idx];
                    const uint32_t age_ms = (params.now_ms >= item.posted_ms) ? (params.now_ms - item.posted_ms) : 0u;
                    uint8_t fade = 255;
                    if (!active_chat) {
                        if (age_ms > 20000u) fade = 148;
                        else if (age_ms > 10000u) fade = static_cast<uint8_t>(255u - ((age_ms - 10000u) * 107u) / 10000u);
                    }
                    ColorRGBA hdr_col = kAmber;
                    if (item.color <= 3) {
                        const uint8_t team_idx = static_cast<uint8_t>(3u - (item.color & 3u));
                        hdr_col = team_colors::accent(team_idx, custom_team_colors_);
                    } else if (item.color == 4) {
                        hdr_col = kAmber;
                    }
                    const std::string combined = item.header.empty() ? item.body : (item.header + " " + item.body);
                    const auto wrapped = wrap_label_text(renderer, combined, std::max(40, feed.w - 4), FontSize::Px12);
                    for (size_t li = 0; li < wrapped.size(); ++li) {
                        const ColorRGBA col = (item.color == 4)
                            ? with_alpha(kAmber, fade)
                            : (item.color <= 3 ? with_alpha(hdr_col, fade) : with_alpha(kTextPrimary, fade));
                        lines.push_back(RenderedLine{wrapped[li], col});
                    }
                }
                if (lines.size() > max_lines) {
                    lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(lines.size() - max_lines));
                }
                renderer.set_clip_rect(feed.x, feed.y, feed.w, feed.h);
                int32_t y = feed.bottom() - static_cast<int32_t>(lines.size()) * line_h;
                for (const auto& rl : lines) {
                    renderer.draw_text(rl.text, feed.x + 2, y, rl.color, FontSize::Px12);
                    y += line_h;
                }
                renderer.clear_clip_rect();
            } else {
                renderer.draw_text("Battlefield comms ready.", feed.x + 4, feed.bottom() - 16, kTextMuted, FontSize::Px12);
            }

            if (params.chat_writable && chat_input_open_) {
                const bool to_team = chat_target_team(params.is_on_team);
                const ColorRGBA channel_accent = to_team ? kAllyBadgeText : kAmber;
                draw_framed_button(renderer, layout_.btn_chat_all, "All",
                                  hovered_ == Control::ChatAll, pressed_ == Control::ChatAll, !to_team,
                                  true, FontSize::Px10, kAmber);
                draw_framed_button(renderer, layout_.btn_chat_team, "Team",
                                  hovered_ == Control::ChatTeam, pressed_ == Control::ChatTeam, to_team,
                                  params.is_on_team, FontSize::Px10, kAllyBadgeText);

                const LayoutRect& inp = layout_.chat_input;
                renderer.fill_rect(inp.x, inp.y, inp.w, inp.h, kPanelDeep);
                renderer.draw_rect(inp.x, inp.y, inp.w, inp.h, with_alpha(channel_accent, 195));
                const int32_t iy = inp.y + (inp.h - font_cell_height(FontSize::Px12)) / 2;
                if (params.chat_input.empty()) {
                    const std::string prompt = to_team ? "Team: Type message..." : "All: Type message...";
                    renderer.draw_text_squeezed(prompt, inp.x + 5, iy, kTextMuted, FontSize::Px12,
                                                std::max(10, inp.w - 10));
                    if (params.chat_caret_visible) {
                        renderer.fill_rect(inp.x + 4, inp.y + 4, 1, inp.h - 8, with_alpha(channel_accent, 215));
                    }
                } else {
                    draw_edit_line(renderer, params.chat_input, inp.x + 5, iy, std::max(10, inp.w - 10),
                                   true, params.chat_caret_visible, kTextPrimary, FontSize::Px12, layout_.canvas.w);
                }
            }
            if (fade_chat) renderer.set_alpha_scale(hud_alpha);
        } else {
            draw_chat_chip(renderer, layout_.chat_chip, params.chat_writable, chip_hovered_);
        }
    }

    // 3. Bottom-Center Anthill Card:
    //    - Active player own anthill (`hatch_visible_ == true`): Own-Anthill card + Hatch button.
    //    - Spectator / Replay (`view_only` && any colony anthill clicked, `hatch_visible_ == false`):
    //      Read-only colony egg readout card (colony name/color + live remaining egg count + 9-pip bar; NO Hatch button).
    if (selection_visible_ && (hatch_visible_ || (params.view_only && params.selected_base_team_id >= 0 && params.selected_base_team_id < 4))) {
        if (animating_in) renderer.set_origin(0, static_cast<int32_t>(std::lround(28.0f * off)));
        const LayoutRect& card = layout_.selection_card;
        const bool spectator_inspect = !hatch_visible_;
        const uint8_t card_team = spectator_inspect
            ? static_cast<uint8_t>(params.selected_base_team_id)
            : params.local_team;
        const ColorRGBA team_acc = team_colors::accent(card_team, custom_team_colors_);
        draw_framed_panel(renderer, card, kPanelFill,
                         spectator_inspect ? with_alpha(team_acc, 180u) : kPanelBorder);
        if (spectator_inspect) {
            renderer.fill_rect(card.x + 1, card.y + 1, card.w - 2, 2, with_alpha(team_acc, 225u));
        }

        const LayoutRect badge{card.x + 8, card.y + 8, 38, 38};
        const int32_t info_x = badge.right() + 9;
        const int32_t info_w = std::max(40, card.right() - 10 - info_x);

        const uint32_t eggs = (card_team < world.player_eggs.size())
            ? world.player_eggs[card_team] : 0u;
        draw_anthill_emblem(renderer, badge, card_team, custom_team_colors_);

        const std::string color_label(team_colors::color_name(card_team, custom_team_colors_));
        std::string title;
        if (spectator_inspect) {
            std::string owner_name;
            if (params.team_names != nullptr && card_team < params.team_names->size()) {
                owner_name = trim_spaces((*params.team_names)[card_team]);
            }
            if (owner_name.empty() && card_team < replay_dock_state_.team_names.size()) {
                owner_name = trim_spaces(replay_dock_state_.team_names[card_team]);
            }
            if (!owner_name.empty() && owner_name != color_label) {
                title = owner_name + " (" + color_label + ")";
            } else {
                title = color_label + " Anthill";
            }
        } else {
            title = color_label + " Anthill";
        }
        const std::string sub = spectator_inspect
            ? ("Eggs Remaining: " + std::to_string(eggs))
            : ((eggs > 0) ? ("Eggs Ready: " + std::to_string(eggs)) : "No Eggs Available");
        renderer.draw_text_squeezed(title, info_x, card.y + 7, kTextPrimary, FontSize::Px14, info_w);
        renderer.draw_text_squeezed(sub, info_x, card.y + 23, eggs > 0 ? kAmber : kTextMuted, FontSize::Px10, info_w);

        const LayoutRect bar{info_x, card.y + 37, info_w, 9};
        renderer.fill_rect(bar.x, bar.y, bar.w, bar.h, kPanelDeep);
        renderer.draw_rect(bar.x, bar.y, bar.w, bar.h, kPanelBorder);
        const uint32_t shown_eggs = std::min<uint32_t>(eggs, 9u);
        const int32_t inner_w = bar.w - 4;
        const int32_t pip_gap = 2;
        const int32_t pip_w = std::max(3, (inner_w - pip_gap * 8) / 9);
        for (uint32_t i = 0; i < 9u; ++i) {
            const int32_t ex = bar.x + 2 + static_cast<int32_t>(i) * (pip_w + pip_gap);
            const ColorRGBA col = (i < shown_eggs) ? kEmeraldFill : ColorRGBA{34, 44, 54, 150};
            renderer.fill_rect(ex, bar.y + 2, pip_w, bar.h - 4, col);
        }

        if (hatch_visible_) {
            const bool can_hatch = (eggs > 0);
            const bool hatch_pressed = (pressed_ == Control::Hatch) || (params.now_ms < hatch_flash_until_ms_);
            const LayoutRect& hb = layout_.btn_hatch;
            draw_framed_panel(renderer, hb,
                             !can_hatch ? ColorRGBA{14, 19, 24, 165}
                                        : (hatch_pressed ? kBtnPress : (hovered_ == Control::Hatch ? kBtnHover : kPanelFill)),
                             can_hatch ? (hovered_ == Control::Hatch || hatch_pressed ? kAmber : kEmeraldFill)
                                       : kPanelBorder);
            const int32_t ex = hb.x + hb.w / 2;
            const int32_t ey = hb.y + 17;
            const ColorRGBA egg_col = can_hatch ? kAmber : kTextMuted;
            renderer.fill_rect(ex - 4, ey - 5, 8, 10, egg_col);
            renderer.fill_rect(ex - 5, ey - 2, 10, 6, egg_col);
            renderer.fill_rect(ex - 2, ey - 7, 4, 2, egg_col);
            if (can_hatch) {
                renderer.fill_rect(ex - 2, ey - 4, 2, 3, ColorRGBA{255, 246, 206, 230});
            }
            const int32_t hw = renderer.get_text_width("Hatch", FontSize::Px12);
            renderer.draw_text("Hatch", hb.x + (hb.w - hw) / 2, hb.y + 33 + (hatch_pressed ? 1 : 0),
                               can_hatch ? kTextPrimary : kTextMuted, FontSize::Px12);
        }
    }

    // 5. Bottom-Right Framed Modern Tactical Minimap (warm bronze bezel; NO +/- zoom buttons!)
    {
        if (animating_in) {
            const int32_t d = static_cast<int32_t>(std::lround(24.0f * off));
            renderer.set_origin(d, d);
        }
        const LayoutRect& frame = layout_.minimap_frame;
        draw_framed_panel(renderer, frame, kPanelFill, kPanelBorder);

        const LayoutRect& hdr = layout_.minimap_header;
        if (hdr.w > 16 && hdr.h >= 10) {
            renderer.fill_rect(hdr.x, hdr.y, hdr.w, hdr.h, ColorRGBA{57, 36, 16, 232});
            backyard::surface(renderer, hdr);
            if (hdr.w > 120) backyard::stud(renderer, hdr.right() - 7, hdr.y + hdr.h / 2, 7);
            const int32_t pip_y = hdr.y + (hdr.h - 3) / 2;
            renderer.fill_rect(hdr.x + 5, pip_y - 1, 5, 5, ColorRGBA{46, 210, 122, 60});
            renderer.fill_rect(hdr.x + 6, pip_y, 3, 3, kEmeraldFill);
            const int32_t label_x = hdr.x + 13;
            const int32_t label_y = hdr.y + (hdr.h - font_cell_height(FontSize::Px10)) / 2;
            renderer.draw_text_squeezed("TACTICAL MAP", label_x, label_y,
                                        kTextPrimary, FontSize::Px10,
                                        std::max(20, hdr.right() - 6 - label_x));
            renderer.fill_rect(hdr.x + 3, hdr.bottom() - 1, hdr.w - 6, 1, with_alpha(kAmber, 58));
        }

        const LayoutRect& well = layout_.minimap_well;
        renderer.fill_rect(well.x - 2, well.y - 2, well.w + 4, well.h + 4, ColorRGBA{10, 7, 4, 228});
        renderer.fill_rect(well.x, well.y, well.w, well.h, ColorRGBA{16, 12, 8, 255});
        if (draw_radar_fn) {
            draw_radar_fn(layout_.minimap_radar);
        }
        renderer.draw_rect(well.x - 1, well.y - 1, well.w + 2, well.h + 2, ColorRGBA{90, 67, 41, 190});
        if (layout_.minimap_radar.w > 2 && layout_.minimap_radar.h > 2) {
            renderer.draw_rect(layout_.minimap_radar.x, layout_.minimap_radar.y,
                               layout_.minimap_radar.w, layout_.minimap_radar.h,
                               ColorRGBA{196, 162, 106, 92});
        }

        draw_corner_brackets(renderer, frame, 9,
                             ColorRGBA{187, 141, 76, 218},
                             ColorRGBA{237, 206, 149, 240},
                             ColorRGBA{12, 8, 4, 185});
    }

    // 6. Bottom-Center Unified 3D Replay & Live Spectate Control Dock + YouTube-Style Activity Scrubber Graph
    if (replay_dock_state_.visible) {
        if (animating_in) renderer.set_origin(0, static_cast<int32_t>(std::lround(28.0f * off)));
        replay_dock_.render(renderer, replay_dock_state_, params.now_ms);
    }

    if (animating_in) {
        renderer.set_origin(0, 0);
        renderer.set_alpha_scale(255);
    }

    // 7. Individual Scores Hover Popover (drawn last so it floats cleanly above carry_badge and every HUD chrome widget).
    if (show_score_popover) {
        const int8_t popover_highlight_group = (score_tab_held_ && !scores_hovered_) ? int8_t{-1} : hovered_score_group_;
        draw_score_hover_popover(renderer, layout_, world, params, custom_team_colors_,
                                 replay_dock_state_, popover_highlight_group);
    }
}

}  // namespace ants::app::hud_3d

namespace ants::app {

namespace {

using assets::ColorRGBA;

ColorRGBA ping_with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

void draw_pulse_ring(IRenderer& renderer, int32_t cx, int32_t cy, float radius,
                     int32_t thickness, int32_t segments, ColorRGBA color) {
    if (color.a == 0 || radius < 1.0f) return;
    constexpr float kTwoPi = 6.28318530718f;
    const int32_t half = thickness / 2;
    for (int32_t i = 0; i < segments; ++i) {
        const float angle = kTwoPi * (static_cast<float>(i) / static_cast<float>(segments));
        const int32_t px = cx + static_cast<int32_t>(std::lround(std::cos(angle) * radius)) - half;
        const int32_t py = cy + static_cast<int32_t>(std::lround(std::sin(angle) * radius)) - half;
        renderer.fill_rect(px, py, thickness, thickness, color);
    }
}

void draw_ping_icon(IRenderer& renderer, PingKind kind, int32_t cx, int32_t cy, ColorRGBA col) {
    const ColorRGBA shadow{4, 7, 10, static_cast<uint8_t>((static_cast<uint32_t>(col.a) * 190u) / 255u)};
    auto draw_shape = [&](int32_t ox, int32_t oy, ColorRGBA c) {
        switch (kind) {
            case PingKind::Danger:
                // Bold exclamation mark '!'
                renderer.fill_rect(ox - 1, oy - 6, 3, 7, c);
                renderer.fill_rect(ox - 1, oy + 3, 3, 3, c);
                break;
            case PingKind::Missing:
                // Bold question mark '?'
                renderer.fill_rect(ox - 3, oy - 6, 6, 2, c);
                renderer.fill_rect(ox - 4, oy - 5, 2, 2, c);
                renderer.fill_rect(ox + 2, oy - 5, 2, 4, c);
                renderer.fill_rect(ox - 1, oy - 1, 3, 2, c);
                renderer.fill_rect(ox - 1, oy + 1, 2, 1, c);
                renderer.fill_rect(ox - 1, oy + 3, 3, 3, c);
                break;
            case PingKind::Assistance:
                // Bold medical/assist cross '+'
                renderer.fill_rect(ox - 1, oy - 5, 3, 11, c);
                renderer.fill_rect(ox - 5, oy - 1, 11, 3, c);
                break;
            case PingKind::Attack:
                // Bold crossed-blades / target 'X'
                for (int32_t d = -4; d <= 4; ++d) {
                    renderer.fill_rect(ox + d - 1, oy + d - 1, 2, 2, c);
                    renderer.fill_rect(ox + d - 1, oy - d - 1, 2, 2, c);
                }
                renderer.fill_rect(ox - 1, oy - 1, 3, 3, c);
                break;
            case PingKind::OnMyWay:
                // Bold double forward chevron '>>'
                for (int32_t d = 0; d <= 4; ++d) {
                    renderer.fill_rect(ox - 1 - d, oy - d, 2, 2, c);
                    renderer.fill_rect(ox - 1 - d, oy + d - 1, 2, 2, c);
                    renderer.fill_rect(ox + 4 - d, oy - d, 2, 2, c);
                    renderer.fill_rect(ox + 4 - d, oy + d - 1, 2, 2, c);
                }
                break;
        }
    };
    draw_shape(cx + 1, cy + 1, shadow);
    draw_shape(cx, cy, col);
}

void draw_line_dots(IRenderer& renderer, int32_t x0, int32_t y0, int32_t x1, int32_t y1, ColorRGBA color) {
    const int32_t dx = x1 - x0;
    const int32_t dy = y1 - y0;
    const int32_t steps = std::max(1, std::max(std::abs(dx), std::abs(dy)) / 2);
    for (int32_t i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const int32_t px = x0 + static_cast<int32_t>(std::lround(static_cast<float>(dx) * t));
        const int32_t py = y0 + static_cast<int32_t>(std::lround(static_cast<float>(dy) * t));
        renderer.fill_rect(px - 1, py - 1, 2, 2, color);
    }
}

}  // namespace

void HUD::render_tactical_pings(IRenderer& renderer, const ViewportCamera& camera) const {
    if (tactical_pings_.empty()) return;
    const LayoutRect view = layout_.view();
    if (view.w <= 0 || view.h <= 0) return;

    renderer.set_clip_rect(view.x, view.y, view.w, view.h);
    for (const TacticalPing& p : tactical_pings_) {
        const uint64_t age_ms = (ping_clock_ms_ >= p.created_ms) ? (ping_clock_ms_ - p.created_ms) : 0u;
        if (age_ms > kPingDurationMs) continue;

        int32_t sx = 0;
        int32_t sy = 0;
        if (!camera.world_to_screen(static_cast<int32_t>(std::lround(p.world_x)),
                                    static_cast<int32_t>(std::lround(p.world_y)),
                                    sx, sy)) {
            continue;
        }

        const float progress = static_cast<float>(age_ms) / static_cast<float>(kPingDurationMs);
        const float fade = (progress < 0.72f) ? 1.0f : std::clamp((1.0f - progress) / 0.28f, 0.0f, 1.0f);
        const ColorRGBA col = ping_color(p.kind);

        // Two staggered expanding pulse rings
        for (int32_t ring_i = 0; ring_i < 2; ++ring_i) {
            const float phase = std::fmod(progress * 2.25f + static_cast<float>(ring_i) * 0.5f, 1.0f);
            const float radius = 9.0f + phase * 34.0f;
            const float ring_fade = (1.0f - phase) * (1.0f - phase) * fade;
            const uint8_t ring_a = static_cast<uint8_t>(std::lround(225.0f * ring_fade));
            draw_pulse_ring(renderer, sx, sy, radius, 2, 44, ping_with_alpha(col, ring_a));
        }

        // Ground anchor dot
        const uint8_t solid_a = static_cast<uint8_t>(std::lround(255.0f * fade));
        renderer.fill_rect(sx - 3, sy - 3, 6, 6, ColorRGBA{4, 7, 10, static_cast<uint8_t>(std::lround(210.0f * fade))});
        renderer.fill_rect(sx - 2, sy - 2, 4, 4, ping_with_alpha(col, solid_a));

        // Animated drop-in + gentle hover beacon badge
        const float drop_t = std::clamp(static_cast<float>(age_ms) / 180.0f, 0.0f, 1.0f);
        const float drop_ease = 1.0f - (1.0f - drop_t) * (1.0f - drop_t);
        const float bob = std::sin(progress * 10.0f) * 2.0f;
        const int32_t badge_y = sy - 26 - static_cast<int32_t>(std::lround((1.0f - drop_ease) * 14.0f - bob));

        // Vertical glowing stem from ground dot up to beacon
        if (badge_y + 12 < sy - 2) {
            renderer.fill_rect(sx - 1, badge_y + 12, 2, (sy - 2) - (badge_y + 12),
                               ping_with_alpha(col, static_cast<uint8_t>(std::lround(165.0f * fade))));
        }

        // Backyard beacon badge with colored rim
        constexpr int32_t kBadgeW = 24;
        constexpr int32_t kBadgeH = 24;
        const int32_t bx = sx - kBadgeW / 2;
        const int32_t by = badge_y - kBadgeH / 2;
        renderer.fill_rect(bx - 1, by - 1, kBadgeW + 2, kBadgeH + 2,
                           ColorRGBA{4, 7, 10, static_cast<uint8_t>(std::lround(190.0f * fade))});
        renderer.fill_rect(bx, by, kBadgeW, kBadgeH,
                           ColorRGBA{14, 19, 24, static_cast<uint8_t>(std::lround(224.0f * fade))});
        renderer.draw_rect(bx, by, kBadgeW, kBadgeH,
                           ping_with_alpha(col, static_cast<uint8_t>(std::lround(240.0f * fade))));
        renderer.fill_rect(bx + 1, by + 1, kBadgeW - 2, 1,
                           ColorRGBA{255, 255, 255, static_cast<uint8_t>(std::lround(48.0f * fade))});
        draw_ping_icon(renderer, p.kind, sx, badge_y, ping_with_alpha(col, solid_a));

        // Compact sender name pill below ground dot
        if (!p.sender_name.empty()) {
            const int32_t max_tw = 92;
            const int32_t tw = std::min(max_tw, renderer.get_text_width(p.sender_name, FontSize::Px10));
            const int32_t pill_w = tw + 10;
            const int32_t pill_h = 14;
            const int32_t px = sx - pill_w / 2;
            const int32_t py = sy + 7;
            renderer.fill_rect(px, py, pill_w, pill_h,
                               ColorRGBA{10, 14, 19, static_cast<uint8_t>(std::lround(196.0f * fade))});
            renderer.draw_rect(px, py, pill_w, pill_h,
                               ping_with_alpha(col, static_cast<uint8_t>(std::lround(150.0f * fade))));
            renderer.draw_text_squeezed(p.sender_name, px + 5, py + 2,
                                        ColorRGBA{242, 246, 250, solid_a}, FontSize::Px10, max_tw);
        }
    }
    renderer.clear_clip_rect();
}

void HUD::render_ping_wheel(IRenderer& renderer) const {
    if (!ping_wheel_.active) return;

    const int32_t margin_x = 112;
    const int32_t margin_y = 88;
    const int32_t cx = std::clamp(ping_wheel_.anchor_x, margin_x, std::max(margin_x, layout_.width - margin_x));
    const int32_t cy = std::clamp(ping_wheel_.anchor_y, margin_y, std::max(margin_y, layout_.height - margin_y));

    // Outer subtle frosted ring + deadzone ring
    draw_pulse_ring(renderer, cx, cy, 62.0f, 2, 56, ColorRGBA{160, 178, 198, 72});
    draw_pulse_ring(renderer, cx, cy, static_cast<float>(kPingWheelDeadzonePx), 1, 36, ColorRGBA{160, 178, 198, 92});

    // Drag vector line from center toward pointer (clamped to wheel radius)
    if (ping_wheel_.dragged) {
        const float dx = static_cast<float>(ping_wheel_.cur_x - ping_wheel_.anchor_x);
        const float dy = static_cast<float>(ping_wheel_.cur_y - ping_wheel_.anchor_y);
        const float len = std::hypot(dx, dy);
        if (len > 1.0f) {
            const float clamped = std::min(len, 56.0f);
            const int32_t tx = cx + static_cast<int32_t>(std::lround((dx / len) * clamped));
            const int32_t ty = cy + static_cast<int32_t>(std::lround((dy / len) * clamped));
            const ColorRGBA sel_col = ping_color(ping_wheel_.selected);
            draw_line_dots(renderer, cx, cy, tx, ty, ping_with_alpha(sel_col, 220));
            renderer.fill_rect(tx - 3, ty - 3, 6, 6, sel_col);
        }
    }

    // 5 directional weathered slice cards (clockwise from Top):
    // Top=Danger, Upper-Right=Assistance, Lower-Right=OnMyWay, Lower-Left=Attack, Upper-Left=Missing
    struct SliceCard {
        PingKind kind;
        int32_t ox;
        int32_t oy;
    };
    static constexpr std::array<SliceCard, 5> kSlices = {{
        {PingKind::Danger,       0, -64},
        {PingKind::Assistance,  72, -20},
        {PingKind::OnMyWay,     46,  52},
        {PingKind::Attack,     -46,  52},
        {PingKind::Missing,    -72, -20},
    }};

    constexpr int32_t kSliceW = 68;
    constexpr int32_t kSliceH = 34;
    for (const SliceCard& s : kSlices) {
        const bool selected = (ping_wheel_.selected == s.kind) &&
                              (ping_wheel_.dragged || s.kind == PingKind::Danger);
        const ColorRGBA col = ping_color(s.kind);
        const int32_t x = cx + s.ox - kSliceW / 2;
        const int32_t y = cy + s.oy - kSliceH / 2;

        renderer.fill_rect(x - 1, y - 1, kSliceW + 2, kSliceH + 2, ColorRGBA{4, 7, 10, selected ? uint8_t{215} : uint8_t{160}});
        renderer.fill_rect(x, y, kSliceW, kSliceH, selected ? ColorRGBA{24, 34, 44, 238} : ColorRGBA{12, 17, 22, 206});
        backyard::surface(renderer, {x, y, kSliceW, kSliceH});
        renderer.draw_rect(x, y, kSliceW, kSliceH, selected ? col : ColorRGBA{150, 168, 188, 90});
        if (selected) {
            renderer.fill_rect(x + 1, y + 1, kSliceW - 2, 2, ping_with_alpha(col, 190));
        }

        draw_ping_icon(renderer, s.kind, x + kSliceW / 2, y + 12,
                       selected ? col : ping_with_alpha(col, 195));
        const char* lbl = ping_label(s.kind);
        const int32_t max_lw = kSliceW - 6;
        const int32_t lw = std::min(max_lw, renderer.get_text_width(lbl, FontSize::Px10));
        renderer.draw_text_squeezed(lbl, x + (kSliceW - lw) / 2, y + 21,
                                    selected ? ColorRGBA{248, 250, 252, 255} : ColorRGBA{176, 190, 206, 210},
                                    FontSize::Px10, max_lw);
    }

    // Center confirmation hub
    const ColorRGBA hub_col = ping_color(ping_wheel_.selected);
    renderer.fill_rect(cx - 11, cy - 11, 22, 22, ColorRGBA{10, 14, 19, 232});
    renderer.draw_rect(cx - 11, cy - 11, 22, 22, hub_col);
    draw_ping_icon(renderer, ping_wheel_.selected, cx, cy, hub_col);
}

}  // namespace ants::app
