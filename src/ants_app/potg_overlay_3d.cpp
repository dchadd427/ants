#include "ants_app/potg_overlay_3d.hpp"

#include "ants_app/renderer.hpp"
#include "ants_app/scorecard_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace ants::app::ui_3d {
namespace {

using assets::ColorRGBA;

constexpr char kSeparator[] = "  \xC2\xB7  ";
constexpr ColorRGBA kGlassBase{11, 18, 27, 214};
constexpr ColorRGBA kGlassShadow{3, 6, 10, 170};
constexpr ColorRGBA kGlassRim{164, 186, 210, 74};
constexpr ColorRGBA kGold{244, 200, 88, 255};
constexpr ColorRGBA kTextPrimary{244, 248, 252, 255};
constexpr ColorRGBA kTextSecondary{186, 200, 216, 240};
constexpr ColorRGBA kSlateIdle{18, 27, 38, 220};
constexpr ColorRGBA kEmeraldHover{42, 186, 104, 250};
constexpr ColorRGBA kEmeraldDown{20, 122, 66, 250};
constexpr ColorRGBA kEmeraldRim{118, 246, 172, 230};
constexpr std::array<ColorRGBA, 4> kTeamAccent{{
    {62, 214, 126, 255}, {238, 86, 92, 255}, {88, 158, 254, 255}, {182, 190, 204, 255}
}};

ColorRGBA with_alpha(ColorRGBA color, uint8_t alpha) noexcept {
    return {color.r, color.g, color.b, alpha};
}

std::string fit_text(const IRenderer& r, std::string text, int32_t width, FontSize font) {
    if (r.get_text_width(text, font) <= width) return text;
    // Remove whole UTF-8 characters, including any continuation bytes.
    while (!text.empty()) {
        const auto byte = static_cast<unsigned char>(text.back());
        text.pop_back();
        if ((byte & 0xC0u) == 0x80u) continue;
        if (r.get_text_width(text + "...", font) <= width) {
            while (!text.empty() && text.back() == ' ') text.pop_back();
            return text + "...";
        }
    }
    return {};
}

void draw_label(IRenderer& r, const LayoutRect& box, const std::string& text, FontSize font,
                ColorRGBA color, bool centered = false) {
    if (text.empty() || box.w <= 1) return;
    const int32_t width = box.w - 1;
    const std::string fitted = fit_text(r, text, width, font);
    const int32_t x = box.x + (centered ? (width - r.get_text_width(fitted, font)) / 2 : 0);
    const int32_t y = box.y + (box.h - font_cell_height(font)) / 2;
    r.draw_text_squeezed(fitted, x + 1, y + 1, {4, 8, 12, 195}, font, width);
    r.draw_text_squeezed(fitted, x, y, color, font, width);
}

void draw_skip(IRenderer& r, const LayoutRect& btn, const PotgOverlayState& state) {
    const bool lit = state.skip_hovered || state.skip_pressed;
    const ColorRGBA fill = state.skip_pressed ? kEmeraldDown : (lit ? kEmeraldHover : kSlateIdle);
    if (lit) {
        r.fill_rect(btn.x - 3, btn.y - 3, btn.w + 6, btn.h + 6, with_alpha(kEmeraldRim, 32));
    }
    r.fill_rect(btn.x, btn.y, btn.w, btn.h, fill);
    r.draw_rect(btn.x, btn.y, btn.w, btn.h, lit ? kEmeraldRim : with_alpha(kEmeraldRim, 150));
    r.fill_rect(btn.x + 1, btn.y + 1, btn.w - 2, 1, {255, 255, 255, 34});

    const LayoutRect label{btn.x + 7, btn.y + (state.skip_pressed ? 1 : 0), btn.w - 14, btn.h};
    constexpr auto font = FontSize::Px14;
    std::string caption = "Skip  [Space / Esc]";
    if (btn.w < 140 || r.get_text_width(caption, font) >= label.w) caption = "Skip [Esc]";
    if (r.get_text_width(caption, font) >= label.w) caption = "Skip";
    draw_label(r, label, caption, font, kTextPrimary, true);
}

}  // namespace

PotgOverlayLayout compute_potg_overlay_layout(int32_t canvas_w, int32_t canvas_h) noexcept {
    PotgOverlayLayout layout;
    layout.canvas_w = canvas_w;
    layout.canvas_h = canvas_h;
    if (canvas_w < 320 || canvas_h < 200) return layout;

    const int32_t width = std::min(440, canvas_w - 16);
    const int32_t left = (canvas_w - width) / 2;
    layout.banner = {left, 6, width, 38};
    layout.accent_bar = {left + 2, 9, 3, 28};
    layout.progress_track = {left + 2, 40, width - 4, 2};
    const int32_t side = width >= 400 ? 110 : 72;
    layout.skip_btn = {left + width - side, 8, side - 4, 30};
    layout.name_box = {left + 9, 8, side - 10, 30};
    layout.eyebrow_box = {left + side, 8, width - 2 * side, 30};
    return layout;
}

bool potg_overlay_hit_skip(const PotgOverlayLayout& layout, int32_t x, int32_t y) noexcept {
    return layout.skip_btn.contains(x, y);
}

std::string format_potg_summary(const MatchReport::Play& play, const std::string& knocked_out_name) {
    std::string summary;
    if (play.kills > 0u) {
        summary = play.loot_stolen > 0 && play.kills > 1u
            ? std::to_string(play.kills) + " kills" : scorecard_kills_label(play.kills);
    }
    if (play.loot_stolen > 0) {
        if (!summary.empty()) summary += " & ";
        summary += "stole " + scorecard_grouped_number(play.loot_stolen);
        summary += play.loot_stolen == 1 ? " pt" : " pts";
    }
    const bool fallback = summary.empty();
    if (fallback && (play.bonuses & MatchReport::kBombChain) == 0u) summary = "clutch play";
    if ((play.bonuses & MatchReport::kBombChain) != 0u) summary += fallback ? "bomb chain" : " & bomb chain";
    if (play.seconds > 0u) {
        summary += " in " + std::to_string(play.seconds) + (play.seconds == 1u ? " sec" : " secs");
    }

    // Most important moments first so they survive truncation on compact canvases.
    const auto has = [&](uint8_t flag) { return (play.bonuses & flag) != 0u; };
    const auto tag = [&](const std::string& label) { summary += kSeparator + label; };
    if (has(MatchReport::kBigHeist)) {
        tag(play.raids >= 2u ? std::to_string(play.raids) + "-Thief heist" : "big heist");
    }
    if (has(MatchReport::kKnockedOut) && !knocked_out_name.empty()) tag("knocked out " + knocked_out_name);
    if (has(MatchReport::kWipedGroup)) tag("wiped a group");
    if (has(MatchReport::kMultiBurst)) tag("rapid multi-kill");
    if (has(MatchReport::kClutchSwing) && !fallback) tag("clutch play");
    if (has(MatchReport::kSavedHill)) tag("saved the hill");
    if (has(MatchReport::kStoppedLoot)) tag("stopped loot");
    return summary;
}

void render_potg_overlay_3d(IRenderer& r, const PotgOverlayState& state, const PotgOverlayLayout& layout) {
    const auto& card = layout.banner;
    if (!state.active || card.w <= 0 || card.h <= 0) return;

    // Ease the lettering and glint into place while keeping the Skip target stationary.
    const float t = std::clamp(state.anim_time_sec / 0.25f, 0.0f, 1.0f);
    const float ease = t * t * (3.0f - 2.0f * t);
    const int32_t inset = static_cast<int32_t>(std::lround(10.0f * (1.0f - ease)));
    const auto entering = [inset](LayoutRect box) {
        box.x += inset;
        box.w -= inset;
        return box;
    };
    const ColorRGBA team = kTeamAccent[state.team_id & 3u];
    r.fill_rect(card.x - 1, card.y - 1, card.w + 2, card.h + 2, kGlassShadow);
    r.fill_rect(card.x + 2, card.bottom(), card.w - 4, 3, {2, 4, 8, 120});
    r.fill_rect(card.x, card.y, card.w, card.h, kGlassBase);
    r.draw_rect(card.x, card.y, card.w, card.h, kGlassRim);
    r.fill_rect(card.x + 1, card.y + 1, card.w - 2, 1, with_alpha(kGold, 72));
    const int32_t glint = static_cast<int32_t>(std::lround(static_cast<float>(card.w - 2) * ease));
    if (glint > 0) r.fill_rect(card.x + 1, card.y + 1, glint, 1, with_alpha(kGold, 176));

    const auto& bar = layout.accent_bar;
    r.fill_rect(bar.x, bar.y, bar.w, bar.h, team);
    r.fill_rect(bar.right(), bar.y, 4, bar.h, with_alpha(team, 48));
    r.fill_rect(bar.right() + 4, bar.y, 6, bar.h, with_alpha(team, 20));

    draw_label(r, layout.eyebrow_box, "PLAY OF THE GAME", FontSize::Px14, kGold, true);
    draw_label(r, entering(layout.name_box), state.slow_motion ? "SLOW-MO" : state.player_name,
               FontSize::Px12, kTextSecondary, true);

    const auto& track = layout.progress_track;
    r.fill_rect(track.x, track.y, track.w, track.h, with_alpha(team, 58));
    const float progress = std::clamp(state.progress, 0.0f, 1.0f);
    const int32_t filled = static_cast<int32_t>(std::lround(static_cast<float>(track.w) * progress));
    if (filled > 0) r.fill_rect(track.x, track.y, filled, track.h, kGold);
    draw_skip(r, layout.skip_btn, state);
}

}  // namespace ants::app::ui_3d
