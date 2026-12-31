// What the player does, as the application takes it (application.hpp): the sounds of the screens, the events of SDL, the window and its fullscreen, the keys, the mouse, and the vote of a room that has ended its match.

#include <algorithm>
#include <cmath>
#include <limits>

#include "ants_app/application.hpp"
#include "ants_app/sdl_platform.hpp"
#include "ants_app/tactical_ping.hpp"
#include "ants_app/pointer_clamp.hpp"
#include "application_internal.hpp"
#ifdef _WIN32
#include "print_screen_hook.hpp"
#endif

namespace ants::app {

using namespace application_detail;

// A UI sound. The click of a pressed button (buttonclick.wav, the first frame of its pressed clip) belongs to that button's sprite: it is cut when the button is
// released and its clip is replaced by the raised one (FUN_0102c0db -> StopTracked), so a short click is cut short. The other UI sounds are not tied to a release.
void Application::play_ui_sound(uint32_t sound_id) {
    const uint32_t owner = (sound_id == sim::SoundID::ButtonClick) ? kUiPressOwner : 0u;
    play_effect(sound_id, owner);
}

// A sound effect that no tick makes (the buttons, the can't-go cue): a background step makes none, the page is not heard
void Application::play_effect(uint32_t sound_id, uint32_t owner) {
    if (background_stepping_) return;
    audio_mixer_.play_sfx(sound_id, 1.0f, 255, false, owner);
}

void Application::release_ui_sounds() {
    audio_mixer_.stop_owner(kUiPressOwner);
}

void Application::handle_events() {
#ifdef _WIN32
    screenshot_requests_ = std::min(3u, screenshot_requests_ + PrintScreenHook::take_requests());
#endif
    SDL_Event event;
    bool pointer_gone = false;                               // the last event took the pointer away (pointer_gone_after: a release outside the window, a lifted finger)
    bool pointer_gone_touch = false;
    // A run with a start menu: a left press or release that changes the screen or the panel begins the rule for the rest of its click sequence (swallow_menu_gesture). The change is looked
    // for when the next event comes and when the events end: the handlers below leave their loop body by `continue`.
    uint32_t screen_before = menu_enabled_ ? screen_signature() : 0u;
    bool left_event = false;
    uint32_t left_event_ms = 0;
    const auto watch_screen = [&]() {
        if (!menu_enabled_) return;
        const uint32_t now_screen = screen_signature();
        if (left_event && now_screen != screen_before) begin_menu_gesture(left_event_ms);
        screen_before = now_screen;
        left_event = false;
    };
    bool touch_timers_run = false;                           // the touch model's clock runs once per call, after the events (a finger that rests makes a hold due without any event)
    for (;;) {
        bool have_raw_btn = false;
        bool raw_btn_outside = false;
        if (!touch_queue_.empty()) {
            if (!take_touch_event(event)) continue;          // (a pan, a zoom, the end of a press: done there; a mouse event is handled below like any that SDL sends)
        } else if (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_FINGER_DOWN || event.type == SDL_EVENT_FINGER_MOTION || event.type == SDL_EVENT_FINGER_UP) {
                const SDL_TouchDeviceType dev_type = SDL_GetTouchDeviceType(event.tfinger.touchID);
                if (dev_type == SDL_TOUCH_DEVICE_INDIRECT_RELATIVE || dev_type == SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE) {
                    // MacBook / laptop trackpad indirect finger events must NOT enter the direct touchscreen model
                    // (which would swallow two-finger scrolls and set pointer_outside_ on finger lift).
                    continue;
                }
                gamepad_.on_other_input();
                if (!game_menu_open_) feed_touch(event.tfinger);   // (what the model says is queued and comes first, before the next event of SDL's; no finger is the game's while the settings panel is up)
                continue;
            }
            if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                handle_gamepad_device_event(event);
                continue;
            }
            if (event.type == touch_cancel_event_type()) {   // (the page's touchcancel, behind the finger events that came before it: cancel_touch_queued)
                cancel_touch();
                continue;
            }
            // Coalesce consecutive SDL_EVENT_MOUSE_MOTION bursts from high-polling-rate mice into a single event
            // while preserving exact FIFO ordering relative to buttons, keys, wheel, and window events.
            if (event.type == SDL_EVENT_MOUSE_MOTION) {
                SDL_Event next{};
                while (SDL_PeepEvents(&next, 1, SDL_PEEKEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1 &&
                       next.type == SDL_EVENT_MOUSE_MOTION &&
                       next.motion.windowID == event.motion.windowID &&
                       next.motion.which == event.motion.which &&
                       next.motion.state == event.motion.state) {
                    if (SDL_PeepEvents(&next, 1, SDL_GETEVENT, SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_MOTION) != 1) break;
                    const float sum_xrel = event.motion.xrel + next.motion.xrel;
                    const float sum_yrel = event.motion.yrel + next.motion.yrel;
                    event = next;
                    event.motion.xrel = sum_xrel;
                    event.motion.yrel = sum_yrel;
                }
            }
            // Under Gl2dBackend (handles_event_scaling() == false), SDL delivers raw window-point coordinates for mouse events.
            // Transform ONLY raw SDL_PollEvent mouse events here; take_touch_event() already produces logical canvas coordinates.
            if (renderer_ && !renderer_->handles_event_scaling()) {
                if (event.type == SDL_EVENT_MOUSE_MOTION) {
                    float lx = 0.0f;
                    float ly = 0.0f;
                    renderer_->window_to_logical(event.motion.x, event.motion.y, lx, ly);
                    event.motion.x = std::floor(lx);                 // (whole canvas pixels, as before: SDL3's coordinates are floats)
                    event.motion.y = std::floor(ly);
                } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                    if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                        if (window_ == nullptr || event.button.windowID != SDL_GetWindowID(window_)) {
                            raw_btn_outside = true;
                        } else {
                            int ww = 0;
                            int wh = 0;
                            SDL_GetWindowSize(window_, &ww, &wh);
                            raw_btn_outside = (event.button.x < 0.0f || event.button.y < 0.0f ||
                                               event.button.x >= static_cast<float>(ww) || event.button.y >= static_cast<float>(wh));
                        }
                        have_raw_btn = true;
                    }
                    float lx = 0.0f;
                    float ly = 0.0f;
                    renderer_->window_to_logical(event.button.x, event.button.y, lx, ly);
                    event.button.x = std::floor(lx);
                    event.button.y = std::floor(ly);
                }
            }
        } else if (!touch_timers_run) {
            touch_timers_run = true;
            queue_touch(touch_.update(touch_now()));
            continue;
        } else {
            break;
        }
        watch_screen();
        left_event = (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) && event.button.button == SDL_BUTTON_LEFT;
        left_event_ms = left_event ? sdl::event_ms(event.button.timestamp) : 0u;
        if (pointer_gone) {
            pointer_outside_ = true;                         // ... marked once that event has been handled (its handlers clear the mark)
            pointer_left_explicitly_ = true;
            if (pointer_gone_touch) touch_pointer_lifted_ = true;
        }
        update_picture();                                    // (a screen that an earlier event of this frame changed)
        const bool btn_outside = (event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                                 (have_raw_btn ? raw_btn_outside : button_outside_window(event.button));
        pointer_gone = pointer_gone_after(event, btn_outside);   // raw pre-transform window bounds (no lossy floor round-trip)
        pointer_gone_touch = pointer_gone && (event.type == SDL_EVENT_MOUSE_BUTTON_UP) && (event.button.which == SDL_TOUCH_MOUSEID);
        if ((event.type == SDL_EVENT_MOUSE_MOTION && event.motion.which != SDL_TOUCH_MOUSEID) ||
            ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) && event.button.which != SDL_TOUCH_MOUSEID) ||
            (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.which != SDL_TOUCH_MOUSEID)) {
            touch_pointer_lifted_ = false;
            touch_seen_ = false;
        }
        clamp_pointer_event(event, picture_);                // a pointer over a black bar of a wide window is the pointer on the edge of the picture (pointer_clamp.hpp); the canvas's
                                                             // position becomes the picture's own (the picture's corner subtracted): the 640 x 480 picture centred in a 960 x 540 canvas
        if (event.type == SDL_EVENT_QUIT) {
#if defined(__EMSCRIPTEN__)
            quit();
#else
            // OS window close (X button / Cmd+Q) always exits the application immediately,
            // even during an interactive match where Leave Game returns to the lobby.
            if (menu_enabled_) start_menu_.flush();
            if (launched_from_external_lobby() && !on_back_to_room_ && !on_back_to_hub_ && !match_running()) {
                back_to_room();
                return;
            }
            if (net_) net_->leave();
            is_running_ = false;
#endif
            return;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) release_ui_sounds();                         // (the setup screen takes its mouse events in the loop below)

        if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST) handle_window_event(event.window);

        // Let Controls capture the current shortcut, including F12, when rebinding.
#if !defined(__EMSCRIPTEN__)
        const bool rebinding = menu_panel_ && menu_panel_->capturing_hotkey() >= 0;
        if (!rebinding && (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
            hotkeys_.matches(HotkeyAction::Screenshot, hotkey_keycode_for_mouse_button(event.button.button),
                             static_cast<uint16_t>(SDL_GetModState()))) {
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && screenshot_requests_ < 3) ++screenshot_requests_;
            continue;
        }
#endif
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
            const auto& key = event.key;
            const bool print = key.scancode == SDL_SCANCODE_PRINTSCREEN || key.key == SDLK_PRINTSCREEN;
#if !defined(__EMSCRIPTEN__)
#ifdef _WIN32
            if (print && PrintScreenHook::installed()) continue; // Never count an SDL echo twice.
#endif
            const bool typing = (key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) == 0 &&
                                key.key >= 32 && key.key <= 126 && hud_.chat_takes_text();
            if (print || (!rebinding && !typing && hotkeys_.matches(HotkeyAction::Screenshot, static_cast<int32_t>(key.key), key.mod))) {
                if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && screenshot_requests_ < 3) {
                    ++screenshot_requests_;
                }
                continue;
            }
#endif
            if (print || key.key == SDLK_SYSREQ) {
                if (event.type == SDL_EVENT_KEY_DOWN) request_swapchain_refresh(2);
                continue;
            }
        }

        if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            gamepad_.on_other_input();
            if (event.type == SDL_EVENT_MOUSE_MOTION) gamepad_.sync_cursor(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            else gamepad_.sync_cursor(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
        }
        // Alt+Enter: fullscreen on / off (native builds). The key is the window's, not a screen's: no screen sees it (Enter would send the chat text), and a held key toggles once.
        if (event.type == SDL_EVENT_KEY_DOWN && (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) && (event.key.mod & SDL_KMOD_ALT) != 0) {
            if (event.key.repeat == 0) toggle_fullscreen();
            continue;
        }

        if (state_ == AppState::Loading) {
            if (event.type == SDL_EVENT_MOUSE_MOTION) note_pointer(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));            // the pointer is global in the original: the next screen knows it
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                finish_loading();
            }
            continue;
        }

        if (state_ == AppState::QuickHelp) {
            if (event.type == SDL_EVENT_MOUSE_MOTION) {
                mouse_screen_x_ = static_cast<int32_t>(event.motion.x);
                mouse_screen_y_ = static_cast<int32_t>(event.motion.y);
                mouse_has_moved_ = true;
                pointer_outside_ = false;
                pointer_left_explicitly_ = false;
                quick_help_move(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                mouse_screen_x_ = static_cast<int32_t>(event.button.x);
                mouse_screen_y_ = static_cast<int32_t>(event.button.y);
                mouse_has_moved_ = true;
                pointer_outside_ = false;
                pointer_left_explicitly_ = false;
                if (event.button.button == SDL_BUTTON_LEFT) {
                    if (swallow_menu_gesture(event.button.clicks, sdl::event_ms(event.button.timestamp))) quick_help_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));       // (the second click of the one that opened the quick help)
                    else quick_help_press(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
                }
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                mouse_screen_x_ = static_cast<int32_t>(event.button.x);
                mouse_screen_y_ = static_cast<int32_t>(event.button.y);
                if (event.button.button == SDL_BUTTON_LEFT) quick_help_release(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                quick_help_key(event.key.key);
            }
            continue;
        }

        if (state_ == AppState::StartMenu) {
            if (feed_game_menu_panel(event)) continue;           // Options panel opened from 3D Start Menu takes input first
            if (game_menu_takes(event)) continue;
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT && swallow_menu_gesture(event.button.clicks, sdl::event_ms(event.button.timestamp))) {
                note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
                if (use_ui_3d()) start_menu_3d_.on_mouse_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), picture_.w, picture_.h, start_menu_);
                else start_menu_.on_mouse_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));          // the pointer is there (a hover); nothing is pressed
                continue;
            }
            handle_menu_event(event);
            continue;
        }

        if (state_ == AppState::OnlineLobbies) {
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT && swallow_menu_gesture(event.button.clicks, sdl::event_ms(event.button.timestamp))) {
                note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
                online_lobbies_3d_.on_mouse_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), picture_.w, picture_.h);
                continue;
            }
            handle_online_lobbies_event(event);
            continue;
        }

        if (state_ == AppState::MapSelect) {
            if (launch_sync_active()) {
                handle_launch_sync_3d_event(event);
                continue;
            }
            if (use_ui_3d()) {
                handle_map_select_3d_event(event);
                continue;
            }
            switch (event.type) {
                case SDL_EVENT_KEY_DOWN:
                    room_key_down(event.key.key, static_cast<uint16_t>(event.key.mod), event.key.repeat != 0);       // (the screen's keys, or the chat input of a room)
                    break;
                case SDL_EVENT_TEXT_INPUT:
                    room_text_input(event.text.text);
                    break;
                case SDL_EVENT_MOUSE_MOTION:
                    mouse_screen_x_ = static_cast<int32_t>(event.motion.x);
                    mouse_screen_y_ = static_cast<int32_t>(event.motion.y);
                    mouse_has_moved_ = true;
                    pointer_outside_ = false;
                    pointer_left_explicitly_ = false;
                    map_select_.handle_mouse_motion(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    mouse_screen_x_ = static_cast<int32_t>(event.button.x);
                    mouse_screen_y_ = static_cast<int32_t>(event.button.y);
                    mouse_has_moved_ = true;
                    pointer_outside_ = false;
                    pointer_left_explicitly_ = false;
                    if (event.button.button == SDL_BUTTON_LEFT && swallow_the_rest_of_a_click(event.button.clicks, sdl::event_ms(event.button.timestamp))) {
                        map_select_.handle_mouse_motion(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));       // the pointer is there (a hover); nothing is pressed
                        break;
                    }
                    if (room_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button)) break;                    // (a click on a room's status line opens its chat input)
                    map_select_.handle_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button);
                    break;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    mouse_screen_x_ = static_cast<int32_t>(event.button.x);
                    mouse_screen_y_ = static_cast<int32_t>(event.button.y);
                    mouse_has_moved_ = true;
                    pointer_outside_ = false;
                    pointer_left_explicitly_ = false;
                    if (room_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button)) break;                      // (the release of a press that the chat input took)
                    map_select_.handle_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button);
                    break;
                default:
                    break;
            }
            continue;
        }

        if (feed_game_menu_panel(event)) continue;           // (the desktop's drawn settings panel is up: it takes the keys, text, pointer and wheel)
        if (game_menu_takes(event)) continue;                // (the settings panel is up: its keys, text, clicks and wheel are the panel's)

        // Gameplay Event Dispatch
        if (state_ == AppState::Playing && !scorecard_.is_open() && opening_fly_in_.active()) {
            const bool is_drag = (event.type == SDL_EVENT_MOUSE_MOTION && event.motion.state != 0);
#if SDL_VERSION_ATLEAST(3, 4, 0)
            const bool is_pinch = (event.type == SDL_EVENT_PINCH_UPDATE && std::fabs(event.pinch.scale - 1.0f) > 1e-4f);
#else
            const bool is_pinch = false;
#endif
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_WHEEL ||
                event.type == SDL_EVENT_KEY_DOWN || is_drag || is_pinch) {
                interrupt_opening_fly_in();
            }
        }
        switch (event.type) {
            case SDL_EVENT_TEXT_INPUT:
                if (state_ == AppState::Playing && !disconnect_modal_ && !catch_up_screen_active()) {
                    hud_.handle_text_input(event.text.text);
                }
                break;
            case SDL_EVENT_KEY_DOWN:
                handle_key_down(event.key);
                break;
            case SDL_EVENT_KEY_UP:
                if (event.key.key == SDLK_TAB) {
                    hud_.hud_3d().set_score_tab_held(false);
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                handle_mouse_motion(event.motion);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                handle_mouse_button(event.button);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                handle_mouse_wheel(event.wheel);
                break;
#if SDL_VERSION_ATLEAST(3, 4, 0)
            case SDL_EVENT_PINCH_UPDATE:
                handle_trackpad_pinch(event.pinch.scale - 1.0f, sdl::event_ms(event.pinch.timestamp));
                break;
#endif
            default:
                break;
        }
    }
    watch_screen();
    if (pointer_gone) {
        pointer_outside_ = true;
        pointer_left_explicitly_ = true;
        if (pointer_gone_touch) touch_pointer_lifted_ = true;
    }
    end_game_menu_frame();
}

// Is the position of a button event, as SDL delivered it (before the clamp), outside the window? Not merely outside the picture: the black bars are part of
// the window. SDL gives the position in the picture's coordinates (SDL_SetRenderLogicalPresentation); SDL_RenderCoordinatesToWindow (SDL 2.0.18; the game already
// needs 2.0.22 for SDL_HINT_VIDEO_DRIVER) takes it back to the window's. An event that names no window of ours (windowID 0: SDL had no mouse focus, so the
// pointer was not over the window, and the position was not mapped either; the web build's release after a LEAVE) is outside.
bool Application::button_outside_window(const SDL_MouseButtonEvent& button) const {
    if (window_ == nullptr || button.windowID != SDL_GetWindowID(window_)) return true;
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(window_, &w, &h);
    int32_t wx = static_cast<int32_t>(button.x);
    int32_t wy = static_cast<int32_t>(button.y);
    if (renderer_) {
        renderer_->logical_to_window(static_cast<float>(button.x), static_cast<float>(button.y), wx, wy);
    }
    return wx < 0 || wy < 0 || wx >= w || wy >= h;
}

void Application::handle_window_event(const SDL_WindowEvent& we) {
    if (we.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        window_focused_ = false;
        pointer_outside_ = true;                                               // unfocused window must never edge-scroll when cursor crosses onto another monitor
        replay_map_dragging_ = false;
        cancel_touch();                                                        // (a finger whose lift will never be heard of must not hold a press, nor block the next ones)
        cancel_gamepad_holds();
        vote_press_ = {};
        disconnect_dragging_ = false;
        wheel_.reset();                                                        // drop partial wheel/trackpad scroll accumulator across OS overlay / focus transitions
        if (smooth_zoom_active_) {
            smooth_zoom_active_ = false;
            if (renderer_) zoom_target_ = renderer_->camera().zoom;            // freeze camera zoom at current visible level while unfocused
        }
        if (menu_panel_) menu_panel_->cancel_press();                          // (nor a drag of the settings menu's slider that will never see its release)
        hud_.clear_hover();
        hud_.hud_3d().set_score_tab_held(false);
        set_app_active(false);
        request_swapchain_refresh(2);                                          // flush current live frame to DWM when OS overlays (e.g. Snipping Tool) take focus
        if (!config_.headless) {
            (void)sync_cursor_visibility(CursorType::Normal, false);           // not ours to hide while another window has the input
        }
    }
    if (we.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        sync_win32_dwm_composition(false);
        window_focused_ = true;
        pointer_left_explicitly_ = false;
        touch_pointer_lifted_ = false;
        wheel_.reset();
        set_app_active(true);
        request_swapchain_refresh(2);
        refresh_transition_cursor();
        update_mouse_grab();
    }
    if (we.type == SDL_EVENT_WINDOW_EXPOSED) {
        request_swapchain_refresh(2);                                          // DWM / OS overlay invalidated surface: force synchronous GPU flush on next frames
    }
    if (we.type == SDL_EVENT_WINDOW_MOUSE_ENTER) {
        pointer_outside_ = false;
        pointer_left_explicitly_ = false;
        touch_pointer_lifted_ = false;
        refresh_transition_cursor();                                           // the game's own cursor takes over inside the window
    }
    if (we.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        bool ignore_spurious_leave = false;
#if !defined(__EMSCRIPTEN__)
        if (!config_.headless && window_ != nullptr) {
            const char* drv = SDL_GetCurrentVideoDriver();
            const bool dummy_drv = (drv != nullptr && std::strcmp(drv, "dummy") == 0);
            const SDL_WindowFlags wf = SDL_GetWindowFlags(window_);
            const bool fs_grabbed = (wf & SDL_WINDOW_FULLSCREEN) != 0 &&
                                    (wf & SDL_WINDOW_INPUT_FOCUS) != 0 &&
                                    (wf & SDL_WINDOW_MOUSE_GRABBED) != 0;
            const bool focused_mouse_inside = !dummy_drv &&
                                              (wf & SDL_WINDOW_INPUT_FOCUS) != 0 &&
                                              (SDL_GetMouseFocus() == window_);
            if (fs_grabbed || focused_mouse_inside) {
                float gxf = 0.0f, gyf = 0.0f;
                int wx = 0, wy = 0, ww = 0, wh = 0;
                SDL_GetGlobalMouseState(&gxf, &gyf);
                const int gx = static_cast<int>(gxf);
                const int gy = static_cast<int>(gyf);
                SDL_GetWindowPosition(window_, &wx, &wy);
                SDL_GetWindowSize(window_, &ww, &wh);
                if (fs_grabbed) {
                    if (gx >= wx - 1 && gy >= wy - 1 && gx <= wx + ww && gy <= wy + wh) {
                        ignore_spurious_leave = true;
                    }
                } else if (point_inside_window_rect(gx, gy, wx, wy, ww, wh)) {
                    ignore_spurious_leave = true;
                }
            }
        }
#endif
        if (!ignore_spurious_leave) {
            pointer_outside_ = true;                                           // no more motion arrives: the last position must not keep the map scrolling
            pointer_left_explicitly_ = true;
            hud_.clear_hover();
            hud_.hud_3d().set_score_tab_held(false);
            if (!config_.headless) {
                (void)sync_cursor_visibility(CursorType::Normal, false);
            }
        }
    }
    if (we.type == SDL_EVENT_WINDOW_MINIMIZED || we.type == SDL_EVENT_WINDOW_HIDDEN) {
        cancel_touch();
        is_paused_ = true;
        midi_player_.pause();
    }
    if (we.type == SDL_EVENT_WINDOW_RESTORED || we.type == SDL_EVENT_WINDOW_SHOWN) {
        is_paused_ = false;
        midi_player_.resume();
        request_swapchain_refresh(2);
        refresh_transition_cursor();
    }
    if (we.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) cancel_touch();              // (a rotation, a fullscreen toggle, the address bar: the same spot of the glass is another pixel of the picture, and a finger that rests would become a drag)
    if (we.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || we.type == SDL_EVENT_WINDOW_RESIZED || we.type == SDL_EVENT_WINDOW_MAXIMIZED ||
        we.type == SDL_EVENT_WINDOW_RESTORED) {
        sync_win32_dwm_composition(false);
        if (renderer_ && window_) {
            const SDL_WindowFlags wf = SDL_GetWindowFlags(window_);
            config_.fullscreen = sdl::is_fullscreen(window_);
            if (sdl::is_desktop_fullscreen(window_)) {
                display_mode_ = win32_borderless_for_fullscreen_ ? game_menu::DisplayMode::Fullscreen : game_menu::DisplayMode::Borderless;
                last_fullscreen_mode_ = display_mode_;
            } else if (config_.fullscreen) {
                display_mode_ = game_menu::DisplayMode::Fullscreen;
                last_fullscreen_mode_ = game_menu::DisplayMode::Fullscreen;
            } else {
                win32_borderless_for_fullscreen_ = false;
                display_mode_ = game_menu::DisplayMode::Windowed;
            }
            if (aspect_auto_ && (wf & SDL_WINDOW_MINIMIZED) == 0 && !is_paused_) {
                sync_auto_aspect_for_current_display();
            }
            renderer_->refit_canvas();                           // SDL's logical size applied again for the window's size now: the picture is scaled to what fits, centred
            request_swapchain_refresh(2);
        }
#if defined(__APPLE__)
        // Cocoa keeps the previous mouse confinement rect when a grabbed window resizes or switches display mode;
        // release before update_mouse_grab() so SDL2 refreshes the grab bounds to the new window/display dimensions.
        if (window_ && !config_.headless && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MOUSE_GRABBED) != 0) {
            SDL_SetWindowMouseGrab(window_, false);
        }
#endif
        update_mouse_grab();
        refresh_transition_cursor();
    }
}

void Application::choose_fullscreen() {
#if defined(__EMSCRIPTEN__)
    // Browser fullscreen is owned exclusively by the web page (ants_set_page_fullscreen).
    // Never request SDL_WINDOW_FULLSCREEN_DESKTOP on Emscripten, which queues a deferred
    // #canvas fullscreen request and locks SDL resize handling to screen.width x screen.height.
    target_display_index_ = 0;
    refresh_display_monitors();
    resolution_w_ = 0;
    resolution_h_ = 0;
    display_mode_ = game_menu::DisplayMode::Windowed;
    display_mode_explicit_ = false;
    config_.fullscreen = false;
    match_fullscreen_wanted_ = false;
    return;
#else
    const bool in_grid = config_.grid_cols > 0 && config_.grid_rows > 0;
    if (config_.display_index >= 0) {
        target_display_index_ = config_.display_index;
    } else if (config_store_.has("monitor")) {
        target_display_index_ = config_store_.get_int("monitor", 0, 0, 16);
    } else {
        target_display_index_ = 0;
    }
    refresh_display_monitors();
    resolution_w_ = 0;
    resolution_h_ = 0;
    if (config_.has_window_size) {
        resolution_w_ = config_.window_w;
        resolution_h_ = config_.window_h;
    } else if (config_store_.has("resolution")) {
        int32_t rw = 0;
        int32_t rh = 0;
        std::string why;
        if (parse_window_size(config_store_.get_string("resolution", "", 24), rw, rh, why) && rw >= 640 && rh >= 480) {
            resolution_w_ = rw;
            resolution_h_ = rh;
        }
    }
    if (config_.display_mode_given || config_.fullscreen_given) {
        display_mode_ = config_.display_mode_given
            ? config_.display_mode
            : (config_.fullscreen ? game_menu::DisplayMode::Borderless : game_menu::DisplayMode::Windowed);
        config_.fullscreen = (display_mode_ != game_menu::DisplayMode::Windowed);
        match_fullscreen_wanted_ = config_.fullscreen;
        display_mode_explicit_ = true;
    } else if (config_.fullscreen) {
        display_mode_ = game_menu::DisplayMode::Borderless;
        match_fullscreen_wanted_ = true;
        display_mode_explicit_ = false;
    } else if (config_store_.has("display_mode")) {
        game_menu::DisplayMode parsed = game_menu::DisplayMode::Borderless;
        if (game_menu::parse_display_mode(config_store_.get_string("display_mode", "", 16), parsed)) {
            display_mode_ = parsed;
            display_mode_explicit_ = true;
            match_fullscreen_wanted_ = (display_mode_ != game_menu::DisplayMode::Windowed);
            if (!in_grid && config_.screenshot_path.empty()) {
                config_.fullscreen = match_fullscreen_wanted_;
            }
        } else {
            match_fullscreen_wanted_ = config_store_.has("fullscreen")
                ? (config_store_.get_string("fullscreen", "on", 8) != "off")
                : true;
            display_mode_ = match_fullscreen_wanted_ ? game_menu::DisplayMode::Borderless : game_menu::DisplayMode::Windowed;
            display_mode_explicit_ = false;
        }
    } else if (config_store_.has("fullscreen")) {
        match_fullscreen_wanted_ = config_store_.get_string("fullscreen", "on", 8) != "off";
        display_mode_ = match_fullscreen_wanted_ ? game_menu::DisplayMode::Borderless : game_menu::DisplayMode::Windowed;
        display_mode_explicit_ = false;
    } else {
        match_fullscreen_wanted_ = true;
        display_mode_ = game_menu::DisplayMode::Borderless;
        display_mode_explicit_ = false;
    }
    if (display_mode_ != game_menu::DisplayMode::Windowed) {
        last_fullscreen_mode_ = display_mode_;
    }
#endif
}

void Application::apply_match_fullscreen(bool enter) {
#if !defined(__EMSCRIPTEN__)
    if (window_ == nullptr || config_.headless) return;
    if (display_mode_explicit_) return;                  // explicit display_mode applies consistently to both menus and matches
    const bool in_grid = config_.grid_cols > 0 && config_.grid_rows > 0;
    const bool fixed_window = in_grid || config_.has_window_size || !config_.screenshot_path.empty();
    const bool sdl_fullscreen = sdl::is_fullscreen(window_);
    if (enter) {
        if (fixed_window || !match_fullscreen_wanted_ || sdl_fullscreen || os_fullscreen(window_)) return;
        const int display = effective_display_index();
        const int cur_display = sdl::window_display_index(window_);
        if (cur_display >= 0 && cur_display != display) {
            SDL_Rect db{0, 0, 0, 0};
            if (sdl::display_bounds(display, &db)) {
                int ww = 0;
                int wh = 0;
                SDL_GetWindowSize(window_, &ww, &wh);
                SDL_SetWindowPosition(window_, db.x + std::max(0, (db.w - ww) / 2), db.y + std::max(0, (db.h - wh) / 2));
            }
            refresh_display_resolutions();
        }
        if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_MOUSE_GRABBED) != 0) {
            SDL_SetWindowMouseGrab(window_, false);
        }
        sdl::set_desktop_fullscreen(window_);
        sync_win32_dwm_composition(true);
        request_swapchain_refresh(2);
        config_.fullscreen = true;
        display_mode_ = game_menu::DisplayMode::Borderless;
        auto_fullscreen_active_ = true;
        if (aspect_auto_) sync_auto_aspect_for_current_display();
        if (renderer_) renderer_->refit_canvas();
        update_mouse_grab();
        refresh_transition_cursor();
    } else {
        if (!auto_fullscreen_active_ || config_.fullscreen_given) return;
        auto_fullscreen_active_ = false;
        if (sdl_fullscreen) {
            if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_MOUSE_GRABBED) != 0) {
                SDL_SetWindowMouseGrab(window_, false);
            }
            sdl::set_windowed(window_);
            apply_window_layout();
            sync_win32_dwm_composition(true);
            request_swapchain_refresh(2);
            config_.fullscreen = false;
            display_mode_ = game_menu::DisplayMode::Windowed;
            if (aspect_auto_) sync_auto_aspect_for_current_display();
            if (renderer_) renderer_->refit_canvas();
            update_mouse_grab();
            refresh_transition_cursor();
        }
    }
#else
    (void)enter;
#endif
}

void Application::sync_win32_dwm_composition(bool force) {
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
    constexpr bool kIsWin32 = true;
#else
    constexpr bool kIsWin32 = false;
#endif
    const SDL_WindowFlags wf = window_ ? SDL_GetWindowFlags(window_) : SDL_WindowFlags{0};
    const bool is_opengl = window_ != nullptr && (wf & SDL_WINDOW_OPENGL) != 0;
    const bool desktop_fullscreen = window_ != nullptr && sdl::is_desktop_fullscreen(window_);
    const auto plan = compute_win32_dwm_composition_plan(kIsWin32, config_.headless, is_opengl, desktop_fullscreen);
    if (renderer_) renderer_->set_opaque_backbuffer_alpha(plan.enforce_opaque_backbuffer_alpha);
    if (window_ && (force || !win32_dwm_state_initialized_ || plan != win32_dwm_plan_)) {
        apply_win32_dwm_composition(window_, plan);
        win32_dwm_plan_ = plan;
        win32_dwm_state_initialized_ = true;
    }
}

game_menu::DisplayMode Application::current_display_mode() const noexcept {
#if defined(__EMSCRIPTEN__)
    return page_fullscreen_ ? game_menu::DisplayMode::Borderless : game_menu::DisplayMode::Windowed;
#else
    if (config_.headless || window_ == nullptr) return display_mode_;
    if (sdl::is_desktop_fullscreen(window_)) {
        return win32_borderless_for_fullscreen_ ? game_menu::DisplayMode::Fullscreen : game_menu::DisplayMode::Borderless;
    }
    if (sdl::is_fullscreen(window_)) return game_menu::DisplayMode::Fullscreen;
    if (os_fullscreen(window_)) return game_menu::DisplayMode::Borderless;
    return game_menu::DisplayMode::Windowed;
#endif
}

void Application::set_display_probe_for_test(std::optional<DisplayModeProbe> probe) {
    display_probe_ = std::move(probe);
    refresh_display_monitors();
    refresh_display_resolutions();
}

void Application::refresh_display_monitors() {
    display_monitors_.clear();
    if (display_probe_.has_value()) {
        const size_t capped = std::min<size_t>(display_probe_->monitors.size(), 16u);
        for (size_t i = 0; i < capped; ++i) {
            const auto& m = display_probe_->monitors[i];
            std::string name = m.name;
            if (name.empty()) {
                name = (i == 0u) ? "Primary Display" : ("Display " + std::to_string(i + 1u));
            }
            std::string label = std::to_string(i + 1u) + ": " + name;
            display_monitors_.push_back(DisplayMonitor{m.index, std::move(label), m.bounds});
        }
    } else {
#if !defined(__EMSCRIPTEN__)
        if (!config_.headless) {
            const int num = sdl::display_count();
            const int capped = std::min(num, 16);
            for (int i = 0; i < capped; ++i) {
                SDL_Rect bounds{0, 0, 0, 0};
                if (!sdl::display_bounds(i, &bounds)) {
                    bounds = SDL_Rect{0, 0, 0, 0};
                }
                const char* raw_name = sdl::display_name(i);
                std::string name;
                if (raw_name != nullptr) {
                    for (const char* p = raw_name; *p != '\0'; ++p) {
                        const unsigned char c = static_cast<unsigned char>(*p);
                        if (c >= 0x20u && c <= 0x7Eu) name.push_back(static_cast<char>(c));
                    }
                    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
                    while (!name.empty() && name.back() == ' ') name.pop_back();
                }
                if (name.empty() || name == "0" || name == "dummy") {
                    name = (i == 0) ? "Primary Display" : ("Display " + std::to_string(i + 1));
                }
                constexpr size_t kMaxNameLen = 16u;
                if (name.size() > kMaxNameLen) {
                    name.resize(kMaxNameLen - 3u);
                    while (!name.empty() && name.back() == ' ') name.pop_back();
                    name += "...";
                }
                std::string label = std::to_string(i + 1) + ": " + name;
                display_monitors_.push_back(DisplayMonitor{i, std::move(label), bounds});
            }
        }
#endif
    }
    if (display_monitors_.empty()) {
        SDL_Rect bounds{0, 0, 0, 0};
#if !defined(__EMSCRIPTEN__)
        (void)sdl::display_bounds(0, &bounds);
#endif
        display_monitors_.push_back(DisplayMonitor{0, "1: Primary Display", bounds});
    }
    target_display_index_ = std::clamp<int32_t>(
        target_display_index_,
        0,
        static_cast<int32_t>(display_monitors_.size()) - 1);
}

int Application::effective_display_index() const noexcept {
#if defined(__EMSCRIPTEN__)
    return 0;
#else
    if (!display_monitors_.empty()) {
        const int32_t clamped = std::clamp<int32_t>(
            target_display_index_,
            0,
            static_cast<int32_t>(display_monitors_.size()) - 1);
        return display_monitors_[static_cast<size_t>(clamped)].index;
    }
    const int num = sdl::display_count();
    if (num > 0) {
        return std::clamp<int>(static_cast<int>(target_display_index_), 0, num - 1);
    }
    return 0;
#endif
}

int Application::current_monitor_index() const {
    if (display_monitors_.empty()) return 0;
    return std::clamp<int>(static_cast<int>(target_display_index_), 0, static_cast<int>(display_monitors_.size()) - 1);
}

void Application::refresh_display_resolutions() {
    display_resolutions_.clear();
    auto add_mode = [&](int32_t w, int32_t h, int32_t hz, bool is_native = false) {
        if (w < 640 || h < 480) return;
        for (auto& existing : display_resolutions_) {
            if (existing.w == w && existing.h == h) {
                if (hz > existing.refresh_hz) existing.refresh_hz = hz;
                if (is_native) existing.is_native = true;
                return;
            }
        }
        display_resolutions_.push_back(DisplayResolution{w, h, hz, is_native});
    };
    if (display_probe_.has_value()) {
        if (!display_probe_->monitors.empty()) {
            const size_t idx = static_cast<size_t>(std::clamp<int32_t>(
                target_display_index_, 0, static_cast<int32_t>(display_probe_->monitors.size()) - 1));
            const auto& mon = display_probe_->monitors[idx];
            if (mon.native_w >= 640 && mon.native_h >= 480) {
                add_mode(mon.native_w, mon.native_h, mon.native_hz, true);
            }
            for (const auto& mode : mon.modes) {
                add_mode(mode.first, mode.second, 60, false);
            }
        }
    } else {
#if !defined(__EMSCRIPTEN__)
        const char* driver = SDL_GetCurrentVideoDriver();
        const bool is_dummy_driver = (driver != nullptr && std::string(driver) == "dummy");
        if (!is_dummy_driver) {
            const int display = effective_display_index();
            SDL_DisplayMode desktop{};
            if (sdl::desktop_display_mode(display, &desktop) && desktop.w >= 640 && desktop.h >= 480) {
                add_mode(desktop.w, desktop.h, static_cast<int32_t>(desktop.refresh_rate + 0.5f), true);
            }
            for (const SDL_DisplayMode& mode : sdl::fullscreen_display_modes(display)) {
                add_mode(mode.w, mode.h, static_cast<int32_t>(mode.refresh_rate + 0.5f), false);
            }
        }
#endif
    }
    if (display_resolutions_.size() <= 1) {
        static constexpr DisplayResolution kPresets[] = {
            {5120, 1440, 60, false}, {3840, 2160, 60, false}, {3840, 1600, 60, false},
            {3440, 1440, 60, false}, {2560, 1600, 60, false}, {2560, 1440, 60, false},
            {2560, 1080, 60, false}, {1920, 1200, 60, false}, {1920, 1080, 60, false},
            {1680, 1050, 60, false}, {1600, 900, 60, false},  {1440, 900, 60, false},
            {1366, 768, 60, false},  {1280, 1024, 60, false}, {1280, 800, 60, false},
            {1280, 720, 60, false},  {1024, 768, 60, false},  {800, 600, 60, false}
        };
        for (const auto& p : kPresets) add_mode(p.w, p.h, p.refresh_hz, false);
    }
    if (resolution_w_ >= 640 && resolution_h_ >= 480) {
        add_mode(resolution_w_, resolution_h_, 60, false);
    }
    std::sort(display_resolutions_.begin(), display_resolutions_.end(), [](const DisplayResolution& a, const DisplayResolution& b) {
        const int64_t area_a = static_cast<int64_t>(a.w) * static_cast<int64_t>(a.h);
        const int64_t area_b = static_cast<int64_t>(b.w) * static_cast<int64_t>(b.h);
        if (area_a != area_b) return area_a > area_b;
        return a.w > b.w;
    });
}

int Application::current_resolution_index() const {
    if (display_resolutions_.empty()) return 0;
    if (current_display_mode() == game_menu::DisplayMode::Borderless) {
        for (size_t i = 0; i < display_resolutions_.size(); ++i) {
            if (display_resolutions_[i].is_native) {
                return static_cast<int>(i);
            }
        }
    }
    int32_t target_w = resolution_w_;
    int32_t target_h = resolution_h_;
#if !defined(__EMSCRIPTEN__)
    if (current_display_mode() == game_menu::DisplayMode::Borderless && !config_.headless && window_ != nullptr) {
        const int display = effective_display_index();
        SDL_DisplayMode desktop{};
        if (sdl::desktop_display_mode(display, &desktop) && desktop.w >= 640 && desktop.h >= 480) {
            target_w = desktop.w;
            target_h = desktop.h;
        }
    }
#endif
    if ((target_w < 640 || target_h < 480) && window_ != nullptr) {
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(window_, &ww, &wh);
        if (ww >= 640 && wh >= 480) {
            target_w = ww;
            target_h = wh;
        }
    }
    for (size_t i = 0; i < display_resolutions_.size(); ++i) {
        if (display_resolutions_[i].w == target_w && display_resolutions_[i].h == target_h) {
            return static_cast<int>(i);
        }
    }
    size_t best = 0;
    int64_t best_dist = std::numeric_limits<int64_t>::max();
    for (size_t i = 0; i < display_resolutions_.size(); ++i) {
        const int64_t dw = static_cast<int64_t>(display_resolutions_[i].w) - target_w;
        const int64_t dh = static_cast<int64_t>(display_resolutions_[i].h) - target_h;
        const int64_t dist = dw * dw + dh * dh;
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return static_cast<int>(best);
}

bool Application::apply_display_mode(game_menu::DisplayMode mode, int32_t w, int32_t h, bool persist) {
#if defined(__EMSCRIPTEN__)
    (void)mode;
    (void)w;
    (void)h;
    (void)persist;
    return false;
#else
    display_mode_ = mode;
    if (mode != game_menu::DisplayMode::Windowed) last_fullscreen_mode_ = mode;
    match_fullscreen_wanted_ = (mode != game_menu::DisplayMode::Windowed);
    auto_fullscreen_active_ = false;
    display_mode_explicit_ = true;
    config_.fullscreen = match_fullscreen_wanted_;
    menu_settings_.display_mode = mode;
    menu_settings_.display_mode_explicit = true;
    if (w >= 640 && h >= 480) {
        resolution_w_ = w;
        resolution_h_ = h;
        menu_settings_.resolution = std::to_string(w) + "x" + std::to_string(h);
    }
    if (persist) {
        menu_settings_.write(config_store_, game_menu::kDisplayMode);
        if (w >= 640 && h >= 480) {
            menu_settings_.write(config_store_, game_menu::kResolution);
        }
    }
    if (window_ == nullptr || config_.headless) return true;

    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    const bool sdl_fullscreen = sdl::is_fullscreen(window_);
    const bool sdl_desktop_fullscreen = sdl::is_desktop_fullscreen(window_);
    if (!sdl_fullscreen && os_fullscreen(window_) && mode == game_menu::DisplayMode::Windowed) {
        return true;                                     // macOS fullscreen Space: left via OS controls
    }

    // Release active mouse grab before switching display mode / fullscreen / window size so SDL2 Cocoa
    // never retains a stale confinement rect from the previous smaller window size.
    if ((flags & SDL_WINDOW_MOUSE_GRABBED) != 0) {
        SDL_SetWindowMouseGrab(window_, false);
    }

    const int display = effective_display_index();
    const int cur_display = sdl::window_display_index(window_);
    const bool display_changed = (cur_display >= 0 && cur_display != display);
    const bool in_grid = config_.grid_cols > 0 && config_.grid_rows > 0;
    const char* sdl_drv = SDL_GetCurrentVideoDriver();
    const bool is_dummy_driver = (sdl_drv != nullptr && std::strcmp(sdl_drv, "dummy") == 0);

    auto query_display_area = [&](bool use_usable, SDL_Rect& area) -> bool {
        if (display_probe_.has_value() && !display_probe_->monitors.empty()) {
            const size_t idx = static_cast<size_t>(std::clamp<int32_t>(
                target_display_index_, 0, static_cast<int32_t>(display_probe_->monitors.size()) - 1));
            area = display_probe_->monitors[idx].bounds;
            return area.w > 0 && area.h > 0;
        }
        return use_usable
            ? (sdl::display_usable_bounds(display, &area) || sdl::display_bounds(display, &area))
            : (sdl::display_bounds(display, &area) || sdl::display_usable_bounds(display, &area));
    };

    auto move_window_to_display = [&](bool use_usable, int32_t w_hint = 0, int32_t h_hint = 0) {
        SDL_Rect area{0, 0, 0, 0};
        if (!query_display_area(use_usable, area)) return;
        int ww = w_hint;
        int wh = h_hint;
        if (ww <= 0 || wh <= 0) SDL_GetWindowSize(window_, &ww, &wh);
        const int32_t cx = area.x + std::max(0, (area.w - ww) / 2);
        const int32_t cy = area.y + std::max(0, (area.h - wh) / 2);
        SDL_SetWindowPosition(window_, cx, cy);
    };

    if (mode == game_menu::DisplayMode::Windowed) {
        win32_borderless_for_fullscreen_ = false;
        if (sdl_fullscreen) sdl::set_windowed(window_);
        refresh_display_resolutions();
        if (in_grid) {
            apply_window_layout();
        } else if (config_.has_window_size) {
            SDL_SetWindowSize(window_, config_.window_w, config_.window_h);
            if (!config_.has_window_pos || display_changed) {
                SDL_Rect area{0, 0, 0, 0};
                if (query_display_area(true, area)) {
                    int btop = 0, bleft = 0, bbottom = 0, bright = 0;
                    const bool b_ok = (SDL_GetWindowBordersSize(window_, &btop, &bleft, &bbottom, &bright));
                    const WindowBorders borders = (!is_dummy_driver || display_probe_.has_value())
                        ? normalize_window_borders(btop, bleft, bbottom, bright, b_ok)
                        : WindowBorders{0, 0, 0, 0};
                    const int32_t avail_w = std::max<int32_t>(0, area.w - borders.left - borders.right);
                    const int32_t avail_h = std::max<int32_t>(0, area.h - borders.top - borders.bottom);
                    const int32_t cx = std::max<int32_t>(area.x + borders.left, area.x + borders.left + (avail_w - config_.window_w) / 2);
                    const int32_t cy = std::max<int32_t>(area.y + borders.top, area.y + borders.top + (avail_h - config_.window_h) / 2);
                    SDL_SetWindowPosition(window_, cx, cy);
                }
            }
        } else if (!is_dummy_driver || display_probe_.has_value()) {
            SDL_Rect area{0, 0, 0, 0};
            if (query_display_area(true, area)) {
                int btop = 0, bleft = 0, bbottom = 0, bright = 0;
                const bool b_ok = (SDL_GetWindowBordersSize(window_, &btop, &bleft, &bbottom, &bright));
                const WindowBorders borders = normalize_window_borders(btop, bleft, bbottom, bright, b_ok);
                const WindowRect target = fit_windowed_client_rect(
                    WindowRect{area.x, area.y, area.w, area.h},
                    resolution_w_, resolution_h_,
                    canvas_width_of(aspect_), canvas_height_of(aspect_),
                    borders);
                SDL_SetWindowSize(window_, target.w, target.h);
                if (!config_.has_window_pos || display_changed) {
                    SDL_SetWindowPosition(window_, target.x, target.y);
                }
            } else if (resolution_w_ >= 640 && resolution_h_ >= 480) {
                SDL_SetWindowSize(window_, resolution_w_, resolution_h_);
            }
        } else if (resolution_w_ >= 640 && resolution_h_ >= 480) {
            SDL_SetWindowSize(window_, resolution_w_, resolution_h_);
            if (!config_.has_window_pos || display_changed) {
                move_window_to_display(true, resolution_w_, resolution_h_);
            }
        } else {
            apply_window_layout();
            if (display_changed) move_window_to_display(true);
        }
    } else if (mode == game_menu::DisplayMode::Borderless) {
        win32_borderless_for_fullscreen_ = false;
        if (!sdl_desktop_fullscreen || display_changed) {
            if (sdl_fullscreen) sdl::set_windowed(window_);
            if (display_changed || cur_display < 0) {
                move_window_to_display(false);
            }
            refresh_display_resolutions();
            sdl::set_desktop_fullscreen(window_);
        }
    } else {
        win32_borderless_for_fullscreen_ = false;
        if (sdl_fullscreen) sdl::set_windowed(window_);
        if (display_changed || cur_display < 0) {
            move_window_to_display(false);
        }
        refresh_display_resolutions();
        bool use_desktop_fullscreen = false;
#if defined(_WIN32)
        // On Windows, legacy WGL exclusive fullscreen (a fullscreen display mode) bypasses DWM and causes
        // Print Screen / Snipping Tool to freeze or capture stale redirection surfaces (e.g. old countdown frames).
        // Use DWM-composited desktop (borderless) fullscreen whenever Fullscreen runs at native desktop resolution.
        SDL_DisplayMode desktop_dm{};
        const bool have_desktop = (sdl::desktop_display_mode(display, &desktop_dm) && desktop_dm.w >= 640 && desktop_dm.h >= 480);
        if (resolution_w_ < 640 || resolution_h_ < 480 ||
            (have_desktop && resolution_w_ == desktop_dm.w && resolution_h_ == desktop_dm.h)) {
            use_desktop_fullscreen = true;
        }
#endif
        if (use_desktop_fullscreen) {
            win32_borderless_for_fullscreen_ = true;
            sdl::set_desktop_fullscreen(window_);
        } else {
            SDL_DisplayMode closest{};
            bool have_closest = false;
            if (resolution_w_ >= 640 && resolution_h_ >= 480) {
                float refresh = 0.0f;
                for (const auto& dr : display_resolutions_) {
                    if (dr.w == resolution_w_ && dr.h == resolution_h_) {
                        refresh = static_cast<float>(dr.refresh_hz);
                        break;
                    }
                }
                have_closest = SDL_GetClosestFullscreenDisplayMode(sdl::display_id(display), resolution_w_, resolution_h_, refresh, false, &closest);
            }
            if (!sdl::set_exclusive_fullscreen(window_, have_closest ? &closest : nullptr)) {
                sdl::set_desktop_fullscreen(window_);
                display_mode_ = game_menu::DisplayMode::Borderless;
            }
        }
    }
    sync_win32_dwm_composition(true);
    request_swapchain_refresh(2);
    apply_frame_pacing();
    if (aspect_auto_) sync_auto_aspect_for_current_display();
    if (renderer_) renderer_->refit_canvas();
    update_mouse_grab();
    refresh_transition_cursor();
    return true;
#endif
}

bool Application::relocate_window_to_target_monitor() {
#if defined(__EMSCRIPTEN__)
    return false;
#else
    refresh_display_resolutions();
    if (window_ == nullptr || config_.headless) return true;
    const bool was_explicit = display_mode_explicit_;
    const bool was_match_fs = match_fullscreen_wanted_;
    const bool was_auto_fs = auto_fullscreen_active_;
    const game_menu::DisplayMode saved_mode = display_mode_;
    const game_menu::DisplayMode saved_last_fs = last_fullscreen_mode_;
    const bool saved_cfg_fs = config_.fullscreen;
    const game_menu::DisplayMode saved_menu_mode = menu_settings_.display_mode;
    const bool saved_menu_explicit = menu_settings_.display_mode_explicit;
    const bool ok = apply_display_mode(current_display_mode(), resolution_w_, resolution_h_, false);
    if (!was_explicit) {
        display_mode_explicit_ = false;
        match_fullscreen_wanted_ = was_match_fs;
        auto_fullscreen_active_ = was_auto_fs;
        display_mode_ = saved_mode;
        last_fullscreen_mode_ = saved_last_fs;
        config_.fullscreen = saved_cfg_fs;
        menu_settings_.display_mode = saved_menu_mode;
        menu_settings_.display_mode_explicit = saved_menu_explicit;
    }
    return ok;
#endif
}

bool Application::active_match_windowed_grab() const noexcept {
    // Windowed mode never confines the OS cursor inside the client rect (#495): players choose Windowed
    // specifically so the OS title bar, window resize edges, taskbar, and other desktop windows stay freely
    // reachable at all times. Borderless and Fullscreen confine the cursor via `sdl_fullscreen || os_fullscreen`.
    return false;
}

// In fullscreen (Borderless `SDL_WINDOW_FULLSCREEN_DESKTOP`, exclusive `SDL_WINDOW_FULLSCREEN`, or a macOS
// fullscreen Space), SDL keeps the pointer inside the window while it has input focus (`wants_mouse_grab`,
// `pointer_clamp.hpp`) so multi-monitor edge scrolling works reliably on every side. Windowed mode leaves
// the pointer ungrabbed so the OS title bar and desktop stay reachable (#495); Alt+Tab releases any fullscreen
// grab automatically via SDL focus loss and re-grabs on focus return.
void Application::update_mouse_grab() {
#if !defined(__EMSCRIPTEN__)
    if (window_ == nullptr) return;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    const bool sdl_fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    const bool space = !config_.headless && os_fullscreen(window_);                          // (a headless run asks nothing of the window system)
    const bool want = !replay_camera_locked() &&
                      wants_mouse_grab(sdl_fullscreen, space, config_.headless, active_match_windowed_grab());
    const bool asked = (flags & SDL_WINDOW_MOUSE_GRABBED) != 0;                              // the request (SDL_GetWindowMouseGrab is its effect: no while unfocused)
    if (asked != want) SDL_SetWindowMouseGrab(window_, want ? true : false);
#if defined(__APPLE__)
    // The Dock and the menu bar of a fullscreen Space that SDL's flags do not describe (the green button, Cmd+Ctrl+F): hidden for good while the window is in it, the system's own
    // behaviour given back when it leaves (SDL's own fullscreen needs none of this: its delegate asks for both to be hidden, see wants_hidden_dock_and_menu_bar)
    const bool hide = wants_hidden_dock_and_menu_bar(sdl_fullscreen, space, config_.headless);
    if (hide != presentation_hidden_) {
        presentation_hidden_ = hide;
        set_presentation_options(hide ? (kPresentationFullScreen | kPresentationHideDock | kPresentationHideMenuBar) : 0ul);
    }
#endif
#endif
}

bool Application::fullscreen_now() const noexcept {
#if defined(__EMSCRIPTEN__)
    return page_fullscreen_;
#else
    if (config_.headless) return config_.fullscreen;          // (no real window to ask: what was asked for, which toggle_fullscreen keeps up to date)
    if (window_ == nullptr) return false;
    if (sdl::is_fullscreen(window_)) return true;
    return os_fullscreen(window_);                            // (a macOS fullscreen Space is the window's fullscreen too)
#endif
}

bool Application::toggle_fullscreen() {
#if defined(__EMSCRIPTEN__)
    return false;                                         // the page's own button does it (a browser asks for the fullscreen itself)
#else
    if (window_ == nullptr) return false;
    const bool sdl_fullscreen = sdl::is_fullscreen(window_);
    if (!sdl_fullscreen && !config_.headless && os_fullscreen(window_)) return true;      // a macOS fullscreen Space: the operating system's controls leave it, not SDL's flags
    const bool was_full = config_.headless ? config_.fullscreen : sdl_fullscreen;
    const game_menu::DisplayMode target = was_full ? game_menu::DisplayMode::Windowed : last_fullscreen_mode_;
    const bool persist = !config_.fullscreen_given && !config_.display_mode_given;
    apply_display_mode(target, resolution_w_, resolution_h_, persist);
    return target != game_menu::DisplayMode::Windowed;
#endif
}

WindowRect Application::window_rect() const {
    WindowRect r;
    if (window_ != nullptr) {
        SDL_GetWindowPosition(window_, &r.x, &r.y);
        SDL_GetWindowSize(window_, &r.w, &r.h);
    }
    return r;
}

// The window that is CREATED: its size, and its place where that is known. The size is the shape of the picture that it will show, so that no frame is ever shown in another shape: a window
// that was created 4:3 (the config's 1280 x 960) and made 16:9 by apply_window_layout before the first frame was seen on screen as a 4:3 window for a moment at the start. An explicit
// --window-size is that size; a canvas that is not the original's 4:3 is the size that apply_window_layout would give it (the largest scale in steps of 0.5 that fits the display's usable
// area, with the title bar of a typical window system, as its own fallback assumes: the borders of a window that does not exist yet cannot be asked), the canvas itself at 1x when the display
// cannot be asked; the original's own 4:3 (--aspect 4:3, the settings' key) is the config's 1280 x 960. A cell of the start scripts' grid (--grid CxR --cell N) is created AT ITS rectangle,
// the one that apply_window_layout gives it (the largest rectangle of the canvas's shape that fits the cell, with the same assumed title bar): the four windows of start_game.sh used to be
// created at the config's 4:3 and cut to their cell once they existed, so that a 4:3 window was there at the start, for good on a system that does not apply the cut at once. Fullscreen (the
// config's size, the way back is sized by apply_window_layout) and the web build, whose window is the page's canvas, are as they always were.
WindowRect Application::initial_window_rect() const {
#if !defined(__EMSCRIPTEN__)
    const int display = effective_display_index();
    const int32_t centered = static_cast<int32_t>(SDL_WINDOWPOS_CENTERED_DISPLAY(static_cast<uint32_t>(std::max(0, display))));
    WindowRect r{centered, centered, config_.window_width, config_.window_height};
    const bool in_grid = config_.grid_cols > 0 && config_.grid_rows > 0;
    if (in_grid && !config_.fullscreen) {                    // (as in apply_window_layout the cell wins over --window-size and --window-pos)
        SDL_Rect area{0, 0, 0, 0};
        if (sdl::display_usable_bounds(display, &area) || sdl::display_bounds(display, &area)) {
            r = grid_cell_window(WindowRect{area.x, area.y, area.w, area.h}, config_.grid_cols, config_.grid_rows, config_.grid_cell, 28, 0, 0, 0, canvas_width_of(aspect_), canvas_height_of(aspect_));
        } else if (aspect_ != Aspect::Classic4x3) {          // (the display cannot be asked: the canvas at 1x, never the config's 4:3)
            r.w = canvas_width_of(aspect_);
            r.h = canvas_height_of(aspect_);
        }
        return r;
    }
    if (!config_.fullscreen) {
        const char* sdl_drv = SDL_GetCurrentVideoDriver();
        const bool is_dummy_driver = (sdl_drv != nullptr && std::strcmp(sdl_drv, "dummy") == 0);
        const bool use_desktop_bounds = !config_.headless && (!is_dummy_driver || display_probe_.has_value());
        auto query_usable = [&](SDL_Rect& area) -> bool {
            if (display_probe_.has_value() && !display_probe_->monitors.empty()) {
                const size_t idx = static_cast<size_t>(std::clamp<int32_t>(
                    target_display_index_, 0, static_cast<int32_t>(display_probe_->monitors.size()) - 1));
                area = display_probe_->monitors[idx].bounds;
                return area.w > 0 && area.h > 0;
            }
            return sdl::display_usable_bounds(display, &area) || sdl::display_bounds(display, &area);
        };
        if (config_.has_window_size) {
            r.w = config_.window_w;
            r.h = config_.window_h;
        } else if (use_desktop_bounds) {
            SDL_Rect area{0, 0, 0, 0};
            if (query_usable(area)) {
                r = fit_windowed_client_rect(
                    WindowRect{area.x, area.y, area.w, area.h},
                    resolution_w_, resolution_h_,
                    canvas_width_of(aspect_), canvas_height_of(aspect_),
                    normalize_window_borders(0, 0, 0, 0, false));
            } else if (resolution_w_ >= 640 && resolution_h_ >= 480) {
                r.w = resolution_w_;
                r.h = resolution_h_;
            } else if (aspect_ != Aspect::Classic4x3) {
                r.w = canvas_width_of(aspect_);
                r.h = canvas_height_of(aspect_);
            }
        } else if (resolution_w_ >= 640 && resolution_h_ >= 480) {
            r.w = resolution_w_;
            r.h = resolution_h_;
        } else if (aspect_ != Aspect::Classic4x3) {
            SDL_Rect area{0, 0, 0, 0};
            if (sdl::display_usable_bounds(display, &area) || sdl::display_bounds(display, &area)) {
                r = default_canvas_window(WindowRect{area.x, area.y, area.w, area.h}, canvas_width_of(aspect_), canvas_height_of(aspect_), config_.headless ? 0 : 28, 0, 0, 0);
            } else {
                r.w = canvas_width_of(aspect_);
                r.h = canvas_height_of(aspect_);
            }
        }
    }
    if (config_.has_window_pos) {
        r.x = config_.window_x;
        r.y = config_.window_y;
    }
#else
    WindowRect r{SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, config_.window_width, config_.window_height};
#endif
    return r;
}

// --grid CxR --cell N puts the window into a cell of a grid over the usable part of the display (the start scripts: four games, one per quarter); --window-pos
// and --window-size say it outright. The window's decoration (title bar, frame) is part of the cell.
void Application::apply_window_layout() {
#if !defined(__EMSCRIPTEN__)
    if (window_ == nullptr) return;
    const int display = effective_display_index();
    const char* sdl_drv = SDL_GetCurrentVideoDriver();
    const bool is_dummy_driver = (sdl_drv != nullptr && std::strcmp(sdl_drv, "dummy") == 0);
    const bool use_desktop_bounds = !config_.headless && (!is_dummy_driver || display_probe_.has_value());
    auto query_usable = [&](SDL_Rect& area) -> bool {
        if (display_probe_.has_value() && !display_probe_->monitors.empty()) {
            const size_t idx = static_cast<size_t>(std::clamp<int32_t>(
                target_display_index_, 0, static_cast<int32_t>(display_probe_->monitors.size()) - 1));
            area = display_probe_->monitors[idx].bounds;
            return area.w > 0 && area.h > 0;
        }
        return sdl::display_usable_bounds(display, &area) || sdl::display_bounds(display, &area);
    };
    if (config_.grid_cols > 0 && config_.grid_rows > 0) {
        SDL_Rect area{0, 0, 0, 0};
        if (!query_usable(area)) return;
        int top = 0;
        int left = 0;
        int bottom = 0;
        int right = 0;
        if (!SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right)) {     // a platform that cannot tell: assume a typical title bar
            top = 28;
            left = bottom = right = 0;
        }
        const WindowRect r = grid_cell_window(WindowRect{area.x, area.y, area.w, area.h}, config_.grid_cols, config_.grid_rows, config_.grid_cell, top, left, bottom, right,
                                              canvas_width_of(aspect_), canvas_height_of(aspect_));
        SDL_SetWindowSize(window_, r.w, r.h);
        SDL_SetWindowPosition(window_, r.x, r.y);
        return;
    }
    if (config_.has_window_size) {
        SDL_SetWindowSize(window_, config_.window_w, config_.window_h);
        if (!config_.fullscreen && !config_.has_window_pos && use_desktop_bounds) {
            SDL_Rect area{0, 0, 0, 0};
            if (query_usable(area)) {
                int top = 0, left = 0, bottom = 0, right = 0;
                const bool b_ok = (SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right));
                const WindowBorders borders = normalize_window_borders(top, left, bottom, right, b_ok);
                const int32_t avail_w = std::max<int32_t>(0, area.w - borders.left - borders.right);
                const int32_t avail_h = std::max<int32_t>(0, area.h - borders.top - borders.bottom);
                SDL_SetWindowPosition(window_,
                    std::max<int32_t>(area.x + borders.left, area.x + borders.left + (avail_w - config_.window_w) / 2),
                    std::max<int32_t>(area.y + borders.top, area.y + borders.top + (avail_h - config_.window_h) / 2));
            }
        }
    } else if (use_desktop_bounds) {
        SDL_Rect area{0, 0, 0, 0};
        if (query_usable(area)) {
            int top = 0, left = 0, bottom = 0, right = 0;
            const bool b_ok = !config_.fullscreen && (SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right));
            const WindowBorders borders = normalize_window_borders(top, left, bottom, right, b_ok);
            const WindowRect r = fit_windowed_client_rect(
                WindowRect{area.x, area.y, area.w, area.h},
                resolution_w_, resolution_h_,
                canvas_width_of(aspect_), canvas_height_of(aspect_),
                borders);
            SDL_SetWindowSize(window_, r.w, r.h);
            if (!config_.fullscreen && !config_.has_window_pos) {
                SDL_SetWindowPosition(window_, r.x, r.y);
            }
        }
    } else if (resolution_w_ >= 640 && resolution_h_ >= 480) {
        SDL_SetWindowSize(window_, resolution_w_, resolution_h_);
        if (!config_.has_window_pos) {
            SDL_Rect area{0, 0, 0, 0};
            if (sdl::display_usable_bounds(display, &area) || sdl::display_bounds(display, &area)) {
                SDL_SetWindowPosition(window_, area.x + std::max(0, (area.w - resolution_w_) / 2),
                                      area.y + std::max(0, (area.h - resolution_h_) / 2));
            }
        }
    } else if (aspect_ != Aspect::Classic4x3) {
        // a game of another aspect opens at the largest scale in steps of 0.5 of its canvas that fits the usable area of the display (at least 1x), centred (window_layout.hpp). A game that
        // starts in fullscreen gets the same size: it is the window that Alt+Enter (or the macOS fullscreen button) gives back, and it has the canvas's shape, not the config's 4:3 one
        SDL_Rect area{0, 0, 0, 0};
        if (sdl::display_usable_bounds(display, &area) || sdl::display_bounds(display, &area)) {
            int top = 0;
            int left = 0;
            int bottom = 0;
            int right = 0;
            if (!config_.headless && (config_.fullscreen || !SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right))) {      // a fullscreen window has no borders to measure, nor has a platform that cannot tell: assume a typical title bar
                top = 28;
                left = bottom = right = 0;
            }
            const WindowRect r = default_canvas_window(WindowRect{area.x, area.y, area.w, area.h}, canvas_width_of(aspect_), canvas_height_of(aspect_), top, left, bottom, right);
            SDL_SetWindowSize(window_, r.w, r.h);                 // (in fullscreen SDL keeps it as the windowed size, for the way back)
            if (!config_.has_window_pos) SDL_SetWindowPosition(window_, r.x, r.y);
        }
    }
    if (config_.has_window_pos) SDL_SetWindowPosition(window_, config_.window_x, config_.window_y);
#endif
}

void Application::handle_key_down(const SDL_KeyboardEvent& key) {
    const OrdersNoted noted{*this};
    if (scorecard_.is_open()) {
        // FUN_01015b17: Enter and the letters C, Q and X (either case, whatever the modifiers) leave, at any time; nothing else does anything (Esc included)
        const SDL_Keycode sym = key.key;
        if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_C || sym == SDLK_Q || sym == SDLK_X) scorecard_.leave();
        else if (sym == SDLK_RIGHT) scorecard_.show_page(ScorecardModal::Page::Stats);          // (the new page's second page, where there is one: the arrows of its link point the way)
        else if (sym == SDLK_LEFT) scorecard_.show_page(ScorecardModal::Page::Results);
        return;
    }

    if (handle_potg_key_down(key)) return;

    if (handle_way_back_key(key)) return;                    // Esc on the way back asks to leave; nothing else works on the catch-up screen
    if (handle_vote_key(key)) return;                        // F2 and F3 are the vote block's keys while a vote is open (the original's keys are F1 and F9 - F12)

    if (disconnect_modal_ && !hud_.is_modal_open()) {
        const auto sym = static_cast<int32_t>(key.key);
        if (hotkeys_.matches(HotkeyAction::QuitDialog, sym, key.mod)) {
            if (!key.repeat) hud_.open_quit_dialog();
        } else if (renderer_ && window_focused_) {
            const int32_t step = hud_.get_scroll_speed() + 10;
            const int32_t dx = (sym == SDLK_RIGHT || sym == SDLK_D) - (sym == SDLK_LEFT || sym == SDLK_A);
            const int32_t dy = (sym == SDLK_DOWN || sym == SDLK_S) - (sym == SDLK_UP || sym == SDLK_W);
            if (dx || dy) renderer_->camera().scroll_screen(dx * step, dy * step, current_level_.width(), current_level_.height());
        }
        return;
    }

    if (key.key == SDLK_TAB) {
        const bool has_mod = (key.mod & (SDL_KMOD_ALT | SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
        if (!has_mod && state_ == AppState::Playing && !game_menu_open_ &&
            !hud_.is_modal_open() && !hud_.chat_takes_text()) {
            hud_.hud_3d().set_score_tab_held(true);
            return;
        }
    }

    bool ctrl_or_gui = (key.mod & SDL_KMOD_CTRL) || (key.mod & SDL_KMOD_GUI);

    // Tactical ping controls (active in match & 10s countdown when not spectating and chat input is closed)
    if (key.key == SDLK_ESCAPE && (hud_.is_ping_wheel_active() || hud_.is_quick_ping_armed())) {
        hud_.cancel_ping_wheel();
        return;
    }
    if (key.key == SDLK_ESCAPE && key.repeat == 0 && handle_tutorial_escape()) {
        return;
    }
    const bool can_ping = !hud_.view_only() && (!hud_.is_modal_open() || hud_.countdown_takes_camera());
    const bool alt_down = (key.mod & SDL_KMOD_ALT) != 0;
    const bool unmodified_printable = !ctrl_or_gui && !alt_down && key.key >= 32 && key.key <= 126;
    if (can_ping && !(unmodified_printable && hud_.chat_takes_text()) && key.repeat == 0 &&
        hotkeys_.matches(HotkeyAction::QuickPing, static_cast<int32_t>(key.key), key.mod)) {
        hud_.toggle_quick_ping();
        return;
    }

    // Replay & Live Spectate keyboard shortcuts (Space play/pause, Left/Right +/-10s, 1-4 player lock, 0/A Auto, F/Esc clear lock)
    if (replay_mode_ && !hud_.is_modal_open() && handle_replay_key_down(key)) {
        return;
    }

    // Printable keys reach an active chat box as text input events (SDL_EVENT_TEXT_INPUT); when chat is closed
    // (e.g. 3D Modern HUD before pressing Enter), unmodified keys pass through so single-key custom hotkeys fire.
    if (unmodified_printable && hud_.chat_takes_text()) {
        return;
    }

    hud_.handle_key_down(static_cast<int32_t>(key.key), input_sim(), renderer_->camera(), key.mod, key.repeat != 0);
}

void Application::handle_mouse_motion(const SDL_MouseMotionEvent& motion) {
    if (disconnect_dragging_ && disconnect_modal_ && !hud_.is_modal_open() && renderer_) {
        renderer_->camera().scroll_screen(mouse_screen_x_ - static_cast<int32_t>(motion.x), mouse_screen_y_ - static_cast<int32_t>(motion.y),
                                          current_level_.width(), current_level_.height());
    }
    mouse_screen_x_ = static_cast<int32_t>(motion.x);
    mouse_screen_y_ = static_cast<int32_t>(motion.y);
    mouse_has_moved_ = true;
    pointer_outside_ = false;
    pointer_left_explicitly_ = false;
    if (motion.which != SDL_TOUCH_MOUSEID) touch_pointer_lifted_ = false;
    if (catch_up_screen_active() && !hud_.is_quit_dialog_open()) return;       // (no match is on the screen: its hover, rubber band and minimap have nothing to do)

    if (scorecard_.is_open()) {
        scorecard_.handle_mouse_motion(static_cast<int32_t>(motion.x), static_cast<int32_t>(motion.y));
        return;
    }

    if (disconnect_modal_ && !hud_.is_modal_open()) return;
    if (handle_potg_mouse_motion(static_cast<int32_t>(motion.x), static_cast<int32_t>(motion.y))) {
        return;
    }

    if (hud_.is_ping_wheel_active()) {
        hud_.update_ping_wheel(static_cast<int32_t>(motion.x), static_cast<int32_t>(motion.y));
        return;
    }

    if (handle_tutorial_mouse_motion(static_cast<int32_t>(motion.x), static_cast<int32_t>(motion.y))) {
        return;
    }

    if (replay_map_dragging_) {
        if (!replay_mode_ || replay_camera_locked_ || hud_.is_modal_open() || game_menu_open_ || !renderer_) {
            replay_map_dragging_ = false;
        } else {
            const int32_t dx = static_cast<int32_t>(motion.x) - replay_drag_x_;
            const int32_t dy = static_cast<int32_t>(motion.y) - replay_drag_y_;
            if (replay_drag_moved_ || std::abs(dx) + std::abs(dy) >= 4) {
                replay_drag_moved_ = true;
                replay_drag_x_ = static_cast<int32_t>(motion.x);
                replay_drag_y_ = static_cast<int32_t>(motion.y);
                ViewportCamera& cam = renderer_->camera();
                const float bx = cam.x, by = cam.y;
                cam.scroll_screen(-dx, -dy, current_level_.width(), current_level_.height());
                if (cam.x != bx || cam.y != by) take_camera();
            }
            return;
        }
    }

    const float pre_x = renderer_ ? renderer_->camera().x : 0.0f;
    const float pre_y = renderer_ ? renderer_->camera().y : 0.0f;
    hud_.handle_mouse_motion(static_cast<int32_t>(motion.x), static_cast<int32_t>(motion.y), input_sim(), renderer_->camera());
    if (replay_mode_ && renderer_ && (renderer_->camera().x != pre_x || renderer_->camera().y != pre_y)) {
        take_camera();
    }
}

void Application::handle_mouse_button(const SDL_MouseButtonEvent& button) {
    const OrdersNoted noted{*this};
    mouse_screen_x_ = static_cast<int32_t>(button.x);
    mouse_screen_y_ = static_cast<int32_t>(button.y);
    mouse_has_moved_ = true;
    pointer_outside_ = false;
    pointer_left_explicitly_ = false;
    if (button.which != SDL_TOUCH_MOUSEID) touch_pointer_lifted_ = false;
    if (button.type == SDL_EVENT_MOUSE_BUTTON_UP) release_ui_sounds();                          // before the handlers: what the release itself plays is not cut

    if (scorecard_.is_open()) {
        if (button.button != SDL_BUTTON_LEFT) return;                      // the button class knows the left button only (FUN_01011206): the screen swallows the others
        if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            scorecard_.handle_mouse_down(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
        } else if (button.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            scorecard_.handle_mouse_up(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
        }
        return;
    }

    if (handle_potg_mouse_button(button)) return;

    if (catch_up_screen_active() && !hud_.is_quit_dialog_open()) return;  // (no match is on the screen: a click would give orders to a map that nobody sees)
    if (handle_vote_mouse(button)) return;
    if (handle_connections_mouse(button)) return;                        // the corner's ping text opens and closes the list of connections
    hud_.set_pointer_is_touch(button.which == SDL_TOUCH_MOUSEID);
    if (handle_tutorial_mouse_button(button)) return;                    // Interactive Tutorial Coach Card & Jump-to-Lesson drawer consume their own pointer events

    // Check custom auxiliary mouse-button hotkeys (Mouse3 / Mouse4 / Mouse5) before built-in Middle-Click zoom reset.
    if (const int32_t mkey = hotkey_keycode_for_mouse_button(button.button); mkey != 0) {
        if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            const uint16_t mmod = static_cast<uint16_t>(SDL_GetModState());
            bool matched_hotkey = false;
            for (size_t i = 0; i < kHotkeyActionCount; ++i) {
                if (hotkeys_.matches(static_cast<HotkeyAction>(i), mkey, mmod)) {
                    matched_hotkey = true;
                    break;
                }
            }
            if (matched_hotkey) {
                SDL_KeyboardEvent synth{};
                synth.type = SDL_EVENT_KEY_DOWN;
                synth.timestamp = button.timestamp;
                synth.windowID = button.windowID;
                synth.down = true;
                synth.repeat = 0;
                synth.key = static_cast<SDL_Keycode>(mkey);
                synth.mod = mmod;
                handle_key_down(synth);
                return;
            }
            if (button.button == SDL_BUTTON_MIDDLE) {
                if (replay_mode_ && !replay_camera_locked_ && !hud_.is_modal_open() &&
                    hud_.over_map(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y)) && !(hud_.modern_3d_hud() && hud_.hud_3d().shields_point(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y)))) {
                    replay_map_dragging_ = true;
                    replay_drag_button_ = SDL_BUTTON_MIDDLE;
                    replay_drag_moved_ = false;
                    replay_drag_x_ = static_cast<int32_t>(button.x);
                    replay_drag_y_ = static_cast<int32_t>(button.y);
                } else if (view_zoom_allowed(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y))) {
                    set_zoom(zoom::kNormal, static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
                }
            }
        } else if (button.type == SDL_EVENT_MOUSE_BUTTON_UP && replay_map_dragging_ && button.button == replay_drag_button_) {
            const bool moved = replay_drag_moved_;
            replay_map_dragging_ = false;
            replay_drag_button_ = 0u;
            replay_drag_moved_ = false;
            if (!moved && button.button == SDL_BUTTON_MIDDLE && view_zoom_allowed(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y))) {
                set_zoom(zoom::kNormal, static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
            }
        }
        return;
    }

    if (replay_mode_ && button.button == SDL_BUTTON_RIGHT) {
        if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !replay_camera_locked_ && !hud_.is_modal_open() &&
            hud_.over_map(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y)) && !(hud_.modern_3d_hud() && hud_.hud_3d().shields_point(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y)))) {
            replay_map_dragging_ = true;
            replay_drag_button_ = SDL_BUTTON_RIGHT;
            replay_drag_moved_ = false;
            replay_drag_x_ = static_cast<int32_t>(button.x);
            replay_drag_y_ = static_cast<int32_t>(button.y);
            return;
        }
        if (button.type == SDL_EVENT_MOUSE_BUTTON_UP && replay_map_dragging_ && replay_drag_button_ == SDL_BUTTON_RIGHT) {
            replay_map_dragging_ = false;
            replay_drag_button_ = 0u;
            replay_drag_moved_ = false;
            return;
        }
    }

    uint16_t mod = static_cast<uint16_t>(SDL_GetModState());

    if (hud_.is_ping_wheel_active()) {
        if (button.type == SDL_EVENT_MOUSE_BUTTON_UP && button.button == SDL_BUTTON_LEFT) {
            hud_.finish_ping_wheel();
        } else if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN && button.button == SDL_BUTTON_RIGHT) {
            hud_.cancel_ping_wheel();
        }
        return;
    }
    if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN && button.button == SDL_BUTTON_RIGHT && hud_.is_quick_ping_armed()) {
        hud_.cancel_ping_wheel();
        return;
    }
    const bool can_ping = !hud_.view_only() && (!hud_.is_modal_open() || hud_.countdown_takes_camera());
    if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN && button.button == SDL_BUTTON_LEFT && can_ping &&
        ((mod & SDL_KMOD_ALT) != 0 || hud_.is_quick_ping_armed())) {
        const bool from_minimap = hud_.over_minimap(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
        const bool from_map = !from_minimap && hud_.over_map(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
        if (from_minimap || from_map) {
            const float mw = static_cast<float>(std::max<uint32_t>(1u, sim_.grid().width())) * static_cast<float>(TILE_SIZE);
            const float mh = static_cast<float>(std::max<uint32_t>(1u, sim_.grid().height())) * static_cast<float>(TILE_SIZE);
            float wx = 0.0f;
            float wy = 0.0f;
            if (from_minimap) {
                const LayoutRect mr = hud_.minimap_rect();
                const float u = std::clamp((button.x - static_cast<float>(mr.x)) / static_cast<float>(std::max(1, mr.w)), 0.0f, 1.0f);
                const float v = std::clamp((button.y - static_cast<float>(mr.y)) / static_cast<float>(std::max(1, mr.h)), 0.0f, 1.0f);
                wx = u * mw;
                wy = v * mh;
            } else {
                int32_t iwx = 0;
                int32_t iwy = 0;
                renderer_->camera().screen_to_world(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y), iwx, iwy);
                wx = std::clamp(static_cast<float>(iwx), 0.0f, mw);
                wy = std::clamp(static_cast<float>(iwy), 0.0f, mh);
            }
            if (!network_active()) {
                // Offline/solo match: ensure local ping callback + anti-spam limiter is wired once per match.
                static const Application* s_wired_app = nullptr;
                static uint64_t s_wired_seed = 0u;
                if (s_wired_app != this || s_wired_seed != config_.random_seed) {
                    s_wired_app = this;
                    s_wired_seed = config_.random_seed;
                    auto offline_limiter = std::make_shared<PingRateLimiter>();
                    hud_.set_ping_callback([this, offline_limiter](PingKind kind, float pwx, float pwy) {
                        const uint64_t now_ms = static_cast<uint64_t>(SDL_GetTicks());
                        uint64_t lockout_ms = 0u;
                        if (!offline_limiter->try_consume(now_ms, &lockout_ms)) {
                            hud_.post_status("Wait before pinging again.", true);
                            return;
                        }
                        const int32_t gw = static_cast<int32_t>(std::max<uint32_t>(1u, sim_.grid().width()));
                        const int32_t gh = static_cast<int32_t>(std::max<uint32_t>(1u, sim_.grid().height()));
                        const int32_t tx = std::clamp(static_cast<int32_t>(pwx) / TILE_SIZE, 0, gw - 1);
                        const int32_t ty = std::clamp(static_cast<int32_t>(pwy) / TILE_SIZE, 0, gh - 1);
                        const float snapped_wx = (static_cast<float>(tx) + 0.5f) * static_cast<float>(TILE_SIZE);
                        const float snapped_wy = (static_cast<float>(ty) + 0.5f) * static_cast<float>(TILE_SIZE);
                        const uint8_t sender = local_player_id_ < 4 ? local_player_id_ : 0u;
                        hud_.add_tactical_ping(kind, sender, sim_.get_player_name(sender), snapped_wx, snapped_wy);
                        audio_mixer_.play_sfx(ping_sound_id(kind), 0.75f, 200, false, 0);
                        on_tutorial_tactical_ping(kind, snapped_wx, snapped_wy);
                    });
                }
            }
            hud_.begin_ping_wheel(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y), wx, wy, from_minimap);
            return;
        }
    }

    const float pre_x = renderer_ ? renderer_->camera().x : 0.0f;
    const float pre_y = renderer_ ? renderer_->camera().y : 0.0f;
    if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        hud_.handle_mouse_down(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y), button.button, input_sim(), renderer_->camera(), mod);
    } else if (button.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (button.which == SDL_TOUCH_MOUSEID && map_tap_) {
            const uint32_t tap_ms = sdl::event_ms(button.timestamp);
            const uint32_t previous = tap_ms - last_tap_at_ <= 320u ? last_tap_ant_ : 0u;
            const uint32_t id = hud_.touch_select_ant(input_sim(), renderer_->camera(), static_cast<int32_t>(button.x), static_cast<int32_t>(button.y), previous);
            last_tap_ant_ = id == previous ? 0u : id;
            last_tap_at_ = tap_ms;
            if (id != 0u) return;
        }
        hud_.handle_mouse_up(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y), button.button, input_sim(), renderer_->camera(), mod);
    }
    if (replay_mode_ && renderer_ && (renderer_->camera().x != pre_x || renderer_->camera().y != pre_y)) {
        take_camera();
    }
}

// The keys of the way back: Esc (this machine's link is lost, or it catches up) opens the quit dialog that Ctrl+Q opens; a held Esc asks once. The catch-up screen has no match to give a key to:
// no other key does anything there, except the open dialog's Y, N and Esc.
bool Application::handle_way_back_key(const SDL_KeyboardEvent& key) {
    if (state_ != AppState::Playing || scorecard_.is_open() || !network_active()) return false;
    const bool catching_up = catch_up_screen_active();
    const bool away = catching_up || (net_->phase() == net::NetGame::Phase::Playing && net_->pause_info().reconnecting);
    if (!away) return false;
    if (key.key == SDLK_ESCAPE) {
        if (key.repeat != 0) return true;
        if (hud_.is_quit_dialog_open() || (hud_.is_modal_open() && !hud_.is_match_start_modal_active())) return false;      // (a dialog's own Esc)
        hud_.open_quit_dialog();
        return true;
    }
    if (hud_.is_quit_dialog_open()) return false;                        // (the dialog takes its keys: Y and N)
    return catching_up;                                                  // (the match is not on the screen: no other key reaches it)
}

void Application::handle_online_lobbies_event(const SDL_Event& event) {
    ui_3d::OnlineLobbiesAction act{};
    switch (event.type) {
        case SDL_EVENT_MOUSE_MOTION:
            note_pointer(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            online_lobbies_3d_.on_mouse_move(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y), picture_.w, picture_.h);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            if (online_lobbies_3d_.on_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button,
                                                 picture_.w, picture_.h)) {
                play_ui_sound(sim::SoundID::ButtonClick);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            act = online_lobbies_3d_.on_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button,
                                                 picture_.w, picture_.h);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            online_lobbies_3d_.on_mouse_wheel(static_cast<int32_t>(event.wheel.y), mouse_screen_x_, mouse_screen_y_,
                                              picture_.w, picture_.h);
            break;
        case SDL_EVENT_KEY_DOWN:
            act = online_lobbies_3d_.on_key(event.key.key, static_cast<uint16_t>(event.key.mod),
                                            event.key.repeat != 0);
            break;
        case SDL_EVENT_TEXT_INPUT:
            online_lobbies_3d_.on_text(event.text.text);
            break;
        default:
            break;
    }
    if (act.kind != ui_3d::OnlineLobbiesActionKind::None) {
        apply_online_lobbies_action(act);
    }
}

void Application::handle_map_select_3d_event(const SDL_Event& event) {
    ui_3d::MapSelect3DAction act{};
    switch (event.type) {
        case SDL_EVENT_MOUSE_MOTION:
            note_pointer(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            map_select_3d_.on_mouse_move(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y), picture_.w, picture_.h);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            if (event.button.button == SDL_BUTTON_LEFT && swallow_the_rest_of_a_click(event.button.clicks, sdl::event_ms(event.button.timestamp))) {
                map_select_3d_.on_mouse_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), picture_.w, picture_.h);
                break;
            }
            if (map_select_3d_.on_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button, picture_.w, picture_.h)) {
                play_ui_sound(sim::SoundID::ButtonClick);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            act = map_select_3d_.on_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button, picture_.w, picture_.h);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            map_select_3d_.on_mouse_wheel(static_cast<int32_t>(event.wheel.y), mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h);
            break;
        case SDL_EVENT_KEY_DOWN:
            act = map_select_3d_.on_key(event.key.key, static_cast<uint16_t>(event.key.mod), event.key.repeat != 0);
            break;
        case SDL_EVENT_TEXT_INPUT:
            map_select_3d_.on_text(event.text.text);
            break;
        default:
            break;
    }
    if (act.kind != ui_3d::MapSelect3DActionKind::None) {
        apply_map_select_3d_action(act);
    }
}

void Application::handle_launch_sync_3d_event(const SDL_Event& event) {
    ui_3d::LaunchSyncAction act = ui_3d::LaunchSyncAction::None;
    switch (event.type) {
        case SDL_EVENT_MOUSE_MOTION:
            note_pointer(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            launch_sync_3d_.on_mouse_move(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y), picture_.w, picture_.h);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            if (event.button.button == SDL_BUTTON_LEFT && swallow_the_rest_of_a_click(event.button.clicks, sdl::event_ms(event.button.timestamp))) {
                launch_sync_3d_.on_mouse_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), picture_.w, picture_.h);
                break;
            }
            if (launch_sync_3d_.on_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button, picture_.w, picture_.h)) {
                play_ui_sound(sim::SoundID::ButtonClick);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            act = launch_sync_3d_.on_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button, picture_.w, picture_.h);
            break;
        case SDL_EVENT_KEY_DOWN:
            act = launch_sync_3d_.on_key(event.key.key, static_cast<uint16_t>(event.key.mod), event.key.repeat != 0);
            break;
        default:
            break;
    }
    if (act == ui_3d::LaunchSyncAction::BackToLobby) {
        if (application_detail::launched_from_external_lobby()) {
            back_to_room();
        } else if (menu_enabled_) {
            return_to_start_menu(std::string());
        } else {
            back_to_room();
        }
    }
}

// Smooth trackpad pinch-to-zoom (indirect trackpad gestures only; direct touchscreens use TouchControl). distance_delta: the change of the fingers' spread
// (SDL2's multigesture dDist; SDL 3.4's pinch scale - 1), at_ms: the event's time in milliseconds. SDL 3.2 reports no trackpad pinch: SDL_EVENT_PINCH_UPDATE
// (SDL 3.4) feeds it where it exists, and the tests call it directly.
void Application::handle_trackpad_pinch(float distance_delta, uint32_t at_ms) {
    if (touch_.fingers() == 0 && state_ == AppState::Playing && !scorecard_.is_open() && !game_menu_open_ &&
        std::fabs(distance_delta) > 1e-4f) {
        if (window_ != nullptr && SDL_GetMouseFocus() == window_) {
            float mx = 0.0f;
            float my = 0.0f;
            SDL_GetMouseState(&mx, &my);
            int win_w = 0;
            int win_h = 0;
            SDL_GetWindowSize(window_, &win_w, &win_h);
            if (mx >= 0.0f && my >= 0.0f && mx < static_cast<float>(win_w) && my < static_cast<float>(win_h)) {
                float lx = mx;
                float ly = my;
                if (renderer_) {
                    renderer_->window_to_logical(lx, ly, lx, ly);
                }
                const int32_t px = std::clamp(static_cast<int32_t>(std::floor(lx)) - picture_.x, 0, std::max(0, picture_.w - 1));
                const int32_t py = std::clamp(static_cast<int32_t>(std::floor(ly)) - picture_.y, 0, std::max(0, picture_.h - 1));
                note_pointer(px, py);
            }
        }
        if (view_zoom_allowed(mouse_screen_x_, mouse_screen_y_)) {
            if (renderer_ && renderer_->is_view_3d_active()) {
                const double factor = std::pow(2.0, std::clamp(static_cast<double>(distance_delta), -0.5, 0.5) * 3.0);
                const float base = smooth_zoom_active_ ? zoom_target_ : renderer_->camera().zoom;
                set_zoom(static_cast<float>(static_cast<double>(base) * factor), mouse_screen_x_, mouse_screen_y_);
            } else {
                constexpr double kPinchToWheelNotches = 16.0;
                int steps = wheel_.feed(static_cast<double>(distance_delta) * kPinchToWheelNotches, at_ms);
                for (; steps > 0; --steps) step_zoom(+1, mouse_screen_x_, mouse_screen_y_);
                for (; steps < 0; ++steps) step_zoom(-1, mouse_screen_x_, mouse_screen_y_);
            }
        }
    }
}

} // namespace ants::app
