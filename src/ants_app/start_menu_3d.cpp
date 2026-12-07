#include "ants_app/start_menu_3d.hpp"

#include <algorithm>
#include <cmath>

#include "ants_app/text_layout.hpp"

namespace ants::app::ui_3d {

namespace {

bool is_primary_sub_button(MenuId id) noexcept {
    return id == MenuId::Host || id == MenuId::Join || id == MenuId::Continue || id == MenuId::EnterRoom;
}

}  // namespace

std::string StartMenu3D::asset_path(const char* rel) const {
    if (rel == nullptr) return {};
    return data_root_.empty() ? std::string(rel) : (data_root_ + rel);
}

StartMenuAction StartMenu3D::translate_hub_action(const HubPanelAction& act) {
    switch (act.kind) {
        case HubPanelActionKind::SendHubChat:
            pending_hub_chat_ = act.text;
            return StartMenuAction::SendHubChat;
        case HubPanelActionKind::SignInWithDiscord:
            return StartMenuAction::SignInWithDiscord;
        case HubPanelActionKind::SignOut:
            return StartMenuAction::SignOutDiscord;
        case HubPanelActionKind::ReopenLoginBrowser:
            return StartMenuAction::ReopenDiscordLogin;
        case HubPanelActionKind::CancelLogin:
            return StartMenuAction::CancelDiscordLogin;
        case HubPanelActionKind::None:
            break;
    }
    return StartMenuAction::None;
}

void StartMenu3D::enter(const StartMenu& menu, bool animate) noexcept {
    last_panel_ = menu.panel();
    hovered_main_ = MainButtonId::Count;
    pressed_main_ = MainButtonId::Count;
    sub_pressed_ = MenuId::None;
    hover_glow_.fill(0.0f);
    hub_chat_.set_input_focused(false);
    selected_main_ = menu.rejoin().has_value() ? MainButtonId::Rejoin : MainButtonId::SinglePlayer;
    main_since_ms_ = clock_ms_;
    logo_particles_.reset(true);
    if (animate) transition_.trigger(-1.0f);
    else transition_.snap_complete();
}

void StartMenu3D::update(float dt_seconds, const StartMenu& menu) noexcept {
    const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
    clock_ms_ += static_cast<double>(dt) * 1000.0;
    pulse_sec_ += dt;
    transition_.update(dt);
    if (online_hub_enabled_) {
        hub_chat_.update(dt);
    }
    if (menu.panel() == MenuPanel::Main) {
        logo_particles_.update(dt);
    }

    if (menu.panel() != last_panel_) {
        const float dir = (menu.panel() == MenuPanel::Main) ? -1.0f : 1.0f;
        last_panel_ = menu.panel();
        pressed_main_ = MainButtonId::Count;
        sub_pressed_ = MenuId::None;
        hub_chat_.set_input_focused(false);
        if (menu.panel() == MenuPanel::Main) {
            main_since_ms_ = clock_ms_;
            ensure_valid_main_selection(menu);
        }
        transition_.trigger(dir);
    }

    // Smooth hover/selection glow interpolation (~130 ms response).
    const float rate = dt * 8.0f;
    for (size_t i = 0; i < kMainCount; ++i) {
        const MainButtonId id = static_cast<MainButtonId>(i);
        const bool lit = (menu.panel() == MenuPanel::Main) && !hub_chat_.is_input_focused() &&
                         (hovered_main_ == id || selected_main_ == id);
        const float target = lit ? 1.0f : 0.0f;
        if (hover_glow_[i] < target) hover_glow_[i] = std::min(target, hover_glow_[i] + rate);
        else if (hover_glow_[i] > target) hover_glow_[i] = std::max(target, hover_glow_[i] - rate);
    }
}

std::vector<MainButtonId> StartMenu3D::visible_main_ids(const StartMenu& menu) const {
    std::vector<MainButtonId> ids;
    ids.reserve(kMainCount);
    if (menu.rejoin().has_value()) ids.push_back(MainButtonId::Rejoin);
    ids.push_back(MainButtonId::SinglePlayer);
    if (online_hub_enabled_) ids.push_back(MainButtonId::OnlineLobbies);
    ids.push_back(MainButtonId::HostOnline);
    ids.push_back(MainButtonId::JoinWithCode);
    ids.push_back(MainButtonId::Options);
    ids.push_back(MainButtonId::Quit);
    return ids;
}

void StartMenu3D::ensure_valid_main_selection(const StartMenu& menu) noexcept {
    if (selected_main_ == MainButtonId::Rejoin && !menu.rejoin().has_value()) {
        selected_main_ = MainButtonId::SinglePlayer;
    }
    if (selected_main_ == MainButtonId::OnlineLobbies && !online_hub_enabled_) {
        selected_main_ = MainButtonId::SinglePlayer;
    }
}

void StartMenu3D::compute_hub_layout(int32_t canvas_w, int32_t canvas_h,
                                     DiscordPillLayout& out_pill,
                                     LayoutRect& out_panel,
                                     const IRenderer* metrics) const noexcept {
    const int32_t margin_r = std::max(14, canvas_w / 52);
    const int32_t pill_h = std::clamp(canvas_h / 16, 28, 36);
    out_pill = hub_chat_.compute_discord_pill(canvas_w - margin_r, 14, pill_h, false, metrics);

    const int32_t panel_w = std::clamp((canvas_w * 45) / 100, 300, 520);
    const int32_t panel_x = std::max(canvas_w / 2, canvas_w - panel_w - margin_r);
    const int32_t panel_y = out_pill.pill.bottom() + 10;
    const int32_t panel_h = std::max(220, canvas_h - panel_y - 28);
    out_panel = LayoutRect{panel_x, panel_y, canvas_w - margin_r - panel_x, panel_h};
}

void StartMenu3D::compute_main_layout(int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                                      LayoutRect& out_logo,
                                      std::vector<MainButtonLayout>& out_buttons,
                                      LayoutRect& out_notice,
                                      LayoutRect& out_version_pill) const {
    out_buttons.clear();
    out_notice = LayoutRect{};

    const int32_t left_x = std::max(28, canvas_w / 22);
    const int32_t stack_w = std::clamp((canvas_w * 26) / 100, 210, 290);
    const int32_t logo_w = std::clamp((canvas_w * 32) / 100, 240, 360);
    const int32_t logo_h = (logo_w * (online_hub_enabled_ ? 36 : 40)) / 100;
    const int32_t logo_y = std::max(16, (canvas_h * (online_hub_enabled_ ? 5 : 7)) / 100);
    out_logo = LayoutRect{left_x - 4, logo_y, logo_w, logo_h};

    const bool has_rejoin = menu.rejoin().has_value();
    const int32_t primary_h = std::clamp(canvas_h / 12, 36, 46);
    const int32_t btn_h = std::clamp(canvas_h / (online_hub_enabled_ ? 15 : 14), 30, 39);
    const int32_t gap = std::clamp(canvas_h / (online_hub_enabled_ ? 64 : 54), 6, 11);

    const int32_t secondary_count = online_hub_enabled_ ? 5 : 4;
    int32_t y = out_logo.bottom() + std::clamp(canvas_h / 28, 12, 24);
    const int32_t total_stack_h = (has_rejoin ? (btn_h + gap) : 0) + primary_h + gap +
                                  secondary_count * (btn_h + gap) - gap;
    const int32_t max_bottom = canvas_h - 38;
    if (y + total_stack_h > max_bottom) {
        y = std::max(out_logo.bottom() + 8, max_bottom - total_stack_h);
    }

    if (has_rejoin) {
        const std::string code_label = "Rejoin (" + room_code_display(menu.rejoin()->room) + ")";
        out_buttons.push_back(MainButtonLayout{MainButtonId::Rejoin, LayoutRect{left_x, y, stack_w, btn_h},
                                               code_label, {}, false, true, false, false, {}});
        y += btn_h + gap;
    }

    out_buttons.push_back(MainButtonLayout{MainButtonId::SinglePlayer, LayoutRect{left_x, y, stack_w, primary_h},
                                           "Play Offline", {}, true, false, false, false, {}});
    y += primary_h + gap + 2;

    if (online_hub_enabled_) {
        const std::string badge = (open_lobby_count_ > 0u)
            ? (std::to_string(open_lobby_count_) + " Open")
            : std::string("Browse");
        out_buttons.push_back(MainButtonLayout{MainButtonId::OnlineLobbies, LayoutRect{left_x, y, stack_w, btn_h},
                                               "Online Lobbies", {}, false, false, false, true, badge});
        y += btn_h + gap;
    }

    out_buttons.push_back(MainButtonLayout{MainButtonId::HostOnline, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Host Online", {}, false, false, false, false, {}});
    y += btn_h + gap;

    out_buttons.push_back(MainButtonLayout{MainButtonId::JoinWithCode, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Join with Code", {}, false, false, false, false, {}});
    y += btn_h + gap;

    out_buttons.push_back(MainButtonLayout{MainButtonId::Options, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Options", {}, false, false, false, false, {}});
    y += btn_h + gap;

    out_buttons.push_back(MainButtonLayout{MainButtonId::Quit, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Quit", {}, false, false, true, false, {}});
    y += btn_h + gap;

    if (!menu.message().empty()) {
        const int32_t notice_w = std::min(canvas_w - left_x * 2, stack_w + 90);
        out_notice = LayoutRect{left_x, std::min(y + 4, canvas_h - 54), notice_w, 34};
    }

    const int32_t pill_w = 104;
    const int32_t pill_h = 24;
    out_version_pill = LayoutRect{canvas_w - pill_w - 14, canvas_h - pill_h - 12, pill_w, pill_h};
}

void StartMenu3D::compute_subpanel_layout(int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                                          LayoutRect& out_card,
                                          std::string& out_title,
                                          std::vector<SubControlLayout>& out_controls,
                                          std::string& out_hint,
                                          std::string& out_server) const {
    out_controls.clear();
    out_title.clear();
    out_hint.clear();
    out_server.clear();

    const std::vector<MenuElement> elems = menu.elements();
    const int32_t card_w = std::clamp((canvas_w * 52) / 100, 420, 540);
    const int32_t pad_x = 24;
    const int32_t inner_w = card_w - pad_x * 2;

    struct RowEntry {
        MenuElement elem;
        bool has_portrait{false};
        uint8_t portrait_team{0};
    };
    std::vector<RowEntry> rows;
    bool pending_portrait = false;
    uint8_t pending_team = 0;

    for (const MenuElement& e : elems) {
        if (e.kind == MenuKind::Title) {
            out_title = e.text;
            continue;
        }
        if (e.group == MenuGroup::Bottom && e.kind == MenuKind::Text) {
            if (e.text.rfind("Server:", 0) == 0) out_server = e.text;
            else if (out_hint.empty()) out_hint = e.text;
            continue;
        }
        if (e.kind == MenuKind::Portrait) {
            pending_portrait = true;
            pending_team = e.team;
            continue;
        }
        if (e.kind == MenuKind::Cycler && !rows.empty() &&
            rows.back().elem.kind == MenuKind::Text &&
            rows.back().elem.id == MenuId::None &&
            !rows.back().elem.centered) {
            MenuElement merged = e;
            if (merged.text.empty()) merged.text = rows.back().elem.text;
            const bool had_portrait = rows.back().has_portrait || pending_portrait;
            const uint8_t team = rows.back().has_portrait ? rows.back().portrait_team : pending_team;
            rows.pop_back();
            pending_portrait = false;
            rows.push_back(RowEntry{std::move(merged), had_portrait, team});
            continue;
        }
        if (e.kind == MenuKind::Field && !rows.empty() &&
            rows.back().elem.kind == MenuKind::Text &&
            rows.back().elem.id == MenuId::None &&
            !rows.back().elem.centered) {
            rows.pop_back();
        }
        RowEntry entry{e, pending_portrait, pending_team};
        pending_portrait = false;
        rows.push_back(std::move(entry));
    }

    auto row_height = [](const MenuElement& e) -> int32_t {
        switch (e.kind) {
            case MenuKind::Code:   return 54;
            case MenuKind::Notice: return 34;
            case MenuKind::Text:   return 20;
            case MenuKind::Field:  return 34;
            case MenuKind::Cycler: return 34;
            case MenuKind::Button: return is_primary_sub_button(e.id) ? 40 : 34;
            default:               return 28;
        }
    };

    const int32_t header_h = 50;
    const int32_t footer_h = (!out_server.empty() || !out_hint.empty()) ? 38 : 16;
    const int32_t base_gap = 7;
    int32_t content_h = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        content_h += row_height(rows[i].elem);
        if (i + 1 < rows.size()) content_h += base_gap;
    }
    const int32_t card_h = std::min(canvas_h - 32, header_h + content_h + footer_h + 18);
    const int32_t card_x = (canvas_w - card_w) / 2;
    const int32_t card_y = (canvas_h - card_h) / 2;
    out_card = LayoutRect{card_x, card_y, card_w, card_h};

    int32_t cur_y = card_y + header_h + 8;
    const int32_t max_y = card_y + card_h - footer_h - 4;
    const int32_t avail_h = std::max(80, max_y - cur_y);
    const float compress = (content_h > avail_h && content_h > 0) ? (static_cast<float>(avail_h) / static_cast<float>(content_h)) : 1.0f;

    std::vector<int32_t> heights(rows.size(), 20);
    int32_t gap = std::max(3, static_cast<int32_t>(std::floor(static_cast<float>(base_gap) * compress)));
    int32_t total_h = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const int32_t base_h = row_height(rows[i].elem);
        const int32_t min_h = (rows[i].elem.kind == MenuKind::Text) ? 16 : 20;
        heights[i] = std::max(min_h, static_cast<int32_t>(std::floor(static_cast<float>(base_h) * compress)));
        total_h += heights[i];
        if (i + 1 < rows.size()) total_h += gap;
    }
    if (total_h > avail_h && rows.size() > 1) {
        const int32_t gaps = static_cast<int32_t>(rows.size() - 1);
        const int32_t reducible_gap = std::max(0, gap - 2) * gaps;
        const int32_t shrink_gap = std::min(total_h - avail_h, reducible_gap);
        if (shrink_gap > 0) {
            gap = std::max(2, gap - (shrink_gap + gaps - 1) / gaps);
            total_h = 0;
            for (size_t i = 0; i < rows.size(); ++i) {
                total_h += heights[i] + (i + 1 < rows.size() ? gap : 0);
            }
        }
    }
    if (total_h > avail_h && !rows.empty()) {
        int32_t excess = total_h - avail_h;
        for (size_t pass = 0; pass < 16 && excess > 0; ++pass) {
            bool shrunk_any = false;
            for (size_t i = 0; i < rows.size() && excess > 0; ++i) {
                const int32_t hard_min = (rows[i].elem.kind == MenuKind::Text) ? 14 : 18;
                if (heights[i] > hard_min) {
                    --heights[i];
                    --excess;
                    shrunk_any = true;
                }
            }
            if (!shrunk_any) break;
        }
    }

    for (size_t i = 0; i < rows.size(); ++i) {
        const RowEntry& r = rows[i];
        const int32_t h = heights[i];

        SubControlLayout ctrl{};
        ctrl.id = r.elem.id;
        ctrl.kind = r.elem.kind;
        ctrl.rect = LayoutRect{card_x + pad_x, cur_y, inner_w, h};
        ctrl.text = r.elem.text;
        ctrl.value = r.elem.value;
        ctrl.tone = r.elem.tone;
        ctrl.selected = r.elem.selected;
        ctrl.pressed = r.elem.pressed;
        ctrl.caret = r.elem.caret;
        ctrl.all_selected = r.elem.all_selected;
        ctrl.team = r.has_portrait ? r.portrait_team : uint8_t{255};
        ctrl.primary = (r.elem.kind == MenuKind::Button && is_primary_sub_button(r.elem.id));
        out_controls.push_back(std::move(ctrl));
        cur_y += h + gap;
    }
}

void StartMenu3D::open_start_menu_panel(StartMenu& menu, MenuId trigger_id) {
    MenuElement el{};
    if (!menu.find_element(trigger_id, el)) return;
    const int32_t cx = el.rect.x + el.rect.w / 2;
    const int32_t cy = el.rect.y + el.rect.h / 2;
    menu.on_mouse_move(cx, cy);
    menu.on_mouse_down(cx, cy, SDL_BUTTON_LEFT);
    menu.on_mouse_up(cx, cy, SDL_BUTTON_LEFT);
}

StartMenuAction StartMenu3D::activate_main_button(MainButtonId id, StartMenu& menu) {
    switch (id) {
        case MainButtonId::Rejoin:
            open_start_menu_panel(menu, MenuId::Rejoin);
            return StartMenuAction::None;
        case MainButtonId::SinglePlayer:
            return StartMenuAction::EnterSingleMapSelect;
        case MainButtonId::OnlineLobbies:
            return StartMenuAction::OpenOnlineLobbies;
        case MainButtonId::HostOnline:
            open_start_menu_panel(menu, MenuId::HostOnline);
            return StartMenuAction::None;
        case MainButtonId::JoinWithCode:
            open_start_menu_panel(menu, MenuId::JoinWithCode);
            return StartMenuAction::None;
        case MainButtonId::Options:
            return StartMenuAction::OpenOptions;
        case MainButtonId::Quit:
            return StartMenuAction::Quit;
        case MainButtonId::Count:
            break;
    }
    return StartMenuAction::None;
}

bool StartMenu3D::forward_subpanel_mouse(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h,
                                         StartMenu& menu, uint8_t event_kind, uint8_t button) {
    LayoutRect card{};
    std::string title, hint, server;
    std::vector<SubControlLayout> controls;
    compute_subpanel_layout(canvas_w, canvas_h, menu, card, title, controls, hint, server);

    MenuId hit = MenuId::None;
    for (const SubControlLayout& c : controls) {
        if (c.id != MenuId::None && c.rect.contains(x, y)) {
            hit = c.id;
            break;
        }
    }

    int32_t tx = -100;
    int32_t ty = -100;
    if (hit != MenuId::None) {
        MenuElement orig{};
        if (menu.find_element(hit, orig)) {
            tx = orig.rect.x + orig.rect.w / 2;
            ty = orig.rect.y + orig.rect.h / 2;
        }
    }

    if (event_kind == 0) {
        menu.on_mouse_move(tx, ty);
        return hit != MenuId::None;
    }
    if (event_kind == 1) {
        menu.on_mouse_move(tx, ty);
        sub_pressed_ = hit;
        return menu.on_mouse_down(tx, ty, button);
    }
    menu.on_mouse_move(tx, ty);
    menu.on_mouse_up(tx, ty, button);
    sub_pressed_ = MenuId::None;
    return hit != MenuId::None;
}

void StartMenu3D::emit_button_burst(MainButtonId id, const std::vector<MainButtonLayout>& buttons,
                                    bool press_kick) noexcept {
    if (id == MainButtonId::Count) return;
    BurstTheme theme = BurstTheme::Gold;
    if (id == MainButtonId::SinglePlayer || id == MainButtonId::OnlineLobbies) {
        theme = BurstTheme::Emerald;
    } else if (id == MainButtonId::Quit) {
        theme = BurstTheme::Terracotta;
    }
    for (const MainButtonLayout& b : buttons) {
        if (b.id == id) {
            const LayoutRect shifted{b.rect.x + hover_nudge_px(id), b.rect.y + press_sink_px(id),
                                     b.rect.w, b.rect.h};
            logo_particles_.emit_burst(shifted, press_kick ? 13u : 8u, press_kick, theme);
            return;
        }
    }
}

void StartMenu3D::emit_button_burst_for_id(MainButtonId id, const StartMenu& menu, bool press_kick) {
    if (id == MainButtonId::Count || last_canvas_w_ <= 0 || last_canvas_h_ <= 0) return;
    LayoutRect logo{}, notice{}, ver{};
    std::vector<MainButtonLayout> buttons;
    compute_main_layout(last_canvas_w_, last_canvas_h_, menu, logo, buttons, notice, ver);
    emit_button_burst(id, buttons, press_kick);
}

void StartMenu3D::on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h, StartMenu& menu) {
    if (canvas_w > 0 && canvas_h > 0) {
        last_canvas_w_ = canvas_w;
        last_canvas_h_ = canvas_h;
    }
    if (online_hub_enabled_ && hub_chat_.is_login_modal_open()) {
        hub_chat_.on_modal_mouse_move(x, y, canvas_w, canvas_h);
        return;
    }
    if (menu.panel() != MenuPanel::Main) {
        forward_subpanel_mouse(x, y, canvas_w, canvas_h, menu, 0, 0);
        return;
    }

    if (online_hub_enabled_) {
        DiscordPillLayout pill{};
        LayoutRect panel{};
        compute_hub_layout(canvas_w, canvas_h, pill, panel);
        hub_chat_.on_pill_mouse_move(x, y, pill);
        hub_chat_.on_mouse_move(x, y, panel, HubChatPanelStyle::DockedCard);
    }

    LayoutRect logo{}, notice{}, ver{};
    std::vector<MainButtonLayout> buttons;
    compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver);

    const MainButtonId prev_hovered = hovered_main_;
    const MainButtonId prev_selected = selected_main_;
    hovered_main_ = MainButtonId::Count;
    for (const MainButtonLayout& b : buttons) {
        if (b.rect.contains(x, y)) {
            hovered_main_ = b.id;
            selected_main_ = b.id;
            break;
        }
    }
    if (hovered_main_ != MainButtonId::Count &&
        (hovered_main_ != prev_hovered || selected_main_ != prev_selected)) {
        emit_button_burst(hovered_main_, buttons, false);
    }
}

bool StartMenu3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h, StartMenu& menu) {
    if (canvas_w > 0 && canvas_h > 0) {
        last_canvas_w_ = canvas_w;
        last_canvas_h_ = canvas_h;
    }
    if (online_hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return hub_chat_.on_modal_mouse_down(x, y, button, canvas_w, canvas_h);
    }
    if (menu.panel() != MenuPanel::Main) {
        return forward_subpanel_mouse(x, y, canvas_w, canvas_h, menu, 1, button);
    }
    if (button != SDL_BUTTON_LEFT) return false;

    if (online_hub_enabled_) {
        DiscordPillLayout pill{};
        LayoutRect panel{};
        compute_hub_layout(canvas_w, canvas_h, pill, panel);
        if (hub_chat_.on_pill_mouse_down(x, y, button, pill)) {
            pressed_main_ = MainButtonId::Count;
            hub_chat_.set_input_focused(false);
            return true;
        }
        if (panel.contains(x, y)) {
            pressed_main_ = MainButtonId::Count;
            return hub_chat_.on_mouse_down(x, y, button, panel, HubChatPanelStyle::DockedCard);
        }
        hub_chat_.set_input_focused(false);
    }

    LayoutRect logo{}, notice{}, ver{};
    std::vector<MainButtonLayout> buttons;
    compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver);

    pressed_main_ = MainButtonId::Count;
    for (const MainButtonLayout& b : buttons) {
        if (b.rect.contains(x, y)) {
            hovered_main_ = b.id;
            selected_main_ = b.id;
            pressed_main_ = b.id;
            emit_button_burst(b.id, buttons, true);
            return true;
        }
    }
    return false;
}

StartMenuAction StartMenu3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h, StartMenu& menu) {
    if (canvas_w > 0 && canvas_h > 0) {
        last_canvas_w_ = canvas_w;
        last_canvas_h_ = canvas_h;
    }
    if (online_hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_mouse_up(x, y, button, canvas_w, canvas_h));
    }
    if (menu.panel() != MenuPanel::Main) {
        forward_subpanel_mouse(x, y, canvas_w, canvas_h, menu, 2, button);
        return StartMenuAction::None;
    }
    if (button != SDL_BUTTON_LEFT) return StartMenuAction::None;

    if (online_hub_enabled_) {
        DiscordPillLayout pill{};
        LayoutRect panel{};
        compute_hub_layout(canvas_w, canvas_h, pill, panel);
        const HubPanelAction pill_act = hub_chat_.on_pill_mouse_up(x, y, button, pill);
        if (pill_act.kind != HubPanelActionKind::None) return translate_hub_action(pill_act);
        const HubPanelAction hub_act = hub_chat_.on_mouse_up(x, y, button, panel, HubChatPanelStyle::DockedCard);
        if (hub_act.kind != HubPanelActionKind::None) return translate_hub_action(hub_act);
    }

    const MainButtonId was_pressed = pressed_main_;
    pressed_main_ = MainButtonId::Count;
    if (was_pressed == MainButtonId::Count) return StartMenuAction::None;

    LayoutRect logo{}, notice{}, ver{};
    std::vector<MainButtonLayout> buttons;
    compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver);
    for (const MainButtonLayout& b : buttons) {
        if (b.id == was_pressed && b.rect.contains(x, y)) {
            return activate_main_button(was_pressed, menu);
        }
    }
    return StartMenuAction::None;
}

void StartMenu3D::on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h,
                                 const StartMenu& menu) {
    if (wheel_y == 0 || !online_hub_enabled_ || menu.panel() != MenuPanel::Main || hub_chat_.is_login_modal_open()) {
        return;
    }
    DiscordPillLayout pill{};
    LayoutRect panel{};
    compute_hub_layout(canvas_w, canvas_h, pill, panel);
    hub_chat_.on_mouse_wheel(wheel_y, x, y, panel, HubChatPanelStyle::DockedCard);
}

StartMenuAction StartMenu3D::on_key(SDL_Keycode key, uint16_t modifiers, bool repeat, StartMenu& menu) {
    if (online_hub_enabled_ && hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_key(key, repeat));
    }
    if (menu.panel() != MenuPanel::Main) {
        menu.on_key(key, modifiers, repeat);
        return StartMenuAction::None;
    }
    if (online_hub_enabled_ && hub_chat_.is_input_focused()) {
        return translate_hub_action(hub_chat_.on_key(key, modifiers, repeat));
    }

    const std::vector<MainButtonId> ids = visible_main_ids(menu);
    if (ids.empty()) return StartMenuAction::None;
    ensure_valid_main_selection(menu);

    auto find_index = [&]() -> size_t {
        for (size_t i = 0; i < ids.size(); ++i) {
            if (ids[i] == selected_main_) return i;
        }
        return 0;
    };

    if (key == SDLK_UP || (key == SDLK_TAB && (modifiers & KMOD_SHIFT) != 0)) {
        const MainButtonId prev = selected_main_;
        const size_t idx = find_index();
        selected_main_ = ids[(idx + ids.size() - 1) % ids.size()];
        if (selected_main_ != prev) emit_button_burst_for_id(selected_main_, menu, false);
        return StartMenuAction::None;
    }
    if (key == SDLK_DOWN || key == SDLK_TAB) {
        const MainButtonId prev = selected_main_;
        const size_t idx = find_index();
        selected_main_ = ids[(idx + 1) % ids.size()];
        if (selected_main_ != prev) emit_button_burst_for_id(selected_main_, menu, false);
        return StartMenuAction::None;
    }
    if (repeat) return StartMenuAction::None;

    const bool settled = (clock_ms_ - main_since_ms_) >= static_cast<double>(StartMenu::kSettleMs);
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_SPACE) {
        if (!settled) return StartMenuAction::None;
        emit_button_burst_for_id(selected_main_, menu, true);
        return activate_main_button(selected_main_, menu);
    }
    if (key == SDLK_ESCAPE) {
        if (!settled) return StartMenuAction::None;
        return StartMenuAction::Quit;
    }
    return StartMenuAction::None;
}

void StartMenu3D::on_text(const std::string& text, StartMenu& menu) {
    if (online_hub_enabled_ && hub_chat_.is_login_modal_open()) return;
    if (menu.panel() != MenuPanel::Main) {
        menu.on_text(text);
        return;
    }
    if (online_hub_enabled_ && hub_chat_.is_input_focused()) {
        hub_chat_.on_text(text);
    }
}

}  // namespace ants::app::ui_3d
