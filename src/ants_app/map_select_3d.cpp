#include "ants_app/map_select_3d.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "ants_ai/bot_names.hpp"
#include "ants_net/name_rules.hpp"

namespace ants::app::ui_3d {

namespace {

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return out;
}

}  // namespace

// ============================================================================
// Responsive 3-Column Layout Computation
// ============================================================================

MapSelect3DLayout MapSelect3DLayout::compute(int32_t canvas_w, int32_t canvas_h,
                                             bool teams_expanded,
                                             bool team1_full,
                                             bool team2_full) noexcept {
    MapSelect3DLayout lay{};
    lay.canvas = LayoutRect{0, 0, canvas_w, canvas_h};
    const int32_t pad = 12;
    const int32_t col_gap = 10;
    const int32_t header_h = 38;

    lay.header_bar = LayoutRect{pad, pad, canvas_w - pad * 2, header_h};
    lay.btn_back = LayoutRect{lay.header_bar.right() - 74, lay.header_bar.y + 6, 68, 26};

    // Lobby header controls (Preview 3): Lobby #N pill -> Code pill + Copy -> leader Visibility [Public | Private]
    const int32_t code_x = lay.header_bar.x + 282;
    const int32_t code_w = 152;
    lay.header_code_pill = LayoutRect{code_x, lay.header_bar.y + 7, code_w, 24};
    lay.btn_copy_code = LayoutRect{lay.header_code_pill.right() - 44, lay.header_code_pill.y + 2, 42, 20};
    const int32_t vis_x = lay.header_code_pill.right() + 68;
    lay.btn_vis_public = LayoutRect{vis_x, lay.header_bar.y + 7, 54, 24};
    lay.btn_vis_private = LayoutRect{lay.btn_vis_public.right() + 2, lay.header_bar.y + 7, 54, 24};

    const int32_t body_y = lay.header_bar.bottom() + 10;
    const int32_t body_h = std::max(180, canvas_h - body_y - pad);
    const int32_t body_w = std::max(320, canvas_w - pad * 2);

    // 3-column proportions: Left ~26%, Center ~42%, Right ~29% (remaining ~3% is gaps).
    const int32_t avail_w = body_w - col_gap * 2;
    const int32_t left_w = std::clamp((avail_w * 27) / 100, 175, 340);
    const int32_t right_w = std::clamp((avail_w * 30) / 100, 200, 360);
    const int32_t center_w = std::max(180, avail_w - left_w - right_w);

    const int32_t left_x = pad;
    const int32_t center_x = left_x + left_w + col_gap;
    const int32_t right_x = center_x + center_w + col_gap;

    // Left column: Map Browser Card
    lay.left_card = LayoutRect{left_x, body_y, left_w, body_h};
    const int32_t tab_pad = 8;
    const int32_t tab_y = lay.left_card.y + 10;
    const int32_t tab_h = 24;
    const int32_t tab_gap = 4;
    const int32_t tab_w = (left_w - tab_pad * 2 - tab_gap * 2) / 3;
    for (int i = 0; i < 3; ++i) {
        const int32_t tx = left_x + tab_pad + i * (tab_w + tab_gap);
        const int32_t tw = (i == 2) ? (lay.left_card.right() - tab_pad - tx) : tab_w;
        lay.tab_rects[static_cast<size_t>(i)] = LayoutRect{tx, tab_y, tw, tab_h};
    }

    lay.search_box = LayoutRect{left_x + tab_pad, tab_y + tab_h + 8, left_w - tab_pad * 2, 26};
    lay.search_clear = LayoutRect{lay.search_box.right() - 22, lay.search_box.y + 3, 18, 20};

    const int32_t list_y = lay.search_box.bottom() + 8;
    const int32_t list_h = std::max(60, lay.left_card.bottom() - list_y - 8);
    lay.map_row_h = 25;
    lay.map_scrollbar = LayoutRect{lay.left_card.right() - tab_pad - 6, list_y, 6, list_h};
    lay.map_list = LayoutRect{left_x + tab_pad, list_y, left_w - tab_pad * 2 - 10, list_h};

    // Center column: Stacked Map Preview Card (~55%) + 2-Tab ROOM / HUB CHAT Card (~45%)
    const int32_t stack_gap = 10;
    const int32_t preview_h = std::max(140, ((body_h - stack_gap) * 55) / 100);
    const int32_t chat_h = std::max(120, body_h - stack_gap - preview_h);

    lay.preview_card = LayoutRect{center_x, body_y, center_w, preview_h};
    lay.room_title_box = LayoutRect{center_x + 10, body_y + 8, center_w - 20, 26};
    const int32_t preview_footer_h = 44;
    lay.preview_well = LayoutRect{center_x + 10, body_y + 10, center_w - 20, std::max(64, preview_h - preview_footer_h - 16)};
    lay.preview_well_lobby = LayoutRect{center_x + 10, body_y + 40, center_w - 20, std::max(52, preview_h - preview_footer_h - 46)};

    lay.chat_card = LayoutRect{center_x, lay.preview_card.bottom() + stack_gap, center_w, chat_h};
    const int32_t chat_head_h = (chat_h >= 175) ? 32 : 26;
    const int32_t half_chat_w = center_w / 2;
    lay.chat_tab_room = LayoutRect{center_x, lay.chat_card.y, half_chat_w, chat_head_h};
    lay.chat_tab_hub = LayoutRect{center_x + half_chat_w, lay.chat_card.y, center_w - half_chat_w, chat_head_h};
    lay.chat_hub_body = LayoutRect{center_x, lay.chat_card.y + chat_head_h, center_w, std::max(48, chat_h - chat_head_h)};
    lay.chat_pill_all = LayoutRect{lay.chat_card.right() - 48, lay.chat_card.y + 5, 38, 18};
    const int32_t send_w = 56;
    const int32_t input_h = 26;
    const int32_t input_y = lay.chat_card.bottom() - input_h - 8;
    lay.chat_input = LayoutRect{center_x + 10, input_y, std::max(60, center_w - 20 - send_w - 6), input_h};
    lay.chat_send = LayoutRect{lay.chat_input.right() + 6, input_y, send_w, input_h};
    lay.chat_rate_toast = LayoutRect{center_x + 10, input_y - 25, center_w - 20, 21};
    lay.chat_feed = LayoutRect{center_x + 10, lay.chat_card.y + chat_head_h + 4, center_w - 20,
                               std::max(28, input_y - (lay.chat_card.y + chat_head_h + 10))};

    // Right column: Match Settings Card (PLAYERS & BOTS + RULES + START MATCH)
    lay.right_card = LayoutRect{right_x, body_y, right_w, body_h};
    const int32_t rpad = 12;
    const int32_t inner_w = right_w - rpad * 2;
    int32_t ry = body_y + 28;  // below "PLAYERS & BOTS" header

    const int32_t seat_h = 31;
    const int32_t seat_gap = 4;
    const int32_t pal_w = 22;
    const int32_t pal_gap = 4;
    const int32_t pill_w = std::clamp((inner_w * 40) / 100, 82, 118);
    const int32_t dot_w = 18;
    const int32_t dot_h = 20;
    const int32_t dot_gap = 3;
    const int32_t tray_pad = 4;
    const int32_t dots_total_w = 4 * dot_w + 3 * dot_gap;
    const int32_t tray_w = dots_total_w + tray_pad * 2;
    for (int i = 0; i < 4; ++i) {
        const size_t si = static_cast<size_t>(i);
        lay.seat_rows[si] = LayoutRect{right_x + rpad, ry, inner_w, seat_h};
        lay.seat_palette_btns[si] = LayoutRect{right_x + right_w - rpad - pal_w - 4, ry + 4, pal_w, seat_h - 8};
        lay.seat_pills[si] = LayoutRect{lay.seat_palette_btns[si].x - pill_w - pal_gap, ry + 4, pill_w, seat_h - 8};
        lay.seat_kick_btns[si] = LayoutRect{lay.seat_palette_btns[si].x - 22, ry + (seat_h - 18) / 2, 18, 18};
        const int32_t tray_x = lay.seat_palette_btns[si].x - tray_w - pal_gap;
        lay.seat_color_trays[si] = LayoutRect{tray_x, ry + 4, tray_w, seat_h - 8};
        const int32_t dot_y = ry + (seat_h - dot_h) / 2;
        for (int c = 0; c < 4; ++c) {
            lay.seat_color_dots[si][static_cast<size_t>(c)] =
                LayoutRect{tray_x + tray_pad + c * (dot_w + dot_gap), dot_y, dot_w, dot_h};
        }
        ry += seat_h + seat_gap;
    }

    ry += 20;  // divider + "RULES" section header
    const int32_t rule_h = 24;
    const int32_t rule_gap = 4;
    const int32_t ctrl_w = std::clamp((inner_w * 58) / 100, 122, 174);
    const int32_t ctrl_x = right_x + right_w - rpad - ctrl_w;

    // Mode: Highest Score | 187 Kills
    lay.rule_mode_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    const int32_t mode_w1 = (ctrl_w * 58) / 100;
    const int32_t mode_w2 = ctrl_w - mode_w1 - 4;
    lay.btn_mode_score = LayoutRect{ctrl_x, ry + 1, mode_w1, rule_h - 2};
    lay.btn_mode_187 = LayoutRect{ctrl_x + mode_w1 + 4, ry + 1, mode_w2, rule_h - 2};
    ry += rule_h + rule_gap;

    // Teams: clean 2-button toggle [FFA] | [Teams] (Preview 7)
    lay.rule_teams_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    const int32_t tm_w = (ctrl_w - 4) / 2;
    lay.btn_teams_ffa = LayoutRect{ctrl_x, ry + 1, tm_w, rule_h - 2};
    lay.btn_teams_mode = LayoutRect{ctrl_x + tm_w + 4, ry + 1, ctrl_w - tm_w - 4, rule_h - 2};
    ry += rule_h + rule_gap;

    // Team 1 & Team 2 colony color swatch selector rows (expanded only when Teams mode is active; hidden gap-free in FFA!)
    if (teams_expanded) {
        const bool hint_fits = (body_h >= 496);
        const int32_t t1_h = (team1_full && hint_fits) ? 35 : rule_h;
        const int32_t t2_h = (team2_full && hint_fits) ? 35 : rule_h;
        const int32_t sw_size = 18;
        const int32_t sw_gap = 5;
        const int32_t sw_total = 4 * sw_size + 3 * sw_gap;
        const int32_t sw_left = std::max(right_x + rpad + 78, ctrl_x + std::max(0, (ctrl_w - sw_total) / 2) - 10);

        constexpr std::array<size_t, 4> kTeamSwatchOrder{{0u, 3u, 1u, 2u}};  // Visual order: Green, Black, Red, Blue
        lay.rule_team1_row = LayoutRect{right_x + rpad, ry, inner_w, t1_h};
        for (int slot = 0; slot < 4; ++slot) {
            lay.team1_swatches[kTeamSwatchOrder[static_cast<size_t>(slot)]] =
                LayoutRect{sw_left + slot * (sw_size + sw_gap), ry + (rule_h - sw_size) / 2, sw_size, sw_size};
        }
        ry += t1_h + rule_gap;

        lay.rule_team2_row = LayoutRect{right_x + rpad, ry, inner_w, t2_h};
        for (int slot = 0; slot < 4; ++slot) {
            lay.team2_swatches[kTeamSwatchOrder[static_cast<size_t>(slot)]] =
                LayoutRect{sw_left + slot * (sw_size + sw_gap), ry + (rule_h - sw_size) / 2, sw_size, sw_size};
        }
        ry += t2_h + rule_gap;
    }

    // Time Limit (readout pill)
    lay.rule_time_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    ry += rule_h + rule_gap;

    // Fog of War: Off | On
    lay.rule_fog_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    const int32_t fog_w = (ctrl_w - 4) / 2;
    lay.btn_fog_off = LayoutRect{ctrl_x, ry + 1, fog_w, rule_h - 2};
    lay.btn_fog_on = LayoutRect{ctrl_x + fog_w + 4, ry + 1, fog_w, rule_h - 2};
    ry += rule_h + rule_gap;

    // Ambience: local 3D world lighting & weather preset dropdown (Daylight .. Snow Storm)
    lay.rule_lighting_row = LayoutRect{right_x + rpad, ry, inner_w, rule_h};
    lay.btn_lighting = LayoutRect{ctrl_x, ry + 1, ctrl_w, rule_h - 2};
    const int32_t lrow_h = (canvas_h < 500) ? 20 : 22;
    const int32_t lmenu_h = static_cast<int32_t>(lay.lighting_menu_rows.size()) * lrow_h + 6;
    const int32_t lmenu_max_y = std::max(pad, canvas_h - lmenu_h - pad);
    const int32_t lmenu_y = std::clamp(lay.btn_lighting.y - lmenu_h - 2, pad, lmenu_max_y);
    lay.lighting_menu_card = LayoutRect{ctrl_x, lmenu_y, ctrl_w, lmenu_h};
    for (size_t i = 0; i < lay.lighting_menu_rows.size(); ++i) {
        lay.lighting_menu_rows[i] = LayoutRect{ctrl_x + 3, lmenu_y + 3 + static_cast<int32_t>(i) * lrow_h, ctrl_w - 6, lrow_h};
    }

    const int32_t start_h = 38;
    lay.btn_start = LayoutRect{right_x + rpad, lay.right_card.bottom() - start_h - 10, inner_w, start_h};
    lay.notice_box = LayoutRect{right_x + rpad, lay.btn_start.y - 28, inner_w, 22};
    return lay;
}

unsigned MapSelect3D::team_member_count(uint8_t team_id) const noexcept {
    const uint8_t shown = sim::mask_seat_teams_to_roster(seat_teams_, active_roster_mask());
    unsigned n = 0u;
    for (uint8_t s = 0u; s < 4u; ++s) {
        if (sim::seat_team_at(shown, s) == team_id) ++n;
    }
    return n;
}

MapSelect3DLayout MapSelect3D::current_layout(int32_t canvas_w, int32_t canvas_h) const noexcept {
    const bool expanded = teams_mode_expanded_ || (seat_teams_ != 0u);
    const uint8_t active_mask = active_roster_mask();
    unsigned active_cnt = 0u;
    for (uint8_t s = 0u; s < 4u; ++s) active_cnt += (active_mask >> s) & 1u;
    const unsigned max_team = (active_cnt >= 4u) ? 3u : 2u;
    const bool t1_full = expanded && team_member_count(sim::kSeatTeam1) >= max_team;
    const bool t2_full = expanded && team_member_count(sim::kSeatTeam2) >= max_team;
    return MapSelect3DLayout::compute(canvas_w, canvas_h, expanded, t1_full, t2_full);
}

void MapSelect3D::enter(bool animate) noexcept {
    focus_ = Focus::None;
    swallow_t_char_ = false;
    hovered_ = HitTarget{};
    pressed_ = HitTarget{};
    locked_ = false;
    close_color_popover();
    lighting_menu_open_ = false;
    custom_colors_dirty_ = false;
    teams_mode_expanded_ = (seat_teams_ != 0u);
    room_title_dirty_ = false;
    room_title_debounce_sec_ = 0.0f;
    chat_tab_ = MatchChatTab::Room;
    hub_chat_.set_input_focused(false);
    room_rate_limiter_.reset();
    ready_reminder_ms_ = -kReminderCooldownMs;
    if (animate) transition_.trigger(1.0f);
    else transition_.snap_complete();
}

void MapSelect3D::set_room_view(const MapSelectScreen::RoomView& room) {
    const std::string prev_map = room_.map_file;
    const bool was_networked = room_.networked;
    room_ = room;
    has_room_slot_states_ = false;
    room_slot_states_.fill(net::SlotState::Empty);
    if (!room_.networked) {
        lobby_meta_ = LobbyRoomMeta{};
        lobby_meta_.seat_teams = seat_teams_;
        if (was_networked && seat_teams_ == 0u) teams_mode_expanded_ = false;
        room_title_input_.clear();
        room_title_dirty_ = false;
        room_title_debounce_sec_ = 0.0f;
    }
    if (!can_edit_custom_colors()) close_color_popover();
    if (!room_.map_file.empty() && (is_guest() || leads_server_room()) &&
        (room_.map_file != prev_map || selected_map_filename() != room_.map_file)) {
        select_by_filename(room_.map_file);
    }
    if (!room_.status.empty() && !room_.status_input) {
        notice_ = room_.status;
    }
}

void MapSelect3D::set_room_slot_states(const std::array<net::SlotState, 4>& states) noexcept {
    room_slot_states_ = states;
    has_room_slot_states_ = true;
}

bool MapSelect3D::receive_ready_reminder() noexcept {
    if (!can_toggle_ready() || lobby_meta_.seats[room_.my_seat].is_ready ||
        clock_ms_ - ready_reminder_ms_ < kReminderCooldownMs) return false;
    ready_reminder_ms_ = clock_ms_;
    return true;
}

void MapSelect3D::set_lobby_room_meta(const LobbyRoomMeta& meta) {
    const uint8_t prev_teams = seat_teams_;
    const std::string prev_code = lobby_meta_.room_code;
    const bool was_lobby = lobby_meta_.lobby;
    lobby_meta_ = meta;
    if (meta.room_code != prev_code || !can_toggle_ready() || meta.seats[room_.my_seat].is_ready) {
        ready_reminder_ms_ = -kReminderCooldownMs;
    }
    seat_teams_ = sim::valid_seat_teams(meta.seat_teams) ? meta.seat_teams : uint8_t{0};
    lobby_meta_.seat_teams = seat_teams_;
    if (seat_teams_ != 0u) {
        teams_mode_expanded_ = true;
    } else if (prev_teams != 0u || meta.room_code != prev_code || meta.lobby != was_lobby) {
        teams_mode_expanded_ = false;
    }
    if (!can_edit_custom_colors()) close_color_popover();
    if (!can_change_lighting()) lighting_menu_open_ = false;
    if (focus_ != Focus::RoomTitle && !room_title_dirty_) {
        room_title_input_ = meta.room_title;
    }
    if (meta.lobby) hub_enabled_ = true;
}

uint8_t MapSelect3D::active_roster_mask() const noexcept {
    uint8_t mask = 0;
    const bool is_lobby = room_.networked && lobby_meta_.lobby;
    for (uint8_t s = 0; s < 4; ++s) {
        bool active = false;
        if (!room_.networked) {
            active = (s == local_seat_) || (seat_choices_[s] != SeatChoice::Empty);
        } else if (is_lobby) {
            active = is_occupied_human(s) || (lobby_meta_.seats[s].plan != net::PlanKind::Nobody);
        } else {
            active = room_.seats[s].occupied || (seat_choices_[s] != SeatChoice::Empty);
        }
        if (active) mask = static_cast<uint8_t>(mask | (1u << s));
    }
    return mask;
}

void MapSelect3D::set_room_title(const std::string& title) {
    const std::string clean = net::sanitize_room_title(title);
    lobby_meta_.room_title = clean;
    if (focus_ != Focus::RoomTitle) {
        room_title_input_ = clean;
        room_title_dirty_ = false;
        room_title_debounce_sec_ = 0.0f;
    }
}

MapSelect3DAction MapSelect3D::take_pending_action() {
    MapSelect3DAction act{};
    if (custom_colors_dirty_) {
        custom_colors_dirty_ = false;
        act.kind = MapSelect3DActionKind::CustomColorsChanged;
        if (color_popover_seat_ >= 0 && color_popover_seat_ < 4) {
            act.seat = static_cast<uint8_t>(color_popover_seat_);
            if (custom_colors_[act.seat].has_value()) {
                act.text = format_color_hex_upper(*custom_colors_[act.seat]);
            }
        }
        return act;
    }
    if (room_title_dirty_ && room_title_debounce_sec_ <= 0.0f && leads_open_lobby()) {
        room_title_dirty_ = false;
        const std::string clean = net::sanitize_room_title(room_title_input_);
        if (clean != lobby_meta_.room_title) {
            lobby_meta_.room_title = clean;
            act.kind = MapSelect3DActionKind::RoomTitleChanged;
            act.text = clean;
        }
    }
    return act;
}

void MapSelect3D::set_active_chat_tab(MatchChatTab tab) noexcept {
    if (chat_tab_ == tab && tab != MatchChatTab::Hub) return;
    chat_tab_ = tab;
    if (tab == MatchChatTab::Hub) {
        if (focus_ == Focus::Chat) focus_ = Focus::None;
        hub_chat_.clear_unread();
    } else {
        hub_chat_.set_input_focused(false);
    }
}

bool MapSelect3D::lobby_has_any_bot() const noexcept {
    for (uint8_t s = 0; s < 4; ++s) {
        if (is_fixed_bot_seat(s)) return true;
        if (!is_occupied_human(s)) {
            const net::PlanKind pk = lobby_meta_.seats[s].plan;
            if (pk == net::PlanKind::Easy || pk == net::PlanKind::Medium || pk == net::PlanKind::Hard) {
                return true;
            }
        }
    }
    return false;
}

bool MapSelect3D::can_kick_seat(uint8_t seat) const noexcept {
    return leads_open_lobby() && seat < 4 && seat != room_.my_seat && is_occupied_human(seat);
}

LayoutRect MapSelect3D::effective_color_tray(uint8_t seat, const MapSelect3DLayout& lay) const noexcept {
    if (seat >= 4) return LayoutRect{};
    LayoutRect r = lay.seat_color_trays[seat];
    if (can_kick_seat(seat)) r.x -= 22;
    return r;
}

LayoutRect MapSelect3D::effective_color_dot(uint8_t seat, uint8_t target, const MapSelect3DLayout& lay) const noexcept {
    if (seat >= 4 || target >= 4) return LayoutRect{};
    LayoutRect r = lay.seat_color_dots[seat][target];
    if (can_kick_seat(seat)) r.x -= 22;
    return r;
}

DiscordPillLayout MapSelect3D::compute_header_discord_pill(const MapSelect3DLayout& lay,
                                                           const IRenderer* metrics) const noexcept {
    return hub_chat_.compute_discord_pill(lay.btn_back.x - 8, lay.header_bar.y + 6, 26, true, metrics);
}

MapSelect3DAction MapSelect3D::translate_hub_action(const HubPanelAction& act) {
    MapSelect3DAction out{};
    switch (act.kind) {
        case HubPanelActionKind::SendHubChat:
            out.kind = MapSelect3DActionKind::SendHubChat;
            out.text = act.text;
            break;
        case HubPanelActionKind::SignInWithDiscord:
            out.kind = MapSelect3DActionKind::SignInWithDiscord;
            break;
        case HubPanelActionKind::SignOut:
            out.kind = MapSelect3DActionKind::SignOutDiscord;
            break;
        case HubPanelActionKind::ReopenLoginBrowser:
            out.kind = MapSelect3DActionKind::ReopenDiscordLogin;
            break;
        case HubPanelActionKind::CancelLogin:
            out.kind = MapSelect3DActionKind::CancelDiscordLogin;
            break;
        case HubPanelActionKind::None:
            break;
    }
    return out;
}

MapSelect3DAction MapSelect3D::submit_room_chat() {
    MapSelect3DAction act{};
    if (chat_input_.empty()) return act;
    const ChatRateVerdict verdict = room_rate_limiter_.try_send(chat_input_, static_cast<uint64_t>(clock_ms_));
    if (!verdict.allowed) {
        return act;  // Keep draft text intact while showing the amber rate-limit cooldown toast.
    }
    act.kind = MapSelect3DActionKind::SendChat;
    act.text = chat_input_;
    chat_input_.clear();
    return act;
}

net::SlotState MapSelect3D::effective_slot_state(uint8_t seat) const noexcept {
    if (seat >= 4 || !room_.networked) return net::SlotState::Empty;
    if (has_room_slot_states_) return room_slot_states_[seat];
    if (!room_.seats[seat].occupied) return net::SlotState::Empty;
    if (ai::is_reserved_bot_name(room_.seats[seat].name)) return net::SlotState::Bot;
    if (room_.is_host && seat == room_.my_seat) return net::SlotState::Host;
    return net::SlotState::Client;
}

bool MapSelect3D::is_occupied_human(uint8_t seat) const noexcept {
    if (seat >= 4) return false;
    if (!room_.networked) return seat == local_seat_;
    const net::SlotState st = effective_slot_state(seat);
    return st == net::SlotState::Host || st == net::SlotState::Client;
}

bool MapSelect3D::is_fixed_bot_seat(uint8_t seat) const noexcept {
    return seat < 4 && room_.networked && effective_slot_state(seat) == net::SlotState::Bot;
}

bool MapSelect3D::shows_color_picker(uint8_t seat) const noexcept {
    if (locked_ || lobby_meta_.starting || seat >= 4) return false;
    if (!room_.networked) return seat == local_seat_;
    if (is_guest()) return false;
    if (room_.is_host) return is_occupied_human(seat);
    if (leads_server_room()) return effective_slot_state(seat) == net::SlotState::Client;
    return false;
}

bool MapSelect3D::can_move_seat(uint8_t from, uint8_t to) const noexcept {
    if (from >= 4 || to >= 4 || from == to) return false;
    if (!shows_color_picker(from)) return false;
    if (!room_.networked || room_.is_host) return true;
    if (leads_server_room()) {
        const net::SlotState dst = effective_slot_state(to);
        return dst == net::SlotState::Empty || dst == net::SlotState::Client;
    }
    return false;
}

void MapSelect3D::set_network_chat(std::vector<RoomChatMessage> messages) {
    network_chat_ = std::move(messages);
}

void MapSelect3D::append_local_chat(const std::string& sender, const std::string& text, uint8_t team, bool notice) {
    if (text.empty()) return;
    local_chat_.push_back(RoomChatMessage{sender, text, team, notice});
    if (local_chat_.size() > 64) local_chat_.erase(local_chat_.begin());
}

const std::vector<MapCatalogEntry>& MapSelect3D::entries_for(MapCategory cat) const noexcept {
    return catalogs_[static_cast<size_t>(cat)];
}

void MapSelect3D::set_category(MapCategory cat) {
    if (category_ == cat) return;
    category_ = cat;
    scroll_px_ = 0;
    rebuild_filter();
}

void MapSelect3D::set_search_query(const std::string& q) {
    if (search_query_ == q) return;
    search_query_ = q;
    scroll_px_ = 0;
    rebuild_filter();
}

void MapSelect3D::rebuild_filter() noexcept {
    filtered_indices_.clear();
    const auto& list = entries_for(category_);
    const std::string needle = to_lower_ascii(search_query_);
    selected_filtered_ = -1;

    for (size_t i = 0; i < list.size(); ++i) {
        if (needle.empty() ||
            to_lower_ascii(list[i].display_name).find(needle) != std::string::npos ||
            to_lower_ascii(list[i].filename).find(needle) != std::string::npos) {
            const bool match_name = !selected_filename_lower_.empty() &&
                                    to_lower_ascii(list[i].filename) == selected_filename_lower_;
            const bool match_path = !selected_full_path_.empty() && list[i].full_path == selected_full_path_;
            if (match_name || match_path) {
                selected_filtered_ = static_cast<int32_t>(filtered_indices_.size());
                selected_full_path_ = list[i].full_path;
                selected_filename_lower_ = to_lower_ascii(list[i].filename);
            }
            filtered_indices_.push_back(i);
        }
    }
    if (selected_filtered_ < 0 && !filtered_indices_.empty()) {
        selected_filtered_ = 0;
        if (selected_filename_lower_.empty() && selected_full_path_.empty()) {
            selected_full_path_ = list[filtered_indices_[0]].full_path;
            selected_filename_lower_ = to_lower_ascii(list[filtered_indices_[0]].filename);
        }
    }
    clamp_scroll(last_list_h_, last_row_h_);
}

const MapCatalogEntry* MapSelect3D::selected_entry() const noexcept {
    const auto& list = entries_for(category_);
    if (selected_filtered_ >= 0 && static_cast<size_t>(selected_filtered_) < filtered_indices_.size()) {
        return &list[filtered_indices_[static_cast<size_t>(selected_filtered_)]];
    }
    // Fallback: search across all categories by filename (supports remote-only maps without full_path) then full_path.
    if (!selected_filename_lower_.empty()) {
        for (const auto& cat : catalogs_) {
            for (const auto& e : cat) {
                if (to_lower_ascii(e.filename) == selected_filename_lower_) return &e;
            }
        }
    }
    if (!selected_full_path_.empty()) {
        for (const auto& cat : catalogs_) {
            for (const auto& e : cat) {
                if (e.full_path == selected_full_path_) return &e;
            }
        }
    }
    if (!catalogs_[0].empty()) return &catalogs_[0][0];
    return nullptr;
}

const MapCatalogEntry* MapSelect3D::find_entry_by_filename(const std::string& filename) const noexcept {
    if (filename.empty()) return nullptr;
    const std::string want = to_lower_ascii(filename);
    for (const auto& cat : catalogs_) {
        for (const auto& e : cat) {
            if (to_lower_ascii(e.filename) == want) return &e;
        }
    }
    return nullptr;
}

std::string MapSelect3D::selected_map_path() const {
    if (const MapCatalogEntry* e = selected_entry()) return e->full_path;
    return selected_full_path_;
}

std::string MapSelect3D::selected_map_filename() const {
    if (const MapCatalogEntry* e = selected_entry()) return e->filename;
    return {};
}

bool MapSelect3D::select_by_filename(const std::string& filename) {
    if (filename.empty()) return false;
    const std::string want = to_lower_ascii(filename);
    for (size_t c = 0; c < catalogs_.size(); ++c) {
        for (size_t i = 0; i < catalogs_[c].size(); ++i) {
            if (to_lower_ascii(catalogs_[c][i].filename) == want) {
                category_ = static_cast<MapCategory>(c);
                selected_full_path_ = catalogs_[c][i].full_path;
                selected_filename_lower_ = want;
                search_query_.clear();
                rebuild_filter();
                ensure_selected_visible(last_list_h_, last_row_h_);
                return true;
            }
        }
    }
    return false;
}

void MapSelect3D::clamp_scroll(int32_t list_h, int32_t row_h) noexcept {
    const int32_t content_h = static_cast<int32_t>(filtered_indices_.size()) * row_h;
    const int32_t max_scroll = std::max(0, content_h - list_h);
    scroll_px_ = std::clamp(scroll_px_, 0, max_scroll);
}

void MapSelect3D::ensure_selected_visible(int32_t list_h, int32_t row_h) noexcept {
    if (selected_filtered_ < 0 || list_h <= 0 || row_h <= 0) return;
    const int32_t row_top = selected_filtered_ * row_h;
    const int32_t row_bot = row_top + row_h;
    if (row_top < scroll_px_) scroll_px_ = row_top;
    else if (row_bot > scroll_px_ + list_h) scroll_px_ = row_bot - list_h;
    clamp_scroll(list_h, row_h);
}

void MapSelect3D::update(float dt_seconds) noexcept {
    const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
    clock_ms_ += static_cast<double>(dt) * 1000.0;
    pulse_sec_ += dt;
    swallow_t_char_ = false;
    transition_.update(dt);
    if (room_title_dirty_ && room_title_debounce_sec_ > 0.0f) {
        room_title_debounce_sec_ = std::max(0.0f, room_title_debounce_sec_ - dt);
    }
    if (hub_enabled_) {
        hub_chat_.update(dt);
    }

    const float target_start = (hovered_.kind == HitKind::StartMatch && (can_start_match() || can_toggle_ready())) ? 1.0f : 0.0f;
    const float rate = dt * 8.0f;
    if (start_glow_ < target_start) start_glow_ = std::min(target_start, start_glow_ + rate);
    else if (start_glow_ > target_start) start_glow_ = std::max(target_start, start_glow_ - rate);
}

MapSelect3D::HitTarget MapSelect3D::hit_test(int32_t x, int32_t y, const MapSelect3DLayout& lay) const noexcept {
    if (is_color_popover_open()) {
        const HitTarget pop = hit_test_color_popover(x, y, lay);
        if (pop.kind != HitKind::None) return pop;
    }
    if (lighting_menu_open_ && can_change_lighting()) {
        for (size_t i = 0; i < lay.lighting_menu_rows.size(); ++i) {
            if (lay.lighting_menu_rows[i].contains(x, y)) {
                return HitTarget{HitKind::LightingOption, static_cast<int32_t>(i), -1};
            }
        }
        if (lay.btn_lighting.contains(x, y)) return HitTarget{HitKind::LightingBtn, -1, -1};
        return HitTarget{};
    }
    if (lay.btn_back.contains(x, y)) return HitTarget{HitKind::Back, -1};
    if (room_.networked && lobby_meta_.lobby) {
        if (!lobby_meta_.room_code.empty() && lay.btn_copy_code.contains(x, y)) {
            return HitTarget{HitKind::CopyCode, -1};
        }
        if (leads_open_lobby()) {
            if (lay.btn_vis_public.contains(x, y)) return HitTarget{HitKind::VisPublic, -1};
            if (lay.btn_vis_private.contains(x, y)) return HitTarget{HitKind::VisPrivate, -1};
            if (lay.room_title_box.contains(x, y)) return HitTarget{HitKind::RoomTitleBox, -1};
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (lay.tab_rects[static_cast<size_t>(i)].contains(x, y)) {
            return HitTarget{static_cast<HitKind>(static_cast<uint8_t>(HitKind::Tab0) + i), -1};
        }
    }
    if (!search_query_.empty() && lay.search_clear.contains(x, y)) return HitTarget{HitKind::SearchClear, -1};
    if (lay.search_box.contains(x, y)) return HitTarget{HitKind::SearchBox, -1};
    if (lay.map_list.contains(x, y)) {
        const int32_t rel_y = (y - lay.map_list.y) + scroll_px_;
        const int32_t idx = (lay.map_row_h > 0) ? (rel_y / lay.map_row_h) : -1;
        if (idx >= 0 && static_cast<size_t>(idx) < filtered_indices_.size()) {
            return HitTarget{HitKind::MapRow, idx};
        }
    }
    if (hub_enabled_) {
        if (lay.chat_tab_room.contains(x, y)) return HitTarget{HitKind::ChatTabRoom, -1};
        if (lay.chat_tab_hub.contains(x, y)) return HitTarget{HitKind::ChatTabHub, -1};
    }
    if (!hub_enabled_ || chat_tab_ == MatchChatTab::Room) {
        if (lay.chat_input.contains(x, y)) return HitTarget{HitKind::ChatInput, -1};
        if (lay.chat_send.contains(x, y)) return HitTarget{HitKind::ChatSend, -1};
    }
    for (int i = 0; i < 4; ++i) {
        const size_t si = static_cast<size_t>(i);
        const uint8_t seat = static_cast<uint8_t>(i);
        if (can_edit_custom_colors() && lay.seat_palette_btns[si].contains(x, y)) {
            return HitTarget{HitKind::SeatPaletteBtn, i, -1};
        }
        if (can_kick_seat(seat) && lay.seat_kick_btns[si].contains(x, y)) {
            return HitTarget{HitKind::SeatKick, i, -1};
        }
        if (shows_color_picker(seat)) {
            for (int c = 0; c < 4; ++c) {
                if (effective_color_dot(seat, static_cast<uint8_t>(c), lay).contains(x, y)) {
                    return HitTarget{HitKind::SeatColorDot, i, c};
                }
            }
        }
        if (lay.seat_rows[si].contains(x, y)) {
            return HitTarget{static_cast<HitKind>(static_cast<uint8_t>(HitKind::SeatRow0) + i), i, -1};
        }
    }
    if (lay.btn_mode_score.contains(x, y)) return HitTarget{HitKind::ModeScore, -1};
    if (lay.btn_mode_187.contains(x, y)) return HitTarget{HitKind::Mode187, -1};
    if (lay.btn_teams_ffa.contains(x, y)) return HitTarget{HitKind::TeamsFfa, -1};
    if (lay.btn_teams_mode.contains(x, y)) return HitTarget{HitKind::TeamsMode, -1};
    if (teams_mode_expanded_ || seat_teams_ != 0u) {
        for (int c = 0; c < 4; ++c) {
            if (lay.team1_swatches[static_cast<size_t>(c)].contains(x, y)) return HitTarget{HitKind::Team1Swatch, -1, c};
            if (lay.team2_swatches[static_cast<size_t>(c)].contains(x, y)) return HitTarget{HitKind::Team2Swatch, -1, c};
        }
    }
    if (lay.btn_fog_on.contains(x, y)) return HitTarget{HitKind::FogOn, -1};
    if (lay.btn_fog_off.contains(x, y)) return HitTarget{HitKind::FogOff, -1};
    if (can_change_lighting() && lay.btn_lighting.contains(x, y)) return HitTarget{HitKind::LightingBtn, -1};
    if (lay.btn_start.contains(x, y)) return HitTarget{HitKind::StartMatch, -1};
    return HitTarget{};
}

void MapSelect3D::on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) {
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        hub_chat_.on_modal_mouse_move(x, y, canvas_w, canvas_h);
        return;
    }
    const MapSelect3DLayout lay = current_layout(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;
    if (handle_color_popover_mouse_move(x, y, lay)) {
        return;
    }
    hovered_ = hit_test(x, y, lay);
    if (hub_enabled_ && !is_color_popover_open()) {
        hub_chat_.on_pill_mouse_move(x, y, compute_header_discord_pill(lay));
        if (chat_tab_ == MatchChatTab::Hub) {
            hub_chat_.on_mouse_move(x, y, lay.chat_hub_body, HubChatPanelStyle::EmbeddedInRoom);
        }
    }
}

bool MapSelect3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) {
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return hub_chat_.on_modal_mouse_down(x, y, button, canvas_w, canvas_h);
    }
    if (button != SDL_BUTTON_LEFT) return false;
    const MapSelect3DLayout lay = current_layout(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;

    if (handle_color_popover_mouse_down(x, y, lay)) {
        if (hub_enabled_) hub_chat_.set_input_focused(false);
        return true;
    }

    if (hub_enabled_) {
        const DiscordPillLayout pill = compute_header_discord_pill(lay);
        if (hub_chat_.on_pill_mouse_down(x, y, button, pill)) {
            focus_ = Focus::None;
            hub_chat_.set_input_focused(false);
            pressed_ = HitTarget{};
            return true;
        }
        if (chat_tab_ == MatchChatTab::Hub && lay.chat_hub_body.contains(x, y)) {
            focus_ = Focus::None;
            pressed_ = HitTarget{};
            return hub_chat_.on_mouse_down(x, y, button, lay.chat_hub_body, HubChatPanelStyle::EmbeddedInRoom);
        }
        hub_chat_.set_input_focused(false);
    }

    hovered_ = hit_test(x, y, lay);
    if (lighting_menu_open_ && hovered_.kind != HitKind::LightingOption && hovered_.kind != HitKind::LightingBtn) {
        lighting_menu_open_ = false;
        hovered_ = hit_test(x, y, lay);
    }
    pressed_ = hovered_;

    const bool was_title_focused = (focus_ == Focus::RoomTitle);
    if (hovered_.kind == HitKind::RoomTitleBox && leads_open_lobby()) {
        focus_ = Focus::RoomTitle;
        swallow_t_char_ = false;
        return true;
    }
    if (was_title_focused && room_title_dirty_) {
        room_title_debounce_sec_ = 0.0f;
    }
    if (hovered_.kind == HitKind::SearchBox) {
        focus_ = Focus::Search;
        swallow_t_char_ = false;
        return true;
    }
    if (hovered_.kind == HitKind::ChatInput || hovered_.kind == HitKind::ChatSend) {
        focus_ = Focus::Chat;
        swallow_t_char_ = false;
        return true;
    }
    focus_ = Focus::None;
    swallow_t_char_ = false;
    if (hovered_.kind == HitKind::SeatPaletteBtn) {
        return can_edit_custom_colors();
    }
    if (hovered_.kind == HitKind::Team1Swatch || hovered_.kind == HitKind::Team2Swatch) {
        if (!can_change_rules() || hovered_.sub_index < 0 || hovered_.sub_index >= 4) return false;
        const uint8_t seat = static_cast<uint8_t>(hovered_.sub_index);
        const uint8_t target_team = (hovered_.kind == HitKind::Team1Swatch) ? sim::kSeatTeam1 : sim::kSeatTeam2;
        const uint8_t active_mask = active_roster_mask();
        unsigned active_cnt = 0u;
        for (uint8_t s = 0u; s < 4u; ++s) active_cnt += (active_mask >> s) & 1u;
        if (active_cnt < 3u || ((active_mask >> seat) & 1u) == 0u) return false;
        const unsigned max_team = (active_cnt >= 4u) ? 3u : 2u;
        const uint8_t cleaned = sim::mask_seat_teams_to_roster(seat_teams_, active_mask);
        const bool already_on_team = (sim::seat_team_at(cleaned, seat) == target_team);
        if (!already_on_team && team_member_count(target_team) >= max_team) {
            pressed_ = HitTarget{};
            return false;
        }
        return true;
    }
    if (hovered_.kind == HitKind::SeatKick) {
        return can_kick_seat(static_cast<uint8_t>(hovered_.row_index));
    }
    if (hovered_.kind == HitKind::SeatColorDot) {
        return can_move_seat(static_cast<uint8_t>(hovered_.row_index), static_cast<uint8_t>(hovered_.sub_index));
    }
    if (hovered_.kind >= HitKind::SeatRow0 && hovered_.kind <= HitKind::SeatRow3) {
        const uint8_t seat = static_cast<uint8_t>(hovered_.row_index);
        if (locked_ || lobby_meta_.starting || is_guest() || seat >= 4) return false;
        if (room_.networked) {
            if (lobby_meta_.lobby) return !is_occupied_human(seat) && leads_open_lobby();
            return !room_.seats[seat].occupied && (room_.is_host || room_.leader);
        }
        return seat != local_seat_;
    }
    return hovered_.kind != HitKind::None;
}

MapSelect3DAction MapSelect3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) {
    MapSelect3DAction act{};
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_mouse_up(x, y, button, canvas_w, canvas_h));
    }
    if (button != SDL_BUTTON_LEFT) return act;
    const MapSelect3DLayout lay = current_layout(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;

    if (hub_enabled_ && !is_color_popover_open()) {
        const HubPanelAction pill_act = hub_chat_.on_pill_mouse_up(x, y, button, compute_header_discord_pill(lay));
        if (pill_act.kind != HubPanelActionKind::None) return translate_hub_action(pill_act);
        if (chat_tab_ == MatchChatTab::Hub) {
            const HubPanelAction hub_act = hub_chat_.on_mouse_up(x, y, button, lay.chat_hub_body,
                                                                 HubChatPanelStyle::EmbeddedInRoom);
            if (hub_act.kind != HubPanelActionKind::None) return translate_hub_action(hub_act);
        }
    }

    const HitTarget was = pressed_;
    pressed_ = HitTarget{};
    const HitTarget now = hit_test(x, y, lay);
    hovered_ = now;
    if (handle_color_popover_drag_end(was, x, y, lay, act)) {
        return act;
    }
    if (was.kind == HitKind::None || was != now) return act;

    if (handle_color_popover_mouse_up(now, act)) {
        return act;
    }

    switch (now.kind) {
        case HitKind::Back:
            act.kind = MapSelect3DActionKind::Back;
            return act;
        case HitKind::CopyCode:
            if (!lobby_meta_.room_code.empty()) {
                copy_feedback_until_ms_ = clock_ms_ + 2000.0;
                act.kind = MapSelect3DActionKind::CopyRoomCode;
                act.text = lobby_meta_.room_code;
            }
            return act;
        case HitKind::VisPublic:
            if (leads_open_lobby() && !lobby_meta_.is_public) {
                lobby_meta_.is_public = true;
                act.kind = MapSelect3DActionKind::VisibilityChanged;
                act.flag = true;
            }
            return act;
        case HitKind::VisPrivate:
            if (leads_open_lobby() && lobby_meta_.is_public) {
                lobby_meta_.is_public = false;
                act.kind = MapSelect3DActionKind::VisibilityChanged;
                act.flag = false;
            }
            return act;
        case HitKind::Tab0:
            set_category(MapCategory::Original);
            return act;
        case HitKind::Tab1:
            set_category(MapCategory::Community);
            return act;
        case HitKind::Tab2:
            set_category(MapCategory::Extended);
            return act;
        case HitKind::SearchClear:
            set_search_query("");
            focus_ = Focus::Search;
            return act;
        case HitKind::MapRow: {
            if (!can_change_map()) return act;
            if (now.row_index >= 0 && static_cast<size_t>(now.row_index) < filtered_indices_.size()) {
                selected_filtered_ = now.row_index;
                const MapCatalogEntry& chosen = entries_for(category_)[filtered_indices_[static_cast<size_t>(now.row_index)]];
                selected_full_path_ = chosen.full_path;
                selected_filename_lower_ = to_lower_ascii(chosen.filename);
                act.kind = MapSelect3DActionKind::MapChanged;
                act.text = chosen.filename;
            }
            return act;
        }
        case HitKind::ChatTabRoom:
            set_active_chat_tab(MatchChatTab::Room);
            return act;
        case HitKind::ChatTabHub:
            set_active_chat_tab(MatchChatTab::Hub);
            return act;
        case HitKind::ChatSend: {
            focus_ = Focus::Chat;
            return submit_room_chat();
        }
        case HitKind::SeatKick: {
            const uint8_t seat = static_cast<uint8_t>(now.row_index);
            if (can_kick_seat(seat)) {
                act.kind = MapSelect3DActionKind::KickSeat;
                act.seat = seat;
            }
            return act;
        }
        case HitKind::SeatColorDot: {
            const uint8_t from = static_cast<uint8_t>(now.row_index);
            const uint8_t to = static_cast<uint8_t>(now.sub_index);
            if (can_move_seat(from, to)) {
                act.kind = MapSelect3DActionKind::MoveSeat;
                act.seat = from;
                act.value = to;
            }
            return act;
        }
        case HitKind::SeatRow0:
        case HitKind::SeatRow1:
        case HitKind::SeatRow2:
        case HitKind::SeatRow3: {
            const uint8_t seat = static_cast<uint8_t>(now.row_index);
            if (locked_ || lobby_meta_.starting || is_guest() || seat >= 4) return act;
            if (room_.networked && lobby_meta_.lobby) {
                if (is_occupied_human(seat) || !leads_open_lobby()) return act;
                const uint8_t cur = static_cast<uint8_t>(lobby_meta_.seats[seat].plan);
                const uint8_t next = static_cast<uint8_t>((cur + 1u) % (net::kPlanKindLast + 1u));
                lobby_meta_.seats[seat].plan = static_cast<net::PlanKind>(next);
                const uint8_t masked = sim::mask_seat_teams_to_roster(seat_teams_, active_roster_mask());
                seat_teams_ = masked;
                lobby_meta_.seat_teams = masked;
                act.kind = MapSelect3DActionKind::SeatPlanChanged;
                act.seat = seat;
                act.value = next;
                return act;
            }
            if (room_.networked) {
                if (room_.seats[seat].occupied) return act;
                if (room_.is_host || room_.leader) {
                    const uint8_t next = static_cast<uint8_t>((static_cast<uint8_t>(seat_choices_[seat]) + 1u) % kSeatChoiceCount);
                    seat_choices_[seat] = static_cast<SeatChoice>(next);
                    seat_teams_ = sim::mask_seat_teams_to_roster(seat_teams_, active_roster_mask());
                    lobby_meta_.seat_teams = seat_teams_;
                    act.kind = MapSelect3DActionKind::SeatBotChanged;
                    act.seat = seat;
                    act.value = next;
                }
                return act;
            }
            if (seat == local_seat_) return act;
            const uint8_t next = static_cast<uint8_t>((static_cast<uint8_t>(seat_choices_[seat]) + 1u) % kSeatChoiceCount);
            seat_choices_[seat] = static_cast<SeatChoice>(next);
            seat_teams_ = sim::mask_seat_teams_to_roster(seat_teams_, active_roster_mask());
            lobby_meta_.seat_teams = seat_teams_;
            act.kind = MapSelect3DActionKind::SeatBotChanged;
            act.seat = seat;
            act.value = next;
            return act;
        }
        case HitKind::ModeScore:
            if (can_change_rules() && game_mode_ != 0) {
                game_mode_ = 0;
                act.kind = MapSelect3DActionKind::ModeChanged;
                act.value = 0;
            }
            return act;
        case HitKind::Mode187:
            if (can_change_rules() && game_mode_ != 1) {
                game_mode_ = 1;
                act.kind = MapSelect3DActionKind::ModeChanged;
                act.value = 1;
            }
            return act;
        case HitKind::TeamsFfa:
            if (can_change_rules()) {
                notice_.clear();
                teams_mode_expanded_ = false;
                if (seat_teams_ != 0u) {
                    seat_teams_ = 0u;
                    lobby_meta_.seat_teams = 0u;
                    act.kind = MapSelect3DActionKind::TeamsChanged;
                    act.value = 0u;
                }
            }
            return act;
        case HitKind::TeamsMode:
            if (can_change_rules()) {
                notice_.clear();
                teams_mode_expanded_ = true;
            }
            return act;
        case HitKind::Team1Swatch:
        case HitKind::Team2Swatch: {
            if ((!teams_mode_expanded_ && seat_teams_ == 0u) || !can_change_rules() ||
                now.sub_index < 0 || now.sub_index >= 4) return act;
            const uint8_t seat = static_cast<uint8_t>(now.sub_index);
            const uint8_t target_team = (now.kind == HitKind::Team1Swatch) ? sim::kSeatTeam1 : sim::kSeatTeam2;
            const uint8_t active_mask = active_roster_mask();
            unsigned active_cnt = 0u;
            for (uint8_t s = 0u; s < 4u; ++s) active_cnt += (active_mask >> s) & 1u;
            const unsigned max_team = (active_cnt >= 4u) ? 3u : 2u;
            const uint8_t cleaned = sim::mask_seat_teams_to_roster(seat_teams_, active_mask);
            const bool already_on_team = (sim::seat_team_at(cleaned, seat) == target_team);
            if (!already_on_team && team_member_count(target_team) >= max_team) return act;
            const uint8_t next = sim::toggle_seat_in_team(seat_teams_, seat, target_team, active_mask);
            if (next != seat_teams_) {
                notice_.clear();
                seat_teams_ = next;
                lobby_meta_.seat_teams = next;
                act.kind = MapSelect3DActionKind::TeamsChanged;
                act.value = next;
            }
            return act;
        }
        case HitKind::FogOn:
            if (can_change_rules() && (!fog_of_war_ || !explored_start_)) {
                set_fog_of_war(true, true);
                act.kind = MapSelect3DActionKind::FogChanged;
                act.flag = true;
            }
            return act;
        case HitKind::FogOff:
            if (can_change_rules() && fog_of_war_) {
                set_fog_of_war(false);
                act.kind = MapSelect3DActionKind::FogChanged;
                act.flag = false;
            }
            return act;
        case HitKind::LightingBtn:
            if (can_change_lighting()) {
                lighting_menu_open_ = !lighting_menu_open_;
            } else {
                lighting_menu_open_ = false;
            }
            return act;
        case HitKind::LightingOption:
            lighting_menu_open_ = false;
            if (!can_change_lighting()) return act;
            if (now.row_index >= 0 && now.row_index < static_cast<int32_t>(render3d::kLightingPresetCount)) {
                const auto chosen = static_cast<render3d::LightingPreset>(now.row_index);
                if (chosen != lighting_preset_) {
                    lighting_preset_ = chosen;
                    act.kind = MapSelect3DActionKind::LightingChanged;
                    act.value = static_cast<uint8_t>(chosen);
                    act.text = Renderer::lighting_preset_id(chosen);
                }
            }
            return act;
        case HitKind::StartMatch:
            return primary_action();
        default:
            return act;
    }
}

void MapSelect3D::on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) {
    if (wheel_y == 0 || (hub_enabled_ && hub_chat_.is_login_modal_open()) || is_color_popover_open()) return;
    const MapSelect3DLayout lay = current_layout(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;
    if (hub_enabled_ && chat_tab_ == MatchChatTab::Hub &&
        hub_chat_.on_mouse_wheel(wheel_y, x, y, lay.chat_hub_body, HubChatPanelStyle::EmbeddedInRoom)) {
        return;
    }
    if (lay.left_card.contains(x, y)) {
        scroll_px_ -= wheel_y * lay.map_row_h * 2;
        clamp_scroll(lay.map_list.h, lay.map_row_h);
    }
}

MapSelect3DAction MapSelect3D::on_key(SDL_Keycode key, uint16_t modifiers, bool repeat) {
    MapSelect3DAction act{};
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_key(key, repeat));
    }
    if (handle_color_popover_key(key, modifiers, repeat, act)) {
        return act;
    }
    if (lighting_menu_open_ && key == SDLK_ESCAPE) {
        lighting_menu_open_ = false;
        return act;
    }
    if (hub_enabled_ && chat_tab_ == MatchChatTab::Hub && hub_chat_.is_input_focused()) {
        return translate_hub_action(hub_chat_.on_key(key, modifiers, repeat));
    }
    const bool accel = (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;

    if (focus_ == Focus::Search) {
        if (key == SDLK_ESCAPE) {
            if (!search_query_.empty()) set_search_query("");
            else focus_ = Focus::None;
            return act;
        }
        if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            focus_ = Focus::None;
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            if (accel) set_search_query("");
            else if (!search_query_.empty()) {
                std::string next = search_query_;
                next.pop_back();
                set_search_query(next);
            }
            return act;
        }
        return act;
    }

    if (focus_ == Focus::RoomTitle) {
        if (key == SDLK_ESCAPE || key == SDLK_RETURN || key == SDLK_KP_ENTER) {
            focus_ = Focus::None;
            room_title_dirty_ = false;
            room_title_debounce_sec_ = 0.0f;
            if (leads_open_lobby()) {
                const std::string clean = net::sanitize_room_title(room_title_input_);
                room_title_input_ = clean;
                if (clean != lobby_meta_.room_title) {
                    lobby_meta_.room_title = clean;
                    act.kind = MapSelect3DActionKind::RoomTitleChanged;
                    act.text = clean;
                }
            }
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            if (accel) {
                room_title_input_.clear();
            } else if (!room_title_input_.empty()) {
                // Pop one UTF-8 code point cleanly
                while (!room_title_input_.empty()) {
                    const uint8_t b = static_cast<uint8_t>(room_title_input_.back());
                    room_title_input_.pop_back();
                    if ((b & 0xC0u) != 0x80u) break;
                }
            }
            room_title_dirty_ = true;
            room_title_debounce_sec_ = 0.5f;
            return act;
        }
        return act;
    }

    if (focus_ == Focus::Chat) {
        if (key == SDLK_ESCAPE) {
            focus_ = Focus::None;
            swallow_t_char_ = false;
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            swallow_t_char_ = false;
            if (accel) chat_input_.clear();
            else if (!chat_input_.empty()) chat_input_.pop_back();
            return act;
        }
        if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
            swallow_t_char_ = false;
            return submit_room_chat();
        }
        return act;
    }

    // Unfocused screen navigation keys.
    if (!repeat && key == SDLK_T && !accel && (modifiers & SDL_KMOD_ALT) == 0) {
        chat_tab_ = MatchChatTab::Room;
        focus_ = Focus::Chat;
        swallow_t_char_ = true;
        return act;
    }
    if (!repeat && key == SDLK_ESCAPE) {
        act.kind = MapSelect3DActionKind::Back;
        return act;
    }
    if ((key == SDLK_UP || key == SDLK_DOWN) && can_change_map() && !filtered_indices_.empty()) {
        const int32_t count = static_cast<int32_t>(filtered_indices_.size());
        const int32_t cur = std::clamp(selected_filtered_, 0, count - 1);
        const int32_t next = (cur + (key == SDLK_DOWN ? 1 : count - 1)) % count;
        selected_filtered_ = next;
        const MapCatalogEntry& chosen = entries_for(category_)[filtered_indices_[static_cast<size_t>(next)]];
        selected_full_path_ = chosen.full_path;
        selected_filename_lower_ = to_lower_ascii(chosen.filename);
        ensure_selected_visible(last_list_h_, last_row_h_);
        act.kind = MapSelect3DActionKind::MapChanged;
        act.text = chosen.filename;
        return act;
    }
    if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) return primary_action();
    return act;
}

MapSelect3DAction MapSelect3D::primary_action() const {
    MapSelect3DAction act{};
    if (can_toggle_ready()) {
        act.kind = MapSelect3DActionKind::SetReady;
        act.flag = !lobby_meta_.seats[room_.my_seat].is_ready;
    } else if (can_start_match()) {
        act.kind = MapSelect3DActionKind::StartMatch;
        const std::string local_path = selected_map_path();
        act.text = !local_path.empty() ? local_path : selected_map_filename();
        return act;
    }
    return act;
}

void MapSelect3D::on_text(const std::string& text) {
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) return;
    if (handle_color_popover_text(text)) return;
    if (hub_enabled_ && chat_tab_ == MatchChatTab::Hub && hub_chat_.is_input_focused()) {
        hub_chat_.on_text(text);
        return;
    }
    if (focus_ == Focus::None) return;
    if (focus_ == Focus::Chat && swallow_t_char_ && (text == "t" || text == "T")) {
        swallow_t_char_ = false;
        return;
    }
    swallow_t_char_ = false;

    if (focus_ == Focus::RoomTitle) {
        std::vector<uint32_t> cur_pts;
        net::decode_utf8(room_title_input_, cur_pts);
        std::vector<uint32_t> add_pts;
        if (!net::decode_utf8(text, add_pts)) return;
        bool added = false;
        for (const uint32_t cp : add_pts) {
            if (!net::is_name_code_point(cp) || cp == '<' || cp == '>') continue;
            if (cur_pts.size() >= net::kMaxRoomTitleChars) break;
            std::string piece;
            net::append_utf8(piece, cp);
            if (room_title_input_.size() + piece.size() > net::kMaxRoomTitleBytes) break;
            room_title_input_ += piece;
            cur_pts.push_back(cp);
            added = true;
        }
        if (added) {
            room_title_dirty_ = true;
            room_title_debounce_sec_ = 0.5f;
        }
        return;
    }

    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c > 0x7E) continue;
        if (focus_ == Focus::Search) {
            if (search_query_.size() < 48) {
                std::string next = search_query_;
                next.push_back(static_cast<char>(c));
                set_search_query(next);
            }
        } else if (focus_ == Focus::Chat) {
            if (chat_input_.size() < 100) {
                chat_input_.push_back(static_cast<char>(c));
            }
        }
    }
}

}  // namespace ants::app::ui_3d
