// The view of a match on the screen (application.hpp): the zoom, the edge scroll and minimap drag of the INPUT task, the view at the start, and the camera of a replay (docs/REPLAYS.md "Camera").
// What the player's pointer and wheel do to the view; the simulation, the network and every hash never see any of it.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iostream>

#include "ants_app/application.hpp"
#include "ants_app/edge_scroll.hpp"
#include "ants_app/hud_3d.hpp"
#include "ants_app/page_layout.hpp"

namespace ants::app {

// --zoom, else the settings' key `zoom` (a number from 0.05 to 2: the remake's own key, written when the player zooms), else 0.7071 (series(-2)) in 3D mode or 1 in 2D Classic.
// A settings file never stops the game: a value that is not a zoom is reported and ignored.
void Application::choose_zoom() {
    const bool default_3d = !config_.headless;
    zoom_wanted_ = default_3d ? zoom::series(-2) : zoom::kNormal;
    if (config_.zoom_given) {
        zoom_wanted_ = config_.zoom;
    } else if (config_store_.has("zoom")) {
        const std::string text = config_store_.get_string("zoom", "", 16);
        std::string why;
        float from_settings = zoom_wanted_;
        if (zoom::parse_level(text, from_settings, why)) zoom_wanted_ = from_settings;
        else std::cerr << "[Application] settings: zoom=" << why << " (ignored)" << std::endl;
    }
}

// A match starts (the local game's START, the network's start, the first map of a game that starts at once): the camera takes the nearest level to the one that the player chose last (or gave with
// --zoom) among those that this map offers in this view (1 when the setting is not a zoom). The level that was chosen stays remembered for the next match.
void Application::apply_match_zoom() {
    if (!renderer_) return;
    if (!renderer_->is_view_3d_active() && !config_.zoom_given && !config_store_.has("zoom")) {
        zoom_wanted_ = zoom::kNormal;
    }
    const bool want_3d_hud = renderer_->is_view_3d_active() && !hud_3d::classic_hud_env_override();
    if (want_3d_hud != hud_.modern_3d_hud() || layout_.full_bleed != want_3d_hud) {
        layout_ = want_3d_hud
            ? ScreenLayout::full_bleed_size(layout_.width, layout_.height)
            : ScreenLayout::with_size(layout_.width, layout_.height);
        renderer_->set_layout(layout_);
        hud_.set_modern_3d_hud(want_3d_hud);
        hud_.set_layout(layout_);
    }
    hud_.set_map_name(!config_.default_map_path.empty() ? config_.default_map_path : current_level_.description);
    const zoom::Fit fit = zoom_fit();
    const zoom::Limits limits = zoom_limits();
    if (renderer_->is_view_3d_active()) {
        const float bottom = std::max(zoom::floor_zoom(fit), limits.min_zoom);
        const float top = std::min(limits.max_zoom, zoom::kIn);
        const float desired = std::isfinite(zoom_wanted_) && zoom_wanted_ > 0.0f ? zoom_wanted_ : zoom::kNormal;
        const float target = std::clamp(desired, std::min(bottom, top), top);
        renderer_->camera().zoom = target;
        zoom_target_ = target;
    } else {
        renderer_->camera().zoom = zoom::level_for_match(zoom_wanted_, fit, limits);
        zoom_target_ = renderer_->camera().zoom;
    }
    smooth_zoom_active_ = false;
}

// Every player of a match has the same levels (FAIRNESS, application.hpp): the zoom is the view's own.
// Only a renderer that cannot make the offscreen target — or a player who switched Map zoom Off — is locked to 1 (original FOV).
zoom::Limits Application::zoom_limits() const noexcept {
    if (!menu_settings_.zoom_enabled) return zoom::Limits::only_normal();
    if (renderer_ && renderer_->world_target_failed()) return zoom::Limits::only_normal();      // (a zoom is drawn through the target: with none there is only the original's picture)
    return zoom::Limits::any();
}

void Application::apply_zoom_preference() {
    smooth_zoom_active_ = false;
    wheel_.reset();
    if (!renderer_) return;
    if (!menu_settings_.zoom_enabled) {
        zoom_target_ = zoom::kNormal;
        if (state_ == AppState::Playing) {
            if (opening_fly_in_.active()) {
                opening_fly_in_.reset();
                hud_.set_hud_3d_entrance_progress(1.0f);
            }
            const LayoutRect view = layout_.view();
            renderer_->camera().set_zoom(zoom::kNormal, view.w / 2, view.h / 2,
                                         current_level_.width(), current_level_.height());
        } else {
            renderer_->camera().zoom = zoom::kNormal;
        }
        return;
    }
    if (state_ == AppState::Playing) {
        const zoom::Fit fit = zoom_fit();
        const zoom::Limits limits = zoom_limits();
        const float bottom = std::max(zoom::floor_zoom(fit), limits.min_zoom);
        const float top = std::min(limits.max_zoom, zoom::kIn);
        const float desired = renderer_->is_view_3d_active()
            ? std::clamp(std::isfinite(zoom_wanted_) && zoom_wanted_ > 0.0f ? zoom_wanted_ : zoom::kNormal,
                         std::min(bottom, top), top)
            : zoom::level_for_match(zoom_wanted_, fit, limits);
        zoom_target_ = desired;
        const LayoutRect view = layout_.view();
        renderer_->camera().set_zoom(desired, view.w / 2, view.h / 2,
                                     current_level_.width(), current_level_.height());
    }
}

void Application::update_smooth_zoom(float dt) {
    if (!smooth_zoom_active_ || !renderer_ || state_ != AppState::Playing || !menu_settings_.zoom_enabled ||
        !renderer_->is_view_3d_active() || opening_fly_in_.active()) {
        smooth_zoom_active_ = false;
        return;
    }
    ViewportCamera& camera = renderer_->camera();
    const zoom::Limits limits = zoom_limits();
    const float bottom = std::max(zoom::floor_zoom(zoom_fit()), limits.min_zoom);
    const float top = std::min(limits.max_zoom, zoom::kIn);
    const float target = std::clamp(zoom_target_, std::min(bottom, top), top);
    zoom_target_ = target;
    const float cur = camera.zoom;
    float next = target;
    if (std::fabs(target - cur) > 1e-4f && dt > 0.0f) {
        const float alpha = 1.0f - std::exp(-std::clamp(dt, 0.0f, 0.1f) * 18.0f);
        const double log_cur = std::log(static_cast<double>(std::max(cur, zoom::kSmallest)));
        const double log_tgt = std::log(static_cast<double>(std::max(target, zoom::kSmallest)));
        next = static_cast<float>(std::exp(log_cur + (log_tgt - log_cur) * static_cast<double>(alpha)));
        if (std::fabs(next - target) <= 1e-4f) {
            next = target;
            smooth_zoom_active_ = false;
        }
    } else {
        smooth_zoom_active_ = false;
    }
    if (next != cur) {
        const LayoutRect view = layout_.view();
        const int32_t dx = std::clamp(zoom_anchor_x_ - view.x, 0, std::max(0, view.w - 1));
        const int32_t dy = std::clamp(zoom_anchor_y_ - view.y, 0, std::max(0, view.h - 1));
        camera.set_zoom(next, dx, dy, current_level_.width(), current_level_.height());
    }
}

zoom::Fit Application::zoom_fit() const noexcept {
    zoom::Fit fit;
    const LayoutRect view = layout_.view();
    fit.view_w = view.w;
    fit.view_h = view.h;
    fit.map_w = static_cast<int64_t>(current_level_.width()) * TILE_SIZE;
    fit.map_h = static_cast<int64_t>(current_level_.height()) * TILE_SIZE;
    fit.max_world = renderer_ ? renderer_->max_world_extent() : 0;
    fit.whole_map_3d = renderer_ != nullptr && renderer_->is_view_3d_active();
    return fit;
}

// The camera's zoom, in a match, is always inside what is allowed and drawn: at every frame, before anything of it is used. It is never below the map's limit (the view shows nothing outside the
// map; the limit follows the view, which a new picture changes), and when the renderer cannot make the offscreen target the picture it draws is the zoom 1 whatever the camera says, so the camera
// says 1 (the clicks, the minimap's frame and the edge scroll then agree with the picture), only that level is offered, and one line is written when the failure begins (not at every frame). The
// level that the player chose stays remembered (it is not the player's choice that is wrong): the next match starts with it when the target works again. The correction goes as set_zoom's does,
// anchored at the view's centre.
void Application::enforce_zoom_limits() {
    if (!renderer_) return;
    const bool failed = renderer_->world_target_failed();
    if (failed && !zoom_failure_reported_) {
        std::cerr << "[Application] The offscreen target of the zoom cannot be made"
                  << (renderer_->world_target_error().empty() ? "" : " (" + renderer_->world_target_error() + ")")
                  << ": the zoom is 1 until it can be" << std::endl;
    }
    zoom_failure_reported_ = failed;
    renderer_->retry_world_target();                                       // (a failure that lasts is tried again now and then; nothing when there is none)
    if (state_ != AppState::Playing || is_paused_) return;                 // (the map view is drawn in a match only; skip clamping while minimized/hidden so transient window states never overwrite zoom)
    ViewportCamera& camera = renderer_->camera();
    const zoom::Limits limits = zoom_limits();
    const float bottom = std::max(zoom::floor_zoom(zoom_fit()), limits.min_zoom);
    const float top = std::min(limits.max_zoom, zoom::kIn);
    const float held = std::clamp(camera.zoom, std::min(bottom, top), top);
    if (held == camera.zoom) return;
    smooth_zoom_active_ = false;
    zoom_target_ = held;
    const LayoutRect view = layout_.view();
    camera.set_zoom(held, view.w / 2, view.h / 2, current_level_.width(), current_level_.height());
}

std::vector<float> Application::zoom_levels() const {
    if (!renderer_) return {};
    return zoom::levels(zoom_fit(), zoom_limits());
}

// The zoom API (application.hpp): continuous clamping in 3D mode (unlimited zoom positions), or nearest offered level in 2D Classic,
// keeping the world point under the screen pixel (anchor_x, anchor_y) of the picture under it as far as the map's edges allow.
bool Application::set_zoom(float level, int32_t anchor_x, int32_t anchor_y) {
    if (!renderer_ || state_ != AppState::Playing) return false;
    if (!std::isfinite(level) || level <= 0.0f) return false;
    smooth_zoom_active_ = false;
    ViewportCamera& camera = renderer_->camera();
    const zoom::Fit fit = zoom_fit();
    const zoom::Limits limits = zoom_limits();
    float target = zoom::kNormal;
    if (renderer_->is_view_3d_active()) {
        const float bottom = std::max(zoom::floor_zoom(fit), limits.min_zoom);
        const float top = std::min(limits.max_zoom, zoom::kIn);
        target = std::clamp(level, std::min(bottom, top), top);
    } else {
        target = zoom::nearest(level, zoom::levels(fit, limits));
    }
    zoom_target_ = target;
    if (std::fabs(target - camera.zoom) <= 1e-6f) return false;
    const LayoutRect view = layout_.view();
    const int32_t dx = std::clamp(anchor_x - view.x, 0, std::max(0, view.w - 1));
    const int32_t dy = std::clamp(anchor_y - view.y, 0, std::max(0, view.h - 1));
    camera.set_zoom(target, dx, dy, current_level_.width(), current_level_.height());
    tutorial_cancel_camera_glide();
    if (menu_settings_.zoom_enabled) {
        zoom_wanted_ = target;                                                // remembered: the next match starts with it
        if (config_.headless) {
            config_store_.set_string("zoom", zoom::level_name(target));
        } else {
            zoom_save_pending_ = true;
            zoom_save_idle_sec_ = 0.0f;
        }
    }
    return true;
}

void Application::flush_pending_zoom_save() {
    if (!zoom_save_pending_) return;
    zoom_save_pending_ = false;
    zoom_save_idle_sec_ = 0.0f;
    config_store_.set_string("zoom", zoom::level_name(zoom_wanted_));
}

bool Application::step_zoom(int direction, int32_t anchor_x, int32_t anchor_y) {
    if (!renderer_ || direction == 0) return false;
    if (renderer_->is_view_3d_active()) {
        const float base = smooth_zoom_active_ ? zoom_target_ : renderer_->camera().zoom;
        const float next = static_cast<float>(static_cast<double>(base) * std::pow(2.0, static_cast<double>(direction) * 0.18));
        return set_zoom(next, anchor_x, anchor_y);
    }
    const float next = zoom::step(renderer_->camera().zoom, direction, zoom_fit(), zoom_limits());
    return set_zoom(next, anchor_x, anchor_y);
}

bool Application::view_zoom_allowed(int32_t x, int32_t y) const {
    return !disconnect_modal_ && window_focused_ && menu_settings_.zoom_enabled && renderer_ != nullptr && state_ == AppState::Playing && !scorecard_.is_open() && !catch_up_screen_active() && !pointer_outside_ && hud_.view_zoom_allowed() && hud_.over_map(x, y) && !tutorial_shields_point(x, y);
}

// SDL_MOUSEWHEEL over the map view: in 3D mode applies continuous multiplicative zoom with silky log-space glide
// (zero notch discretization); in 2D Classic accumulates whole steps on the discrete zoom ladder.
void Application::handle_mouse_wheel(const SDL_MouseWheelEvent& wheel) {
    if (disconnect_modal_ && !hud_.is_modal_open()) return;
    if (!window_focused_) {
        wheel_.reset();
        return;
    }
    if (window_ != nullptr && wheel.windowID != 0 && wheel.windowID == SDL_GetWindowID(window_)) {
        int win_w = 0;
        int win_h = 0;
        SDL_GetWindowSize(window_, &win_w, &win_h);
        int mx = -1;
        int my = -1;
#if SDL_VERSION_ATLEAST(2, 26, 0)
        mx = wheel.mouseX;
        my = wheel.mouseY;
#else
        SDL_GetMouseState(&mx, &my);
#endif
        if (mx >= 0 && my >= 0 && mx < win_w && my < win_h) {
            float lx = static_cast<float>(mx);
            float ly = static_cast<float>(my);
            if (renderer_) {
                renderer_->window_to_logical(lx, ly, lx, ly);
            }
            mouse_screen_x_ = std::clamp(static_cast<int32_t>(std::floor(lx)) - picture_.x, 0, std::max(0, picture_.w - 1));
            mouse_screen_y_ = std::clamp(static_cast<int32_t>(std::floor(ly)) - picture_.y, 0, std::max(0, picture_.h - 1));
            mouse_has_moved_ = true;
            pointer_outside_ = false;
            pointer_left_explicitly_ = false;
            if (wheel.which != SDL_TOUCH_MOUSEID) touch_pointer_lifted_ = false;
        }
    }
    if (!view_zoom_allowed(mouse_screen_x_, mouse_screen_y_)) {
        wheel_.reset();                                                   // (what the dialog or the panel gets is not half a notch for the map)
        return;
    }
    double amount = zoom::wheel_amount(wheel.y, wheel.preciseY, wheel.direction == SDL_MOUSEWHEEL_FLIPPED);
    // MacBook / precision trackpads deliver fine fractional deltas (~0.02..0.15 per event) in SDL2;
    // gently boost micro-deltas (< 0.25) so natural two-finger vertical drags zoom smoothly without
    // altering standard >= 0.30 step accumulation or discrete mouse wheel notches.
    if (std::isfinite(amount) && std::fabs(amount) > 0.0 && std::fabs(amount) < 0.25) {
        amount *= 3.0;
    }
    if (renderer_->is_view_3d_active()) {
        if (std::isfinite(amount) && std::fabs(amount) > 1e-6) {
            const zoom::Limits limits = zoom_limits();
            const float bottom = std::max(zoom::floor_zoom(zoom_fit()), limits.min_zoom);
            const float top = std::min(limits.max_zoom, zoom::kIn);
            const float base = smooth_zoom_active_ ? zoom_target_ : renderer_->camera().zoom;
            const double factor = std::pow(2.0, std::clamp(amount, -6.0, 6.0) * 0.18);
            const float next = std::clamp(static_cast<float>(static_cast<double>(base) * factor),
                                          std::min(bottom, top), top);
            zoom_target_ = next;
            zoom_wanted_ = next;
            zoom_anchor_x_ = mouse_screen_x_;
            zoom_anchor_y_ = mouse_screen_y_;
            if (config_.headless) {
                set_zoom(next, mouse_screen_x_, mouse_screen_y_);
            } else {
                smooth_zoom_active_ = true;
                zoom_save_pending_ = true;
                zoom_save_idle_sec_ = 0.0f;
            }
        }
        return;
    }
    int steps = wheel_.feed(amount, wheel.timestamp);
    for (; steps > 0; --steps) step_zoom(+1, mouse_screen_x_, mouse_screen_y_);
    for (; steps < 0; ++steps) step_zoom(-1, mouse_screen_x_, mouse_screen_y_);
}

// Camera panning: in interactive 3D mode integrates continuous per-frame sub-pixel edge scrolling at the exact Scroll Speed
// rate (eliminating 20 Hz teleporting); in 2D Classic and headless runs preserves the original 50 ms INPUT task (Ants.exe 0x100ae26).
void Application::handle_camera_panning(float dt) {
    if ((disconnect_modal_ && disconnect_dragging_) || state_ == AppState::MapSelect || scorecard_.is_open() || opening_fly_in_.active()) return;
    if (renderer_ && renderer_->is_view_3d_active() && !config_.headless) {
        input_accumulator_ = 0.0f;
#if !defined(__EMSCRIPTEN__)
        // In focused, grabbed fullscreen on Windows, keep edge-panning responsive even when pinned to y = 0 / H - 1
        // or over letterbox bars where WM_MOUSEMOTION may pause or a spurious WM_MOUSELEAVE could fire.
        if (window_ != nullptr && window_focused_ && state_ == AppState::Playing && mouse_has_moved_ &&
            !catch_up_screen_active() && !game_menu_open_ && !edge_scroll_disabled()) {
            const uint32_t wf = SDL_GetWindowFlags(window_);
            const bool fs_grabbed = (wf & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0 &&
                                    (wf & SDL_WINDOW_INPUT_FOCUS) != 0 &&
                                    (wf & SDL_WINDOW_MOUSE_GRABBED) != 0;
            if (fs_grabbed) {
                int mx = 0, my = 0;
                SDL_GetMouseState(&mx, &my);
                float lx = static_cast<float>(mx);
                float ly = static_cast<float>(my);
                if (!renderer_->handles_event_scaling()) {
                    renderer_->window_to_logical(static_cast<float>(mx), static_cast<float>(my), lx, ly);
                }
                const int32_t px = std::clamp(static_cast<int32_t>(std::floor(lx)) - picture_.x, 0, std::max(0, picture_.w - 1));
                const int32_t py = std::clamp(static_cast<int32_t>(std::floor(ly)) - picture_.y, 0, std::max(0, picture_.h - 1));
                mouse_screen_x_ = px;
                mouse_screen_y_ = py;
                pointer_outside_ = false;
                pointer_left_explicitly_ = false;
                touch_pointer_lifted_ = false;
            }
        }
#endif
        if (state_ != AppState::Playing || !window_focused_ || !mouse_has_moved_ || pointer_outside_ || catch_up_screen_active() || game_menu_open_) return;
        if (mouse_screen_x_ < 0 || mouse_screen_x_ >= layout_.width || mouse_screen_y_ < 0 || mouse_screen_y_ >= layout_.height) return;
        if (tutorial_shields_point(mouse_screen_x_, mouse_screen_y_)) return;
        const float clamped_dt = std::clamp(dt, 0.0f, 0.1f);
        if (clamped_dt <= 0.0f) return;
        hud_.set_edge_scroll_disabled(edge_scroll_disabled());
        hud_.set_minimap_pan_locked(controller_cursor_active() || replay_camera_locked());
        ViewportCamera& camera = renderer_->camera();
        const float was_x = camera.x;
        const float was_y = camera.y;
        hud_.input_tick_smooth(camera, current_level_.width(), current_level_.height(), mouse_screen_x_, mouse_screen_y_, clamped_dt);
        if (camera.x != was_x || camera.y != was_y) {
            tutorial_cancel_camera_glide();
            if (replay_mode_) take_camera();
        }
        return;
    }
    input_accumulator_ += dt;
    while (input_accumulator_ >= 0.050f) {
        input_accumulator_ -= 0.050f;
        if (state_ != AppState::Playing || !renderer_ || !mouse_has_moved_ || pointer_outside_ || catch_up_screen_active() || game_menu_open_) continue;
        if (!window_focused_) continue;
        if (mouse_screen_x_ < 0 || mouse_screen_x_ >= layout_.width || mouse_screen_y_ < 0 || mouse_screen_y_ >= layout_.height) continue;
        if (tutorial_shields_point(mouse_screen_x_, mouse_screen_y_)) continue;
        hud_.set_edge_scroll_disabled(edge_scroll_disabled());
        hud_.set_minimap_pan_locked(controller_cursor_active() || replay_camera_locked());
        ViewportCamera& camera = renderer_->camera();
        const float was_x = camera.x;
        const float was_y = camera.y;
        hud_.input_tick(camera, current_level_.width(), current_level_.height(), mouse_screen_x_, mouse_screen_y_);
        if (camera.x != was_x || camera.y != was_y) {
            tutorial_cancel_camera_glide();
            if (replay_mode_) take_camera();            // (a drag on the minimap, or edge-scroll in Manual mode, moved the view: it is the viewer's now)
        }
    }
}

// The countdown card (protocol 21) is see-through while the player moves the view. Whatever moved it (the edge strips, a drag, the minimap, the wheel, two fingers), the camera is where it was at the
// last frame or it is not: the first frame of the card only learns the place.
void Application::track_look_around() {
    if (!renderer_ || !hud_.is_match_countdown_active() || opening_fly_in_.active()) {
        look_seen_ = false;
        return;
    }
    const ViewportCamera& camera = renderer_->camera();
    if (look_seen_ && (camera.x != look_x_ || camera.y != look_y_ || camera.zoom != look_zoom_)) hud_.note_view_moved();
    look_x_ = camera.x;
    look_y_ = camera.y;
    look_zoom_ = camera.zoom;
    look_seen_ = true;
}

// The view at the start (docs 5.44): in 2D Classic, from the map's corner just far enough to show the square around the anchor tile of the local team's hill (edge_scroll.hpp);
// in 3D full-bleed widescreen, centered directly on the local team's 4 x 4 home anthill so wide zoomed-out views never focus an enemy base.
void Application::show_start_view() {
    if (!renderer_) return;
    ViewportCamera& camera = renderer_->camera();
    if (renderer_->is_view_3d_active()) {
        double focus_wx = static_cast<double>(current_level_.width()) * static_cast<double>(TILE_SIZE) * 0.5;
        double focus_wy = static_cast<double>(current_level_.height()) * static_cast<double>(TILE_SIZE) * 0.5;
        if (const auto* base = sim_.grid().find_anthill(local_player_id_)) {
            focus_wx = static_cast<double>(base->x + 2u) * static_cast<double>(TILE_SIZE);
            focus_wy = static_cast<double>(base->y + 2u) * static_cast<double>(TILE_SIZE);
        } else if (!current_level_.anthill_spawns.empty()) {
            focus_wx = (static_cast<double>(current_level_.anthill_spawns[0].x) + 0.5) * static_cast<double>(TILE_SIZE);
            focus_wy = (static_cast<double>(current_level_.anthill_spawns[0].y) + 0.5) * static_cast<double>(TILE_SIZE);
        }
        const LayoutRect view = layout_.view();
        const int64_t map_px_w = static_cast<int64_t>(current_level_.width()) * TILE_SIZE;
        const int64_t map_px_h = static_cast<int64_t>(current_level_.height()) * TILE_SIZE;
        const double vis_w = zoom::visible_exact(view.w, camera.zoom);
        const double vis_h = zoom::visible_exact(view.h, camera.zoom);
        const double ox = zoom::clamp_origin(focus_wx - vis_w * 0.5, camera.zoom, view.w, map_px_w, camera.centre_small_maps);
        const double oy = zoom::clamp_origin(focus_wy - vis_h * 0.5, camera.zoom, view.h, map_px_h, camera.centre_small_maps);
        camera.x = 0.0f;
        camera.y = 0.0f;
        camera.set_origin(ox, oy, current_level_.width(), current_level_.height());
        return;
    }
    int32_t tx = 0;
    int32_t ty = 0;
    if (const auto* base = sim_.grid().find_anthill(local_player_id_)) {
        tx = base->x + 1;                                    // the anchor is one tile in from the corner of the 4 x 4 footprint (every shipped map)
        ty = base->y + 1;
    } else if (!current_level_.anthill_spawns.empty()) {
        tx = current_level_.anthill_spawns[0].x;
        ty = current_level_.anthill_spawns[0].y;
    }
    int32_t ox = 0;
    int32_t oy = 0;
    start_view_origin(tx, ty, static_cast<int32_t>(current_level_.width()), static_cast<int32_t>(current_level_.height()), ox, oy, layout_, camera.zoom);      // (the world that the view shows at its zoom)
    camera.x = 0.0f;
    camera.y = 0.0f;
    camera.set_origin(static_cast<double>(ox), static_cast<double>(oy), current_level_.width(), current_level_.height());
}

// Presentation-only ~1.1 s smooth zoom-in fly-in onto the local player's home anthill at interactive 3D match start.
void Application::begin_opening_fly_in(bool bypass) {
    if (!renderer_) {
        opening_fly_in_.reset();
        hud_.set_hud_3d_entrance_progress(1.0f);
        return;
    }
    double focus_wx = static_cast<double>(current_level_.width()) * static_cast<double>(TILE_SIZE) * 0.5;
    double focus_wy = static_cast<double>(current_level_.height()) * static_cast<double>(TILE_SIZE) * 0.5;
    if (const auto* base = sim_.grid().find_anthill(local_player_id_)) {
        focus_wx = static_cast<double>(base->x + 2u) * static_cast<double>(TILE_SIZE);
        focus_wy = static_cast<double>(base->y + 2u) * static_cast<double>(TILE_SIZE);
    } else if (!current_level_.anthill_spawns.empty()) {
        focus_wx = (static_cast<double>(current_level_.anthill_spawns[0].x) + 0.5) * static_cast<double>(TILE_SIZE);
        focus_wy = (static_cast<double>(current_level_.anthill_spawns[0].y) + 0.5) * static_cast<double>(TILE_SIZE);
    }
    ViewportCamera& cam = renderer_->camera();
    const double target_ox = (cam.zoom == zoom::kNormal && cam.overscroll_px == 0) ? static_cast<double>(cam.world_x) : static_cast<double>(cam.x);
    const double target_oy = (cam.zoom == zoom::kNormal && cam.overscroll_px == 0) ? static_cast<double>(cam.world_y) : static_cast<double>(cam.y);

    opening_fly_in_.begin(cam.zoom, target_ox, target_oy, focus_wx, focus_wy,
                          layout_.view(), current_level_.width(), current_level_.height(),
                          renderer_->max_world_extent(), cam.centre_small_maps, bypass || !menu_settings_.zoom_enabled);
    if (opening_fly_in_.active()) {
        double ox = target_ox;
        double oy = target_oy;
        float z = cam.zoom;
        opening_fly_in_.evaluate(ox, oy, z);
        cam.zoom = z;
        cam.set_origin(ox, oy, current_level_.width(), current_level_.height());
        hud_.set_hud_3d_entrance_progress(opening_fly_in_.hud_slide_progress());
    } else {
        hud_.set_hud_3d_entrance_progress(1.0f);
    }
}

void Application::update_opening_fly_in(float dt) {
    if (!opening_fly_in_.active() || !renderer_ || state_ != AppState::Playing || scorecard_.is_open()) {
        if (!opening_fly_in_.active()) hud_.set_hud_3d_entrance_progress(1.0f);
        return;
    }
    double ox = 0.0;
    double oy = 0.0;
    float z = zoom::kNormal;
    if (opening_fly_in_.update(dt, ox, oy, z)) {
        ViewportCamera& cam = renderer_->camera();
        cam.zoom = z;
        cam.set_origin(ox, oy, current_level_.width(), current_level_.height());
        hud_.set_hud_3d_entrance_progress(opening_fly_in_.hud_slide_progress());
    }
}

void Application::interrupt_opening_fly_in() {
    if (!opening_fly_in_.active()) return;
    double ox = 0.0;
    double oy = 0.0;
    float z = zoom::kNormal;
    if (opening_fly_in_.interrupt(ox, oy, z) && renderer_) {
        ViewportCamera& cam = renderer_->camera();
        cam.zoom = z;
        cam.set_origin(ox, oy, current_level_.width(), current_level_.height());
    }
    hud_.set_hud_3d_entrance_progress(1.0f);
}

// ------------------------------------------------------------------------------------------------
// The camera of a replay (auto_camera.hpp, docs/REPLAYS.md "Camera")
// ------------------------------------------------------------------------------------------------

// Syncs HUD edge-scroll / minimap lock guards and native mouse grab with the current replay camera mode & lock state.
void Application::sync_replay_camera_guards() {
    hud_.set_edge_scroll_disabled(edge_scroll_disabled());
    hud_.set_minimap_pan_locked(controller_cursor_active() || replay_camera_locked());
    update_mouse_grab();
}

// The viewer took the view: Manual, and the page is told (ReplayValue::CameraTaken counts it, and says so once in a visit).
// Ignored while hands-free Camera Lock is enabled so dual-monitor viewers never lose Auto-Follow accidentally.
void Application::take_camera() {
    if (!replay_mode_ || replay_camera_locked_) return;
    if (auto_camera_.take()) {
        ++camera_taken_;
        sync_replay_camera_guards();
        sync_replay_dock_hud();
    }
}

ViewportCamera Application::potg_camera(ViewportCamera camera, AutoCamera::Point focus, int32_t banner_bottom,
                                        uint32_t map_w, uint32_t map_h, bool can_zoom) noexcept {
    // Use a fixed projection for this world pass, independent of the viewer's tactical zoom.
    camera.zoom = can_zoom ? kPotgZoom : zoom::kNormal;
    camera.overscroll_px = 0;  // Keep the 3D meadow outside the clear view.
    // Clamp within the clear area, then extend the projection behind the title.
    // This keeps even the northernmost row of tiles below the banner.
    const int32_t inset = std::clamp(banner_bottom - camera.view_y, 0, std::max(0, camera.viewport_h - 1));
    camera.viewport_h -= inset;
    camera.set_origin(focus.x - zoom::visible_exact(camera.viewport_w, camera.zoom) * 0.5,
                      focus.y - zoom::visible_exact(camera.viewport_h, camera.zoom) * 0.5, map_w, map_h);
    camera.viewport_h += inset;
    camera.y -= static_cast<float>(zoom::visible_exact(inset, camera.zoom));
    camera.world_y = static_cast<int32_t>(std::floor(camera.y));
    return camera;
}

// A frame of a replay: the model says where the view should be (Auto: it is locked on the biggest action and glides along with it; a zoom of the viewer's is followed by a glide back to the place, at
// the viewer's zoom), and the minimap's ring shows the busiest place, whole while the camera follows it and dashed while it is Manual
void Application::update_auto_camera(float dt) {
    if (!replay_mode_ || potg_active_ || !renderer_ || state_ != AppState::Playing) return;
    ViewportCamera& camera = renderer_->camera();
    const double view_w = zoom::visible_exact(camera.viewport_w, camera.zoom);
    const double view_h = zoom::visible_exact(camera.viewport_h, camera.zoom);
    const bool zoomed = camera.zoom != camera_zoom_seen_;
    camera_zoom_seen_ = camera.zoom;
    AutoCamera::Point out;
    const AutoCamera::Point middle{static_cast<double>(camera.x) + view_w / 2.0, static_cast<double>(camera.y) + view_h / 2.0};
    if (auto_camera_.step(static_cast<double>(std::min(dt, 0.25f)) * 1000.0, middle, zoomed, out)) {
        const double ox = out.x - view_w / 2.0;
        const double oy = out.y - view_h / 2.0;
        const bool plain = camera.zoom == zoom::kNormal;
        camera.set_origin(plain ? std::floor(ox + 0.5) : ox, plain ? std::floor(oy + 0.5) : oy, current_level_.width(), current_level_.height());
    }
    AutoCamera::Point hot;
    const bool shown = auto_camera_.hot_spot(hot);
    hud_.set_camera_ring(shown, static_cast<int32_t>(hot.x), static_cast<int32_t>(hot.y), auto_camera_.mode() == CameraMode::Auto);
}

void Application::set_layout(const ScreenLayout& layout) {
    layout_ = layout;
    update_picture();
    if (renderer_) renderer_->set_layout(layout_);
    hud_.set_layout(layout_);
}

// The live switch of the picture's shape (application.hpp). The canvas is SDL's logical size, so the next frame is drawn in the new shape and scaled into the window (a page's box changes with it: the
// web page sizes the canvas to the shape in the same breath); the match screen's layout is the new canvas's; the HUD places its rectangles again; every page is composed for the new canvas (the 960 x 540
// page centred in a 16:10 or 21:9 one: update_picture). The simulation, the network and the match's own state are never read or written here. In a match the camera keeps the world point in the middle
// of the view (a view that grew shows more around it, a view that shrank less) and takes the zoom that the player chose, or the nearest level that the new view offers (the limit of the zoom-out follows
// the view's shape): the level that the player chose stays remembered, so that a shape that offers it again gets it back.
bool Application::set_aspect(Aspect aspect) {
    if (!renderer_) return false;
    if (aspect == aspect_) return true;
    ViewportCamera& camera = renderer_->camera();
    const double middle_x = static_cast<double>(camera.x) + zoom::visible_exact(camera.viewport_w, camera.zoom) / 2.0;
    const double middle_y = static_cast<double>(camera.y) + zoom::visible_exact(camera.viewport_h, camera.zoom) / 2.0;
    aspect_ = aspect;
    renderer_->set_canvas_size(canvas_width_of(aspect_), canvas_height_of(aspect_));       // (this forgets the picture: the picture that the application remembers is set again, update_picture compares with it)
    const bool want_3d_hud = renderer_->is_view_3d_active() && !hud_3d::classic_hud_env_override();
    layout_ = want_3d_hud
        ? ScreenLayout::full_bleed_size(canvas_width_of(aspect_), canvas_height_of(aspect_))
        : ScreenLayout::with_size(canvas_width_of(aspect_), canvas_height_of(aspect_));
    renderer_->set_picture(picture_);
    renderer_->set_layout(layout_);
    hud_.set_modern_3d_hud(want_3d_hud);
    hud_.set_layout(layout_);
    update_picture();
    if (state_ == AppState::Playing) {
        const LayoutRect view = layout_.view();
        const zoom::Limits limits = zoom_limits();
        const zoom::Fit fit = zoom_fit();
        const float bottom = std::max(zoom::floor_zoom(fit), limits.min_zoom);
        const float top = std::min(limits.max_zoom, zoom::kIn);
        const float level = renderer_->is_view_3d_active()
            ? std::clamp(std::isfinite(zoom_wanted_) && zoom_wanted_ > 0.0f ? zoom_wanted_ : zoom::kNormal,
                         std::min(bottom, top), top)
            : zoom::level_for_match(zoom_wanted_, fit, limits);
        camera.zoom = level;
        zoom_target_ = level;
        smooth_zoom_active_ = false;
        const double ox = middle_x - zoom::visible_exact(view.w, level) / 2.0;
        const double oy = middle_y - zoom::visible_exact(view.h, level) / 2.0;
        camera.set_origin(level == zoom::kNormal ? std::floor(ox + 0.5) : ox, level == zoom::kNormal ? std::floor(oy + 0.5) : oy, current_level_.width(), current_level_.height());
    }
    return true;
}

// Where the picture that is on screen sits in the canvas: a match is the layout's picture (the whole canvas of its aspect), and so is every other screen: the setup screen and the room, the
// loading screen, the quick help, the results and the start menu of a 960 x 540 canvas are composed for it (setup_layout.hpp, page_layout.hpp, results_layout.hpp, start_menu.hpp), and in the
// 640 x 480 canvas the original's own pages are the whole canvas
LayoutRect Application::picture_for_state() const {
    if (match_running()) return canvas().centred(layout_.width, layout_.height);
    if (scorecard_.is_open() && scorecard_.mode_3d()) return canvas().rect();  // (the 3D results page fills the whole canvas)
    if (use_ui_3d() && (state_ == AppState::StartMenu || state_ == AppState::OnlineLobbies || state_ == AppState::MapSelect)) return canvas().rect();
    return canvas().page();
}

// A page is on the screen: every screen but the match (the catch-up screen is drawn inside a match: it is a page too, the loading screen of a machine that runs the match from the server's log)
bool Application::page_up() const {
    return !match_running() || catch_up_screen_active();
}

// The frame rate, the version and the network's readout stand in the corner of the picture that is up: the canvas's corner in a match (the viewport: the same in every layout), and on a page the
// page's own corner, which is the canvas's where the page is the canvas (16:9, 4:3) and the 960 x 540 page's in the other wide shapes, so that the readout is never in the black beside a page
LayoutRect Application::corner_area() const {
    if (use_ui_3d() && (state_ == AppState::StartMenu || state_ == AppState::OnlineLobbies || state_ == AppState::MapSelect)) return canvas().rect();
    return page_up() && !(scorecard_.is_open() && scorecard_.mode_3d()) ? canvas().page() : canvas().rect();
}

// The setup screen has a wide version for the 16:9 canvas of 960 x 540, which is also the page of every bigger canvas of the shape table (CanvasLayout::page: centred in them); any other canvas draws the original's page
bool Application::wide_setup() const {
    const LayoutRect p = canvas().page();
    return SetupLayout::supports(p.w, p.h);
}

// ... and so have the loading screen, the quick help at the start, the results and the start menu: the same canvas
bool Application::wide_pages() const {
    const LayoutRect p = canvas().page();
    return wide_pages_supported(p.w, p.h);
}

// The picture changes when the layout does (a match of another layout: the original's own 640 x 480 picture centred in a 960 x 540 canvas, a test hook; every screen is the whole canvas, so
// no screen changes it). The pointer stays where it is on the canvas, so its coordinates, which are the picture's own, move with the corner; a pointer that was beside the new picture is at
// the picture's nearest edge pixel, which is where the original's one-monitor pointer is when it is pushed against an edge (pointer_clamp.hpp), and not outside the picture, where the
// cursor would vanish. The screens that have a wide version are told which version to be (the canvas decides: wide_pages).
void Application::update_picture() {
    map_select_.set_wide_layout(wide_setup());                                              // (the screen is drawn and answers the pointer as its wide version when the canvas is 960 x 540)
    const bool wide = wide_pages();
    scorecard_.set_mode_3d(use_ui_3d() || on_back_to_room_ || on_back_to_hub_);  // (modern frosted-glass 3D scorecard for interactive 3D UI and page-backed lobby rooms)
    scorecard_.set_screen(canvas().width, canvas().height, renderer_ ? renderer_->output_scale() : 1.0);       // (the 3D results page is laid out for the canvas and its output)
    scorecard_.set_wide_layout(wide);                                                       // (so are the results, the start menu and the quick help's button: they stand where the wide pages put them)
    start_menu_.set_wide_layout(wide);
    if (wide != quick_help_wide_) {
        quick_help_wide_ = wide;
        const QuickHelpLayout& q = QuickHelpLayout::of(wide);
        quick_help_start_ = ScreenButton(ButtonRect{q.start.x, q.start.y, q.start.w, q.start.h}, ButtonRect{q.start_pressed.x, q.start_pressed.y, q.start_pressed.w, q.start_pressed.h});
    }
    const LayoutRect want = picture_for_state();
    if (want == picture_) return;
    mouse_screen_x_ = std::clamp(mouse_screen_x_ + picture_.x - want.x, 0, want.w - 1);
    mouse_screen_y_ = std::clamp(mouse_screen_y_ + picture_.y - want.y, 0, want.h - 1);
    picture_ = want;
    if (renderer_) renderer_->set_picture(picture_);
}

// --aspect, else the settings' key `aspect`, else the default of the platform (parse_arguments puts it into the config: kPlatformDefaultAspect in canvas_layout.hpp, 16:9 on a desktop and
// in the web build, whose page passes the shape it shows as `--aspect`); a config that is made by hand keeps its own aspect (the original's 4:3 unless it says otherwise). A settings file
// never stops the game: a value that is no name of the shape table (canvas_layout.hpp) is reported and ignored. The settings of the web build are the browser's local storage (the same key).
void Application::choose_aspect() {
    aspect_ = config_.aspect;
    aspect_auto_ = false;
    if (!config_.aspect_given) {
#if !defined(__EMSCRIPTEN__)
        // Interactive native desktop always auto-matches the active display/resolution
        // (ignoring any legacy settings.ini `aspect=` entry). Headless runs keep config_.aspect
        // or honour settings.ini `aspect=` for deterministic tests.
        if (!config_.headless) {
            aspect_auto_ = true;
            return;
        }
#endif
        if (config_store_.has("aspect")) {
            const std::string text = config_store_.get_string("aspect", "", 16);
            if (!is_auto_aspect_word(text)) {
                std::string why;
                Aspect from_settings = Aspect::Classic4x3;
                if (parse_aspect(text, from_settings, why)) {
                    aspect_ = from_settings;
                } else {
                    std::cerr << "[Application] settings: aspect=" << why << " (ignored)" << std::endl;
                }
            }
        }
    }
}

void Application::sync_auto_aspect_for_current_display() {
#if defined(__EMSCRIPTEN__)
    return;
#else
    if (!aspect_auto_ || config_.headless) return;
    if ((!window_focused_ || is_paused_) && state_ == AppState::Playing) return;
    int32_t target_w = 0;
    int32_t target_h = 0;
    const game_menu::DisplayMode mode = current_display_mode();
    if ((mode == game_menu::DisplayMode::Fullscreen ||
         (window_ == nullptr && mode != game_menu::DisplayMode::Borderless)) &&
        resolution_w_ >= 640 && resolution_h_ >= 480) {
        target_w = resolution_w_;
        target_h = resolution_h_;
    } else if (window_ != nullptr) {
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(window_, &ww, &wh);
        if (ww >= 640 && wh >= 480) {
            target_w = ww;
            target_h = wh;
        }
    }
    if (target_w < 640 || target_h < 480) {
        SDL_DisplayMode dm{};
        if (SDL_GetDesktopDisplayMode(effective_display_index(), &dm) == 0 && dm.w >= 640 && dm.h >= 480) {
            target_w = dm.w;
            target_h = dm.h;
        }
    }
    if (target_w < 640 || target_h < 480) return;
    const Aspect want = best_aspect_for(target_w, target_h);
    if (renderer_ != nullptr) {
        set_aspect(want);
    } else {
        aspect_ = want;
    }
#endif
}

// The text of a switch (a command line option, a settings key): on / off, yes / no, true / false, 1 / 0, in any case
bool parse_switch(const std::string& text, bool& out) {
    std::string lower;
    for (const char ch : text) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (lower == "on" || lower == "yes" || lower == "true" || lower == "1") {
        out = true;
        return true;
    }
    if (lower == "off" || lower == "no" || lower == "false" || lower == "0") {
        out = false;
        return true;
    }
    return false;
}

// 0x10122d4: the stamp is the C runtime's `_strdate` ("mm/dd/yy") and `_strtime` ("hh:mm:ss") joined by " @ " (the format string "%s @ %s\n\n")
std::string Application::transcript_stamp(std::time_t time) {
    char date[16] = {0};
    char clock[16] = {0};
    if (const std::tm* local = std::localtime(&time)) {
        std::strftime(date, sizeof(date), "%m/%d/%y", local);
        std::strftime(clock, sizeof(clock), "%H:%M:%S", local);
    }
    return std::string(date) + " @ " + clock;
}

bool Application::write_chat_transcript(const std::string& path) const {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << hud_.chat_transcript(transcript_stamp(std::time(nullptr)));
    return static_cast<bool>(out);
}

} // namespace ants::app
