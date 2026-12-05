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

Layout Layout::compute(const ScreenLayout& screen,
                       int32_t map_w,
                       int32_t map_h,
                       bool chat_writable,
                       bool selection_visible,
                       bool hatch_visible,
                       bool allies_open,
                       const std::array<uint8_t, 4>& ally_row_teams,
                       int32_t ally_row_count,
                       uint8_t local_team,
                       uint8_t local_ally) noexcept {
    Layout out;
    const int32_t W = std::max(screen.width, ScreenLayout::kClassicWidth);
    const int32_t H = std::max(screen.height, ScreenLayout::kClassicHeight);
    out.canvas = LayoutRect{0, 0, W, H};

    constexpr int32_t kMargin = 12;
    constexpr int32_t kBottomMargin = 16;  // clears both 12px edge-scroll band and 13px bottom-right FPS/version strip
    const bool compact = (W < 760);

    // 1. Top-Right Compact System Bar: Allies | Help | Options | Quit
    constexpr int32_t kTopH = 28;
    constexpr int32_t kBtnH = 20;
    constexpr int32_t kBtnGap = 4;
    constexpr int32_t kBarPad = 5;
    const int32_t w_allies = compact ? 44 : 48;
    const int32_t w_help = compact ? 38 : 42;
    const int32_t w_opts = compact ? 52 : 58;
    const int32_t w_quit = compact ? 38 : 42;
    const int32_t sys_w = kBarPad * 2 + w_allies + w_help + w_opts + w_quit + kBtnGap * 3;
    out.system_bar = LayoutRect{W - kMargin - sys_w, kMargin, sys_w, kTopH};
    int32_t bx = out.system_bar.x + kBarPad;
    const int32_t by = out.system_bar.y + (kTopH - kBtnH) / 2;
    out.btn_allies = LayoutRect{bx, by, w_allies, kBtnH};
    bx += w_allies + kBtnGap;
    out.btn_help = LayoutRect{bx, by, w_help, kBtnH};
    bx += w_help + kBtnGap;
    out.btn_options = LayoutRect{bx, by, w_opts, kBtnH};
    bx += w_opts + kBtnGap;
    out.btn_quit = LayoutRect{bx, by, w_quit, kBtnH};

    // Allies popover anchored neatly under Top-Right System Bar when toggled open.
    if (allies_open) {
        const int32_t rows = std::max(1, ally_row_count);
        const int32_t pop_w = std::max(sys_w, 214);
        const int32_t pop_h = 24 + rows * 26 + 6;
        out.allies_popover = LayoutRect{W - kMargin - pop_w, out.system_bar.bottom() + 6, pop_w, pop_h};
        for (int32_t i = 0; i < ally_row_count && i < 4; ++i) {
            if (ally_row_teams[static_cast<size_t>(i)] < 4) {
                const int32_t ry = out.allies_popover.y + 24 + i * 26;
                out.ally_row_buttons[static_cast<size_t>(i)] =
                    LayoutRect{out.allies_popover.right() - 72, ry + 3, 64, 20};
            }
        }
    }

    // 2. Top-Left Compact Scoreboard Pill (Map Name | Live Timer | 4 Team Score Pills)
    const int32_t max_score_w = std::max(280, out.system_bar.x - kMargin - 10);
    const int32_t map_slot_w = compact ? 70 : 94;
    const int32_t timer_slot_w = compact ? 42 : 46;
    const int32_t pill_gap = compact ? 3 : 4;
    const int32_t base_pill_w = compact ? 54 : 62;
    const int32_t ally_extra_w = compact ? 22 : 28;
    const int32_t header_w = 8 + map_slot_w + 8 + timer_slot_w + 10;

    int32_t total_pills_w = 0;
    std::array<int32_t, 4> pill_widths{};
    for (uint8_t t = 0; t < 4; ++t) {
        const bool is_ally = (local_ally < 4 && local_ally != local_team && t == local_ally);
        pill_widths[t] = base_pill_w + (is_ally ? ally_extra_w : 0);
        total_pills_w += pill_widths[t];
    }
    int32_t score_w = header_w + total_pills_w + pill_gap * 3 + 8;
    if (score_w > max_score_w) {
        const int32_t shrink = (score_w - max_score_w + 3) / 4;
        for (uint8_t t = 0; t < 4; ++t) {
            pill_widths[t] = std::max(42, pill_widths[t] - shrink);
        }
        score_w = std::min(max_score_w, header_w + pill_widths[0] + pill_widths[1] + pill_widths[2] + pill_widths[3] + pill_gap * 3 + 8);
    }
    out.scoreboard = LayoutRect{kMargin, kMargin, score_w, kTopH};
    int32_t px = out.scoreboard.x + header_w;
    for (uint8_t t = 0; t < 4; ++t) {
        const int32_t pw = std::max(1, std::min(pill_widths[t], out.scoreboard.right() - 6 - px));
        out.team_pills[t] = LayoutRect{px, out.scoreboard.y + 3, pw, kTopH - 6};
        px += pw + pill_gap;
    }

    // 3. Bottom-Right Framed Tactical Minimap (NO +/- zoom buttons!)
    constexpr int32_t kFramePad = 5;
    constexpr int32_t kHeaderH = 14;
    const int32_t well_w = compact ? 120 : 144;
    const int32_t well_h = compact ? 92 : 110;
    const int32_t frame_w = well_w + kFramePad * 2;
    const int32_t frame_h = kHeaderH + well_h + kFramePad * 2;
    out.minimap_frame = LayoutRect{W - kMargin - frame_w, H - kBottomMargin - frame_h, frame_w, frame_h};
    out.minimap_header = LayoutRect{out.minimap_frame.x + 1, out.minimap_frame.y + 1, frame_w - 2, kHeaderH};
    out.minimap_well = LayoutRect{out.minimap_frame.x + kFramePad, out.minimap_frame.y + kHeaderH + kFramePad, well_w, well_h};
    out.minimap_radar = fit_radar_rect(out.minimap_well, map_w, map_h);

    // 4. Bottom-Left Auto-Hiding Translucent Chat & News-Flash Feed + [All]/[Team] + Enter Input Box
    const int32_t chat_w = compact ? 196 : 260;
    const int32_t feed_h = compact ? 50 : 60;
    const int32_t controls_h = chat_writable ? 22 : 0;
    const int32_t chat_h = 6 + feed_h + (chat_writable ? (4 + controls_h) : 0) + 5;
    out.chat_panel = LayoutRect{kMargin, H - kBottomMargin - chat_h, chat_w, chat_h};
    out.chat_feed = LayoutRect{out.chat_panel.x + 6, out.chat_panel.y + 5, chat_w - 12, feed_h};
    if (chat_writable) {
        const int32_t row_y = out.chat_feed.bottom() + 5;
        const int32_t w_all = compact ? 26 : 30;
        const int32_t w_team = compact ? 34 : 40;
        out.btn_chat_all = LayoutRect{out.chat_panel.x + 6, row_y, w_all, 20};
        out.btn_chat_team = LayoutRect{out.btn_chat_all.right() + 3, row_y, w_team, 20};
        const int32_t input_x = out.btn_chat_team.right() + 5;
        const int32_t input_w = std::max(40, out.chat_panel.right() - 6 - input_x);
        out.chat_input = LayoutRect{input_x, row_y, input_w, 20};
    }
    const int32_t chip_w = chat_writable ? 82 : 48;
    constexpr int32_t kChipH = 20;
    out.chat_chip = LayoutRect{kMargin, H - kBottomMargin - kChipH, chip_w, kChipH};

    // 5. Bottom-Center Minimal Selection Card (+ clean Hatch button right beside it on own Anthill ONLY;
    //    NO Move / Stop / Plant Bomb / Attack buttons!)
    if (selection_visible) {
        const int32_t card_w = compact ? 192 : 228;
        const int32_t card_h = 54;
        const int32_t hatch_w = hatch_visible ? 64 : 0;
        const int32_t hatch_gap = hatch_visible ? 6 : 0;
        const int32_t group_w = card_w + hatch_gap + hatch_w;

        const int32_t min_x = out.chat_panel.right() + 8;
        const int32_t max_x = out.minimap_frame.x - 8 - group_w;
        int32_t gx = (W - group_w) / 2;
        if (max_x >= min_x) {
            gx = std::clamp(gx, min_x, max_x);
        } else {
            gx = std::max(kMargin, (W - group_w) / 2);
        }
        const int32_t gy = H - kBottomMargin - card_h;
        out.selection_card = LayoutRect{gx, gy, card_w, card_h};
        if (hatch_visible) {
            out.btn_hatch = LayoutRect{out.selection_card.right() + hatch_gap, gy, hatch_w, card_h};
        }
    }

    return out;
}

bool Layout::shields_point(int32_t x,
                           int32_t y,
                           bool chat_visible,
                           bool selection_visible,
                           bool hatch_visible,
                           bool allies_open,
                           bool chat_auto_hidden) const noexcept {
    if (scoreboard.contains(x, y)) return true;
    if (system_bar.contains(x, y)) return true;
    if (allies_open && allies_popover.contains(x, y)) return true;
    if (chat_visible) {
        if (!chat_auto_hidden && chat_panel.contains(x, y)) return true;
        if (chat_auto_hidden && chat_chip.contains(x, y)) return true;
    }
    if (selection_visible && selection_card.contains(x, y)) return true;
    if (selection_visible && hatch_visible && btn_hatch.contains(x, y)) return true;
    if (minimap_frame.contains(x, y)) return true;
    return false;
}

// =========================================================================
// Hud3D Controller
// =========================================================================

void Hud3D::reset_match_state() noexcept {
    selection_visible_ = false;
    hatch_visible_ = false;
    allies_open_ = false;
    chat_target_team_ = false;
    chat_target_explicit_ = false;
    chat_hovered_ = false;
    chip_hovered_ = false;
    chat_activity_initialized_ = false;
    chat_wake_pending_ = false;
    hovered_ = Control::None;
    pressed_ = Control::None;
    ally_row_teams_ = {255, 255, 255, 255};
    ally_row_count_ = 0;
    local_ally_ = 255;
    hatch_flash_until_ms_ = 0;
    chat_last_activity_ms_ = 0;
    chat_last_newest_ms_ = 0;
    last_now_ms_ = 0;
    chat_last_item_count_ = 0;
    chat_alpha_ = 1.0f;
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

    if (has_input || chat_hovered_ || chip_hovered_ || chat_wake_pending_) {
        chat_last_activity_ms_ = now_ms;
        chat_wake_pending_ = false;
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
                             int32_t selected_base_team_id) noexcept {
    local_team_ = local_team;
    const bool own_hill = (selected_base_team_id >= 0 && selected_base_team_id == static_cast<int32_t>(local_team));
    selection_visible_ = has_selected_ants || own_hill;
    hatch_visible_ = own_hill;
    chat_visible_ = chat_writable || has_chat_entries;
    layout_ = Layout::compute(screen, map_w, map_h, chat_writable, selection_visible_, hatch_visible_,
                              allies_open_, ally_row_teams_, ally_row_count_, local_team_, local_ally_);
}

void Hud3D::sync_world(const ScreenLayout& screen,
                       const sim::WorldState& world,
                       uint8_t local_team,
                       uint8_t roster_mask,
                       uint32_t selected_ant_id,
                       const std::vector<uint32_t>& selected_ant_ids,
                       int32_t selected_base_team_id,
                       bool chat_writable,
                       bool has_chat_entries,
                       int32_t map_w,
                       int32_t map_h) noexcept {
    local_team_ = local_team;
    local_ally_ = (local_team < world.player_alliances.size()) ? world.player_alliances[local_team] : uint8_t{255};
    if (local_ally_ >= 4 || local_ally_ == local_team) local_ally_ = 255;

    bool has_live_ant = false;
    if (selected_base_team_id < 0) {
        if (!selected_ant_ids.empty()) {
            for (uint32_t id : selected_ant_ids) {
                for (const auto& ant : world.ants) {
                    if (ant.id == id) {
                        has_live_ant = true;
                        break;
                    }
                }
                if (has_live_ant) break;
            }
        } else if (selected_ant_id != 0) {
            for (const auto& ant : world.ants) {
                if (ant.id == selected_ant_id) {
                    has_live_ant = true;
                    break;
                }
            }
        }
    }

    const bool own_hill = (selected_base_team_id >= 0 && selected_base_team_id == static_cast<int32_t>(local_team));
    selection_visible_ = has_live_ant || own_hill;
    hatch_visible_ = own_hill;
    chat_visible_ = chat_writable || has_chat_entries;

    ally_row_teams_ = {255, 255, 255, 255};
    ally_row_count_ = 0;
    for (uint8_t t = 0; t < 4; ++t) {
        if (t == local_team) continue;
        const bool exists = ((roster_mask >> t) & 1u) != 0;
        const bool dropped = ((world.dropped_mask >> t) & 1u) != 0;
        if (exists && !dropped && ally_row_count_ < 4) {
            ally_row_teams_[static_cast<size_t>(ally_row_count_++)] = t;
        }
    }

    const int32_t mw = map_w > 0 ? map_w : static_cast<int32_t>(world.width);
    const int32_t mh = map_h > 0 ? map_h : static_cast<int32_t>(world.height);
    layout_ = Layout::compute(screen, mw, mh, chat_writable, selection_visible_, hatch_visible_,
                              allies_open_, ally_row_teams_, ally_row_count_, local_team_, local_ally_);
}

LayoutRect Hud3D::minimap_rect_for_map(const ScreenLayout& screen, int32_t map_w, int32_t map_h) const noexcept {
    if (layout_.canvas.w == screen.width && layout_.canvas.h == screen.height && layout_.minimap_well.w > 0) {
        return Layout::fit_radar_rect(layout_.minimap_well, map_w, map_h);
    }
    const Layout tmp = Layout::compute(screen, map_w, map_h, chat_visible_, selection_visible_, hatch_visible_,
                                       allies_open_, ally_row_teams_, ally_row_count_, local_team_, local_ally_);
    return tmp.minimap_radar;
}

bool Hud3D::is_any_button_pressed() const noexcept {
    return pressed_ != Control::None;
}

void Hud3D::cancel_press() noexcept {
    pressed_ = Control::None;
}

LayoutRect Hud3D::control_rect(Control ctrl) const noexcept {
    switch (ctrl) {
        case Control::Allies:   return layout_.btn_allies;
        case Control::Help:     return layout_.btn_help;
        case Control::Options:  return layout_.btn_options;
        case Control::Quit:     return layout_.btn_quit;
        case Control::ChatAll:  return layout_.btn_chat_all;
        case Control::ChatTeam: return layout_.btn_chat_team;
        case Control::Hatch:    return hatch_visible_ ? layout_.btn_hatch : LayoutRect{};
        case Control::AllyRow0: return allies_open_ ? layout_.ally_row_buttons[0] : LayoutRect{};
        case Control::AllyRow1: return allies_open_ ? layout_.ally_row_buttons[1] : LayoutRect{};
        case Control::AllyRow2: return allies_open_ ? layout_.ally_row_buttons[2] : LayoutRect{};
        case Control::AllyRow3: return allies_open_ ? layout_.ally_row_buttons[3] : LayoutRect{};
        case Control::None:     return LayoutRect{};
    }
    return LayoutRect{};
}

Hud3D::Control Hud3D::hit_control(int32_t x, int32_t y, bool chat_writable, bool is_on_team) const noexcept {
    if (allies_open_) {
        static constexpr Control kRows[4] = {Control::AllyRow0, Control::AllyRow1, Control::AllyRow2, Control::AllyRow3};
        for (int32_t i = 0; i < ally_row_count_ && i < 4; ++i) {
            if (layout_.ally_row_buttons[static_cast<size_t>(i)].contains(x, y)) return kRows[i];
        }
    }
    if (layout_.btn_allies.contains(x, y)) return Control::Allies;
    if (layout_.btn_help.contains(x, y)) return Control::Help;
    if (layout_.btn_options.contains(x, y)) return Control::Options;
    if (layout_.btn_quit.contains(x, y)) return Control::Quit;
    if (chat_writable && chat_panel_active()) {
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
                                bool ally_possible,
                                uint8_t current_ally,
                                uint32_t now_ms,
                                uint8_t& out_target_team) noexcept {
    out_target_team = 255;
    last_now_ms_ = now_ms;

    // Right click: minimap radar issues move/special orders; any other floating panel shields the battlefield.
    if (button == SDL_BUTTON_RIGHT) {
        if (allies_open_ && !layout_.allies_popover.contains(x, y)) {
            allies_open_ = false;
            return Action::Consumed;
        }
        if (layout_.minimap_radar.contains(x, y)) return Action::RightClickRadar;
        return shields_point(x, y) ? Action::Consumed : Action::None;
    }

    if (button != SDL_BUTTON_LEFT) {
        return shields_point(x, y) ? Action::Consumed : Action::None;
    }

    // Clicking the compact "Chat [Enter]" corner chip while auto-hidden wakes chat immediately.
    if (chat_auto_hidden() && layout_.chat_chip.contains(x, y)) {
        note_chat_activity(now_ms);
        chat_hovered_ = layout_.chat_panel.contains(x, y);
        chip_hovered_ = false;
        return Action::Consumed;
    }

    const Control hit = hit_control(x, y, chat_writable, is_on_team);
    if (hit != Control::None) {
        if (hit == Control::ChatAll || hit == Control::ChatTeam) {
            note_chat_activity(now_ms);
        }
        if (hit == Control::Hatch && eggs_now == 0) {
            return Action::Consumed;
        }
        if (hit >= Control::AllyRow0 && hit <= Control::AllyRow3) {
            const size_t idx = static_cast<size_t>(static_cast<uint8_t>(hit) - static_cast<uint8_t>(Control::AllyRow0));
            const uint8_t target = ally_row_teams_[idx];
            const bool is_allied = (current_ally < 4 && current_ally == target);
            if (!is_allied && !ally_possible) return Action::Consumed;
        }
        pressed_ = hit;
        if (hit == Control::Hatch) hatch_flash_until_ms_ = now_ms + 125u;
        return Action::Consumed;
    }

    // Clicking outside open allies popover dismisses it without leaking to the battlefield.
    if (allies_open_ && !layout_.allies_popover.contains(x, y) && !layout_.btn_allies.contains(x, y)) {
        allies_open_ = false;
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
        note_chat_activity(now_ms);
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
                              bool ally_possible,
                              uint8_t current_ally,
                              uint8_t& out_target_team) noexcept {
    out_target_team = 255;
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
        case Control::Allies:
            allies_open_ = !allies_open_;
            return Action::Consumed;
        case Control::Help:
            allies_open_ = false;
            return Action::OpenHelp;
        case Control::Options:
            allies_open_ = false;
            return Action::OpenOptions;
        case Control::Quit:
            allies_open_ = false;
            return Action::OpenQuit;
        case Control::ChatAll:
            if (!chat_writable) return Action::Consumed;
            chat_target_team_ = false;
            chat_target_explicit_ = true;
            return Action::SendChatAll;
        case Control::ChatTeam:
            if (!chat_writable || !is_on_team) return Action::Consumed;
            chat_target_team_ = true;
            chat_target_explicit_ = true;
            return Action::SendChatTeam;
        case Control::Hatch:
            if (eggs_now == 0) return Action::Consumed;
            return Action::Hatch;
        case Control::AllyRow0:
        case Control::AllyRow1:
        case Control::AllyRow2:
        case Control::AllyRow3: {
            const size_t idx = static_cast<size_t>(static_cast<uint8_t>(was_pressed) - static_cast<uint8_t>(Control::AllyRow0));
            const uint8_t target = ally_row_teams_[idx];
            allies_open_ = false;
            if (target >= 4 || target == local_team_) return Action::Consumed;
            out_target_team = target;
            if (current_ally == target) return Action::BreakAlly;
            if (ally_possible) return Action::TeamUp;
            return Action::Consumed;
        }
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
            chip_hovered_ = layout_.chat_chip.contains(x, y);
            if (chip_hovered_) {
                chat_alpha_ = 1.0f;
                chat_last_activity_ms_ = last_now_ms_;
                chat_wake_pending_ = true;
                chat_hovered_ = layout_.chat_panel.contains(x, y);
            } else {
                chat_hovered_ = false;
            }
        } else {
            chip_hovered_ = false;
            chat_hovered_ = layout_.chat_panel.contains(x, y);
            if (chat_hovered_) {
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
    return shields_point(x, y);
}

}  // namespace ants::app::hud_3d
