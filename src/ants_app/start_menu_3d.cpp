#include "ants_app/start_menu_3d.hpp"

#include <algorithm>
#include <cmath>

#include "ants_app/text_layout.hpp"

namespace ants::app::ui_3d {

namespace {

bool is_primary_sub_button(MenuId id) noexcept {
    return id == MenuId::Host || id == MenuId::Join || id == MenuId::Continue || id == MenuId::EnterRoom;
}

bool is_subpanel_field(MenuId id) noexcept {
    return id == MenuId::Name || id == MenuId::Code || id == MenuId::HostName || id == MenuId::SingleName;
}

std::string trim_ascii_spaces(std::string s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1u);
}

}  // namespace

void StartMenu3D::set_signed_in_identity(bool signed_in, std::string display_name) {
    std::string trimmed = trim_ascii_spaces(std::move(display_name));
    if (signed_in && !trimmed.empty()) {
        signed_in_identity_ = true;
        signed_in_name_ = std::move(trimmed);
        if (sub_selected_ == MenuId::HostName) sub_selected_ = MenuId::HostVisibility;
        else if (sub_selected_ == MenuId::Name) sub_selected_ = MenuId::Code;
    } else {
        signed_in_identity_ = false;
        signed_in_name_.clear();
    }
}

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
    sub_selected_ = MenuId::None;
    sub_pressed_ = MenuId::None;
    vis_hovered_ = VisibilitySeg::None;
    vis_pressed_ = VisibilitySeg::None;
    hover_glow_.fill(0.0f);
    hub_chat_.set_input_focused(false);
    selected_main_ = menu.rejoin().has_value() ? MainButtonId::Rejoin : MainButtonId::SinglePlayer;
    if (menu.panel() == MenuPanel::Host || menu.panel() == MenuPanel::Join) {
        sub_selected_ = effective_sub_selected(menu);
    }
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
        ensure_valid_main_selection(menu);
    }

    if (menu.panel() != last_panel_) {
        const float dir = (menu.panel() == MenuPanel::Main) ? -1.0f : 1.0f;
        last_panel_ = menu.panel();
        pressed_main_ = MainButtonId::Count;
        sub_selected_ = MenuId::None;
        sub_pressed_ = MenuId::None;
        vis_hovered_ = VisibilitySeg::None;
        vis_pressed_ = VisibilitySeg::None;
        hub_chat_.set_input_focused(false);
        if (menu.panel() == MenuPanel::Main) {
            main_since_ms_ = clock_ms_;
            ensure_valid_main_selection(menu);
        } else if (menu.panel() == MenuPanel::Host || menu.panel() == MenuPanel::Join) {
            sub_selected_ = effective_sub_selected(menu);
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
    ids.push_back(MainButtonId::InteractiveTutorial);
    if (online_hub_enabled_) ids.push_back(MainButtonId::OnlineLobbies);
    ids.push_back(MainButtonId::HostOnline);
    ids.push_back(MainButtonId::JoinWithCode);
    ids.push_back(MainButtonId::Options);
    ids.push_back(MainButtonId::Quit);
    return ids;
}

void StartMenu3D::ensure_valid_main_selection(const StartMenu& menu) noexcept {
    if (!menu.rejoin().has_value()) {
        if (selected_main_ == MainButtonId::Rejoin) selected_main_ = MainButtonId::SinglePlayer;
        if (hovered_main_ == MainButtonId::Rejoin) hovered_main_ = MainButtonId::Count;
        if (pressed_main_ == MainButtonId::Rejoin) pressed_main_ = MainButtonId::Count;
    }
    if (!online_hub_enabled_) {
        if (selected_main_ == MainButtonId::OnlineLobbies) selected_main_ = MainButtonId::SinglePlayer;
        if (hovered_main_ == MainButtonId::OnlineLobbies) hovered_main_ = MainButtonId::Count;
        if (pressed_main_ == MainButtonId::OnlineLobbies) pressed_main_ = MainButtonId::Count;
    }
}

static LayoutRect quit_rect(int32_t canvas_w, int32_t canvas_h) noexcept {
    const int32_t right = canvas_w - std::max(14, canvas_w / 52);
    constexpr int32_t width = 100;
    return {right - width, 14, width, std::clamp(canvas_h / 16, 28, 36)};
}

void StartMenu3D::compute_hub_layout(int32_t canvas_w, int32_t canvas_h,
                                     DiscordPillLayout& out_pill,
                                     LayoutRect& out_panel,
                                     const IRenderer* metrics) const noexcept {
    const int32_t margin_r = std::max(14, canvas_w / 52);
    const LayoutRect quit = quit_rect(canvas_w, canvas_h);
    out_pill = hub_chat_.compute_discord_pill(quit.x - 10, quit.y, quit.h, false, metrics);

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

    out_buttons.push_back(MainButtonLayout{MainButtonId::InteractiveTutorial, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Interactive Tutorial", {}, false, false, false, false, {}});
    y += btn_h + gap;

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

    out_buttons.push_back(MainButtonLayout{MainButtonId::Quit, quit_rect(canvas_w, canvas_h),
                                           "Quit", {}, false, false, true, false, {}});

    if (!menu.message().empty()) {
        const int32_t notice_w = std::min(canvas_w - left_x * 2, stack_w + 90);
        out_notice = LayoutRect{left_x, std::min(y + 4, canvas_h - 54), notice_w, 34};
    }

    const int32_t pill_w = 104;
    const int32_t pill_h = 24;
    out_version_pill = LayoutRect{canvas_w - pill_w - 14, canvas_h - pill_h - 12, pill_w, pill_h};
}

std::vector<MenuId> StartMenu3D::visible_subpanel_ids(const StartMenu& menu) const {
    if (menu.panel() == MenuPanel::Host) {
        if (is_signed_in_identity()) {
            return {MenuId::HostVisibility, MenuId::Host, MenuId::Back};
        }
        return {MenuId::HostVisibility, MenuId::HostName, MenuId::Host, MenuId::Back};
    }
    if (menu.panel() == MenuPanel::Join) {
        if (is_signed_in_identity()) {
            return {MenuId::Code, MenuId::Join, MenuId::Back};
        }
        return {MenuId::Name, MenuId::Code, MenuId::Join, MenuId::Back};
    }
    std::vector<MenuId> ids;
    for (const MenuElement& e : menu.elements()) {
        if (e.id != MenuId::None) ids.push_back(e.id);
    }
    return ids;
}

MenuId StartMenu3D::effective_sub_selected(const StartMenu& menu) const noexcept {
    const bool signed_in = is_signed_in_identity();
    if (menu.panel() == MenuPanel::Host) {
        auto allowed = [signed_in](MenuId id) noexcept {
            return id == MenuId::HostVisibility || id == MenuId::Host || id == MenuId::Back ||
                   (!signed_in && id == MenuId::HostName);
        };
        if (allowed(sub_selected_)) return sub_selected_;
        if (allowed(menu.selected())) return menu.selected();
        return MenuId::HostVisibility;
    }
    if (menu.panel() == MenuPanel::Join) {
        auto allowed = [signed_in](MenuId id) noexcept {
            return id == MenuId::Code || id == MenuId::Join || id == MenuId::Back ||
                   (!signed_in && id == MenuId::Name);
        };
        if (allowed(sub_selected_)) return sub_selected_;
        if (allowed(menu.selected())) return menu.selected();
        return MenuId::Code;
    }
    return menu.selected();
}

void StartMenu3D::sync_menu_focus_to(StartMenu& menu, MenuId target, bool select_all_if_field) {
    if (menu.panel() == MenuPanel::Host && target == MenuId::HostVisibility) {
        menu.set_show_host_visibility(true);
    }
    if (menu.selected() == target) return;
    MenuElement el{};
    if (!menu.find_element(target, el)) return;
    const int32_t cx = el.rect.x + el.rect.w / 2;
    const int32_t cy = el.rect.y + el.rect.h / 2;
    if (is_subpanel_field(target)) {
        menu.on_mouse_down(cx, cy, SDL_BUTTON_LEFT);
        if (select_all_if_field) menu.on_key(SDLK_A, SDL_KMOD_CTRL, false);
    } else {
        menu.on_mouse_move(cx, cy);
    }
}

void StartMenu3D::submit_subpanel_with_identity(StartMenu& menu, MenuId target) {
    auto invoke = [&]() {
        sync_menu_focus_to(menu, target, false);
        menu.on_key(SDLK_RETURN, 0, false);
    };
    if (is_signed_in_identity()) {
        const MenuSettings saved = menu.settings();
        MenuSettings tmp = saved;
        std::string clean_id;
        std::string why;
        if (check_player_name(signed_in_name_, clean_id, why)) {
            tmp.name = clean_id;
        } else if (!check_player_name(saved.name, clean_id, why)) {
            tmp.name = "Player";
        }
        menu.set_settings(tmp);
        invoke();
        menu.set_settings(saved);
    } else {
        invoke();
    }
    if (menu.panel() == MenuPanel::Host || menu.panel() == MenuPanel::Join) {
        sub_selected_ = MenuId::None;
        sub_selected_ = effective_sub_selected(menu);
    } else {
        sub_selected_ = MenuId::None;
        vis_hovered_ = VisibilitySeg::None;
        vis_pressed_ = VisibilitySeg::None;
    }
}

void StartMenu3D::handle_subpanel_key(SDL_Keycode key, uint16_t modifiers, bool repeat, StartMenu& menu) {
    const MenuPanel panel = menu.panel();
    if (panel != MenuPanel::Host && panel != MenuPanel::Join) {
        menu.on_key(key, modifiers, repeat);
        return;
    }
    if (panel == MenuPanel::Host) {
        menu.set_show_host_visibility(true);
    }
    const std::vector<MenuId> ids = visible_subpanel_ids(menu);
    if (ids.empty()) return;

    const MenuId sel = effective_sub_selected(menu);
    sub_selected_ = sel;
    if (key == SDLK_ESCAPE) {
        menu.on_key(key, modifiers, repeat);
        if (menu.panel() != MenuPanel::Host && menu.panel() != MenuPanel::Join) {
            sub_selected_ = MenuId::None;
            sub_pressed_ = MenuId::None;
            vis_hovered_ = VisibilitySeg::None;
            vis_pressed_ = VisibilitySeg::None;
        }
        return;
    }

    const bool command = (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    const bool shift = (modifiers & SDL_KMOD_SHIFT) != 0;
    if (command) {
        if (is_subpanel_field(sel)) {
            sync_menu_focus_to(menu, sel, false);
            menu.on_key(key, modifiers, repeat);
        }
        return;
    }

    auto step_focus = [&](int delta) {
        size_t at = 0u;
        for (size_t i = 0u; i < ids.size(); ++i) {
            if (ids[i] == sel) {
                at = i;
                break;
            }
        }
        const size_t n = ids.size();
        const size_t next = delta >= 0 ? (at + 1u) % n : (at + n - 1u) % n;
        sub_selected_ = ids[next];
        sync_menu_focus_to(menu, sub_selected_, true);
    };

    switch (key) {
        case SDLK_UP:
            step_focus(-1);
            return;
        case SDLK_DOWN:
            step_focus(1);
            return;
        case SDLK_TAB:
            step_focus(shift ? -1 : 1);
            return;
        case SDLK_LEFT:
            if (sel == MenuId::HostVisibility) {
                menu.set_host_visibility(HostVisibility::Public);
                sync_menu_focus_to(menu, MenuId::HostVisibility, false);
            }
            return;
        case SDLK_RIGHT:
            if (sel == MenuId::HostVisibility) {
                menu.set_host_visibility(HostVisibility::Private);
                sync_menu_focus_to(menu, MenuId::HostVisibility, false);
            }
            return;
        case SDLK_SPACE:
            if (repeat || !menu.settled() || is_subpanel_field(sel)) return;
            if (sel == MenuId::HostVisibility) {
                menu.toggle_host_visibility();
                sync_menu_focus_to(menu, MenuId::HostVisibility, false);
            } else if (sel == MenuId::Host || sel == MenuId::Join) {
                submit_subpanel_with_identity(menu, sel);
            } else if (sel == MenuId::Back) {
                sync_menu_focus_to(menu, MenuId::Back, false);
                menu.on_key(SDLK_SPACE, 0, false);
                sub_selected_ = MenuId::None;
            }
            return;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (repeat || !menu.settled()) return;
            if (sel == MenuId::Back) {
                sync_menu_focus_to(menu, MenuId::Back, false);
                menu.on_key(SDLK_RETURN, 0, false);
                sub_selected_ = MenuId::None;
            } else if (panel == MenuPanel::Host) {
                submit_subpanel_with_identity(menu, MenuId::Host);
            } else if (panel == MenuPanel::Join) {
                if (sel == MenuId::Name) {
                    sub_selected_ = MenuId::Code;
                    sync_menu_focus_to(menu, MenuId::Code, true);
                } else {
                    submit_subpanel_with_identity(menu, MenuId::Join);
                }
            }
            return;
        case SDLK_BACKSPACE:
            if (is_subpanel_field(sel)) {
                sync_menu_focus_to(menu, sel, false);
                menu.on_key(key, modifiers, repeat);
            }
            return;
        default:
            return;
    }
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

    const MenuPanel panel = menu.panel();
    const bool simplified_host = (panel == MenuPanel::Host);
    const bool simplified_join = (panel == MenuPanel::Join);
    const bool simplified = simplified_host || simplified_join;
    const bool signed_in = is_signed_in_identity();
    const MenuId eff_sel = effective_sub_selected(menu);

    const std::vector<MenuElement> elems = menu.elements();
    const int32_t card_w = simplified
        ? std::clamp((canvas_w * 50) / 100, 440, 510)
        : std::clamp((canvas_w * 52) / 100, 420, 540);
    const int32_t pad_x = 24;
    const int32_t inner_w = card_w - pad_x * 2;

    struct RowEntry {
        MenuElement elem;
        bool has_portrait{false};
        uint8_t portrait_team{0};
        bool identity_pill{false};
    };
    std::vector<RowEntry> rows;

    if (simplified_host) {
        MenuElement host_name{};
        MenuElement host_btn{};
        MenuElement back_btn{};
        MenuElement notice_el{};
        bool has_host_name = false;
        bool has_host_btn = false;
        bool has_back_btn = false;
        bool has_notice = false;
        for (const MenuElement& e : elems) {
            if (e.kind == MenuKind::Title) out_title = e.text;
            else if (e.id == MenuId::HostName) { host_name = e; has_host_name = true; }
            else if (e.id == MenuId::Host) { host_btn = e; has_host_btn = true; }
            else if (e.id == MenuId::Back) { back_btn = e; has_back_btn = true; }
            else if (e.kind == MenuKind::Notice) { notice_el = e; has_notice = true; }
        }
        if (out_title.empty()) out_title = "Host an online match";
        out_hint = "Esc: back \xC2\xB7 Enter: host";

        MenuElement sub{};
        sub.id = MenuId::None;
        sub.kind = MenuKind::Text;
        sub.tone = MenuTone::Dim;
        sub.text = "Map, bots, teams & colors are configured inside the lobby.";
        rows.push_back(RowEntry{std::move(sub), false, 0, false});

        if (signed_in) {
            MenuElement pill{};
            pill.id = MenuId::None;
            pill.kind = MenuKind::Text;
            pill.text = "Hosting as " + signed_in_name_;
            pill.value = signed_in_name_;
            rows.push_back(RowEntry{std::move(pill), false, 0, true});
        }

        MenuElement vis{};
        vis.id = MenuId::HostVisibility;
        vis.kind = MenuKind::Cycler;
        vis.text = "Visibility";
        vis.value = host_visibility_text(menu.host_visibility());
        vis.selected = (eff_sel == MenuId::HostVisibility);
        vis.pressed = (sub_pressed_ == MenuId::HostVisibility);
        rows.push_back(RowEntry{std::move(vis), false, 0, false});

        if (!signed_in && has_host_name) {
            host_name.selected = (eff_sel == MenuId::HostName);
            host_name.caret = host_name.selected && host_name.caret;
            host_name.all_selected = host_name.selected && host_name.all_selected;
            rows.push_back(RowEntry{std::move(host_name), false, 0, false});
        }

        if (has_notice) {
            rows.push_back(RowEntry{std::move(notice_el), false, 0, false});
        }

        if (has_host_btn) {
            host_btn.selected = (eff_sel == MenuId::Host);
            host_btn.pressed = (sub_pressed_ == MenuId::Host);
            rows.push_back(RowEntry{std::move(host_btn), false, 0, false});
        }
        if (has_back_btn) {
            back_btn.selected = (eff_sel == MenuId::Back);
            back_btn.pressed = (sub_pressed_ == MenuId::Back);
            rows.push_back(RowEntry{std::move(back_btn), false, 0, false});
        }
    } else if (simplified_join) {
        MenuElement name_el{};
        MenuElement code_el{};
        MenuElement join_btn{};
        MenuElement back_btn{};
        MenuElement notice_el{};
        bool has_name = false;
        bool has_code = false;
        bool has_join_btn = false;
        bool has_back_btn = false;
        bool has_notice = false;
        for (const MenuElement& e : elems) {
            if (e.kind == MenuKind::Title) out_title = e.text;
            else if (e.id == MenuId::Name) { name_el = e; has_name = true; }
            else if (e.id == MenuId::Code) { code_el = e; has_code = true; }
            else if (e.id == MenuId::Join) { join_btn = e; has_join_btn = true; }
            else if (e.id == MenuId::Back) { back_btn = e; has_back_btn = true; }
            else if (e.kind == MenuKind::Notice) { notice_el = e; has_notice = true; }
        }
        if (out_title.empty()) out_title = "Join with a code";
        out_hint = "Esc: back \xC2\xB7 Enter: join";

        if (signed_in) {
            MenuElement pill{};
            pill.id = MenuId::None;
            pill.kind = MenuKind::Text;
            pill.text = "Joining as " + signed_in_name_;
            pill.value = signed_in_name_;
            rows.push_back(RowEntry{std::move(pill), false, 0, true});
        } else if (has_name) {
            name_el.selected = (eff_sel == MenuId::Name);
            name_el.caret = name_el.selected && name_el.caret;
            name_el.all_selected = name_el.selected && name_el.all_selected;
            rows.push_back(RowEntry{std::move(name_el), false, 0, false});
        }

        if (has_code) {
            code_el.selected = (eff_sel == MenuId::Code);
            code_el.caret = code_el.selected && code_el.caret;
            code_el.all_selected = code_el.selected && code_el.all_selected;
            rows.push_back(RowEntry{std::move(code_el), false, 0, false});
        }
        if (has_notice) {
            rows.push_back(RowEntry{std::move(notice_el), false, 0, false});
        }
        if (has_join_btn) {
            join_btn.selected = (eff_sel == MenuId::Join);
            join_btn.pressed = (sub_pressed_ == MenuId::Join);
            rows.push_back(RowEntry{std::move(join_btn), false, 0, false});
        }
        if (has_back_btn) {
            back_btn.selected = (eff_sel == MenuId::Back);
            back_btn.pressed = (sub_pressed_ == MenuId::Back);
            rows.push_back(RowEntry{std::move(back_btn), false, 0, false});
        }
    } else {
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
                rows.push_back(RowEntry{std::move(merged), had_portrait, team, false});
                continue;
            }
            if (e.kind == MenuKind::Field && !rows.empty() &&
                rows.back().elem.kind == MenuKind::Text &&
                rows.back().elem.id == MenuId::None &&
                !rows.back().elem.centered) {
                rows.pop_back();
            }
            RowEntry entry{e, pending_portrait, pending_team, false};
            pending_portrait = false;
            rows.push_back(std::move(entry));
        }
    }

    auto row_height = [simplified](const RowEntry& r) -> int32_t {
        if (r.identity_pill) return 36;
        const MenuElement& e = r.elem;
        if (simplified) {
            switch (e.kind) {
                case MenuKind::Notice: return 34;
                case MenuKind::Text:   return 22;
                case MenuKind::Field:  return 38;
                case MenuKind::Cycler: return 38;
                case MenuKind::Button: return is_primary_sub_button(e.id) ? 44 : 36;
                default:               return 28;
            }
        }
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

    const int32_t header_h = simplified ? 52 : 50;
    const int32_t footer_h = (!out_server.empty() || !out_hint.empty()) ? 38 : 16;
    const int32_t base_gap = simplified ? 10 : 7;
    int32_t content_h = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        content_h += row_height(rows[i]);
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
        const int32_t base_h = row_height(rows[i]);
        const int32_t min_h = (!rows[i].identity_pill && rows[i].elem.kind == MenuKind::Text) ? 16 : 20;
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
                const int32_t hard_min = (!rows[i].identity_pill && rows[i].elem.kind == MenuKind::Text) ? 14 : 18;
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
        ctrl.identity_pill = r.identity_pill;
        if (ctrl.id == MenuId::HostVisibility) {
            const int32_t label_w = std::min(132, ctrl.rect.w / 3);
            const int32_t toggle_x = ctrl.rect.x + label_w;
            const int32_t toggle_w = std::max(80, ctrl.rect.w - label_w);
            const int32_t seg_gap = 8;
            const int32_t seg_w = (toggle_w - seg_gap) / 2;
            ctrl.seg_left = LayoutRect{toggle_x, ctrl.rect.y, seg_w, ctrl.rect.h};
            ctrl.seg_right = LayoutRect{toggle_x + seg_w + seg_gap, ctrl.rect.y,
                                        toggle_w - seg_w - seg_gap, ctrl.rect.h};
        }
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
        case MainButtonId::InteractiveTutorial:
            return StartMenuAction::StartTutorial;
        case MainButtonId::OnlineLobbies:
            return StartMenuAction::OpenOnlineLobbies;
        case MainButtonId::HostOnline:
            menu.set_show_host_visibility(true);
            open_start_menu_panel(menu, MenuId::HostOnline);
            sub_selected_ = MenuId::HostVisibility;
            vis_hovered_ = VisibilitySeg::None;
            vis_pressed_ = VisibilitySeg::None;
            sync_menu_focus_to(menu, MenuId::HostVisibility, false);
            return StartMenuAction::None;
        case MainButtonId::JoinWithCode:
            open_start_menu_panel(menu, MenuId::JoinWithCode);
            vis_hovered_ = VisibilitySeg::None;
            vis_pressed_ = VisibilitySeg::None;
            if (is_signed_in_identity()) {
                sub_selected_ = MenuId::Code;
                sync_menu_focus_to(menu, MenuId::Code, true);
            } else {
                sub_selected_ = effective_sub_selected(menu);
            }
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

    const SubControlLayout* hit_ctrl = nullptr;
    for (const SubControlLayout& c : controls) {
        if (c.id != MenuId::None && c.rect.contains(x, y)) {
            hit_ctrl = &c;
            break;
        }
    }
    const MenuId hit = hit_ctrl ? hit_ctrl->id : MenuId::None;

    if (menu.panel() == MenuPanel::Host || menu.panel() == MenuPanel::Join) {
        if (menu.panel() == MenuPanel::Host) menu.set_show_host_visibility(true);
        auto find_target_center = [&](MenuId id, int32_t& tx, int32_t& ty) {
            tx = -100;
            ty = -100;
            MenuElement orig{};
            if (id != MenuId::None && menu.find_element(id, orig)) {
                tx = orig.rect.x + orig.rect.w / 2;
                ty = orig.rect.y + orig.rect.h / 2;
            }
        };

        if (event_kind == 0) {
            vis_hovered_ = VisibilitySeg::None;
            if (hit_ctrl && hit == MenuId::HostVisibility) {
                if (hit_ctrl->seg_left.contains(x, y)) vis_hovered_ = VisibilitySeg::Public;
                else if (hit_ctrl->seg_right.contains(x, y)) vis_hovered_ = VisibilitySeg::Private;
                if (vis_pressed_ != VisibilitySeg::None && vis_pressed_ != vis_hovered_) {
                    vis_pressed_ = VisibilitySeg::None;
                    sub_pressed_ = MenuId::None;
                }
                if (vis_hovered_ != VisibilitySeg::None) {
                    sub_selected_ = MenuId::HostVisibility;
                    sync_menu_focus_to(menu, MenuId::HostVisibility, false);
                }
                return vis_hovered_ != VisibilitySeg::None;
            }
            vis_pressed_ = VisibilitySeg::None;
            if (sub_pressed_ != MenuId::None && hit != sub_pressed_) sub_pressed_ = MenuId::None;
            if (hit != MenuId::None && !is_subpanel_field(hit)) {
                sub_selected_ = hit;
                int32_t tx = -100, ty = -100;
                find_target_center(hit, tx, ty);
                menu.on_mouse_move(tx, ty);
            } else {
                menu.on_mouse_move(-100, -100);
            }
            return hit != MenuId::None;
        }

        if (event_kind == 1) {
            if (button != SDL_BUTTON_LEFT) return false;
            vis_pressed_ = VisibilitySeg::None;
            sub_pressed_ = MenuId::None;
            if (hit_ctrl && hit == MenuId::HostVisibility) {
                if (hit_ctrl->seg_left.contains(x, y)) {
                    vis_hovered_ = VisibilitySeg::Public;
                    vis_pressed_ = VisibilitySeg::Public;
                    sub_selected_ = MenuId::HostVisibility;
                    sub_pressed_ = MenuId::HostVisibility;
                    sync_menu_focus_to(menu, MenuId::HostVisibility, false);
                    return true;
                }
                if (hit_ctrl->seg_right.contains(x, y)) {
                    vis_hovered_ = VisibilitySeg::Private;
                    vis_pressed_ = VisibilitySeg::Private;
                    sub_selected_ = MenuId::HostVisibility;
                    sub_pressed_ = MenuId::HostVisibility;
                    sync_menu_focus_to(menu, MenuId::HostVisibility, false);
                    return true;
                }
                return false;
            }
            if (hit == MenuId::None) return false;
            sub_selected_ = hit;
            sub_pressed_ = is_subpanel_field(hit) ? MenuId::None : hit;
            int32_t tx = -100, ty = -100;
            find_target_center(hit, tx, ty);
            menu.on_mouse_move(tx, ty);
            return menu.on_mouse_down(tx, ty, button);
        }

        if (button != SDL_BUTTON_LEFT) return false;
        if (vis_pressed_ != VisibilitySeg::None) {
            const VisibilitySeg was = vis_pressed_;
            vis_pressed_ = VisibilitySeg::None;
            sub_pressed_ = MenuId::None;
            if (hit_ctrl && hit == MenuId::HostVisibility) {
                if (was == VisibilitySeg::Public && hit_ctrl->seg_left.contains(x, y)) {
                    menu.set_host_visibility(HostVisibility::Public);
                    return true;
                }
                if (was == VisibilitySeg::Private && hit_ctrl->seg_right.contains(x, y)) {
                    menu.set_host_visibility(HostVisibility::Private);
                    return true;
                }
            }
            return false;
        }
        const MenuId was_pressed = sub_pressed_;
        sub_pressed_ = MenuId::None;
        int32_t tx = -100, ty = -100;
        find_target_center(hit, tx, ty);
        const bool signed_in_submit = is_signed_in_identity() &&
            hit == was_pressed && (hit == MenuId::Host || hit == MenuId::Join);
        if (signed_in_submit) {
            const MenuSettings saved = menu.settings();
            MenuSettings tmp = saved;
            std::string clean_id;
            std::string why;
            if (check_player_name(signed_in_name_, clean_id, why)) {
                tmp.name = clean_id;
            } else if (!check_player_name(saved.name, clean_id, why)) {
                tmp.name = "Player";
            }
            menu.set_settings(tmp);
            menu.on_mouse_move(tx, ty);
            menu.on_mouse_up(tx, ty, button);
            menu.set_settings(saved);
        } else {
            menu.on_mouse_move(tx, ty);
            menu.on_mouse_up(tx, ty, button);
        }
        if (menu.panel() == MenuPanel::Host || menu.panel() == MenuPanel::Join) {
            sub_selected_ = MenuId::None;
            sub_selected_ = effective_sub_selected(menu);
        } else {
            sub_selected_ = MenuId::None;
            vis_hovered_ = VisibilitySeg::None;
            vis_pressed_ = VisibilitySeg::None;
        }
        return hit != MenuId::None;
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
        handle_subpanel_key(key, modifiers, repeat, menu);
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

    if (key == SDLK_UP || (key == SDLK_TAB && (modifiers & SDL_KMOD_SHIFT) != 0)) {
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
        if (menu.panel() == MenuPanel::Host || menu.panel() == MenuPanel::Join) {
            const MenuId sel = effective_sub_selected(menu);
            if (!is_subpanel_field(sel)) return;
            sub_selected_ = sel;
            sync_menu_focus_to(menu, sel, false);
        }
        menu.on_text(text);
        return;
    }
    if (online_hub_enabled_ && hub_chat_.is_input_focused()) {
        hub_chat_.on_text(text);
    }
}

}  // namespace ants::app::ui_3d
