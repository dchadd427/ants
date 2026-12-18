// The dialog of a match's start on the match screen (hud.hpp): the original's "Get ready to play!" dialog (Ants.exe 0x1017127) and, for a match of a room with two or more people (network protocol 21),
// the COUNTDOWN CARD (countdown_card.hpp, docs/VIEW_AND_HUD.md "The countdown card") that takes its place while the host holds the first turn: the card, the keys and the clicks that it lets through
// (the chat's, Settings, Quit and Fullscreen), everything else stays out of the match.
#include "ants_app/hud.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/text_layout.hpp"
#include "ants_app/unit_pen.hpp"
#include "ants_net/latency.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace ants::app {

namespace {

using assets::ColorRGBA;

constexpr ColorRGBA kObsidianFill{11, 18, 27, 238};
constexpr ColorRGBA kObsidianDeep{7, 11, 18, 245};
constexpr ColorRGBA kObsidianHeader{16, 24, 36, 245};
constexpr ColorRGBA kGoldAccent{229, 185, 84, 255};
constexpr ColorRGBA kGoldBright{248, 214, 108, 255};
constexpr ColorRGBA kGoldGlint{255, 242, 188, 240};
constexpr ColorRGBA kTextPrimary{242, 246, 252, 255};
constexpr ColorRGBA kTextSecondary{182, 198, 216, 238};
constexpr ColorRGBA kTextMuted{136, 154, 176, 215};

ColorRGBA rgba_with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

void draw_corner_brackets_3d(IRenderer& renderer, const LayoutRect& r, int32_t arm) {
    if (r.w < arm * 2 + 4 || r.h < arm * 2 + 4) return;
    const ColorRGBA gold = rgba_with_alpha(kGoldAccent, 235);
    const ColorRGBA shadow{3, 6, 11, 195};
    // Top-left
    renderer.fill_rect(r.x - 1, r.y - 1, arm + 2, 3, shadow);
    renderer.fill_rect(r.x - 1, r.y - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.x + 1, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.y + 1, 1, 1, kGoldGlint);
    // Top-right
    renderer.fill_rect(r.right() - arm - 1, r.y - 1, arm + 2, 3, shadow);
    renderer.fill_rect(r.right() - 2, r.y - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.right() - arm, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 1, 1, kGoldGlint);
    // Bottom-left
    renderer.fill_rect(r.x - 1, r.bottom() - 2, arm + 2, 3, shadow);
    renderer.fill_rect(r.x - 1, r.bottom() - arm - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, 1, 1, kGoldGlint);
    // Bottom-right
    renderer.fill_rect(r.right() - arm - 1, r.bottom() - 2, arm + 2, 3, shadow);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.right() - arm, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - 2, 1, 1, kGoldGlint);
}

/// 100% original procedural tactical colony crest emblem (zero 1998 CHD sprites).
void draw_colony_crest_3d(IRenderer& renderer, const LayoutRect& box, uint8_t team,
                          const CustomTeamColors& custom) {
    const size_t t = static_cast<size_t>(team & 3u);
    const ColorRGBA accent = team_colors::accent(team, custom);
    const ColorRGBA core = team_colors::core(team, custom);
    const bool classic_black = (t == 3u && !custom[3].has_value());

    renderer.fill_rect(box.x, box.y, box.w, box.h, kObsidianDeep);
    renderer.draw_gradient_v(box.x + 1, box.y + 1, box.w - 2, box.h / 2, rgba_with_alpha(accent, 44), false);
    renderer.draw_rect(box.x, box.y, box.w, box.h, rgba_with_alpha(accent, 210));
    renderer.fill_rect(box.x + 1, box.y + 1, 3, box.h - 2, accent);
    renderer.fill_rect(box.x + 4, box.y + 1, box.w - 5, 1, ColorRGBA{255, 255, 255, 34});

    // Stylized geometric 3-segment ant emblem centered in the medallion
    const int32_t cx = box.x + 2 + (box.w - 2) / 2;
    const int32_t cy = box.y + box.h / 2;
    const ColorRGBA rim = classic_black ? ColorRGBA{214, 222, 236, 255} : accent;

    // Subtle dark drop halo
    renderer.fill_rect(cx - 5, cy - 11, 10, 24, ColorRGBA{3, 6, 10, 175});
    // Antennae
    renderer.fill_rect(cx - 5, cy - 13, 2, 3, rim);
    renderer.fill_rect(cx - 3, cy - 11, 2, 2, rim);
    renderer.fill_rect(cx + 3, cy - 13, 2, 3, rim);
    renderer.fill_rect(cx + 1, cy - 11, 2, 2, rim);
    // Head
    renderer.fill_rect(cx - 4, cy - 9, 8, 6, rim);
    renderer.fill_rect(cx - 3, cy - 8, 6, 4, core);
    renderer.fill_rect(cx - 2, cy - 8, 2, 1, ColorRGBA{255, 255, 255, 165});
    // Thorax + legs
    renderer.fill_rect(cx - 8, cy - 3, 16, 2, rim);
    renderer.fill_rect(cx - 9, cy + 1, 18, 2, rim);
    renderer.fill_rect(cx - 3, cy - 3, 6, 6, rim);
    renderer.fill_rect(cx - 2, cy - 2, 4, 4, core);
    // Gaster (abdomen)
    renderer.fill_rect(cx - 5, cy + 3, 10, 8, rim);
    renderer.fill_rect(cx - 4, cy + 4, 8, 6, core);
    renderer.fill_rect(cx - 3, cy + 11, 6, 2, rim);
    renderer.fill_rect(cx - 2, cy + 5, 3, 1, ColorRGBA{255, 255, 255, 130});
}

void draw_team_pill_3d(IRenderer& renderer, const LayoutRect& r, uint8_t team,
                       const CustomTeamColors& custom) {
    const size_t t = static_cast<size_t>(team & 3u);
    const bool classic_black = (t == 3u && !custom[3].has_value());
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, ColorRGBA{3, 6, 10, 220});
    renderer.fill_rect(r.x, r.y, r.w, r.h, team_colors::accent(team, custom));
    if (r.w > 4 && r.h > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, team_colors::core(team, custom));
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1,
                           ColorRGBA{255, 255, 255, classic_black ? uint8_t{110} : uint8_t{165}});
    }
}

void render_match_start_modal_3d(IRenderer& renderer,
                                 const LayoutRect& view,
                                 uint8_t local_team,
                                 uint32_t modal_ticks,
                                 bool until_dismissed,
                                 const CustomTeamColors& custom) {
    const int32_t card_w = std::min<int32_t>(376, std::max<int32_t>(280, view.w - 24));
    const int32_t card_h = std::min<int32_t>(224, std::max<int32_t>(188, view.h - 24));
    const LayoutRect card{
        view.x + (view.w - card_w) / 2,
        view.y + (view.h - card_h) / 2,
        card_w,
        card_h
    };

    const size_t team = static_cast<size_t>(local_team & 3u);
    const ColorRGBA accent = team_colors::accent(local_team, custom);

    // Obsidian glass card + drop shadow + gold accent header bar
    renderer.fill_rect(card.x - 4, card.y - 2, card.w + 8, card.h + 8, ColorRGBA{2, 5, 10, 175});
    renderer.fill_rect(card.x, card.y, card.w, card.h, kObsidianFill);
    renderer.fill_rect(card.x + 1, card.y + 1, card.w - 2, 48, kObsidianHeader);
    renderer.draw_gradient_v(card.x + 1, card.y + 3, card.w - 2, 44, rgba_with_alpha(kGoldAccent, 26), false);
    renderer.fill_rect(card.x + 1, card.y + 1, card.w - 2, 2, kGoldAccent);
    renderer.draw_rect(card.x, card.y, card.w, card.h, rgba_with_alpha(kGoldAccent, 224));
    draw_corner_brackets_3d(renderer, card, 11);

    // Header title
    const std::string title = "Get ready to play!";
    const int32_t title_w = std::min(card.w - 28, renderer.get_text_width(title, FontSize::Px24));
    renderer.draw_text_squeezed(title, card.x + (card.w - title_w) / 2, card.y + 14,
                                kGoldBright, FontSize::Px24, card.w - 28);
    renderer.fill_rect(card.x + 18, card.y + 50, card.w - 36, 1, rgba_with_alpha(kGoldAccent, 72));

    // Centered Team Color Emblem Badge
    const int32_t badge_w = std::min<int32_t>(264, card.w - 36);
    const int32_t badge_h = 62;
    const LayoutRect badge{card.x + (card.w - badge_w) / 2, card.y + 68, badge_w, badge_h};
    renderer.fill_rect(badge.x - 1, badge.y - 1, badge.w + 2, badge.h + 2, ColorRGBA{3, 6, 10, 210});
    renderer.fill_rect(badge.x, badge.y, badge.w, badge.h, ColorRGBA{15, 22, 33, 240});
    renderer.draw_gradient_h(badge.x + 1, badge.y + 1, 96, badge.h - 2, rgba_with_alpha(accent, 34), false);
    renderer.draw_rect(badge.x, badge.y, badge.w, badge.h, rgba_with_alpha(accent, 175));
    renderer.fill_rect(badge.x + 1, badge.y + 1, badge.w - 2, 1, ColorRGBA{255, 255, 255, 28});

    const LayoutRect crest{badge.x + 10, badge.y + 9, 44, 44};
    draw_colony_crest_3d(renderer, crest, local_team, custom);

    const int32_t info_x = crest.right() + 14;
    const int32_t info_w = std::max(40, badge.right() - 12 - info_x);
    renderer.draw_text_squeezed("YOU ARE PLAYING AS", info_x, badge.y + 12, kTextMuted, FontSize::Px10, info_w);
    const std::string team_label = std::string(team_colors::color_name(local_team, custom)) + " Ants";
    renderer.draw_text_squeezed(team_label, info_x, badge.y + 28,
                                (team == 3u && !custom[3].has_value()) ? kTextPrimary : accent, FontSize::Px20, info_w);

    // Pulsing Ready Bar
    const int32_t bar_w = card.w - 64;
    const LayoutRect bar{card.x + (card.w - bar_w) / 2, badge.bottom() + 24, bar_w, 7};
    renderer.fill_rect(bar.x - 1, bar.y - 1, bar.w + 2, bar.h + 2, ColorRGBA{3, 6, 10, 220});
    renderer.fill_rect(bar.x, bar.y, bar.w, bar.h, kObsidianDeep);
    renderer.draw_rect(bar.x, bar.y, bar.w, bar.h, ColorRGBA{148, 168, 192, 74});

    const float t_sec = static_cast<float>(modal_ticks) * 0.05f;
    const float pulse = 0.5f + 0.5f * std::sin(t_sec * 4.4f);
    const int32_t inner_w = std::max(1, bar.w - 2);
    if (!until_dismissed) {
        const float frac = std::clamp(
            static_cast<float>(modal_ticks) / static_cast<float>(std::max<uint32_t>(1u, HUD::kMatchStartModalSteps)),
            0.0f, 1.0f);
        const int32_t fill_w = std::max<int32_t>(2, static_cast<int32_t>(std::lround(static_cast<float>(inner_w) * frac)));
        renderer.fill_rect(bar.x + 1, bar.y + 1, fill_w, bar.h - 2, kGoldAccent);
        const int32_t tip_w = std::min<int32_t>(fill_w, 22);
        const uint8_t glow_a = static_cast<uint8_t>(std::lround(110.0f + 125.0f * pulse));
        renderer.draw_gradient_h(bar.x + 1 + fill_w - tip_w, bar.y + 1, tip_w, bar.h - 2,
                                 rgba_with_alpha(kGoldGlint, glow_a), true);
    } else {
        const float sweep = 0.5f - 0.5f * std::cos(t_sec * 2.6f);
        const int32_t seg_w = std::max<int32_t>(28, inner_w / 3);
        const int32_t seg_x = bar.x + 1 + static_cast<int32_t>(std::lround(static_cast<float>(inner_w - seg_w) * sweep));
        const uint8_t seg_a = static_cast<uint8_t>(std::lround(175.0f + 75.0f * pulse));
        renderer.fill_rect(seg_x, bar.y + 1, seg_w, bar.h - 2, rgba_with_alpha(kGoldAccent, seg_a));
        renderer.fill_rect(seg_x + seg_w / 4, bar.y + 1, std::max(4, seg_w / 2), 2, rgba_with_alpha(kGoldGlint, 220));
    }

    // Footer status
    const std::string footer = "Waiting for others...";
    const int32_t foot_w = std::min(card.w - 32, renderer.get_text_width(footer, FontSize::Px14));
    renderer.draw_text_squeezed(footer, card.x + (card.w - foot_w) / 2, bar.bottom() + 14,
                                kTextSecondary, FontSize::Px14, card.w - 32);
}

void render_match_countdown_3d(IRenderer& renderer,
                               const CountdownCard& card,
                               uint8_t local_team,
                               int64_t ms_left,
                               uint32_t modal_ticks,
                               const std::array<CountdownSeat, 4>& seats,
                               bool chat_enabled,
                               int32_t card_look,
                               int32_t front_opacity,
                               int32_t mouse_x,
                               int32_t mouse_y,
                               bool button_pressed,
                               const CustomTeamColors& custom) {
    const LayoutRect& c = card.card;
    const UnitPen pen(renderer, card.scale.f);
    const size_t my_team = static_cast<size_t>(local_team & 3u);

    // 1. Obsidian Glass Card Shell (fades cleanly while the player pans/looks around the 3D map)
    const int32_t back_alpha = 255 - card_look * (255 - kCardBackSeeThrough) / 255;
    renderer.set_alpha_scale(back_alpha);

    renderer.fill_rect(c.x - 4, c.y - 2, c.w + 8, c.h + 8, ColorRGBA{2, 5, 10, 175});
    renderer.fill_rect(c.x, c.y, c.w, c.h, kObsidianFill);

    // Header band & top warm-gold sheen
    const LayoutRect header = card.rect(1, 1, kCardW - 2, 60);
    renderer.fill_rect(header.x, header.y, header.w, header.h, kObsidianHeader);
    renderer.draw_gradient_v(header.x, header.y + 2, header.w, std::max(8, header.h - 4),
                             rgba_with_alpha(kGoldAccent, 24), false);
    renderer.fill_rect(c.x + 1, c.y + 1, c.w - 2, std::max(2, static_cast<int32_t>(std::lround(2.0 * card.scale.f))),
                       kGoldAccent);

    // Crisp gold outer frame & chamfered corner brackets
    renderer.draw_rect(c.x, c.y, c.w, c.h, rgba_with_alpha(kGoldAccent, 224));
    const int32_t arm = std::max<int32_t>(8, static_cast<int32_t>(std::lround(11.0 * card.scale.f)));
    draw_corner_brackets_3d(renderer, c, arm);

    // Subtle hairline dividers separating header and footer
    const LayoutRect div_top = card.rect(18, 61, kCardW - 36, 1);
    const LayoutRect div_bot = card.rect(18, 188, kCardW - 36, 1);
    renderer.fill_rect(div_top.x, div_top.y, div_top.w, std::max(1, div_top.h), rgba_with_alpha(kGoldAccent, 76));
    renderer.fill_rect(div_bot.x, div_bot.y, div_bot.w, std::max(1, div_bot.h), ColorRGBA{148, 168, 192, 58});

    // 2. Foreground Content (stays sharp & high-contrast even when looking around)
    renderer.set_alpha_scale(front_opacity);

    // Header title + local team subtitle with color pip
    pen.draw("Get ready to play!", c.x + c.w / 2, card.y(29.5), kGoldBright, 19.5, 1);

    const std::string sub = std::string("You are the ") + team_colors::color_name(local_team, custom) + " Ants.";
    const int32_t sub_w = pen.width(sub, 12.0);
    const int32_t pip_sz = std::max<int32_t>(7, static_cast<int32_t>(std::lround(8.0 * card.scale.f)));
    const int32_t pip_gap = std::max<int32_t>(5, static_cast<int32_t>(std::lround(6.0 * card.scale.f)));
    const int32_t sub_left = c.x + (c.w - (pip_sz + pip_gap + sub_w)) / 2;
    const LayoutRect sub_pip{sub_left, card.y(49.5) - pip_sz + 1, pip_sz, pip_sz};
    draw_team_pill_3d(renderer, sub_pip, local_team, custom);
    pen.draw(sub, sub_pip.right() + pip_gap, card.y(49.5), kTextPrimary, 12.0, 0);

    // Left column: Glowing Gold Countdown Numeral Box (`card.well`) with subtle progress fill bar
    const LayoutRect& w = card.well;
    renderer.fill_rect(w.x - 1, w.y - 1, w.w + 2, w.h + 2, ColorRGBA{3, 6, 10, 225});
    renderer.fill_rect(w.x, w.y, w.w, w.h, kObsidianDeep);
    renderer.draw_gradient_v(w.x + 1, w.y + 1, w.w - 2, std::max(8, w.h / 2),
                             rgba_with_alpha(kGoldAccent, 30), false);
    renderer.draw_gradient_v(w.x + 1, w.y + w.h / 2, w.w - 2, std::max(8, w.h - w.h / 2 - 1),
                             rgba_with_alpha(kGoldAccent, 18), true);
    renderer.draw_rect(w.x, w.y, w.w, w.h, rgba_with_alpha(kGoldAccent, 190));
    renderer.fill_rect(w.x + 1, w.y + 1, w.w - 2, 1, ColorRGBA{255, 240, 190, 56});

    const int32_t shown = countdown_seconds_shown(ms_left);
    const std::string count_str = std::to_string(shown);
    const int32_t well_mid = card.x(kCardWell.x + kCardWell.w / 2.0);
    pen.draw(count_str, well_mid + 1, card.y(kCardWell.y + 70.0) + 1, ColorRGBA{4, 7, 12, 220}, 74.0, 1);
    pen.draw(count_str, well_mid, card.y(kCardWell.y + 69.0), kGoldBright, 74.0, 1);
    pen.draw(countdown_caption(shown == 0), well_mid, card.y(kCardWell.y + kCardWell.h - 15.0), kTextSecondary, 9.8, 1);

    // Subtle countdown progress bar inside bottom of numeral box
    const LayoutRect pbar = card.rect(kCardWell.x + 8, kCardWell.y + kCardWell.h - 8, kCardWell.w - 16, 4);
    const int32_t pbar_h = std::max<int32_t>(3, pbar.h);
    renderer.fill_rect(pbar.x, pbar.y, pbar.w, pbar_h, ColorRGBA{16, 24, 34, 230});
    renderer.draw_rect(pbar.x, pbar.y, pbar.w, pbar_h, ColorRGBA{140, 160, 185, 64});
    const double elapsed_ms = static_cast<double>(modal_ticks) * 50.0;
    const double rem_ms = static_cast<double>(std::max<int64_t>(0, ms_left));
    const double total_ms = std::max(1000.0, elapsed_ms + rem_ms);
    const double frac = std::clamp(rem_ms / total_ms, 0.0, 1.0);
    const int32_t fill_w = static_cast<int32_t>(std::lround(static_cast<double>(std::max(0, pbar.w - 2)) * frac));
    if (fill_w > 0) {
        renderer.fill_rect(pbar.x + 1, pbar.y + 1, fill_w, std::max(1, pbar_h - 2), kGoldAccent);
        const int32_t glint_w = std::min<int32_t>(fill_w, std::max<int32_t>(6, pbar.w / 6));
        renderer.draw_gradient_h(pbar.x + 1 + fill_w - glint_w, pbar.y + 1, glint_w, std::max(1, pbar_h - 2),
                                 rgba_with_alpha(kGoldGlint, 185), true);
    }

    // Right column: Modern Dark Seat Rows with team pills, "(you)" tag, bot/in badges, color-coded ping
    size_t line = 0;
    for (size_t seat = 0; seat < 4 && line < card.rows; ++seat) {
        const CountdownSeat& who = seats[seat];
        if (!who.plays) continue;
        const int32_t ry = card.row_y[line];
        const LayoutRect& r = card.row[line];
        const bool mine = (seat == my_team && !who.computer);
        const ColorRGBA seat_accent = team_colors::accent(static_cast<uint8_t>(seat), custom);

        renderer.fill_rect(r.x, r.y, r.w, r.h,
                           mine ? ColorRGBA{19, 29, 43, 240} : ColorRGBA{14, 21, 31, 228});
        renderer.draw_gradient_h(r.x + 1, r.y + 1, std::min(r.w - 2, std::max(18, r.w / 5)), r.h - 2,
                                 rgba_with_alpha(seat_accent, mine ? uint8_t{36} : uint8_t{20}), false);
        renderer.draw_rect(r.x, r.y, r.w, r.h,
                           mine ? rgba_with_alpha(kGoldAccent, 175) : ColorRGBA{138, 160, 186, 62});

        // Left vertical team accent bar + team color pill
        const int32_t stripe_w = std::max<int32_t>(2, static_cast<int32_t>(std::lround(3.0 * card.scale.f)));
        renderer.fill_rect(r.x + 1, r.y + 1, stripe_w, std::max(1, r.h - 2), seat_accent);
        const LayoutRect pill = card.rect(kCardRowX + 8, ry + 5, 11, 11);
        draw_team_pill_3d(renderer, pill, static_cast<uint8_t>(seat), custom);

        const CountdownRowWords words = countdown_row_words(who, mine, team_colors::color_name(static_cast<uint8_t>(seat), custom));
        const int32_t pad_r = std::max<int32_t>(5, static_cast<int32_t>(std::lround(6.0 * card.scale.f)));
        int32_t cursor_right = r.right() - pad_r;

        // Color-coded ping ms readout (network games)
        if (!words.ping.empty()) {
            const int32_t ping_w = pen.width(words.ping, 11.2);
            pen.draw(words.ping, cursor_right, card.y(ry + 14.8),
                     ping_color(who.ping_ms >= 0 ? who.ping_ms : -1), 11.2, 2);
            cursor_right -= ping_w + std::max<int32_t>(6, static_cast<int32_t>(std::lround(7.0 * card.scale.f)));
        }

        // Compact status badge pill ("in", "server", "bot", "bot, Hard")
        if (!words.tag.empty()) {
            const int32_t tag_tw = pen.width(words.tag, 9.6);
            const int32_t pad_x = std::max<int32_t>(4, static_cast<int32_t>(std::lround(5.0 * card.scale.f)));
            const int32_t badge_w = tag_tw + pad_x * 2;
            const int32_t badge_h = std::max<int32_t>(11, r.h - std::max<int32_t>(4, static_cast<int32_t>(std::lround(6.0 * card.scale.f))));
            const LayoutRect tag_box{cursor_right - badge_w, r.y + (r.h - badge_h) / 2, badge_w, badge_h};

            ColorRGBA bg{18, 36, 50, 232};
            ColorRGBA border{96, 164, 216, 140};
            ColorRGBA fg{170, 214, 244, 245};
            if (who.computer) {
                bg = ColorRGBA{34, 30, 20, 228};
                border = rgba_with_alpha(kGoldAccent, 138);
                fg = ColorRGBA{242, 210, 128, 255};
            } else if (!who.shows_ping) {
                bg = ColorRGBA{16, 48, 36, 236};
                border = ColorRGBA{66, 204, 132, 175};
                fg = ColorRGBA{140, 244, 186, 255};
            }
            renderer.fill_rect(tag_box.x, tag_box.y, tag_box.w, tag_box.h, bg);
            renderer.draw_rect(tag_box.x, tag_box.y, tag_box.w, tag_box.h, border);
            pen.draw(words.tag, tag_box.x + tag_box.w / 2, card.y(ry + 14.2), fg, 9.6, 1);
            cursor_right = tag_box.x - std::max<int32_t>(6, static_cast<int32_t>(std::lround(7.0 * card.scale.f)));
        }

        // Player name (includes "(you)" for local human player)
        const int32_t name_left = pill.right() + std::max<int32_t>(6, static_cast<int32_t>(std::lround(7.0 * card.scale.f)));
        const int32_t name_room = std::max<int32_t>(24, cursor_right - name_left);
        const ColorRGBA name_col = mine ? ColorRGBA{255, 255, 255, 255} : kTextPrimary;
        pen.draw(pen.fit(words.name, name_room, 12.6), name_left, card.y(ry + 15.2), name_col, 12.6, 0);
        ++line;
    }

    // Bottom footer hint (never collides with Fullscreen button)
    size_t people_in = 0;
    for (const CountdownSeat& who : seats) people_in += (who.plays && !who.computer) ? 1u : 0u;
    const std::string hint = people_in <= 1
        ? "Get ready. Fullscreen is one press away."
        : (chat_enabled ? "Everybody is in. Say hello in the chat." : "Everybody is in. The match starts soon.");
    const int32_t hint_x = card.x(24);
    const int32_t hint_room = std::max<int32_t>(80, card.button.x - hint_x - 10);
    pen.draw(pen.fit(hint, hint_room, 11.2), hint_x, card.y(210.5), kTextSecondary, 11.2, 0);

#if !defined(__EMSCRIPTEN__)
    // Sleek emerald/slate Fullscreen button positioned strictly at card.button (== countdown_button_rect())
    const LayoutRect& f = card.button;
    const bool hovered = f.contains(mouse_x, mouse_y);
    ColorRGBA btn_bg{20, 68, 54, 242};
    ColorRGBA btn_border{74, 206, 146, 200};
    ColorRGBA btn_text{240, 248, 244, 255};
    if (button_pressed) {
        btn_bg = ColorRGBA{14, 46, 36, 248};
        btn_border = kGoldAccent;
        btn_text = kGoldBright;
    } else if (hovered) {
        btn_bg = ColorRGBA{28, 96, 74, 248};
        btn_border = kGoldAccent;
        btn_text = ColorRGBA{255, 255, 255, 255};
    }
    renderer.fill_rect(f.x - 1, f.y - 1, f.w + 2, f.h + 2, ColorRGBA{3, 6, 10, 210});
    renderer.fill_rect(f.x, f.y, f.w, f.h, btn_bg);
    if (!button_pressed && f.w > 4) {
        renderer.draw_gradient_v(f.x + 1, f.y + 1, f.w - 2, std::max(3, f.h / 2),
                                 ColorRGBA{255, 255, 255, hovered ? uint8_t{36} : uint8_t{22}}, false);
        renderer.fill_rect(f.x + 1, f.y + 1, f.w - 2, 1,
                           ColorRGBA{255, 255, 255, hovered ? uint8_t{64} : uint8_t{38}});
    }
    renderer.draw_rect(f.x, f.y, f.w, f.h, btn_border);
    pen.draw("Fullscreen", f.x + f.w / 2, card.y(kCardButton.y + 15.0) + (button_pressed ? 1 : 0),
             btn_text, 11.4, 1);
#else
    (void)mouse_x;
    (void)mouse_y;
    (void)button_pressed;
#endif
}

}  // namespace

void HUD::render_match_start_modal(IRenderer& renderer, const assets::AssetArchive& assets) {
    if (match_countdown_) {                       // protocol 21: the card, in the picture's own pixels in the middle of the map view (the caller's offset is the original dialog's)
        renderer.set_origin(0, 0);
        render_match_countdown(renderer, assets);                                 // (it lays the see-through of a card that the player looks round over what it draws)
        renderer.set_alpha_scale(255);
        return;
    }
    if (modern_3d_hud_) {
        renderer.set_origin(0, 0);
        render_match_start_modal_3d(renderer, layout_.view(), local_player_id_,
                                    match_start_modal_ticks_, match_start_modal_until_dismissed_,
                                    custom_team_colors_);
        return;
    }
    // Start modal (Ants.exe 0x1017127): std_dialg at origin (100,100), one wrapped centred label (string 105) in the
    // rect (130,110) 240x160, footer (string 104) in (130,290) 240x20, animated worker portrait at (245,250).
    const int32_t mx = 100;
    const int32_t my = 100;

    // (the sentences are the dialogs' own ink, #1F1733: COLORREF 0x33171F)
    draw_dialog_frame(renderer, assets);

    // Label: "Get ready to play!  You are the <Color> Ants." (string 105): the original's wrapped, centered label of 35 px letters in the box
    // (30, 10) 240 x 160 of the dialog (FUN_01017127: FUN_0102b0b5 wraps it, DrawTextA centers every line, the lines are one cell height apart)
    static const char* TEAM_NAMES[4] = {"Green", "Red", "Blue", "Black"};
    const std::string label = std::string("Get ready to play!  You are the ") + TEAM_NAMES[local_player_id_ % 4] + " Ants.";
    draw_label(renderer, label, mx + 30, my + 10, 240, ColorRGBA{31, 23, 51, 255}, FontSize::Px35, true);

    // Animated portrait of the local color's worker ant (agst301: 12 frames, 1650 ms loop), anchor (245,250)
    renderer.set_hud_team(local_player_id_);
    if (const auto* ant = assets.find_animation("agst301")) {
        if (!ant->subitems.empty()) {
            const uint32_t ms = match_start_modal_ticks_ * 50u;
            const size_t frame = Renderer::get_anim_subitem_by_time(*ant, ms);
            const auto& parts = ant->subitems[frame].frames;
            for (size_t k = parts.size(); k-- > 0; ) {
                renderer.draw_sprite(parts[k].sprite_index, 245 + parts[k].dx, 250 + parts[k].dy);
            }
        }
    }
    renderer.set_hud_team(local_player_id_);

    // Footer: "Waiting for others..." (string 104): a centered label of 24 px letters in the box (30, 190) 240 x 20
    draw_label(renderer, "Waiting for others...", mx + 30, my + 190, 240, ColorRGBA{31, 23, 51, 255}, FontSize::Px24, true);
}

// The keys of the chat while the countdown card is up (protocol 21): the chat's own keys, Settings (Esc when chat input is not open, Ctrl+O), and Ctrl+Q to quit; nothing of the match. Backspace edits
// the line, Enter sends it (to the team when the player has an ally, as in the match), F9 - F12 send the quick chat texts; every other key is swallowed, as the dialog of every match swallows them. The
// printable keys are swallowed too: the characters of a line come as text input (handle_text_input: SDL_EVENT_TEXT_INPUT, which the application hands over whatever dialog is up, and a phone's keyboard through
// the page), and a key event beside it would type every letter twice (the application does not hand a printable key to the HUD when no dialog is up; with the card up it does).
bool HUD::handle_countdown_key(int32_t key, uint16_t mod, bool repeat) {
    const bool ctrl = (mod & SDL_KMOD_CTRL) != 0 || (mod & SDL_KMOD_GUI) != 0;
    const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
    const bool alt = (mod & SDL_KMOD_ALT) != 0;
    const bool can_edit = options_.chat && (!modern_3d_hud_ || hud_3d_.chat_input_open());
    if (can_edit && !ctrl && !alt && key == SDLK_BACKSPACE) {
        if (!chat_input_.empty()) chat_input_.pop_back();
        return true;
    }
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        if (!repeat || !modern_3d_hud_) send_chat_message(shift);
        return true;
    }
    if (key == SDLK_ESCAPE) {
        if (modern_3d_hud_ && hud_3d_.chat_input_open()) {
            chat_input_.clear();
            hud_3d_.close_chat_input(clock_ms());
            sync_hud_3d_layout();
            return true;
        }
        if (!repeat && on_menu_request_) on_menu_request_();
        return true;
    }
    const bool typing_printable = can_edit && !ctrl && !alt && key >= 32 && key <= 126;
    if (!typing_printable) {
        const HotkeyMap& hk = active_hotkeys();
        if (hk.matches(HotkeyAction::OpenSettings, key, mod)) {
            if (!repeat && on_menu_request_) on_menu_request_();
            return true;
        }
        if (hk.matches(HotkeyAction::QuitDialog, key, mod)) {
            open_quit_dialog();
            return true;
        }
    }
    const SDL_Keycode ukey = static_cast<SDL_Keycode>(key);
    if (!modern_3d_hud_ && ukey >= SDLK_F9 && ukey <= SDLK_F12) {
        if (!repeat && options_.chat) trigger_quick_chat(static_cast<size_t>(ukey - SDLK_F9));
        return true;
    }
    return true;
}

// The countdown card (protocol 21, countdown_card.hpp): the "Get ready to play!" dialog of every match, bigger while the host holds the first turn for 30 s. The colors are the original's: the clay
// orange of the dialog, the thin green frame, the dark violet letters (#1F1733), and the black boxes of the setup screens for the count and the colors.
void HUD::render_match_countdown(IRenderer& renderer, const assets::AssetArchive& assets) {
    card_output_scale_ = renderer.output_scale();
    if (modern_3d_hud_) {
        card_new_look_ = true;
        const CountdownCard card = countdown_card_now();
        render_match_countdown_3d(renderer, card, local_player_id_, match_countdown_left_ms_,
                                  match_start_modal_ticks_, countdown_seats_, options_.chat,
                                  card_look_, countdown_card_opacity(), mouse_x_, mouse_y_,
                                  countdown_button_pressed_, custom_team_colors_);
        return;
    }
    card_new_look_ = false;
    (void)assets;
    using assets::ColorRGBA;
    renderer.set_alpha_scale(255 - card_look_ * (255 - kClassicCardSeeThrough) / 255);          // (see-through while the player moves the view: the whole card, one level)
    const ClassicCountdownLayout l = classic_countdown_layout(layout_.view());
    const LayoutRect& c = l.card;
    const ColorRGBA clay{219, 75, 19, 255};
    const ColorRGBA ink{31, 23, 51, 255};                // dark slate (COLORREF 0x33171F), the dialog's own letters
    const ColorRGBA cream{244, 236, 226, 255};
    const ColorRGBA gold{246, 208, 88, 255};
    const ColorRGBA black{5, 10, 8, 255};
    const ColorRGBA frame{43, 95, 67, 255};
    const ColorRGBA inset{7, 11, 15, 255};
    const auto centred = [&](const std::string& text, const LayoutRect& box, int32_t y, FontSize size, ColorRGBA color) {
        const int32_t w = renderer.get_text_width(text, size);
        renderer.draw_text(text, box.x + (w < box.w ? (box.w - w) / 2 : 0), y, color, size);
    };

    renderer.fill_rect(c.x + 4, c.y + 6, c.w, c.h, ColorRGBA{157, 13, 23, 230});          // the red shadow under every picture of the front page
    renderer.fill_rect(c.x - 1, c.y - 1, c.w + 2, c.h + 2, black);
    renderer.fill_rect(c.x, c.y, c.w, c.h, frame);
    renderer.fill_rect(c.x + 4, c.y + 4, c.w - 8, c.h - 8, clay);

    static const char* const kTeamNames[4] = {"Green", "Red", "Blue", "Black"};
    centred("Get ready to play!", c, l.title_y, FontSize::Px35, ink);
    centred(std::string("You are the ") + kTeamNames[local_player_id_ % 4] + " Ants.", c, l.subtitle_y, FontSize::Px20, ink);

    // the count: whole seconds rounded up, in a black box with a green frame (the setup screens' boxes)
    const int32_t shown = countdown_seconds_shown(match_countdown_left_ms_);
    const LayoutRect& b = l.count_box;
    renderer.fill_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, black);
    renderer.fill_rect(b.x, b.y, b.w, b.h, ColorRGBA{59, 151, 111, 255});
    renderer.fill_rect(b.x + 3, b.y + 3, b.w - 6, b.h - 6, inset);
    centred(std::to_string(shown), b, l.digits_y, FontSize::Px96, gold);
    centred(countdown_caption(shown == 0), b, l.caption_y, FontSize::Px18, cream);

    // who plays which color: the people are "in" (everybody has loaded), a computer player says so, and in a game over the network the connection's number stands above that word, in its color of quality
    static const ColorRGBA kDots[4] = {{63, 174, 106, 255}, {209, 75, 85, 255}, {92, 111, 224, 255}, {110, 110, 118, 255}};
    for (size_t seat = 0; seat < 4; ++seat) {
        const CountdownSeat& who = countdown_seats_[seat];
        if (!who.plays) continue;
        const LayoutRect& r = l.seat[seat];
        renderer.fill_rect(r.x, r.y, r.w, r.h, ColorRGBA{5, 10, 8, 235});
        renderer.fill_rect(r.x + 7, r.y + (r.h - 12) / 2, 12, 12, black);
        renderer.fill_rect(r.x + 8, r.y + (r.h - 12) / 2 + 1, 10, 10, kDots[seat]);
        std::string name = who.name.empty() ? std::string(kTeamNames[seat]) : without_clan_tag(who.name);
        if (seat == local_player_id_ && !who.computer) name += " (you)";
        const bool mine = seat == local_player_id_ && !who.computer;
        const CountdownRowWords words = countdown_row_words(who, mine, kTeamNames[seat]);
        const std::string tag = who.computer ? std::string("bot") : words.tag;           // (the classic row has no room for a computer player's level: its name carries it)
        const int32_t tag_w = renderer.get_text_width(tag, FontSize::Px12);
        const int32_t ping_w = renderer.get_text_width(words.ping, FontSize::Px12);
        const int32_t right_w = std::max(tag_w, ping_w);
        renderer.draw_text_squeezed(name, r.x + 26, r.y + (r.h - 18) / 2, cream, FontSize::Px18, r.w - 26 - right_w - 14);
        const ColorRGBA dim = who.computer ? ColorRGBA{168, 194, 184, 255} : ColorRGBA{143, 224, 178, 255};
        if (!words.ping.empty()) {
            renderer.draw_text(words.ping, r.right() - ping_w - 8, r.y + 2, ping_color(who.ping_ms), FontSize::Px12);
            renderer.draw_text(tag, r.right() - tag_w - 8, r.y + 14, dim, FontSize::Px12);
        } else {
            renderer.draw_text(tag, r.right() - tag_w - 8, r.y + (r.h - 14) / 2, dim, FontSize::Px14);
        }
    }

    // one person alone (with or without computer players) has nobody to say hello to: the card says what is at hand instead
    size_t people_in = 0;
    for (const CountdownSeat& who : countdown_seats_) people_in += who.plays && !who.computer ? 1u : 0u;
    centred(people_in <= 1 ? "Get ready. Fullscreen is one press away."
                           : (options_.chat ? "Everybody is in. Say hello in the chat." : "Everybody is in. The match starts soon."),
            c, l.hint_y, FontSize::Px18, ink);

#if !defined(__EMSCRIPTEN__)
    // the native game draws its own Fullscreen button (the browser's page lays a real one over this place: a request for fullscreen needs the click of a real button)
    const LayoutRect& f = l.button;
    renderer.fill_rect(f.x - 1, f.y - 1, f.w + 2, f.h + 2, black);
    renderer.fill_rect(f.x, f.y, f.w, f.h, countdown_button_pressed_ ? ColorRGBA{23, 56, 47, 255} : ColorRGBA{43, 99, 87, 255});
    centred("Fullscreen", f, f.y + (f.h - 18) / 2 + (countdown_button_pressed_ ? 1 : 0), FontSize::Px18, cream);
#endif
}

// The new card at this frame's scale, for the players that it lists (a row for each color that plays)
CountdownCard HUD::countdown_card_now() const noexcept {
    size_t rows = 0;
    for (const CountdownSeat& who : countdown_seats_) rows += who.plays ? 1u : 0u;
    return countdown_card(layout_.view(), countdown_card_scale(layout_.view(), layout_.height, card_output_scale_), rows);
}

// A press while the card is up (protocol 21): nothing of the match is in reach (a press on the map takes hold of the ground, on the minimap moves the view), the chat's buttons, Options / Settings,
// Quit and Fullscreen are. The press only captures the button; the release acts on it.
bool HUD::handle_countdown_mouse_down(int32_t x, int32_t y, uint8_t button, sim::SimulationEngine& sim, ViewportCamera& camera) {
    if (button != SDL_BUTTON_LEFT) return true;
    if (radar_map_w_ == 0 && radar_map_h_ == 0 && sim.grid().width() > 0 && sim.grid().height() > 0) {
        radar_map_w_ = sim.grid().width();
        radar_map_h_ = sim.grid().height();
    }
    if (modern_3d_hud_) {
        sync_hud_3d_world(world_of(sim));
    }
    if (quit_button_.contains(x, y)) {
        quit_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
    } else if (options_button_.contains(x, y)) {
        options_button_.is_pressed = true;
        if (modern_3d_hud_) {
            (void)hud_3d_.handle_mouse_down(x, y, button, chat_writable(), is_on_team_, 0u, clock_ms());
            hud_3d_pointer_captured_ = true;
        }
        play_sfx(sim::SoundID::ButtonClick);
    } else if (options_.chat && send_to_button_.contains(x, y)) {
        send_to_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
    } else if (options_.chat && is_on_team_ && team_button_.contains(x, y)) {
        team_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
    } else if (countdown_button_rect().contains(x, y)) {
        countdown_button_pressed_ = true;
        play_sfx(sim::SoundID::ButtonClick);
    } else if (over_minimap(x, y)) {                  // looking around (countdown_takes_camera): the view follows the pointer on the minimap while the button is held, as in the match
        if (countdown_takes_camera()) {
            is_radar_dragging_ = true;
            if (modern_3d_hud_) pan_camera_to_minimap(camera, sim.grid().width(), sim.grid().height(), x, y);
        }
    } else if (over_map(x, y)) {                      // a press on the map takes hold of the ground: nothing is picked, nothing is ordered
        if (countdown_takes_camera()) {
            look_dragging_ = true;
            look_x_ = x;
            look_y_ = y;
        }
    }
    return true;
}

// A release while the card is up: what a press captured acts at the release, on the button (`fire_*` are the release's own decisions, handle_mouse_up)
bool HUD::handle_countdown_mouse_up(int32_t x, int32_t y, bool left_release, bool fire_options, bool fire_quit, bool fire_all, bool fire_team) {
    const bool fire_fullscreen = left_release && countdown_button_pressed_ && countdown_button_rect().contains(x, y);
    countdown_button_pressed_ = false;
    if (modern_3d_hud_) {
        hud_3d_pointer_captured_ = false;
        hud_3d_.cancel_press();
    }
    if (fire_quit) open_quit_dialog();
    else if (fire_options) {
        if (on_menu_request_) on_menu_request_();
    } else if (fire_all) send_chat(false);
    else if (fire_team) send_chat(true);
    else if (fire_fullscreen && on_fullscreen_) on_fullscreen_();
    return true;
}

}  // namespace ants::app
