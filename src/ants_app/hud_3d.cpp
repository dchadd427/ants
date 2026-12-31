#include "ants_app/hud_3d.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>

namespace ants::app::hud_3d {

bool classic_hud_env_override() noexcept {
    const char* raw = std::getenv("ANTS_CLASSIC_HUD");
    if (raw == nullptr || raw[0] == '\0') return false;
    std::string lower;
    for (const char* p = raw; *p != '\0' && lower.size() < 16; ++p) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off") return false;
    return true;
}

std::string format_map_name(const std::string& path_or_name) {
    if (path_or_name.empty()) return "ANTS";
    const size_t slash = path_or_name.find_last_of("/\\");
    std::string stem = (slash == std::string::npos) ? path_or_name : path_or_name.substr(slash + 1);
    if (stem.size() >= 4) {
        std::string ext = stem.substr(stem.size() - 4);
        for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (ext == ".lvl") stem.resize(stem.size() - 4);
    }
    std::string out;
    out.reserve(stem.size());
    for (char ch : stem) {
        if (ch == '_' || ch == '-') {
            out.push_back(' ');
        } else if (ch >= 32 && ch <= 126) {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        }
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.empty()) return "ANTS";
    if (out.size() > 18) out.resize(18);
    return out;
}

LayoutRect Layout::fit_radar_rect(const LayoutRect& well, int32_t map_w, int32_t map_h) noexcept {
    if (well.w <= 0 || well.h <= 0) return well;
    if (map_w <= 0 || map_h <= 0 || map_w == map_h) return well;
    if (map_w > map_h) {
        const int32_t rh = std::clamp(
            static_cast<int32_t>((static_cast<int64_t>(well.w) * map_h + map_w / 2) / map_w),
            1, well.h);
        return LayoutRect{well.x, well.y + (well.h - rh) / 2, well.w, rh};
    }
    const int32_t rw = std::clamp(
        static_cast<int32_t>((static_cast<int64_t>(well.h) * map_w + map_h / 2) / map_h),
        1, well.w);
    return LayoutRect{well.x + (well.w - rw) / 2, well.y, rw, well.h};
}

void Layout::compute_top_bar(const std::array<uint8_t, 4>* alliances,
                             uint8_t roster_mask,
                             uint8_t dropped_mask,
                             const std::array<uint8_t, 4>* alliance_masks) noexcept {
    const int32_t W = std::max(canvas.w, ScreenLayout::kClassicWidth);
    constexpr int32_t kTopRightMargin = 6;  // clears the 5px top/right edge-scroll inner strips while staying ultra-compact
    const bool compact = (W < 760);

    // Group seats 0..3: mutually allied active seats (2 or 3) combine into ONE multi-color pill;
    // solo active seats and inactive/dropped seats each get a single-seat pill.
    auto seat_active = [roster_mask, dropped_mask](uint8_t seat) noexcept -> bool {
        const bool exists = ((roster_mask >> seat) & 1u) != 0;
        const bool dropped = ((dropped_mask >> seat) & 1u) != 0;
        return exists && !dropped;
    };
    auto seats_allied = [alliances, alliance_masks](uint8_t a, uint8_t b) noexcept -> bool {
        if (a >= 4u || b >= 4u || a == b) return false;
        if (alliance_masks != nullptr && ((*alliance_masks)[a] != 0u || (*alliance_masks)[b] != 0u)) {
            return (((*alliance_masks)[a] >> b) & 1u) != 0u && (((*alliance_masks)[b] >> a) & 1u) != 0u;
        }
        return alliances != nullptr && (*alliances)[a] == b && (*alliances)[b] == a;
    };

    std::array<bool, 4> consumed{false, false, false, false};
    score_group_count = 0u;
    score_groups.fill(ScoreGroup{0u, 255u, false, false, 255u});
    for (uint8_t t = 0; t < 4u; ++t) {
        if (consumed[t]) continue;
        const bool active_t = seat_active(t);
        uint8_t ally_b = 255u;
        uint8_t ally_c = 255u;
        if (active_t) {
            for (uint8_t cand = static_cast<uint8_t>(t + 1u); cand < 4u; ++cand) {
                if (!consumed[cand] && seat_active(cand) && seats_allied(t, cand)) {
                    if (ally_b == 255u) ally_b = cand;
                    else if (ally_c == 255u) ally_c = cand;
                }
            }
        }
        if (ally_b < 4u) {
            score_groups[score_group_count++] = ScoreGroup{t, ally_b, true, true, ally_c};
            consumed[t] = true;
            consumed[ally_b] = true;
            if (ally_c < 4u) consumed[ally_c] = true;
        } else {
            score_groups[score_group_count++] = ScoreGroup{t, 255u, false, active_t, 255u};
            consumed[t] = true;
        }
    }

    // 1. Unified Top-Right League-of-Legends-style compact widget:
    //    [Grouped/Solo Team Score Pills] | [Live Timer] | [Procedural Gear Button]
    //    Top-left and top-center stay 100% open & unobstructed (NO map name, Allies, Help, or Quit buttons).
    constexpr int32_t kTopH = 24;
    constexpr int32_t kPillH = 18;
    constexpr int32_t kPillGap = 3;
    constexpr int32_t kDivSpan = 9;   // 4px + 1px divider + 4px
    constexpr int32_t kGearW = 22;
    constexpr int32_t kGearH = 20;
    const int32_t solo_pill_w = compact ? 40 : 46;
    const int32_t allied_pill_w = compact ? 56 : 64;
    const int32_t trio_pill_w = compact ? 66 : 74;
    const int32_t timer_w = compact ? 36 : 38;

    auto pill_width = [&](const ScoreGroup& g) noexcept -> int32_t {
        if (!g.is_allied) return solo_pill_w;
        return g.has_third() ? trio_pill_w : allied_pill_w;
    };

    int32_t pills_total_w = 0;
    for (uint8_t i = 0; i < score_group_count; ++i) {
        pills_total_w += pill_width(score_groups[i]);
        if (i + 1u < score_group_count) pills_total_w += kPillGap;
    }
    const int32_t bar_w = 5 + pills_total_w + kDivSpan + timer_w + kDivSpan + kGearW + 2;
    top_bar = LayoutRect{W - kTopRightMargin - bar_w, kTopRightMargin, bar_w, kTopH};

    score_pills.fill(LayoutRect{});
    team_pills.fill(LayoutRect{});
    int32_t cx = top_bar.x + 5;
    const int32_t pill_y = top_bar.y + (kTopH - kPillH) / 2;
    for (uint8_t i = 0; i < score_group_count; ++i) {
        const ScoreGroup& g = score_groups[i];
        const int32_t pw = pill_width(g);
        const LayoutRect pr{cx, pill_y, pw, kPillH};
        score_pills[i] = pr;
        if (g.team_a < 4u) team_pills[g.team_a] = pr;
        if (g.is_allied && g.team_b < 4u) team_pills[g.team_b] = pr;
        if (g.is_allied && g.team_c < 4u) team_pills[g.team_c] = pr;
        cx += pw + (i + 1u < score_group_count ? kPillGap : 0);
    }
    cx += kDivSpan;
    timer_rect = LayoutRect{cx, top_bar.y + 2, timer_w, kTopH - 4};
    cx += timer_w + kDivSpan;
    btn_options = LayoutRect{cx, top_bar.y + (kTopH - kGearH) / 2, kGearW, kGearH};
}

LayoutRect Layout::scores_strip_rect() const noexcept {
    if (score_group_count == 0u) return LayoutRect{};
    const int32_t x0 = score_pills[0].x;
    const int32_t x1 = score_pills[score_group_count - 1u].right();
    if (x1 <= x0 || top_bar.h <= 0) return LayoutRect{};
    return LayoutRect{x0, top_bar.y, x1 - x0, top_bar.h};
}

Layout Layout::compute(const ScreenLayout& screen,
                       int32_t map_w,
                       int32_t map_h,
                       bool chat_writable,
                       bool chat_input_open,
                       bool selection_visible,
                       bool hatch_visible,
                       bool replay_dock_visible,
                       const std::array<uint8_t, 4>* alliances,
                       uint8_t roster_mask,
                       uint8_t dropped_mask,
                       const std::array<uint8_t, 4>* alliance_masks,
                       bool replay_dock_has_fog,
                       bool touch_ui) noexcept {
    Layout out;
    const int32_t W = std::max(screen.width, ScreenLayout::kClassicWidth);
    const int32_t H = std::max(screen.height, ScreenLayout::kClassicHeight);
    out.canvas = LayoutRect{0, 0, W, H};

    constexpr int32_t kMargin = 12;
    constexpr int32_t kBottomMargin = 16;   // clears both 12px edge-scroll band and 13px bottom-right FPS/version strip
    const bool compact = (W < 760);

    // 1. Unified Top-Right League-of-Legends-style compact widget:
    out.compute_top_bar(alliances, roster_mask, dropped_mask, alliance_masks);

    // 1b. Ultra-compact Top-Right Carrying Food Badge & Power-Up Class Badge (6 px below top_bar; purely informational).
    constexpr int32_t kCarryH = 34;
    constexpr int32_t kCarrySingleW = 36;
    constexpr int32_t kCarryGroupW = 70;
    const int32_t carry_y = out.top_bar.bottom() + 6;
    out.carry_badge_single = LayoutRect{out.top_bar.right() - kCarrySingleW, carry_y, kCarrySingleW, kCarryH};
    out.carry_icon_single = LayoutRect{out.carry_badge_single.x + 3, out.carry_badge_single.y + 3, 30, 28};
    out.carry_badge_group = LayoutRect{out.top_bar.right() - kCarryGroupW, carry_y, kCarryGroupW, kCarryH};
    out.carry_icon_group = LayoutRect{out.carry_badge_group.x + 4, out.carry_badge_group.y + 3, 28, 28};

    out.powerup_badge_single = out.carry_badge_single;
    out.powerup_icon_single = out.carry_icon_single;
    out.powerup_badge_group = out.carry_badge_group;
    out.powerup_icon_group = out.carry_icon_group;

    // 2. Bottom-Right Framed Tactical Minimap (crisp & compact; NO +/- zoom buttons!)
    constexpr int32_t kFramePad = 5;
    constexpr int32_t kHeaderH = 14;
    const int32_t well_w = compact ? 114 : 136;
    const int32_t well_h = compact ? 88 : 104;
    const int32_t frame_w = well_w + kFramePad * 2;
    const int32_t frame_h = kHeaderH + well_h + kFramePad * 2;
    out.minimap_frame = LayoutRect{W - kMargin - frame_w, H - kBottomMargin - frame_h, frame_w, frame_h};
    out.minimap_header = LayoutRect{out.minimap_frame.x + 1, out.minimap_frame.y + 1, frame_w - 2, kHeaderH};
    out.minimap_well = LayoutRect{out.minimap_frame.x + kFramePad, out.minimap_frame.y + kHeaderH + kFramePad, well_w, well_h};
    out.minimap_radar = fit_radar_rect(out.minimap_well, map_w, map_h);

    // 3. Bottom-Left Auto-Hiding Translucent Chat Feed + Toggleable LoL-style [All]/[Team] + Input Bar
    const bool show_input = chat_writable && chat_input_open;
    const int32_t chat_w = compact ? 196 : 260;
    const int32_t feed_h = compact ? 50 : 60;
    const int32_t controls_h = show_input ? 22 : 0;
    const int32_t chat_h = 6 + feed_h + (show_input ? (4 + controls_h) : 0) + 5;
    out.chat_panel = LayoutRect{kMargin, H - kBottomMargin - chat_h, chat_w, chat_h};
    out.chat_feed = LayoutRect{out.chat_panel.x + 6, out.chat_panel.y + 5, chat_w - 12, feed_h};
    if (show_input) {
        const int32_t row_y = out.chat_feed.bottom() + 5;
        const int32_t w_all = compact ? 26 : 30;
        const int32_t w_team = compact ? 34 : 40;
        out.btn_chat_all = LayoutRect{out.chat_panel.x + 6, row_y, w_all, 20};
        out.btn_chat_team = LayoutRect{out.btn_chat_all.right() + 3, row_y, w_team, 20};
        const int32_t input_x = out.btn_chat_team.right() + 5;
        const int32_t input_w = std::max(40, out.chat_panel.right() - 6 - input_x);
        out.chat_input = LayoutRect{input_x, row_y, input_w, 20};
    }
    const int32_t chip_w = (chat_writable && !touch_ui) ? 82 : 48;
    constexpr int32_t kChipH = 20;
    out.chat_chip = LayoutRect{kMargin, H - kBottomMargin - kChipH, chip_w, kChipH};

    // 4. Bottom-Center Unified 3D Replay & Live Spectate Control Dock (shown only in Replay / Live Spectate mode).
    //    Fits seamlessly between Bottom-Left Chat and Bottom-Right Minimap with zero overlap at all aspect ratios.
    if (replay_dock_visible) {
        const int32_t kDockH = replay_dock_has_fog ? 116 : 100;
        const int32_t dock_y = H - kBottomMargin - kDockH;
        if (!compact) {
            // Keep read-only spectate chat compact so the centered dock has generous room without shifting on chat fade.
            if (!chat_writable && out.chat_panel.w > 192) {
                out.chat_panel.w = 192;
                out.chat_feed.w = 192 - 12;
            }
            const int32_t left_bound = out.chat_panel.right() + 8;
            const int32_t right_bound = out.minimap_frame.x - 8;
            const int32_t corridor_w = std::max(280, right_bound - left_bound);
            const int32_t pref_w = std::clamp(W - 420, 480, 620);
            const int32_t dock_w = std::min(pref_w, corridor_w);
            int32_t dock_x = (W - dock_w) / 2;
            if (dock_x < left_bound || dock_x + dock_w > right_bound) {
                dock_x = left_bound + std::max(0, (corridor_w - dock_w) / 2);
            }
            out.replay_dock = LayoutRect{dock_x, dock_y, dock_w, kDockH};
        } else {
            // Narrow 4:3 screens (e.g. 640x480): place dock flush bottom-left beside minimap and stack chat cleanly above it.
            const int32_t dock_w = std::max(260, out.minimap_frame.x - 8 - kMargin);
            out.replay_dock = LayoutRect{kMargin, dock_y, dock_w, kDockH};
            const int32_t old_chat_y = out.chat_panel.y;
            out.chat_panel.y = out.replay_dock.y - 6 - out.chat_panel.h;
            out.chat_feed.y += (out.chat_panel.y - old_chat_y);
            out.chat_chip.y = out.replay_dock.y - 6 - out.chat_chip.h;
        }
    }

    // 5. Bottom-Center Anthill Card (+ Hatch Button for active own-anthill; read-only colony egg card in Spectator/Replay).
    //    NEVER shown for selected ants so bottom-center battlefield stays 100% open.
    //    When the Replay/Spectate dock is visible, stacks cleanly 8 px above the dock with zero overlap.
    if (selection_visible) {
        const int32_t card_w = compact ? 192 : 228;
        const int32_t card_h = 54;
        const int32_t hatch_w = hatch_visible ? 64 : 0;
        const int32_t hatch_gap = hatch_visible ? 6 : 0;
        const int32_t group_w = card_w + hatch_gap + hatch_w + (hatch_visible ? 2 * (hatch_gap + 84) : 0);

        const int32_t min_x = out.chat_panel.right() + 8;
        const int32_t max_x = out.minimap_frame.x - 8 - group_w;
        int32_t gx = replay_dock_visible
            ? (out.replay_dock.x + (out.replay_dock.w - group_w) / 2)
            : ((W - group_w) / 2);
        int32_t gy = replay_dock_visible
            ? (out.replay_dock.y - 8 - card_h)
            : (H - kBottomMargin - card_h);
        if (max_x >= min_x) {
            gx = std::clamp(gx, min_x, max_x);
        } else {
            gx = std::clamp(gx, kMargin, std::max(kMargin, W - kMargin - group_w));
            if (!replay_dock_visible) {
                // Narrow/mobile viewports where chat + anthill card + minimap cannot share one row:
                // center horizontally and lift cleanly above the bottom HUD row so controls never overlap.
                const int32_t clear_top = std::min(out.chat_panel.y, out.minimap_frame.y) - 8 - card_h;
                gy = std::max(out.top_bar.bottom() + 8, clear_top);
            }
        }
        out.selection_card = LayoutRect{gx, gy, card_w, card_h};
        if (hatch_visible) {
            out.btn_hatch = LayoutRect{out.selection_card.right() + hatch_gap, gy, hatch_w, card_h};
            out.btn_rally = {out.btn_hatch.right() + hatch_gap, gy, 84, card_h};
            out.btn_queue = {out.btn_rally.right() + hatch_gap, gy, 84, card_h};
        }
    }

    return out;
}

bool Layout::shields_point(int32_t x,
                           int32_t y,
                           bool chat_visible,
                           bool selection_visible,
                           bool hatch_visible,
                           bool chat_auto_hidden,
                           bool replay_dock_visible,
                           bool chat_chip_enabled) const noexcept {
    if (top_bar.contains(x, y)) return true;
    if (chat_visible) {
        if (!chat_auto_hidden && chat_panel.contains(x, y)) return true;
        if (chat_auto_hidden && chat_chip_enabled && chat_chip.contains(x, y)) return true;
    }
    if (selection_visible && selection_card.contains(x, y)) return true;
    if (selection_visible && hatch_visible && (btn_hatch.contains(x, y) || btn_rally.contains(x, y) || btn_queue.contains(x, y))) return true;
    if (replay_dock_visible && replay_dock.contains(x, y)) return true;
    if (minimap_frame.contains(x, y)) return true;
    return false;
}

// =========================================================================
// Hud3D Controller
// =========================================================================

void Hud3D::reset_match_state() noexcept {
    selection_visible_ = false;
    hatch_visible_ = false;
    view_only_ = false;
    inspected_base_team_id_ = -1;
    chat_input_open_ = false;
    chat_target_team_ = false;
    chat_target_explicit_ = false;
    chat_hovered_ = false;
    chip_hovered_ = false;
    scores_hovered_ = false;
    score_tab_held_ = false;
    score_touch_open_ = false;
    hovered_score_group_ = -1;
    chat_activity_initialized_ = false;
    chat_wake_pending_ = false;
    hovered_ = Control::None;
    pressed_ = Control::None;
    score_alliances_.fill(255u);
    score_roster_mask_ = 0x0Fu;
    score_dropped_mask_ = 0u;
    hatch_flash_until_ms_ = 0;
    chat_last_activity_ms_ = 0;
    chat_last_newest_ms_ = 0;
    last_now_ms_ = 0;
    chat_last_item_count_ = 0;
    chat_alpha_ = 1.0f;
    replay_dock_state_ = ReplayDockState{};
    replay_dock_.reset();
}

void Hud3D::recompute_chat_alpha(uint32_t now_ms) noexcept {
    if (chat_input_open_) {
        chat_alpha_ = 1.0f;
        return;
    }
    const uint32_t idle_ms = (now_ms >= chat_last_activity_ms_) ? (now_ms - chat_last_activity_ms_) : 0u;
    if (idle_ms <= kChatHideDelayMs) {
        chat_alpha_ = 1.0f;
    } else if (idle_ms < kChatHideDelayMs + kChatFadeDurationMs) {
        const float t = static_cast<float>(idle_ms - kChatHideDelayMs) / static_cast<float>(kChatFadeDurationMs);
        chat_alpha_ = std::clamp(1.0f - t, 0.0f, 1.0f);
    } else {
        chat_alpha_ = 0.0f;
    }
}

void Hud3D::open_chat_input(uint32_t now_ms, bool force_all, bool is_on_team) noexcept {
    last_now_ms_ = now_ms;
    chat_input_open_ = true;
    chat_target_explicit_ = true;
    chat_target_team_ = force_all ? false : is_on_team;
    chat_wake_pending_ = false;
    score_tab_held_ = false;
    score_touch_open_ = false;
    chat_alpha_ = 1.0f;
}

void Hud3D::close_chat_input(uint32_t now_ms) noexcept {
    last_now_ms_ = now_ms;
    chat_input_open_ = false;
    chat_hovered_ = false;
    chip_hovered_ = false;
    chat_wake_pending_ = false;
    if (pressed_ == Control::ChatAll || pressed_ == Control::ChatTeam) {
        pressed_ = Control::None;
    }
    if (!chat_activity_initialized_) {
        chat_alpha_ = 0.0f;
        return;
    }
    recompute_chat_alpha(now_ms);
}

void Hud3D::note_chat_activity(uint32_t now_ms) noexcept {
    last_now_ms_ = now_ms;
    chat_last_activity_ms_ = now_ms;
    chat_activity_initialized_ = true;
    chat_wake_pending_ = false;
    chat_alpha_ = 1.0f;
}

void Hud3D::sync_chat_activity(uint32_t now_ms,
                               size_t item_count,
                               uint32_t newest_posted_ms,
                               bool has_input) noexcept {
    last_now_ms_ = now_ms;

    if (!chat_activity_initialized_) {
        chat_activity_initialized_ = true;
        chat_last_item_count_ = item_count;
        chat_last_newest_ms_ = newest_posted_ms;
        chat_last_activity_ms_ = (item_count > 0) ? newest_posted_ms : now_ms;
    }

    if (item_count > chat_last_item_count_ ||
        (item_count > 0 && newest_posted_ms != chat_last_newest_ms_)) {
        chat_last_item_count_ = item_count;
        chat_last_newest_ms_ = newest_posted_ms;
        const uint32_t event_ms = (now_ms >= newest_posted_ms) ? newest_posted_ms : now_ms;
        if (event_ms >= chat_last_activity_ms_ || now_ms < chat_last_activity_ms_) {
            chat_last_activity_ms_ = event_ms;
        }
    } else if (item_count < chat_last_item_count_) {
        chat_last_item_count_ = item_count;
        chat_last_newest_ms_ = newest_posted_ms;
    }

    if (item_count > 0 && now_ms >= newest_posted_ms &&
        (now_ms - newest_posted_ms) <= kChatHideDelayMs) {
        if (newest_posted_ms > chat_last_activity_ms_ || now_ms < chat_last_activity_ms_) {
            chat_last_activity_ms_ = newest_posted_ms;
        }
    }

    if (chat_input_open_ || has_input) {
        chat_alpha_ = 1.0f;
        chat_wake_pending_ = false;
        return;
    }

    if (chat_hovered_ || chat_wake_pending_) {
        chat_last_activity_ms_ = now_ms;
        chat_wake_pending_ = false;
    }

    recompute_chat_alpha(now_ms);
}

void Hud3D::set_map_name(std::string name) {
    map_name_ = format_map_name(name);
}

void Hud3D::sync_layout_only(const ScreenLayout& screen,
                             int32_t map_w,
                             int32_t map_h,
                             uint8_t local_team,
                             bool chat_writable,
                             bool has_chat_entries,
                             bool has_selected_ants,
                             int32_t selected_base_team_id,
                             uint8_t roster_mask,
                             bool view_only) noexcept {
    (void)has_selected_ants;
    local_team_ = local_team;
    view_only_ = view_only;
    score_roster_mask_ = static_cast<uint8_t>(roster_mask & 0x0Fu);
    const bool own_hill = !view_only && !replay_dock_state_.visible &&
                          (selected_base_team_id >= 0 && selected_base_team_id == static_cast<int32_t>(local_team));
    const bool spectate_hill = view_only &&
                               (selected_base_team_id >= 0 && selected_base_team_id < 4);
    selection_visible_ = own_hill || spectate_hill;
    hatch_visible_ = own_hill;
    inspected_base_team_id_ = selection_visible_ ? selected_base_team_id : -1;
    if (!chat_writable) chat_input_open_ = false;
    chat_visible_ = chat_writable || has_chat_entries;
    const bool dock_fog = replay_dock_state_.show_vision_controls();
    layout_ = Layout::compute(screen, map_w, map_h, chat_writable, chat_input_open_,
                              selection_visible_, hatch_visible_, replay_dock_state_.visible,
                              &score_alliances_, score_roster_mask_, score_dropped_mask_,
                              &score_alliance_masks_, dock_fog, touch_ui_);
    if (hovered_score_group_ >= static_cast<int8_t>(layout_.score_group_count)) {
        hovered_score_group_ = -1;
    }
    if (replay_dock_state_.visible) {
        replay_dock_.set_bounds(layout_.replay_dock, replay_dock_state_.roster_mask,
                                replay_dock_state_.is_live, dock_fog);
    }
}

void Hud3D::sync_world(const ScreenLayout& screen,
                       const sim::WorldState& world,
                       uint8_t local_team,
                       uint32_t selected_ant_id,
                       const std::vector<uint32_t>& selected_ant_ids,
                       int32_t selected_base_team_id,
                       bool chat_writable,
                       bool has_chat_entries,
                       int32_t map_w,
                       int32_t map_h,
                       uint8_t roster_mask,
                       bool view_only) noexcept {
    (void)selected_ant_id;
    (void)selected_ant_ids;
    local_team_ = local_team;
    view_only_ = view_only;
    score_alliances_ = world.player_alliances;
    score_alliance_masks_ = world.player_alliance_masks;
    score_roster_mask_ = static_cast<uint8_t>(roster_mask & 0x0Fu);
    score_dropped_mask_ = world.dropped_mask;

    const bool own_hill = !view_only && !replay_dock_state_.visible &&
                          (selected_base_team_id >= 0 && selected_base_team_id == static_cast<int32_t>(local_team));
    const bool spectate_hill = view_only &&
                               (selected_base_team_id >= 0 && selected_base_team_id < 4);
    selection_visible_ = own_hill || spectate_hill;
    hatch_visible_ = own_hill;
    inspected_base_team_id_ = selection_visible_ ? selected_base_team_id : -1;
    if (!chat_writable) chat_input_open_ = false;
    chat_visible_ = chat_writable || has_chat_entries;

    if (replay_dock_state_.visible && world.fog_of_war_enabled) {
        replay_dock_state_.fog_of_war_enabled = true;
    }
    const bool dock_fog = replay_dock_state_.show_vision_controls();
    const int32_t mw = map_w > 0 ? map_w : static_cast<int32_t>(world.width);
    const int32_t mh = map_h > 0 ? map_h : static_cast<int32_t>(world.height);
    layout_ = Layout::compute(screen, mw, mh, chat_writable, chat_input_open_,
                              selection_visible_, hatch_visible_, replay_dock_state_.visible,
                              &score_alliances_, score_roster_mask_, score_dropped_mask_,
                              &score_alliance_masks_, dock_fog, touch_ui_);
    if (hovered_score_group_ >= static_cast<int8_t>(layout_.score_group_count)) {
        hovered_score_group_ = -1;
    }
    if (replay_dock_state_.visible) {
        replay_dock_.set_bounds(layout_.replay_dock, replay_dock_state_.roster_mask,
                                replay_dock_state_.is_live, dock_fog);
    }
}

void Hud3D::set_replay_dock_state(const ReplayDockState& state) noexcept {
    const bool visibility_changed = (replay_dock_state_.visible != state.visible);
    const bool fog_changed = (replay_dock_state_.show_vision_controls() != state.show_vision_controls());
    replay_dock_state_ = state;
    const bool dock_fog = replay_dock_state_.show_vision_controls();
    if (!state.visible) {
        replay_dock_.reset();
    } else if (layout_.replay_dock.w > 0 && layout_.replay_dock.h > 0 && !visibility_changed && !fog_changed) {
        replay_dock_.set_bounds(layout_.replay_dock, state.roster_mask, state.is_live, dock_fog);
    }
    if ((visibility_changed || (state.visible && fog_changed)) && layout_.canvas.w > 0 && layout_.canvas.h > 0) {
        const ScreenLayout screen = ScreenLayout::full_bleed_size(layout_.canvas.w, layout_.canvas.h);
        layout_ = Layout::compute(screen, 0, 0, chat_visible_ && !state.visible, chat_input_open_,
                                  selection_visible_, hatch_visible_, state.visible,
                                  &score_alliances_, score_roster_mask_, score_dropped_mask_,
                                  &score_alliance_masks_, dock_fog, touch_ui_);
        if (state.visible) {
            replay_dock_.set_bounds(layout_.replay_dock, state.roster_mask, state.is_live, dock_fog);
        }
    }
}

bool Hud3D::handle_replay_mouse_down(int32_t x, int32_t y, uint8_t button, ReplayDockCommand& out_cmd) noexcept {
    if (!replay_dock_state_.visible) {
        out_cmd = ReplayDockCommand{};
        return false;
    }
    if (replay_dock_.handle_mouse_down(x, y, button, replay_dock_state_, out_cmd)) {
        score_touch_open_ = false;
        return true;
    }
    return false;
}

bool Hud3D::handle_replay_mouse_up(int32_t x, int32_t y, uint8_t button, ReplayDockCommand& out_cmd) noexcept {
    if (!replay_dock_state_.visible && !replay_dock_.is_captured()) {
        out_cmd = ReplayDockCommand{};
        return false;
    }
    return replay_dock_.handle_mouse_up(x, y, button, replay_dock_state_, out_cmd);
}

bool Hud3D::handle_replay_mouse_motion(int32_t x, int32_t y, ReplayDockCommand& out_cmd) noexcept {
    if (!replay_dock_state_.visible && !replay_dock_.is_captured()) {
        out_cmd = ReplayDockCommand{};
        return false;
    }
    return replay_dock_.handle_mouse_motion(x, y, replay_dock_state_, out_cmd);
}

LayoutRect Hud3D::minimap_rect_for_map(const ScreenLayout& screen, int32_t map_w, int32_t map_h) const noexcept {
    if (layout_.canvas.w == screen.width && layout_.canvas.h == screen.height && layout_.minimap_well.w > 0) {
        return Layout::fit_radar_rect(layout_.minimap_well, map_w, map_h);
    }
    const Layout tmp = Layout::compute(screen, map_w, map_h, chat_visible_, chat_input_open_,
                                       selection_visible_, hatch_visible_, replay_dock_state_.visible,
                                       &score_alliances_, score_roster_mask_, score_dropped_mask_,
                                       &score_alliance_masks_, replay_dock_state_.show_vision_controls(), touch_ui_);
    return tmp.minimap_radar;
}

bool Hud3D::shields_edge_scroll(int32_t x, int32_t y) const noexcept {
    if (!shields_point(x, y)) return false;
    if (layout_.top_bar.contains(x, y) && !layout_.btn_options.contains(x, y)) return false;
    return true;
}

bool Hud3D::is_any_button_pressed() const noexcept {
    return pressed_ != Control::None || replay_dock_.is_captured();
}

void Hud3D::cancel_press() noexcept {
    pressed_ = Control::None;
    scores_hovered_ = false;
    score_touch_open_ = false;
    hovered_score_group_ = -1;
    replay_dock_.cancel_press();
}

void Hud3D::clear_hover() noexcept {
    hovered_ = Control::None;
    chat_hovered_ = false;
    chip_hovered_ = false;
    scores_hovered_ = false;
    score_tab_held_ = false;
    score_touch_open_ = false;
    hovered_score_group_ = -1;
}

LayoutRect Hud3D::control_rect(Control ctrl) const noexcept {
    switch (ctrl) {
        case Control::Options:     return layout_.btn_options;
        case Control::ChatAll:     return chat_input_open_ ? layout_.btn_chat_all : LayoutRect{};
        case Control::ChatTeam:    return chat_input_open_ ? layout_.btn_chat_team : LayoutRect{};
        case Control::Hatch:       return hatch_visible_ ? layout_.btn_hatch : LayoutRect{};
        case Control::ScoresStrip: return (layout_.score_group_count > 0u) ? layout_.scores_strip_rect() : LayoutRect{};
        case Control::None:        return LayoutRect{};
    }
    return LayoutRect{};
}

Hud3D::Control Hud3D::hit_control(int32_t x, int32_t y, bool chat_writable, bool is_on_team) const noexcept {
    if (layout_.btn_options.contains(x, y)) return Control::Options;
    if (chat_writable && chat_input_open_) {
        if (layout_.btn_chat_all.contains(x, y)) return Control::ChatAll;
        if (is_on_team && layout_.btn_chat_team.contains(x, y)) return Control::ChatTeam;
    }
    if (selection_visible_ && hatch_visible_ && layout_.btn_hatch.contains(x, y)) return Control::Hatch;
    return Control::None;
}

Action Hud3D::handle_mouse_down(int32_t x,
                                int32_t y,
                                uint8_t button,
                                bool chat_writable,
                                bool is_on_team,
                                uint32_t eggs_now,
                                uint32_t now_ms,
                                bool from_touch) noexcept {
    last_now_ms_ = now_ms;

    const bool on_score_strip = (layout_.score_group_count > 0u) && layout_.scores_strip_rect().contains(x, y);
    if (score_touch_open_ && (!from_touch || button != SDL_BUTTON_LEFT || !on_score_strip)) {
        score_touch_open_ = false;
    }

    // Right click: minimap radar issues move/special orders; any other floating widget shields the battlefield.
    if (button == SDL_BUTTON_RIGHT) {
        if (layout_.minimap_radar.contains(x, y)) return Action::RightClickRadar;
        return shields_point(x, y) ? Action::Consumed : Action::None;
    }

    if (button != SDL_BUTTON_LEFT) {
        return shields_point(x, y) ? Action::Consumed : Action::None;
    }

    // Clicking the compact corner chat chip while auto-hidden opens chat input immediately
    // (suppressed when Virtual Gamepad is active so the left thumbstick never intercepts it).
    if (chat_chip_visible() && layout_.chat_chip.contains(x, y)) {
        chip_hovered_ = false;
        if (chat_writable) {
            open_chat_input(now_ms, false, is_on_team);
            return Action::OpenChatInput;
        }
        note_chat_activity(now_ms);
        return Action::Consumed;
    }

    const Control hit = hit_control(x, y, chat_writable, is_on_team);
    if (hit != Control::None) {
        if (hit == Control::Hatch && eggs_now == 0) {
            return Action::Consumed;
        }
        pressed_ = hit;
        if (hit == Control::Hatch) hatch_flash_until_ms_ = now_ms + 125u;
        return Action::Consumed;
    }

    // Deliberate touch tap on the top-right score strip toggles the live scorecard on mobile.
    // Desktop/web mouse clicks never open the scorecard (Tab-only on keyboard & mouse).
    if (from_touch && on_score_strip) {
        pressed_ = Control::ScoresStrip;
        return Action::Consumed;
    }

    if (layout_.minimap_radar.contains(x, y)) {
        return Action::StartRadarDrag;
    }

    if (chat_panel_active() && layout_.chat_feed.contains(x, y)) {
        note_chat_activity(now_ms);
        return Action::StartChatDrag;
    }

    if (chat_panel_active() && layout_.chat_panel.contains(x, y)) {
        return Action::Consumed;
    }

    if (shields_point(x, y)) {
        return Action::Consumed;
    }
    return Action::None;
}

Action Hud3D::handle_mouse_up(int32_t x,
                              int32_t y,
                              uint8_t button,
                              bool chat_writable,
                              bool is_on_team,
                              uint32_t eggs_now,
                              bool from_touch) noexcept {
    if (button != SDL_BUTTON_LEFT) {
        return shields_point(x, y) ? Action::Consumed : Action::None;
    }

    const Control was_pressed = pressed_;
    pressed_ = Control::None;
    if (was_pressed == Control::None) {
        return shields_point(x, y) ? Action::Consumed : Action::None;
    }

    if (!control_rect(was_pressed).contains(x, y)) {
        return Action::Consumed;
    }

    switch (was_pressed) {
        case Control::Options:
            return Action::OpenOptions;
        case Control::ChatAll:
            if (!chat_writable || !chat_input_open_) return Action::Consumed;
            chat_target_team_ = false;
            chat_target_explicit_ = true;
            return Action::SendChatAll;
        case Control::ChatTeam:
            if (!chat_writable || !chat_input_open_ || !is_on_team) return Action::Consumed;
            chat_target_team_ = true;
            chat_target_explicit_ = true;
            return Action::SendChatTeam;
        case Control::Hatch:
            if (eggs_now == 0) return Action::Consumed;
            return Action::Hatch;
        case Control::ScoresStrip:
            if (from_touch && layout_.score_group_count > 0u) {
                score_touch_open_ = !score_touch_open_;
            }
            return Action::Consumed;
        case Control::None:
            break;
    }
    return Action::Consumed;
}

bool Hud3D::handle_mouse_motion(int32_t x, int32_t y) noexcept {
    if (pressed_ != Control::None && !control_rect(pressed_).contains(x, y)) {
        pressed_ = Control::None;
    }
    if (chat_visible_) {
        if (chat_auto_hidden()) {
            chip_hovered_ = !virtual_pad_ && layout_.chat_chip.contains(x, y);
            chat_hovered_ = false;
        } else {
            chip_hovered_ = false;
            chat_hovered_ = layout_.chat_panel.contains(x, y);
            if (chat_hovered_ && !chat_input_open_) {
                chat_alpha_ = 1.0f;
                chat_last_activity_ms_ = last_now_ms_;
                chat_wake_pending_ = true;
            }
        }
    } else {
        chip_hovered_ = false;
        chat_hovered_ = false;
    }
    hovered_ = hit_control(x, y, true, true);
    // Mouse hover never opens or sustains the in-game scorecard popover (Tab-held on keyboard+mouse;
    // deliberate score-strip tap on touch).
    scores_hovered_ = false;
    hovered_score_group_ = -1;
    return shields_point(x, y);
}

}  // namespace ants::app::hud_3d
