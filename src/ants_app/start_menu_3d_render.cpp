#include "ants_app/start_menu_3d.hpp"
#include "backyard_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "ants_app/text_layout.hpp"

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

// Cohesive slate + warm gold + emerald + earthy terracotta palette matching Hud3D & sculpted 3D plaques.
constexpr ColorRGBA kPanelCard{36, 32, 23, 224};
constexpr ColorRGBA kPanelDeep{21, 22, 16, 238};
constexpr ColorRGBA kPanelBorder{221, 177, 104, 72};
constexpr ColorRGBA kPanelTopGlint{255, 227, 158, 30};
constexpr ColorRGBA kPanelShadow{15, 9, 3, 188};

constexpr ColorRGBA kGold{240, 188, 86, 255};
constexpr ColorRGBA kEmeraldBase{76, 117, 39, 244};
constexpr ColorRGBA kEmeraldHover{104, 148, 50, 252};
constexpr ColorRGBA kEmeraldPress{48, 81, 28, 252};
constexpr ColorRGBA kEmeraldRim{188, 218, 104, 235};
constexpr ColorRGBA kEmeraldGlow{160, 198, 65, 78};

constexpr ColorRGBA kBtnIdle{53, 40, 26, 214};
constexpr ColorRGBA kBtnHover{91, 66, 35, 236};
constexpr ColorRGBA kBtnPress{29, 21, 14, 244};
constexpr ColorRGBA kCrimsonRim{226, 86, 92, 215};
constexpr ColorRGBA kTerracottaAccent{208, 84, 66, 255};

constexpr ColorRGBA kTextPrimary{255, 245, 219, 255};
constexpr ColorRGBA kTextSecondary{226, 210, 176, 235};
constexpr ColorRGBA kTextMuted{194, 180, 151, 200};

constexpr std::array<ColorRGBA, 4> kTeamAccent = {{
    ColorRGBA{56, 208, 118, 255},
    ColorRGBA{234, 78, 86, 255},
    ColorRGBA{82, 152, 252, 255},
    ColorRGBA{176, 184, 198, 255},
}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

ColorRGBA lerp_color(ColorRGBA a, ColorRGBA b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    auto ch = [u](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(x + (y - x) * u)), 0, 255));
    };
    return ColorRGBA{ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ch(a.a, b.a)};
}

void draw_framed_panel(IRenderer& renderer, const LayoutRect& r,
                      ColorRGBA fill = kPanelCard, ColorRGBA border = kPanelBorder) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kPanelShadow);
    renderer.fill_rect(r.x + 2, r.bottom(), r.w - 4, 3, ColorRGBA{3, 5, 8, 130});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    backyard::surface(renderer, r);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kPanelTopGlint);
    }
}

void draw_fallback_backdrop(IRenderer& renderer, int32_t cw, int32_t ch) {
    // Graceful dark forest gradient fallback when no live 3D world was drawn (e.g. headless unit tests).
    renderer.fill_rect(0, 0, cw, ch, ColorRGBA{12, 22, 18, 255});
    renderer.fill_rect(0, 0, cw, ch / 2, ColorRGBA{18, 34, 24, 180});
}

void draw_left_scrim(IRenderer& renderer, int32_t cw, int32_t ch) {
    // Smooth horizontal dark gradient scrim across the left 46% for effortless contrast behind logo + buttons.
    const int32_t scrim_w = std::min(cw, std::max(280, (cw * 46) / 100));
    renderer.draw_gradient_h(0, 0, scrim_w, ch, ColorRGBA{34, 19, 6, 176});
    // Subtle bottom edge vignette strip.
    const int32_t bot_h = std::max(36, ch / 10);
    renderer.draw_gradient_v(0, ch - bot_h, cw, bot_h, ColorRGBA{22, 12, 4, 100}, true);
}

void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team) {
    const ColorRGBA rim = kTeamAccent[static_cast<size_t>(team & 3u)];
    renderer.fill_rect(cx - 4, cy - 5, 8, 10, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 5, cy - 4, 10, 8, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, rim);
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, rim);
    renderer.fill_rect(cx - 1, cy - 3, 2, 1, ColorRGBA{255, 255, 255, 165});
}

void draw_primary_button(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                         float glow, bool pressed, float pulse, FontSize font) {
    if (r.w <= 2 || r.h <= 2) return;
    const float halo_f = std::clamp(0.45f + 0.55f * glow + 0.14f * pulse, 0.0f, 1.0f);
    const uint8_t outer_a = static_cast<uint8_t>(std::lround(44.0f * halo_f));
    const uint8_t inner_a = static_cast<uint8_t>(std::lround(92.0f * halo_f));
    renderer.fill_rect(r.x - 3, r.y - 3, r.w + 6, r.h + 6, with_alpha(kEmeraldGlow, outer_a));
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, with_alpha(kEmeraldRim, inner_a));

    const ColorRGBA bg = pressed ? kEmeraldPress : lerp_color(kEmeraldBase, kEmeraldHover, glow);
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    backyard::surface(renderer, r);
    if (!pressed && r.h > 8) {
        const uint8_t sheen_a = static_cast<uint8_t>(std::lround(26.0f + 22.0f * glow));
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, r.h / 2 - 1, ColorRGBA{164, 255, 202, sheen_a});
    }
    renderer.draw_rect(r.x, r.y, r.w, r.h, pressed ? kEmeraldRim : lerp_color(ColorRGBA{78, 224, 144, 220}, kEmeraldRim, glow));
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{218, 255, 232, pressed ? uint8_t{45} : uint8_t{110}});
    }

    const int32_t max_w = std::max(8, r.w - 24);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t th = font_cell_height(font);
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - th) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx + 1, ty + 1, ColorRGBA{6, 36, 18, 200}, font, max_w);
    renderer.draw_text_squeezed(label, tx, ty, ColorRGBA{255, 255, 255, 255}, font, max_w);
}

void draw_globe_icon(IRenderer& renderer, int32_t x, int32_t y, ColorRGBA col) {
    // Crisp 10x10 geometric globe outline + equator + meridians (zero emoji tofu).
    renderer.fill_rect(x + 3, y, 4, 1, col);
    renderer.fill_rect(x + 3, y + 9, 4, 1, col);
    renderer.fill_rect(x, y + 3, 1, 4, col);
    renderer.fill_rect(x + 9, y + 3, 1, 4, col);
    renderer.fill_rect(x + 1, y + 1, 2, 1, col);
    renderer.fill_rect(x + 7, y + 1, 2, 1, col);
    renderer.fill_rect(x + 1, y + 8, 2, 1, col);
    renderer.fill_rect(x + 7, y + 8, 2, 1, col);
    renderer.fill_rect(x + 1, y + 2, 1, 1, col);
    renderer.fill_rect(x + 8, y + 2, 1, 1, col);
    renderer.fill_rect(x + 1, y + 7, 1, 1, col);
    renderer.fill_rect(x + 8, y + 7, 1, 1, col);
    renderer.fill_rect(x + 1, y + 5, 8, 1, col);
    renderer.fill_rect(x + 5, y + 1, 1, 8, col);
    renderer.fill_rect(x + 3, y + 2, 1, 6, with_alpha(col, 170));
    renderer.fill_rect(x + 7, y + 2, 1, 6, with_alpha(col, 170));
}

void draw_identity_pill(IRenderer& renderer, const LayoutRect& r, const std::string& label) {
    if (r.w <= 16 || r.h <= 12) return;
    renderer.fill_rect(r.x, r.y, r.w, r.h, ColorRGBA{16, 44, 30, 224});
    renderer.draw_rect(r.x, r.y, r.w, r.h, ColorRGBA{54, 174, 106, 178});
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{154, 255, 198, 28});
    }
    const int32_t cy = r.y + r.h / 2;
    HubChatPanel3D::draw_online_dot(renderer, r.x + 15, cy, ColorRGBA{68, 234, 138, 255});

    const std::string badge_lbl = "Discord";
    const int32_t badge_h = std::clamp(r.h - 12, 18, 22);
    const int32_t badge_tw = renderer.get_text_width(badge_lbl, FontSize::Px10);
    const int32_t badge_w = std::clamp(12 + 5 + badge_tw + 12, 64, 90);
    const LayoutRect br{r.right() - badge_w - 8, cy - badge_h / 2, badge_w, badge_h};
    renderer.fill_rect(br.x, br.y, br.w, br.h, ColorRGBA{88, 101, 242, 246});
    renderer.draw_rect(br.x, br.y, br.w, br.h, ColorRGBA{146, 156, 255, 205});
    HubChatPanel3D::draw_discord_badge(renderer, br.x + 5, br.y + (br.h - 12) / 2, 12, true);
    const int32_t bty = br.y + (br.h - font_cell_height(FontSize::Px10)) / 2;
    renderer.draw_text_squeezed(badge_lbl, br.x + 20, bty, ColorRGBA{255, 255, 255, 255},
                                FontSize::Px10, std::max(12, br.w - 24));

    const int32_t tx = r.x + 28;
    const int32_t max_tw = std::max(24, br.x - tx - 10);
    const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px14)) / 2;
    renderer.draw_text_squeezed(label, tx, ty, ColorRGBA{236, 250, 241, 255}, FontSize::Px14, max_tw);
}

void draw_visibility_segmented_row(IRenderer& renderer, const SubControlLayout& c,
                                   bool hover_pub, bool press_pub,
                                   bool hover_priv, bool press_priv) {
    const LayoutRect& r = c.rect;
    const int32_t label_w = std::min(132, r.w / 3);
    const int32_t ly = r.y + (r.h - font_cell_height(FontSize::Px14)) / 2;
    renderer.draw_text_squeezed(c.text.empty() ? "Visibility" : c.text, r.x + 2, ly,
                                c.selected ? kTextPrimary : kTextSecondary, FontSize::Px14, std::max(20, label_w - 8));

    const bool is_private = (c.value == "Private");
    auto draw_seg = [&](const LayoutRect& sr, bool active, bool priv_style,
                        bool hovered, bool pressed, const char* lbl) {
        if (sr.w <= 8 || sr.h <= 8) return;
        if (active && c.selected) {
            const ColorRGBA halo = priv_style ? with_alpha(kGold, 56) : with_alpha(kEmeraldGlow, 68);
            renderer.fill_rect(sr.x - 2, sr.y - 2, sr.w + 4, sr.h + 4, halo);
        }
        ColorRGBA bg = kBtnIdle;
        ColorRGBA bd = kPanelBorder;
        ColorRGBA fg = kTextMuted;
        if (active) {
            if (priv_style) {
                bg = pressed ? ColorRGBA{52, 38, 16, 244}
                             : (hovered ? ColorRGBA{84, 62, 26, 244} : ColorRGBA{68, 50, 20, 238});
                bd = kGold;
                fg = ColorRGBA{255, 252, 240, 255};
            } else {
                bg = pressed ? kEmeraldPress : (hovered ? kEmeraldHover : kEmeraldBase);
                bd = kEmeraldRim;
                fg = ColorRGBA{255, 255, 255, 255};
            }
        } else {
            bg = pressed ? kBtnPress : (hovered ? kBtnHover : kBtnIdle);
            bd = hovered ? ColorRGBA{168, 186, 206, 128} : kPanelBorder;
            fg = hovered ? kTextSecondary : kTextMuted;
        }
        renderer.fill_rect(sr.x, sr.y, sr.w, sr.h, bg);
        if (active && !pressed && sr.h > 8) {
            const ColorRGBA sheen = priv_style ? ColorRGBA{255, 224, 148, 22} : ColorRGBA{164, 255, 202, 26};
            renderer.fill_rect(sr.x + 1, sr.y + 1, sr.w - 2, sr.h / 2 - 1, sheen);
        }
        renderer.draw_rect(sr.x, sr.y, sr.w, sr.h, bd);
        if (!pressed && sr.w > 4) {
            renderer.fill_rect(sr.x + 1, sr.y + 1, sr.w - 2, 1,
                               ColorRGBA{255, 255, 255, active ? uint8_t{64} : uint8_t{22}});
        }

        const int32_t icon_w = 10;
        const int32_t icon_gap = 6;
        const int32_t tw = std::min(std::max(12, sr.w - icon_w - icon_gap - 12),
                                    renderer.get_text_width(lbl, FontSize::Px14));
        const int32_t total_w = icon_w + icon_gap + tw;
        const int32_t sx = sr.x + std::max(6, (sr.w - total_w) / 2);
        const int32_t cy = sr.y + sr.h / 2 + (pressed ? 1 : 0);
        if (priv_style) {
            HubChatPanel3D::draw_lock_icon(renderer, sx, cy - 6, fg);
        } else {
            draw_globe_icon(renderer, sx, cy - 5, fg);
        }
        const int32_t ty = sr.y + (sr.h - font_cell_height(FontSize::Px14)) / 2 + (pressed ? 1 : 0);
        renderer.draw_text_squeezed(lbl, sx + icon_w + icon_gap, ty, fg, FontSize::Px14,
                                    std::max(12, sr.right() - (sx + icon_w + icon_gap) - 6));
    };

    draw_seg(c.seg_left, !is_private, false, hover_pub, press_pub, "Public");
    draw_seg(c.seg_right, is_private, true, hover_priv, press_priv, "Private");
}

void draw_framed_menu_button(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                            float glow, bool pressed, bool accent_gold, bool destructive, FontSize font,
                            bool accent_emerald = false, const std::string& badge = {},
                            bool center_text = false) {
    if (r.w <= 2 || r.h <= 2) return;
    const ColorRGBA accent = accent_gold ? kGold : (accent_emerald ? kEmeraldRim : (destructive ? kCrimsonRim : kGold));
    if (glow > 0.02f && !pressed) {
        const uint8_t halo_a = static_cast<uint8_t>(std::lround(46.0f * glow));
        renderer.fill_rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, with_alpha(accent, halo_a));
    }
    const ColorRGBA bg = pressed ? kBtnPress : lerp_color(kBtnIdle, kBtnHover, glow);
    const ColorRGBA border = pressed
        ? accent
        : lerp_color((accent_gold || accent_emerald) ? with_alpha(accent, 175) : kPanelBorder, with_alpha(accent, 225), glow);
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    backyard::surface(renderer, r);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (glow > 0.05f || accent_gold || accent_emerald) {
        const uint8_t bar_a = (accent_gold || accent_emerald) ? uint8_t{230} : static_cast<uint8_t>(std::lround(230.0f * glow));
        renderer.fill_rect(r.x + 1, r.y + 1, 3, r.h - 2, with_alpha(accent, bar_a));
    }
    if (!pressed && r.w > 4) {
        const uint8_t glint = static_cast<uint8_t>(std::lround(22.0f + 26.0f * glow));
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, glint});
    }

    int32_t right_lim = r.right() - 10;
    if (!badge.empty() && r.w >= 150) {
        const int32_t bw = std::clamp(renderer.get_text_width(badge, FontSize::Px10) + 14, 46, 74);
        const int32_t bh = std::min(20, r.h - 10);
        const LayoutRect br{r.right() - bw - 8, r.y + (r.h - bh) / 2, bw, bh};
        renderer.fill_rect(br.x, br.y, br.w, br.h, ColorRGBA{22, 128, 72, 232});
        renderer.draw_rect(br.x, br.y, br.w, br.h, with_alpha(kEmeraldRim, 195));
        const int32_t btw = std::min(br.w - 6, renderer.get_text_width(badge, FontSize::Px10));
        renderer.draw_text_squeezed(badge, br.x + (br.w - btw) / 2,
                                    br.y + (br.h - font_cell_height(FontSize::Px10)) / 2,
                                    ColorRGBA{242, 255, 246, 255}, FontSize::Px10, br.w - 6);
        right_lim = br.x - 8;
    }

    const ColorRGBA text_col = pressed ? accent
                                       : (accent_gold ? kGold : lerp_color(kTextPrimary, ColorRGBA{255, 255, 255, 255}, glow));
    const int32_t max_w = std::max(8, center_text ? (r.w - 24) : (right_lim - (r.x + 18)));
    const int32_t th = font_cell_height(font);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t tx = center_text ? (r.x + (r.w - tw) / 2) : (r.x + 18);
    const int32_t ty = r.y + (r.h - th) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, text_col, font, max_w);
}

ParticleSprite to_particle_sprite(LogoParticleKind kind) noexcept {
    switch (kind) {
        case LogoParticleKind::GlowOrb:     return ParticleSprite::GlowOrb;
        case LogoParticleKind::SparkleStar: return ParticleSprite::SparkleStar;
        case LogoParticleKind::EmberHalo:   return ParticleSprite::EmberHalo;
        case LogoParticleKind::SoftPebble:
        default:                            return ParticleSprite::SoftPebble;
    }
}

void emit_soft_particle(IRenderer& renderer, const LogoParticleDraw& d) {
    renderer.draw_soft_particle(d.cx, d.cy, d.rx, d.ry,
                                ColorRGBA{d.r, d.g, d.b, d.a},
                                to_particle_sprite(d.kind),
                                d.additive);
}

// 2-pass batched rendering across both ambient logo particles and button hover/click bursts:
// Pass 1 emits all alpha-blended SoftPebble specks; Pass 2 emits all additive GlowOrb/SparkleStar/EmberHalo particles.
// Strictly 2 OpenGL draw calls total on Gl2dBackend regardless of active particle count.
void draw_start_menu_particles(IRenderer& renderer, const LogoDirtParticles& particles,
                               const LayoutRect& logo_rect, int32_t max_bottom_y) {
    constexpr size_t kMaxBatch = LogoDirtParticles::kParticleCount + LogoDirtParticles::kMaxBurstParticles;
    std::array<LogoParticleDraw, kMaxBatch> alpha_pass{};
    std::array<LogoParticleDraw, kMaxBatch> additive_pass{};
    size_t alpha_count = 0u;
    size_t additive_count = 0u;

    auto push = [&](const LogoParticleDraw& d) {
        if (d.additive) {
            if (additive_count < kMaxBatch) additive_pass[additive_count++] = d;
        } else {
            if (alpha_count < kMaxBatch) alpha_pass[alpha_count++] = d;
        }
    };

    if (logo_rect.w > 0 && logo_rect.h > 0) {
        for (const LogoParticle& p : particles.particles()) {
            LogoParticleDraw d{};
            if (particles.evaluate_particle(p, logo_rect, max_bottom_y, d)) {
                push(d);
            }
        }
    }
    for (const BurstParticle& c : particles.burst_crumbs()) {
        LogoParticleDraw d{};
        if (particles.evaluate_burst_particle(c, d)) {
            push(d);
        }
    }

    for (size_t i = 0; i < alpha_count; ++i) {
        emit_soft_particle(renderer, alpha_pass[i]);
    }
    for (size_t i = 0; i < additive_count; ++i) {
        emit_soft_particle(renderer, additive_pass[i]);
    }
}

void draw_tutorial_icon_3d(IRenderer& renderer, int32_t x, int32_t y, int32_t sz, float glow) {
    // 100% procedural sculpted compass-star / tactical beacon medallion (64x64 SSAA RGBA, zero 1998 sprites).
    static constexpr int32_t kS = 64;
    static std::vector<uint8_t> rgba;
    if (rgba.empty()) {
        rgba.assign(static_cast<size_t>(kS * kS) * 4u, 0u);
        for (int32_t py = 0; py < kS; ++py) {
            for (int32_t px = 0; px < kS; ++px) {
                const float fx = (static_cast<float>(px) + 0.5f - 32.0f) / 28.0f;
                const float fy = (static_cast<float>(py) + 0.5f - 32.0f) / 28.0f;
                const float r = std::hypot(fx, fy);
                const float ring = std::abs(r - 0.80f);
                const float ax = std::abs(fx);
                const float ay = std::abs(fy);
                // 4-point compass needle diamond + cardinal ticks
                const float star = std::min(ax * 2.4f + ay * 0.58f, ay * 2.4f + ax * 0.58f);
                float cov = 0.0f;
                if (ring < 0.14f) cov = std::max(cov, std::clamp((0.14f - ring) / 0.06f, 0.0f, 1.0f));
                if (star < 0.72f) cov = std::max(cov, std::clamp((0.72f - star) / 0.09f, 0.0f, 1.0f));
                if (r < 0.24f) cov = std::max(cov, std::clamp((0.24f - r) / 0.06f, 0.0f, 1.0f));
                if (cov <= 0.001f) continue;
                const float top_lit = std::clamp(0.68f - fy * 0.34f - fx * 0.14f, 0.35f, 1.05f);
                const uint8_t cr = static_cast<uint8_t>(std::clamp(std::lround(248.0f * top_lit), 0l, 255l));
                const uint8_t cg = static_cast<uint8_t>(std::clamp(std::lround(206.0f * top_lit), 0l, 255l));
                const uint8_t cb = static_cast<uint8_t>(std::clamp(std::lround(108.0f * top_lit), 0l, 255l));
                const size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(kS) + static_cast<size_t>(px)) * 4u;
                rgba[idx + 0u] = cr;
                rgba[idx + 1u] = cg;
                rgba[idx + 2u] = cb;
                rgba[idx + 3u] = static_cast<uint8_t>(std::clamp(std::lround(255.0f * cov), 0l, 255l));
            }
        }
    }
    (void)glow;
    renderer.draw_rgba_scaled_blended(x, y, sz, sz, kS, kS, rgba.data(), 1u, 0x54555431u);
}

void draw_sculpted_main_button(IRenderer& renderer,
                               const StartMenu3D& owner,
                               const MainButtonLayout& b,
                               const LayoutRect& r,
                               float glow,
                               bool pressed,
                               float pulse,
                               int32_t panel_alpha) {
    if (r.w <= 2 || r.h <= 2) return;

    const char* idle_rel = b.primary
        ? kBtnPrimaryIdleAsset
        : (b.accent_gold ? kBtnRejoinIdleAsset : kBtnSecondaryIdleAsset);
    const char* hover_rel = b.primary
        ? kBtnPrimaryHoverAsset
        : (b.accent_gold ? nullptr : kBtnSecondaryHoverAsset);

    const std::string idle_path = owner.asset_path(idle_rel);
    const int32_t px = r.x;
    const int32_t py = r.y;
    const int32_t pw = r.w;
    const int32_t ph = r.h;

    if (!renderer.draw_png_file(idle_path, px, py, pw, ph)) {
        if (b.primary) {
            draw_primary_button(renderer, r, b.label, glow, pressed, pulse, FontSize::Px18);
        } else {
            draw_framed_menu_button(renderer, r, b.label, glow, pressed, b.accent_gold, b.destructive, FontSize::Px14,
                                   b.accent_emerald, b.badge);
        }
        return;
    }

    // Smoothly crossfade sculpted hover plaque driven by hover/selection glow (+ gentle breathing pulse on Primary).
    if (hover_rel != nullptr) {
        float hover_f = b.primary
            ? std::clamp(0.10f * pulse + glow * (0.78f + 0.22f * pulse), 0.0f, 1.0f)
            : glow;
        if (pressed) hover_f *= 0.45f;
        const int32_t hover_alpha = std::clamp(
            static_cast<int32_t>(std::lround(static_cast<float>(panel_alpha) * hover_f)), 0, 255);
        if (hover_alpha > 1) {
            renderer.set_alpha_scale(hover_alpha);
            renderer.draw_png_file(owner.asset_path(hover_rel), px, py, pw, ph);
            renderer.set_alpha_scale(panel_alpha);
        }
    } else if (b.accent_gold && (glow > 0.02f || pressed)) {
        // Subtle warm amber-gold lift for the sculpted Rejoin banner when hovered/selected.
        const uint8_t rim_a = static_cast<uint8_t>(std::lround((pressed ? 110.0f : 74.0f) * std::max(glow, 0.35f)));
        if (r.w > 12 && r.h > 10) {
            renderer.fill_rect(r.x + 6, r.y + 4, r.w - 12, 2, with_alpha(kGold, rim_a));
        }
    }

    // Seat the carved plaques on the same oak and brass as the match bar.
    const int32_t inset = r.w / 16;
    const int32_t pin = std::clamp(r.h / 6, 5, 10);
    backyard::surface(renderer, {r.x + inset, r.y + r.h / 5, r.w - 2 * inset, r.h / 2});
    backyard::stud(renderer, r.x + inset, r.y + r.h * 9 / 20, pin);
    backyard::stud(renderer, r.right() - inset, r.y + r.h * 9 / 20, pin);

    // Inner recessed face bounds (accounting for chunky 3D extruded muddy underside along bottom).
    const int32_t inner_x = r.x + std::max(14, (r.w * 7) / 100);
    const int32_t inner_w = std::max(8, r.w - std::max(28, (r.w * 14) / 100));
    const int32_t inner_y = r.y + (r.h * 20) / 100;
    const int32_t inner_h = std::max(6, (r.h * (b.primary ? 54 : 48)) / 100);
    const int32_t face_cy = r.y + (r.h * (b.primary ? 46 : (b.accent_gold ? 45 : 44))) / 100;

    // Subtle warm terracotta-crimson recessed glaze & inner-rim accent on Quit when hovered or pressed.
    if (b.destructive && (glow > 0.04f || pressed) && inner_h > 8) {
        const float t = pressed ? 1.0f : glow;
        const uint8_t bar_a = static_cast<uint8_t>(std::lround(176.0f * t));
        const uint8_t tint_a = static_cast<uint8_t>(std::lround(26.0f * t));
        renderer.fill_rect(inner_x, inner_y, inner_w, inner_h, with_alpha(kTerracottaAccent, tint_a));
        renderer.fill_rect(inner_x, inner_y, 2, inner_h, with_alpha(kTerracottaAccent, bar_a));
    }

    // Crisp emerald rim glaze for Online Lobbies (Preview 1 v2).
    if (b.accent_emerald && inner_h > 8) {
        const uint8_t rim_a = static_cast<uint8_t>(std::lround(135.0f + 95.0f * glow));
        renderer.draw_rect(inner_x - 2, inner_y - 1, inner_w + 4, inner_h + 2, with_alpha(kEmeraldRim, rim_a));
        renderer.fill_rect(inner_x - 2, inner_y - 1, 2, inner_h + 2, with_alpha(kEmeraldRim, 225));
    }

    // Subtle grounded press shadow veil inside the recessed panel when held down.
    if (pressed && inner_w > 8 && inner_h > 6) {
        renderer.fill_rect(inner_x, inner_y, inner_w, inner_h, ColorRGBA{5, 8, 10, 44});
    }

    // Optional right-aligned emerald live count badge (e.g. "3 Open" on Online Lobbies).
    int32_t text_right = inner_x + inner_w - 4;
    if (!b.badge.empty() && inner_w >= 130) {
        const int32_t bw = std::clamp(renderer.get_text_width(b.badge, FontSize::Px10) + 12, 44, 70);
        const int32_t bh = std::clamp(inner_h - 2, 16, 20);
        const LayoutRect br{inner_x + inner_w - bw - 2, face_cy - bh / 2, bw, bh};
        renderer.fill_rect(br.x, br.y, br.w, br.h, ColorRGBA{22, 132, 74, 232});
        renderer.draw_rect(br.x, br.y, br.w, br.h, with_alpha(kEmeraldRim, 200));
        const int32_t btw = std::min(br.w - 6, renderer.get_text_width(b.badge, FontSize::Px10));
        renderer.draw_text_squeezed(b.badge, br.x + (br.w - btw) / 2,
                                    br.y + (br.h - font_cell_height(FontSize::Px10)) / 2,
                                    ColorRGBA{244, 255, 248, 255}, FontSize::Px10, br.w - 6);
        text_right = br.x - 6;
    }

    // Carved icon from assets/ui_3d/btn_icons.png (6 slots of 64x64) vertically centered in the recessed face.
    const int32_t slot = main_button_icon_slot(b.id);
    const int32_t icon_sz = b.primary
        ? std::clamp((r.h * 45) / 100, 18, 22)
        : std::clamp((r.h * 47) / 100, 16, 20);
    const int32_t icon_x = r.x + std::max(21, (r.w * 9) / 100);
    const int32_t icon_y = face_cy - icon_sz / 2;
    bool drew_icon = false;
    if (slot >= 0) {
        const float icon_vis = b.primary ? 1.0f : (0.90f + 0.10f * glow);
        const int32_t icon_alpha = std::clamp(
            static_cast<int32_t>(std::lround(static_cast<float>(panel_alpha) * icon_vis)), 0, 255);
        renderer.set_alpha_scale(icon_alpha);
        drew_icon = renderer.draw_png_file(
            owner.asset_path(kBtnIconsAsset), icon_x, icon_y, icon_sz, icon_sz,
            slot * kBtnIconSlotSize, 0, kBtnIconSlotSize, kBtnIconSlotSize);
        renderer.set_alpha_scale(panel_alpha);
    } else if (b.id == MainButtonId::InteractiveTutorial) {
        draw_tutorial_icon_3d(renderer, icon_x, icon_y, icon_sz, glow);
        drew_icon = true;
    }

    // Crisp shadowed label vertically centered in the recessed face with clean spacing after the carved icon.
    const FontSize font = b.primary ? FontSize::Px18 : FontSize::Px14;
    const int32_t text_x = drew_icon ? (icon_x + icon_sz + (b.primary ? 11 : 10)) : (inner_x + 4);
    const int32_t max_w = std::max(8, text_right - text_x);
    const int32_t th = font_cell_height(font);
    const int32_t text_y = face_cy - th / 2;

    const ColorRGBA shadow_col = b.primary
        ? ColorRGBA{6, 22, 12, 232}
        : (b.accent_gold ? ColorRGBA{28, 15, 4, 232} : ColorRGBA{5, 8, 12, 235});
    const ColorRGBA text_col = b.primary
        ? (pressed ? ColorRGBA{230, 248, 236, 255} : ColorRGBA{255, 255, 255, 255})
        : (b.accent_gold
            ? ColorRGBA{255, 244, 212, 255}
            : (b.destructive
                ? lerp_color(ColorRGBA{236, 236, 240, 248}, ColorRGBA{255, 224, 214, 255}, glow)
                : lerp_color(ColorRGBA{234, 240, 246, 246}, ColorRGBA{255, 252, 242, 255}, glow)));

    renderer.draw_text_squeezed(b.label, text_x + 1, text_y + 2, shadow_col, font, max_w);
    renderer.draw_text_squeezed(b.label, text_x, text_y + 1, with_alpha(shadow_col, 130), font, max_w);
    renderer.draw_text_squeezed(b.label, text_x, text_y, text_col, font, max_w);
}

}  // namespace

void StartMenu3D::render(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                         bool has_live_backdrop) const {
    if (canvas_w <= 0 || canvas_h <= 0) return;
    last_canvas_w_ = canvas_w;
    last_canvas_h_ = canvas_h;

    // 1. Live 3D perspective fly-over world is already rendered behind us when has_live_backdrop is true.
    if (!has_live_backdrop) {
        draw_fallback_backdrop(renderer, canvas_w, canvas_h);
    }

    const int32_t slide_dx = transition_.slide_offset_px();
    const int32_t panel_alpha = transition_.alpha_u8();

    if (menu.panel() == MenuPanel::Main) {
        draw_left_scrim(renderer, canvas_w, canvas_h);

        LayoutRect logo{}, notice{}, ver_pill{};
        std::vector<MainButtonLayout> buttons;
        compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver_pill);

        renderer.set_origin(slide_dx, 0);
        renderer.set_alpha_scale(panel_alpha);

        // 2. Reimagined 3D "ants!" emblem fitted at its exact natural aspect ratio (strictly zero subtitle / zero 1998 reuse).
        const std::string logo_file = asset_path(kAntsLogoAsset);
        int32_t draw_x = logo.x;
        int32_t draw_y = logo.y;
        int32_t draw_w = logo.w;
        int32_t draw_h = logo.h;
        int32_t iw = 0;
        int32_t ih = 0;
        if (renderer.query_png_size(logo_file, iw, ih) && iw > 0 && ih > 0) {
            const double scale = std::min(static_cast<double>(logo.w) / static_cast<double>(iw),
                                          static_cast<double>(logo.h) / static_cast<double>(ih));
            draw_w = std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(iw) * scale)));
            draw_h = std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(ih) * scale)));
            draw_y = logo.y + (logo.h - draw_h) / 2;
        }
        if (!renderer.draw_png_file(logo_file, draw_x, draw_y, draw_w, draw_h)) {
            renderer.draw_text("ants!", logo.x + 12, logo.y + 18, kGold, FontSize::Px35);
        }

        // 3. Sculpted button stack and header Quit button with tactile hover nudge, press sink, carved icons & crossfade glow.
        const float pulse = 0.5f + 0.5f * std::sin(pulse_sec_ * 2.4f);
        for (const MainButtonLayout& b : buttons) {
            const float glow = hover_glow(b.id);
            const bool is_pressed = (pressed_main_ == b.id);
            const LayoutRect draw_r{b.rect.x + hover_nudge_px(b.id), b.rect.y + press_sink_px(b.id),
                                    b.rect.w, b.rect.h};
            draw_sculpted_main_button(renderer, *this, b, draw_r, glow, is_pressed, pulse, panel_alpha);
            if (b.id == MainButtonId::Quit && selected_main_ == b.id) {
                renderer.draw_rect(draw_r.x - 2, draw_r.y - 2, draw_r.w + 4, draw_r.h + 4, kTerracottaAccent);
            }
        }
        if (panel_alpha > 0) {
            const LayoutRect logo_draw{draw_x, draw_y, draw_w, draw_h};
            const int32_t max_particle_y = buttons.empty()
                ? (logo_draw.bottom() + 24)
                : std::max(logo_draw.bottom() + 4, buttons.front().rect.y - 4);
            draw_start_menu_particles(renderer, logo_particles_, logo_draw, max_particle_y);
        }

        // Optional status / disconnect notice banner below buttons.
        if (notice.w > 0 && notice.h > 0 && !menu.message().empty()) {
            draw_framed_panel(renderer, notice, ColorRGBA{36, 16, 20, 224}, with_alpha(kCrimsonRim, 185));
            const int32_t ty = notice.y + (notice.h - font_cell_height(FontSize::Px12)) / 2;
            renderer.draw_text_squeezed(menu.message(), notice.x + 12, ty, ColorRGBA{255, 214, 214, 255},
                                        FontSize::Px12, std::max(16, notice.w - 24));
        }

        // Bottom-left navigation hint backed by a subtle dark-slate pill matching the bottom-right version pill.
        const std::string nav_hint = "Up / Down  \xC2\xB7  Enter  \xC2\xB7  Esc";
        const int32_t hint_tw = renderer.get_text_width(nav_hint, FontSize::Px12);
        const int32_t hint_th = font_cell_height(FontSize::Px12);
        const LayoutRect hint_pill{std::max(12, logo.x), canvas_h - 24, hint_tw + 16, 18};
        renderer.fill_rect(hint_pill.x, hint_pill.y, hint_pill.w, hint_pill.h, ColorRGBA{10, 15, 20, 198});
        backyard::surface(renderer, hint_pill);
        const int32_t hint_ty = hint_pill.y + (hint_pill.h - hint_th) / 2;
        renderer.draw_text(nav_hint, hint_pill.x + 8, hint_ty, ColorRGBA{244, 226, 188, 240}, FontSize::Px12);

        renderer.set_origin(0, 0);
        renderer.set_alpha_scale(255);

        // 4. Top-right Discord profile pill + right-half docked Ants & Uncles Lobby Chat card (Preview 1 v2).
        if (online_hub_enabled_) {
            renderer.set_alpha_scale(panel_alpha);
            DiscordPillLayout pill{};
            LayoutRect hub_panel{};
            compute_hub_layout(canvas_w, canvas_h, pill, hub_panel, &renderer);
            hub_chat_.render_discord_pill(renderer, pill);
            hub_chat_.render_panel(renderer, hub_panel, HubChatPanelStyle::DockedCard);
            renderer.set_alpha_scale(255);
        }

        // Subtle slate version pill bottom-right aligned cleanly behind CornerPlate's version text.
        if (!version_text_.empty()) {
            const int32_t vw = renderer.get_text_width(version_text_, FontSize::Px12);
            const LayoutRect pill{canvas_w - vw - 14, canvas_h - 16, vw + 12, 16};
            renderer.fill_rect(pill.x, pill.y, pill.w, pill.h, ColorRGBA{10, 15, 20, 186});
            backyard::surface(renderer, pill);
        }

        // 5. Full-screen Discord Sign-In Handoff Modal overlay when active (Preview 4).
        if (online_hub_enabled_ && hub_chat_.is_login_modal_open()) {
            hub_chat_.render_login_modal(renderer, canvas_w, canvas_h);
        }
        return;
    }

    // Sub-panels (Host Online, Join with Code, Single, Connecting, Room Code):
    // Dim the backdrop cleanly and draw a crisp weathered modal card.
    renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{6, 10, 14, 156});

    LayoutRect card{};
    std::string title, hint, server;
    std::vector<SubControlLayout> controls;
    compute_subpanel_layout(canvas_w, canvas_h, menu, card, title, controls, hint, server);

    renderer.set_origin(slide_dx, 0);
    renderer.set_alpha_scale(panel_alpha);

    draw_framed_panel(renderer, card, kPanelCard, with_alpha(kGold, 118));

    renderer.fill_rect(card.x + 1, card.y + 1, card.w - 2, 44, ColorRGBA{18, 25, 33, 215});
    renderer.fill_rect(card.x + 16, card.y + 45, card.w - 32, 1, ColorRGBA{240, 188, 86, 86});
    const int32_t title_y = card.y + (44 - font_cell_height(FontSize::Px20)) / 2;
    renderer.draw_text_squeezed(title.empty() ? "ANTS" : title, card.x + 24, title_y, kGold, FontSize::Px20, card.w - 48);

    const float pulse = 0.5f + 0.5f * std::sin(pulse_sec_ * 2.4f);
    for (const SubControlLayout& c : controls) {
        const LayoutRect& r = c.rect;
        switch (c.kind) {
            case MenuKind::Text: {
                if (c.identity_pill) {
                    draw_identity_pill(renderer, r, c.text);
                    break;
                }
                const ColorRGBA col = (c.tone == MenuTone::Bad) ? ColorRGBA{255, 138, 142, 255}
                                    : (c.tone == MenuTone::Dim) ? kTextMuted
                                                                : kTextSecondary;
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px12)) / 2;
                renderer.draw_text_squeezed(c.text, r.x + 2, ty, col, FontSize::Px12, std::max(16, r.w - 4));
                break;
            }
            case MenuKind::Notice: {
                const ColorRGBA bg = (c.tone == MenuTone::Bad) ? ColorRGBA{48, 18, 22, 228} : ColorRGBA{24, 34, 46, 224};
                const ColorRGBA bd = (c.tone == MenuTone::Bad) ? with_alpha(kCrimsonRim, 195) : with_alpha(kGold, 140);
                renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
                backyard::surface(renderer, r);
                renderer.draw_rect(r.x, r.y, r.w, r.h, bd);
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px12)) / 2;
                renderer.draw_text_squeezed(c.text, r.x + 12, ty, kTextPrimary, FontSize::Px12, std::max(16, r.w - 24));
                break;
            }
            case MenuKind::Code: {
                renderer.fill_rect(r.x, r.y, r.w, r.h, kPanelDeep);
                renderer.draw_rect(r.x, r.y, r.w, r.h, with_alpha(kGold, 200));
                const int32_t cw_text = std::min(r.w - 24, renderer.get_text_width(c.text, FontSize::Px27));
                const int32_t cx = r.x + (r.w - cw_text) / 2;
                const int32_t cy = r.y + (r.h - font_cell_height(FontSize::Px27)) / 2;
                renderer.draw_text_squeezed(c.text, cx, cy, kGold, FontSize::Px27, std::max(16, r.w - 24));
                break;
            }
            case MenuKind::Field: {
                const int32_t label_w = std::min(132, r.w / 3);
                const LayoutRect well{r.x + label_w, r.y, r.w - label_w, r.h};
                const int32_t ly = r.y + (r.h - font_cell_height(FontSize::Px14)) / 2;
                const std::string lbl = (c.id == MenuId::Code) ? "Room Code" : "Player Name";
                renderer.draw_text_squeezed(lbl, r.x + 2, ly, kTextSecondary, FontSize::Px14, label_w - 8);

                renderer.fill_rect(well.x, well.y, well.w, well.h, kPanelDeep);
                renderer.draw_rect(well.x, well.y, well.w, well.h, c.selected ? kEmeraldRim : kPanelBorder);
                const int32_t ty = well.y + (well.h - font_cell_height(FontSize::Px14)) / 2;
                if (c.all_selected && !c.text.empty()) {
                    const int32_t sw = std::min(well.w - 16, renderer.get_text_width(c.text, FontSize::Px14));
                    renderer.fill_rect(well.x + 8, well.y + 4, sw + 4, well.h - 8, ColorRGBA{36, 136, 86, 128});
                }
                const std::string shown = c.text + (c.caret ? "|" : "");
                if (!shown.empty()) {
                    renderer.draw_text_squeezed(shown, well.x + 10, ty, kTextPrimary, FontSize::Px14, std::max(12, well.w - 20));
                } else {
                    const std::string ph = (c.id == MenuId::Code) ? "Enter room code..." : "Enter name...";
                    renderer.draw_text_squeezed(ph, well.x + 10, ty, kTextMuted, FontSize::Px14, std::max(12, well.w - 20));
                }
                break;
            }
            case MenuKind::Cycler: {
                if (c.id == MenuId::HostVisibility && c.seg_left.w > 0 && c.seg_right.w > 0) {
                    draw_visibility_segmented_row(renderer, c,
                                                  vis_hovered_ == VisibilitySeg::Public,
                                                  vis_pressed_ == VisibilitySeg::Public,
                                                  vis_hovered_ == VisibilitySeg::Private,
                                                  vis_pressed_ == VisibilitySeg::Private);
                    break;
                }
                const ColorRGBA bg = c.pressed ? kBtnPress : (c.selected ? kBtnHover : kBtnIdle);
                const ColorRGBA bd = c.selected ? with_alpha(kGold, 210) : kPanelBorder;
                renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
                backyard::surface(renderer, r);
                renderer.draw_rect(r.x, r.y, r.w, r.h, bd);
                int32_t text_x = r.x + 12;
                if (c.team < 4) {
                    draw_team_dot(renderer, r.x + 14, r.y + r.h / 2, c.team);
                    text_x = r.x + 28;
                }
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px14)) / 2;
                renderer.draw_text_squeezed(c.text, text_x, ty, kTextSecondary, FontSize::Px14, std::max(40, r.w / 2 - 16));
                const std::string val = "<  " + c.value + "  >";
                const int32_t vw = std::min(r.w / 2, renderer.get_text_width(val, FontSize::Px14));
                renderer.draw_text_squeezed(val, r.right() - vw - 12, ty, c.selected ? kGold : kEmeraldRim, FontSize::Px14, std::max(40, r.w / 2));
                break;
            }
            case MenuKind::Button: {
                if (c.primary) {
                    draw_primary_button(renderer, r, c.text, c.selected ? 1.0f : 0.2f, c.pressed, pulse, FontSize::Px18);
                } else {
                    const bool is_copy_ok = (c.id == MenuId::Copy && menu.copied());
                    const bool center_sub = (menu.panel() == MenuPanel::Host || menu.panel() == MenuPanel::Join);
                    draw_framed_menu_button(renderer, r, c.text, c.selected ? 1.0f : 0.0f, c.pressed,
                                           is_copy_ok, c.id == MenuId::Cancel || (!center_sub && c.id == MenuId::Back),
                                           FontSize::Px14, false, {}, center_sub);
                }
                break;
            }
            default:
                break;
        }
    }

    if (!server.empty() || !hint.empty()) {
        const int32_t foot_top = card.bottom() - 34;
        renderer.fill_rect(card.x + 16, foot_top, card.w - 32, 1, ColorRGBA{160, 178, 198, 48});
        const int32_t foot_y = foot_top + (34 - font_cell_height(FontSize::Px12)) / 2;
        int32_t server_used = 0;
        if (!server.empty()) {
            const int32_t max_sw = std::max(40, (card.w - 48) * 40 / 100);
            server_used = std::min(max_sw, renderer.get_text_width(server, FontSize::Px12));
            renderer.draw_text_squeezed(server, card.x + 24, foot_y, kTextMuted, FontSize::Px12, max_sw);
        }
        if (!hint.empty()) {
            const int32_t max_hw = server.empty()
                ? std::max(40, card.w - 48)
                : std::max(40, card.w - 48 - server_used - 14);
            const int32_t hw = std::min(max_hw, renderer.get_text_width(hint, FontSize::Px12));
            const int32_t hx = server.empty() ? (card.x + (card.w - hw) / 2) : (card.right() - hw - 24);
            renderer.draw_text_squeezed(hint, hx, foot_y, kTextMuted, FontSize::Px12, max_hw);
        }
    }

    renderer.set_origin(0, 0);
    renderer.set_alpha_scale(255);
}

}  // namespace ants::app::ui_3d
