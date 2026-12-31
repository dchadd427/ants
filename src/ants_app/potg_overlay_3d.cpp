#include "ants_app/potg_overlay_3d.hpp"

#include "ants_app/renderer.hpp"
#include "ants_app/scorecard_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace ants::app::ui_3d {
namespace {

using assets::ColorRGBA;

constexpr char kSeparator[] = "  \xC2\xB7  ";
constexpr ColorRGBA kGlassBase{11, 18, 27, 214};
constexpr ColorRGBA kVeilBackdrop{7, 11, 17, 255};
constexpr ColorRGBA kVeilEdge{4, 7, 12, 255};
constexpr ColorRGBA kVeilBand{12, 18, 28, 255};
constexpr ColorRGBA kVeilCard{13, 21, 31, 248};
constexpr ColorRGBA kTrackWell{6, 10, 16, 255};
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

PotgOverlayLayout compute_potg_overlay_layout(int32_t canvas_w, int32_t canvas_h, bool loading) noexcept {
    PotgOverlayLayout layout;
    layout.canvas_w = canvas_w;
    layout.canvas_h = canvas_h;
    layout.loading = loading;
    if (canvas_w < 320 || canvas_h < 200) return layout;

    if (loading) {
        const int32_t width = std::min(520, canvas_w - 32);
        const int32_t height = std::min(206, canvas_h - 32);
        const int32_t left = (canvas_w - width) / 2;
        const int32_t top = (canvas_h - height) / 2;
        const int32_t pad_x = 20;
        const int32_t inner_x = left + pad_x;
        const int32_t inner_w = std::max(1, width - pad_x * 2);
        const int32_t skip_w = std::min(200, inner_w);
        const int32_t skip_h = 32;

        layout.banner = {left, top, width, height};
        layout.accent_bar = {left + 2, top + 10, 4, std::max(1, height - 20)};
        layout.eyebrow_box = {inner_x, top + 18, inner_w, 28};
        layout.name_box = {inner_x, top + 52, inner_w, 22};
        layout.summary_box = {inner_x, top + 78, inner_w, 18};
        layout.status_box = {inner_x, top + 106, inner_w, 16};
        layout.progress_track = {inner_x, top + 128, inner_w, 10};
        layout.skip_btn = {left + (width - skip_w) / 2, top + height - skip_h - 18, skip_w, skip_h};
        return layout;
    }

    const int32_t width = std::min(680, canvas_w - 16);
    const int32_t left = (canvas_w - width) / 2;
    layout.banner = {left, 6, width, 40};
    layout.accent_bar = {left + 2, 9, 3, 30};
    layout.progress_track = {left + 2, 42, width - 4, 2};
    const int32_t side = width >= 500 ? 114 : 88;
    layout.skip_btn = {left + width - side, 8, side - 4, 32};
    layout.name_box = {left + 9, 8, side - 10, 32};
    layout.eyebrow_box = {left + side, 8, width - 2 * side, 15};
    layout.summary_box = {left + side, 24, width - 2 * side, 16};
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
    if (!state.active) return;

    if (state.loading) {
        const PotgOverlayLayout veil = layout.loading
            ? layout
            : compute_potg_overlay_layout(layout.canvas_w, layout.canvas_h, true);
        const auto& card = veil.banner;
        if (veil.canvas_w <= 0 || veil.canvas_h <= 0 || card.w <= 0 || card.h <= 0) return;

        const ColorRGBA team = kTeamAccent[state.team_id & 3u];
        // 100% opaque obsidian backdrop masks the pre-clip seek completely (zero visible world rewind).
        r.fill_rect(0, 0, veil.canvas_w, veil.canvas_h, kVeilBackdrop);
        const int32_t edge_h = std::max(24, veil.canvas_h / 5);
        r.fill_rect(0, 0, veil.canvas_w, edge_h, kVeilEdge);
        r.fill_rect(0, veil.canvas_h - edge_h, veil.canvas_w, edge_h, kVeilEdge);
        const int32_t band_y = std::max(0, card.y - 26);
        const int32_t band_h = std::min(veil.canvas_h - band_y, card.h + 52);
        r.fill_rect(0, band_y, veil.canvas_w, band_h, kVeilBand);
        r.fill_rect(0, band_y, veil.canvas_w, 1, with_alpha(kGold, 36));
        r.fill_rect(0, band_y + band_h - 1, veil.canvas_w, 1, with_alpha(kGold, 36));
        r.fill_rect(card.x - 14, card.y - 14, card.w + 28, card.h + 28, with_alpha(team, 14));

        // Centered obsidian-and-gold glass card.
        r.fill_rect(card.x - 2, card.y - 2, card.w + 4, card.h + 4, kGlassShadow);
        r.fill_rect(card.x + 4, card.bottom(), card.w - 8, 5, {2, 4, 8, 160});
        r.fill_rect(card.x, card.y, card.w, card.h, kVeilCard);
        r.draw_rect(card.x, card.y, card.w, card.h, with_alpha(kGlassRim, 96));
        r.fill_rect(card.x + 1, card.y + 1, card.w - 2, 2, with_alpha(kGold, 96));
        const float sweep = std::fmod(std::max(0.0f, state.anim_time_sec) * 0.55f, 1.0f);
        const int32_t glint_w = std::max(40, card.w / 3);
        const int32_t glint_x = card.x + 1 + static_cast<int32_t>(std::lround(static_cast<float>(card.w - 2 - glint_w) * sweep));
        r.fill_rect(glint_x, card.y + 1, glint_w, 2, with_alpha(kGold, 210));

        const auto& bar = veil.accent_bar;
        r.fill_rect(bar.x, bar.y, bar.w, bar.h, team);
        r.fill_rect(bar.right(), bar.y, 5, bar.h, with_alpha(team, 44));
        r.fill_rect(bar.right() + 5, bar.y, 8, bar.h, with_alpha(team, 18));

        const FontSize title_font = card.w >= 460 ? FontSize::Px20 : FontSize::Px18;
        draw_label(r, veil.eyebrow_box, "LOADING PLAY OF THE GAME...", title_font, kGold, true);
        const std::string hero = state.player_name.empty() ? "Match Highlight" : state.player_name;
        const ColorRGBA hero_tint{
            static_cast<uint8_t>((static_cast<int32_t>(kTextPrimary.r) * 2 + static_cast<int32_t>(team.r)) / 3),
            static_cast<uint8_t>((static_cast<int32_t>(kTextPrimary.g) * 2 + static_cast<int32_t>(team.g)) / 3),
            static_cast<uint8_t>((static_cast<int32_t>(kTextPrimary.b) * 2 + static_cast<int32_t>(team.b)) / 3),
            255u
        };
        draw_label(r, veil.name_box, hero, FontSize::Px18, hero_tint, true);
        if (!state.summary_line.empty()) {
            draw_label(r, veil.summary_box, state.summary_line, FontSize::Px12, kTextSecondary, true);
        }

        const float load_pct_f = std::clamp(state.load_progress, 0.0f, 1.0f);
        const int32_t load_pct = static_cast<int32_t>(std::lround(load_pct_f * 100.0f));
        const std::string status = "Seeking highlight... " + std::to_string(load_pct) + "%";
        draw_label(r, veil.status_box, status, FontSize::Px12, with_alpha(kGold, 224), true);

        const auto& track = veil.progress_track;
        r.fill_rect(track.x, track.y, track.w, track.h, kTrackWell);
        r.draw_rect(track.x, track.y, track.w, track.h, with_alpha(kGlassRim, 84));
        const int32_t fill_max = std::max(0, track.w - 2);
        const int32_t filled = static_cast<int32_t>(std::lround(static_cast<float>(fill_max) * load_pct_f));
        if (filled > 0) {
            r.fill_rect(track.x + 1, track.y + 1, filled, std::max(1, track.h - 2), kGold);
            r.fill_rect(track.x + 1, track.y + 1, filled, std::min(2, std::max(1, track.h - 2)), {255, 240, 185, 220});
        } else if (fill_max > 24) {
            // Subtle traveling shimmer on frame 0 before the first seek slice reports progress.
            const int32_t pulse_w = std::max(24, fill_max / 5);
            const int32_t pulse_x = track.x + 1 + static_cast<int32_t>(std::lround(static_cast<float>(fill_max - pulse_w) * sweep));
            r.fill_rect(pulse_x, track.y + 1, pulse_w, std::max(1, track.h - 2), with_alpha(kGold, 160));
        }

        draw_skip(r, veil.skip_btn, state);
        return;
    }

    const auto& card = layout.banner;
    if (card.w <= 0 || card.h <= 0) return;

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

    draw_label(r, layout.eyebrow_box, "PLAY OF THE GAME", FontSize::Px12, kGold, true);
    const std::string banner_text = !state.banner_summary.empty()
        ? state.banner_summary
        : (!state.player_name.empty() && !state.summary_line.empty()
            ? (state.player_name + ": " + state.summary_line)
            : (!state.summary_line.empty() ? state.summary_line : state.player_name));
    if (!banner_text.empty()) {
        draw_label(r, entering(layout.summary_box), banner_text, FontSize::Px12, kTextPrimary, true);
    }

    std::string left_label = "1x";
    ColorRGBA left_color = kTextSecondary;
    if (state.slow_motion) {
        if (state.playback_speed <= 0.60f) {
            left_label = "SLOW-MO 0.5x";
            left_color = kGold;
        } else if (state.playback_speed < 0.90f) {
            left_label = "SLOW-MO 0.75x";
            left_color = kTextPrimary;
        } else {
            left_label = "SLOW-MO";
        }
    } else if (state.fast_forward) {
        char speed_buf[24];
        const float shown_speed = state.playback_speed >= 1.5f ? state.playback_speed : 3.0f;
        std::snprintf(speed_buf, sizeof(speed_buf), ">> %.1fx", static_cast<double>(shown_speed));
        left_label = speed_buf;
        left_color = kGold;
    } else {
        const float shown_speed = state.playback_speed > 0.05f ? state.playback_speed : 1.0f;
        if (std::abs(shown_speed - 1.0f) < 0.05f) {
            left_label = "1x";
        } else {
            char speed_buf[24];
            std::snprintf(speed_buf, sizeof(speed_buf), "%.1fx", static_cast<double>(shown_speed));
            left_label = speed_buf;
        }
    }
    draw_label(r, entering(layout.name_box), left_label, FontSize::Px12, left_color, true);

    const auto& track = layout.progress_track;
    r.fill_rect(track.x, track.y, track.w, track.h, with_alpha(team, 58));
    const float progress = std::clamp(state.progress, 0.0f, 1.0f);
    const int32_t filled = static_cast<int32_t>(std::lround(static_cast<float>(track.w) * progress));
    if (filled > 0) r.fill_rect(track.x, track.y, filled, track.h, kGold);
    draw_skip(r, layout.skip_btn, state);
}

}  // namespace ants::app::ui_3d
