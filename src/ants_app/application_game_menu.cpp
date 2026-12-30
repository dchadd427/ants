// The settings menu in the application (game_menu.hpp is the model and the one table of rows; docs/GAME_MENU.md): what the page's panel (web/game_menu.js) reads and changes through
// the exports at the end of this file, what the game does while the panel is up (its keys, text, clicks and finger are not the game's), and the settings that did not exist before the menu.
// Nothing here touches the simulation: sound, display and the HUD's own flags are local, and Leave game is the quit dialog's Yes (confirm_quit), so the Quit command, a drop out, the recording and the
// hashes are what they were.

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>

#include "ants_app/application.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/screenshot.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/tutorial_mode.hpp"
#include "ants_app/version.hpp"

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>
  #include <emscripten/html5.h>

extern "C" {
int ants_web_gpu_tier();

// Esc found nothing to cancel: the page's panel opens (a page without it, or an embedded frame, has no function of this name and Esc stays what it was). EM_JS and not EM_ASM: see application_sim.cpp.
EM_JS(void, ants_ask_game_menu, (), {
    try { if (window.antsGameMenuAsk) window.antsGameMenuAsk(); } catch (e) {}
});

// Scale, cap, and DPR-clamp the WebGL2 backing pixel budget per 3D quality tier when web_resolution is "auto"
// (`max_pixels == 0` means uncapped native physical pixels).
// EM_JS and not EM_ASM: the $0 of EM_ASM is a warning under -Wpedantic.
EM_JS(void, ants_set_web_render_scale, (double scale, int max_pixels, double max_dpr), {
    try {
        if (typeof window !== "undefined" && typeof window.antsSetRenderScale === "function") {
            window.antsSetRenderScale(scale, max_pixels, max_dpr);
        }
    } catch (e) {}
});
}
#endif

namespace ants::app {

// The new settings come back from the settings file; the ant health marks are the HUD's (hurt ants with a bar, until a player chooses otherwise)
void Application::load_game_menu_settings() {
    menu_settings_.load(config_store_);
    hotkeys_.load(config_store_);
    hud_.set_hotkeys(&hotkeys_);
    if (config_.show_ping_given) menu_settings_.show_ping = config_.show_ping;              // (--show-ping says it for this run; the settings file is not changed by it)
    if (config_.show_fps_given) menu_settings_.show_fps = config_.show_fps;                 // (--show-fps likewise)
    if (config_.graphics_quality_given) {
        if (menu_settings_.graphics_quality != config_.graphics_quality)
            menu_settings_.select_preset(std::clamp<int32_t>(config_.graphics_quality, 0, 3));
        menu_settings_.graphics_quality_explicit = true;
        config_.graphics_quality_explicit = true;
    } else if (menu_settings_.graphics_quality_explicit) {
        config_.graphics_quality_explicit = true;
    }
#if defined(__EMSCRIPTEN__)
    else {
        if (menu_settings_.graphics_quality != config_.graphics_quality)
            menu_settings_.select_preset(std::clamp<int32_t>(config_.graphics_quality, 0, 3));
    }
#endif
    if (config_.shadows_given) {
        auto& level = menu_settings_.video.shadows;
        level = config_.shadows ? std::max(1, level) : 0;
        if (level != VideoControls::preset(menu_settings_.graphics_quality).shadows) menu_settings_.custom_video = true;
    }
    if (config_.fps_limit_given) menu_settings_.fps_limit = config_.fps_limit;
    if (config_.zoom_enabled_given) menu_settings_.zoom_enabled = config_.zoom_enabled;
    if (config_.display_mode_given || config_.fullscreen_given) {
        menu_settings_.display_mode = display_mode_;
        menu_settings_.display_mode_explicit = true;
    }
    if (config_.display_index >= 0) {
        menu_settings_.monitor = std::clamp<int32_t>(config_.display_index, 0, 15);
    }
    if (config_.has_window_size && resolution_w_ >= 640 && resolution_h_ >= 480) {
        menu_settings_.resolution = std::to_string(resolution_w_) + "x" + std::to_string(resolution_h_);
    }
    hud_.set_ant_health(menu_settings_.ant_health);
    hud_.set_chat_filter(menu_settings_.chat_filter);
    audio_mixer_.set_output_gain(menu_settings_.gain());
    audio_mixer_.set_weather_volume(menu_settings_.weather_volume);
    audio_mixer_.set_cant_go_volume(menu_settings_.cant_go_volume);
    if (renderer_) renderer_->set_cursor_size_3d(menu_settings_.cursor_size);
    reconfigure_gamepad();
    refresh_input_devices();
    apply_graphics_settings();
    apply_frame_pacing();
    apply_zoom_preference();
}

void Application::apply_graphics_settings() {
    const int32_t clamped = std::clamp<int32_t>(menu_settings_.graphics_quality, 0, 3);
    menu_settings_.graphics_quality = clamped;
    if (renderer_) {
        renderer_->set_graphics_quality_3d(static_cast<render3d::GraphicsQuality>(clamped));
        renderer_->set_video_controls(menu_settings_.video);
    }
#if defined(__EMSCRIPTEN__)
    // Apply tier-appropriate backing pixel caps and DPR limits when web_resolution == "auto"
    // (player_viewport.js overrides these when an explicit WxH render resolution is selected).
    int max_pixels = 1920 * 1080;
    double max_dpr = 1.5;
    switch (clamped) {
        case 0:  max_pixels = 1280 * 720;  max_dpr = 1.0; break;
        case 1:  max_pixels = 1920 * 1080; max_dpr = 1.5; break;
        case 2:  max_pixels = 2560 * 1440; max_dpr = 2.0; break;
        default: max_pixels = 0;           max_dpr = 2.0; break;  // Ultra: uncapped native physical pixels
    }
    ants_set_web_render_scale(1.0, max_pixels, max_dpr);
#endif
}

void Application::apply_web_backing_size(int32_t width, int32_t height) {
    if (!window_ || width < 1 || height < 1) return;
#if defined(__EMSCRIPTEN__)
    int32_t target_win_w = width;
    int32_t target_win_h = height;
    if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_HIGH_PIXEL_DENSITY) != 0) {
        const double dpr = emscripten_get_device_pixel_ratio();
        if (dpr > 0.0) {
            target_win_w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(width) / dpr)));
            target_win_h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<double>(height) / dpr)));
        }
    }
    int cur_w = 0;
    int cur_h = 0;
    SDL_GetWindowSize(window_, &cur_w, &cur_h);
    int canvas_w = 0;
    int canvas_h = 0;
    emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);
    if (cur_w != target_win_w || cur_h != target_win_h || canvas_w != width || canvas_h != height) {
        SDL_SetWindowSize(window_, target_win_w, target_win_h);
        emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);
        if (canvas_w != width || canvas_h != height) {
            emscripten_set_canvas_element_size("#canvas", width, height);
        }
        if (renderer_) renderer_->refit_canvas();
    }
#else
    int cur_w = 0;
    int cur_h = 0;
    SDL_GetWindowSize(window_, &cur_w, &cur_h);
    if (cur_w != width || cur_h != height) {
        SDL_SetWindowSize(window_, width, height);
        if (renderer_) renderer_->refit_canvas();
    }
#endif
}

void Application::apply_web_render_resolution(int32_t width, int32_t height) {
    if (renderer_) renderer_->set_web_resolution_cap_3d(width, height);
}

// Ctrl+L flips the HUD's marks: the menu's setting follows it, and what changed is written, once a frame
void Application::sync_game_menu_settings() {
    const health::Setting now = hud_.ant_health();
    const health::Setting before = menu_settings_.ant_health;
    if (now == before) return;
    menu_settings_.ant_health = now;
    if (now.when != before.when) menu_settings_.write(config_store_, game_menu::kAntHealth);
    if (now.style != before.style) menu_settings_.write(config_store_, game_menu::kHealthStyle);
}

// Esc found nothing to cancel (the HUD's rule), or Ctrl+O, or the Options button: where there is a panel it opens: the page's in the browser (a page without one, or an embedded frame, leaves them what they were),
// the function that a skin of the game itself sets (the tests'), else the desktop's own drawn panel (game_menu_panel.hpp).
void Application::request_game_menu() {
    if (game_menu_where() < 0 || game_menu_needs_answer()) return;
    if (on_game_menu_) {
        on_game_menu_();
        return;
    }
#if defined(__EMSCRIPTEN__)
    ants_ask_game_menu();
#else
    open_game_menu_panel();
#endif
}

// ---- the desktop's drawn panel ------------------------------------------------------------------------------------------------------------------------------

namespace {

/// What the drawn panel asks of the game: the Application's own functions that the page's panel uses through its exports
class AppMenuHost final : public GameMenuHost {
public:
    explicit AppMenuHost(Application& app) : app_(app) {}
    int get(int what) override { return app_.game_menu_get(what); }
    bool set(int id, int value, bool save) override { return app_.game_menu_set(id, value, save); }
    bool act(int action) override { return app_.game_menu_do(action); }
    bool fullscreen() override { return app_.fullscreen_now(); }
    std::string screenshot_folder() override { return app_.menu_settings().screenshot_dir; }
    std::string version() override {
        std::string v(ants::VERSION_STRING);
        return (!v.empty() && v[0] == 'v') ? v : ("v" + v);
    }
    std::vector<std::string> choices(int id) override { return app_.game_menu_choices(id); }
    bool enabled(int id) override { return app_.game_menu_enabled(id); }
    std::string hotkey_get(int id) override { return app_.game_menu_hotkey_get(id); }
    int hotkey_set(int id, const std::string& chord, std::string* swapped_label) override {
        return app_.game_menu_hotkey_set(id, chord, swapped_label);
    }
    bool hotkey_reset(int id) override { return app_.game_menu_hotkey_reset(id); }
    bool hotkey_reset_all() override { return app_.game_menu_hotkey_reset_all(); }

private:
    Application& app_;
};

}  // namespace

void Application::make_game_menu_panel() {
    menu_host_ = std::make_unique<AppMenuHost>(*this);
    menu_panel_ = std::make_unique<GameMenuPanel>(*menu_host_);
    menu_panel_->set_on_close([this]() {
        menu_panel_from_start_menu_ = false;
        if (menu_panel_) menu_panel_->set_from_start_menu(false);
        game_menu_set_open(false);
        hud_.set_menu_latched(false);
    });
}

void Application::open_game_menu_panel() {
    if (!menu_panel_ || menu_panel_->is_open()) return;
    refresh_display_monitors();
    refresh_display_resolutions();
    refresh_input_devices();
    menu_panel_from_start_menu_ = false;
    menu_panel_->set_style_3d(use_ui_3d());
    menu_panel_->set_from_start_menu(false);
    menu_panel_->open(replay_mode_);
    game_menu_set_open(true);
    hud_.set_menu_latched(true);
}

void Application::open_start_menu_options() {
    if (!menu_panel_ || menu_panel_->is_open()) return;
    refresh_display_monitors();
    refresh_display_resolutions();
    refresh_input_devices();
    menu_panel_from_start_menu_ = true;
    menu_panel_->set_style_3d(use_ui_3d());
    menu_panel_->set_from_start_menu(true);
    menu_panel_->open(false);
    menu_panel_->set_picture(picture_.w, picture_.h, renderer_ ? renderer_->output_scale() : 1.0);
    game_menu_set_open(true);
}

// Once a frame: the panel lies in the picture as the picture is now, and goes when there is no match on the screen or a dialog, a vote or a lost link needs its answer (the page's panel does the same)
void Application::update_game_menu_panel() {
    if (!menu_panel_ || !menu_panel_->is_open()) return;
    const bool allowed_on_start_menu = menu_panel_from_start_menu_ && state_ == AppState::StartMenu && use_ui_3d();
    if (!allowed_on_start_menu && (game_menu_where() < 0 || game_menu_needs_answer())) {
        menu_panel_->close();
        return;
    }
    menu_panel_->set_picture(picture_.w, picture_.h, renderer_ ? renderer_->output_scale() : 1.0);
}

// The events of the window while the panel is up. The pointer is the picture's (the cursor is drawn there), and a press that the window loses ends without an act.
bool Application::feed_game_menu_panel(const SDL_Event& event) {
    if (!menu_panel_ || !menu_panel_->is_open()) return false;
    menu_panel_->set_picture(picture_.w, picture_.h, renderer_ ? renderer_->output_scale() : 1.0);
    switch (event.type) {
        case SDL_EVENT_KEY_DOWN:
            menu_panel_->on_key(static_cast<int32_t>(event.key.key), event.key.repeat != 0, static_cast<uint16_t>(event.key.mod));
            return true;
        case SDL_EVENT_TEXT_INPUT:
            return true;
        case SDL_EVENT_MOUSE_MOTION:
            mouse_screen_x_ = static_cast<int32_t>(event.motion.x);
            mouse_screen_y_ = static_cast<int32_t>(event.motion.y);
            mouse_has_moved_ = true;
            pointer_outside_ = false;
            pointer_left_explicitly_ = false;
            menu_panel_->on_mouse_move(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            mouse_screen_x_ = static_cast<int32_t>(event.button.x);
            mouse_screen_y_ = static_cast<int32_t>(event.button.y);
            mouse_has_moved_ = true;
            pointer_outside_ = false;
            pointer_left_explicitly_ = false;
            menu_panel_->on_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button);
            return true;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            mouse_screen_x_ = static_cast<int32_t>(event.button.x);
            mouse_screen_y_ = static_cast<int32_t>(event.button.y);
            pointer_outside_ = false;
            pointer_left_explicitly_ = false;
            menu_panel_->on_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button);
            return true;
        case SDL_EVENT_MOUSE_WHEEL:
            menu_panel_->on_wheel(static_cast<int32_t>(event.wheel.y));
            return true;
        default:
            return false;
    }
}

void Application::render_game_menu_panel() {
    if (!menu_panel_ || !menu_panel_->is_open() || !renderer_) return;
    menu_panel_->set_style_3d(use_ui_3d());
    menu_panel_->set_from_start_menu(menu_panel_from_start_menu_);
    menu_panel_->set_picture(picture_.w, picture_.h, renderer_->output_scale());
    menu_panel_->render(*renderer_, ants::app::sdl::ticks_ms());
}

// -1: no match screen (the loading, the room, the results); 0: a match; 1: a recording or a live match that is watched
int Application::game_menu_where() const {
    if (state_ != AppState::Playing || scorecard_.is_open()) return -1;
    return replay_mode_ ? 1 : 0;
}

// A dialog of the match, a vote, a lost link or the catch-up screen needs its answer first: the panel does not open over it and closes when one comes up.
// The pre-match countdown card itself does not need an answer, so players can open and adjust Settings while waiting for the countdown to reach 0.
bool Application::game_menu_needs_answer() const {
    const bool networked = network_active();
    const net::PauseInfo info = networked ? net_->pause_info() : net::PauseInfo{};
    const bool modal_needs_answer = disconnect_modal_ || (hud_.is_modal_open() && !hud_.countdown_takes_chat());
    return game_menu::needs_answer(modal_needs_answer, catch_up_screen_active(), networked, info.vote_open, info.reconnecting);
}

// The match is held: confirm_quit and Leave game's kind read the same rule
bool Application::match_held() const {
    const bool networked = network_active();
    return game_menu::match_is_held(networked, networked && net_->paused(), catch_up_screen_active(), hud_.is_match_start_modal_active());
}

// What Leave game would do (the rules of confirm_quit, in the same order)
int Application::game_menu_leave_kind() const {
    if (tutorial_active()) return static_cast<int>(game_menu::LeaveKind::Tutorial);
    const bool running = state_ == AppState::Playing && !sim_.is_match_over();
    return static_cast<int>(game_menu::leave_kind(replay_mode_, match_held(), network_active(), sim_.other_sides(local_player_id_), running));
}

void Application::game_menu_set_open(bool open) {
    if (open) {
        game_menu_open_ = true;
        game_menu_closing_ = false;
        hud_.release_input();                                     // (a drag or a held button that began before the panel is not finished under it)
        cancel_touch_queued();
        update_mouse_grab();
        refresh_transition_cursor();
    } else if (game_menu_open_) {
        game_menu_closing_ = true;                                // the events that are queued now (the key that closed the panel) are the panel's: the game takes input again after this frame's events
    }
}

// What the game does with an event while the panel is up: its keys, its text, its pointer motion, its clicks and its wheel are not the game's (a lift of a button still ends what the button began)
bool Application::game_menu_takes(const SDL_Event& event) const noexcept {
    if (!game_menu_open_) return false;
    switch (event.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_TEXT_EDITING:
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_WHEEL:
            return true;
        default:
            return false;
    }
}

void Application::end_game_menu_frame() {
    if (game_menu_closing_) {
        game_menu_open_ = false;
        game_menu_closing_ = false;
        update_mouse_grab();
        refresh_transition_cursor();
    }
}

// The value of a row, or of a fact (game_menu::Fact), as the number that the page's exports carry; -1 for what is not the game's
int Application::game_menu_get(int what) {
    namespace gm = game_menu;
    switch (what) {
        case gm::kFactWhere:       return game_menu_where();
        case gm::kFactNeedsAnswer: return game_menu_needs_answer() ? 1 : 0;
        case gm::kFactLeave:       return game_menu_leave_kind();
        case gm::kFactTutorial:    return tutorial_active() ? 1 : 0;
        case gm::kMaster:          return menu_settings_.master;
        case gm::kMusic:           return hud_.get_music_volume();
        case gm::kEffects:         return hud_.get_sound_volume();
        case gm::kWeatherVolume:   return menu_settings_.weather_volume;
        case gm::kCantGoVolume:    return menu_settings_.cant_go_volume;
        case gm::kMute:            return menu_settings_.mute ? 1 : 0;
        case gm::kDisplayMode:     return static_cast<int>(current_display_mode());
        case gm::kMonitor:
            if (display_monitors_.empty()) refresh_display_monitors();
            return current_monitor_index();
        case gm::kResolution:
            if (display_resolutions_.empty()) refresh_display_resolutions();
            return current_resolution_index();
        case gm::kAntHealth:       return static_cast<int>(hud_.ant_health().when);
        case gm::kHealthStyle:     return static_cast<int>(hud_.ant_health().style);
        case gm::kHealthChanges:   return menu_settings_.health_changes ? 1 : 0;
        case gm::kShowPing:        return menu_settings_.show_ping ? 1 : 0;
        case gm::kScreenshotFolder: return menu_settings_.screenshot_dir.empty() ? 0 : 1;
        case gm::kScreenshotCursor: return menu_settings_.include_cursor_in_screenshots ? 1 : 0;
        case gm::kShowFps:         return menu_settings_.show_fps ? 1 : 0;
        case gm::kGraphicsQuality: return menu_settings_.custom_video ? 3 : std::min(2, menu_settings_.graphics_quality);
        case gm::kVisualStyle: return menu_settings_.video.visual_style;
        case gm::kShadows: return menu_settings_.video.shadows;
        case gm::kTerrainDetail: return menu_settings_.video.terrain_detail;
        case gm::kLighting: return menu_settings_.video.lighting;
        case gm::kParticles: return menu_settings_.video.particles;
        case gm::kAntSheen: return menu_settings_.video.ant_sheen;
        case gm::kResolutionScale: return menu_settings_.video.resolution_scale;
        case gm::kFpsLimit:        return gm::fps_limit_to_index(menu_settings_.fps_limit);
        case gm::kTouchSide:       return menu_settings_.touch_left ? 1 : 0;
        case gm::kZoomEnabled:     return menu_settings_.zoom_enabled ? 1 : 0;
        case gm::kCursorSize:      return menu_settings_.cursor_size;
        case gm::kChatFilter:         return static_cast<int>(menu_settings_.chat_filter);
        case gm::kTutorialBanner:     return menu_settings_.hide_tutorial_banner ? 0 : 1;
        case gm::kInputDevice:
            refresh_input_devices();
            return current_input_device_index();
        case gm::kGamepadDeadzone:    return menu_settings_.gamepad.deadzone;
        case gm::kGamepadSensitivity: return menu_settings_.gamepad.sensitivity;
        case gm::kGamepadGlyphs:      return static_cast<int>(menu_settings_.gamepad.glyphs);
        case gm::kAutoPlayPotg:       return menu_settings_.auto_play_potg ? 1 : 0;
        case gm::kAttackAlerts:       return menu_settings_.attack_alerts ? 1 : 0;
        case gm::kScroll:             return hud_.get_scroll_speed();
        case gm::kChat:            return hud_.is_chat_enabled() ? 1 : 0;
        default:                   return -1;
    }
}

// A change from the panel: stored and applied as the HUD's own option setter does it (one state, one write). True when the row is the game's and the value was taken.
bool Application::game_menu_set(int id, int value, bool save) {
    namespace gm = game_menu;
    switch (id) {
        case gm::kMaster:
            menu_settings_.master = std::clamp(value, 0, gm::MenuSettings::kMasterMax);
            if (save) menu_settings_.write(config_store_, id);
            audio_mixer_.set_output_gain(menu_settings_.gain());
            return true;
        case gm::kWeatherVolume:
            menu_settings_.weather_volume = std::clamp(value, 0, 100);
            if (save) menu_settings_.write(config_store_, id);
            audio_mixer_.set_weather_volume(menu_settings_.weather_volume);
            return true;
        case gm::kCantGoVolume:
            menu_settings_.cant_go_volume = std::clamp(value, 0, 100);
            if (save) menu_settings_.write(config_store_, id);
            audio_mixer_.set_cant_go_volume(menu_settings_.cant_go_volume);
            if (save && menu_settings_.cant_go_volume > 0 && !background_stepping_) {
                audio_mixer_.play_sfx(sim::SoundID::CantGo, static_cast<float>(menu_settings_.cant_go_volume) / 100.0f, 255);
            }
            return true;
        case gm::kMute:
            menu_settings_.mute = value != 0;
            menu_settings_.write(config_store_, id);
            audio_mixer_.set_output_gain(menu_settings_.gain());
            return true;
        case gm::kDisplayMode:
            if (value < 0 || value > 2) return false;
#if !defined(__EMSCRIPTEN__)
            if (!config_.headless) aspect_auto_ = true;
#endif
            return apply_display_mode(static_cast<gm::DisplayMode>(value), resolution_w_, resolution_h_, save);
        case gm::kMonitor: {
            if (display_monitors_.empty()) refresh_display_monitors();
            if (value < 0 || static_cast<size_t>(value) >= display_monitors_.size()) return false;
            target_display_index_ = value;
            menu_settings_.monitor = value;
            if (save) menu_settings_.write(config_store_, id);
#if !defined(__EMSCRIPTEN__)
            if (!config_.headless) aspect_auto_ = true;
#endif
            return relocate_window_to_target_monitor();
        }
        case gm::kResolution: {
            if (display_resolutions_.empty()) refresh_display_resolutions();
            if (value < 0 || static_cast<size_t>(value) >= display_resolutions_.size()) return false;
            if (current_display_mode() == gm::DisplayMode::Borderless) return false;
            const DisplayResolution res = display_resolutions_[static_cast<size_t>(value)];
#if !defined(__EMSCRIPTEN__)
            if (!config_.headless) aspect_auto_ = true;
#endif
            return apply_display_mode(current_display_mode(), res.w, res.h, save);
        }
        case gm::kHealthChanges:
            if (value != 0 && value != 1) return false;                                  // (an On / Off word that the row does not have)
            menu_settings_.health_changes = value != 0;
            menu_settings_.write(config_store_, id);
            if (!menu_settings_.health_changes) health_changes_.reset();                 // (Off: nothing is kept, and what comes back starts from the hit points of that moment)
            return true;
        case gm::kShowPing:
            if (value != 0 && value != 1) return false;                                  // (neither On nor Off)
            menu_settings_.show_ping = value != 0;
            menu_settings_.write(config_store_, id);
            if (!menu_settings_.show_ping) {                                             // (Off: the ping text that opens the list of connections is gone, and so is the list)
                connections_open_ = false;
                connections_press_ = false;
            }
            return true;
#if !defined(__EMSCRIPTEN__)
        case gm::kScreenshotFolder: {
            if (!save || (value != 0 && value != 1)) return false;
            const auto folder = value == 0 ? std::string{} : pick_screenshot_folder(window_);
            if (value == 1 && folder.empty()) return false;
            menu_settings_.screenshot_dir = folder;
            menu_settings_.write(config_store_, id);
            return true;
        }
#endif
        case gm::kScreenshotCursor:
            if (value != 0 && value != 1) return false;
            menu_settings_.include_cursor_in_screenshots = value != 0;
            if (save) menu_settings_.write(config_store_, id);
            return true;
        case gm::kShowFps:
            if (value != 0 && value != 1) return false;                                  // (neither On nor Off)
            menu_settings_.show_fps = value != 0;
            menu_settings_.write(config_store_, id);
            return true;
        case gm::kGraphicsQuality:
        case gm::kVisualStyle:
        case gm::kShadows:
        case gm::kTerrainDetail:
        case gm::kLighting:
        case gm::kParticles:
        case gm::kAntSheen:
        case gm::kResolutionScale:
        {
            if (value < 0 || value > gm::find_row(id)->max) return false;
            if (id == gm::kGraphicsQuality && value < 3) {
                menu_settings_.select_preset(value);
            } else {
                menu_settings_.custom_video = true;
                switch (id) {
                    case gm::kVisualStyle: menu_settings_.video.visual_style = value; break;
                    case gm::kShadows: menu_settings_.video.shadows = value; break;
                    case gm::kTerrainDetail: menu_settings_.video.terrain_detail = value; break;
                    case gm::kLighting: menu_settings_.video.lighting = value; break;
                    case gm::kParticles: menu_settings_.video.particles = value; break;
                    case gm::kAntSheen: menu_settings_.video.ant_sheen = value; break;
                    case gm::kResolutionScale: menu_settings_.video.resolution_scale = value; break;
                    default: break;  // Selecting Custom keeps the current mix.
                }
            }
            menu_settings_.graphics_quality_explicit = true;
            config_.graphics_quality_explicit = true;
            if (save) menu_settings_.write_video(config_store_);
            apply_graphics_settings();
            return true;
        }
        case gm::kFpsLimit:
            if (value < 0 || value > 4) return false;                                     // (Unlimited, 30, 60, 120, 144)
            menu_settings_.fps_limit = gm::fps_limit_from_index(value);
            web_fps_last_cb_ms_ = -1.0;
            web_fps_accum_ms_ = 0.0;
            web_fps_last_limit_ = menu_settings_.fps_limit;
            if (save) menu_settings_.write(config_store_, id);
            apply_frame_pacing();
            return true;
        case gm::kTouchSide:
            if (value != 0 && value != 1) return false;
            menu_settings_.touch_left = value == 1;
            if (save) menu_settings_.write(config_store_, id);
            return true;
        case gm::kZoomEnabled:
            if (value != 0 && value != 1) return false;                                  // (neither On nor Off)
            menu_settings_.zoom_enabled = value != 0;
            if (save) menu_settings_.write(config_store_, id);
            apply_zoom_preference();
            return true;
        case gm::kCursorSize:
            menu_settings_.cursor_size = std::clamp(value, 0, 99);
            if (save) menu_settings_.write(config_store_, id);
            if (renderer_) renderer_->set_cursor_size_3d(menu_settings_.cursor_size);
            (void)sync_cursor_visibility(CursorType::Normal, false);
            return true;
        case gm::kChatFilter:
            if (value != 0 && value != 1) return false;
            menu_settings_.chat_filter = static_cast<gm::ChatFilter>(value);
            if (save) menu_settings_.write(config_store_, id);
            hud_.set_chat_filter(menu_settings_.chat_filter);
            return true;
        case gm::kTutorialBanner:
            if (value != 0 && value != 1) return false;
            menu_settings_.hide_tutorial_banner = (value == 0);
            if (save) menu_settings_.write(config_store_, id);
            return true;
        case gm::kInputDevice: {
            refresh_input_devices();
            if (value < 0 || static_cast<size_t>(value) >= input_device_choices_.size()) return false;
            const InputDeviceChoice chosen = input_device_choices_[static_cast<size_t>(value)];
            apply_input_device_setting(chosen.mode, chosen.device_name, save);
            return true;
        }
        case gm::kGamepadDeadzone:
            menu_settings_.gamepad.deadzone = std::clamp(value, GamepadSettings::kMinDeadzone, GamepadSettings::kMaxDeadzone);
            if (save) menu_settings_.write(config_store_, id);
            gamepad_.set_settings(menu_settings_.gamepad);
            return true;
        case gm::kGamepadSensitivity:
            menu_settings_.gamepad.sensitivity = std::clamp(value, GamepadSettings::kMinSensitivity, GamepadSettings::kMaxSensitivity);
            if (save) menu_settings_.write(config_store_, id);
            gamepad_.set_settings(menu_settings_.gamepad);
            return true;
        case gm::kGamepadGlyphs:
            if (value < 0 || value > 3) return false;
            menu_settings_.gamepad.glyphs = static_cast<GamepadGlyphStyle>(value);
            if (save) menu_settings_.write(config_store_, id);
            gamepad_.set_settings(menu_settings_.gamepad);
            return true;
        case gm::kAutoPlayPotg:
            if (value != 0 && value != 1) return false;
            menu_settings_.auto_play_potg = value != 0;
            if (save) menu_settings_.write(config_store_, id);
            return true;
        case gm::kAttackAlerts:
            if (value != 0 && value != 1) return false;
            menu_settings_.attack_alerts = value != 0;
            if (save) menu_settings_.write(config_store_, id);
            if (!menu_settings_.attack_alerts) hud_.reset_attack_alerts();
            return true;
        case gm::kAntHealth:
        case gm::kHealthStyle: {
            const gm::Row* row = gm::find_row(id);
            if (value < row->min || value > row->max) return false;                    // (a word that the row does not have)
            health::Setting setting = hud_.ant_health();
            if (id == gm::kAntHealth) setting.when = static_cast<health::When>(value);
            else setting.style = static_cast<health::Style>(value);
            hud_.set_ant_health(setting);
            sync_game_menu_settings();
            return true;
        }
        case gm::kMusic:           hud_.set_option(OptionSetting::MusicVolume, value, save); return true;
        case gm::kEffects:         hud_.set_option(OptionSetting::SoundVolume, value); return true;
        case gm::kScroll:          hud_.set_option(OptionSetting::ScrollSpeed, value); return true;
        case gm::kChat:            hud_.set_option(OptionSetting::Chat, value); return true;
        default:                   return false;
    }
}

// What the panel asks of the game: Leave game (the quit dialog's Yes) and, for the desktop's drawn panel, the window's fullscreen. Only on a match screen that no dialog covers.
bool Application::game_menu_do(int action) {
    namespace gm = game_menu;
    if (action == gm::kActFullscreen) {                              // (the window's, not a seat's: a recording and the 3D Start Menu options panel have it too)
        const bool from_start_menu = menu_panel_from_start_menu_ && state_ == AppState::StartMenu && use_ui_3d();
        if (!from_start_menu && game_menu_where() < 0) return false;
#if defined(__EMSCRIPTEN__)
        return false;                                                // (the page's own: its Fullscreen button and the browser's permission)
#else
        toggle_fullscreen();
        return true;
#endif
    }
    if (action == gm::kActStartTutorial) {
        const bool from_start_menu = menu_panel_from_start_menu_ && state_ == AppState::StartMenu && use_ui_3d();
        if ((!from_start_menu && game_menu_where() != 0) || network_active() || replay_mode_ || tutorial_active()) return false;
        game_menu_open_ = false;
        game_menu_closing_ = false;
        hud_.set_menu_latched(false);
        return start_tutorial();
    }
    if (action == gm::kActResetAllSettings) {
        const bool from_start_menu = menu_panel_from_start_menu_ && state_ == AppState::StartMenu && use_ui_3d();
        if (!from_start_menu && game_menu_where() < 0) return false;
        reset_all_settings();
        return true;
    }
    if (action == gm::kActResetHotkeys) {
        const bool from_start_menu = menu_panel_from_start_menu_ && state_ == AppState::StartMenu && use_ui_3d();
        if (!from_start_menu && game_menu_where() < 0) return false;
        return game_menu_hotkey_reset_all();
    }
    if (game_menu_where() < 0) return false;
    if (action == gm::kActRestartLesson) {
        if (!tutorial_active()) return false;
        game_menu_open_ = false;
        game_menu_closing_ = false;
        hud_.set_menu_latched(false);
        restart_tutorial_lesson();
        return true;
    }
    if (action == gm::kActRestartTutorial) {
        if (!tutorial_active()) return false;
        game_menu_open_ = false;
        game_menu_closing_ = false;
        hud_.set_menu_latched(false);
        restart_tutorial();
        return true;
    }
    if (action == gm::kActLeave) {
        game_menu_open_ = false;
        game_menu_closing_ = false;
        hud_.set_menu_latched(false);
        if (tutorial_active()) {
            exit_tutorial();
            return true;
        }
        confirm_quit();
        return true;
    }
    return false;
}

const std::string& Application::game_menu_describe() {
#if defined(__EMSCRIPTEN__)
    constexpr bool kWeb = true;
#else
    constexpr bool kWeb = false;
#endif
    game_menu_json_ = game_menu::describe_json(replay_mode_, kWeb, &hotkeys_);
    return game_menu_json_;
}

const std::string& Application::game_menu_hotkey_get(int action_id) {
    if (action_id < 0 || static_cast<size_t>(action_id) >= kHotkeyActionCount) {
        hotkey_export_buf_.clear();
        return hotkey_export_buf_;
    }
    hotkey_export_buf_ = hotkeys_.formatted(static_cast<HotkeyAction>(action_id));
    return hotkey_export_buf_;
}

int Application::game_menu_hotkey_set(int action_id, const std::string& chord, std::string* swapped_label) {
    if (action_id < 0 || static_cast<size_t>(action_id) >= kHotkeyActionCount) return 0;
    const HotkeyBindResult res = hotkeys_.set_from_string(static_cast<HotkeyAction>(action_id), chord);
    if (res.status == HotkeyBindStatus::Invalid) return 0;
    hotkeys_.save(config_store_);
    if (tutorial_) tutorial_->set_hotkeys(&hotkeys_);
    if (res.status == HotkeyBindStatus::Swapped && swapped_label != nullptr) {
        const HotkeyMeta* other = hotkey_meta(res.swapped_with);
        if (other != nullptr) *swapped_label = other->label;
    }
    return static_cast<int>(res.status);
}

bool Application::game_menu_hotkey_reset(int action_id) {
    if (action_id < 0 || static_cast<size_t>(action_id) >= kHotkeyActionCount) return false;
    const HotkeyBindResult res = hotkeys_.reset_one(static_cast<HotkeyAction>(action_id));
    if (res.status == HotkeyBindStatus::Invalid) return false;
    hotkeys_.save(config_store_);
    if (tutorial_) tutorial_->set_hotkeys(&hotkeys_);
    return true;
}

bool Application::game_menu_hotkey_reset_all() {
    hotkeys_.reset_all();
    HotkeyMap::erase_all(config_store_, true);
    if (tutorial_) tutorial_->set_hotkeys(&hotkeys_);
    return true;
}

void Application::reset_all_settings() {
    menu_settings_.reset_all_to_defaults(config_store_);
    hotkeys_.reset_all();
    hud_.options().load(config_store_);
    hud_.set_ant_health(menu_settings_.ant_health);
    hud_.set_chat_filter(menu_settings_.chat_filter);
    hud_.set_hotkeys(&hotkeys_);
    health_changes_.reset();
    hud_.reset_attack_alerts();
    connections_open_ = false;
    connections_press_ = false;

    audio_mixer_.set_sound_volume(hud_.get_sound_volume());
    const float music_vol = static_cast<float>((std::clamp(hud_.get_music_volume(), 0, 100) * 0xffff) / 100) / 65535.0f;
    audio_mixer_.set_music_volume(music_vol);
    midi_player_.set_volume(music_vol);
    audio_mixer_.set_output_gain(menu_settings_.gain());
    audio_mixer_.set_weather_volume(menu_settings_.weather_volume);
    audio_mixer_.set_cant_go_volume(menu_settings_.cant_go_volume);

    if (renderer_) renderer_->set_cursor_size_3d(menu_settings_.cursor_size);
    reconfigure_gamepad();
    refresh_input_devices();
    config_.graphics_quality_explicit = false;
#if defined(__EMSCRIPTEN__)
    const int32_t tier = std::clamp<int32_t>(static_cast<int32_t>(ants_web_gpu_tier()), 0, 3);
    menu_settings_.select_preset(tier);
    config_.graphics_quality = tier;
#endif
    apply_graphics_settings();

    zoom_wanted_ = config_.headless ? zoom::kNormal : zoom::series(-2);
    apply_zoom_preference();

    display_mode_explicit_ = false;
    menu_settings_.display_mode_explicit = false;
    match_fullscreen_wanted_ = true;
    target_display_index_ = 0;
    resolution_w_ = 0;
    resolution_h_ = 0;
    display_mode_ = game_menu::DisplayMode::Borderless;
#if !defined(__EMSCRIPTEN__)
    aspect_auto_ = !config_.headless;
    if (!config_.headless && window_ != nullptr) {
        if (state_ == AppState::Playing) {
            apply_display_mode(game_menu::DisplayMode::Borderless, 0, 0, false);
            display_mode_explicit_ = false;
            menu_settings_.display_mode_explicit = false;
        } else {
            apply_match_fullscreen(false);
            sync_auto_aspect_for_current_display();
        }
    }
#endif
    if (tutorial_) tutorial_->set_hotkeys(&hotkeys_);
}

std::vector<std::string> Application::game_menu_choices(int id) {
    if (id == game_menu::kMonitor) {
        if (display_monitors_.empty()) refresh_display_monitors();
        std::vector<std::string> out;
        out.reserve(display_monitors_.size());
        for (const auto& mon : display_monitors_) {
            out.push_back(mon.label);
        }
        return out;
    }
    if (id == game_menu::kResolution) {
        if (display_resolutions_.empty()) refresh_display_resolutions();
        std::vector<std::string> out;
        out.reserve(display_resolutions_.size());
        for (const auto& dr : display_resolutions_) {
            std::string label = std::to_string(dr.w) + " x " + std::to_string(dr.h);
            if (dr.is_native) label += " (Native)";
            out.push_back(std::move(label));
        }
        return out;
    }
    if (id == game_menu::kInputDevice) {
        refresh_input_devices();
        std::vector<std::string> out;
        out.reserve(input_device_choices_.size());
        for (const auto& choice : input_device_choices_) {
            out.push_back(choice.label);
        }
        return out;
    }
    return {};
}

bool Application::game_menu_enabled(int id) const {
    if (id == game_menu::kMonitor) {
        return display_monitors_.size() > 1u;
    }
    if (id == game_menu::kResolution) {
        return current_display_mode() != game_menu::DisplayMode::Borderless;
    }
    return true;
}

}  // namespace ants::app

#if defined(__EMSCRIPTEN__)
extern ants::app::Application* g_web_app;

// For the page's panel (web/game_menu.js): what the settings menu is made of, as one JSON text (game_menu::describe_json) for the screen that is up, a match or a recording; read with UTF8ToString. The
// text is the game's and stays where it is until the next call. "" when there is no game.
extern "C" EMSCRIPTEN_KEEPALIVE const char* ants_menu_describe() {
    static const std::string none;
    return g_web_app == nullptr ? none.c_str() : g_web_app->game_menu_describe().c_str();
}

// ... a row's value or a fact (game_menu::RowId, game_menu::Fact); -1 for anything else or no game
extern "C" EMSCRIPTEN_KEEPALIVE int ants_menu_get(int what) {
    return g_web_app == nullptr ? -1 : g_web_app->game_menu_get(what);
}

// ... a change of a row that is the game's: 1 when it was taken
extern "C" EMSCRIPTEN_KEEPALIVE int ants_menu_set(int id, int value, int save) {
    return g_web_app != nullptr && g_web_app->game_menu_set(id, value, save != 0) ? 1 : 0;
}

// ... an act (game_menu::Action): Leave game; 1 when the game did it
extern "C" EMSCRIPTEN_KEEPALIVE int ants_menu_do(int action) {
    return g_web_app != nullptr && g_web_app->game_menu_do(action) ? 1 : 0;
}

// ... and the panel is up (1) or gone (0): while it is up the game ignores its keys, text, clicks, wheel and fingers, and does not scroll at the edges
extern "C" EMSCRIPTEN_KEEPALIVE void ants_menu_open(int open) {
    if (g_web_app != nullptr) g_web_app->game_menu_set_open(open != 0);
}

// Updates the SDL window/canvas backing pixel dimensions on Web (1:1 native `round(box_css * DPR)`)
// without altering CSS layout size or breaking pointer coordinate mapping.
extern "C" EMSCRIPTEN_KEEPALIVE void ants_apply_canvas_size(int width, int height) {
    if (g_web_app != nullptr) g_web_app->apply_web_backing_size(width, height);
}

// Sets the explicit internal 3D scene FBO target resolution on Web (0, 0 = Auto quality-tier budget).
// Canvas backing stays 1:1 native so 2D HUD / TrueType text renders at full physical DPR pixels.
extern "C" EMSCRIPTEN_KEEPALIVE void ants_set_web_render_resolution(int width, int height) {
    if (g_web_app != nullptr) g_web_app->apply_web_render_resolution(width, height);
}

// Active hotkey chord (UTF-8 C string) for action id ("" for invalid id or no game); read with UTF8ToString.
extern "C" EMSCRIPTEN_KEEPALIVE const char* ants_hotkey_get(int id) {
    static const std::string none;
    return g_web_app == nullptr ? none.c_str() : g_web_app->game_menu_hotkey_get(id).c_str();
}

// Rebinds action id to `chord` (e.g. "Ctrl+S", "G", "F2"). Returns 0 = invalid/reserved, 1 = bound, 2 = swapped.
extern "C" EMSCRIPTEN_KEEPALIVE int ants_hotkey_set(int id, const char* chord) {
    if (g_web_app == nullptr || chord == nullptr) return 0;
    return g_web_app->game_menu_hotkey_set(id, std::string(chord));
}

// Resets a single hotkey action id back to its factory default; returns 1 on success.
extern "C" EMSCRIPTEN_KEEPALIVE int ants_hotkey_reset(int id) {
    return (g_web_app != nullptr && g_web_app->game_menu_hotkey_reset(id)) ? 1 : 0;
}

// Active physical input device setting ("kbm", "auto", or "device:<name>"); read with UTF8ToString.
extern "C" EMSCRIPTEN_KEEPALIVE const char* ants_input_device_get() {
    static const std::string kDefaultSpec("kbm");
    return g_web_app == nullptr ? kDefaultSpec.c_str() : g_web_app->input_device_spec().c_str();
}

// Updates active physical input device setting ("kbm", "auto", or "device:<name>"); returns 1 on success.
extern "C" EMSCRIPTEN_KEEPALIVE int ants_input_device_set(const char* spec, int save) {
    if (g_web_app == nullptr || spec == nullptr) return 0;
    return g_web_app->set_input_device_spec(std::string(spec), save != 0) ? 1 : 0;
}
#endif
