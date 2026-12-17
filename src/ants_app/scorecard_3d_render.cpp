// Frosted-glass 3D Scorecard & Match Stats renderer using 100% original procedural 3D UI + REAL live .glb models
// (zero baked/AI images, zero 1998 ants.chd sprites).

#include "ants_app/scorecard_3d.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/scorecard.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;
using Look = ScorecardModal::Look;
using Page = ScorecardModal::Page;

// Cohesive dark frosted-glass 3D UI palette (#0B121B translucent slate, warm gold #F4C858, emerald #2ECC71).
constexpr ColorRGBA kGlassBase{11, 18, 27, 214};
constexpr ColorRGBA kGlassDeep{8, 13, 20, 232};
constexpr ColorRGBA kGlassTile{16, 24, 36, 212};
constexpr ColorRGBA kGlassShadow{3, 6, 10, 170};
constexpr ColorRGBA kGlassRim{164, 186, 210, 74};
constexpr ColorRGBA kGlassTopGlint{255, 255, 255, 34};
constexpr ColorRGBA kDivider{154, 178, 204, 46};
constexpr ColorRGBA kRowSep{154, 178, 204, 86};

constexpr ColorRGBA kGold{244, 200, 88, 255};
constexpr ColorRGBA kCrimson{240, 106, 106, 255};
constexpr ColorRGBA kCrimsonBg{68, 22, 28, 215};
constexpr ColorRGBA kAmberBg{66, 48, 18, 220};

constexpr ColorRGBA kEmeraldIdle{30, 156, 86, 242};
constexpr ColorRGBA kEmeraldHover{42, 186, 104, 250};
constexpr ColorRGBA kEmeraldDown{20, 122, 66, 250};
constexpr ColorRGBA kEmeraldRim{118, 246, 172, 230};

constexpr ColorRGBA kSlateIdle{18, 27, 38, 220};
constexpr ColorRGBA kSlateHover{30, 44, 60, 238};
constexpr ColorRGBA kSlateDown{12, 18, 26, 242};

constexpr ColorRGBA kTextPrimary{244, 248, 252, 255};
constexpr ColorRGBA kTextSecondary{186, 200, 216, 240};
constexpr ColorRGBA kTextMuted{136, 152, 172, 210};

constexpr std::array<ColorRGBA, 4> kTeamAccent = {{
    ColorRGBA{62, 214, 126, 255},   // 0: Green
    ColorRGBA{238, 86, 92, 255},    // 1: Red
    ColorRGBA{88, 158, 254, 255},   // 2: Blue
    ColorRGBA{182, 190, 204, 255},  // 3: Black (obsidian-silver rim)
}};

constexpr std::array<ColorRGBA, 4> kTeamGlow = {{
    ColorRGBA{42, 168, 96, 255},
    ColorRGBA{204, 64, 72, 255},
    ColorRGBA{64, 124, 232, 255},
    ColorRGBA{130, 140, 158, 255},
}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

void pop_utf8_char(std::string& s) {
    while (!s.empty()) {
        const unsigned char ch = static_cast<unsigned char>(s.back());
        s.pop_back();
        if ((ch & 0xC0u) != 0x80u) break;
    }
}

std::string fit_text(const IRenderer& r, std::string text, int32_t max_w, FontSize font) {
    if (max_w <= 8 || text.empty()) return {};
    if (r.get_text_width(text, font) <= max_w) return text;
    while (!text.empty() && r.get_text_width(text + "...", font) > max_w) {
        pop_utf8_char(text);
    }
    while (!text.empty() && text.back() == ' ') text.pop_back();
    return text.empty() ? "..." : (text + "...");
}

void draw_text_shadowed(IRenderer& r, const std::string& text, int32_t x, int32_t y,
                        ColorRGBA col, FontSize font, int32_t max_w = 0) {
    if (text.empty()) return;
    if (max_w > 0) {
        r.draw_text_squeezed(text, x + 1, y + 1, ColorRGBA{4, 8, 12, 195}, font, max_w);
        r.draw_text_squeezed(text, x, y, col, font, max_w);
    } else {
        r.draw_text(text, x + 1, y + 1, ColorRGBA{4, 8, 12, 195}, font);
        r.draw_text(text, x, y, col, font);
    }
}

void draw_text_centered(IRenderer& r, const std::string& text, const LayoutRect& box,
                        ColorRGBA col, FontSize font, int32_t y_override = -1) {
    if (text.empty() || box.w <= 4) return;
    const int32_t max_w = std::max(8, box.w - 8);
    const std::string fitted = fit_text(r, text, max_w, font);
    const int32_t tw = std::min(max_w, r.get_text_width(fitted, font));
    const int32_t th = font_cell_height(font);
    const int32_t tx = box.x + (box.w - tw) / 2;
    const int32_t ty = y_override >= 0 ? y_override : (box.y + (box.h - th) / 2);
    draw_text_shadowed(r, fitted, tx, ty, col, font, max_w);
}

void draw_text_right(IRenderer& r, const std::string& text, int32_t right_x, int32_t y,
                     int32_t max_w, ColorRGBA col, FontSize font) {
    if (text.empty() || max_w <= 4) return;
    const int32_t tw = std::min(max_w, r.get_text_width(text, font));
    draw_text_shadowed(r, text, right_x - tw, y, col, font, max_w);
}

void draw_glass_panel(IRenderer& r, const LayoutRect& rect,
                      ColorRGBA fill = kGlassBase, ColorRGBA border = kGlassRim) {
    if (rect.w <= 2 || rect.h <= 2) return;
    r.fill_rect(rect.x - 1, rect.y - 1, rect.w + 2, rect.h + 2, kGlassShadow);
    r.fill_rect(rect.x + 2, rect.bottom(), std::max(0, rect.w - 4), 3, ColorRGBA{2, 4, 8, 120});
    r.fill_rect(rect.x, rect.y, rect.w, rect.h, fill);
    r.draw_rect(rect.x, rect.y, rect.w, rect.h, border);
    if (rect.w > 4) {
        r.fill_rect(rect.x + 1, rect.y + 1, rect.w - 2, 1, kGlassTopGlint);
    }
}

void draw_pill_badge(IRenderer& r, int32_t x, int32_t y, const std::string& label,
                     ColorRGBA bg, ColorRGBA border, ColorRGBA fg, int32_t& out_w) {
    const int32_t tw = r.get_text_width(label, FontSize::Px10);
    const int32_t pw = tw + 10;
    const int32_t ph = 15;
    r.fill_rect(x, y, pw, ph, bg);
    r.draw_rect(x, y, pw, ph, border);
    r.draw_text(label, x + 5, y + 2, fg, FontSize::Px10);
    out_w = pw;
}

void draw_action_button(IRenderer& r, const LayoutRect& rect, const std::string& label,
                        Look look, bool primary, bool gold_accent = false) {
    if (rect.w <= 4 || rect.h <= 4) return;
    const bool hover = (look == Look::Hover);
    const bool down = (look == Look::Down);

    if (primary) {
        if (hover && !down) {
            r.fill_rect(rect.x - 2, rect.y - 2, rect.w + 4, rect.h + 4, ColorRGBA{46, 204, 113, 62});
        }
        const ColorRGBA bg = down ? kEmeraldDown : (hover ? kEmeraldHover : kEmeraldIdle);
        const ColorRGBA rim = down ? kEmeraldRim : (hover ? ColorRGBA{168, 255, 204, 245} : ColorRGBA{88, 224, 146, 220});
        r.fill_rect(rect.x - 1, rect.y - 1, rect.w + 2, rect.h + 2, kGlassShadow);
        r.fill_rect(rect.x, rect.y, rect.w, rect.h, bg);
        if (!down && rect.h > 8) {
            r.fill_rect(rect.x + 1, rect.y + 1, rect.w - 2, rect.h / 2 - 1, ColorRGBA{180, 255, 212, hover ? uint8_t{42} : uint8_t{26}});
        }
        r.draw_rect(rect.x, rect.y, rect.w, rect.h, rim);
        r.fill_rect(rect.x + 1, rect.y + 1, rect.w - 2, 1, ColorRGBA{225, 255, 236, down ? uint8_t{40} : uint8_t{110}});
    } else {
        const ColorRGBA accent = gold_accent ? kGold : kGlassRim;
        const ColorRGBA bg = down ? kSlateDown : (hover ? kSlateHover : kSlateIdle);
        const ColorRGBA rim = down ? accent : (hover ? with_alpha(gold_accent ? kGold : kTextPrimary, 210) : with_alpha(accent, gold_accent ? uint8_t{165} : uint8_t{110}));
        r.fill_rect(rect.x - 1, rect.y - 1, rect.w + 2, rect.h + 2, kGlassShadow);
        r.fill_rect(rect.x, rect.y, rect.w, rect.h, bg);
        r.draw_rect(rect.x, rect.y, rect.w, rect.h, rim);
        if (!down && rect.w > 4) {
            r.fill_rect(rect.x + 1, rect.y + 1, rect.w - 2, 1, ColorRGBA{255, 255, 255, hover ? uint8_t{44} : uint8_t{26}});
        }
    }

    constexpr FontSize font = FontSize::Px12;
    const ColorRGBA fg = primary
        ? ColorRGBA{255, 255, 255, 255}
        : (gold_accent ? (down ? kGold : ColorRGBA{252, 224, 134, 255}) : (hover ? ColorRGBA{255, 255, 255, 255} : kTextPrimary));
    const int32_t max_w = std::max(8, rect.w - 14);
    const std::string fitted = fit_text(r, label, max_w, font);
    const int32_t tw = std::min(max_w, r.get_text_width(fitted, font));
    const int32_t th = font_cell_height(font);
    const int32_t tx = rect.x + (rect.w - tw) / 2;
    const int32_t ty = rect.y + (rect.h - th) / 2 + (down ? 1 : 0);
    draw_text_shadowed(r, fitted, tx, ty, fg, font, max_w);
}

void draw_medallion_well(IRenderer& r, const LayoutRect& rect, uint8_t team_id, bool champion = false) {
    if (rect.w <= 4 || rect.h <= 4) return;
    const ColorRGBA accent = kTeamAccent[team_id & 3u];
    const ColorRGBA glow = kTeamGlow[team_id & 3u];

    r.fill_rect(rect.x, rect.y, rect.w, rect.h, kGlassDeep);
    // Subtle studio backdrop gradient inside the medallion so the 3D ant silhouette separates cleanly
    const int32_t bands = 6;
    for (int32_t i = 0; i < bands; ++i) {
        const int32_t y0 = rect.y + (rect.h * i) / bands;
        const int32_t y1 = rect.y + (rect.h * (i + 1)) / bands;
        const float u = static_cast<float>(i + 1) / static_cast<float>(bands);
        const uint8_t a = static_cast<uint8_t>(std::lround((champion ? 62.0f : 44.0f) * u * u));
        if (y1 > y0 && a > 0) {
            r.fill_rect(rect.x + 1, y0, std::max(0, rect.w - 2), y1 - y0, with_alpha(glow, a));
        }
    }
    // Crisp team-colored pedestal floor highlight line at bottom of medallion
    r.fill_rect(rect.x + 2, rect.bottom() - 3, std::max(0, rect.w - 4), 2, with_alpha(accent, champion ? uint8_t{195} : uint8_t{145}));
    r.draw_rect(rect.x, rect.y, rect.w, rect.h, champion ? with_alpha(kGold, 190) : with_alpha(accent, 145));
}

void draw_medallion_glass_rim(IRenderer& r, const LayoutRect& rect, uint8_t team_id, bool champion = false) {
    if (rect.w <= 4 || rect.h <= 4) return;
    const ColorRGBA accent = kTeamAccent[team_id & 3u];
    r.draw_rect(rect.x, rect.y, rect.w, rect.h, champion ? with_alpha(kGold, 210) : with_alpha(accent, 165));
    r.fill_rect(rect.x + 1, rect.y + 1, std::max(0, rect.w - 2), 1, ColorRGBA{255, 255, 255, 42});
}

void draw_fallback_portrait_emblem(IRenderer& r, const LayoutRect& rect, uint8_t team_id) {
    // Minimal procedural geometric colony emblem used ONLY when OpenGL 3D is unavailable (headless unit tests).
    const ColorRGBA accent = kTeamAccent[team_id & 3u];
    const int32_t cx = rect.x + rect.w / 2;
    const int32_t cy = rect.y + rect.h / 2;
    const int32_t rad = std::max(4, std::min(rect.w, rect.h) / 4);
    r.fill_rect(cx - rad, cy - rad, rad * 2, rad * 2, with_alpha(accent, 185));
    r.draw_rect(cx - rad, cy - rad, rad * 2, rad * 2, ColorRGBA{255, 255, 255, 140});
}

void push_portrait(std::vector<render3d::AntPortraitRequest>& out,
                   const LayoutRect& rect, uint8_t team_id, ants::sim::AntType type,
                   float time_sec, float yaw_deg, float phase_offset,
                   bool head_closeup, bool celebrate) {
    render3d::AntPortraitRequest req{};
    req.rect = rect;
    req.team_id = team_id & 3u;
    req.ant_type = type;
    req.time_sec = time_sec;
    req.yaw_deg = yaw_deg;
    req.phase_offset = phase_offset;
    req.head_closeup = head_closeup;
    req.celebrate = celebrate;
    out.push_back(req);
}

void draw_fallback_stage(IRenderer& r, int32_t cw, int32_t ch, bool victory) {
    const ColorRGBA top = victory ? ColorRGBA{22, 46, 78, 255} : ColorRGBA{16, 14, 28, 255};
    const ColorRGBA bot = victory ? ColorRGBA{44, 58, 42, 255} : ColorRGBA{40, 20, 22, 255};
    constexpr int32_t kBands = 24;
    for (int32_t i = 0; i < kBands; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(kBands - 1);
        auto mix_u8 = [u](uint8_t a, uint8_t b) -> uint8_t {
            return static_cast<uint8_t>(std::lround(a + (b - a) * u));
        };
        const int32_t y0 = (ch * i) / kBands;
        const int32_t y1 = (ch * (i + 1)) / kBands;
        r.fill_rect(0, y0, cw, std::max(1, y1 - y0),
                    ColorRGBA{mix_u8(top.r, bot.r), mix_u8(top.g, bot.g), mix_u8(top.b, bot.b), 255});
    }
}

void draw_atmospheric_scrim(IRenderer& r, const Scorecard3DLayout& l, bool victory, bool stats_page, bool waiting) {
    if (stats_page) {
        r.fill_rect(0, 0, l.canvas_w, l.canvas_h, victory ? ColorRGBA{7, 12, 20, 118} : ColorRGBA{14, 10, 18, 142});
        return;
    }
    if (!victory && !waiting) {
        r.fill_rect(0, 0, l.canvas_w, l.canvas_h, ColorRGBA{24, 14, 24, 48});
        r.draw_gradient_v(0, 0, l.canvas_w, l.canvas_h, ColorRGBA{12, 10, 28, 72});
        r.draw_gradient_v(0, 0, l.canvas_w, l.canvas_h, ColorRGBA{42, 18, 18, 24}, true);
    }
    const int32_t top_h = std::min(l.canvas_h / 4, 86);
    r.draw_gradient_v(0, 0, l.canvas_w, top_h, ColorRGBA{5, 9, 15, 142});
    if (!waiting) {
        const int32_t scrim_w = std::min(l.canvas_w, l.winner_card.right() + 56);
        r.draw_gradient_h(0, 0, scrim_w, l.canvas_h, ColorRGBA{5, 9, 15, 115});
    }
}

uint64_t row_damage(const MatchReport& rep, const ScorecardModal::Row& row) noexcept {
    return static_cast<uint64_t>(rep.damage_done[row.first & 3u]) +
           (row.has_second() ? static_cast<uint64_t>(rep.damage_done[row.second & 3u]) : 0u) +
           (row.has_third() ? static_cast<uint64_t>(rep.damage_done[row.third & 3u]) : 0u);
}

ants::sim::AntType play_ant_class(const MatchReport::Play& play) noexcept {
    if ((play.bonuses & MatchReport::kBigHeist) != 0u && play.kills <= 1u) {
        return ants::sim::AntType::Thief;
    }
    if ((play.bonuses & MatchReport::kWipedGroup) != 0u ||
        ((play.bonuses & MatchReport::kMultiBurst) != 0u && play.kills >= 3u)) {
        return ants::sim::AntType::Bomber;
    }
    if ((play.bonuses & MatchReport::kBigHeist) != 0u) {
        return ants::sim::AntType::Thief;
    }
    if ((play.bonuses & MatchReport::kStoppedLoot) != 0u || (play.bonuses & MatchReport::kSavedHill) != 0u) {
        return ants::sim::AntType::Thief;
    }
    return ants::sim::AntType::Combat;
}

void draw_honors_section(IRenderer& r,
                         const ScorecardModal& m,
                         const Scorecard3DLayout& l,
                         float time_sec,
                         std::vector<render3d::AntPortraitRequest>& portraits) {
    if (!l.has_honors || !m.report().ok) return;
    const MatchReport& rep = m.report();
    const bool is_187 = m.game_mode() == sim::GameMode::Kills187;

    struct HonorDef {
        const char* title;
        const MatchReport::Honor* honor;
        std::string detail;
        ants::sim::AntType ant_type;
        float yaw_deg;
    };
    const HonorDef defs[3] = {
        {"MVP", &rep.mvp, std::to_string(rep.mvp.value / 10) + "% of the play",
         ants::sim::AntType::Worker, 18.0f},
        {"FIRST BLOOD", &rep.first_blood, "at " + scorecard_format_clock(rep.first_blood.turn),
         ants::sim::AntType::Combat, -18.0f},
        is_187
            ? HonorDef{"LAST STAND", &rep.last_stand, "out at " + scorecard_format_clock(rep.last_stand.turn),
                       ants::sim::AntType::Bomber, 22.0f}
            : HonorDef{"TOP THIEF", &rep.top_thief, scorecard_thief_detail(m),
                       ants::sim::AntType::Thief, 22.0f},
    };

    for (size_t i = 0; i < 3; ++i) {
        const LayoutRect& card = l.honor_cards[i];
        const MatchReport::Honor& h = *defs[i].honor;
        const ColorRGBA rim = h.present ? with_alpha(kTeamAccent[h.seat & 3u], 130) : kGlassRim;
        draw_glass_panel(r, card, kGlassBase, rim);

        // Top accent bar
        r.fill_rect(card.x + 1, card.y + 1, card.w - 2, 2,
                    h.present ? with_alpha(i == 0 ? kGold : kTeamAccent[h.seat & 3u], 210) : with_alpha(kTextMuted, 80));

        // Header label
        draw_text_centered(r, defs[i].title, LayoutRect{card.x, card.y + 5, card.w, 14},
                           i == 0 ? kGold : kTextSecondary, FontSize::Px10);

        const LayoutRect& pr = l.honor_portraits[i];
        if (!h.present) {
            r.fill_rect(pr.x, pr.y, pr.w, pr.h, kGlassDeep);
            r.draw_rect(pr.x, pr.y, pr.w, pr.h, ColorRGBA{120, 136, 154, 48});
            draw_text_centered(r, "None", LayoutRect{card.x, pr.bottom() + 6, card.w, 16}, kTextMuted, FontSize::Px12);
            continue;
        }

        draw_medallion_well(r, pr, h.seat, i == 0);
        push_portrait(portraits, pr, h.seat, defs[i].ant_type, time_sec, defs[i].yaw_deg,
                      0.85f * static_cast<float>(i + 1), true, i == 0);

        const int32_t name_y = pr.bottom() + 4;
        const int32_t detail_y = name_y + 14;
        draw_text_centered(r, m.seat_name(h.seat), LayoutRect{card.x + 4, name_y, card.w - 8, 14},
                           kTextPrimary, FontSize::Px12, name_y);
        if (detail_y + 10 <= card.bottom() - 2) {
            draw_text_centered(r, defs[i].detail, LayoutRect{card.x + 4, detail_y, card.w - 8, 12},
                               kTextMuted, FontSize::Px10, detail_y);
        }
    }
}

void draw_play_section(IRenderer& r,
                       const ScorecardModal& m,
                       const Scorecard3DLayout& l,
                       float time_sec,
                       std::vector<render3d::AntPortraitRequest>& portraits) {
    if (!l.has_play || !m.report().ok || !m.report().play.present) return;
    const MatchReport::Play& play = m.report().play;
    const ColorRGBA team_col = kTeamAccent[play.seat & 3u];

    draw_glass_panel(r, l.play_card, kGlassBase, with_alpha(kGold, 145));
    r.fill_rect(l.play_card.x + 1, l.play_card.y + 1, 3, l.play_card.h - 2, kGold);

    draw_medallion_well(r, l.play_portrait, play.seat, true);
    push_portrait(portraits, l.play_portrait, play.seat, play_ant_class(play), time_sec, 24.0f, 2.15f, false, true);

    // Header + timestamp
    const int32_t tx = l.play_text_x;
    const int32_t tw = l.play_text_w;
    int32_t cy = l.play_card.y + 10;
    const std::string hdr = "PLAY OF THE GAME  \xC2\xB7  " + scorecard_format_clock(play.turn);
    draw_text_shadowed(r, fit_text(r, hdr, tw, FontSize::Px10), tx, cy, kGold, FontSize::Px10, tw);
    cy += 16;

    // Line 1: who + combat kills / heist loot + duration (never prints "0 kills", adapts font/phrasing to avoid awkward truncation)
    const std::string seat_prefix = m.seat_name(play.seat) + ": ";
    const std::string loot_str = scorecard_grouped_number(play.loot_stolen) + (play.loot_stolen == 1 ? " pt" : " pts");
    std::string base = seat_prefix;
    if (play.kills == 0u && play.loot_stolen > 0) {
        base += "stole " + loot_str;
    } else if (play.kills > 0u && play.loot_stolen > 0) {
        base += (play.kills == 1u ? std::string("1 kill") : (std::to_string(play.kills) + " kills")) +
                " & stole " + loot_str;
    } else if (play.kills > 0u) {
        base += scorecard_kills_label(play.kills);
    } else {
        base += "clutch play";
    }
    const std::string dur_long = play.seconds > 0u
        ? (" in " + std::to_string(play.seconds) + (play.seconds == 1u ? " sec" : " secs"))
        : std::string();
    const std::string dur_short = play.seconds > 0u
        ? (" (" + std::to_string(play.seconds) + "s)")
        : std::string();
    const std::string full = base + dur_long;

    FontSize line1_font = FontSize::Px14;
    std::string line1_draw;
    if (r.get_text_width(full, FontSize::Px14) <= tw) {
        line1_draw = full;
    } else if (r.get_text_width(full, FontSize::Px12) <= tw) {
        line1_font = FontSize::Px12;
        line1_draw = full;
    } else if (!dur_short.empty() && r.get_text_width(base + dur_short, FontSize::Px12) <= tw) {
        line1_font = FontSize::Px12;
        line1_draw = base + dur_short;
    } else if (!dur_long.empty() && r.get_text_width(base, FontSize::Px12) <= tw) {
        line1_font = FontSize::Px12;
        line1_draw = base;
    } else {
        line1_font = FontSize::Px12;
        line1_draw = fit_text(r, base, tw, FontSize::Px12);
    }
    const int32_t line1_y = (line1_font == FontSize::Px12) ? (cy + 1) : cy;
    draw_text_shadowed(r, line1_draw, tx, line1_y, kTextPrimary, line1_font, tw);
    cy += 18;

    // Line 2: highlight moments (ordered by spectacle so truncation preserves top highlights)
    std::string moments;
    auto add_moment = [&](const std::string& s) {
        if (!moments.empty()) moments += ", ";
        moments += s;
    };
    if ((play.bonuses & MatchReport::kBigHeist) != 0u) {
        add_moment(play.raids >= 2u ? (std::to_string(play.raids) + "-Thief heist") : "big heist");
    }
    if ((play.bonuses & MatchReport::kMultiBurst) != 0u) {
        add_moment(play.kills >= 3u ? "rapid multi-kill" : "rapid burst");
    }
    if ((play.bonuses & MatchReport::kWipedGroup) != 0u) add_moment("wiped a group");
    if ((play.bonuses & MatchReport::kKnockedOut) != 0u) add_moment("knocked out " + m.seat_name(play.knocked_out));
    if ((play.bonuses & MatchReport::kSavedHill) != 0u) add_moment("saved the hill");
    if ((play.bonuses & MatchReport::kStoppedLoot) != 0u) add_moment("caught a Thief");
    if ((play.bonuses & MatchReport::kClutchSwing) != 0u) add_moment("clutch play");
    if (!moments.empty() && cy + 12 <= l.play_card.bottom() - 6) {
        draw_text_shadowed(r, fit_text(r, moments, tw, FontSize::Px10), tx, cy, with_alpha(team_col, 235), FontSize::Px10, tw);
    }

    if (m.watch_available() && l.watch_btn.w > 0) {
        draw_action_button(r, l.watch_btn, "Watch", m.watch_look(), false, true);
    }
}

void draw_score_bar(IRenderer& r, const LayoutRect& bar, double fraction, const ScorecardModal::Row& row) {
    if (bar.w <= 2 || bar.h <= 1) return;
    r.fill_rect(bar.x, bar.y, bar.w, bar.h, ColorRGBA{22, 32, 46, 220});
    const int32_t fill = std::max<int32_t>(2, static_cast<int32_t>(std::lround(static_cast<double>(bar.w) * std::clamp(fraction, 0.0, 1.0))));
    if (row.has_third()) {
        const int32_t s1 = std::max<int32_t>(1, fill / 3);
        const int32_t s2 = std::max<int32_t>(1, fill / 3);
        const int32_t s3 = std::max<int32_t>(1, fill - s1 - s2);
        r.fill_rect(bar.x, bar.y, s1, bar.h, kTeamAccent[row.first & 3u]);
        r.fill_rect(bar.x + s1, bar.y, s2, bar.h, kTeamAccent[row.second & 3u]);
        r.fill_rect(bar.x + s1 + s2, bar.y, s3, bar.h, kTeamAccent[row.third & 3u]);
    } else if (row.has_second()) {
        const int32_t half = std::max<int32_t>(1, fill / 2);
        r.fill_rect(bar.x, bar.y, half, bar.h, kTeamAccent[row.first & 3u]);
        r.fill_rect(bar.x + half, bar.y, std::max<int32_t>(1, fill - half), bar.h, kTeamAccent[row.second & 3u]);
    } else {
        r.fill_rect(bar.x, bar.y, fill, bar.h, kTeamAccent[row.first & 3u]);
    }
    r.fill_rect(bar.x, bar.y, fill, 1, ColorRGBA{255, 255, 255, 76});
}

void draw_podium_panels(IRenderer& r,
                        const ScorecardModal& m,
                        const Scorecard3DLayout& l,
                        float time_sec,
                        std::vector<render3d::AntPortraitRequest>& portraits) {
    const auto& rows = m.rows();
    if (rows.empty()) return;

    const MatchReport& rep = m.report();
    const bool counted = rep.ok;
    const bool is_187 = m.game_mode() == sim::GameMode::Kills187;
    const auto& win = rows[0];
    const float bar_u = std::clamp(static_cast<float>((m.clock_ms() - ScorecardModal::WAIT_MS) / 420.0), 0.0f, 1.0f);
    const float inv_u = 1.0f - bar_u;
    const double bar_ease = 0.30 + 0.70 * static_cast<double>(1.0f - inv_u * inv_u * inv_u);

    // 1. #1 Winner Spotlight Card
    const ColorRGBA win_accent = kTeamAccent[win.first & 3u];
    draw_glass_panel(r, l.winner_card, kGlassBase, with_alpha(kGold, 165));
    r.fill_rect(l.winner_card.x + 1, l.winner_card.y + 1, l.winner_card.w - 2, 2, kGold);

    // Top ribbon label + badges
    std::string ribbon = is_187 && m.result().standing < sim::MAX_PLAYERS
        ? "#1  LAST COLONY STANDING"
        : (win.has_second() ? "#1  ALLIED VICTORS" : "#1  MATCH WINNER");
    draw_text_shadowed(r, ribbon, l.winner_card.x + 12, l.winner_card.y + 8, kGold, FontSize::Px10);

    int32_t badge_x = l.winner_card.right() - 10;
    if (m.viewer_rank() == 0) {
        const std::string tag = "YOU";
        const int32_t bw = r.get_text_width(tag, FontSize::Px10) + 10;
        badge_x -= bw;
        int32_t used = 0;
        draw_pill_badge(r, badge_x, l.winner_card.y + 6, tag, ColorRGBA{38, 62, 48, 225}, with_alpha(win_accent, 210), kTextPrimary, used);
        badge_x -= 6;
    }
    if (scorecard_row_is_tied(m, 0u)) {
        const std::string tag = "TIE";
        const int32_t bw = r.get_text_width(tag, FontSize::Px10) + 10;
        badge_x -= bw;
        int32_t used = 0;
        draw_pill_badge(r, badge_x, l.winner_card.y + 6, tag, kAmberBg, kGold, kGold, used);
    }

    // Winner live 3D portrait medallion(s)
    draw_medallion_well(r, l.winner_portrait_a, win.first, true);
    push_portrait(portraits, l.winner_portrait_a, win.first, ants::sim::AntType::Combat,
                  time_sec, win.has_second() ? 22.0f : 18.0f, 0.0f, false, true);
    if (win.has_second() && l.winner_portrait_b.w > 0) {
        draw_medallion_well(r, l.winner_portrait_b, win.second, true);
        push_portrait(portraits, l.winner_portrait_b, win.second, ants::sim::AntType::Fire,
                      time_sec, -22.0f, 1.15f, false, true);
    }

    // Winner name(s) + giant warm-gold score
    int32_t wy = l.winner_card.y + 28;
    if (win.has_third()) {
        const std::string n1 = fit_text(r, win.name_first + ", " + win.name_second + " &", l.winner_info_w, FontSize::Px18);
        const std::string n2 = fit_text(r, win.name_third, l.winner_info_w, FontSize::Px18);
        draw_text_shadowed(r, n1, l.winner_info_x, wy, kTextPrimary, FontSize::Px18, l.winner_info_w);
        wy += 19;
        draw_text_shadowed(r, n2, l.winner_info_x, wy, kTextPrimary, FontSize::Px18, l.winner_info_w);
        wy += 22;
    } else if (win.has_second()) {
        const std::string n1 = fit_text(r, win.name_first + " &", l.winner_info_w, FontSize::Px18);
        const std::string n2 = fit_text(r, win.name_second, l.winner_info_w, FontSize::Px18);
        draw_text_shadowed(r, n1, l.winner_info_x, wy, kTextPrimary, FontSize::Px18, l.winner_info_w);
        wy += 19;
        draw_text_shadowed(r, n2, l.winner_info_x, wy, kTextPrimary, FontSize::Px18, l.winner_info_w);
        wy += 22;
    } else {
        const std::string nm = fit_text(r, win.name, l.winner_info_w, FontSize::Px20);
        draw_text_shadowed(r, nm, l.winner_info_x, wy + 2, kTextPrimary, FontSize::Px20, l.winner_info_w);
        wy += 28;
    }

    const std::string score_str = scorecard_grouped_number(win.score_value);
    const std::string unit_str = is_187 ? "KILLS" : "SCORE";
    const int32_t unit_w = r.get_text_width(unit_str, FontSize::Px10) + 10;
    const int32_t score_room = std::max(40, l.winner_info_w - unit_w);
    const FontSize score_font = win.has_second() ? FontSize::Px27 : FontSize::Px35;
    draw_text_shadowed(r, score_str, l.winner_info_x, wy, kGold, score_font, score_room);
    const int32_t drawn_sw = std::min(score_room, r.get_text_width(score_str, score_font));
    const int32_t unit_y = wy + font_cell_height(score_font) - font_cell_height(FontSize::Px10) - 5;
    draw_text_shadowed(r, unit_str, l.winner_info_x + drawn_sw + 7, unit_y, kTextMuted, FontSize::Px10);

    // Winner stat mini-tiles
    std::vector<std::pair<std::string, std::string>> tiles;
    if (is_187) {
        tiles.push_back({win.numbers[1], "LOST"});
        tiles.push_back({win.numbers[2], "LEFT"});
    } else {
        tiles.push_back({win.numbers[2], "KILLED"});
        tiles.push_back({win.numbers[1], "LOST"});
        tiles.push_back({win.numbers[3], "HATCHED"});
    }
    if (counted) tiles.push_back({scorecard_grouped_number(static_cast<int64_t>(row_damage(rep, win))), "DAMAGE"});
    for (size_t i = 0; i < tiles.size() && i < l.winner_tile_count; ++i) {
        const LayoutRect& tr = l.winner_tiles[i];
        r.fill_rect(tr.x, tr.y, tr.w, tr.h, kGlassTile);
        r.draw_rect(tr.x, tr.y, tr.w, tr.h, ColorRGBA{150, 174, 198, 48});
        draw_text_centered(r, tiles[i].first, LayoutRect{tr.x, tr.y + 3, tr.w, 16}, kTextPrimary, FontSize::Px14, tr.y + 3);
        draw_text_centered(r, tiles[i].second, LayoutRect{tr.x, tr.y + 20, tr.w, 11}, kTextMuted, FontSize::Px10, tr.y + 20);
    }

    // 2. #2..#4 Ranked Colonies Panel
    if (l.other_count > 0 && l.others_panel.w > 0) {
        draw_glass_panel(r, l.others_panel, kGlassBase, kGlassRim);
        draw_text_shadowed(r, "COLONY STANDINGS", l.others_panel.x + 12, l.others_panel.y + 6, kTextSecondary, FontSize::Px10);

        int32_t top_score = 1;
        for (const auto& row : rows) top_score = std::max(top_score, row.score_value);

        static constexpr std::array<ants::sim::AntType, 3> kRowAnts = {{
            ants::sim::AntType::Worker, ants::sim::AntType::Thief, ants::sim::AntType::Bomber
        }};

        for (size_t i = 0; i < l.other_count && i + 1 < rows.size(); ++i) {
            const auto& row = rows[i + 1];
            const RankedRow3D& rr = l.others[i];
            const bool is_you = (m.viewer_rank() == static_cast<int>(i + 1));
            const bool is_tied = scorecard_row_is_tied(m, i + 1);
            const bool is_left = scorecard_row_is_quitter(m, i + 1);
            const ColorRGBA team_col = kTeamAccent[row.first & 3u];

            if (i > 0) {
                r.fill_rect(rr.row_box.x + 4, rr.row_box.y, rr.row_box.w - 8, 1, kDivider);
            }
            if (is_you) {
                r.fill_rect(rr.row_box.x, rr.row_box.y + 2, rr.row_box.w, rr.row_box.h - 4, with_alpha(team_col, 24));
                r.fill_rect(rr.row_box.x, rr.row_box.y + 2, 2, rr.row_box.h - 4, team_col);
            }

            // Rank pill (standard competition ranking: tied rows share their earliest 1-based rank)
            const size_t row_rank = scorecard_row_rank(m, i + 1u);
            r.fill_rect(rr.rank_pill.x, rr.rank_pill.y, rr.rank_pill.w, rr.rank_pill.h, kGlassTile);
            r.draw_rect(rr.rank_pill.x, rr.rank_pill.y, rr.rank_pill.w, rr.rank_pill.h,
                        row_rank == 1u ? with_alpha(kGold, 140) : ColorRGBA{150, 174, 198, 56});
            draw_text_centered(r, "#" + std::to_string(row_rank), rr.rank_pill,
                               (is_you || row_rank == 1u) ? kGold : kTextSecondary, FontSize::Px12);

            // Live 3D portrait(s)
            draw_medallion_well(r, rr.portrait_a, row.first, false);
            push_portrait(portraits, rr.portrait_a, row.first, kRowAnts[i % kRowAnts.size()],
                          time_sec, row.has_second() ? 20.0f : 18.0f, 0.65f * static_cast<float>(i + 1), true, false);
            if (row.has_second() && rr.portrait_b.w > 0) {
                draw_medallion_well(r, rr.portrait_b, row.second, false);
                push_portrait(portraits, rr.portrait_b, row.second, ants::sim::AntType::Swimmer,
                              time_sec, -20.0f, 1.45f + 0.5f * static_cast<float>(i), true, false);
            }

            // Score right-aligned
            const int32_t top_y = rr.row_box.y + 8;
            const std::string sc_txt = scorecard_grouped_number(row.score_value);
            const int32_t sc_w = r.get_text_width(sc_txt, FontSize::Px18);
            draw_text_right(r, sc_txt, rr.text_right, top_y - 1, sc_w + 4,
                            is_left ? kTextMuted : (is_you ? kGold : kTextPrimary), FontSize::Px18);

            // Inline badges next to score
            int32_t right_avail = rr.text_right - sc_w - 8;
            auto place_right_badge = [&](const std::string& txt, ColorRGBA bg, ColorRGBA rim, ColorRGBA fg) {
                const int32_t bw = r.get_text_width(txt, FontSize::Px10) + 10;
                if (right_avail - bw <= rr.text_x + 48) return;
                right_avail -= bw;
                int32_t used = 0;
                draw_pill_badge(r, right_avail, top_y + 1, txt, bg, rim, fg, used);
                right_avail -= 5;
            };
            if (is_left) place_right_badge("LEFT", kCrimsonBg, kCrimson, kCrimson);
            if (is_tied) place_right_badge("TIE", kAmberBg, kGold, kGold);
            if (is_you) place_right_badge("YOU", ColorRGBA{32, 54, 44, 225}, with_alpha(team_col, 210), kTextPrimary);

            const int32_t name_room = std::max(40, right_avail - rr.text_x);
            if (row.has_third() && r.get_text_width(row.name, FontSize::Px14) > name_room) {
                draw_text_shadowed(r, fit_text(r, row.name_first + ", " + row.name_second + " &", name_room, FontSize::Px12),
                                   rr.text_x, top_y - 2, kTextPrimary, FontSize::Px12, name_room);
                draw_text_shadowed(r, fit_text(r, row.name_third, name_room, FontSize::Px12),
                                   rr.text_x, top_y + 11, kTextPrimary, FontSize::Px12, name_room);
            } else if (row.has_second() && r.get_text_width(row.name, FontSize::Px14) > name_room) {
                draw_text_shadowed(r, fit_text(r, row.name_first + " &", name_room, FontSize::Px12),
                                   rr.text_x, top_y - 2, kTextPrimary, FontSize::Px12, name_room);
                draw_text_shadowed(r, fit_text(r, row.name_second, name_room, FontSize::Px12),
                                   rr.text_x, top_y + 11, kTextPrimary, FontSize::Px12, name_room);
            } else {
                draw_text_shadowed(r, fit_text(r, row.name, name_room, FontSize::Px14),
                                   rr.text_x, top_y, is_left ? kTextSecondary : kTextPrimary, FontSize::Px14, name_room);
            }

            // Animated score bar
            const double frac = top_score > 0
                ? (static_cast<double>(std::max(0, row.score_value)) / static_cast<double>(top_score)) * bar_ease
                : 0.0;
            draw_score_bar(r, rr.score_bar, frac, row);

            // Compact stat strip below score bar
            std::string sub = is_187
                ? ("Lost " + row.numbers[1] + "  \xC2\xB7  Left " + row.numbers[2])
                : ("Killed " + row.numbers[2] + "  \xC2\xB7  Lost " + row.numbers[1] + "  \xC2\xB7  Hatched " + row.numbers[3]);
            if (counted) sub += "  \xC2\xB7  Dmg " + scorecard_grouped_number(static_cast<int64_t>(row_damage(rep, row)));
            const int32_t sub_y = rr.score_bar.bottom() + 4;
            const int32_t sub_w = std::max(40, rr.text_right - rr.text_x);
            draw_text_shadowed(r, fit_text(r, sub, sub_w, FontSize::Px10), rr.text_x, sub_y, kTextMuted, FontSize::Px10, sub_w);
        }
    }

    // 3. Subtle floating podium stage caption pill right along the bottom edge of the open 3D showcase
    if (l.stage_window.w > 180 && l.stage_window.h > 110) {
        const std::string cap = win.has_third()
            ? (win.name_first + ", " + win.name_second + " & " + win.name_third)
            : (win.has_second()
                ? (win.name_first + " & " + win.name_second)
                : (win.name + " Colony"));
        const int32_t cap_w = std::min(l.stage_window.w - 24, r.get_text_width(cap, FontSize::Px12) + 26);
        const LayoutRect pill{l.stage_window.x + (l.stage_window.w - cap_w) / 2, l.stage_window.bottom() - 24, cap_w, 20};
        r.fill_rect(pill.x, pill.y, pill.w, pill.h, ColorRGBA{8, 14, 22, 168});
        r.draw_rect(pill.x, pill.y, pill.w, pill.h, with_alpha(kGold, 130));
        draw_text_centered(r, cap, pill, kGold, FontSize::Px12);
    }

    // 4. Honors & Play of the Game in lower-right (when report.ok)
    if (counted) {
        draw_honors_section(r, m, l, time_sec, portraits);
        draw_play_section(r, m, l, time_sec, portraits);
    }
}

void draw_stats_panels(IRenderer& r,
                       const ScorecardModal& m,
                       const Scorecard3DLayout& l,
                       float time_sec,
                       std::vector<render3d::AntPortraitRequest>& portraits) {
    const MatchReport& rep = m.report();
    const bool is_187 = m.game_mode() == sim::GameMode::Kills187;
    const auto& rows = m.rows();

    std::vector<uint8_t> seats;
    std::vector<bool> new_group;
    for (const auto& row : rows) {
        seats.push_back(row.first);
        new_group.push_back(true);
        if (row.has_second()) {
            seats.push_back(row.second);
            new_group.push_back(false);
        }
        if (row.has_third()) {
            seats.push_back(row.third);
            new_group.push_back(false);
        }
    }

    std::vector<std::array<int64_t, 8>> vals(seats.size());
    for (size_t q = 0; q < seats.size(); ++q) {
        const size_t t = seats[q] & 3u;
        if (is_187) {
            vals[q] = {static_cast<int64_t>(rep.damage_done[t]), static_cast<int64_t>(rep.damage_taken[t]),
                       rep.bombs_set[t], rep.fires_lit[t], rep.raids[t], rep.loot[t], 0, 0};
        } else {
            vals[q] = {static_cast<int64_t>(rep.damage_done[t]), static_cast<int64_t>(rep.damage_taken[t]),
                       rep.food_trips[t], rep.food_points[t],
                       rep.bombs_set[t], rep.fires_lit[t], rep.raids[t], rep.loot[t]};
        }
    }

    // Column leader gold highlights (ties share gold highlight cleanly when > 0)
    std::array<int64_t, 8> col_best{};
    for (size_t c = 0; c < l.stats_col_count; ++c) {
        int64_t best = 0;
        for (size_t q = 0; q < seats.size(); ++q) best = std::max(best, vals[q][c]);
        col_best[c] = best;
    }

    draw_glass_panel(r, l.stats_table, ColorRGBA{10, 16, 25, 224}, kGlassRim);
    r.fill_rect(l.stats_table.x + 1, l.stats_table.y + 1, l.stats_table.w - 2, 2, with_alpha(kGold, 190));

    // Group headers (COMBAT, ECONOMY, SPECIALS)
    static constexpr const char* kGroupsStd[3] = {"COMBAT", "ECONOMY", "SPECIALS"};
    static constexpr const char* kGroups187[2] = {"COMBAT", "SPECIALS"};
    for (size_t g = 0; g < l.stats_group_count; ++g) {
        const LayoutRect& gr = l.stats_group_rects[g];
        const char* gname = is_187 ? kGroups187[g] : kGroupsStd[g];
        draw_text_centered(r, gname, gr, kGold, FontSize::Px10);
        r.fill_rect(gr.x, gr.bottom() - 1, gr.w, 1, with_alpha(kGold, 110));
    }

    // Column sub-headers
    draw_text_shadowed(r, "COLONY", l.stats_table.x + 16, l.stats_sub_y, kTextMuted, FontSize::Px10);
    static constexpr const char* kSubsStd[8] = {"Dmg Done", "Dmg Taken", "Trips", "Food Pts", "Bombs", "Fires", "Raids", "Loot"};
    static constexpr const char* kSubs187[6] = {"Dmg Done", "Dmg Taken", "Bombs", "Fires", "Raids", "Loot"};
    for (size_t c = 0; c < l.stats_col_count; ++c) {
        const char* lbl = is_187 ? kSubs187[c] : kSubsStd[c];
        draw_text_right(r, lbl, l.stats_col_right[c], l.stats_sub_y, l.stats_col_w + 4, kTextSecondary, FontSize::Px10);
    }

    r.fill_rect(l.stats_table.x + 8, l.stats_sub_y + 16, l.stats_table.w - 16, 1, kRowSep);

    // Player rows
    for (size_t q = 0; q < seats.size() && q < l.stats_row_count; ++q) {
        const StatsRow3D& sr = l.stats_rows[q];
        const uint8_t seat = seats[q] & 3u;
        const bool is_you = (seat == m.local_seat());
        const ColorRGBA team_col = kTeamAccent[seat];

        if (q > 0) {
            r.fill_rect(sr.row_box.x + 4, sr.row_box.y, sr.row_box.w - 8, 1, new_group[q] ? kRowSep : kDivider);
        }
        if (is_you) {
            r.fill_rect(sr.row_box.x, sr.row_box.y + 2, sr.row_box.w, sr.row_box.h - 4, with_alpha(team_col, 24));
        }
        // Left team color stripe
        r.fill_rect(sr.row_box.x, sr.row_box.y + 5, 3, sr.row_box.h - 10, team_col);

        // Live 3D mini-portrait medallion
        draw_medallion_well(r, sr.portrait, seat, false);
        push_portrait(portraits, sr.portrait, seat, ants::sim::AntType::Worker,
                      time_sec, 20.0f, 0.75f * static_cast<float>(q), true, false);

        const int32_t mid_y = sr.row_box.y + (sr.row_box.h - font_cell_height(FontSize::Px14)) / 2;
        std::string pname = m.seat_name(seat);
        if (is_you) pname += " (you)";
        draw_text_shadowed(r, fit_text(r, pname, sr.name_w, FontSize::Px14),
                           sr.name_x, mid_y, is_you ? kGold : kTextPrimary, FontSize::Px14, sr.name_w);

        for (size_t c = 0; c < l.stats_col_count; ++c) {
            const int64_t val = vals[q][c];
            const bool is_leader = (col_best[c] > 0 && val == col_best[c]);
            const std::string num_str = scorecard_grouped_number(val);
            draw_text_right(r, num_str, sr.col_right[c], mid_y, l.stats_col_w - 2,
                            is_leader ? kGold : kTextPrimary, FontSize::Px14);
            if (is_leader) {
                const int32_t uw = std::min(l.stats_col_w - 6, r.get_text_width(num_str, FontSize::Px14));
                r.fill_rect(sr.col_right[c] - uw, mid_y + 16, uw, 2, with_alpha(kGold, 165));
            }
        }
    }

    // Bottom strip: Honors cards + Play of the Game (with clickable Watch button!)
    draw_honors_section(r, m, l, time_sec, portraits);
    draw_play_section(r, m, l, time_sec, portraits);
}

void draw_waiting_panel(IRenderer& r, const ScorecardModal& m, const Scorecard3DLayout& l) {
    draw_glass_panel(r, l.waiting_card, ColorRGBA{10, 16, 25, 224}, with_alpha(kGold, 165));
    r.fill_rect(l.waiting_card.x + 1, l.waiting_card.y + 1, l.waiting_card.w - 2, 2, kGold);

    draw_text_centered(r, "GAME OVER", LayoutRect{l.waiting_card.x, l.waiting_card.y + 18, l.waiting_card.w, 30},
                       kGold, FontSize::Px24);
    draw_text_centered(r, "GAME OVER \xE2\x80\x94 Tallying colony scores...",
                       LayoutRect{l.waiting_card.x + 12, l.waiting_card.y + 54, l.waiting_card.w - 24, 20},
                       kTextPrimary, FontSize::Px14);

    // Subtle animated progress bar for the 250 ms waiting beat
    const LayoutRect bar{l.waiting_card.x + 48, l.waiting_card.bottom() - 22, l.waiting_card.w - 96, 6};
    r.fill_rect(bar.x, bar.y, bar.w, bar.h, ColorRGBA{24, 34, 48, 220});
    const double u = std::clamp(m.clock_ms() / ScorecardModal::WAIT_MS, 0.08, 1.0);
    const int32_t fill = std::max<int32_t>(4, static_cast<int32_t>(std::lround(static_cast<double>(bar.w) * u)));
    r.fill_rect(bar.x, bar.y, fill, bar.h, kGold);
    r.fill_rect(bar.x, bar.y, fill, 1, ColorRGBA{255, 245, 200, 180});
}

}  // namespace

void render_scorecard_3d(IRenderer& renderer,
                         const ScorecardModal& modal,
                         const Scorecard3DLayout& layout,
                         const assets::AssetArchive& /*assets*/) {
    const float time_sec = static_cast<float>(modal.clock_ms() * 0.001);
    const bool waiting = modal.is_waiting();
    const bool stats_page = !waiting && modal.report().ok && modal.page() == Page::Stats;

    // Resolve winning colony team(s) even during the initial 250 ms waiting phase
    uint8_t win_a = 0u;
    uint8_t win_b = sim::PLAYER_NEUTRAL;
    if (!modal.rows().empty()) {
        win_a = modal.rows()[0].first & 3u;
        if (modal.rows()[0].has_second()) win_b = modal.rows()[0].second & 3u;
    } else {
        const auto preview_rows = modal.result().rows(modal.local_seat());
        if (!preview_rows.empty()) {
            win_a = preview_rows[0].first & 3u;
            if (preview_rows[0].has_second()) win_b = preview_rows[0].second & 3u;
        }
    }

    const int rank = modal.viewer_rank();
    const bool victory = waiting ? modal.result().is_winner(modal.local_seat()) : (rank <= 0);

    // 1. Live full-bleed 3D perspective podium stage (REAL .glb anthill(s) & celebrating ant squad(s))
    render3d::PodiumStageParams stage{};
    stage.canvas_w = layout.canvas_w;
    stage.canvas_h = layout.canvas_h;
    stage.viewport_rect = LayoutRect{0, 0, layout.canvas_w, layout.canvas_h};
    stage.winner_team_a = win_a;
    stage.winner_team_b = win_b;
    stage.victory = victory;
    stage.waiting = waiting;
    stage.stats_page = stats_page;
    stage.time_sec = time_sec;
    stage.stage_focus_x = layout.podium_focus_x;
    stage.stage_focus_y = layout.podium_focus_y;

    const bool live_stage = renderer.render_3d_podium_stage(stage);
    if (!live_stage) {
        draw_fallback_stage(renderer, layout.canvas_w, layout.canvas_h, victory);
    }

    // 2. Subtle atmospheric scrim (golden-hour clean open window on Victory vs twilight dusk on Defeat)
    draw_atmospheric_scrim(renderer, layout, victory, stats_page, waiting);

    // 3. Top Header Title + Subtitle + Action Buttons
    if (!waiting) {
        std::string title;
        ColorRGBA title_col = kGold;
        if (stats_page) {
            title = "MATCH STATS";
            title_col = kGold;
        } else if (rank == 0) {
            title = "VICTORY!";
            title_col = kGold;
        } else if (rank > 0) {
            title = "DEFEAT";
            title_col = kCrimson;
        } else {
            title = "GAME OVER";
            title_col = kGold;
        }
        draw_text_shadowed(renderer, title, layout.header_box.x, layout.header_box.y - 2,
                           title_col, FontSize::Px35, layout.header_box.w);
        const std::string sub = scorecard_subtitle(modal);
        if (!sub.empty()) {
            const int32_t sub_w = stats_page ? layout.subtitle_box.w : std::max(layout.winner_card.w, layout.header_box.w);
            draw_text_shadowed(renderer, fit_text(renderer, sub, sub_w, FontSize::Px14),
                               layout.subtitle_box.x, layout.subtitle_box.y + 1, kTextPrimary, FontSize::Px14, sub_w);
        }
    }

    // Action buttons (top-right): All stats <-> Back to results, Back to Ants & Uncles / Main Menu, Back to Lobby / Leave Game
    if (layout.link_btn.w > 0) {
        const std::string lbl = stats_page ? "< Back to results" : "All stats >";
        draw_action_button(renderer, layout.link_btn, lbl, modal.link_look(), false, true);
    }
    if (layout.hub_btn.w > 0) {
        const std::string hub_lbl = modal.hub_label().empty() ? std::string("Back to Ants & Uncles") : modal.hub_label();
        draw_action_button(renderer, layout.hub_btn, hub_lbl, modal.hub_look(), false, false);
    }
    if (layout.leave_btn.w > 0) {
        const std::string lbl = modal.room_choice()
            ? (modal.room_label().empty() ? std::string("Back to the room") : modal.room_label())
            : std::string("Leave Game");
        draw_action_button(renderer, layout.leave_btn, lbl, modal.leave_look(), true, false);
    }

    // 4. Frosted-glass page panels + collect all live 3D .glb ant portrait requests
    std::vector<render3d::AntPortraitRequest> portraits;
    portraits.reserve(12u);

    if (waiting) {
        draw_waiting_panel(renderer, modal, layout);
    } else if (stats_page) {
        draw_stats_panels(renderer, modal, layout, time_sec, portraits);
    } else {
        draw_podium_panels(renderer, modal, layout, time_sec, portraits);
    }

    // 5. Render ALL real live animated 3D .glb ant portraits inside their frosted-glass medallions!
    if (!portraits.empty()) {
        const bool rendered_3d = renderer.render_3d_ant_portraits(portraits);
        for (const auto& req : portraits) {
            if (!rendered_3d) {
                draw_fallback_portrait_emblem(renderer, req.rect, req.team_id);
            }
            const bool champ = (req.rect == layout.winner_portrait_a || req.rect == layout.winner_portrait_b || req.rect == layout.play_portrait);
            draw_medallion_glass_rim(renderer, req.rect, req.team_id, champ);
        }
    }
}

}  // namespace ants::app::ui_3d
