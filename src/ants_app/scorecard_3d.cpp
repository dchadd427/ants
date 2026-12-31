// Pure-C++ 3D Scorecard layout geometry, tie/quitter detection, and ScorecardModal 3D delegation methods.
// Keeps 2D Classic (scorecard.cpp) 100% untouched.

#include "ants_app/scorecard_3d.hpp"
#include "ants_app/scorecard.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ants::app::ui_3d {

namespace {

int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) noexcept {
    return std::max(lo, std::min(v, hi));
}

void compute_top_buttons(const Scorecard3DLayoutInput& in,
                         int32_t cx0, int32_t cw, int32_t pad_y,
                         Scorecard3DLayout& out,
                         int32_t& leftmost_btn_x,
                         int32_t& btn_h) noexcept {
    const bool wide = cw >= 800;
    btn_h = clamp_i32(in.canvas_h / 18, 26, 32);
    int32_t right_x = cx0 + cw;

    if (in.room_choice) {
        const int32_t room_w = wide ? 148 : 124;
        out.leave_btn = LayoutRect{right_x - room_w, pad_y, room_w, btn_h};
        right_x = out.leave_btn.x - 8;
        if (in.show_hub_btn) {
            const int32_t hub_w = wide ? 174 : 142;
            out.hub_btn = LayoutRect{right_x - hub_w, pad_y, hub_w, btn_h};
            right_x = out.hub_btn.x - 8;
        }
    } else {
        const int32_t leave_w = wide ? 128 : 108;
        out.leave_btn = LayoutRect{right_x - leave_w, pad_y, leave_w, btn_h};
        right_x = out.leave_btn.x - 8;
    }

    if (!in.waiting && in.report_ok) {
        const int32_t link_w = in.stats_page ? (wide ? 142 : 120) : (wide ? 108 : 94);
        out.link_btn = LayoutRect{right_x - link_w, pad_y, link_w, btn_h};
        right_x = out.link_btn.x - 8;
    }
    leftmost_btn_x = right_x;
}

void layout_play_card_contents(const LayoutRect& card,
                               bool watch_available,
                               Scorecard3DLayout& out) noexcept {
    out.play_card = card;
    out.has_play = card.w > 40 && card.h > 40;
    if (!out.has_play) return;

    const int32_t pad = 8;
    const int32_t sq = clamp_i32(card.h - pad * 2, 44, 86);
    out.play_portrait = LayoutRect{card.x + pad, card.y + (card.h - sq) / 2, sq, sq};

    int32_t right_limit = card.right() - pad;
    if (watch_available) {
        const int32_t ww = clamp_i32(card.w / 5, 64, 84);
        const int32_t wh = clamp_i32(card.h / 3, 26, 32);
        out.watch_btn = LayoutRect{card.right() - pad - ww, card.y + (card.h - wh) / 2, ww, wh};
        right_limit = out.watch_btn.x - 8;
    }
    out.play_text_x = out.play_portrait.right() + 10;
    out.play_text_w = std::max(40, right_limit - out.play_text_x);
}

void layout_honors_row(const LayoutRect& region, Scorecard3DLayout& out) noexcept {
    out.has_honors = region.w > 90 && region.h > 60;
    if (!out.has_honors) return;
    const int32_t gap = region.w >= 460 ? 10 : 7;
    const int32_t card_w = (region.w - 2 * gap) / 3;
    for (size_t i = 0; i < 3; ++i) {
        const int32_t x = region.x + static_cast<int32_t>(i) * (card_w + gap);
        const int32_t w = (i == 2) ? (region.right() - x) : card_w;
        const LayoutRect card{x, region.y, w, region.h};
        out.honor_cards[i] = card;
        const int32_t ph = clamp_i32(card.h - 56, 36, 76);
        const int32_t pw = clamp_i32((ph * 108) / 100, 38, std::min<int32_t>(82, w - 16));
        const int32_t py = card.y + 22;
        out.honor_portraits[i] = LayoutRect{card.x + (card.w - pw) / 2, py, pw, ph};
    }
}

void compute_podium_layout(const Scorecard3DLayoutInput& in,
                           int32_t cx0, int32_t cw, int32_t body_y, int32_t body_h,
                           Scorecard3DLayout& out) noexcept {
    const int32_t col_gap = clamp_i32(cw / 56, 12, 18);
    const int32_t left_w = clamp_i32((cw * 53) / 100, 304, 560);
    const int32_t right_x = cx0 + left_w + col_gap;
    const int32_t right_w = std::max(180, (cx0 + cw) - right_x);

    // 1. Left column: #1 Winner Spotlight card + #2..#4 Ranked Standings panel
    const size_t other_count = in.row_count > 1 ? std::min<size_t>(in.row_count - 1, 3u) : 0u;
    const int32_t winner_h = (other_count == 0)
        ? clamp_i32((body_h * 48) / 100, 154, 210)
        : clamp_i32((body_h * 35) / 100, 144, 174);
    out.winner_card = LayoutRect{cx0, body_y, left_w, winner_h};

    const int32_t med_top = out.winner_card.y + 30;
    const int32_t med_h = clamp_i32(out.winner_card.h - 40, 74, 114);
    if (in.winner_allied) {
        const int32_t pw = clamp_i32((left_w * 15) / 100, 50, 74);
        const int32_t gap = 6;
        out.winner_portrait_a = LayoutRect{out.winner_card.x + 10, med_top, pw, med_h};
        out.winner_portrait_b = LayoutRect{out.winner_portrait_a.right() + gap, med_top, pw, med_h};
        out.winner_info_x = out.winner_portrait_b.right() + 12;
    } else {
        const int32_t pw = clamp_i32((med_h * 90) / 100, 72, 102);
        out.winner_portrait_a = LayoutRect{out.winner_card.x + 12, med_top, pw, med_h};
        out.winner_portrait_b = LayoutRect{};
        out.winner_info_x = out.winner_portrait_a.right() + 14;
    }
    out.winner_info_w = std::max(80, out.winner_card.right() - 12 - out.winner_info_x);

    // Winner stat mini-tiles along the bottom of the winner info column
    out.winner_tile_count = in.is_187 ? (in.report_ok ? 3u : 2u) : (in.report_ok ? 4u : 3u);
    const int32_t tile_h = 34;
    const int32_t tile_y = out.winner_card.bottom() - tile_h - 9;
    const int32_t tile_gap = 6;
    const int32_t tile_w = (out.winner_info_w - tile_gap * static_cast<int32_t>(out.winner_tile_count - 1)) /
                           static_cast<int32_t>(out.winner_tile_count);
    for (size_t i = 0; i < out.winner_tile_count; ++i) {
        const int32_t tx = out.winner_info_x + static_cast<int32_t>(i) * (tile_w + tile_gap);
        const int32_t tw = (i + 1 == out.winner_tile_count)
            ? (out.winner_info_x + out.winner_info_w - tx)
            : tile_w;
        out.winner_tiles[i] = LayoutRect{tx, tile_y, std::max(36, tw), tile_h};
    }

    // #2..#4 Standings panel
    out.other_count = other_count;
    if (other_count > 0) {
        const int32_t others_y = out.winner_card.bottom() + 10;
        const int32_t avail_h = std::max(84, (body_y + body_h) - others_y);
        const int32_t header_h = 24;
        const int32_t pad_b = 6;
        const int32_t row_h = std::min<int32_t>(84, std::max<int32_t>(52, (avail_h - header_h - pad_b) / static_cast<int32_t>(other_count)));
        const int32_t panel_h = std::min(avail_h, header_h + row_h * static_cast<int32_t>(other_count) + pad_b);
        out.others_panel = LayoutRect{cx0, others_y, left_w, panel_h};

        for (size_t i = 0; i < other_count; ++i) {
            RankedRow3D& rr = out.others[i];
            const int32_t ry = others_y + header_h + static_cast<int32_t>(i) * row_h;
            rr.row_box = LayoutRect{cx0 + 6, ry, left_w - 12, row_h};
            rr.rank_pill = LayoutRect{rr.row_box.x + 4, ry + (row_h - 22) / 2, 26, 22};

            const int32_t pm_h = std::max(38, row_h - 12);
            const int32_t pm_y = ry + (row_h - pm_h) / 2;
            const bool allied_row = in.other_allied[i];
            if (allied_row) {
                const int32_t pw = clamp_i32((pm_h * 74) / 100, 30, 44);
                rr.portrait_a = LayoutRect{rr.rank_pill.right() + 6, pm_y, pw, pm_h};
                rr.portrait_b = LayoutRect{rr.portrait_a.right() + 4, pm_y, pw, pm_h};
                rr.text_x = rr.portrait_b.right() + 9;
            } else {
                const int32_t pw = clamp_i32((pm_h * 84) / 100, 38, 56);
                rr.portrait_a = LayoutRect{rr.rank_pill.right() + 6, pm_y, pw, pm_h};
                rr.portrait_b = LayoutRect{};
                rr.text_x = rr.portrait_a.right() + 10;
            }
            rr.text_right = rr.row_box.right() - 8;
            const int32_t bar_w = std::max(40, rr.text_right - rr.text_x);
            rr.score_bar = LayoutRect{rr.text_x, ry + (row_h * 56) / 100, bar_w, 6};
        }
    }

    // 2. Right column: unobstructed live 3D podium hero stage on top + Honors & Play of the Game below (when report_ok)
    int32_t stage_bottom = body_y + body_h;
    if (in.report_ok) {
        if (in.play_present) {
            const int32_t play_h = clamp_i32((body_h * 21) / 100, 76, 94);
            const LayoutRect pcard{right_x, body_y + body_h - play_h, right_w, play_h};
            layout_play_card_contents(pcard, in.watch_available, out);
            stage_bottom = pcard.y - 8;
        }
        const int32_t honor_h = clamp_i32((body_h * 25) / 100, 94, 114);
        const LayoutRect hregion{right_x, stage_bottom - honor_h, right_w, honor_h};
        layout_honors_row(hregion, out);
        stage_bottom = hregion.y - 8;
    }

    const int32_t stage_top = std::max(out.leave_btn.bottom() + 6, body_y - 16);
    out.stage_window = LayoutRect{right_x, stage_top, right_w, std::max(96, stage_bottom - stage_top)};

    const float scx = static_cast<float>(out.stage_window.x + out.stage_window.w / 2);
    const float scy = static_cast<float>(out.stage_window.y + out.stage_window.h / 2);
    out.podium_focus_x = (scx / static_cast<float>(std::max(1, in.canvas_w))) * 2.0f - 1.0f;
    out.podium_focus_y = 1.0f - (scy / static_cast<float>(std::max(1, in.canvas_h))) * 2.0f;
}

void compute_stats_layout(const Scorecard3DLayoutInput& in,
                          int32_t cx0, int32_t cw, int32_t body_y, int32_t body_h,
                          Scorecard3DLayout& out) noexcept {
    // Bottom strip: 3 Honors cards (left) + Play of the Game card with Watch button (right)
    const int32_t strip_h = clamp_i32((body_h * 33) / 100, 116, 150);
    const int32_t strip_y = body_y + body_h - strip_h;
    if (in.play_present) {
        const int32_t gap = 12;
        const int32_t honors_w = clamp_i32((cw * 58) / 100, 320, 620);
        layout_honors_row(LayoutRect{cx0, strip_y, honors_w, strip_h}, out);
        const int32_t px = cx0 + honors_w + gap;
        layout_play_card_contents(LayoutRect{px, strip_y, (cx0 + cw) - px, strip_h}, in.watch_available, out);
    } else {
        layout_honors_row(LayoutRect{cx0, strip_y, cw, strip_h}, out);
    }

    // Main grouped Match Stats glass table on top
    const int32_t table_h = std::max(120, strip_y - 10 - body_y);
    out.stats_table = LayoutRect{cx0, body_y, cw, table_h};
    out.stats_col_count = in.is_187 ? 6u : 8u;
    out.stats_group_count = in.is_187 ? 2u : 3u;
    out.stats_group_y = out.stats_table.y + 8;
    out.stats_sub_y = out.stats_table.y + 28;

    const int32_t pad_l = 12;
    const int32_t pad_r = 14;
    const int32_t name_area_w = clamp_i32((cw * 25) / 100, 148, 250);
    const int32_t num_x0 = out.stats_table.x + pad_l + name_area_w;
    const int32_t num_total_w = std::max(240, (out.stats_table.right() - pad_r) - num_x0);
    const int32_t group_gap = cw >= 800 ? 14 : 8;
    const int32_t total_gaps = group_gap * static_cast<int32_t>(out.stats_group_count - 1);
    const int32_t col_w = std::max(36, (num_total_w - total_gaps) / static_cast<int32_t>(out.stats_col_count));
    out.stats_col_w = col_w;

    // Group column spans: Standard = {2, 2, 4}, 187 = {2, 4}
    const std::array<size_t, 3> g_spans = in.is_187
        ? std::array<size_t, 3>{2u, 4u, 0u}
        : std::array<size_t, 3>{2u, 2u, 4u};
    int32_t cursor_x = num_x0;
    size_t col_idx = 0u;
    for (size_t g = 0; g < out.stats_group_count; ++g) {
        const int32_t gx0 = cursor_x;
        for (size_t k = 0; k < g_spans[g]; ++k) {
            cursor_x += col_w;
            out.stats_col_right[col_idx++] = cursor_x - 4;
        }
        out.stats_group_rects[g] = LayoutRect{gx0 + 4, out.stats_group_y, std::max(20, cursor_x - gx0 - 8), 16};
        cursor_x += group_gap;
    }

    const size_t seat_count = std::clamp<size_t>(in.seat_count, 1u, 4u);
    out.stats_row_count = seat_count;
    const int32_t rows_y0 = out.stats_table.y + 48;
    const int32_t rows_avail_h = std::max(40, out.stats_table.bottom() - 8 - rows_y0);
    const int32_t row_h = std::min<int32_t>(60, std::max<int32_t>(36, rows_avail_h / static_cast<int32_t>(seat_count)));

    for (size_t q = 0; q < seat_count; ++q) {
        StatsRow3D& sr = out.stats_rows[q];
        const int32_t ry = rows_y0 + static_cast<int32_t>(q) * row_h;
        sr.row_box = LayoutRect{out.stats_table.x + 6, ry, out.stats_table.w - 12, row_h};
        const int32_t ph = std::max(28, row_h - 10);
        const int32_t pw = clamp_i32((ph * 90) / 100, 28, 46);
        sr.portrait = LayoutRect{sr.row_box.x + 8, ry + (row_h - ph) / 2, pw, ph};
        sr.name_x = sr.portrait.right() + 10;
        sr.name_w = std::max(60, num_x0 - sr.name_x - 8);
        sr.col_right = out.stats_col_right;
    }

    out.podium_focus_x = 0.0f;
    out.podium_focus_y = 0.08f;
}

}  // namespace

Scorecard3DLayout compute_scorecard_3d_layout(const Scorecard3DLayoutInput& in) noexcept {
    Scorecard3DLayout out{};
    out.canvas_w = std::max(320, in.canvas_w);
    out.canvas_h = std::max(240, in.canvas_h);

    const int32_t pad_x = clamp_i32(out.canvas_w / 38, 14, 34);
    const int32_t pad_y = clamp_i32(out.canvas_h / 38, 12, 18);
    const int32_t bot_y = clamp_i32(out.canvas_h / 38, 12, 18);
    const int32_t cw = std::min<int32_t>(out.canvas_w - 2 * pad_x, 1140);
    const int32_t cx0 = (out.canvas_w - cw) / 2;
    out.content = LayoutRect{cx0, pad_y, cw, out.canvas_h - pad_y - bot_y};

    int32_t leftmost_btn_x = cx0 + cw;
    int32_t btn_h = 30;
    compute_top_buttons(in, cx0, cw, pad_y, out, leftmost_btn_x, btn_h);

    out.header_box = LayoutRect{cx0, pad_y, std::max(140, leftmost_btn_x - 10 - cx0), btn_h + 2};
    out.subtitle_box = LayoutRect{cx0, pad_y + btn_h + 4, cw, 20};

    if (in.waiting) {
        const int32_t ww = std::min<int32_t>(cw, 470);
        const int32_t wh = 116;
        const int32_t wy = std::min<int32_t>(out.canvas_h - bot_y - wh,
                                             std::max<int32_t>(pad_y + btn_h + 28, (out.canvas_h * 58) / 100));
        out.waiting_card = LayoutRect{(out.canvas_w - ww) / 2, wy, ww, wh};
        out.podium_focus_x = 0.0f;
        out.podium_focus_y = 0.24f;
        return out;
    }

    const int32_t body_y = out.subtitle_box.bottom() + 6;
    const int32_t body_h = std::max(180, (out.canvas_h - bot_y) - body_y);
    if (in.stats_page && in.report_ok) {
        compute_stats_layout(in, cx0, cw, body_y, body_h, out);
    } else {
        compute_podium_layout(in, cx0, cw, body_y, body_h, out);
    }
    return out;
}

Scorecard3DLayout compute_scorecard_3d_layout(const ScorecardModal& modal,
                                              int32_t canvas_w,
                                              int32_t canvas_h) noexcept {
    Scorecard3DLayoutInput in{};
    in.canvas_w = canvas_w > 0 ? canvas_w : (modal.wide_layout() ? 960 : 640);
    in.canvas_h = canvas_h > 0 ? canvas_h : (modal.wide_layout() ? 540 : 480);
    const auto& rows = modal.rows();
    in.row_count = std::max<size_t>(1u, rows.size());
    in.winner_allied = !rows.empty() && rows[0].has_second();
    for (size_t i = 0; i + 1 < rows.size() && i < 3u; ++i) {
        in.other_allied[i] = rows[i + 1].has_second();
    }
    size_t seats = 0u;
    for (const auto& r : rows) seats += r.has_third() ? 3u : (r.has_second() ? 2u : 1u);
    in.seat_count = std::max<size_t>(1u, seats);
    in.waiting = modal.is_waiting();
    in.report_ok = !in.waiting && modal.report().ok;
    in.stats_page = in.report_ok && modal.page() == ScorecardModal::Page::Stats;
    in.play_present = in.report_ok && modal.report().play.present;
    in.watch_available = in.play_present && modal.watch_available();
    in.is_187 = modal.game_mode() == sim::GameMode::Kills187;
    in.room_choice = modal.room_choice();
    in.show_hub_btn = in.room_choice && !modal.hub_label().empty();
    return compute_scorecard_3d_layout(in);
}

namespace {

bool scorecard_row_is_standing(const ScorecardModal& modal, size_t index) noexcept {
    if (modal.game_mode() != sim::GameMode::Kills187) return false;
    const uint8_t st = modal.result().standing;
    if (st >= sim::MAX_PLAYERS) return false;
    const auto& rows = modal.rows();
    return index < rows.size() && rows[index].contains(st);
}

bool scorecard_rows_tie(const ScorecardModal& modal, size_t a, size_t b) noexcept {
    const auto& rows = modal.rows();
    if (a >= rows.size() || b >= rows.size()) return false;
    if (scorecard_row_is_quitter(modal, a) || scorecard_row_is_quitter(modal, b)) return false;
    if (scorecard_row_is_standing(modal, a) != scorecard_row_is_standing(modal, b)) return false;
    return rows[a].score_value == rows[b].score_value;
}

}  // namespace

bool scorecard_row_is_quitter(const ScorecardModal& modal, size_t index) noexcept {
    const auto& rows = modal.rows();
    if (index >= rows.size()) return false;
    const uint16_t q = modal.result().quitter;
    if (q == sim::NO_QUITTER) return false;
    const auto& r = rows[index];
    return q < sim::MAX_PLAYERS && r.contains(static_cast<uint8_t>(q));
}

bool scorecard_row_is_tied(const ScorecardModal& modal, size_t index) noexcept {
    const auto& rows = modal.rows();
    if (index >= rows.size() || scorecard_row_is_quitter(modal, index)) return false;
    for (size_t j = 0; j < rows.size(); ++j) {
        if (j != index && scorecard_rows_tie(modal, index, j)) return true;
    }
    return false;
}

size_t scorecard_row_rank(const ScorecardModal& modal, size_t index) noexcept {
    const auto& rows = modal.rows();
    if (index >= rows.size() || scorecard_row_is_quitter(modal, index)) return index + 1u;
    for (size_t j = 0; j < index; ++j) {
        if (scorecard_rows_tie(modal, j, index)) return j + 1u;
    }
    return index + 1u;
}

std::string scorecard_grouped_number(int64_t value) {
    const std::string digits = std::to_string(value < 0 ? -value : value);
    std::string out;
    out.reserve(digits.size() + digits.size() / 3);
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return value < 0 ? ("-" + out) : out;
}

std::string scorecard_format_clock(uint32_t turns) {
    const uint32_t secs = turns / MatchReport::kTurnsPerSecond;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%u:%02u", static_cast<unsigned>(secs / 60u), static_cast<unsigned>(secs % 60u));
    return buf;
}

std::string scorecard_subtitle(const ScorecardModal& modal) {
    if (modal.is_waiting()) return "Tallying colony scores...";
    const auto& rows = modal.rows();
    if (rows.empty()) return {};
    const bool is_187 = modal.game_mode() == sim::GameMode::Kills187;
    if (modal.page() == ScorecardModal::Page::Stats && modal.report().ok) {
        return std::string(is_187 ? "187 Mode" : "Standard Match") + "  \xC2\xB7  " +
               scorecard_format_clock(modal.report().turns) + " played";
    }
    const auto& win = rows[0];
    const int rank = modal.viewer_rank();
    std::string tail;
    if (rank > 0) {
        const size_t idx = static_cast<size_t>(rank);
        const size_t place = scorecard_row_rank(modal, idx);
        const size_t tens = place % 100u;
        const char* suf = (tens >= 11u && tens <= 13u) ? "th"
                        : (place % 10u == 1u) ? "st" : (place % 10u == 2u) ? "nd" : (place % 10u == 3u) ? "rd" : "th";
        tail = scorecard_row_is_tied(modal, idx)
            ? ("   You tied for " + std::to_string(place) + suf + ".")
            : ("   You came " + std::to_string(place) + suf + ".");
    } else if (rank == 0 && modal.report().ok) {
        tail = "   \xC2\xB7   " + scorecard_format_clock(modal.report().turns) + " played";
    }
    if (is_187 && !modal.headline().empty()) return modal.headline() + tail;
    return win.name + (win.has_second() ? " win the match." : " wins the match.") + tail;
}

std::string scorecard_kills_label(uint32_t kills) {
    switch (kills) {
        case 1: return "1 kill";
        case 2: return "double kill";
        case 3: return "triple kill";
        case 4: return "quad kill";
        default: return std::to_string(kills) + "-kill streak";
    }
}

std::string scorecard_play_headline(const MatchReport::Play& play,
                                    const std::string& player_name,
                                    bool include_duration) {
    const std::string loot_str = scorecard_grouped_number(play.loot_stolen) + (play.loot_stolen == 1 ? " pt" : " pts");
    std::string out = player_name.empty() ? std::string() : (player_name + ": ");
    if (play.kills == 0u && play.loot_stolen > 0) {
        out += "stole " + loot_str;
    } else if (play.kills > 0u && play.loot_stolen > 0) {
        out += (play.kills == 1u ? std::string("1 kill") : (std::to_string(play.kills) + " kills")) +
               " & stole " + loot_str;
    } else if (play.kills > 0u) {
        out += scorecard_kills_label(play.kills);
    } else {
        out += (play.bonuses & MatchReport::kBombChain) != 0u ? "bomb chain" : "clutch play";
    }
    if (include_duration && play.seconds > 0u) {
        out += " in " + std::to_string(play.seconds) + (play.seconds == 1u ? " sec" : " secs");
    }
    return out;
}

std::string scorecard_thief_detail(const ScorecardModal& modal) {
    const MatchReport& rep = modal.report();
    const int64_t n = rep.top_thief.value;
    const int64_t pts = rep.loot_home[rep.top_thief.seat & 3u];
    return scorecard_grouped_number(n) + (n == 1 ? " raid" : " raids") + " \xC2\xB7 " +
           scorecard_grouped_number(pts) + (pts == 1 ? " pt" : " pts");
}

}  // namespace ants::app::ui_3d

namespace ants::app {

namespace {

void assign_button_rect(ScreenButton& btn, const LayoutRect& r) {
    const ButtonRect rect{r.x, r.y, r.w, r.h};
    if (btn.up_rect() == rect && btn.pressed_rect() == rect) return;
    btn = ScreenButton(rect, rect);
}

}  // namespace

void ScorecardModal::set_mode_3d(bool enabled) {
    if (mode_3d_ == enabled) return;
    mode_3d_ = enabled;
    update_button();
}

void ScorecardModal::show_page_3d(Page page) {
    if (!mode_3d_) return;
    if (page == Page::Stats && (phase_ != Phase::Rows || !report_.ok)) {
        page = Page::Results;
    }
    if (page_ == page) return;
    page_ = page;
    update_buttons_3d();
}

ui_3d::Scorecard3DLayout ScorecardModal::layout_3d() const noexcept {
    return ui_3d::compute_scorecard_3d_layout(*this, canvas_w_, canvas_h_);
}

void ScorecardModal::update_buttons_3d() {
    if (page_ == Page::Stats && (phase_ != Phase::Rows || !report_.ok)) {
        page_ = Page::Results;
    }
    const ui_3d::Scorecard3DLayout l = layout_3d();
    assign_button_rect(quit_, l.leave_btn);
    assign_button_rect(hub_, l.hub_btn);
    assign_button_rect(link_, l.link_btn);
    assign_button_rect(watch_, l.watch_btn);
}

bool ScorecardModal::handle_mouse_down_3d(int32_t x, int32_t y) {
    if (quit_.on_press(x, y) || hub_.on_press(x, y) || watch_.on_press(x, y) || link_.on_press(x, y)) {
        play_sfx(sim::SoundID::ButtonClick);
    }
    return true;
}

bool ScorecardModal::handle_mouse_up_3d(int32_t x, int32_t y) {
    if (quit_.on_release(x, y)) {
        leave();
    } else if (hub_.on_release(x, y)) {
        if (on_back_to_hub_) on_back_to_hub_();
    } else if (watch_.on_release(x, y)) {
        if (on_watch_) on_watch_(report_.play.watch_turn(), report_.play.tile_x, report_.play.tile_y);
    } else if (link_.on_release(x, y)) {
        show_page_3d(link_target());
    }
    return true;
}

void ScorecardModal::handle_mouse_motion_3d(int32_t x, int32_t y) {
    quit_.on_move(x, y);
    hub_.on_move(x, y);
    watch_.on_move(x, y);
    link_.on_move(x, y);
}

void ScorecardModal::render_3d(IRenderer& renderer, const assets::AssetArchive& assets) {
    update_buttons_3d();
    ui_3d::render_scorecard_3d(renderer, *this, layout_3d(), assets);
}

}  // namespace ants::app
