// In-game Tab / top-bar hover scorecard overlay for the modern floating 3D HUD.
// Computes responsive live stat columns (PTS, K, D, ANTS, HATCH, BOMB, FIRE; deduplicated K in 187),
// allied Team subtotals, Fog-of-War enemy stat masking, and non-overlapping geometry.

#include "ants_app/hud_3d.hpp"

#include <algorithm>
#include <array>
#include <string>

#include "ants_app/text_layout.hpp"

namespace ants::app::hud_3d {

namespace {

using assets::ColorRGBA;

constexpr ColorRGBA kAmber{240, 188, 86, 255};
constexpr ColorRGBA kTextPrimary{240, 245, 250, 255};

constexpr int32_t kPopoverHeaderH = 20;
constexpr int32_t kPopoverPadTop = 6;
constexpr int32_t kPopoverPadBottom = 6;
constexpr int32_t kPopoverAlliedRowH = 19;
constexpr int32_t kPopoverAlliedFootH = 16;
constexpr int32_t kPopoverSoloRowH = 21;
constexpr int32_t kPopoverGroupGap = 5;
constexpr int32_t kPopoverPrimaryDividerExtra = 5;

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

std::string trim_spaces(std::string s) {
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

std::string fit_player_label(const IRenderer& renderer,
                             const std::string& base_name,
                             bool append_you,
                             int32_t max_w,
                             FontSize font = FontSize::Px12) {
    if (max_w <= 8) return {};
    if (!append_you) {
        return fit_name(renderer, base_name, max_w, font);
    }
    const std::string suffix = " (You)";
    const std::string full = base_name + suffix;
    if (renderer.get_text_width(full, font) <= max_w) {
        return full;
    }
    const int32_t suffix_w = renderer.get_text_width(suffix, font);
    if (max_w <= suffix_w + 18) {
        return fit_name(renderer, full, max_w, font);
    }
    return fit_name(renderer, base_name, max_w - suffix_w, font) + suffix;
}

/// Draws a crisp circular team dot matching the top-bar score pills.
void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team, bool dimmed,
                   const CustomTeamColors& custom) {
    const size_t t = static_cast<size_t>(team & 3u);
    const bool classic_black = (t == 3u && !custom[3].has_value());
    const ColorRGBA rim = dimmed ? ColorRGBA{76, 84, 96, 150} : team_colors::accent(team, custom);
    const ColorRGBA core = dimmed ? ColorRGBA{42, 48, 56, 150} : team_colors::core(team, custom);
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

int32_t popover_allied_block_h(const Layout::ScoreGroup& g,
                               int32_t allied_row_h,
                               int32_t allied_foot_h) noexcept {
    const int32_t members = g.has_third() ? 3 : 2;
    return 1 + members * (allied_row_h + 1) + allied_foot_h + 1;
}

int32_t popover_min_col_width(ScorePopoverColumnKind kind,
                              bool compact,
                              bool ultra_narrow,
                              bool boost_lg,
                              bool boost_md) noexcept {
    if (boost_lg) {
        switch (kind) {
            case ScorePopoverColumnKind::Score:   return 52;
            case ScorePopoverColumnKind::Kills:   return 30;
            case ScorePopoverColumnKind::Deaths:  return 30;
            case ScorePopoverColumnKind::Ants:    return 46;
            case ScorePopoverColumnKind::Hatches: return 36;
            case ScorePopoverColumnKind::Bombs:   return 40;
            case ScorePopoverColumnKind::Fires:   return 36;
        }
        return 30;
    }
    if (boost_md) {
        switch (kind) {
            case ScorePopoverColumnKind::Score:   return 42;
            case ScorePopoverColumnKind::Kills:   return 24;
            case ScorePopoverColumnKind::Deaths:  return 24;
            case ScorePopoverColumnKind::Ants:    return 36;
            case ScorePopoverColumnKind::Hatches: return 28;
            case ScorePopoverColumnKind::Bombs:   return 34;
            case ScorePopoverColumnKind::Fires:   return 30;
        }
        return 24;
    }
    switch (kind) {
        case ScorePopoverColumnKind::Score:   return ultra_narrow ? 30 : (compact ? 32 : 36);
        case ScorePopoverColumnKind::Kills:   return ultra_narrow ? 18 : (compact ? 20 : 22);
        case ScorePopoverColumnKind::Deaths:  return ultra_narrow ? 18 : (compact ? 20 : 22);
        case ScorePopoverColumnKind::Ants:    return ultra_narrow ? 26 : (compact ? 28 : 30);
        case ScorePopoverColumnKind::Hatches: return compact ? 18 : 34;
        case ScorePopoverColumnKind::Bombs:   return 30;
        case ScorePopoverColumnKind::Fires:   return 26;
    }
    return 22;
}

ColorRGBA popover_cell_color(ScorePopoverColumnKind kind,
                             size_t col_idx,
                             const ScorePopoverRow& row,
                             bool group_local) noexcept {
    if (col_idx == 0u) {
        if (row.is_team_total) {
            return group_local ? ColorRGBA{255, 228, 140, 255} : ColorRGBA{218, 230, 244, 245};
        }
        if (!row.active) return ColorRGBA{146, 158, 172, 190};
        if (row.cell_masked[col_idx]) return ColorRGBA{112, 126, 142, 155};
        return ColorRGBA{255, 255, 255, 255};
    }
    if (row.cell_masked[col_idx]) return ColorRGBA{112, 126, 142, 155};
    if (!row.active && !row.is_team_total) return ColorRGBA{128, 140, 154, 175};
    const int64_t val = row.values[col_idx];
    switch (kind) {
        case ScorePopoverColumnKind::Kills:
            return val > 0 ? ColorRGBA{164, 246, 196, 245} : ColorRGBA{120, 134, 150, 165};
        case ScorePopoverColumnKind::Deaths:
            return val > 0 ? ColorRGBA{244, 164, 164, 240} : ColorRGBA{120, 134, 150, 165};
        case ScorePopoverColumnKind::Ants:
            if (val <= 0) return ColorRGBA{238, 118, 118, 225};
            return row.is_team_total ? ColorRGBA{210, 224, 240, 235} : kTextPrimary;
        case ScorePopoverColumnKind::Hatches:
        case ScorePopoverColumnKind::Bombs:
        case ScorePopoverColumnKind::Fires:
            return val > 0 ? ColorRGBA{204, 218, 234, 235} : ColorRGBA{116, 130, 146, 160};
        case ScorePopoverColumnKind::Score:
            return ColorRGBA{255, 255, 255, 255};
    }
    return kTextPrimary;
}

}  // namespace

ScorePopoverLayout compute_score_popover_layout(const IRenderer& renderer,
                                                const Layout& layout,
                                                const sim::WorldState& world,
                                                const RenderParams& params,
                                                const CustomTeamColors& custom,
                                                const ReplayDockState& replay_dock_state) {
    ScorePopoverLayout out{};
    const uint8_t masked_roster = static_cast<uint8_t>(params.roster_mask & 0x0Fu);
    const bool spectating_dock = replay_dock_state.visible;
    const int followed_seat = static_cast<int>(replay_dock_state.follow_target);
    const bool is_187 = (world.game_mode == sim::GameMode::Kills187);
    out.is_187 = is_187;

    auto seat_is_highlighted = [&](uint8_t seat) noexcept -> bool {
        return spectating_dock
            ? (followed_seat >= 0 && followed_seat == static_cast<int>(seat))
            : (seat == params.local_team);
    };
    auto seat_is_you = [&](uint8_t seat) noexcept -> bool {
        return !spectating_dock && (seat == params.local_team);
    };

    const bool spectating_all_vision =
        spectating_dock && (replay_dock_state.vision_seat < 0 || replay_dock_state.vision_seat >= 4);
    const bool fog_active = world.fog_of_war_enabled && !spectating_all_vision;
    const uint8_t fog_viewer = (spectating_dock && replay_dock_state.vision_seat >= 0 && replay_dock_state.vision_seat < 4)
        ? static_cast<uint8_t>(replay_dock_state.vision_seat)
        : params.local_team;
    auto seat_stats_masked = [&](uint8_t seat) noexcept -> bool {
        if (!fog_active) return false;
        if (seat >= 4u || fog_viewer >= 4u) return true;
        if (seat == fog_viewer) return false;
        return !world.are_allies(fog_viewer, seat);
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
    if (visible_count == 0u) return out;

    // Count living ants per colony directly from the live world snapshot.
    std::array<uint32_t, 4> living_ants{};
    for (const sim::AntSnapshot& a : world.ants) {
        if (a.player_id >= 4u) continue;
        if (a.hp == 0u || a.state == sim::UnitState::Dead ||
            a.state == sim::UnitState::Drowning || a.is_drowning) {
            continue;
        }
        ++living_ants[static_cast<size_t>(a.player_id)];
    }

    const int32_t canvas_w = (layout.canvas.w > 0) ? layout.canvas.w : ScreenLayout::kClassicWidth;
    const int32_t effective_viewport_w = (params.viewport_css_w > 0) ? params.viewport_css_w : canvas_w;
    const bool ultra_narrow = (effective_viewport_w < 520);
    const bool compact = (effective_viewport_w < 640);
    const double scale_down = (effective_viewport_w > 0)
        ? (static_cast<double>(canvas_w) / static_cast<double>(effective_viewport_w))
        : 1.0;
    const bool boost_lg = ultra_narrow && (scale_down >= 1.85);
    const bool boost_md = !boost_lg && ultra_narrow && (scale_down >= 1.30);

    out.header_font = boost_lg ? FontSize::Px14 : (boost_md ? FontSize::Px12 : FontSize::Px10);
    out.cell_font = boost_lg ? FontSize::Px18 : (boost_md ? FontSize::Px14 : FontSize::Px12);
    out.header_h = boost_lg ? 26 : (boost_md ? 22 : kPopoverHeaderH);
    out.allied_row_h = boost_lg ? 26 : (boost_md ? 22 : kPopoverAlliedRowH);
    out.allied_foot_h = boost_lg ? 22 : (boost_md ? 18 : kPopoverAlliedFootH);
    out.solo_row_h = boost_lg ? 28 : (boost_md ? 24 : kPopoverSoloRowH);
    out.group_gap = boost_lg ? 6 : kPopoverGroupGap;

    // Responsive column list based on real on-screen CSS/window viewport width:
    //   - Desktop (>= 640 px, incl. default 4:3 desktop 640x480 logical / 1092x819 CSS): full 7 columns
    //   - Compact (520..639 px): 5 columns (PTS | K | D | ANTS | H)
    //   - Ultra-narrow / phone portrait (< 520 px, e.g. 420x844): 4 columns (PTS | K | D | ANTS)
    // 187 mode uses K as the primary public score column without duplicating PTS.
    auto push_col = [&](ScorePopoverColumnKind kind, const char* header) {
        if (static_cast<size_t>(out.column_count) >= ScorePopoverLayout::kMaxColumns) return;
        out.columns[out.column_count++] = ScorePopoverColumn{kind, header, 0, 0};
    };
    if (!is_187) push_col(ScorePopoverColumnKind::Score, "PTS");
    push_col(ScorePopoverColumnKind::Kills, "K");
    push_col(ScorePopoverColumnKind::Deaths, "D");
    push_col(ScorePopoverColumnKind::Ants, "ANTS");
    if (!ultra_narrow) push_col(ScorePopoverColumnKind::Hatches, compact ? "H" : "HATCH");
    if (!compact) {
        push_col(ScorePopoverColumnKind::Bombs, "BOMB");
        push_col(ScorePopoverColumnKind::Fires, "FIRE");
    }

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

    auto make_seat_row = [&](uint8_t seat, uint8_t grp_idx, bool is_allied, bool active) -> ScorePopoverRow {
        ScorePopoverRow row{};
        row.seat = seat;
        row.group_index = grp_idx;
        row.is_team_total = false;
        row.active = active;
        row.is_you = seat_is_you(seat);
        row.is_highlighted = seat_is_highlighted(seat);
        row.stats_masked = seat_stats_masked(seat);
        row.label = resolve_seat_name(seat);
        row.cell_count = out.column_count;

        const sim::PlayerMatchStats st = (seat < world.player_stats.size())
            ? world.player_stats[seat] : sim::PlayerMatchStats{};
        const uint32_t ants_now = (seat < living_ants.size()) ? living_ants[seat] : 0u;

        for (size_t c = 0u; c < static_cast<size_t>(out.column_count); ++c) {
            const ScorePopoverColumnKind kind = out.columns[c].kind;
            if (kind == ScorePopoverColumnKind::Score) {
                if (!active) {
                    row.cells[c] = "Out";
                } else if (world.has_individual_scores) {
                    const int32_t s = (seat < world.player_individual_scores.size())
                        ? std::clamp(world.player_individual_scores[seat], -999999, 999999) : 0;
                    row.values[c] = s;
                    row.cells[c] = std::to_string(s);
                } else if (!is_allied) {
                    const int32_t s = (seat < world.player_scores.size())
                        ? std::clamp(world.player_scores[seat], 0, 999999) : 0;
                    row.values[c] = s;
                    row.cells[c] = std::to_string(s);
                } else {
                    row.cells[c] = "-";
                    row.cell_masked[c] = true;
                }
            } else if (kind == ScorePopoverColumnKind::Kills && is_187) {
                // In 187 mode, K is the primary public score shown in the top bar.
                if (!active) {
                    row.cells[c] = "Out";
                } else if (world.has_individual_scores) {
                    const int32_t s = (seat < world.player_individual_scores.size())
                        ? std::clamp(world.player_individual_scores[seat], 0, 999999) : 0;
                    row.values[c] = s;
                    row.cells[c] = std::to_string(s);
                } else if (!is_allied) {
                    const int32_t raw_s = (seat < world.player_scores.size()) ? world.player_scores[seat] : 0;
                    const int32_t s = std::clamp(raw_s > 0 ? raw_s : static_cast<int32_t>(st.enemy_killed), 0, 999999);
                    row.values[c] = s;
                    row.cells[c] = std::to_string(s);
                } else {
                    row.cells[c] = "-";
                    row.cell_masked[c] = true;
                }
            } else if (row.stats_masked) {
                row.cells[c] = "-";
                row.cell_masked[c] = true;
            } else {
                uint32_t val = 0u;
                switch (kind) {
                    case ScorePopoverColumnKind::Kills:   val = st.enemy_killed; break;
                    case ScorePopoverColumnKind::Deaths:  val = st.friendly_lost; break;
                    case ScorePopoverColumnKind::Ants:    val = ants_now; break;
                    case ScorePopoverColumnKind::Hatches: val = st.ants_hatched; break;
                    case ScorePopoverColumnKind::Bombs:   val = st.bombs_planted; break;
                    case ScorePopoverColumnKind::Fires:   val = st.fires_lit; break;
                    case ScorePopoverColumnKind::Score:   break;
                }
                row.values[c] = static_cast<int64_t>(val);
                row.cells[c] = std::to_string(val);
            }
        }
        return row;
    };

    auto make_team_row = [&](const Layout::ScoreGroup& g, uint8_t grp_idx) -> ScorePopoverRow {
        ScorePopoverRow row{};
        row.seat = g.team_a;
        row.group_index = grp_idx;
        row.is_team_total = true;
        row.active = true;
        row.is_highlighted = seat_is_highlighted(g.team_a) || seat_is_highlighted(g.team_b) ||
                             (g.has_third() && seat_is_highlighted(g.team_c));
        row.stats_masked = seat_stats_masked(g.team_a) || seat_stats_masked(g.team_b) ||
                           (g.has_third() && seat_stats_masked(g.team_c));
        row.label = "Team";
        row.cell_count = out.column_count;

        auto sum_stat = [&](auto getter) -> uint32_t {
            uint32_t total = 0u;
            auto add_seat = [&](uint8_t s) {
                if (s < 4u) total += getter(s);
            };
            add_seat(g.team_a);
            add_seat(g.team_b);
            if (g.has_third()) add_seat(g.team_c);
            return total;
        };

        const int32_t combined_score = (g.team_a < world.player_scores.size())
            ? std::clamp(world.player_scores[g.team_a], 0, 999999) : 0;

        for (size_t c = 0u; c < static_cast<size_t>(out.column_count); ++c) {
            const ScorePopoverColumnKind kind = out.columns[c].kind;
            if (kind == ScorePopoverColumnKind::Score) {
                row.values[c] = combined_score;
                row.cells[c] = std::to_string(combined_score);
            } else if (kind == ScorePopoverColumnKind::Kills && is_187) {
                if (combined_score > 0 || world.has_individual_scores) {
                    row.values[c] = combined_score;
                    row.cells[c] = std::to_string(combined_score);
                } else if (row.stats_masked) {
                    row.cells[c] = "-";
                    row.cell_masked[c] = true;
                } else {
                    const uint32_t total_k = sum_stat([&](uint8_t s) { return world.player_stats[s].enemy_killed; });
                    row.values[c] = static_cast<int64_t>(total_k);
                    row.cells[c] = std::to_string(total_k);
                }
            } else if (row.stats_masked) {
                row.cells[c] = "-";
                row.cell_masked[c] = true;
            } else {
                uint32_t val = 0u;
                switch (kind) {
                    case ScorePopoverColumnKind::Kills:
                        val = sum_stat([&](uint8_t s) { return world.player_stats[s].enemy_killed; });
                        break;
                    case ScorePopoverColumnKind::Deaths:
                        val = sum_stat([&](uint8_t s) { return world.player_stats[s].friendly_lost; });
                        break;
                    case ScorePopoverColumnKind::Ants:
                        val = sum_stat([&](uint8_t s) { return living_ants[s]; });
                        break;
                    case ScorePopoverColumnKind::Hatches:
                        val = sum_stat([&](uint8_t s) { return world.player_stats[s].ants_hatched; });
                        break;
                    case ScorePopoverColumnKind::Bombs:
                        val = sum_stat([&](uint8_t s) { return world.player_stats[s].bombs_planted; });
                        break;
                    case ScorePopoverColumnKind::Fires:
                        val = sum_stat([&](uint8_t s) { return world.player_stats[s].fires_lit; });
                        break;
                    case ScorePopoverColumnKind::Score:
                        break;
                }
                row.values[c] = static_cast<int64_t>(val);
                row.cells[c] = std::to_string(val);
            }
        }
        return row;
    };

    out.rows.reserve(6u);
    int32_t body_h = 0;
    for (uint8_t idx = 0; idx < visible_count; ++idx) {
        const VisibleGroup& vg = visible[idx];
        const Layout::ScoreGroup& g = vg.group;
        if (g.is_allied) {
            out.rows.push_back(make_seat_row(g.team_a, vg.group_index, true, true));
            out.rows.push_back(make_seat_row(g.team_b, vg.group_index, true, true));
            if (g.has_third()) {
                out.rows.push_back(make_seat_row(g.team_c, vg.group_index, true, true));
            }
            out.rows.push_back(make_team_row(g, vg.group_index));
            body_h += popover_allied_block_h(g, out.allied_row_h, out.allied_foot_h);
        } else {
            out.rows.push_back(make_seat_row(g.team_a, vg.group_index, false, g.active));
            body_h += out.solo_row_h;
        }
        if (idx + 1u < visible_count) body_h += out.group_gap;
    }

    for (const ScorePopoverRow& r : out.rows) {
        if (r.stats_masked) {
            out.fog_masked = true;
            break;
        }
    }
    out.title = out.fog_masked ? "SCORECARD \xC2\xB7 FOG" : "SCORECARD";

    // Measure column widths and player names so every column aligns cleanly with zero overlap.
    const size_t col_count = static_cast<size_t>(out.column_count);
    std::array<int32_t, ScorePopoverLayout::kMaxColumns> col_widths{};
    for (size_t c = 0u; c < col_count; ++c) {
        col_widths[c] = std::max(popover_min_col_width(out.columns[c].kind, compact, ultra_narrow, boost_lg, boost_md),
                                 renderer.get_text_width(out.columns[c].header, out.header_font));
    }

    int32_t max_name_w = 0;
    for (const ScorePopoverRow& r : out.rows) {
        if (!r.is_team_total) {
            const std::string full = r.is_you ? (r.label + " (You)") : r.label;
            max_name_w = std::max(max_name_w, renderer.get_text_width(full, out.cell_font));
        }
        for (size_t c = 0u; c < col_count && c < static_cast<size_t>(r.cell_count); ++c) {
            const FontSize fnt = (r.is_team_total || (c == 0u && !r.active)) ? out.header_font : out.cell_font;
            col_widths[c] = std::max(col_widths[c], renderer.get_text_width(r.cells[c], fnt));
        }
    }

    const int32_t col_gap = boost_lg ? 12 : (boost_md ? 9 : (ultra_narrow ? 5 : (compact ? 6 : 8)));
    const int32_t name_col_gap = boost_lg ? 14 : (boost_md ? 10 : (ultra_narrow ? 6 : (compact ? 8 : 10)));
    const int32_t min_name_w = boost_lg ? 148 : (boost_md ? 112 : (ultra_narrow ? 64 : (compact ? 84 : 104)));
    const int32_t primary_div_extra = boost_lg ? 7 : kPopoverPrimaryDividerExtra;
    const int32_t gaps_total = (col_count > 1u)
        ? (static_cast<int32_t>(col_count - 1u) * col_gap + primary_div_extra)
        : 0;
    int32_t cols_total_w = gaps_total;
    for (size_t c = 0u; c < col_count; ++c) cols_total_w += col_widths[c];

    const int32_t needed_min_w = 6 + 20 + min_name_w + name_col_gap + cols_total_w + 7 + 6;
    const int32_t desired_w = 6 + 20 + max_name_w + name_col_gap + cols_total_w + 7 + 6;
    const int32_t max_cap_w = boost_lg
        ? std::min(560, std::max(260, canvas_w - 12))
        : (boost_md
            ? std::min(440, std::max(240, canvas_w - 12))
            : (ultra_narrow
                ? std::min(360, std::max(220, canvas_w - 12))
                : (compact ? std::min(372, std::max(220, canvas_w - 12))
                           : std::min(488, std::max(260, canvas_w - 12)))));
    const int32_t card_w = std::clamp(std::max(needed_min_w, desired_w),
                                      std::min(needed_min_w, max_cap_w), max_cap_w);
    const int32_t card_h = out.header_h + 1 + kPopoverPadTop + body_h + kPopoverPadBottom;
    const int32_t card_y = layout.top_bar.bottom() + 6;
    const int32_t card_x = std::clamp(layout.top_bar.right() - card_w, 6, std::max(6, canvas_w - 6 - card_w));
    out.card = LayoutRect{card_x, card_y, card_w, card_h};

    const int32_t bx = card_x + 6;
    const int32_t bw = card_w - 12;

    // Safety clamp if extreme multi-digit values exceed available column space on very narrow viewports.
    const int32_t avail_cols_w = std::max(40, bw - 7 - 20 - 56 - name_col_gap);
    if (cols_total_w > avail_cols_w && col_count > 0u) {
        const int32_t target_sum = std::max(static_cast<int32_t>(col_count) * 14, avail_cols_w - gaps_total);
        const int32_t raw_sum = std::max(1, cols_total_w - gaps_total);
        int32_t new_sum = 0;
        for (size_t c = 0u; c < col_count; ++c) {
            col_widths[c] = std::max(14, static_cast<int32_t>((static_cast<int64_t>(col_widths[c]) * target_sum) / raw_sum));
            new_sum += col_widths[c];
        }
        while (new_sum > target_sum) {
            size_t widest = 0u;
            for (size_t c = 1u; c < col_count; ++c) {
                if (col_widths[c] > col_widths[widest]) widest = c;
            }
            if (col_widths[widest] <= 14) break;
            --col_widths[widest];
            --new_sum;
        }
    }

    // Place columns right-to-left so right edges align crisply and never overlap.
    int32_t rx = bx + bw - 7;
    for (size_t rev = col_count; rev > 0u; --rev) {
        const size_t c = rev - 1u;
        out.columns[c].right_x = rx;
        out.columns[c].width = col_widths[c];
        rx -= col_widths[c];
        if (c > 0u) {
            const int32_t gap = col_gap + ((c == 1u) ? primary_div_extra : 0);
            rx -= gap;
        }
    }

    out.primary_divider_x = (col_count > 1u)
        ? (out.columns[0].right_x + (col_gap + primary_div_extra) / 2)
        : -1;
    out.name_x = bx + 20;
    const int32_t first_col_left = (col_count > 0u)
        ? (out.columns[0].right_x - out.columns[0].width)
        : (bx + bw - 7);
    out.name_max_w = std::max(36, (first_col_left - name_col_gap) - out.name_x);
    return out;
}

void draw_score_popover(IRenderer& renderer,
                        const Layout& layout,
                        const sim::WorldState& world,
                        const RenderParams& params,
                        const CustomTeamColors& custom,
                        const ReplayDockState& replay_dock_state,
                        int8_t hovered_score_group) {
    const ScorePopoverLayout tbl = compute_score_popover_layout(renderer, layout, world, params, custom, replay_dock_state);
    if (tbl.card.w <= 0 || tbl.card.h <= 0 || tbl.rows.empty()) return;

    const uint8_t masked_roster = static_cast<uint8_t>(params.roster_mask & 0x0Fu);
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

    const LayoutRect& card = tbl.card;
    const int32_t bx = card.x + 6;
    const int32_t bw = card.w - 12;

    // Outer drop shadow + frosted dark esports-glass card.
    renderer.fill_rect(card.x - 1, card.y - 1, card.w + 2, card.h + 2, ColorRGBA{3, 6, 10, 195});
    renderer.fill_rect(card.x + 1, card.bottom(), card.w - 2, 3, ColorRGBA{3, 5, 8, 130});
    renderer.fill_rect(card.x, card.y, card.w, card.h, ColorRGBA{12, 17, 22, 236});
    renderer.draw_rect(card.x, card.y, card.w, card.h, ColorRGBA{165, 185, 208, 95});
    if (card.w > 4) {
        renderer.fill_rect(card.x + 1, card.y + 1, card.w - 2, 1, ColorRGBA{255, 255, 255, 34});
    }

    // Compact header strip with right-aligned live stat column labels.
    renderer.fill_rect(card.x + 1, card.y + 2, card.w - 2, tbl.header_h - 2, ColorRGBA{8, 12, 17, 156});
    const int32_t th_hdr = font_cell_height(tbl.header_font);
    const int32_t th_cell = font_cell_height(tbl.cell_font);
    const int32_t hdr_ty = card.y + 1 + (tbl.header_h - th_hdr) / 2;
    const int32_t first_col_left = (tbl.column_count > 0u)
        ? (tbl.columns[0].right_x - tbl.columns[0].width)
        : (bx + bw - 7);
    const int32_t title_max_w = std::max(36, (first_col_left - 8) - (card.x + 8));
    std::string header_title = tbl.title;
    if (tbl.fog_masked && renderer.get_text_width(header_title, tbl.header_font) > title_max_w) {
        header_title = "SCORECARD";
    }
    renderer.draw_text_squeezed(header_title, card.x + 8, hdr_ty,
                                ColorRGBA{168, 186, 206, 232}, tbl.header_font, title_max_w);

    for (size_t c = 0u; c < static_cast<size_t>(tbl.column_count); ++c) {
        const ScorePopoverColumn& col = tbl.columns[c];
        const int32_t hw = std::min(col.width, renderer.get_text_width(col.header, tbl.header_font));
        const ColorRGBA hcol = (c == 0u)
            ? ColorRGBA{218, 198, 144, 235}
            : ColorRGBA{142, 162, 184, 215};
        renderer.draw_text_squeezed(col.header, col.right_x - hw, hdr_ty, hcol, tbl.header_font, col.width);
    }
    if (tbl.primary_divider_x > card.x && tbl.primary_divider_x < card.right() - 2) {
        renderer.fill_rect(tbl.primary_divider_x, card.y + 4, 1, tbl.header_h - 6, ColorRGBA{148, 166, 186, 48});
    }
    renderer.fill_rect(card.x + 1, card.y + tbl.header_h, card.w - 2, 1, ColorRGBA{148, 166, 186, 54});

    auto draw_row_cells = [&](const ScorePopoverRow& row, int32_t row_y, int32_t row_h, bool group_local) {
        const FontSize base_font = row.is_team_total ? tbl.header_font : tbl.cell_font;
        const int32_t base_th = row.is_team_total ? th_hdr : th_cell;
        for (size_t c = 0u; c < static_cast<size_t>(tbl.column_count) && c < static_cast<size_t>(row.cell_count); ++c) {
            const ScorePopoverColumn& col = tbl.columns[c];
            const std::string& cell = row.cells[c];
            const bool use_small = row.is_team_total || (c == 0u && !row.active);
            const FontSize fnt = use_small ? tbl.header_font : base_font;
            const int32_t fth = use_small ? th_hdr : base_th;
            const int32_t cw = std::min(col.width, renderer.get_text_width(cell, fnt));
            const int32_t ty = row_y + (row_h - fth) / 2;
            const ColorRGBA col_rgba = popover_cell_color(col.kind, c, row, group_local);
            renderer.draw_text_squeezed(cell, col.right_x - cw, ty, col_rgba, fnt, col.width);
        }
    };

    size_t row_cursor = 0u;
    int32_t cy = card.y + tbl.header_h + 1 + kPopoverPadTop;
    for (uint8_t idx = 0; idx < visible_count; ++idx) {
        const VisibleGroup& vg = visible[idx];
        const Layout::ScoreGroup& g = vg.group;
        const bool group_hovered = (hovered_score_group == static_cast<int8_t>(vg.group_index));

        if (g.is_allied) {
            const size_t member_count = g.has_third() ? 3u : 2u;
            if (row_cursor + member_count + 1u > tbl.rows.size()) break;
            bool group_local = false;
            for (size_t m = 0u; m < member_count; ++m) {
                if (tbl.rows[row_cursor + m].is_highlighted) group_local = true;
            }
            const ColorRGBA col_a = team_colors::accent(g.team_a, custom);
            const ColorRGBA col_b = team_colors::accent(g.team_b, custom);
            const ColorRGBA col_c = g.has_third() ? team_colors::accent(g.team_c, custom) : col_b;
            const int32_t block_h = popover_allied_block_h(g, tbl.allied_row_h, tbl.allied_foot_h);

            const ColorRGBA box_bg = group_hovered
                ? ColorRGBA{26, 36, 48, 226}
                : ColorRGBA{16, 23, 31, 198};
            const ColorRGBA box_border = group_hovered
                ? (group_local ? ColorRGBA{255, 224, 128, 240} : ColorRGBA{198, 218, 240, 190})
                : (group_local ? with_alpha(kAmber, 125u) : ColorRGBA{140, 160, 184, 62});
            renderer.fill_rect(bx, cy, bw, block_h, box_bg);

            auto draw_allied_member = [&](const ScorePopoverRow& row, int32_t row_y, ColorRGBA accent_col) {
                if (row.is_highlighted) {
                    renderer.fill_rect(bx + 3, row_y, bw - 4, tbl.allied_row_h, ColorRGBA{240, 188, 86, 20});
                }
                renderer.fill_rect(bx + 1, row_y, 2, tbl.allied_row_h, accent_col);
                draw_team_dot(renderer, bx + 11, row_y + tbl.allied_row_h / 2, row.seat, false, custom);

                const std::string label = fit_player_label(renderer, row.label, row.is_you, tbl.name_max_w, tbl.cell_font);
                const ColorRGBA name_col = row.is_highlighted ? ColorRGBA{255, 234, 168, 255} : kTextPrimary;
                const int32_t text_y = row_y + (tbl.allied_row_h - th_cell) / 2;
                renderer.draw_text_squeezed(label, tbl.name_x, text_y, name_col, tbl.cell_font, tbl.name_max_w);
                draw_row_cells(row, row_y, tbl.allied_row_h, group_local);
            };

            int32_t row_y = cy + 1;
            draw_allied_member(tbl.rows[row_cursor++], row_y, col_a);
            row_y += tbl.allied_row_h;
            renderer.fill_rect(bx + 4, row_y, bw - 8, 1, ColorRGBA{148, 166, 186, 28});
            row_y += 1;
            draw_allied_member(tbl.rows[row_cursor++], row_y, col_b);
            row_y += tbl.allied_row_h;
            if (g.has_third()) {
                renderer.fill_rect(bx + 4, row_y, bw - 8, 1, ColorRGBA{148, 166, 186, 28});
                row_y += 1;
                draw_allied_member(tbl.rows[row_cursor++], row_y, col_c);
                row_y += tbl.allied_row_h;
            }
            renderer.fill_rect(bx + 1, row_y, bw - 2, 1, ColorRGBA{148, 166, 186, 46});
            const int32_t foot_y = row_y + 1;

            // Combined team subtotal strip (score + summed live stats).
            const ScorePopoverRow& team_row = tbl.rows[row_cursor++];
            renderer.fill_rect(bx + 1, foot_y, bw - 2, tbl.allied_foot_h, ColorRGBA{9, 13, 19, 212});
            const int32_t tick_y = foot_y + (tbl.allied_foot_h - 3) / 2;
            if (g.has_third()) {
                renderer.fill_rect(bx + 6, tick_y, 3, 3, col_a);
                renderer.fill_rect(bx + 9, tick_y, 3, 3, col_b);
                renderer.fill_rect(bx + 12, tick_y, 3, 3, col_c);
            } else {
                renderer.fill_rect(bx + 7, tick_y, 4, 3, col_a);
                renderer.fill_rect(bx + 11, tick_y, 4, 3, col_b);
            }
            const int32_t foot_ty = foot_y + (tbl.allied_foot_h - th_hdr) / 2;
            const ColorRGBA team_lbl_col = group_local
                ? ColorRGBA{236, 198, 112, 238}
                : ColorRGBA{164, 182, 202, 225};
            renderer.draw_text(team_row.label, tbl.name_x, foot_ty, team_lbl_col, tbl.header_font);
            draw_row_cells(team_row, foot_y, tbl.allied_foot_h, group_local);

            if (tbl.primary_divider_x > bx + 2 && tbl.primary_divider_x < bx + bw - 2) {
                renderer.fill_rect(tbl.primary_divider_x, cy + 2, 1, block_h - 4, ColorRGBA{148, 166, 186, 26});
            }
            renderer.draw_rect(bx, cy, bw, block_h, box_border);
            cy += block_h;
        } else {
            if (row_cursor >= tbl.rows.size()) break;
            const ScorePopoverRow& row = tbl.rows[row_cursor++];
            const uint8_t t = row.seat;
            const bool active = row.active;
            const bool is_hi = row.is_highlighted;
            const ColorRGBA col_t = team_colors::accent(t, custom);

            if (group_hovered) {
                renderer.fill_rect(bx, cy, bw, tbl.solo_row_h, ColorRGBA{26, 36, 48, 224});
            } else {
                renderer.fill_rect(bx, cy, bw, tbl.solo_row_h,
                                   ColorRGBA{16, 22, 30, active ? uint8_t{172} : uint8_t{120}});
                if (is_hi && active) {
                    renderer.fill_rect(bx + 3, cy + 1, bw - 4, tbl.solo_row_h - 2,
                                       ColorRGBA{col_t.r, col_t.g, col_t.b, 26});
                }
            }

            const ColorRGBA stripe_col = active ? col_t : ColorRGBA{80, 90, 104, 130};
            renderer.fill_rect(bx + 1, cy + 1, 2, tbl.solo_row_h - 2, stripe_col);
            draw_team_dot(renderer, bx + 11, cy + tbl.solo_row_h / 2, t, !active, custom);

            const std::string label = fit_player_label(renderer, row.label, row.is_you, tbl.name_max_w, tbl.cell_font);
            const ColorRGBA name_col = !active
                ? ColorRGBA{128, 140, 154, 185}
                : (is_hi ? ColorRGBA{255, 234, 168, 255} : kTextPrimary);
            const int32_t text_y = cy + (tbl.solo_row_h - th_cell) / 2;
            renderer.draw_text_squeezed(label, tbl.name_x, text_y, name_col, tbl.cell_font, tbl.name_max_w);
            draw_row_cells(row, cy, tbl.solo_row_h, is_hi);

            if (tbl.primary_divider_x > bx + 2 && tbl.primary_divider_x < bx + bw - 2) {
                renderer.fill_rect(tbl.primary_divider_x, cy + 3, 1, tbl.solo_row_h - 6, ColorRGBA{148, 166, 186, 26});
            }
            const ColorRGBA row_border = group_hovered
                ? (is_hi ? ColorRGBA{255, 224, 128, 240} : ColorRGBA{196, 216, 238, 180})
                : (is_hi ? with_alpha(kAmber, 128u) : ColorRGBA{140, 158, 178, active ? uint8_t{48} : uint8_t{26}});
            renderer.draw_rect(bx, cy, bw, tbl.solo_row_h, row_border);
            cy += tbl.solo_row_h;
        }

        if (idx + 1u < visible_count) {
            cy += tbl.group_gap;
        }
    }
}

}  // namespace ants::app::hud_3d
