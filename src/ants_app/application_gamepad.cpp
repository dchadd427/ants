// SDL3 gamepad adapter and virtual-cursor / prompt-hint overlay for Application.
#include "ants_app/application.hpp"
#include "ants_app/sdl_platform.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "ants_app/gamepad.hpp"
#include "ants_app/renderer.hpp"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

// One poll per game frame. A negative mask means the overlay is disconnected.
EM_JS(int, sample_touch_pad, (float* axes), {
    var pad = typeof window !== "undefined" && window.antsVirtualPad;
    return pad ? pad.sample(HEAPF32, axes >> 2) : -1;
});
#endif

namespace ants::app {

namespace {

float norm_stick_axis(int16_t raw) noexcept {
    if (raw < 0) return static_cast<float>(raw) / 32768.0f;
    return static_cast<float>(raw) / 32767.0f;
}

float norm_trigger_axis(int16_t raw) noexcept {
    if (raw <= 0) return 0.0f;
    return std::clamp(static_cast<float>(raw) / 32767.0f, 0.0f, 1.0f);
}

GamepadInputSnapshot sample_sdl_controller(SDL_Gamepad* ctrl) noexcept {
    GamepadInputSnapshot snap;
    if (ctrl == nullptr) return snap;
    snap.left_x = norm_stick_axis(SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_LEFTX));
    snap.left_y = norm_stick_axis(SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_LEFTY));
    snap.right_x = norm_stick_axis(SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_RIGHTX));
    snap.right_y = norm_stick_axis(SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_RIGHTY));
    snap.left_trigger = norm_trigger_axis(SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    snap.right_trigger = norm_trigger_axis(SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));

    const auto read_btn = [ctrl, &snap](SDL_GamepadButton sdl_btn, GamepadButton btn) noexcept {
        if (SDL_GetGamepadButton(ctrl, sdl_btn)) {
            snap.set(btn, true);
        }
    };
    read_btn(SDL_GAMEPAD_BUTTON_SOUTH, GamepadButton::South);
    read_btn(SDL_GAMEPAD_BUTTON_EAST, GamepadButton::East);
    read_btn(SDL_GAMEPAD_BUTTON_WEST, GamepadButton::West);
    read_btn(SDL_GAMEPAD_BUTTON_NORTH, GamepadButton::North);
    read_btn(SDL_GAMEPAD_BUTTON_BACK, GamepadButton::Back);
    read_btn(SDL_GAMEPAD_BUTTON_START, GamepadButton::Start);
    read_btn(SDL_GAMEPAD_BUTTON_LEFT_STICK, GamepadButton::LeftStick);
    read_btn(SDL_GAMEPAD_BUTTON_RIGHT_STICK, GamepadButton::RightStick);
    read_btn(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, GamepadButton::LeftShoulder);
    read_btn(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, GamepadButton::RightShoulder);
    read_btn(SDL_GAMEPAD_BUTTON_DPAD_UP, GamepadButton::DpadUp);
    read_btn(SDL_GAMEPAD_BUTTON_DPAD_DOWN, GamepadButton::DpadDown);
    read_btn(SDL_GAMEPAD_BUTTON_DPAD_LEFT, GamepadButton::DpadLeft);
    read_btn(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, GamepadButton::DpadRight);
    return snap;
}

}  // namespace

void Application::init_gamepad() {
    gamepad_.set_settings(menu_settings_.gamepad);
    if ((SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD) == 0u) {
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            return;  // non-fatal under headless/dummy environments
        }
    }
    refresh_input_devices();
    open_first_gamepad();
}

void Application::shutdown_gamepad() {
    if (game_controller_ != nullptr) {
        SDL_CloseGamepad(game_controller_);
        game_controller_ = nullptr;
    }
    gamepad_instance_id_ = 0;
    gamepad_.set_connected(false);
}

void Application::close_physical_gamepad() {
    if (game_controller_ != nullptr) {
        cancel_gamepad_holds();
        SDL_CloseGamepad(game_controller_);
        game_controller_ = nullptr;
        gamepad_instance_id_ = 0;
    }
#ifdef __EMSCRIPTEN__
    if (!virtual_gamepad_active_) {
        gamepad_.set_connected(false);
    }
#else
    gamepad_.set_connected(false);
#endif
    hud_.set_edge_scroll_disabled(edge_scroll_disabled());
    hud_.set_minimap_pan_locked(controller_cursor_active() || replay_camera_locked());
}

void Application::open_first_gamepad() {
    if (menu_settings_.gamepad.input_mode == InputDeviceMode::KeyboardMouse) return;
    if (game_controller_ != nullptr) return;
    if ((SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD) == 0u) return;
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);         // (SDL3: the connected gamepads' instance IDs, not device indexes)
    if (ids == nullptr) return;
    for (int i = 0; i < count; ++i) {
        const bool is_gc = SDL_IsGamepad(ids[i]);
        if (!is_gc) continue;
        const char* idx_name = SDL_GetGamepadNameForID(ids[i]);
        const std::string pre_name = (idx_name != nullptr && idx_name[0] != '\0') ? std::string(idx_name) : std::string("Gamepad");
        if (!input_device_accepts(menu_settings_.gamepad, is_gc, pre_name)) continue;
        SDL_Gamepad* opened = SDL_OpenGamepad(ids[i]);
        if (opened == nullptr) continue;
        const char* raw_name = SDL_GetGamepadName(opened);
        const std::string final_name = (raw_name != nullptr && raw_name[0] != '\0') ? std::string(raw_name) : pre_name;
        if (!input_device_accepts(menu_settings_.gamepad, true, final_name)) {
            SDL_CloseGamepad(opened);
            continue;
        }
        game_controller_ = opened;
        gamepad_instance_id_ = SDL_GetGamepadID(opened);
        const bool arm_rest_guard = (menu_settings_.gamepad.input_mode == InputDeviceMode::Auto);
        gamepad_.set_connected(true, final_name, arm_rest_guard);
        gamepad_.set_picture_size(picture_.w, picture_.h);
        gamepad_.sync_cursor(mouse_screen_x_, mouse_screen_y_);
        break;
    }
    SDL_free(ids);
}

void Application::reconfigure_gamepad() {
    gamepad_.set_settings(menu_settings_.gamepad);
    if (menu_settings_.gamepad.input_mode == InputDeviceMode::KeyboardMouse) {
        close_physical_gamepad();
        return;
    }
    if (game_controller_ != nullptr) {
        const char* raw_name = SDL_GetGamepadName(game_controller_);
        const std::string cur_name = (raw_name != nullptr && raw_name[0] != '\0') ? std::string(raw_name) : std::string("Gamepad");
        if (!input_device_accepts(menu_settings_.gamepad, true, cur_name)) {
            close_physical_gamepad();
        }
    }
#ifdef __EMSCRIPTEN__
    if (virtual_gamepad_active_) return;
#endif
    if (game_controller_ == nullptr) {
        open_first_gamepad();
    }
}

void Application::refresh_input_devices() {
    input_device_choices_.clear();
    input_device_choices_.push_back(InputDeviceChoice{InputDeviceMode::KeyboardMouse, {}, "Keyboard & Mouse"});
    input_device_choices_.push_back(InputDeviceChoice{InputDeviceMode::Auto, {}, "Auto (Controller)"});

    const auto has_device = [&](const std::string& name) {
        return std::any_of(input_device_choices_.begin(), input_device_choices_.end(), [&](const InputDeviceChoice& c) {
            return c.mode == InputDeviceMode::SpecificDevice && c.device_name == name;
        });
    };

    if ((SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD) != 0u) {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        if (ids != nullptr) {
            for (int i = 0; i < count; ++i) {
                if (!SDL_IsGamepad(ids[i])) continue;
                const char* raw = SDL_GetGamepadNameForID(ids[i]);
                if (raw == nullptr || raw[0] == '\0') continue;
                const std::string name(raw);
                if (has_device(name)) continue;
                input_device_choices_.push_back(InputDeviceChoice{InputDeviceMode::SpecificDevice, name, name});
            }
            SDL_free(ids);
        }
    }

    if (menu_settings_.gamepad.input_mode == InputDeviceMode::SpecificDevice &&
        !menu_settings_.gamepad.preferred_device.empty() &&
        !has_device(menu_settings_.gamepad.preferred_device)) {
        const std::string& saved = menu_settings_.gamepad.preferred_device;
        input_device_choices_.push_back(InputDeviceChoice{InputDeviceMode::SpecificDevice, saved, saved + " (Disconnected)"});
    }
}

int Application::current_input_device_index() const noexcept {
    if (menu_settings_.gamepad.input_mode == InputDeviceMode::KeyboardMouse) return 0;
    if (menu_settings_.gamepad.input_mode == InputDeviceMode::Auto) return 1;
    for (size_t i = 0; i < input_device_choices_.size(); ++i) {
        if (input_device_choices_[i].mode == InputDeviceMode::SpecificDevice &&
            input_device_choices_[i].device_name == menu_settings_.gamepad.preferred_device) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

void Application::apply_input_device_setting(InputDeviceMode mode, const std::string& preferred, bool save) {
    menu_settings_.gamepad.input_mode = mode;
    menu_settings_.gamepad.preferred_device = (mode == InputDeviceMode::SpecificDevice) ? preferred : std::string{};
    if (save) {
        menu_settings_.write(config_store_, game_menu::kInputDevice);
    }
    reconfigure_gamepad();
    refresh_input_devices();
}

const std::string& Application::input_device_spec() {
    input_device_export_buf_ = format_input_device(menu_settings_.gamepad.input_mode, menu_settings_.gamepad.preferred_device);
    return input_device_export_buf_;
}

bool Application::set_input_device_spec(const std::string& spec, bool save) {
    InputDeviceMode mode = InputDeviceMode::KeyboardMouse;
    std::string device;
    if (!parse_input_device(spec, mode, device)) return false;
    apply_input_device_setting(mode, device, save);
    return true;
}

void Application::handle_gamepad_device_event(const SDL_Event& event) {
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        refresh_input_devices();
        if (menu_settings_.gamepad.input_mode == InputDeviceMode::KeyboardMouse) return;
#ifdef __EMSCRIPTEN__
        if (virtual_gamepad_active_) return;  // Rescan on return to physical input.
#endif
        if (game_controller_ == nullptr) {
            open_first_gamepad();
        }
        return;
    }
    if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
        if (game_controller_ != nullptr && event.gdevice.which == gamepad_instance_id_) {
            close_physical_gamepad();
#ifdef __EMSCRIPTEN__
            if (!virtual_gamepad_active_) open_first_gamepad();
#else
            open_first_gamepad();
#endif
        }
        refresh_input_devices();
    }
}

void Application::cancel_gamepad_holds() {
    const std::vector<GamepadAction> releases = gamepad_.reset_holds();
    for (const GamepadAction& act : releases) {
        dispatch_gamepad_action(act);
    }
}

void Application::update_gamepad(float dt) {
#ifdef __EMSCRIPTEN__
    // A DOM menu can blur the SDL canvas without blurring the page.
    // The touch bridge checks page visibility and clears holds on blur.
    float axes[4]{};
    const int mask = sample_touch_pad(axes);
    const bool use_touch = mask >= 0;
    if (use_touch != virtual_gamepad_active_) {
        cancel_gamepad_holds();
        gamepad_.set_connected(false);
        virtual_gamepad_active_ = use_touch;
        if (!use_touch && !game_controller_) open_first_gamepad();
        const char* name = game_controller_ ? SDL_GetGamepadName(game_controller_) : nullptr;
        if (use_touch || game_controller_) {
            const bool arm_rest_guard = (!use_touch && menu_settings_.gamepad.input_mode == InputDeviceMode::Auto);
            gamepad_.set_connected(true, use_touch ? "Virtual Xbox" : (name ? name : "Gamepad"), arm_rest_guard);
            gamepad_.sync_cursor(mouse_screen_x_, mouse_screen_y_);
        }
    }
    if (use_touch) {
        update_picture();
        GamepadInputSnapshot snap;
        snap.left_x = axes[0];
        snap.left_y = axes[1];
        snap.right_x = axes[2];
        snap.right_y = axes[3];
        snap.left_trigger = (mask & (1 << 6)) ? 1.f : 0.f;
        snap.right_trigger = (mask & (1 << 7)) ? 1.f : 0.f;
        // Standard browser button indices, with triggers handled as axes above.
        constexpr GamepadButton buttons[] = {
            GamepadButton::South, GamepadButton::East, GamepadButton::West, GamepadButton::North,
            GamepadButton::LeftShoulder, GamepadButton::RightShoulder,
            GamepadButton::Back, GamepadButton::Start, GamepadButton::LeftStick, GamepadButton::RightStick,
            GamepadButton::DpadUp, GamepadButton::DpadDown, GamepadButton::DpadLeft, GamepadButton::DpadRight};
        int index = 0;
        for (auto button : buttons) {
            if (index == 6) index = 8;
            snap.set(button, (mask & (1 << index)) != 0);
            ++index;
        }
        feed_gamepad_snapshot(snap, dt);
        return;
    }
#endif
    if (menu_settings_.gamepad.input_mode == InputDeviceMode::KeyboardMouse) return;
    if (!window_focused_ || game_controller_ == nullptr) return;
    update_picture();
    gamepad_.set_picture_size(picture_.w, picture_.h);
    const GamepadInputSnapshot snap = sample_sdl_controller(game_controller_);
    feed_gamepad_snapshot(snap, dt);
}

void Application::feed_gamepad_snapshot(const GamepadInputSnapshot& snap, float dt) {
    if (!gamepad_.connected()) return;
    if (picture_.w > 0 && picture_.h > 0) {
        gamepad_.set_picture_size(picture_.w, picture_.h);
    }
    const bool in_match = (state_ == AppState::Playing && !scorecard_.is_open() && !catch_up_screen_active());
    const bool modal_or_menu = (game_menu_open_ || (menu_panel_ && menu_panel_->is_open()) ||
                                (in_match && hud_.is_modal_open() && !hud_.countdown_takes_camera()));
    const bool ping_open = in_match && hud_.is_ping_wheel_active();
    const std::vector<GamepadAction> actions = gamepad_.update(snap, dt, in_match, modal_or_menu, ping_open);
    hud_.set_edge_scroll_disabled(edge_scroll_disabled());
    hud_.set_minimap_pan_locked(controller_cursor_active() || replay_camera_locked());
    for (const GamepadAction& act : actions) {
        dispatch_gamepad_action(act);
    }
}

void Application::dispatch_gamepad_action(const GamepadAction& action) {
    const Uint64 now = SDL_GetTicksNS();   // (SDL3 event timestamps: nanoseconds)
    const Uint32 win_id = (window_ != nullptr) ? SDL_GetWindowID(window_) : 0u;

    const auto send_mouse_motion = [&](int32_t x, int32_t y) {
        SDL_Event ev{};
        ev.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.timestamp = now;
        ev.motion.windowID = win_id;
        ev.motion.x = static_cast<float>(x);
        ev.motion.y = static_cast<float>(y);
        ev.motion.state = (gamepad_.left_held() ? SDL_BUTTON_LMASK : 0u) |
                          (gamepad_.right_held() ? SDL_BUTTON_RMASK : 0u);
        mouse_screen_x_ = x;
        mouse_screen_y_ = y;
        mouse_has_moved_ = true;
        pointer_outside_ = false;
        pointer_left_explicitly_ = false;
        touch_pointer_lifted_ = false;
        if (feed_game_menu_panel(ev)) return;
        if (state_ == AppState::StartMenu) {
            handle_menu_event(ev);
        } else if (state_ == AppState::OnlineLobbies) {
            handle_online_lobbies_event(ev);
        } else if (state_ == AppState::MapSelect) {
            if (launch_sync_active()) handle_launch_sync_3d_event(ev);
            else if (use_ui_3d()) handle_map_select_3d_event(ev);
            else map_select_.handle_mouse_motion(x, y);
        } else if (state_ == AppState::QuickHelp) {
            quick_help_move(x, y);
        } else if (state_ == AppState::Playing) {
            handle_mouse_motion(ev.motion);
        }
    };

    const auto send_mouse_button = [&](Uint32 type, Uint8 button, int32_t x, int32_t y) {
        SDL_Event ev{};
        ev.type = type;
        ev.button.timestamp = now;
        ev.button.windowID = win_id;
        ev.button.button = button;
        ev.button.down = (type == SDL_EVENT_MOUSE_BUTTON_DOWN);
        ev.button.clicks = 1;
        ev.button.x = static_cast<float>(x);
        ev.button.y = static_cast<float>(y);
        mouse_screen_x_ = x;
        mouse_screen_y_ = y;
        mouse_has_moved_ = true;
        pointer_outside_ = false;
        pointer_left_explicitly_ = false;
        touch_pointer_lifted_ = false;
        if (feed_game_menu_panel(ev)) return;
        if (state_ == AppState::Loading) {
            if (type == SDL_EVENT_MOUSE_BUTTON_DOWN) finish_loading();
            return;
        }
        if (state_ == AppState::QuickHelp) {
            if (button == SDL_BUTTON_LEFT) {
                if (type == SDL_EVENT_MOUSE_BUTTON_DOWN) quick_help_press(x, y);
                else quick_help_release(x, y);
            }
            return;
        }
        if (state_ == AppState::StartMenu) {
            handle_menu_event(ev);
            return;
        }
        if (state_ == AppState::OnlineLobbies) {
            handle_online_lobbies_event(ev);
            return;
        }
        if (state_ == AppState::MapSelect) {
            if (launch_sync_active()) handle_launch_sync_3d_event(ev);
            else if (use_ui_3d()) handle_map_select_3d_event(ev);
            else if (type == SDL_EVENT_MOUSE_BUTTON_DOWN) map_select_.handle_mouse_down(x, y, button);
            else map_select_.handle_mouse_up(x, y, button);
            return;
        }
        if (state_ == AppState::Playing) {
            handle_mouse_button(ev.button);
        }
    };

    const auto send_key = [&](SDL_Keycode sym, uint16_t mod = 0u) {
        SDL_Event ev{};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key.timestamp = now;
        ev.key.windowID = win_id;
        ev.key.down = true;
        ev.key.repeat = 0;
        ev.key.key = sym;
        ev.key.mod = mod;
        if (feed_game_menu_panel(ev)) return;
        if (state_ == AppState::Loading) {
            finish_loading();
            return;
        }
        if (state_ == AppState::QuickHelp) {
            quick_help_key(sym);
            return;
        }
        if (state_ == AppState::StartMenu) {
            handle_menu_event(ev);
            return;
        }
        if (state_ == AppState::OnlineLobbies) {
            handle_online_lobbies_event(ev);
            return;
        }
        if (state_ == AppState::MapSelect) {
            if (launch_sync_active()) handle_launch_sync_3d_event(ev);
            else if (use_ui_3d()) handle_map_select_3d_event(ev);
            else room_key_down(sym, mod, false);
            return;
        }
        if (state_ == AppState::Playing) {
            handle_key_down(ev.key);
        }
    };

    const auto send_hotkey = [&](HotkeyAction action_id) {
        const HotkeyChord chord = hotkeys_.get(action_id);
        if (!chord.valid()) return;
        const uint16_t mod = static_cast<uint16_t>((chord.ctrl ? SDL_KMOD_CTRL : 0) |
                                                   (chord.alt ? SDL_KMOD_ALT : 0) |
                                                   (chord.shift ? SDL_KMOD_SHIFT : 0));
        send_key(static_cast<SDL_Keycode>(chord.key), mod);
    };

    switch (action.kind) {
        case GamepadActionKind::CameraPan:
            if (state_ == AppState::Playing && !scorecard_.is_open() && renderer_ != nullptr) {
                if (opening_fly_in_.active()) interrupt_opening_fly_in();
                if (!replay_camera_locked() && (!hud_.is_modal_open() || hud_.countdown_takes_camera())) {
                    renderer_->camera().scroll_screen_f(action.dx, action.dy, current_level_.width(), current_level_.height());
                    if (replay_mode_) take_camera();
                }
            }
            break;

        case GamepadActionKind::CursorMove:
            send_mouse_motion(action.x, action.y);
            break;

        case GamepadActionKind::LeftDown:
            if (state_ == AppState::Playing && opening_fly_in_.active()) interrupt_opening_fly_in();
            send_mouse_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, action.x, action.y);
            break;

        case GamepadActionKind::LeftUp:
            send_mouse_button(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, action.x, action.y);
            break;

        case GamepadActionKind::RightDown:
            if (state_ == AppState::Playing && opening_fly_in_.active()) interrupt_opening_fly_in();
            send_mouse_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_RIGHT, action.x, action.y);
            break;

        case GamepadActionKind::RightUp:
            send_mouse_button(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_RIGHT, action.x, action.y);
            break;

        case GamepadActionKind::SpecialAbility:
            if (state_ == AppState::Playing && !scorecard_.is_open()) {
                if (opening_fly_in_.active()) interrupt_opening_fly_in();
                send_mouse_motion(action.x, action.y);
                send_mouse_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_RIGHT, action.x, action.y);
                send_mouse_button(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_RIGHT, action.x, action.y);
            }
            break;

        case GamepadActionKind::StopSelected:
            if (state_ == AppState::Playing && !scorecard_.is_open() && renderer_ != nullptr) {
                send_hotkey(HotkeyAction::Stop);
            }
            break;

        case GamepadActionKind::SelectAll:
            if (state_ == AppState::Playing && !scorecard_.is_open() && renderer_ != nullptr) {
                send_hotkey(HotkeyAction::SelectAll);
            }
            break;

        case GamepadActionKind::HomeHill:
            if (state_ == AppState::Playing && !scorecard_.is_open() && renderer_ != nullptr) {
                send_hotkey(HotkeyAction::HomeHill);
            }
            break;

        case GamepadActionKind::PrevAnt:
            if (state_ == AppState::Playing && !scorecard_.is_open() && renderer_ != nullptr) {
                send_hotkey(HotkeyAction::PrevAnt);
            }
            break;

        case GamepadActionKind::NextAnt:
            if (state_ == AppState::Playing && !scorecard_.is_open() && renderer_ != nullptr) {
                send_hotkey(HotkeyAction::NextAnt);
            }
            break;

        case GamepadActionKind::ZoomIn:
            if (state_ == AppState::Playing && view_zoom_allowed(action.x, action.y)) {
                step_zoom(+1, action.x, action.y);
            }
            break;

        case GamepadActionKind::ZoomOut:
            if (state_ == AppState::Playing && view_zoom_allowed(action.x, action.y)) {
                step_zoom(-1, action.x, action.y);
            }
            break;

        case GamepadActionKind::PingWheelBegin:
            if (state_ == AppState::Playing && !scorecard_.is_open() && !hud_.view_only() &&
                (!hud_.is_modal_open() || hud_.countdown_takes_camera())) {
                if (!hud_.is_quick_ping_armed()) hud_.toggle_quick_ping();
                send_mouse_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, action.x, action.y);
            }
            break;

        case GamepadActionKind::PingWheelUpdate:
            if (state_ == AppState::Playing && hud_.is_ping_wheel_active()) {
                hud_.update_ping_wheel(action.x, action.y);
            }
            break;

        case GamepadActionKind::PingWheelFinish:
            if (state_ == AppState::Playing && hud_.is_ping_wheel_active()) {
                hud_.finish_ping_wheel();
            }
            break;

        case GamepadActionKind::PingWheelCancel:
            if (state_ == AppState::Playing && (hud_.is_ping_wheel_active() || hud_.is_quick_ping_armed())) {
                hud_.cancel_ping_wheel();
            }
            break;

        case GamepadActionKind::CancelOrBack:
            send_key(SDLK_ESCAPE);
            break;

        case GamepadActionKind::Confirm:
            if (state_ == AppState::StartMenu && !(menu_panel_ && menu_panel_->is_open())) {
                send_mouse_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, action.x, action.y);
                send_mouse_button(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, action.x, action.y);
            } else {
                send_key(SDLK_RETURN);
            }
            break;

        case GamepadActionKind::TogglePauseMenu:
            if (menu_panel_ && menu_panel_->is_open()) {
                menu_panel_->close();
            } else if (state_ == AppState::Playing && !scorecard_.is_open()) {
                request_game_menu();
            } else if (state_ == AppState::StartMenu && use_ui_3d()) {
                open_start_menu_options();
            }
            break;

        case GamepadActionKind::MenuUp:
            send_key(SDLK_UP);
            break;

        case GamepadActionKind::MenuDown:
            send_key(SDLK_DOWN);
            break;

        case GamepadActionKind::MenuLeft:
            send_key(SDLK_LEFT);
            break;

        case GamepadActionKind::MenuRight:
            send_key(SDLK_RIGHT);
            break;

        case GamepadActionKind::MenuTabPrev:
            if (menu_panel_ && menu_panel_->is_open()) send_key(SDLK_UP);
            else if (scorecard_.is_open()) send_key(SDLK_LEFT);
            else send_key(SDLK_TAB, SDL_KMOD_SHIFT);
            break;

        case GamepadActionKind::MenuTabNext:
            if (menu_panel_ && menu_panel_->is_open()) send_key(SDLK_DOWN);
            else if (scorecard_.is_open()) send_key(SDLK_RIGHT);
            else send_key(SDLK_TAB);
            break;
    }
}

void Application::render_gamepad_overlay() {
    if (!renderer_ || !gamepad_.active()) return;

    // Subtle contextual button prompt bar using the active Xbox/PlayStation/Nintendo glyphs.
    const GamepadPrompts& p = gamepad_.prompts();
    std::string hint;
    if (menu_panel_ && menu_panel_->is_open()) {
        hint = std::string("[") + p.tab_prev + "/" + p.tab_next + "] Tabs   [" + p.confirm +
               "] Select   [" + p.cancel + "] Close";
    } else if (state_ == AppState::Playing && hud_.is_ping_wheel_active()) {
        hint = std::string("[L-Stick] Aim Ping   [") + p.confirm + "] Send   [" + p.cancel + "] Cancel";
    } else if (state_ == AppState::Playing && !scorecard_.is_open()) {
        hint = std::string("[R-Stick] Pan   [") + p.confirm + "/" + p.select_drag + "] Select/Box   [" +
               p.order + "/" + p.special + "] Order/Ability   [" + p.ping_wheel + "] Ping   [" +
               p.prev_ant + "/" + p.next_ant + "] Ants   [" + p.pause + "] Menu";
    } else {
        hint = std::string("[D-Pad/L-Stick] Navigate   [R-Stick+") + p.select_drag + "] Point   [" +
               p.confirm + "] Confirm   [" + p.cancel + "] Back";
    }

    const int32_t tw = renderer_->get_text_width(hint, FontSize::Px10);
    const int32_t pad_x = 10;
    const int32_t bar_w = tw + pad_x * 2;
    const int32_t bar_h = 18;
    const int32_t bx = std::max<int32_t>(8, (picture_.w - bar_w) / 2);
    const int32_t by = 8;
    renderer_->fill_rect(bx, by, bar_w, bar_h, {10, 14, 22, 188});
    renderer_->draw_rect(bx, by, bar_w, bar_h, {240, 188, 86, 130});
    renderer_->draw_text(hint, bx + pad_x, by + 4, {242, 236, 220, 235}, FontSize::Px10);
}

}  // namespace ants::app
